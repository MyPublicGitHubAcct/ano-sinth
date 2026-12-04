// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Rendering helpers for MIDI in (M1.8 task 2, stage 1; docs/dsp/
// engine-midi.md): inputs in absolute samples, renders through the prototype
// (MidiEngine) and through what it must reproduce (task 1's library Synth fed
// the notes directly; the M1.6 router-and-allocator harness), split into host
// blocks, and the analyses the report and the tests share.

#pragma once

#include "engine_support.hpp"
#include "midi_candidates.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/engine/synth.hpp>
#include <anoesis/dsp/math/random.hpp>
#include <anoesis/dsp/sequencing/arp_clock.hpp>
#include <anoesis/dsp/sequencing/arp_pattern.hpp>
#include <anoesis/dsp/sequencing/arp_steps.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>

#include <anoesis/test/buffer.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace anoesis::test::midi
{

using engine::Patch;
using engine::Setup;

// --- Inputs --------------------------------------------------------------------------------

[[nodiscard]] inline In key(std::size_t at, int k, int velocity = 100, std::uint8_t channel = 0)
{
    return {
        .offset = at,
        .kind = InKind::midi,
        .midi = {.kind = MidiKind::noteOn, .channel = channel, .number = k, .value = velocity},
    };
}
[[nodiscard]] inline In release(std::size_t at, int k, std::uint8_t channel = 0)
{
    return {
        .offset = at,
        .kind = InKind::midi,
        .midi = {.kind = MidiKind::noteOff, .channel = channel, .number = k, .value = 0},
    };
}
[[nodiscard]] inline In cc(std::size_t at, int number, int value, std::uint8_t channel = 0)
{
    return {
        .offset = at,
        .kind = InKind::midi,
        .midi = {.kind = MidiKind::controller, .channel = channel, .number = number, .value = value},
    };
}
[[nodiscard]] inline In bend(std::size_t at, int value, std::uint8_t channel = 0)
{
    return {
        .offset = at,
        .kind = InKind::midi,
        .midi = {.kind = MidiKind::pitchBend, .channel = channel, .value = value},
    };
}
[[nodiscard]] inline In control(std::size_t at, Ctl c, float value, std::uint8_t index = 0)
{
    return {.offset = at, .kind = InKind::control, .ctl = c, .index = index, .value = value};
}
[[nodiscard]] inline In tempo(std::size_t at, double bpm)
{
    return {.offset = at, .kind = InKind::tempo, .bpm = bpm};
}
[[nodiscard]] inline In parameter(std::size_t at, lib::Param p, float value, std::uint8_t index = 0)
{
    return {.offset = at, .kind = InKind::param, .param = p, .index = index, .value = value};
}

[[nodiscard]] inline std::vector<In> sorted(std::vector<In> in)
{
    std::ranges::stable_sort(in, {}, &In::offset);
    return in;
}

// --- Renders -------------------------------------------------------------------------------

/// The arpeggiator's settings, its switch at reset (steps.enabled) and the
/// host's tempo at sample 0.
struct Arp
{
    seq::PatternSettings pattern;
    seq::ArpSteps steps = []
    {
        seq::ArpSteps s;
        s.enabled = false;
        return s;
    }();
    seq::ArpClockSettings clock;
    double bpm = 120.0;
};

/// The arpeggiator's settings at their defaults (switched off).
inline Arp arpOff()
{
    return {};
}

struct MidiRender
{
    Buffer out{2, 1};
    std::size_t allocations = 0;
    std::size_t dropped = 0;
    std::size_t guard = 0;
    std::size_t busyAtEnd = 0;
    std::vector<Sent> sent;
    std::vector<Level> levels;
    std::vector<Level> rampAtEnds; ///< Step Velocity's ramp at each block's end
};

/// The prototype, configured by `s`, `arp` and then `configure` (if any),
/// with `seed` for the voices and `routerSeed` for the arpeggiator.
template <typename F>
MidiRender renderMidi(const Settings& settings, const Setup& s, const Arp& arp, std::span<const In> script,
                      const F& configure, std::uint64_t seed = 1, std::uint64_t routerSeed = 1)
{
    auto e = std::make_unique<MidiEngine>(engine::table(), settings, seed, routerSeed);
    e->voices().forEachVoice([&](MidiEngine::Voice& v) { engine::apply(v, s.patch); });
    e->voices().setPolyphony(s.polyphony);
    for (std::uint8_t k = 0; k < 2; ++k)
    {
        e->setImmediately(lib::Param::cutoff, s.patch.cutoff, k);
        e->setImmediately(lib::Param::resonance, s.patch.resonance, k);
    }
    e->configureArp(arp.pattern, arp.steps, arp.clock);
    configure(*e);
    e->prepare({.sampleRate = s.sampleRate, .maxBlockSize = s.maxBlock, .numChannels = 2});
    e->record(std::max<std::size_t>(s.length, 65536));
    std::vector<In> withTempo(script.begin(), script.end());
    withTempo.insert(withTempo.begin(), tempo(0, arp.bpm));
    const auto blocks = engine::intoBlocks(std::span<const In>{withTempo}, s.length, s.hostBlock);
    MidiRender r;
    r.out = Buffer{2, s.length};
    r.rampAtEnds.reserve(blocks.size());
    const auto out = r.out.block();
    {
        const AllocationCounter counter;
        for (std::size_t b = 0; b < blocks.size(); ++b)
        {
            const auto start = b * s.hostBlock;
            e->process(out.subBlock(start, std::min(s.hostBlock, s.length - start)), blocks[b]);
            if (r.rampAtEnds.size() < r.rampAtEnds.capacity())
            {
                const auto now = e->engine().time();
                r.rampAtEnds.push_back({.at = now, .value = e->stepVelocityAt(now)});
            }
        }
        r.allocations = counter.count();
    }
    r.dropped = e->dropped();
    r.guard = e->guardCount();
    for (std::size_t v = 0; v < MidiEngine::Allocator::maxVoices; ++v)
    {
        r.busyAtEnd += e->voices().isBusy(v) ? 1U : 0U;
    }
    r.sent = e->sent();
    r.levels = e->levels();
    return r;
}

inline MidiRender renderMidi(const Settings& settings, const Setup& s, const Arp& arp, std::span<const In> script)
{
    return renderMidi(settings, s, arp, script, [](MidiEngine&) {});
}

/// Task 1's library Synth fed `notes` (absolute samples) directly, the patch
/// as renderMidi()'s.
inline Buffer renderSynthNotes(const Setup& s, std::span<const lib::EngineEvent> notes, std::uint64_t seed = 1)
{
    auto e = std::make_unique<lib::Synth>(engine::table(), seed);
    e->voices().forEachVoice([&](lib::Synth::Voice& v) { engine::apply(v, s.patch); });
    e->voices().setPolyphony(s.polyphony);
    for (std::uint8_t k = 0; k < 2; ++k)
    {
        e->setImmediately(lib::Param::cutoff, s.patch.cutoff, k);
        e->setImmediately(lib::Param::resonance, s.patch.resonance, k);
    }
    e->prepare({.sampleRate = s.sampleRate, .maxBlockSize = s.maxBlock, .numChannels = 2});
    const auto blocks = engine::intoBlocks(notes, s.length, s.hostBlock);
    Buffer out{2, s.length};
    for (std::size_t b = 0; b < blocks.size(); ++b)
    {
        const auto start = b * s.hostBlock;
        e->process(out.block().subBlock(start, std::min(s.hostBlock, s.length - start)), blocks[b]);
    }
    return out;
}

[[nodiscard]] inline lib::EngineEvent noteEvent(std::size_t at, dsp::VoiceEventKind kind, int value, int velocity = 127)
{
    return {
        .offset = at,
        .kind = lib::EventKind::note,
        .note = {.offset = 0, .kind = kind, .value = value, .velocity = velocity},
    };
}

// --- Comparisons ---------------------------------------------------------------------------

[[nodiscard]] inline bool sameSent(const std::vector<Sent>& a, const std::vector<Sent>& b)
{
    if (a.size() != b.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        const auto& x = a[i];
        const auto& y = b[i];
        if (x.at != y.at || x.event.kind != y.event.kind || x.event.value != y.event.value ||
            (x.event.kind == dsp::VoiceEventKind::noteOn && x.event.velocity != y.event.velocity))
        {
            return false;
        }
    }
    return true;
}

[[nodiscard]] inline bool sameLevels(const std::vector<Level>& a, const std::vector<Level>& b)
{
    if (a.size() != b.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        if (a[i].at != b[i].at || std::bit_cast<std::uint32_t>(a[i].value) != std::bit_cast<std::uint32_t>(b[i].value))
        {
            return false;
        }
    }
    return true;
}

/// Note-ons minus note-offs per key the allocator got: keys left above 0
/// are notes that never end (the pedal aside).
[[nodiscard]] inline int openNotes(const std::vector<Sent>& sent)
{
    std::array<int, 128> open{};
    for (const auto& s : sent)
    {
        const auto k = static_cast<std::size_t>(std::clamp(s.event.value, 0, 127));
        if (s.event.kind == dsp::VoiceEventKind::noteOn)
        {
            ++open[k];
        }
        else if (s.event.kind == dsp::VoiceEventKind::noteOff)
        {
            open[k] = 0; // the allocator releases every voice on a key
        }
    }
    int total = 0;
    for (const int o : open)
    {
        total += o;
    }
    return total;
}

/// Energy over [from, to) of both channels.
[[nodiscard]] inline double energyOver(const Buffer& b, std::size_t from, std::size_t to)
{
    return engine::energy(b, from, std::min(to, b.numSamples()));
}

// --- Scripts -------------------------------------------------------------------------------

/// Everything task 2 takes, at random samples: keys (some released by a
/// note-on at velocity 0), the pedal, the bend, Polyphony, Mono Legato, the
/// arpeggiator's switch and settings (fast Time values, so it plays), the
/// tempo, All Notes Off and Reset All Controllers (rarely), and a few of
/// task 1's parameters; then `silence` samples with no input at all; then a
/// last key. `full` adds the rest (M1.8 task 2, stage 2): keys on channels 0
/// to 2, All Sound Off (rarely), Wrap, Step Transpose and Hold, Sync and Time
/// in ms, in place of a quarter of the events.
[[nodiscard]] inline std::vector<In> busyScript(std::uint64_t seed, std::size_t length, std::size_t silence,
                                                bool full = false)
{
    dsp::Random random(seed);
    std::vector<In> e{control(0, Ctl::arpSwitch, 1.0f), control(0, Ctl::arpTime, 24.0f)};
    const auto active = length - silence - 4800;
    for (std::size_t t = 0; t < active;)
    {
        const auto r = random.nextUint32();
        const auto u = random.nextUnipolar();
        const int k = 40 + static_cast<int>((r >> 8U) % 36);
        const auto channel = full ? static_cast<std::uint8_t>((r >> 26U) & 1U) : std::uint8_t{0};
        const auto step = static_cast<std::uint8_t>(r >> 28U);
        if (full && ((r >> 24U) & 3U) == 0)
        {
            switch ((r >> 12U) % 7)
            {
            case 0:
                e.push_back(control(t, Ctl::arpWrap, std::floor(16.99f * u)));
                break;
            case 1:
                e.push_back(control(t, Ctl::stepTranspose, std::floor(24.99f * u) - 12.0f, step));
                break;
            case 2:
                e.push_back(control(t, Ctl::stepHold, u > 0.5f ? 1.0f : 0.0f, step));
                break;
            case 3:
                e.push_back(control(t, Ctl::arpSync, u > 0.3f ? 1.0f : 0.0f));
                break;
            case 4:
                e.push_back(control(t, Ctl::arpTimeMilliseconds, 20.0f + (180.0f * u)));
                break;
            case 5:
                // All Sound Off, rarely; else a key on channel 2.
                e.push_back(u < 0.1f ? cc(t, 120, 0) : key(t, k, 100, 2));
                break;
            default:
                e.push_back(release(t, k, 2));
                break;
            }
            t += 1 + ((r >> 20U) % 400);
            continue;
        }
        switch (r % 32)
        {
        case 0:
        case 1:
        case 2:
        case 3:
        case 4:
        case 5:
        case 6:
            e.push_back(key(t, k, 1 + static_cast<int>((r >> 16U) % 127), channel));
            break;
        case 7:
        case 8:
        case 9:
            e.push_back(release(t, k, channel));
            break;
        case 10:
        case 11:
            e.push_back(key(t, k, 0, channel)); // a note-off as a note-on at velocity 0
            break;
        case 12:
            e.push_back(cc(t, 64, u > 0.5f ? 127 : 0));
            break;
        case 13:
        case 14:
            e.push_back(bend(t, static_cast<int>(16383.0f * u)));
            break;
        case 15:
            e.push_back(control(t, Ctl::polyphony, 1.0f + std::floor(15.99f * u)));
            break;
        case 16:
            e.push_back(control(t, Ctl::monoLegato, u > 0.7f ? 1.0f : 0.0f));
            break;
        case 17:
        case 18:
            e.push_back(control(t, Ctl::arpSwitch, u > 0.3f ? 1.0f : 0.0f));
            break;
        case 19:
            e.push_back(control(t, Ctl::arpMode, std::floor(9.99f * u)));
            break;
        case 20:
            e.push_back(control(t, Ctl::arpGate, u));
            break;
        case 21:
            e.push_back(control(t, Ctl::arpTime, 22.0f + std::floor(7.99f * u)));
            break;
        case 22:
            e.push_back(control(t, Ctl::arpOctave, 1.0f + std::floor(3.99f * u)));
            break;
        case 23:
            e.push_back(control(t, Ctl::arpSwing, 200.0f * u));
            break;
        case 24:
            e.push_back(control(t, Ctl::stepVelocity, std::floor(127.99f * u), static_cast<std::uint8_t>(r >> 28U)));
            break;
        case 25:
            e.push_back(control(t, Ctl::arpVelocity, std::floor(4.99f * u)));
            break;
        case 26:
            e.push_back(tempo(t, 60.0 + (120.0 * static_cast<double>(u))));
            break;
        case 27:
            // All Notes Off and Reset All Controllers, rarely.
            if (u < 0.15f)
            {
                e.push_back((r & 0x100U) != 0 ? cc(t, 123, 0) : cc(t, 121, 0));
            }
            break;
        case 28:
        case 29:
            e.push_back(parameter(t, lib::Param::cutoff, 10.0f * u, static_cast<std::uint8_t>((r >> 4U) & 1U)));
            break;
        default:
            e.push_back(parameter(t, lib::Param::mix, 15.0f * u, static_cast<std::uint8_t>((r >> 4U) & 1U)));
            break;
        }
        t += 1 + ((r >> 20U) % 400);
    }
    e.push_back(cc(active, 123, 0));
    e.push_back(cc(active, 64, 0));
    e.push_back(key(length - 2400, 57));
    e.push_back(release(length - 1200, 57));
    return sorted(std::move(e));
}

} // namespace anoesis::test::midi
