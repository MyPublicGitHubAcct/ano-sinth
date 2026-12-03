// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Rendering helpers for the engine's frame (M1.8 task 1, stage 1; docs/dsp/
// engine-events.md): patches, event scripts in absolute samples, and renders
// through the prototype (EngineCandidate) and through the test assembly it
// must reproduce (LibrarySoloEngine, solo_library_engine.hpp), split into
// host blocks.

#pragma once

#include "engine_candidates.hpp"

#include "../oscillators/oscillator_support.hpp"
#include "../support/allocation_counter.hpp"
#include "../voice/solo_library_engine.hpp"

#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/filters/ladder_filter.hpp>
#include <anoesis/dsp/math/random.hpp>
#include <anoesis/dsp/oscillators/waveform.hpp>
#include <anoesis/dsp/voice/voice.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>

#include <anoesis/test/buffer.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace anoesis::test::engine
{

inline const dsp::MinBlepTable& table()
{
    return anoesis::test::d6::minBlepTable64();
}

/// The voice's patch outside the events (as solo_test.cpp's).
struct Patch
{
    std::array<dsp::Waveform, 4> waves{dsp::Waveform::saw, dsp::Waveform::saw, dsp::Waveform::saw, dsp::Waveform::saw};
    std::array<int, 4> voices{1, 0, 0, 0};
    std::array<float, 4> volume{1.0f, 1.0f, 1.0f, 1.0f};
    std::array<int, 4> semitones{0, 0, 7, 0};
    float detune = 0.0f;
    float stereo = 0.0f;
    bool retrigger = true;
    std::array<float, 2> attack{0.0f, 0.0f};
    std::array<float, 2> decay{0.0f, 0.0f};
    std::array<float, 2> sustain{1.0f, 1.0f};
    std::array<float, 2> release{0.0f, 0.0f};
    std::array<dsp::FilterInput, 2> inputs{dsp::FilterInput::own, dsp::FilterInput::own};
    float cutoff = 5.0f;
    float resonance = 0.0f;
};

inline const Patch initPatch{};
inline const Patch twoParts{.voices = {1, 0, 1, 0}};
inline const Patch pad{
    .voices = {4, 4, 2, 0},
    .detune = 0.3f,
    .retrigger = false,
    .attack = {0.05f, 0.05f},
    .decay = {0.3f, 0.3f},
    .sustain = {0.7f, 0.7f},
    .release = {0.3f, 0.3f},
    .inputs = {dsp::FilterInput::both, dsp::FilterInput::none},
    .cutoff = 2.0f,
    .resonance = 6.0f,
};

template <typename V>
void apply(V& v, const Patch& p)
{
    for (std::size_t s = 0; s < 4; ++s)
    {
        auto& slot = v.slot(s);
        slot.setWaveform(p.waves[s]);
        slot.setVoices(p.voices[s]);
        slot.setDetune(p.detune);
        slot.setStereo(p.stereo);
        slot.setRetrigger(p.retrigger);
        slot.setVolume(p.volume[s]);
        slot.setTuning({.semitones = p.semitones[s]});
    }
    for (std::size_t e = 0; e < 2; ++e)
    {
        auto& env = v.envelope(e);
        env.setAttack(p.attack[e]);
        env.setDecay(p.decay[e]);
        env.setSustain(p.sustain[e]);
        env.setRelease(p.release[e]);
        v.setFilterInput(e, p.inputs[e]);
    }
    v.drift().setDepthCents(1.5f);
}

struct Setup
{
    Patch patch = initPatch;
    std::size_t polyphony = 16;
    std::size_t length = 24000;
    std::size_t hostBlock = 512;
    std::size_t maxBlock = 4096; ///< prepare()'s
    float sampleRate = 48000.0f;
};

struct Render
{
    Buffer out{2, 1};
    std::size_t allocations = 0;
    std::size_t dropped = 0;
    std::size_t guard = 0;
};

/// The events of each host block, their offsets within it.
template <typename Event>
std::vector<std::vector<Event>> intoBlocks(std::span<const Event> events, std::size_t length, std::size_t hostBlock)
{
    std::vector<std::vector<Event>> blocks((length + hostBlock - 1) / hostBlock);
    for (const auto& e : events)
    {
        const auto b = std::min(e.offset / hostBlock, blocks.size() - 1);
        auto moved = e;
        moved.offset -= b * hostBlock;
        blocks[b].push_back(moved);
    }
    return blocks;
}

/// The prototype, configured by `s` and then by `configure` (if any).
template <typename Configure>
Render renderCandidate(const Settings& settings, const Setup& s, std::span<const EngineEvent> events,
                       const Configure& configure)
{
    auto engine = std::make_unique<EngineCandidate>(table(), settings);
    engine->voices().forEachVoice([&](EngineCandidate::Voice& v) { apply(v, s.patch); });
    engine->voices().setPolyphony(s.polyphony);
    for (std::uint8_t k = 0; k < 2; ++k)
    {
        engine->setImmediately(Param::cutoff, s.patch.cutoff, k);
        engine->setImmediately(Param::resonance, s.patch.resonance, k);
    }
    configure(*engine);
    engine->prepare({.sampleRate = s.sampleRate, .maxBlockSize = s.maxBlock, .numChannels = 2});
    const auto blocks = intoBlocks(events, s.length, s.hostBlock);
    Render r;
    r.out = Buffer{2, s.length};
    const auto out = r.out.block();
    const AllocationCounter counter;
    for (std::size_t b = 0; b < blocks.size(); ++b)
    {
        const auto start = b * s.hostBlock;
        engine->process(out.subBlock(start, std::min(s.hostBlock, s.length - start)), blocks[b]);
    }
    r.allocations = counter.count();
    r.dropped = engine->dropped();
    r.guard = engine->guardCount();
    return r;
}

inline Render renderCandidate(const Settings& settings, const Setup& s, std::span<const EngineEvent> events)
{
    return renderCandidate(settings, s, events, [](EngineCandidate&) {});
}

/// The caller-split form: the caller splits each host block at its
/// parameter events and calls set() between the pieces (parametersFirst).
inline Render renderCallerSplit(const Setup& s, std::span<const EngineEvent> events)
{
    auto engine = std::make_unique<EngineCandidate>(table());
    engine->voices().forEachVoice([&](EngineCandidate::Voice& v) { apply(v, s.patch); });
    engine->voices().setPolyphony(s.polyphony);
    for (std::uint8_t k = 0; k < 2; ++k)
    {
        engine->setImmediately(Param::cutoff, s.patch.cutoff, k);
        engine->setImmediately(Param::resonance, s.patch.resonance, k);
    }
    engine->prepare({.sampleRate = s.sampleRate, .maxBlockSize = s.maxBlock, .numChannels = 2});
    const auto blocks = intoBlocks(events, s.length, s.hostBlock);
    Render r;
    r.out = Buffer{2, s.length};
    const auto out = r.out.block();
    std::vector<dsp::VoiceEvent> notes(4096);
    for (std::size_t b = 0; b < blocks.size(); ++b)
    {
        const auto start = b * s.hostBlock;
        const auto n = std::min(s.hostBlock, s.length - start);
        const auto block = out.subBlock(start, n);
        const auto& list = blocks[b];
        std::size_t from = 0;
        std::size_t e = 0;
        while (from < n)
        {
            while (e < list.size() && list[e].kind == EventKind::parameter && list[e].offset <= from)
            {
                engine->set(list[e].param, list[e].value, list[e].index);
                ++e;
            }
            std::size_t count = 0;
            std::size_t to = n;
            while (e < list.size())
            {
                if (list[e].kind == EventKind::parameter)
                {
                    to = std::min(list[e].offset, n);
                    break;
                }
                notes[count] = list[e].note;
                notes[count].offset = std::min(list[e].offset, n) - from;
                ++count;
                ++e;
            }
            engine->render(block.subBlock(from, to - from), std::span{notes}.first(count));
            from = to;
        }
    }
    r.guard = engine->guardCount();
    return r;
}

/// LibrarySoloEngine with the same patch and the events it understands
/// (notes, Mix, Solo, Part select, slot Volume and Pan).
inline Render renderAssembly(const Setup& s, std::span<const EngineEvent> events)
{
    namespace solo = anoesis::test::solo;
    auto engine = std::make_unique<solo::LibrarySoloEngine>(table());
    engine->voices().forEachVoice([&](solo::LibrarySoloEngine::Voice& v) { apply(v, s.patch); });
    engine->voices().setPolyphony(s.polyphony);
    engine->filterKnobs().set(s.patch.cutoff, s.patch.resonance);
    engine->prepare({.sampleRate = s.sampleRate, .maxBlockSize = s.maxBlock, .numChannels = 2});
    std::vector<solo::EngineEvent> converted;
    for (const auto& e : events)
    {
        solo::EngineEvent c{.offset = e.offset};
        if (e.kind == EventKind::note)
        {
            c.kind = solo::EngineEventKind::voice;
            c.voice = e.note;
        }
        else
        {
            c.part = e.index;
            c.value = e.value;
            switch (e.param)
            {
            case Param::mix:
                c.kind = solo::EngineEventKind::mix;
                break;
            case Param::solo:
                c.kind = solo::EngineEventKind::solo;
                break;
            case Param::partSelect:
                c.kind = solo::EngineEventKind::select;
                break;
            case Param::slotVolume:
                c.kind = solo::EngineEventKind::slotVolume;
                break;
            case Param::slotPan:
                c.kind = solo::EngineEventKind::slotPan;
                break;
            default:
                continue; // not the assembly's
            }
        }
        converted.push_back(c);
    }
    const auto blocks = intoBlocks(std::span<const solo::EngineEvent>{converted}, s.length, s.hostBlock);
    Render r;
    r.out = Buffer{2, s.length};
    const auto out = r.out.block();
    for (std::size_t b = 0; b < blocks.size(); ++b)
    {
        const auto start = b * s.hostBlock;
        engine->process(out.subBlock(start, std::min(s.hostBlock, s.length - start)), blocks[b]);
    }
    return r;
}

// --- Comparisons ---------------------------------------------------------------------------

[[nodiscard]] inline bool sameBits(const Buffer& a, const Buffer& b)
{
    if (a.numSamples() != b.numSamples())
    {
        return false;
    }
    for (std::size_t c = 0; c < 2; ++c)
    {
        for (std::size_t i = 0; i < a.numSamples(); ++i)
        {
            if (std::bit_cast<std::uint32_t>(a.channel(c)[i]) != std::bit_cast<std::uint32_t>(b.channel(c)[i]))
            {
                return false;
            }
        }
    }
    return true;
}

[[nodiscard]] inline float maxAbsDifference(const Buffer& a, const Buffer& b)
{
    float worst = 0.0f;
    for (std::size_t c = 0; c < 2; ++c)
    {
        for (std::size_t i = 0; i < a.numSamples(); ++i)
        {
            worst = std::max(worst, std::abs(a.channel(c)[i] - b.channel(c)[i]));
        }
    }
    return worst;
}

[[nodiscard]] inline double energy(const Buffer& b, std::size_t from = 0, std::size_t to = 0)
{
    to = to == 0 ? b.numSamples() : to;
    double e = 0.0;
    for (std::size_t c = 0; c < 2; ++c)
    {
        for (std::size_t i = from; i < to; ++i)
        {
            e += static_cast<double>(b.channel(c)[i]) * b.channel(c)[i];
        }
    }
    return e;
}

/// The difference's energy over [from, to), dB re the reference's there
/// (-inf as -999 when identical).
[[nodiscard]] inline double differenceDb(const Buffer& candidate, const Buffer& reference, std::size_t from = 0,
                                         std::size_t to = 0)
{
    to = to == 0 ? reference.numSamples() : to;
    double d = 0.0;
    for (std::size_t c = 0; c < 2; ++c)
    {
        for (std::size_t i = from; i < to; ++i)
        {
            const double x = static_cast<double>(candidate.channel(c)[i]) - reference.channel(c)[i];
            d += x * x;
        }
    }
    const double r = energy(reference, from, to);
    if (d <= 0.0)
    {
        return -999.0;
    }
    return 10.0 * std::log10(d / std::max(r, 1e-30));
}

// --- Scripts -------------------------------------------------------------------------------

[[nodiscard]] inline std::vector<EngineEvent> sorted(std::vector<EngineEvent> events)
{
    std::ranges::stable_sort(events, {}, &EngineEvent::offset);
    return events;
}

/// The assembly's events only (notes, Mix, Solo, Part select, slot Volume and
/// Pan), with steals, a chord, Solo flipped mid-note and knobs during their
/// own ramps.
[[nodiscard]] inline std::vector<EngineEvent> assemblyScript()
{
    return sorted({
        noteOn(0, 48),
        noteOn(0, 55),
        param(0, Param::mix, 12.0f, 1),
        noteOn(301, 60),
        param(1003, Param::slotVolume, 0.4f, 0),
        param(1500, Param::slotPan, -0.7f, 2),
        param(1510, Param::slotVolume, 1.0f, 0),
        noteOn(2400, 64),
        param(2400, Param::solo, 1.0f),
        param(3000, Param::partSelect, 0.0f, 1),
        param(3100, Param::mix, 3.0f, 0),
        noteOff(5000, 48),
        noteOn(5001, 67),
        param(6000, Param::solo, 0.0f),
        param(6100, Param::mix, 15.0f, 0),
        noteOff(9000, 55),
        noteOff(9000, 60),
        noteOff(9001, 64),
        noteOff(12000, 67),
        noteOn(15000, 50),
        noteOff(18000, 50),
    });
}

/// Every parameter the frame takes, moved at random samples among random
/// notes, then `silence` samples with no event at all, then a last note.
[[nodiscard]] inline std::vector<EngineEvent> busyScript(std::uint64_t seed, std::size_t length, std::size_t silence)
{
    dsp::Random random(seed);
    std::vector<EngineEvent> e{
        param(0, Param::slotVoices, 3.0f, 1),
        param(0, Param::filterInput, 2.0f, 0),
    };
    const auto active = length - silence - 4800;
    for (std::size_t t = 0; t < active;)
    {
        const auto r = random.nextUint32();
        const auto at = t;
        const auto u = random.nextUnipolar();
        switch (r % 16)
        {
        case 0:
        case 1:
            e.push_back(noteOn(at, 36 + static_cast<int>((r >> 8U) % 48), 1 + static_cast<int>((r >> 16U) % 127)));
            break;
        case 2:
            e.push_back(noteOff(at, 36 + static_cast<int>((r >> 8U) % 48)));
            break;
        case 3:
            e.push_back(param(at, Param::cutoff, 10.0f * u, static_cast<std::uint8_t>((r >> 4U) & 1U)));
            break;
        case 4:
            e.push_back(param(at, Param::resonance, 8.0f * u, static_cast<std::uint8_t>((r >> 4U) & 1U)));
            break;
        case 5:
            e.push_back(param(at, Param::controlCutoff, 10.0f * u));
            break;
        case 6:
            e.push_back(param(at, Param::mix, 15.0f * u, static_cast<std::uint8_t>((r >> 4U) & 1U)));
            break;
        case 7:
            e.push_back(param(at, Param::slotVolume, u, static_cast<std::uint8_t>((r >> 4U) & 3U)));
            break;
        case 8:
            e.push_back(param(at, Param::slotPan, (2.0f * u) - 1.0f, static_cast<std::uint8_t>((r >> 4U) & 3U)));
            break;
        case 9:
            e.push_back(param(at, Param::slotDetune, u, static_cast<std::uint8_t>((r >> 4U) & 3U)));
            break;
        case 10:
            e.push_back(param(at, Param::ampAttack, 0.05f * u, static_cast<std::uint8_t>((r >> 4U) & 1U)));
            break;
        case 11:
            e.push_back(param(at, Param::ampSustain, u, static_cast<std::uint8_t>((r >> 4U) & 1U)));
            break;
        case 12:
            e.push_back(param(at, Param::mainVolume, 2.0f * u));
            break;
        case 13:
            e.push_back(param(at, Param::solo, u > 0.5f ? 1.0f : 0.0f));
            e.push_back(param(at, Param::partSelect, 0.0f, static_cast<std::uint8_t>((r >> 4U) & 1U)));
            break;
        case 14:
            e.push_back(param(at, Param::filterDrive, 1.0f + (3.0f * u), static_cast<std::uint8_t>((r >> 4U) & 1U)));
            break;
        default:
            e.push_back(param(at, Param::slotFine, u - 0.5f, static_cast<std::uint8_t>((r >> 4U) & 3U)));
            break;
        }
        t += 1 + ((r >> 20U) % 700);
    }
    for (int k = 36; k < 84; ++k)
    {
        e.push_back(noteOff(active, k));
    }
    e.push_back(noteOn(length - 2400, 57));
    e.push_back(param(length - 2400, Param::cutoff, 7.0f, 0));
    e.push_back(noteOff(length - 1200, 57));
    return sorted(std::move(e));
}

} // namespace anoesis::test::engine
