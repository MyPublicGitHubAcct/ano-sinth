// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include <anoesis/dsp/engine/effects_stage.hpp>

#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/effects/chorus.hpp>
#include <anoesis/dsp/effects/compressor.hpp>
#include <anoesis/dsp/effects/delay.hpp>
#include <anoesis/dsp/effects/distortion.hpp>
#include <anoesis/dsp/effects/eq.hpp>
#include <anoesis/dsp/effects/phaser.hpp>
#include <anoesis/dsp/effects/reverb.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace anoesis::dsp::engine
{

namespace
{

constexpr std::size_t phaserIndex = 1;
constexpr std::size_t delayIndex = 5;

[[nodiscard]] bool on(float value) noexcept
{
    return value > 0.5f;
}

[[nodiscard]] std::size_t listIndex(float value, std::size_t count) noexcept
{
    const float held = std::clamp(value, 0.0f, static_cast<float>(count - 1)); // NaN stays
    return held > 0.0f ? static_cast<std::size_t>(held) : 0;
}

template <typename E>
using Setter = void (E::*)(float) noexcept;
template <typename E>
void knob(E& e, float v, bool now, Setter<E> ramped, Setter<E> immediately) noexcept
{
    (e.*(now ? immediately : ramped))(v);
}

template <typename E>
void setSwitch(E& e, float v, bool now) noexcept
{
    now ? e.setEnabledImmediately(on(v)) : e.setEnabled(on(v));
}

/// Whether `e` is effect `effect`'s: its parameter, or the tempo it reads.
[[nodiscard]] bool concerns(const EngineEvent& e, std::size_t effect) noexcept
{
    if (e.kind == EventKind::tempo)
    {
        return effect == phaserIndex || effect == delayIndex;
    }
    return e.kind == EventKind::parameter && isEffectParam(e.param) && effectOf(e.param) == effect;
}

} // namespace

EffectsStage::EffectsStage() noexcept
{
    for (auto& k : knobs)
    {
        k.setRampTime(rampSeconds);
    }
    setImmediately(Param::distortionAmount, 0.0f, 0);
    setImmediately(Param::phaserCenter, 5.0f, 0);
    updatePhaserRate();
    updateDelayTimes(true);
}

void EffectsStage::prepare(const ProcessSpec& spec)
{
    sampleRate = static_cast<double>(spec.sampleRate);
    for (auto& k : knobs)
    {
        k.prepare(spec);
    }
    chain.prepare(spec);
    reset();
}

void EffectsStage::reset() noexcept
{
    // A knob that followed the grid is the effect's own again.
    for (auto& k : knobs)
    {
        k.reset();
    }
    following = {};
    chain.get<0>().setAmountImmediately(knobs[0].targetValue());
    chain.get<1>().setCenterImmediately(knobs[1].targetValue());
    phaserTempo.reset();
    delayTempo.reset();
    updatePhaserRate();
    updateDelayTimes(true);
    chain.reset();
}

void EffectsStage::setImmediately(Param p, float value, std::uint8_t index) noexcept
{
    set(p, value, index, true);
}

void EffectsStage::process(const AudioBlock& out, std::span<const EngineEvent> events, std::size_t base,
                           std::uint64_t time, std::span<const GlobalSums> grid, std::size_t ratio) noexcept
{
    const Chunk c{.out = out, .events = events, .base = base, .time = time, .grid = grid, .ratio = ratio};
    run<0>(c);
    run<1>(c);
    run<2>(c);
    run<3>(c);
    run<4>(c);
    run<5>(c);
    run<6>(c);
}

template <std::size_t I>
bool EffectsStage::followsGrid(const Chunk& c) const noexcept
{
    if constexpr (I < targetCount)
    {
        return following[I] || std::ranges::any_of(c.grid, [](const GlobalSums& g) { return g.on[I]; });
    }
    else
    {
        return false;
    }
}

template <std::size_t I>
void EffectsStage::run(const Chunk& c) noexcept
{
    const auto n = c.out.numSamples();
    const bool onGrid = followsGrid<I>(c);
    std::size_t next = 0;
    std::size_t from = 0;
    while (true)
    {
        auto to = n;
        for (; next < c.events.size(); ++next)
        {
            const auto& e = c.events[next];
            if (!concerns(e, I))
            {
                continue;
            }
            const auto at = eventSample(e, c.base, n, c.ratio);
            if (at > from)
            {
                to = at;
                break;
            }
            apply(e, I);
        }
        if (from >= n)
        {
            break;
        }
        if constexpr (I < targetCount)
        {
            if (onGrid)
            {
                const auto position = static_cast<std::size_t>((c.time + from) % GlobalSources::gridSamples);
                if (position == 0)
                {
                    follow<I>(c.grid[GlobalSources::gridPoints(c.time, from)]);
                }
                to = std::min(to, from + GlobalSources::gridSamples - position);
            }
            knobs[I].skip(to - from);
        }
        chain.get<I>().process(c.out.subBlock(from, to - from));
        from = to;
    }
}

template <std::size_t I>
void EffectsStage::follow(const GlobalSums& g) noexcept
{
    if (!g.on[I] && !following[I])
    {
        return;
    }
    following[I] = g.on[I] || knobs[I].isSmoothing();
    const float value = knobs[I].valueAfter(GlobalSources::gridSamples) + g.sums[I];
    if constexpr (I == 0)
    {
        chain.get<0>().rampAmount(value, GlobalSources::gridSamples);
    }
    else
    {
        chain.get<1>().rampCenter(value, GlobalSources::gridSamples);
    }
}

void EffectsStage::apply(const EngineEvent& e, std::size_t effect) noexcept
{
    if (e.kind == EventKind::parameter)
    {
        set(e.param, e.value, e.index, false);
    }
    else if (effect == phaserIndex)
    {
        phaserTempo.report(e.bpm);
        updatePhaserRate();
    }
    else
    {
        delayTempo.report(e.bpm);
        updateDelayTimes(false);
    }
}

void EffectsStage::updatePhaserRate() noexcept
{
    chain.get<effects::Phaser>().setLfoPhaseIncrement(
        notePhaseIncrement(syncNoteValues[phaserTime], phaserTempo.bpm(), sampleRate));
}

void EffectsStage::updateDelayTimes(bool now) noexcept
{
    auto seconds = delaySeconds;
    for (std::size_t c = 0; c < seconds.size() && delaySync; ++c)
    {
        seconds[c] = static_cast<float>(noteSeconds(effects::delaySyncNoteValues[delaySyncTimes[c]], delayTempo.bpm()));
    }
    auto& d = chain.get<effects::Delay>();
    now ? d.setTimesImmediately(seconds[0], seconds[1]) : d.setTimes(seconds[0], seconds[1]);
}

bool EffectsStage::setKnob(std::size_t target, float value, bool now) noexcept
{
    const float held = std::clamp(value, 0.0f, 10.0f);
    now ? knobs[target].setCurrentAndTarget(held) : knobs[target].setTarget(held);
    return now || !following[target];
}

// --- The parameters --------------------------------------------------------------------------

void EffectsStage::set(Param p, float value, std::uint8_t index, bool now) noexcept
{
    switch (effectOf(p))
    {
    case 0:
        setDistortion(p, value, now);
        break;
    case phaserIndex:
        setPhaser(p, value, now);
        break;
    case 2:
        setChorus(p, value, now);
        break;
    case 3:
        setEq(p, value, now);
        break;
    case 4:
        setReverb(p, value, now);
        break;
    case delayIndex:
        setDelay(p, value, index, now);
        break;
    default:
        setCompressor(p, value, now);
        break;
    }
}

void EffectsStage::setDistortion(Param p, float v, bool now) noexcept
{
    using E = effects::Distortion;
    auto& e = chain.get<E>();
    switch (p)
    {
    case Param::distortionOn:
        setSwitch(e, v, now);
        break;
    case Param::distortionType:
        e.setType(static_cast<effects::DistortionType>(listIndex(v, effects::distortionTypeCount)));
        break;
    case Param::distortionAmount:
        if (setKnob(0, v, now))
        {
            knob(e, v, now, &E::setAmount, &E::setAmountImmediately);
        }
        break;
    case Param::distortionMix:
        knob(e, v, now, &E::setDryWet, &E::setDryWetImmediately);
        break;
    default: // not this effect's
        break;
    }
}

void EffectsStage::setPhaser(Param p, float v, bool now) noexcept
{
    using E = effects::Phaser;
    auto& e = chain.get<E>();
    switch (p)
    {
    case Param::phaserOn:
        setSwitch(e, v, now);
        break;
    case Param::phaserCenter:
        if (setKnob(phaserIndex, v, now))
        {
            knob(e, v, now, &E::setCenter, &E::setCenterImmediately);
        }
        break;
    case Param::phaserSpread:
        knob(e, v, now, &E::setSpread, &E::setSpreadImmediately);
        break;
    case Param::phaserOffset:
        knob(e, v, now, &E::setOffset, &E::setOffsetImmediately);
        break;
    case Param::phaserWidth:
        knob(e, v, now, &E::setWidth, &E::setWidthImmediately);
        break;
    case Param::phaserFeedback:
        knob(e, v, now, &E::setFeedback, &E::setFeedbackImmediately);
        break;
    case Param::phaserLfoGain:
        e.setLfoGain(v);
        break;
    case Param::phaserLfoTime:
        phaserTime = listIndex(v, syncNoteValues.size());
        updatePhaserRate();
        break;
    case Param::phaserMix:
        knob(e, v, now, &E::setDryWet, &E::setDryWetImmediately);
        break;
    default: // not this effect's
        break;
    }
}

void EffectsStage::setChorus(Param p, float v, bool now) noexcept
{
    using E = effects::Chorus;
    auto& e = chain.get<E>();
    switch (p)
    {
    case Param::chorusOn:
        setSwitch(e, v, now);
        break;
    case Param::chorusDelay:
        knob(e, v, now, &E::setDelay, &E::setDelayImmediately);
        break;
    case Param::chorusDepth:
        knob(e, v, now, &E::setDepth, &E::setDepthImmediately);
        break;
    case Param::chorusRate:
        e.setRateHz(v);
        break;
    case Param::chorusFeedback:
        knob(e, v, now, &E::setFeedback, &E::setFeedbackImmediately);
        break;
    case Param::chorusDual:
        now ? e.setDualImmediately(on(v)) : e.setDual(on(v));
        break;
    case Param::chorusWidth:
        knob(e, v, now, &E::setWidth, &E::setWidthImmediately);
        break;
    case Param::chorusMix:
        knob(e, v, now, &E::setDryWet, &E::setDryWetImmediately);
        break;
    default: // not this effect's
        break;
    }
}

void EffectsStage::setEq(Param p, float v, bool now) noexcept
{
    using E = effects::Equalizer;
    auto& e = chain.get<E>();
    switch (p)
    {
    case Param::eqOn:
        setSwitch(e, v, now);
        break;
    case Param::eqBass:
        knob(e, v, now, &E::setBass, &E::setBassImmediately);
        break;
    case Param::eqBassFrequency:
        knob(e, v, now, &E::setBassFrequency, &E::setBassFrequencyImmediately);
        break;
    case Param::eqTreble:
        knob(e, v, now, &E::setTreble, &E::setTrebleImmediately);
        break;
    case Param::eqTrebleFrequency:
        knob(e, v, now, &E::setTrebleFrequency, &E::setTrebleFrequencyImmediately);
        break;
    case Param::eqTwoPole:
        now ? e.setTwoPoleImmediately(on(v)) : e.setTwoPole(on(v));
        break;
    default: // not this effect's
        break;
    }
}

void EffectsStage::setReverb(Param p, float v, bool now) noexcept
{
    using E = effects::Reverb;
    auto& e = chain.get<E>();
    switch (p)
    {
    case Param::reverbOn:
        setSwitch(e, v, now);
        break;
    case Param::reverbSize:
        knob(e, v, now, &E::setSize, &E::setSizeImmediately);
        break;
    case Param::reverbDamp:
        knob(e, v, now, &E::setDamp, &E::setDampImmediately);
        break;
    case Param::reverbPredelay:
        knob(e, v, now, &E::setPredelay, &E::setPredelayImmediately);
        break;
    case Param::reverbWidth:
        knob(e, v, now, &E::setWidth, &E::setWidthImmediately);
        break;
    case Param::reverbMix:
        knob(e, v, now, &E::setDryWet, &E::setDryWetImmediately);
        break;
    default: // not this effect's
        break;
    }
}

void EffectsStage::setDelay(Param p, float v, std::uint8_t index, bool now) noexcept
{
    using E = effects::Delay;
    auto& e = chain.get<E>();
    const auto side = std::min<std::size_t>(index, delaySeconds.size() - 1);
    switch (p)
    {
    case Param::delayOn:
        setSwitch(e, v, now);
        break;
    case Param::delaySync:
        delaySync = on(v);
        updateDelayTimes(now);
        break;
    case Param::delaySyncTime:
        delaySyncTimes[side] = listIndex(v, effects::delaySyncNoteValues.size());
        updateDelayTimes(now);
        break;
    case Param::delayTime:
        delaySeconds[side] = v;
        updateDelayTimes(now);
        break;
    case Param::delayFeedback:
        knob(e, v, now, &E::setFeedback, &E::setFeedbackImmediately);
        break;
    case Param::delayPingPong:
        now ? e.setPingPongImmediately(on(v)) : e.setPingPong(on(v));
        break;
    case Param::delaySpread:
        knob(e, v, now, &E::setSpread, &E::setSpreadImmediately);
        break;
    case Param::delayWidth:
        knob(e, v, now, &E::setWidth, &E::setWidthImmediately);
        break;
    case Param::delayLowCut:
        knob(e, v, now, &E::setLowCut, &E::setLowCutImmediately);
        break;
    case Param::delayHighCut:
        knob(e, v, now, &E::setHighCut, &E::setHighCutImmediately);
        break;
    case Param::delaySmear:
        knob(e, v, now, &E::setSmear, &E::setSmearImmediately);
        break;
    case Param::delayMix:
        knob(e, v, now, &E::setDryWet, &E::setDryWetImmediately);
        break;
    default: // not this effect's
        break;
    }
}

void EffectsStage::setCompressor(Param p, float v, bool now) noexcept
{
    using E = effects::Compressor;
    auto& e = chain.get<E>();
    switch (p)
    {
    case Param::compressorOn:
        setSwitch(e, v, now);
        break;
    case Param::compressorThreshold:
        knob(e, v, now, &E::setThresholdDb, &E::setThresholdDbImmediately);
        break;
    case Param::compressorRatio:
        knob(e, v, now, &E::setRatio, &E::setRatioImmediately);
        break;
    case Param::compressorAttack:
        e.setAttackSeconds(v);
        break;
    case Param::compressorRelease:
        e.setReleaseSeconds(v);
        break;
    default: // not this effect's
        break;
    }
}

} // namespace anoesis::dsp::engine
