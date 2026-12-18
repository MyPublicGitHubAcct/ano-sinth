// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "bench_patches.hpp"

#include "patch_builder.hpp"
#include "render.hpp"

#include <anoesis/dsp/control/lfo.hpp>
#include <anoesis/dsp/effects/compressor.hpp>
#include <anoesis/dsp/effects/distortion.hpp>
#include <anoesis/dsp/filters/ladder_filter.hpp>
#include <anoesis/dsp/modulation/registry.hpp>
#include <anoesis/dsp/oscillators/waveform.hpp>
#include <anoesis/dsp/sequencing/arp_modes.hpp>
#include <anoesis/dsp/voice/voice.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace anoesis::test::render
{

using lib::Param;
using Src = dsp::modulation::Source;
using Dst = dsp::modulation::Destination;
using Patch = PatchBuilder;

namespace
{

BenchPatch make(std::string name, std::string about)
{
    BenchPatch p;
    p.base.name = std::move(name);
    p.base.about = std::move(about);
    return p;
}

/// 16 keys over three octaves: a wide voicing, every key a voice.
std::vector<int> sixteenKeys()
{
    return {36, 43, 48, 52, 55, 59, 60, 62, 64, 67, 69, 71, 72, 74, 76, 79};
}

/// The tests' init patch (engine_support.hpp's initPatch, which every earlier
/// engine baseline played): one saw on A1 and no other slot. The engine as
/// constructed has all four slots at one voice; M1.10 defines the real init
/// patch.
void initVoices(RenderCase& c)
{
    Patch{c}
        .osc(0, dsp::Waveform::saw, 1)
        .osc(1, dsp::Waveform::saw, 0)
        .osc(2, dsp::Waveform::saw, 0)
        .osc(3, dsp::Waveform::saw, 0);
}

/// The pad's voices: four slots of 8 unison voices on both parts, detuned and
/// spread, through both filters, slow envelopes. Every effect off.
void padVoices(RenderCase& c)
{
    Patch{c}
        .osc(0, dsp::Waveform::saw, 8)
        .set(Param::slotDetune, 0.3f, 0)
        .set(Param::slotStereo, 1.0f, 0)
        .osc(1, dsp::Waveform::saw, 8, 0.8f)
        .set(Param::slotNote, 7.0f, 1)
        .set(Param::slotDetune, 0.25f, 1)
        .set(Param::slotStereo, 0.8f, 1)
        .osc(2, dsp::Waveform::pulse, 8, 0.5f)
        .set(Param::slotOctave, 1.0f, 2)
        .set(Param::slotDetune, 0.2f, 2)
        .set(Param::slotStereo, 1.0f, 2)
        .osc(3, dsp::Waveform::triangle, 8, 0.6f)
        .set(Param::slotOctave, -1.0f, 3)
        .set(Param::slotDetune, 0.15f, 3)
        .set(Param::slotStereo, 0.6f, 3)
        .set(Param::filterInput, as(dsp::FilterInput::own), 1)
        .amp(0, 0.3f, 0.5f, 0.8f, 1.5f)
        .amp(1, 0.3f, 0.5f, 0.8f, 1.5f)
        .filter(0, dsp::FilterResponse::lp24, 6.0f, 3.0f)
        .filter(1, dsp::FilterResponse::lp24, 6.5f, 2.0f);
}

/// All seven effects on, at moderate settings.
void everyEffect(RenderCase& c)
{
    Patch{c}
        .set(Param::distortionOn, 1.0f)
        .set(Param::distortionAmount, 4.0f)
        .set(Param::distortionMix, 0.5f)
        .set(Param::phaserOn, 1.0f)
        .set(Param::phaserCenter, 4.0f)
        .set(Param::phaserSpread, 5.0f)
        .set(Param::phaserWidth, 0.8f)
        .set(Param::phaserFeedback, 0.5f)
        .set(Param::phaserLfoGain, 5.0f)
        .set(Param::phaserMix, 0.5f)
        .set(Param::chorusOn, 1.0f)
        .set(Param::chorusDelay, 10.0f)
        .set(Param::chorusDepth, 0.5f)
        .set(Param::chorusRate, 0.7f)
        .set(Param::chorusFeedback, 0.3f)
        .set(Param::chorusDual, 1.0f)
        .set(Param::chorusWidth, 1.0f)
        .set(Param::chorusMix, 0.4f)
        .set(Param::eqOn, 1.0f)
        .set(Param::eqBass, 6.0f)
        .set(Param::eqBassFrequency, 120.0f)
        .set(Param::eqTreble, 4.0f)
        .set(Param::eqTrebleFrequency, 6000.0f)
        .set(Param::reverbOn, 1.0f)
        .set(Param::reverbSize, 0.5f)
        .set(Param::reverbDamp, 0.4f)
        .set(Param::reverbPredelay, 20.0f)
        .set(Param::reverbWidth, 1.0f)
        .set(Param::reverbMix, 0.3f)
        .set(Param::delayOn, 1.0f)
        .set(Param::delaySync, 1.0f)
        .set(Param::delayFeedback, 0.5f)
        .set(Param::delayPingPong, 1.0f)
        .set(Param::delaySpread, 0.5f)
        .set(Param::delayWidth, 1.0f)
        .set(Param::delayLowCut, 0.2f)
        .set(Param::delayHighCut, 0.3f)
        .set(Param::delaySmear, 0.3f)
        .set(Param::delayMix, 0.3f)
        .set(Param::compressorOn, 1.0f)
        .set(Param::compressorThreshold, -18.0f)
        .set(Param::compressorRatio, 4.0f)
        .set(Param::compressorAttack, 0.01f)
        .set(Param::compressorRelease, 0.15f);
}

/// Every one of the 16 slots routed, to per-voice destinations and the LFOs'
/// own rate and gain; both LFOs and both mod envelopes running.
void busyRoutes(RenderCase& c)
{
    Patch{c}
        .modEnv(0, 0.05f, 0.6f, 0.4f, 0.5f)
        .modEnv(1, 0.0f, 0.2f, 0.1f, 0.3f)
        .lfo(0, dsp::LfoWaveform::sine, 6.0f, 5.0f)
        .lfo(1, dsp::LfoWaveform::sampleHold, 5.0f, 6.0f)
        .route(0, Src::modEnv1, Dst::cutoffAB, 4.0f)
        .route(1, Src::modEnv1, Dst::resonanceAB, 2.0f)
        .route(2, Src::modEnv2, Dst::pitchAB, 0.5f)
        .route(3, Src::modEnv2, Dst::phaseAB, 3.0f)
        .route(4, Src::lfo1, Dst::pitchA, 0.3f)
        .route(5, Src::lfo1, Dst::panAB, 4.0f)
        .route(6, Src::lfo2, Dst::cutoffB, 3.0f)
        .route(7, Src::lfo2, Dst::mixAB, -2.0f)
        .route(8, Src::velocity, Dst::volumeAB, 3.0f)
        .route(9, Src::velocity, Dst::lfo1Gain, 2.0f)
        .route(10, Src::modWheel, Dst::cutoffA, 3.0f)
        .route(11, Src::modWheel, Dst::lfo2Rate, 2.0f)
        .route(12, Src::keytrack, Dst::resonanceB, 2.0f)
        .route(13, Src::keytrack, Dst::lfo1Rate, 1.0f)
        .route(14, Src::aftertouch, Dst::volumeA, -2.0f)
        .route(15, Src::aftertouch, Dst::pitchB, 0.2f);
}

/// Host automation of the kind a busy session sends: a filter knob every 32
/// samples, the mod wheel every 64, pressure every 128.
std::vector<Automation> busyAutomation()
{
    const lib::EngineEvent cutoff{.kind = lib::EventKind::parameter, .param = Param::cutoff, .index = 0};
    lib::EngineEvent wheel{.kind = lib::EventKind::midi};
    wheel.midi = {.kind = lib::MidiKind::controller, .channel = 0, .number = 1, .value = 0};
    lib::EngineEvent pressure{.kind = lib::EventKind::midi};
    pressure.midi = {.kind = lib::MidiKind::channelPressure, .channel = 0, .number = 0, .value = 0};
    return {
        {.event = cutoff, .low = 4.0f, .high = 7.0f, .every = 32, .hz = 0.5},
        {.event = wheel, .low = 0.0f, .high = 127.0f, .every = 64, .hz = 0.3},
        {.event = pressure, .low = 0.0f, .high = 127.0f, .every = 128, .hz = 0.7},
    };
}

} // namespace

void appendAutomation(std::span<const Automation> automation, std::size_t start, std::size_t n, double rate,
                      std::vector<lib::EngineEvent>& out)
{
    const auto first = out.size();
    for (const auto& a : automation)
    {
        const auto every = std::max<std::size_t>(a.every, 1);
        for (std::size_t at = ((start + every - 1) / every) * every; at < start + n; at += every)
        {
            const double t = static_cast<double>(at) / rate;
            const double mid = 0.5 * (static_cast<double>(a.low) + static_cast<double>(a.high));
            const double half = 0.5 * (static_cast<double>(a.high) - static_cast<double>(a.low));
            const double v = mid + (half * std::sin(2.0 * std::numbers::pi * a.hz * t));
            auto e = a.event;
            e.offset = at - start;
            if (e.kind == lib::EventKind::parameter)
            {
                e.value = static_cast<float>(v);
            }
            else
            {
                e.midi.value = static_cast<int>(std::lround(v));
            }
            out.push_back(e);
        }
    }
    // An insertion sort: stable, and std::stable_sort allocates its buffer in
    // libstdc++ even for a few events, inside the timed block.
    const auto begin = out.begin() + static_cast<std::ptrdiff_t>(first);
    for (auto it = begin; it != out.end(); ++it)
    {
        std::rotate(std::upper_bound(begin, it, *it, [](const lib::EngineEvent& x, const lib::EngineEvent& y)
                                     { return x.offset < y.offset; }),
                    it, it + 1);
    }
}

std::vector<BenchPatch> benchmarkPatches()
{
    std::vector<BenchPatch> patches;
    {
        auto p = make("init", "the tests' init patch: one saw per note on A1, every effect off");
        initVoices(p.base);
        p.keys = sixteenKeys();
        Patch{p.base}.set(Param::mainVolume, 0.1f);
        patches.push_back(std::move(p));
    }
    {
        auto p = make("pad", "a 16-voice pad: four slots of 8 unison voices on both parts, every effect off");
        padVoices(p.base);
        p.keys = sixteenKeys();
        Patch{p.base}.set(Param::mainVolume, 0.05f);
        patches.push_back(std::move(p));
    }
    {
        auto p = make("arp-bass", "a mono bass through the arpeggiator: 1/16 at 128 BPM over a held chord");
        p.base.bpm = 128.0;
        Patch{p.base}
            .osc(0, dsp::Waveform::saw, 2)
            .set(Param::slotDetune, 0.1f, 0)
            .osc(1, dsp::Waveform::pulse, 1, 0.7f)
            .set(Param::slotOctave, -1.0f, 1)
            .osc(2, dsp::Waveform::saw, 0)
            .osc(3, dsp::Waveform::saw, 0)
            .amp(0, 0.001f, 0.2f, 0.6f, 0.05f)
            .filter(0, dsp::FilterResponse::lp24, 3.5f, 4.0f, 2.0f)
            .modEnv(0, 0.0f, 0.15f, 0.0f, 0.1f)
            .route(0, Src::modEnv1, Dst::cutoffA, 5.0f)
            .set(Param::polyphony, 1.0f)
            .set(Param::monoLegato, 1.0f)
            .set(Param::arpSwitch, 1.0f)
            .set(Param::arpMode, as(dsp::sequencing::ArpMode::up))
            .set(Param::arpOctave, 2.0f)
            .set(Param::arpGate, 0.7f)
            .set(Param::mainVolume, 0.35f);
        p.keys = {36, 39, 43};
        patches.push_back(std::move(p));
    }
    {
        auto p = make("effects", "every effect on at moderate settings, after the init patch's voices");
        initVoices(p.base);
        everyEffect(p.base);
        p.keys = {48, 55, 60, 64};
        Patch{p.base}.set(Param::mainVolume, 0.4f);
        patches.push_back(std::move(p));
    }
    {
        auto p = make("modulation", "busy modulation: all 16 slots routed, both LFOs and mod envelopes, and host "
                                    "automation (a filter knob every 32 samples, the wheel every 64, pressure 128)");
        Patch{p.base}
            .osc(0, dsp::Waveform::saw, 2)
            .set(Param::slotDetune, 0.2f, 0)
            .osc(1, dsp::Waveform::saw, 0)
            .osc(2, dsp::Waveform::pulse, 2, 0.7f)
            .set(Param::slotDetune, 0.15f, 2)
            .osc(3, dsp::Waveform::saw, 0)
            .set(Param::filterInput, as(dsp::FilterInput::own), 1)
            .amp(0, 0.01f, 0.3f, 0.7f, 0.4f)
            .amp(1, 0.01f, 0.3f, 0.7f, 0.4f)
            .filter(0, dsp::FilterResponse::lp24, 5.0f, 3.0f)
            .filter(1, dsp::FilterResponse::bp12, 5.0f, 2.0f);
        busyRoutes(p.base);
        p.keys = sixteenKeys();
        p.automation = busyAutomation();
        Patch{p.base}.set(Param::mainVolume, 0.12f);
        patches.push_back(std::move(p));
    }
    {
        auto p = make("everything", "the ceiling: the pad's voices, busy modulation and every effect");
        padVoices(p.base);
        busyRoutes(p.base);
        everyEffect(p.base);
        p.keys = sixteenKeys();
        p.automation = busyAutomation();
        Patch{p.base}.set(Param::mainVolume, 0.1f);
        patches.push_back(std::move(p));
    }
    {
        // M1.10 task 5 (docs/interop/init-patch.md#as-built): the init patch
        // as decided, at its own Main Volume, with init's 16 keys: what a
        // user's chord costs, three voices under Polyphony 3. The settings are where the table's init patch
        // differs from the engine as constructed: the voicing and the Sync,
        // then the effects' own settings, heard only with an effect on. A
        // value written in hex is what the table's law gives its default (the
        // chorus's Rate, the delay's times, the compressor's ratio and
        // attack), to the bit on every platform. The threshold is the law's
        // own arithmetic, computed: -30 + 30 x 0.6 rounds to -11.999999 as one
        // fused multiply-add (arm64) and to -12 as two roundings (x86-64).
        auto p = make("init-patch", "the init patch as decided: one saw on A1, Polyphony 3, every effect off");
        initVoices(p.base);
        Patch{p.base}
            .set(Param::polyphony, 3.0f)
            .set(Param::arpSync, 0.0f)
            .set(Param::delaySync, 0.0f)
            .set(Param::delaySyncTime, 9.0f, 0)
            .set(Param::delaySyncTime, 9.0f, 1)
            .set(Param::distortionAmount, 5.0f)
            .set(Param::distortionMix, 1.0f)
            .set(Param::phaserSpread, 5.0f)
            .set(Param::phaserFeedback, 0.5f)
            .set(Param::phaserLfoGain, 5.0f)
            .set(Param::phaserLfoTime, 16.0f)
            .set(Param::phaserMix, 0.5f)
            .set(Param::chorusDelay, 16.0f)
            .set(Param::chorusDepth, 0.5f)
            .set(Param::chorusRate, 0x1.c2dd24p-3f)
            .set(Param::chorusFeedback, 0.12f)
            .set(Param::chorusDual, 1.0f)
            .set(Param::chorusWidth, 0.5f)
            .set(Param::chorusMix, 0.6f)
            .set(Param::reverbDamp, 0.5f)
            .set(Param::reverbMix, 0.25f)
            .set(Param::delayTime, 0x1.0270bp-4f, 0)
            .set(Param::delayTime, 0x1.0270bp-4f, 1)
            .set(Param::delayFeedback, 0.3f)
            .set(Param::delayMix, 0.25f)
            .set(Param::compressorThreshold, dsp::effects::compressorThresholdDbFor((-12.0f + 30.0f) / 30.0f))
            .set(Param::compressorRatio, 0x1.00064cp+2f)
            .set(Param::compressorAttack, 0x1.47b5dap-7f);
        p.keys = sixteenKeys();
        patches.push_back(std::move(p));
    }
    return patches;
}

const BenchPatch* findPatch(std::span<const BenchPatch> patches, std::string_view name)
{
    const auto it = std::ranges::find_if(patches, [&](const BenchPatch& p) { return p.base.name == name; });
    return it == patches.end() ? nullptr : &*it;
}

namespace
{

std::vector<BenchRow> rowsAt(std::span<const BenchPatch> patches, std::initializer_list<std::size_t> factors)
{
    std::vector<BenchRow> rows;
    for (const auto factor : factors)
    {
        for (std::size_t i = 0; i < patches.size(); ++i)
        {
            const auto& name = patches[i].base.name;
            rows.push_back({.patch = i, .factor = factor, .notes = 0});
            if (name == "init" || name == "pad")
            {
                rows.push_back({.patch = i, .factor = factor, .notes = 1}); // the first voice
            }
            rows.push_back({.patch = i, .factor = factor, .notes = patches[i].keys.size()});
        }
    }
    return rows;
}

} // namespace

std::vector<BenchRow> baselineRows(std::span<const BenchPatch> patches)
{
    return rowsAt(patches, {1, 2});
}

std::vector<BenchRow> otherFactorRows(std::span<const BenchPatch> patches)
{
    return rowsAt(patches, {4, 8, 16});
}

std::string benchName(const BenchPatch& patch, std::size_t factor, std::size_t notes, std::size_t block)
{
    const auto held = std::min(notes, patch.keys.size());
    return patch.base.name + ", " + std::to_string(held) + " keys, " + std::to_string(factor) + "x x" +
           std::to_string(block);
}

std::vector<BenchPatch> ablations(const BenchPatch& costliest)
{
    std::vector<BenchPatch> out;
    const auto variant = [&](std::string what, auto&& change)
    {
        auto p = costliest;
        p.base.name += ", " + std::move(what);
        change(p);
        out.push_back(std::move(p));
    };
    variant("every effect off",
            [](BenchPatch& p)
            {
                for (const auto on : {
                         Param::distortionOn,
                         Param::phaserOn,
                         Param::chorusOn,
                         Param::eqOn,
                         Param::reverbOn,
                         Param::delayOn,
                         Param::compressorOn,
                     })
                {
                    Patch{p.base}.set(on, 0.0f);
                }
            });
    variant("no routes",
            [](BenchPatch& p)
            {
                for (std::uint8_t slot = 0; slot < 16; ++slot)
                {
                    Patch{p.base}.set(Param::routeAmount, 0.0f, slot);
                }
            });
    variant("no automation", [](BenchPatch& p) { p.automation.clear(); });
    variant("filters bypassed",
            [](BenchPatch& p) { Patch{p.base}.set(Param::filterBypass, 1.0f, 0).set(Param::filterBypass, 1.0f, 1); });
    variant("Warm Drive off", [](BenchPatch& p) { Patch{p.base}.set(Param::warmDrive, 0.0f); });
    variant("slots 12 dB quieter",
            [](BenchPatch& p)
            {
                // The level into the filters, not out of the engine: the
                // filters' Newton solve takes more iterations as it saturates.
                for (const auto& s : std::vector<Setting>{p.base.patch})
                {
                    if (s.param == Param::slotVolume)
                    {
                        Patch{p.base}.set(Param::slotVolume, 0.25f * s.value, s.index);
                    }
                }
                Patch{p.base}.set(Param::mainVolume, 0.4f);
            });
    variant("1 unison voice a slot",
            [](BenchPatch& p)
            {
                for (std::uint8_t s = 0; s < 4; ++s)
                {
                    Patch{p.base}.set(Param::slotVoices, 1.0f, s);
                }
            });
    variant("stereo spread 0",
            [](BenchPatch& p)
            {
                for (std::uint8_t s = 0; s < 4; ++s)
                {
                    Patch{p.base}.set(Param::slotStereo, 0.0f, s);
                }
            });
    variant("sines",
            [](BenchPatch& p)
            {
                for (std::uint8_t s = 0; s < 4; ++s)
                {
                    Patch{p.base}.set(Param::slotWaveform, as(dsp::Waveform::sine), s);
                }
            });
    return out;
}

BenchRun::BenchRun(const BenchPatch& patch, const BenchSettings& settings)
    : engine(std::make_unique<lib::Synth>(minBlepTable(), patch.base.seed)),
      automation(patch.automation),
      out(2, std::max<std::size_t>(settings.block, 1)),
      rate(settings.sampleRate),
      blockSize(std::max<std::size_t>(settings.block, 1))
{
    const auto& c = patch.base;
    engine->setOversampling(settings.factor);
    engine->voices().forEachVoice([&](lib::Synth::Voice& v) { v.drift().setDepthCents(c.driftCents); });
    for (const auto& s : c.patch)
    {
        engine->setImmediately(s.param, s.value, s.index);
    }
    engine->prepare({.sampleRate = static_cast<float>(rate), .maxBlockSize = blockSize, .numChannels = 2});
    // Room for the densest block: automation every sample, plus the keys.
    std::size_t room = patch.keys.size() + 1;
    for (const auto& a : automation)
    {
        room += (blockSize / std::max<std::size_t>(a.every, 1)) + 1;
    }
    events.reserve(room);

    lib::EngineEvent tempo{.kind = lib::EventKind::tempo};
    tempo.bpm = c.bpm;
    events.push_back(tempo);
    const auto held = std::min(settings.notes, patch.keys.size());
    for (std::size_t k = 0; k < held; ++k)
    {
        lib::EngineEvent e{.kind = lib::EventKind::midi};
        e.midi = {.kind = lib::MidiKind::noteOn, .channel = 0, .number = patch.keys[k], .value = 100};
        events.push_back(e);
    }
    appendAutomation(automation, 0, blockSize, rate, events);
    engine->process(out.block(), events);
    time = blockSize;
    const auto warm = static_cast<std::size_t>(std::llround(settings.warmSeconds * rate));
    while (time < warm)
    {
        block();
    }
}

float BenchRun::block()
{
    events.clear();
    appendAutomation(automation, time, blockSize, rate, events);
    engine->process(out.block(), events);
    time += blockSize;
    return out.channel(0)[0];
}

} // namespace anoesis::test::render
