// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The master effects chain's stage-1 prototype (M1.7 task 8;
// docs/dsp/effects-chain.md). Sylenth1's seven effects are "stacked in
// series. The first effect applied is distortion, followed by the phaser,
// chorus, equalizer, reverb, delay and finally the compressor" (manual
// p. 9), each with a checkbox: "If an effect is turned off, it will stop
// processing and free up CPU time" (p. 20). The effects themselves are the
// library's, built in tasks 1-7, so this prototype is built on them, and its
// axes are only what the chain adds:
//
// - **Structure:** the seven as typed members processed in order (a tuple,
//   each call resolved at compile time), or an array of type-erased slots in
//   order (a virtual call per effect per block, an order that could change
//   at run time).
// - **Latency:** the three oversampled effects add 4.30, 3.18 and 3.18
//   samples while on. Unreported (the host is told 0); the current sum,
//   rounded (changing with the switches); or constant: an oversampled effect
//   switched off is replaced by a delay of its latency in whole samples (4,
//   3, 3), its switch a 10 ms crossfade at the chain between that delayed
//   dry and the effect, so the chain's latency is 10 samples whatever is on.
// - **Silence:** every effect that is on processes every block; or an effect
//   at rest whose input block is exact silence is skipped (its output is
//   then exact silence too), saving its CPU.
//
// And, in Front below, one more axis on the effect prototypes (the library's
// effects own their oversamplers):
//
// - **Domains:** each oversampled effect its own round trip (as built); the
//   phaser and the chorus sharing one 2x domain; or the distortion, the
//   phaser and the chorus sharing one 4x domain.
//
// Defaults are the expected recommendation, listed first. A fresh chain has
// every effect off (the init patch's switches are M1.10's). prepare()
// allocates; nothing else does. Satisfies BlockProcessor.

#pragma once

#include "chorus_candidates.hpp"
#include "distortion_candidates.hpp"
#include "phaser_candidates.hpp"

#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/effects/chorus.hpp>
#include <anoesis/dsp/effects/compressor.hpp>
#include <anoesis/dsp/effects/delay.hpp>
#include <anoesis/dsp/effects/distortion.hpp>
#include <anoesis/dsp/effects/eq.hpp>
#include <anoesis/dsp/effects/phaser.hpp>
#include <anoesis/dsp/effects/reverb.hpp>
#include <anoesis/dsp/resampling/oversampler.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <tuple>
#include <utility>
#include <vector>

namespace anoesis::test::chain
{

namespace dsp = anoesis::dsp;
namespace fx = anoesis::dsp::effects;

/// The seven, in the chain's order.
enum class Effect : std::uint8_t
{
    distortion,
    phaser,
    chorus,
    eq,
    reverb,
    delay,
    compressor,
};

inline constexpr std::size_t numEffects = 7;
/// The first three are oversampled (4x, 2x, 2x), so only they add latency.
inline constexpr std::size_t numOversampled = 3;

enum class Structure : std::uint8_t
{
    typed, ///< a tuple, processed in order, every call resolved at compile time
    slots, ///< an array of type-erased slots, a virtual call each
};

enum class Latency : std::uint8_t
{
    unreported, ///< the host is told 0
    current,    ///< the sum of the on effects' latencies, rounded
    constant,   ///< an off oversampled effect replaced by its latency in whole samples
};

enum class Silence : std::uint8_t
{
    process,    ///< every effect that is on processes every block
    skipAtRest, ///< an effect at rest skips a block of exact silence
};

struct Settings
{
    Structure structure = Structure::typed;
    Latency latency = Latency::unreported;
    Silence silence = Silence::process;
};

/// The switch's crossfade at the chain (Latency::constant), s: the effects'.
inline constexpr float switchSeconds = 0.01f;

/// True when every sample of `block` is exactly zero.
[[nodiscard]] inline bool isSilent(const dsp::AudioBlock& block) noexcept
{
    for (std::size_t c = 0; c < block.numChannels(); ++c)
    {
        for (const float x : block.channel(c))
        {
            if (x > 0.0f || x < 0.0f)
            {
                return false;
            }
        }
    }
    return true;
}

/// An effect behind a virtual interface (Structure::slots).
class Slot
{
public:
    virtual ~Slot() = default;
    Slot(const Slot&) = delete;
    Slot& operator=(const Slot&) = delete;
    Slot(Slot&&) = delete;
    Slot& operator=(Slot&&) = delete;

    virtual void prepare(const dsp::ProcessSpec& spec) = 0;
    virtual void reset() noexcept = 0;
    virtual void process(const dsp::AudioBlock& block) noexcept = 0;
    virtual void setEnabled(bool on) noexcept = 0;
    virtual void setEnabledImmediately(bool on) noexcept = 0;
    [[nodiscard]] virtual bool enabled() const noexcept = 0;
    [[nodiscard]] virtual float latencySamples() const noexcept = 0;
    [[nodiscard]] virtual bool isAtRest() const noexcept = 0;

protected:
    Slot() = default;
};

/// One effect, owned, reachable both directly (Structure::typed) and through
/// its Slot (Structure::slots).
template <typename E>
class SlotOf final : public Slot
{
public:
    E effect;

    void prepare(const dsp::ProcessSpec& spec) override
    {
        effect.prepare(spec);
    }
    void reset() noexcept override
    {
        effect.reset();
    }
    void process(const dsp::AudioBlock& block) noexcept override
    {
        effect.process(block);
    }
    void setEnabled(bool on) noexcept override
    {
        effect.setEnabled(on);
    }
    void setEnabledImmediately(bool on) noexcept override
    {
        effect.setEnabledImmediately(on);
    }
    [[nodiscard]] bool enabled() const noexcept override
    {
        return effect.enabled();
    }
    [[nodiscard]] float latencySamples() const noexcept override
    {
        return effect.latencySamples();
    }
    [[nodiscard]] bool isAtRest() const noexcept override
    {
        return effect.isAtRest();
    }
};

/// The seven library effects in Sylenth1's order, with the candidate
/// structures, latency handling and silence rules. Not copyable or movable
/// (the slots point into it); make one in place.
class Chain
{
public:
    explicit Chain(const Settings& s = {}) noexcept
        : settings(s),
          order{
              &std::get<0>(slots), &std::get<1>(slots), &std::get<2>(slots), &std::get<3>(slots),
              &std::get<4>(slots), &std::get<5>(slots), &std::get<6>(slots),
          }
    {
        for (auto* slot : order)
        {
            slot->setEnabledImmediately(false);
        }
    }
    ~Chain() = default;
    Chain(const Chain&) = delete;
    Chain& operator=(const Chain&) = delete;
    Chain(Chain&&) = delete;
    Chain& operator=(Chain&&) = delete;

    [[nodiscard]] fx::Distortion& distortion() noexcept
    {
        return std::get<0>(slots).effect;
    }
    [[nodiscard]] fx::Phaser& phaser() noexcept
    {
        return std::get<1>(slots).effect;
    }
    [[nodiscard]] fx::Chorus& chorus() noexcept
    {
        return std::get<2>(slots).effect;
    }
    [[nodiscard]] fx::Equalizer& eq() noexcept
    {
        return std::get<3>(slots).effect;
    }
    [[nodiscard]] fx::Reverb& reverb() noexcept
    {
        return std::get<4>(slots).effect;
    }
    [[nodiscard]] fx::Delay& delay() noexcept
    {
        return std::get<5>(slots).effect;
    }
    [[nodiscard]] fx::Compressor& compressor() noexcept
    {
        return std::get<6>(slots).effect;
    }

    /// An effect's switch, from the next sample processed (the caller splits
    /// its block at the switch's sample): a 10 ms crossfade.
    void setEnabled(Effect e, bool on) noexcept
    {
        const auto i = static_cast<std::size_t>(e);
        if (!compensated(i))
        {
            order[i]->setEnabled(on);
            return;
        }
        auto& c = switches[i];
        if (on == c.on)
        {
            return;
        }
        c.on = on;
        if (on)
        {
            order[i]->setEnabledImmediately(true); // fresh if it had stopped
        }
        c.gate.setTarget(on ? 1.0f : 0.0f);
    }

    /// The switch with no crossfade (a preset load, a restored session).
    void setEnabledImmediately(Effect e, bool on) noexcept
    {
        const auto i = static_cast<std::size_t>(e);
        order[i]->setEnabledImmediately(on);
        auto& c = switches[i < numOversampled ? i : 0];
        if (compensated(i))
        {
            c.on = on;
            c.gate.setCurrentAndTarget(on ? 1.0f : 0.0f);
        }
    }

    [[nodiscard]] bool enabled(Effect e) const noexcept
    {
        const auto i = static_cast<std::size_t>(e);
        return compensated(i) ? switches[i].on : order[i]->enabled();
    }

    void prepare(const dsp::ProcessSpec& spec)
    {
        maxBlock = spec.maxBlockSize;
        for (auto* slot : order)
        {
            slot->prepare(spec);
        }
        for (std::size_t i = 0; i < numOversampled; ++i)
        {
            auto& c = switches[i];
            c.gate.setRampTime(switchSeconds);
            c.gate.prepare(spec);
            c.dry.assign(spec.numChannels * spec.maxBlockSize, 0.0f);
            c.delay = static_cast<std::size_t>(std::lround(order[i]->latencySamples()));
        }
        reset();
    }

    void reset() noexcept
    {
        for (auto* slot : order)
        {
            slot->reset();
        }
        for (std::size_t i = 0; i < numOversampled; ++i)
        {
            auto& c = switches[i];
            c.gate.reset();
            for (auto& h : c.history)
            {
                h.fill(0.0f);
            }
            c.write = 0;
            if (compensated(i))
            {
                order[i]->setEnabledImmediately(c.on);
            }
        }
    }

    void process(const dsp::AudioBlock& block) noexcept
    {
        if (settings.structure == Structure::typed)
        {
            std::apply(
                [&](auto&... s)
                {
                    std::size_t i = 0;
                    (runOne(s.effect, i++, block), ...);
                },
                slots);
            return;
        }
        for (std::size_t i = 0; i < numEffects; ++i)
        {
            runOne(*order[i], i, block);
        }
    }

    /// The chain's delay at low frequencies now, in samples: each oversampled
    /// effect's round trip while it is on (Latency::constant: its delay in
    /// whole samples while it is off).
    [[nodiscard]] float latencySamples() const noexcept
    {
        float sum = 0.0f;
        for (std::size_t i = 0; i < numOversampled; ++i)
        {
            if (enabled(static_cast<Effect>(i)))
            {
                sum += order[i]->latencySamples();
            }
            else if (compensated(i))
            {
                sum += static_cast<float>(switches[i].delay);
            }
        }
        return sum;
    }

    /// What the plugin would tell the host, in whole samples.
    [[nodiscard]] std::size_t reportedLatencySamples() const noexcept
    {
        switch (settings.latency)
        {
        case Latency::unreported:
            return 0;
        case Latency::current:
            return static_cast<std::size_t>(std::lround(latencySamples()));
        case Latency::constant:
            break;
        }
        std::size_t sum = 0;
        for (std::size_t i = 0; i < numOversampled; ++i)
        {
            sum += switches[i].delay;
        }
        return sum;
    }

    /// True when silence in gives exact silence out.
    [[nodiscard]] bool isAtRest() const noexcept
    {
        const bool effects = std::ranges::all_of(order, [](const Slot* s) { return s->isAtRest(); });
        if (settings.latency != Latency::constant)
        {
            return effects;
        }
        const auto clear = [](const Switch& c)
        {
            return std::ranges::all_of(
                c.history,
                [](const auto& h) { return std::ranges::all_of(h, [](float x) { return x <= 0.0f && x >= 0.0f; }); });
        };
        return effects && std::ranges::all_of(switches, clear);
    }

private:
    /// A compensated switch: the delayed dry and the gate (Latency::constant).
    struct Switch
    {
        static constexpr std::size_t ring = 8; // a power of two above every delay
        dsp::LinearSmoother gate;
        bool on = false;
        std::size_t delay = 0;
        std::size_t write = 0;
        std::array<std::array<float, ring>, 2> history{};
        std::vector<float> dry;
    };

    [[nodiscard]] bool compensated(std::size_t i) const noexcept
    {
        return settings.latency == Latency::constant && i < numOversampled;
    }

    template <typename P>
    void runOne(P& p, std::size_t i, const dsp::AudioBlock& block) noexcept
    {
        if (compensated(i))
        {
            runCompensated(p, switches[i], block);
            return;
        }
        if (settings.silence == Silence::skipAtRest && p.isAtRest() && isSilent(block))
        {
            return;
        }
        p.process(block);
    }

    template <typename P>
    void runCompensated(P& p, Switch& c, const dsp::AudioBlock& block) noexcept
    {
        const auto n = block.numSamples();
        const auto channels = std::min<std::size_t>(block.numChannels(), 2);
        for (std::size_t ch = 0; ch < channels; ++ch)
        {
            std::ranges::copy(block.channel(ch), c.dry.begin() + static_cast<std::ptrdiff_t>(ch * maxBlock));
        }
        const bool silentGate = !c.on && !c.gate.isSmoothing();
        // The effect runs only while the gate is above 0: a fade-out that
        // ends inside the block ends the effect's block there, or its knobs'
        // ramps would run on to the block's end and the sound when switched
        // on again would depend on the host's blocks (the chorus's finding,
        // effects.md).
        std::size_t live = silentGate ? 0 : n;
        if (!silentGate && !c.on)
        {
            for (std::size_t k = 1; k <= n; ++k)
            {
                if (!(c.gate.valueAfter(k) > 0.0f))
                {
                    live = k - 1;
                    break;
                }
            }
        }
        if (live > 0)
        {
            p.process(block.subBlock(0, live));
        }
        bool stopped = silentGate;
        for (std::size_t i = 0; i < n; ++i)
        {
            const float g = stopped ? 0.0f : c.gate.next();
            if (!stopped && !c.on && !(g > 0.0f))
            {
                stopped = true;
                p.setEnabledImmediately(false); // faded out: starts fresh when switched on
            }
            const std::size_t read = (c.write + Switch::ring - c.delay) & (Switch::ring - 1);
            for (std::size_t ch = 0; ch < channels; ++ch)
            {
                c.history[ch][c.write] = c.dry[(ch * maxBlock) + i];
                const float d = c.history[ch][read];
                const auto out = block.channel(ch);
                out[i] = stopped ? d : ((1.0f - g) * d) + (g * out[i]);
            }
            c.write = (c.write + 1) & (Switch::ring - 1);
        }
    }

    Settings settings;
    std::tuple<SlotOf<fx::Distortion>, SlotOf<fx::Phaser>, SlotOf<fx::Chorus>, SlotOf<fx::Equalizer>,
               SlotOf<fx::Reverb>, SlotOf<fx::Delay>, SlotOf<fx::Compressor>>
        slots;
    std::array<Slot*, numEffects> order;
    std::array<Switch, numOversampled> switches;
    std::size_t maxBlock = 0;
};

// ---------------------------------------------------------------------------
// The oversampled domains, on the effect prototypes (each at its decided
// Settings{} but for its factor).

enum class Domains : std::uint8_t
{
    separate,           ///< each its own round trip: 4x, 2x, 2x (as built)
    sharedPhaserChorus, ///< the distortion's 4x, then one 2x for the phaser and the chorus
    sharedThree,        ///< one 4x for all three
};

/// The chain's first three effects with their oversampling arranged by
/// `Domains`. A shared domain runs while any of its members is on, and
/// crossfades with its input over 10 ms at the host rate as its first member
/// switches on and its last off, as each effect's own switch does.
class Front
{
public:
    explicit Front(Domains d = Domains::separate) noexcept
        : domains(d),
          dist(distortionSettings(d)),
          ph(phaserSettings(d)),
          ch(chorusSettings(d)),
          oversampler(d == Domains::sharedThree ? dsp::OversamplingFactor::four : dsp::OversamplingFactor::two)
    {
        dist.setEnabledImmediately(false);
        ph.setEnabledImmediately(false);
        ch.setEnabledImmediately(false);
    }

    [[nodiscard]] distortion::Distortion& distortion() noexcept
    {
        return dist;
    }
    [[nodiscard]] phaser::Phaser& phaser() noexcept
    {
        return ph;
    }
    [[nodiscard]] chorus::Chorus& chorus() noexcept
    {
        return ch;
    }

    void setEnabled(Effect e, bool on) noexcept
    {
        switch (e)
        {
        case Effect::distortion:
            dist.setEnabled(on);
            break;
        case Effect::phaser:
            ph.setEnabled(on);
            break;
        default:
            ch.setEnabled(on);
            break;
        }
        gate.setTarget(domainOn() ? 1.0f : 0.0f);
    }

    void setEnabledImmediately(Effect e, bool on) noexcept
    {
        switch (e)
        {
        case Effect::distortion:
            dist.setEnabledImmediately(on);
            break;
        case Effect::phaser:
            ph.setEnabledImmediately(on);
            break;
        default:
            ch.setEnabledImmediately(on);
            break;
        }
        gate.setCurrentAndTarget(domainOn() ? 1.0f : 0.0f);
        if (!domainOn())
        {
            running = false;
        }
    }

    void prepare(const dsp::ProcessSpec& spec)
    {
        hostSpec = spec;
        gate.setRampTime(switchSeconds);
        gate.prepare(spec);
        dry.assign(spec.numChannels * spec.maxBlockSize, 0.0f);
        gates.assign(spec.maxBlockSize, 0.0f);
        if (domains == Domains::separate)
        {
            dist.prepare(spec);
            ph.prepare(spec);
            ch.prepare(spec);
        }
        else
        {
            oversampler.prepare(spec);
            const auto inner = oversampler.oversampledSpec();
            dist.prepare(domains == Domains::sharedThree ? inner : spec);
            ph.prepare(inner);
            ch.prepare(inner);
        }
        reset();
    }

    void reset() noexcept
    {
        dist.reset();
        ph.reset();
        ch.reset();
        oversampler.reset();
        gate.reset();
        running = false;
    }

    void process(const dsp::AudioBlock& block) noexcept
    {
        if (domains == Domains::separate)
        {
            dist.process(block);
            ph.process(block);
            ch.process(block);
            return;
        }
        if (domains == Domains::sharedPhaserChorus)
        {
            dist.process(block);
        }
        if (!running)
        {
            if (!domainOn())
            {
                return;
            }
            oversampler.reset();
            running = true;
        }
        const auto n = block.numSamples();
        const auto channels = block.numChannels();
        bool stopped = false;
        for (std::size_t i = 0; i < n; ++i)
        {
            gates[i] = stopped ? 0.0f : gate.next();
            stopped = stopped || (!domainOn() && !(gates[i] > 0.0f));
        }
        for (std::size_t c = 0; c < channels; ++c)
        {
            std::ranges::copy(block.channel(c), dry.begin() + static_cast<std::ptrdiff_t>(c * hostSpec.maxBlockSize));
        }
        const auto inner = oversampler.upsample(block);
        if (domains == Domains::sharedThree)
        {
            dist.process(inner);
        }
        ph.process(inner);
        ch.process(inner);
        oversampler.downsample(block);
        for (std::size_t c = 0; c < channels; ++c)
        {
            const auto out = block.channel(c);
            const float* d = dry.data() + (c * hostSpec.maxBlockSize);
            for (std::size_t i = 0; i < n; ++i)
            {
                out[i] = ((1.0f - gates[i]) * d[i]) + (gates[i] * out[i]);
            }
        }
        if (stopped)
        {
            running = false;
        }
    }

    /// The delay at low frequencies now, in samples.
    [[nodiscard]] float latencySamples() const noexcept
    {
        switch (domains)
        {
        case Domains::separate:
            return (dist.enabled() ? dist.latencySamples() : 0.0f) + (ph.enabled() ? ph.latencySamples() : 0.0f) +
                   (ch.enabled() ? ch.latencySamples() : 0.0f);
        case Domains::sharedPhaserChorus:
            return (dist.enabled() ? dist.latencySamples() : 0.0f) +
                   (ph.enabled() || ch.enabled() ? oversampler.latencySamples() : 0.0f);
        case Domains::sharedThree:
            break;
        }
        return domainOn() ? oversampler.latencySamples() : 0.0f;
    }

private:
    [[nodiscard]] static distortion::Settings distortionSettings(Domains d) noexcept
    {
        distortion::Settings s;
        if (d == Domains::sharedThree)
        {
            s.factor = dsp::OversamplingFactor::none;
        }
        return s;
    }
    [[nodiscard]] static phaser::Settings phaserSettings(Domains d) noexcept
    {
        phaser::Settings s;
        if (d != Domains::separate)
        {
            s.factor = dsp::OversamplingFactor::none;
        }
        return s;
    }
    [[nodiscard]] static chorus::Settings chorusSettings(Domains d) noexcept
    {
        chorus::Settings s;
        if (d != Domains::separate)
        {
            s.factor = dsp::OversamplingFactor::none;
        }
        return s;
    }

    [[nodiscard]] bool domainOn() const noexcept
    {
        const bool shared = ph.enabled() || ch.enabled();
        return domains == Domains::sharedThree ? shared || dist.enabled() : shared;
    }

    Domains domains;
    distortion::Distortion dist;
    phaser::Phaser ph;
    chorus::Chorus ch;
    dsp::Oversampler oversampler;
    dsp::LinearSmoother gate;
    dsp::ProcessSpec hostSpec{};
    std::vector<float> dry;
    std::vector<float> gates;
    bool running = false;
};

} // namespace anoesis::test::chain
