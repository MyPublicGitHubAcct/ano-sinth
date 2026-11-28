// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The library's arpeggiator (dsp::sequencing::Arpeggiator, M1.6 task 3
// stage 2; docs/dsp/arpeggiator-clock.md, "As built") driven exactly as the
// stage-1 prototype's ClockArp is in renderClock() and eventsOf(): the same
// RenderSpec, the same host, the same allocator and patch. The decided
// settings of the prototype (its defaults) are the library's only ones, so
// the two can be compared to the bit.

#pragma once

#include "arp_clock_candidates.hpp"
#include "arp_pattern_support.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/sequencing/arp_clock.hpp>
#include <anoesis/dsp/sequencing/arpeggiator.hpp>

#include <anoesis/test/buffer.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <vector>

namespace anoesis::test::arp_clock
{

/// The library's clock settings for a prototype's (only the decided
/// candidates have a library equivalent).
inline seq::ArpClockSettings libraryOf(const ClockSettings& c)
{
    seq::ArpClockSettings s;
    s.value = c.value;
    s.milliseconds = c.milliseconds;
    s.gate = c.gate;
    s.swing = c.swing;
    switch (c.source)
    {
    case TimeSource::milliseconds:
        s.source = seq::ArpTimeSource::milliseconds;
        break;
    case TimeSource::external:
        s.source = seq::ArpTimeSource::external;
        break;
    case TimeSource::synced:
        s.source = seq::ArpTimeSource::synced;
        break;
    }
    return s;
}

/// The voice events of a block, fixed capacity, as VoiceEvents is.
struct LibraryEvents
{
    std::array<dsp::VoiceEvent, 131072> events{};
    std::size_t count = 0;
    std::size_t dropped = 0;
};

/// One block of the host, as renderClock() builds it, for the library.
class LibraryHost
{
public:
    explicit LibraryHost(const RenderSpec& s) : spec(&s)
    {
        tempo.reserve((s.hostBlock / 32) + 4);
        ticks.reserve(s.ticks.size() + 1);
        resets.reserve(s.resets.size() + 1);
    }

    /// The tempo, ticks and resets of the block [start, start + n).
    seq::ArpInput block(std::size_t start, std::size_t n)
    {
        const auto& h = spec->host;
        const bool ramp = h.end > h.begin;
        tempo.clear();
        if (spec->delivery == TempoDelivery::perBlock || start == 0)
        {
            tempo.push_back({.offset = 0, .bpm = h.tempoAt(static_cast<double>(start))});
        }
        if (spec->delivery == TempoDelivery::events)
        {
            for (std::size_t i = start == 0 ? 1 : 0; i < n; ++i)
            {
                const std::uint64_t at = start + i;
                if ((!ramp && at == h.begin) || (ramp && at >= h.begin && at <= h.end + 32 && (at % 32) == 0))
                {
                    tempo.push_back({.offset = i, .bpm = h.tempoAt(static_cast<double>(at))});
                }
            }
        }
        ticks.clear();
        while (nextTick < spec->ticks.size() && spec->ticks[nextTick] < start + n)
        {
            ticks.push_back(static_cast<std::size_t>(spec->ticks[nextTick] - start));
            ++nextTick;
        }
        resets.clear();
        while (nextReset < spec->resets.size() && spec->resets[nextReset] < start + n)
        {
            resets.push_back(static_cast<std::size_t>(spec->resets[nextReset] - start));
            ++nextReset;
        }
        return {.tempo = tempo, .ticks = ticks, .resets = resets};
    }

private:
    const RenderSpec* spec;
    std::vector<seq::ArpTempo> tempo;
    std::vector<std::size_t> ticks;
    std::vector<std::size_t> resets;
    std::size_t nextTick = 0;
    std::size_t nextReset = 0;
};

inline std::vector<seq::ArpKey> keysOf(const std::vector<arp_pattern::ScriptKey>& script, std::size_t& next,
                                       std::size_t start, std::size_t n)
{
    std::vector<seq::ArpKey> keys;
    while (next < script.size() && script[next].at < start + n)
    {
        const auto& k = script[next];
        keys.push_back(
            {.offset = static_cast<std::size_t>(k.at - start), .on = k.on, .key = k.key, .velocity = k.velocity});
        ++next;
    }
    return keys;
}

/// The script through the library's arpeggiator and the allocator, as
/// renderClock() does for the prototype (audio; allocations counted).
inline ClockRender renderLibraryClock(const RenderSpec& spec, const std::vector<arp_pattern::ScriptKey>& script)
{
    ClockRender r;
    r.out = Buffer{2, spec.length};
    auto arp = std::make_unique<seq::Arpeggiator>(spec.seed);
    arp->setPattern(spec.pattern);
    arp->setClock(libraryOf(spec.clock));
    arp->prepare(spec.sampleRate);
    auto voices = std::make_unique<arp_pattern::Allocator>(spec.seed, d6::minBlepTable64());
    voices->forEachVoice([](arp_pattern::Voice& v) { arp_pattern::sinePatch(v); });
    voices->prepare(
        {.sampleRate = static_cast<float>(spec.sampleRate), .maxBlockSize = spec.hostBlock, .numChannels = 2});
    LibraryHost host{spec};
    auto events = std::make_unique<LibraryEvents>();
    // The keys of every block, built before the counted run.
    std::vector<std::vector<seq::ArpKey>> blocks;
    std::size_t next = 0;
    for (std::size_t start = 0; start < spec.length; start += spec.hostBlock)
    {
        blocks.push_back(keysOf(script, next, start, std::min(spec.hostBlock, spec.length - start)));
    }
    {
        const AllocationCounter counter;
        std::size_t b = 0;
        for (std::size_t start = 0; start < spec.length; start += spec.hostBlock, ++b)
        {
            const auto n = std::min(spec.hostBlock, spec.length - start);
            const auto in = host.block(start, n);
            const auto written = arp->process(n, blocks[b], in, events->events);
            events->count = written.count;
            r.overflow += written.dropped;
            voices->process(r.out.block().subBlock(start, n), std::span{events->events}.first(events->count), {});
        }
        r.allocations = counter.count();
    }
    return r;
}

/// The voice events at absolute samples, without audio, as eventsOf().
inline std::vector<TimedEvent> libraryEventsOf(const RenderSpec& spec,
                                               const std::vector<arp_pattern::ScriptKey>& script)
{
    std::vector<TimedEvent> all;
    seq::Arpeggiator arp{spec.seed};
    arp.setPattern(spec.pattern);
    arp.setClock(libraryOf(spec.clock));
    arp.prepare(spec.sampleRate);
    LibraryHost host{spec};
    auto events = std::make_unique<LibraryEvents>();
    std::size_t next = 0;
    for (std::size_t start = 0; start < spec.length; start += spec.hostBlock)
    {
        const auto n = std::min(spec.hostBlock, spec.length - start);
        const auto keys = keysOf(script, next, start, n);
        const auto in = host.block(start, n);
        const auto written = arp.process(n, keys, in, events->events);
        for (std::size_t i = 0; i < written.count; ++i)
        {
            all.push_back({.at = start + events->events[i].offset, .event = events->events[i]});
        }
    }
    return all;
}

/// The note-ons and their note-offs, paired by key in order: (on, off) at
/// absolute samples, for the oracles.
struct PlayedNote
{
    std::uint64_t on = 0;
    std::uint64_t off = 0;
    int key = 0;
};

inline std::vector<PlayedNote> notesOf(const std::vector<TimedEvent>& events)
{
    std::vector<PlayedNote> notes;
    for (const auto& e : events)
    {
        if (e.event.kind == dsp::VoiceEventKind::noteOn)
        {
            notes.push_back({.on = e.at, .off = std::numeric_limits<std::uint64_t>::max(), .key = e.event.value});
        }
        else if (e.event.kind == dsp::VoiceEventKind::noteOff)
        {
            // The oldest open note on that key; open notes are few and recent.
            PlayedNote* match = nullptr;
            for (auto it = notes.rbegin(); it != notes.rend() && it - notes.rbegin() < 512; ++it)
            {
                if (it->key == e.event.value && it->off == std::numeric_limits<std::uint64_t>::max())
                {
                    match = &*it;
                }
            }
            if (match != nullptr)
            {
                match->off = e.at;
            }
        }
    }
    return notes;
}

} // namespace anoesis::test::arp_clock
