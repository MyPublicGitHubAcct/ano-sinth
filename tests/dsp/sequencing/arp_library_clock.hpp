// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The stage-1 stand-in clock on the library's pattern (M1.6 task 2, stage 2;
// docs/dsp/arpeggiator-pattern.md, "As built"): a copy of the prototype's
// Arp with only the decided rules (the empty-set check after every event at
// a sample, every note ending at its gate, no gather window), driving
// dsp::sequencing::Pattern and HeldNotes, and rendered through the real
// VoiceAllocator exactly as the prototype's render() is. Task 3 builds the
// real clock; this one exists so the library can be compared with the
// prototype to the bit.

#pragma once

#include "arp_pattern_candidates.hpp"
#include "arp_pattern_support.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/sequencing/arp_pattern.hpp>
#include <anoesis/dsp/sequencing/held_notes.hpp>

#include <anoesis/test/buffer.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <vector>

namespace anoesis::test::arp_pattern
{

namespace seq = anoesis::dsp::sequencing;

/// The prototype's settings for the library's: every candidate left at its
/// default, which is the decided choice.
inline Settings prototypeOf(const seq::PatternSettings& s)
{
    Settings p;
    p.mode = static_cast<Mode>(s.mode);
    p.octaves = s.octaves;
    p.wrap = s.wrap;
    p.transpose = s.transpose;
    return p;
}

/// The stand-in clock with the decided rules, on the library's pattern: a
/// step every `step` samples from the sequence's start, each note off
/// `gate` samples after its onset. At each sample: gate ends, then the key
/// events, then the empty-set check, then the step.
class LibraryArp
{
public:
    LibraryArp(const seq::PatternSettings& settings, Timing timing, std::uint64_t seed) noexcept
        : s(settings), t(timing), pattern(seed)
    {
    }

    void reset() noexcept
    {
        pattern.reset();
        held.clear();
        soundingCount = 0;
        running = false;
        now = 0;
    }

    /// One block of n samples: `keys` sorted by offset; the voice events,
    /// sorted by offset, into `out` (cleared first).
    void process(std::size_t n, std::span<const KeyEvent> keys, VoiceEvents& out) noexcept
    {
        out.count = 0;
        const auto end = now + n;
        std::size_t k = 0;
        for (;;)
        {
            auto at = std::numeric_limits<std::uint64_t>::max();
            if (k < keys.size())
            {
                at = std::min<std::uint64_t>(at, now + std::min(keys[k].offset, n));
            }
            if (running)
            {
                at = std::min(at, nextStep);
            }
            for (std::size_t i = 0; i < soundingCount; ++i)
            {
                at = std::min(at, sounding[i].off);
            }
            if (at >= end)
            {
                break;
            }
            const auto offset = static_cast<std::size_t>(at - now);
            endNotes(at, offset, out);
            while (k < keys.size() && now + std::min(keys[k].offset, n) == at)
            {
                if (keys[k].on)
                {
                    held.press(keys[k].key, keys[k].velocity);
                }
                else
                {
                    held.release(keys[k].key);
                }
                ++k;
            }
            settle(at);
            if (running && nextStep == at)
            {
                step(at, offset, out);
            }
        }
        now = end;
    }

private:
    struct Sounding
    {
        int key = 0;
        std::uint64_t off = 0;
    };

    void endNotes(std::uint64_t at, std::size_t offset, VoiceEvents& out) noexcept
    {
        std::size_t kept = 0;
        for (std::size_t i = 0; i < soundingCount; ++i)
        {
            if (sounding[i].off == at)
            {
                out.add({.offset = offset, .kind = dsp::VoiceEventKind::noteOff, .value = sounding[i].key});
            }
            else
            {
                sounding[kept] = sounding[i];
                ++kept;
            }
        }
        soundingCount = kept;
    }

    /// After every event at a sample: an empty set ends the sequence, and a
    /// key after silence starts one (step 0 at once).
    void settle(std::uint64_t at) noexcept
    {
        if (held.empty())
        {
            running = false;
            return;
        }
        if (!running)
        {
            running = true;
            sequenceStart = at;
            stepIndex = 0;
            nextStep = at;
            pattern.start();
        }
    }

    void step(std::uint64_t at, std::size_t offset, VoiceEvents& out) noexcept
    {
        pattern.next(held, s, notes);
        for (const auto& note : notes.view())
        {
            out.add(
                {.offset = offset, .kind = dsp::VoiceEventKind::noteOn, .value = note.key, .velocity = note.velocity});
            if (soundingCount < sounding.size())
            {
                sounding[soundingCount] = {.key = note.key, .off = at + t.gate};
                ++soundingCount;
            }
        }
        ++stepIndex;
        nextStep = sequenceStart + (stepIndex * t.step);
    }

    seq::PatternSettings s;
    Timing t;
    seq::Pattern pattern;
    seq::HeldNotes held;
    seq::StepNotes notes;
    std::array<Sounding, 256> sounding{};
    std::size_t soundingCount = 0;
    bool running = false;
    std::uint64_t sequenceStart = 0;
    std::uint64_t stepIndex = 0;
    std::uint64_t nextStep = 0;
    std::uint64_t now = 0;
};

/// The script through the library's arpeggiator and the allocator
/// (Polyphony 16) over `length` samples in host blocks of `hostBlock`, as
/// render() does for the prototype. Allocations are counted over the
/// processing only.
inline RenderResult renderLibrary(const seq::PatternSettings& s, const std::vector<ScriptKey>& script,
                                  std::size_t length, std::size_t hostBlock, Timing timing = defaultTiming,
                                  std::uint64_t seed = 7)
{
    RenderResult r;
    r.out = Buffer{2, length};
    const auto block = r.out.block();
    auto arp = std::make_unique<LibraryArp>(s, timing, seed);
    auto voices = std::make_unique<Allocator>(seed, d6::minBlepTable64());
    voices->forEachVoice([](Voice& v) { sinePatch(v); });
    voices->prepare({.sampleRate = rate, .maxBlockSize = hostBlock, .numChannels = 2});
    (*arp).reset();
    std::vector<KeyEvent> keys;
    keys.reserve(script.size());
    auto events = std::make_unique<VoiceEvents>();
    std::size_t next = 0;
    {
        const AllocationCounter counter;
        for (std::size_t start = 0; start < length; start += hostBlock)
        {
            const auto n = std::min(hostBlock, length - start);
            keys.clear();
            while (next < script.size() && script[next].at < start + n)
            {
                const auto& k = script[next];
                keys.push_back({
                    .offset = static_cast<std::size_t>(k.at - start),
                    .on = k.on,
                    .key = k.key,
                    .velocity = k.velocity,
                });
                ++next;
            }
            arp->process(n, keys, *events);
            r.overflow += events->overflow;
            voices->process(block.subBlock(start, n), events->view(), {});
        }
        r.allocations = counter.count();
    }
    return r;
}

} // namespace anoesis::test::arp_pattern
