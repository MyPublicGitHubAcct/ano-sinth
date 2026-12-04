// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Rendering helpers for the master effects in the engine (M1.8 task 4, stage
// 1; docs/dsp/engine-effects.md): events in absolute samples, renders through
// the prototype (EffectsEngine), and the scripts the tests, the report and
// the benchmark share.

#pragma once

#include "effects_candidates.hpp"
#include "state_support.hpp"

#include <anoesis/dsp/math/random.hpp>
#include <anoesis/dsp/modulation/registry.hpp>
#include <anoesis/dsp/modulation/routing.hpp>

#include <anoesis/test/buffer.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace anoesis::test::fx
{

using engine::Setup;
using mod::Source;
using Dest = mod::Destination;

[[nodiscard]] inline FxIn in(const StateIn& e)
{
    return {.offset = e.offset, .state = e};
}
[[nodiscard]] inline FxIn set(std::size_t at, FxParam p, float value, std::uint8_t index = 0)
{
    return {.offset = at, .isEffect = true, .param = p, .index = index, .value = value};
}
[[nodiscard]] inline FxIn press(std::size_t at, int key, int velocity = 100, std::uint8_t channel = 0)
{
    return in(state::press(at, key, velocity, channel));
}
[[nodiscard]] inline FxIn lift(std::size_t at, int key, std::uint8_t channel = 0)
{
    return in(state::lift(at, key, channel));
}
[[nodiscard]] inline FxIn route(std::size_t at, std::uint8_t slot, Source s, Dest d, float amount)
{
    return in(state::route(at, slot, s, d, amount));
}
[[nodiscard]] inline FxIn param(std::size_t at, lib::Param p, float value, std::uint8_t index = 0)
{
    return in(state::input({.offset = at, .kind = midi::InKind::param, .param = p, .index = index, .value = value}));
}

[[nodiscard]] inline std::vector<FxIn> sorted(std::vector<FxIn> e)
{
    std::ranges::stable_sort(e, {}, &FxIn::offset);
    return e;
}

[[nodiscard]] inline std::vector<FxIn> both(std::vector<FxIn> a, const std::vector<FxIn>& b)
{
    a.insert(a.end(), b.begin(), b.end());
    return sorted(std::move(a));
}

/// Every effect on, every knob somewhere it is heard, from the first sample.
[[nodiscard]] inline std::vector<FxIn> everyEffect()
{
    using P = FxParam;
    return {
        set(0, P::distortionAmount, 4.0f),
        set(0, P::distortionMix, 0.7f),
        set(0, P::phaserCenter, 5.0f),
        set(0, P::phaserSpread, 4.0f),
        set(0, P::phaserFeedback, 0.4f),
        set(0, P::phaserLfoGain, 3.0f),
        set(0, P::phaserMix, 0.5f),
        set(0, P::chorusDelay, 8.0f),
        set(0, P::chorusDepth, 0.5f),
        set(0, P::chorusRate, 0.9f),
        set(0, P::chorusFeedback, 0.3f),
        set(0, P::chorusMix, 0.5f),
        set(0, P::eqBass, 6.0f),
        set(0, P::eqBassFrequency, 120.0f),
        set(0, P::eqTreble, 4.0f),
        set(0, P::eqTrebleFrequency, 6000.0f),
        set(0, P::reverbSize, 0.4f),
        set(0, P::reverbDamp, 0.3f),
        set(0, P::reverbPredelay, 12.0f),
        set(0, P::reverbMix, 0.3f),
        set(0, P::delaySync, 0.0f),
        set(0, P::delayTime, 0.125f, 0),
        set(0, P::delayTime, 0.1875f, 1),
        set(0, P::delayFeedback, 0.4f),
        set(0, P::delayMix, 0.3f),
        set(0, P::compressorThreshold, -14.0f),
        set(0, P::compressorRatio, 4.0f),
        set(0, P::compressorAttack, 0.004f),
        set(0, P::compressorRelease, 0.08f),
        set(0, P::distortionOn, 1.0f),
        set(0, P::phaserOn, 1.0f),
        set(0, P::chorusOn, 1.0f),
        set(0, P::eqOn, 1.0f),
        set(0, P::reverbOn, 1.0f),
        set(0, P::delayOn, 1.0f),
        set(0, P::compressorOn, 1.0f),
    };
}

inline const Settings recommended{};

struct FxRender
{
    Buffer out{2, 1};
    std::size_t dropped = 0;
    std::size_t guard = 0;
    std::size_t skipped = 0;
};

/// The prototype, configured by `s`, `arp` and then `configure`; `each` sees
/// it after every host block, with the samples so far.
template <typename F, typename G>
FxRender renderFx(const Settings& settings, const Setup& s, const midi::Arp& arp, const std::vector<FxIn>& script,
                  const F& configure, const G& each)
{
    auto e = std::make_unique<EffectsEngine>(engine::table(), settings, 1, dsp::voiceSeed(1, 16));
    auto& voices = e->voices();
    voices.voices().forEachVoice([&](state::StateVoice& v) { engine::apply(v, s.patch); });
    voices.voices().setPolyphony(s.polyphony);
    for (std::uint8_t k = 0; k < 2; ++k)
    {
        voices.engine().setImmediately(lib::Param::cutoff, s.patch.cutoff, k);
        voices.engine().setImmediately(lib::Param::resonance, s.patch.resonance, k);
    }
    voices.engine().configureArp(arp.pattern, arp.steps, arp.clock);
    configure(*e);
    e->prepare({.sampleRate = s.sampleRate, .maxBlockSize = s.maxBlock, .numChannels = 2});
    auto withTempo = sorted(script);
    withTempo.insert(withTempo.begin(), in(state::input(midi::tempo(0, arp.bpm))));
    const auto blocks = engine::intoBlocks(std::span<const FxIn>{withTempo}, s.length, s.hostBlock);
    FxRender r;
    r.out = Buffer{2, s.length};
    for (std::size_t b = 0; b < blocks.size(); ++b)
    {
        const auto start = b * s.hostBlock;
        const auto n = std::min(s.hostBlock, s.length - start);
        e->process(r.out.block().subBlock(start, n), blocks[b]);
        each(*e, start + n);
    }
    r.dropped = voices.engine().dropped();
    r.guard = e->guardCount();
    r.skipped = e->skipped();
    return r;
}

inline FxRender renderFx(const Settings& settings, const Setup& s, const std::vector<FxIn>& script,
                         const midi::Arp& arp = midi::arpOff())
{
    return renderFx(settings, s, arp, script, [](EffectsEngine&) {}, [](EffectsEngine&, std::size_t) {});
}

/// Task 3's busy script (notes on three channels, the arpeggiator, routes,
/// knobs, the tempo, a long silence), with routes from every source to the two
/// global destinations coming and going, and every parameter of every effect.
[[nodiscard]] inline std::vector<FxIn> busyFx(std::uint64_t seed, std::size_t length, std::size_t silence)
{
    auto e = everyEffect();
    for (const auto& s : state::busyState(seed, length, silence))
    {
        e.push_back(in(s));
    }
    e.push_back(route(0, 1, Source::lfo1, Dest::phaserFrequency, 3.0f));
    e.push_back(route(0, 11, Source::modWheel, Dest::distortionAmount, 5.0f));
    e.push_back(route(0, 12, Source::keytrack, Dest::phaserFrequency, 8.0f));
    dsp::Random random(seed + 991);
    const auto active = length - silence - 4800;
    constexpr std::array sources{
        Source::velocity, Source::modWheel, Source::keytrack,   Source::ampEnvA,      Source::ampEnvB, Source::modEnv1,
        Source::modEnv2,  Source::lfo1,     Source::aftertouch, Source::stepVelocity, Source::lfo2,
    };
    // The largest value of each parameter, for a value anywhere below it.
    const auto top = [](FxParam p)
    {
        switch (p)
        {
        case FxParam::distortionType:
            return 4.99f;
        case FxParam::phaserLfoTime:
            return 29.0f;
        case FxParam::delaySyncTime:
            return 15.0f;
        case FxParam::chorusDelay:
            return 40.0f;
        case FxParam::reverbPredelay:
            return 60.0f;
        case FxParam::eqBassFrequency:
            return 500.0f;
        case FxParam::eqTrebleFrequency:
            return 12000.0f;
        case FxParam::compressorThreshold:
            return -30.0f;
        case FxParam::compressorRatio:
        case FxParam::distortionAmount:
        case FxParam::phaserCenter:
        case FxParam::phaserSpread:
        case FxParam::phaserOffset:
        case FxParam::phaserLfoGain:
        case FxParam::eqBass:
        case FxParam::eqTreble:
            return 10.0f;
        case FxParam::compressorAttack:
        case FxParam::compressorRelease:
            return 0.2f;
        default:
            return 1.0f;
        }
    };
    for (std::size_t t = 3; t < active;)
    {
        const auto r = random.nextUint32();
        const auto u = random.nextUnipolar();
        if (r % 4 == 0)
        {
            const auto d = (r & 0x100U) != 0 ? Dest::phaserFrequency : Dest::distortionAmount;
            e.push_back(route(t, static_cast<std::uint8_t>(1 + (2 * ((r >> 9U) % 3))),
                              sources[(r >> 12U) % sources.size()], d, 16.0f * (u - 0.5f)));
        }
        else
        {
            const auto p = static_cast<FxParam>((r >> 4U) % static_cast<std::uint32_t>(FxParam::count));
            e.push_back(set(t, p, top(p) * u, static_cast<std::uint8_t>((r >> 20U) & 1U)));
        }
        t += 1 + ((r >> 22U) % 700);
    }
    // Every effect on for the silence, and its tails.
    for (const auto& on : everyEffect())
    {
        auto moved = on;
        moved.offset = active;
        e.push_back(moved);
    }
    return sorted(std::move(e));
}

} // namespace anoesis::test::fx
