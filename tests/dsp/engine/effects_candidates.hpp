// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The master effects in the engine (M1.8 task 4, stage 1; docs/dsp/
// engine-effects.md): effects::MasterEffects after task 3's prototype
// (StateEngine, whose own Main Volume stays at 1) and before Main Volume, the
// meter and the guard. Every candidate is a setting. With every effect off it
// is StateEngine, to the bit (tested).
//
// The axes and their candidates (the expected recommendation first):
//
// - Split, what an effect's event or a modulated grid point splits:
//   * perEffect: that effect's block alone (the output doesn't depend on it);
//   * chain: every effect's.
// - Reach, how a modulated knob follows the grid:
//   * ramp: a 32-sample ramp to each grid point's value (M1.5's rule, as Pan);
//   * retarget: the effect's own 10 ms ramp, aimed again at each grid point.
// - Skip, the chain at rest:
//   * none: every effect that is on runs, silence included (M1.7);
//   * grid: asleep from an absolute 64-sample point where every effect is at
//     rest until the first sample that isn't 0 or an effect's event;
//   * block: not run for a silent host block that starts at rest.
// - The sources' rules: global_sources.hpp.

#pragma once

#include "effect_internals.hpp"
#include "global_sources.hpp"
#include "state_candidates.hpp"

#include <anoesis/dsp/control/host_tempo.hpp>
#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/denormals.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/effects/chorus.hpp>
#include <anoesis/dsp/effects/compressor.hpp>
#include <anoesis/dsp/effects/delay.hpp>
#include <anoesis/dsp/effects/distortion.hpp>
#include <anoesis/dsp/effects/effects_chain.hpp>
#include <anoesis/dsp/effects/eq.hpp>
#include <anoesis/dsp/effects/phaser.hpp>
#include <anoesis/dsp/effects/reverb.hpp>
#include <anoesis/dsp/oscillators/min_blep.hpp>
#include <anoesis/dsp/output/main_volume.hpp>
#include <anoesis/dsp/output/output_guard.hpp>
#include <anoesis/dsp/output/peak_meter.hpp>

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

namespace effects = anoesis::dsp::effects;

/// The effects' parameters in library units, effect by effect in the chain's
/// order.
enum class FxParam : std::uint8_t
{
    distortionOn,
    distortionType,   ///< effects::DistortionType as a number
    distortionAmount, ///< 0-10
    distortionMix,
    phaserOn,
    phaserCenter, ///< 0-10
    phaserSpread,
    phaserOffset,
    phaserWidth,
    phaserFeedback,
    phaserLfoGain,
    phaserLfoTime, ///< an index into dsp::syncNoteValues (always synced)
    phaserMix,
    chorusOn,
    chorusDelay, ///< ms
    chorusDepth,
    chorusRate, ///< Hz
    chorusFeedback,
    chorusDual,
    chorusWidth,
    chorusMix,
    eqOn,
    eqBass,            ///< dB
    eqBassFrequency,   ///< Hz
    eqTreble,          ///< dB
    eqTrebleFrequency, ///< Hz
    eqTwoPole,
    reverbOn,
    reverbSize,
    reverbDamp,
    reverbPredelay, ///< ms
    reverbWidth,
    reverbMix,
    delayOn,
    delaySync,
    delaySyncTime, ///< channel: an index into effects::delaySyncNoteValues
    delayTime,     ///< channel: seconds, with Sync off
    delayFeedback,
    delayPingPong,
    delaySpread,
    delayWidth,
    delayLowCut,
    delayHighCut,
    delaySmear,
    delayMix,
    compressorOn,
    compressorThreshold, ///< dB
    compressorRatio,
    compressorAttack,  ///< s
    compressorRelease, ///< s
    count,
};

inline constexpr std::size_t effectCount = effects::MasterEffects::size;

/// Where each effect's parameters start.
inline constexpr std::array firstParams{
    FxParam::distortionOn, FxParam::phaserOn, FxParam::chorusOn,     FxParam::eqOn,
    FxParam::reverbOn,     FxParam::delayOn,  FxParam::compressorOn, FxParam::count,
};

[[nodiscard]] constexpr std::size_t effectOf(FxParam p) noexcept
{
    std::size_t e = 0;
    while (e + 1 < effectCount && p >= firstParams[e + 1])
    {
        ++e;
    }
    return e;
}

enum class Split : std::uint8_t
{
    perEffect,
    chain,
};

enum class Reach : std::uint8_t
{
    ramp,
    retarget,
};

enum class Skip : std::uint8_t
{
    none,
    grid,
    block,
};

struct Settings
{
    Split split = Split::perEffect;
    Reach reach = Reach::ramp;
    Skip skip = Skip::none;
    SourceRules sources;
};

/// One of task 3's inputs, or an effect's parameter.
struct FxIn
{
    std::size_t offset = 0;
    bool isEffect = false;
    StateIn state{};
    FxParam param = FxParam::count;
    std::uint8_t index = 0;
    float value = 0.0f;
};

/// The effects' parameters that aren't a setter's value: what the tempo
/// turns into a rate and two times.
struct TempoKnobs
{
    std::size_t phaserTime = 12;
    bool delaySync = true;
    std::array<std::size_t, 2> delaySyncTimes{8, 8};
    std::array<float, 2> delaySeconds{0.25f, 0.25f};
    double sampleRate = 48000.0;
};

class EffectsEngine
{
public:
    EffectsEngine(const dsp::MinBlepTable& table, const Settings& s, std::uint64_t seed = 1,
                  std::uint64_t routerSeed = 1)
        : settings(s),
          inner(std::make_unique<state::StateEngine>(table, state::defaultSettings, seed, routerSeed)),
          sources(std::make_unique<GlobalSources>(s.sources, seed)),
          chain(std::make_unique<effects::MasterEffects>())
    {
        for (auto& k : knobs)
        {
            k.setRampTime(0.01f);
        }
        apply(FxParam::distortionAmount, 0.0f, 0, true);
        apply(FxParam::phaserCenter, 5.0f, 0, true);
        takeTempo(true);
    }

    [[nodiscard]] state::StateEngine& voices() noexcept
    {
        return *inner;
    }
    [[nodiscard]] GlobalSources& globals() noexcept
    {
        return *sources;
    }
    [[nodiscard]] effects::MasterEffects& master() noexcept
    {
        return *chain;
    }
    [[nodiscard]] const dsp::StereoPeakMeter& meter() const noexcept
    {
        return peakMeter;
    }
    [[nodiscard]] std::size_t guardCount() const noexcept
    {
        return guard.count() + inner->engine().guardCount();
    }
    /// Distortion Amount and the phaser's CenterFreq as the effects have them.
    [[nodiscard]] float amountNow() noexcept
    {
        return amountRamp(chain->get<0>()).currentValue();
    }
    [[nodiscard]] float centerNow() noexcept
    {
        return centerRamp(chain->get<1>()).currentValue();
    }
    /// Samples the chain wasn't run for (Skip).
    [[nodiscard]] std::size_t skipped() const noexcept
    {
        return skippedSamples;
    }
    /// Whether no voice sounds and no effect has anything left.
    [[nodiscard]] bool isAtRest() const noexcept
    {
        return inner->voices().activeNotes() == 0 && chain->isAtRest();
    }

    void setPatch(const mod::Slots& slots)
    {
        inner->setPatch(slots);
        sources->setSlots(slots);
    }
    /// An effect's parameter outside process().
    void setImmediately(FxParam p, float value, std::uint8_t index = 0)
    {
        apply(p, value, index, true);
    }
    void mainVolumeImmediately(float gain)
    {
        volume.setGainImmediately(gain);
    }

    void prepare(const dsp::ProcessSpec& spec)
    {
        inner->prepare(spec);
        sources->prepare(spec);
        for (std::size_t p = 0; p < 2; ++p)
        {
            const auto& e = inner->voices().voice(0).envelope(p);
            sources->setAmp(p, {
                                   .attack = e.attackSeconds(),
                                   .decay = e.decaySeconds(),
                                   .sustain = e.sustainLevel(),
                                   .release = e.releaseSeconds(),
                               });
        }
        for (auto& k : knobs)
        {
            k.prepare(spec);
        }
        timing.sampleRate = static_cast<double>(spec.sampleRate);
        takeTempo(true);
        chain->prepare(spec);
        volume.prepare(spec);
        peakMeter.prepare(spec);
        guard.prepare(spec);
        clock = 0;
    }

    void process(const dsp::AudioBlock& out, std::span<const FxIn> events)
    {
        const dsp::ScopedFlushDenormals noDenormals;
        const auto n = out.numSamples();
        stateEvents.clear();
        effectEvents.clear();
        volumeEvents.clear();
        timeline.clear();
        for (const auto& e : events)
        {
            take(e, n);
        }
        inner->engine().record(65536);
        inner->process(out, stateEvents);
        runSources(n);
        if (settings.skip == Skip::none)
        {
            runChain(out, 0, n);
        }
        else
        {
            runOrSleep(out);
        }
        finishEvents();
        runOutput(out);
        clock += n;
    }

private:
    /// An effect's parameter or the tempo, at its sample.
    struct EffectEvent
    {
        std::size_t at = 0;
        bool isTempo = false;
        FxParam param = FxParam::count;
        std::uint8_t index = 0;
        float value = 0.0f;
        double bpm = 120.0;
    };
    /// What the sources are told, by sample, then the state's events, Step
    /// Velocity's values and the notes.
    struct Told
    {
        std::uint64_t at = 0;
        std::size_t order = 0;
        const StateIn* state = nullptr;
        const midi::Level* level = nullptr;
        const dsp::VoiceEvent* note = nullptr;
    };

    void take(const FxIn& e, std::size_t n)
    {
        const auto at = std::min(e.offset, n);
        if (e.isEffect)
        {
            effectEvents.push_back({.at = at, .param = e.param, .index = e.index, .value = e.value});
            return;
        }
        auto in = e.state;
        in.offset = e.offset;
        in.in.offset = e.offset;
        if (in.kind == StateKind::input && in.in.kind == midi::InKind::param && in.in.param == lib::Param::mainVolume)
        {
            volumeEvents.push_back(in);
            return;
        }
        if (in.kind == StateKind::input && in.in.kind == midi::InKind::tempo)
        {
            effectEvents.push_back({.at = at, .isTempo = true, .bpm = in.in.bpm});
        }
        stateEvents.push_back(in);
    }

    /// The sources over the block: each grid point's values, after its events.
    void runSources(std::size_t n)
    {
        for (const auto& e : stateEvents)
        {
            timeline.push_back({.at = clock + std::min(e.offset, n), .order = timeline.size(), .state = &e});
        }
        for (const auto& e : inner->engine().levels())
        {
            timeline.push_back({.at = e.at, .order = timeline.size(), .level = &e});
        }
        for (const auto& e : inner->engine().sent())
        {
            timeline.push_back({.at = e.at, .order = timeline.size(), .note = &e.event});
        }
        std::ranges::sort(timeline,
                          [](const Told& a, const Told& b) { return a.at != b.at ? a.at < b.at : a.order < b.order; });
        grid.clear();
        isOn = {};
        std::size_t next = 0;
        const auto tellTo = [&](std::uint64_t to)
        {
            for (; next < timeline.size() && timeline[next].at <= to; ++next)
            {
                const auto& t = timeline[next];
                sources->advance(t.at);
                if (t.state != nullptr)
                {
                    sources->onState(*t.state);
                }
                else if (t.level != nullptr)
                {
                    sources->onStepVelocity(t.level->channel, t.level->value);
                }
                else
                {
                    sources->onNote(*t.note);
                }
            }
            sources->advance(to);
        };
        for (auto g = (clock + gridSamples - 1) / gridSamples * gridSamples; g < clock + n; g += gridSamples)
        {
            tellTo(g);
            grid.push_back(sources->evaluate());
            for (std::size_t t = 0; t < targetCount; ++t)
            {
                isOn[t] = isOn[t] || grid.back().on[t];
            }
        }
        tellTo(clock + n);
    }

    // --- The chain ---------------------------------------------------------------------------

    [[nodiscard]] static bool concerns(const EffectEvent& e, std::size_t effect)
    {
        return e.isTempo ? effect == 1 || effect == 5 : effectOf(e.param) == effect;
    }
    /// Whether `effect` needs the grid in this block: the first two effects
    /// are the two targets'.
    [[nodiscard]] bool followsGrid(std::size_t effect) const
    {
        return effect < targetCount && (following[effect] || isOn[effect]);
    }
    [[nodiscard]] bool followsGrid() const
    {
        return followsGrid(0) || followsGrid(1);
    }

    void runChain(const dsp::AudioBlock& out, std::size_t from, std::size_t to)
    {
        if (settings.split == Split::perEffect)
        {
            for (std::size_t e = 0; e < effectCount; ++e)
            {
                runEffect(e, out, from, to);
            }
            return;
        }
        while (from < to)
        {
            auto next = to;
            for (std::size_t e = 0; e < effectCount; ++e)
            {
                next = std::min(next, nextSplit(e, from, to));
            }
            for (std::size_t e = 0; e < effectCount; ++e)
            {
                runEffect(e, out, from, next);
            }
            from = next;
        }
    }

    /// The first sample after `from` where `effect` changes.
    [[nodiscard]] std::size_t nextSplit(std::size_t effect, std::size_t from, std::size_t to) const
    {
        for (const auto& e : effectEvents)
        {
            if (concerns(e, effect) && e.at > from)
            {
                to = std::min(to, e.at);
                break;
            }
        }
        if (followsGrid(effect))
        {
            const auto g = ((clock + from) / gridSamples * gridSamples) + gridSamples;
            to = std::min<std::size_t>(to, g - clock);
        }
        return to;
    }

    void runEffect(std::size_t effect, const dsp::AudioBlock& out, std::size_t from, std::size_t to)
    {
        auto& cursor = cursors[effect];
        while (from < to)
        {
            for (; cursor < effectEvents.size() && effectEvents[cursor].at <= from; ++cursor)
            {
                if (concerns(effectEvents[cursor], effect))
                {
                    applyEvent(effectEvents[cursor], effect);
                }
            }
            if (followsGrid(effect) && (clock + from) % gridSamples == 0)
            {
                follow(effect, grid[gridIndex(from)]);
            }
            const auto next = nextSplit(effect, from, to);
            processEffect(effect, out.subBlock(from, next - from));
            if (effect < targetCount)
            {
                knobs[effect].skip(next - from);
            }
            from = next;
        }
    }

    [[nodiscard]] std::size_t gridIndex(std::size_t at) const
    {
        const auto first = (clock + gridSamples - 1) / gridSamples;
        return static_cast<std::size_t>(((clock + at) / gridSamples) - first);
    }

    /// At a grid point: the knob as it stands at the segment's end plus the
    /// sum as it stands now. The effect keeps following until its routes are
    /// gone and the knob has arrived.
    void follow(std::size_t t, const GridValue& g)
    {
        if (!g.on[t] && !following[t])
        {
            return;
        }
        const bool more = g.on[t] || knobs[t].isSmoothing();
        following[t] = more;
        const float value = std::clamp(knobs[t].valueAfter(gridSamples) + g.sums[t], 0.0f, 10.0f);
        if (settings.reach == Reach::retarget)
        {
            t == 0 ? chain->get<0>().setAmount(value) : chain->get<1>().setCenter(value);
            return;
        }
        auto& ramp = t == 0 ? amountRamp(chain->get<0>()) : centerRamp(chain->get<1>());
        ramp.setRampTime(static_cast<float>(static_cast<double>(gridSamples) / timing.sampleRate));
        ramp.setTarget(value);
        ramp.setRampTime(0.01f);
    }

    void processEffect(std::size_t effect, const dsp::AudioBlock& piece)
    {
        switch (effect)
        {
        case 0:
            chain->get<0>().process(piece);
            break;
        case 1:
            chain->get<1>().process(piece);
            break;
        case 2:
            chain->get<2>().process(piece);
            break;
        case 3:
            chain->get<3>().process(piece);
            break;
        case 4:
            chain->get<4>().process(piece);
            break;
        case 5:
            chain->get<5>().process(piece);
            break;
        default:
            chain->get<6>().process(piece);
            break;
        }
    }

    /// The events at the block's end (nothing is left to process them).
    void finishEvents()
    {
        for (std::size_t effect = 0; effect < effectCount; ++effect)
        {
            for (auto c = cursors[effect]; c < effectEvents.size(); ++c)
            {
                if (concerns(effectEvents[c], effect))
                {
                    applyEvent(effectEvents[c], effect);
                }
            }
        }
        cursors = {};
    }

    void applyEvent(const EffectEvent& e, std::size_t effect)
    {
        if (!e.isTempo)
        {
            apply(e.param, e.value, e.index, false);
            return;
        }
        // Both effects that read it see every report, each at its own turn.
        tempos[effect == 1 ? 0 : 1].report(e.bpm);
        effect == 1 ? phaserRate() : delayTimes(false);
    }

    // --- At rest -------------------------------------------------------------------------------

    void runOrSleep(const dsp::AudioBlock& out)
    {
        const auto n = out.numSamples();
        const auto eventAt = effectEvents.empty() ? n : std::min(n, effectEvents.front().at);
        if (settings.skip == Skip::block)
        {
            if (!followsGrid() && eventAt == n && firstSound(out, 0, n) == n && chain->isAtRest())
            {
                skippedSamples += n;
                return;
            }
            runChain(out, 0, n);
            return;
        }
        std::size_t from = 0;
        while (from < n)
        {
            if (asleep)
            {
                auto wake = std::min(n, firstSound(out, from, n));
                for (const auto& e : effectEvents)
                {
                    wake = e.at >= from ? std::min(wake, e.at) : wake;
                }
                wake = followsGrid() ? from : wake;
                skippedSamples += wake - from;
                from = wake;
                asleep = from == n;
                if (from == n)
                {
                    return;
                }
            }
            const auto point = ((clock + from) / 64 * 64) + 64;
            const auto to = std::min<std::size_t>(n, point - clock);
            runChain(out, from, to);
            from = to;
            asleep = clock + to == point && !followsGrid() && chain->isAtRest();
        }
    }

    [[nodiscard]] static std::size_t firstSound(const dsp::AudioBlock& out, std::size_t from, std::size_t to)
    {
        const auto l = out.channel(0);
        const auto r = out.channel(1);
        while (from < to && l[from] <= 0.0f && l[from] >= 0.0f && r[from] <= 0.0f && r[from] >= 0.0f)
        {
            ++from;
        }
        return from;
    }

    // --- The output stage ----------------------------------------------------------------------

    void runOutput(const dsp::AudioBlock& out)
    {
        const auto n = out.numSamples();
        std::size_t from = 0;
        const auto stage = [&](std::size_t to)
        {
            if (to > from)
            {
                const auto piece = out.subBlock(from, to - from);
                volume.process(piece);
                peakMeter.process(piece);
                guard.process(piece);
                from = to;
            }
        };
        for (const auto& e : volumeEvents)
        {
            stage(std::min(e.offset, n));
            volume.setGain(e.in.value);
        }
        stage(n);
    }

    // --- The parameters ------------------------------------------------------------------------

    void phaserRate()
    {
        chain->get<1>().setLfoPhaseIncrement(
            dsp::notePhaseIncrement(dsp::syncNoteValues[timing.phaserTime], tempos[0].bpm(), timing.sampleRate));
    }
    void delayTimes(bool now)
    {
        std::array<float, 2> s{};
        for (std::size_t c = 0; c < 2; ++c)
        {
            s[c] = timing.delaySync ? static_cast<float>(dsp::noteSeconds(
                                          effects::delaySyncNoteValues[timing.delaySyncTimes[c]], tempos[1].bpm()))
                                    : timing.delaySeconds[c];
        }
        auto& d = chain->get<5>();
        now ? d.setTimesImmediately(s[0], s[1]) : d.setTimes(s[0], s[1]);
    }
    void takeTempo(bool now)
    {
        phaserRate();
        delayTimes(now);
    }

    template <typename E>
    using Setter = void (E::*)(float) noexcept;
    template <typename E>
    static void knob(E& e, float v, bool now, Setter<E> ramped, Setter<E> immediately)
    {
        (e.*(now ? immediately : ramped))(v);
    }
    template <typename E>
    static void onOff(E& e, float v, bool now)
    {
        now ? e.setEnabledImmediately(v > 0.5f) : e.setEnabled(v > 0.5f);
    }
    [[nodiscard]] static std::size_t listIndex(float v, std::size_t count)
    {
        return std::min(static_cast<std::size_t>(std::max(v, 0.0f)), count - 1);
    }

    /// A modulated knob: the engine's ramp, and the effect's unless it follows
    /// the grid.
    void modulated(std::size_t t, float v, bool now)
    {
        const float held = std::clamp(v, 0.0f, 10.0f);
        now ? knobs[t].setCurrentAndTarget(held) : knobs[t].setTarget(held);
        if (following[t] && !now)
        {
            return;
        }
        if (t == 0)
        {
            knob(chain->get<0>(), held, now, &effects::Distortion::setAmount,
                 &effects::Distortion::setAmountImmediately);
        }
        else
        {
            knob(chain->get<1>(), held, now, &effects::Phaser::setCenter, &effects::Phaser::setCenterImmediately);
        }
    }

    void apply(FxParam p, float v, std::uint8_t index, bool now)
    {
        auto& m = *chain;
        const auto c = std::min<std::size_t>(index, 1);
        using D = effects::Distortion;
        using P = effects::Phaser;
        using C = effects::Chorus;
        using Q = effects::Equalizer;
        using R = effects::Reverb;
        using L = effects::Delay;
        using K = effects::Compressor;
        switch (p)
        {
        case FxParam::distortionOn:
            onOff(m.get<D>(), v, now);
            break;
        case FxParam::distortionType:
            m.get<D>().setType(static_cast<effects::DistortionType>(listIndex(v, effects::distortionTypeCount)));
            break;
        case FxParam::distortionAmount:
            modulated(0, v, now);
            break;
        case FxParam::distortionMix:
            knob(m.get<D>(), v, now, &D::setDryWet, &D::setDryWetImmediately);
            break;
        case FxParam::phaserOn:
            onOff(m.get<P>(), v, now);
            break;
        case FxParam::phaserCenter:
            modulated(1, v, now);
            break;
        case FxParam::phaserSpread:
            knob(m.get<P>(), v, now, &P::setSpread, &P::setSpreadImmediately);
            break;
        case FxParam::phaserOffset:
            knob(m.get<P>(), v, now, &P::setOffset, &P::setOffsetImmediately);
            break;
        case FxParam::phaserWidth:
            knob(m.get<P>(), v, now, &P::setWidth, &P::setWidthImmediately);
            break;
        case FxParam::phaserFeedback:
            knob(m.get<P>(), v, now, &P::setFeedback, &P::setFeedbackImmediately);
            break;
        case FxParam::phaserLfoGain:
            m.get<P>().setLfoGain(v);
            break;
        case FxParam::phaserLfoTime:
            timing.phaserTime = listIndex(v, dsp::syncNoteValues.size());
            phaserRate();
            break;
        case FxParam::phaserMix:
            knob(m.get<P>(), v, now, &P::setDryWet, &P::setDryWetImmediately);
            break;
        case FxParam::chorusOn:
            onOff(m.get<C>(), v, now);
            break;
        case FxParam::chorusDelay:
            knob(m.get<C>(), v, now, &C::setDelay, &C::setDelayImmediately);
            break;
        case FxParam::chorusDepth:
            knob(m.get<C>(), v, now, &C::setDepth, &C::setDepthImmediately);
            break;
        case FxParam::chorusRate:
            m.get<C>().setRateHz(v);
            break;
        case FxParam::chorusFeedback:
            knob(m.get<C>(), v, now, &C::setFeedback, &C::setFeedbackImmediately);
            break;
        case FxParam::chorusDual:
            now ? m.get<C>().setDualImmediately(v > 0.5f) : m.get<C>().setDual(v > 0.5f);
            break;
        case FxParam::chorusWidth:
            knob(m.get<C>(), v, now, &C::setWidth, &C::setWidthImmediately);
            break;
        case FxParam::chorusMix:
            knob(m.get<C>(), v, now, &C::setDryWet, &C::setDryWetImmediately);
            break;
        case FxParam::eqOn:
            onOff(m.get<Q>(), v, now);
            break;
        case FxParam::eqBass:
            knob(m.get<Q>(), v, now, &Q::setBass, &Q::setBassImmediately);
            break;
        case FxParam::eqBassFrequency:
            knob(m.get<Q>(), v, now, &Q::setBassFrequency, &Q::setBassFrequencyImmediately);
            break;
        case FxParam::eqTreble:
            knob(m.get<Q>(), v, now, &Q::setTreble, &Q::setTrebleImmediately);
            break;
        case FxParam::eqTrebleFrequency:
            knob(m.get<Q>(), v, now, &Q::setTrebleFrequency, &Q::setTrebleFrequencyImmediately);
            break;
        case FxParam::eqTwoPole:
            now ? m.get<Q>().setTwoPoleImmediately(v > 0.5f) : m.get<Q>().setTwoPole(v > 0.5f);
            break;
        case FxParam::reverbOn:
            onOff(m.get<R>(), v, now);
            break;
        case FxParam::reverbSize:
            knob(m.get<R>(), v, now, &R::setSize, &R::setSizeImmediately);
            break;
        case FxParam::reverbDamp:
            knob(m.get<R>(), v, now, &R::setDamp, &R::setDampImmediately);
            break;
        case FxParam::reverbPredelay:
            knob(m.get<R>(), v, now, &R::setPredelay, &R::setPredelayImmediately);
            break;
        case FxParam::reverbWidth:
            knob(m.get<R>(), v, now, &R::setWidth, &R::setWidthImmediately);
            break;
        case FxParam::reverbMix:
            knob(m.get<R>(), v, now, &R::setDryWet, &R::setDryWetImmediately);
            break;
        case FxParam::delayOn:
            onOff(m.get<L>(), v, now);
            break;
        case FxParam::delaySync:
            timing.delaySync = v > 0.5f;
            delayTimes(now);
            break;
        case FxParam::delaySyncTime:
            timing.delaySyncTimes[c] = listIndex(v, effects::delaySyncNoteValues.size());
            delayTimes(now);
            break;
        case FxParam::delayTime:
            timing.delaySeconds[c] = v;
            delayTimes(now);
            break;
        case FxParam::delayFeedback:
            knob(m.get<L>(), v, now, &L::setFeedback, &L::setFeedbackImmediately);
            break;
        case FxParam::delayPingPong:
            now ? m.get<L>().setPingPongImmediately(v > 0.5f) : m.get<L>().setPingPong(v > 0.5f);
            break;
        case FxParam::delaySpread:
            knob(m.get<L>(), v, now, &L::setSpread, &L::setSpreadImmediately);
            break;
        case FxParam::delayWidth:
            knob(m.get<L>(), v, now, &L::setWidth, &L::setWidthImmediately);
            break;
        case FxParam::delayLowCut:
            knob(m.get<L>(), v, now, &L::setLowCut, &L::setLowCutImmediately);
            break;
        case FxParam::delayHighCut:
            knob(m.get<L>(), v, now, &L::setHighCut, &L::setHighCutImmediately);
            break;
        case FxParam::delaySmear:
            knob(m.get<L>(), v, now, &L::setSmear, &L::setSmearImmediately);
            break;
        case FxParam::delayMix:
            knob(m.get<L>(), v, now, &L::setDryWet, &L::setDryWetImmediately);
            break;
        case FxParam::compressorOn:
            onOff(m.get<K>(), v, now);
            break;
        case FxParam::compressorThreshold:
            knob(m.get<K>(), v, now, &K::setThresholdDb, &K::setThresholdDbImmediately);
            break;
        case FxParam::compressorRatio:
            knob(m.get<K>(), v, now, &K::setRatio, &K::setRatioImmediately);
            break;
        case FxParam::compressorAttack:
            m.get<K>().setAttackSeconds(v);
            break;
        case FxParam::compressorRelease:
            m.get<K>().setReleaseSeconds(v);
            break;
        case FxParam::count:
            break;
        }
    }

    Settings settings;
    std::unique_ptr<state::StateEngine> inner;
    std::unique_ptr<GlobalSources> sources;
    std::unique_ptr<effects::MasterEffects> chain;
    TempoKnobs timing;
    std::array<dsp::HostTempo, 2> tempos{};
    std::array<dsp::LinearSmoother, targetCount> knobs{}; ///< Amount and CenterFreq
    std::array<bool, targetCount> following{};
    dsp::MainVolume volume;
    dsp::StereoPeakMeter peakMeter;
    dsp::OutputGuard guard;
    std::uint64_t clock = 0;
    std::vector<StateIn> stateEvents;
    std::vector<StateIn> volumeEvents;
    std::vector<EffectEvent> effectEvents;
    std::vector<Told> timeline;
    std::vector<GridValue> grid;
    std::array<std::size_t, effectCount> cursors{};
    std::array<bool, targetCount> isOn{}; ///< modulated in this block
    bool asleep = false;
    std::size_t skippedSamples = 0;
};

} // namespace anoesis::test::fx
