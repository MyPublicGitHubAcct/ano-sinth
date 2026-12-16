// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The phaser's stage-1 candidates (M1.7 task 2; docs/dsp/phaser.md), each as
// a setting of one stereo processor built on the library's Oversampler,
// LinearSmoother and Lfo. Sylenth1's phaser has six stages, CenterFreq,
// Spread, LR Offset, Width, an internal LFO (Rate, Gain), Feedback and
// Dry/Wet, and runs at 2x (manual pp. 6, 23-24). The candidates:
//
// - **The stages:** six first-order allpasses (three notches, one of them the
//   "middle notch") or six second-order ones (six notches), each a TPT
//   (trapezoidal, zero-delay) section.
// - **Spread:** the stages' frequencies spaced evenly in octaves about the
//   centre, 0.2 octaves between neighbours per unit (a placeholder).
// - **The coefficients:** prewarped at the centre (one tan a channel, each
//   stage's g that times its spread ratio: the analog design warped about
//   the centre), prewarped at each stage (g = tan(pi f / fs)) or not
//   (g = pi f / fs),
//   computed every oversampled sample (the log-frequency interpolated between
//   host samples), every host sample (held over its oversampled samples), or
//   every 32 host samples on a grid counted from reset() (interpolated
//   linearly in between, a grid point late).
// - **Feedback:** the chain's output back into its input, k = kMax x Feedback,
//   through a one-sample delay or solved without one (the loop is linear in
//   its input, so u = (x + k b) / (1 - k a)); an optional one-pole highpass
//   in the loop (the changelog's "low frequency and DC offset elimination");
//   a compensation of the wet's level: none, the peak's (1 - k) or the
//   power's sqrt(1 - k^2).
// - **Dry/Wet:** linear, (1 - w) dry + w wet (wet alone is an allpass: no
//   notches), or as depth, (1 - w/2) dry + (w/2) wet (the deepest notches at
//   100%). Mixed inside the oversampled domain (the distortion's finding).
// - **Width:** mid/side on the wet before the mix, or on the output after it.
// - **LR Offset:** the channels' centres apart by 0.1 octaves per unit (a
//   placeholder), split evenly or all on the right.
// - **The LFO:** the library's Lfo at the host rate, sine or triangle, one for
//   both channels; Gain 10 moves the centre by +-5 CenterFreq units (an LFO at
//   Gain 10 is +-0.5, M1.5's scale, times 10).
// - **The switch:** skip or a 10 ms crossfade, as the distortion's.
// - **Ramps:** every knob a 10 ms linear ramp at host samples, or steps.
// - **Denormals:** the states flushed below FLT_MIN every 64 host samples
//   counted from the start (flushGridSamples; once a block until M1.7 task
//   8), or not.
//
// Laws are working hypotheses (the demo measures them in M1.13). Nothing
// allocates after prepare().

#pragma once

#include <anoesis/dsp/control/lfo.hpp>
#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/denormals.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/math/fast_math.hpp>
#include <anoesis/dsp/resampling/oversampler.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

namespace anoesis::test::phaser
{

namespace dsp = anoesis::dsp;

// --- The settings ------------------------------------------------------------------------------

inline constexpr std::size_t numStages = 6;

enum class StageOrder : std::uint8_t
{
    first,  ///< six first-order allpasses: three notches
    second, ///< six second-order allpasses (Q 1): six notches
};

enum class Warp : std::uint8_t
{
    atCenter, ///< g_k = tan(pi f_c / fs) x 2^(stage's octaves): the whole design warped about the centre
    tan,      ///< g_k = tan(pi f_k / fs): each stage's own 90 degree point exact
    linear,   ///< g_k = pi f_k / fs: no tan, sharp near Nyquist
};

enum class Update : std::uint8_t
{
    innerSample, ///< every oversampled sample, the log-frequency interpolated
    hostSample,  ///< every host sample, held over its oversampled samples
    grid,        ///< every gridSamples host samples, interpolated (a grid point late)
};

enum class Loop : std::uint8_t
{
    delayFree, ///< solved: no delay in the loop
    unitDelay, ///< the classic one-sample delay
};

enum class Compensation : std::uint8_t
{
    none,  ///< the wet as it is: up to 1 / (1 - k) at a peak
    peak,  ///< x (1 - k): peaks at 0 dB
    power, ///< x sqrt(1 - k^2): the mean power of a flat input kept
};

enum class MixLaw : std::uint8_t
{
    linear, ///< (1 - w) dry + w wet
    depth,  ///< (1 - w/2) dry + (w/2) wet
};

enum class WidthPlace : std::uint8_t
{
    wet,    ///< mid/side on the wet, before the mix
    output, ///< mid/side on the mixed output
};

enum class OffsetSplit : std::uint8_t
{
    symmetric, ///< left down, right up, half each
    right,     ///< the right up by all of it
};

enum class Switching : std::uint8_t
{
    skip,      ///< off: the input; on: a fresh processor from its sample
    crossfade, ///< a 10 ms linear crossfade between the input and the effect
};

struct Settings
{
    dsp::OversamplingFactor factor = dsp::OversamplingFactor::two;
    StageOrder order = StageOrder::first;
    Warp warp = Warp::atCenter;
    Update update = Update::hostSample;
    Loop loop = Loop::delayFree;
    Compensation compensation = Compensation::none;
    float loopHighpassHz = 30.0f; ///< 0: no highpass in the loop
    float kMax = 0.9f;            ///< k at Feedback 100%
    MixLaw mixLaw = MixLaw::linear;
    WidthPlace widthPlace = WidthPlace::wet;
    OffsetSplit offsetSplit = OffsetSplit::symmetric;
    dsp::LfoWaveform lfoWaveform = dsp::LfoWaveform::sine;
    Switching switching = Switching::crossfade;
    float rampSeconds = 0.01f; ///< every knob's ramp; 0 steps
    bool flushStates = true;
};

// --- The laws ----------------------------------------------------------------------------------

inline constexpr float lowestCenterHz = 20.0f;
/// CenterFreq 0-10 spans 20 Hz to 20 kHz: log2(1000) / 10 octaves per unit.
inline constexpr float centerOctavesPerUnit = 0.99657842846620870f;
inline constexpr float log2LowestCenter = 4.32192809488736235f; // log2(20)
inline constexpr float spreadOctavesPerUnit = 0.2f;
inline constexpr float offsetOctavesPerUnit = 0.1f;
/// The internal LFO at Gain 10 moves the centre by this many CenterFreq units.
inline constexpr float lfoUnitsAtFullGain = 5.0f;
inline constexpr float lowestStageHz = 5.0f;
inline constexpr float highestStageFraction = 0.45f; ///< of the oversampled rate
inline constexpr float secondOrderDamping = 0.5f;    ///< R = 1 / (2Q), Q = 1
inline constexpr std::size_t gridSamples = 32;
inline constexpr float fadeSeconds = 0.01f;

/// log2 of the middle frequency at CenterFreq `units` (0-10; the internal
/// LFO may take it outside).
[[nodiscard]] constexpr float centerLog2(float units) noexcept
{
    return log2LowestCenter + (units * centerOctavesPerUnit);
}

/// CenterFreq's knob value whose middle frequency is `hz`.
[[nodiscard]] inline float centerUnitsFor(double hz) noexcept
{
    return static_cast<float>((std::log2(hz) - static_cast<double>(log2LowestCenter)) /
                              static_cast<double>(centerOctavesPerUnit));
}

/// Stage `k`'s offset from the centre, in octaves, at Spread `s`.
[[nodiscard]] constexpr float stageOctaves(std::size_t k, float s) noexcept
{
    return s * spreadOctavesPerUnit * (static_cast<float>(k) - (0.5f * static_cast<float>(numStages - 1)));
}

/// Channel `c`'s offset from the centre, in octaves, at LR Offset `o`.
[[nodiscard]] constexpr float channelOctaves(OffsetSplit split, std::size_t c, float o) noexcept
{
    const float apart = o * offsetOctavesPerUnit;
    if (split == OffsetSplit::right)
    {
        return c == 1 ? apart : 0.0f;
    }
    return c == 1 ? 0.5f * apart : -0.5f * apart;
}

[[nodiscard]] inline float compensationGain(Compensation c, float k) noexcept
{
    switch (c)
    {
    case Compensation::none:
        return 1.0f;
    case Compensation::peak:
        return 1.0f - k;
    case Compensation::power:
        return std::sqrt(1.0f - (k * k));
    }
    return 1.0f;
}

/// The trapezoidal integrator's gain for a stage at `hz`.
[[nodiscard]] inline float integratorGain(Warp warp, float hz, float innerRate) noexcept
{
    const float hzClamped = std::clamp(hz, lowestStageHz, highestStageFraction * innerRate);
    const float w = std::numbers::pi_v<float> * hzClamped / innerRate;
    return warp == Warp::tan ? std::tan(w) : w;
}

/// One stage's coefficients: for a first-order stage G = g / (1 + g) (and h
/// unused); for a second-order one g and h = 1 / (1 + 2 R g + g^2).
struct Coefficients
{
    float a = 0.0f;
    float b = 0.0f;
};

[[nodiscard]] inline Coefficients coefficientsFor(StageOrder order, float g) noexcept
{
    if (order == StageOrder::first)
    {
        return {.a = g / (1.0f + g), .b = 0.0f};
    }
    return {.a = g, .b = 1.0f / (1.0f + (2.0f * secondOrderDamping * g) + (g * g))};
}

// --- The processor -----------------------------------------------------------------------------

class Phaser
{
public:
    explicit Phaser(const Settings& s = {}) noexcept : settings(s), oversampler(s.factor)
    {
        fade.setCurrentAndTarget(1.0f);
        width.setCurrentAndTarget(1.0f);
        lfo.setGain(0.0f);
    }

    void setCenter(float units) noexcept
    {
        center.setTarget(std::clamp(units, 0.0f, 10.0f));
    }
    void setCenterImmediately(float units) noexcept
    {
        center.setCurrentAndTarget(std::clamp(units, 0.0f, 10.0f));
    }
    void setSpread(float units) noexcept
    {
        spread.setTarget(std::clamp(units, 0.0f, 10.0f));
    }
    void setSpreadImmediately(float units) noexcept
    {
        spread.setCurrentAndTarget(std::clamp(units, 0.0f, 10.0f));
    }
    void setOffset(float units) noexcept
    {
        offset.setTarget(std::clamp(units, -10.0f, 10.0f));
    }
    void setOffsetImmediately(float units) noexcept
    {
        offset.setCurrentAndTarget(std::clamp(units, -10.0f, 10.0f));
    }
    /// Width as a fraction, 0 (mono) to 1.
    void setWidth(float w) noexcept
    {
        width.setTarget(std::clamp(w, 0.0f, 1.0f));
    }
    void setWidthImmediately(float w) noexcept
    {
        width.setCurrentAndTarget(std::clamp(w, 0.0f, 1.0f));
    }
    /// Feedback as a fraction, 0 to 1 (k = kMax x it).
    void setFeedback(float f) noexcept
    {
        feedback.setTarget(std::clamp(f, 0.0f, 1.0f));
    }
    void setFeedbackImmediately(float f) noexcept
    {
        feedback.setCurrentAndTarget(std::clamp(f, 0.0f, 1.0f));
    }
    /// Dry/Wet as a fraction, 0 (dry) to 1.
    void setDryWet(float w) noexcept
    {
        dryWet.setTarget(std::clamp(w, 0.0f, 1.0f));
    }
    void setDryWetImmediately(float w) noexcept
    {
        dryWet.setCurrentAndTarget(std::clamp(w, 0.0f, 1.0f));
    }
    /// The internal LFO's Gain, 0-10 (the Lfo's own 10 ms ramp).
    void setLfoGain(float units) noexcept
    {
        lfo.setGain(std::clamp(units, 0.0f, 10.0f) / 10.0f);
    }
    void setLfoRateHz(float hz) noexcept
    {
        lfo.setFrequency(hz);
    }
    /// A synced rate (notePhaseIncrement()), once per block.
    void setLfoPhaseIncrement(std::uint64_t increment) noexcept
    {
        lfo.setPhaseIncrement(increment);
    }

    /// The on/off switch, at the start of the next process().
    void setEnabled(bool on) noexcept
    {
        if (on == isOn)
        {
            return;
        }
        isOn = on;
        if (settings.switching == Switching::skip)
        {
            running = running && on;
            return;
        }
        fade.setTarget(on ? 1.0f : 0.0f);
    }
    void setEnabledImmediately(bool on) noexcept
    {
        isOn = on;
        fade.setCurrentAndTarget(on ? 1.0f : 0.0f);
        running = running && on;
    }
    [[nodiscard]] bool enabled() const noexcept
    {
        return isOn;
    }

    void prepare(const dsp::ProcessSpec& spec)
    {
        hostSpec = spec;
        oversampler.setFactor(settings.factor);
        oversampler.prepare(spec);
        innerRate = oversampler.oversampledSpec().sampleRate;
        for (auto* s : {&center, &spread, &offset, &width, &feedback, &dryWet})
        {
            s->setRampTime(settings.rampSeconds);
            s->prepare(spec);
        }
        fade.setRampTime(fadeSeconds);
        fade.prepare(spec);
        lfo.setWaveform(settings.lfoWaveform);
        lfo.prepare(spec);
        highpassG = 0.0f;
        if (settings.loopHighpassHz > 0.0f)
        {
            const float g = std::tan(std::numbers::pi_v<float> * settings.loopHighpassHz / innerRate);
            highpassG = g / (1.0f + g);
        }
        dry.assign(std::size_t{2} * spec.maxBlockSize, 0.0f);
        frames.assign(spec.maxBlockSize, Frame{});
        lfoValues.assign(spec.maxBlockSize, 0.0f);
        reset();
    }

    void reset() noexcept
    {
        for (auto* s : {&center, &spread, &offset, &width, &feedback, &dryWet})
        {
            s->reset();
        }
        fade.reset();
        lfo.reset();
        running = false;
        resetState();
    }

    [[nodiscard]] float latencySamples() const noexcept
    {
        return oversampler.latencySamples();
    }

    /// Every state exactly zero: silence in gives silence out.
    [[nodiscard]] bool isAtRest() const noexcept
    {
        if (!oversampler.isAtRest())
        {
            return false;
        }
        for (const auto& ch : channels)
        {
            if (std::fpclassify(ch.loopOut) != FP_ZERO || std::fpclassify(ch.highpass) != FP_ZERO)
            {
                return false;
            }
            for (const auto& st : ch.stages)
            {
                if (std::fpclassify(st.s1) != FP_ZERO || std::fpclassify(st.s2) != FP_ZERO)
                {
                    return false;
                }
            }
        }
        return true;
    }

    void process(const dsp::AudioBlock& block) noexcept
    {
        const auto n = std::min(block.numSamples(), hostSpec.maxBlockSize);
        const auto numChannels = std::min<std::size_t>({block.numChannels(), hostSpec.numChannels, 2});
        if (n == 0)
        {
            return;
        }
        if (!running)
        {
            if (!isOn)
            {
                return;
            }
            resetState();
            running = true;
        }

        // A fade-out that ends in this block stops the effect at its last
        // sample with a gain above 0. Nothing advances past it, neither the
        // LFO (whose phase survives the switch) nor the knobs' ramps (one
        // moved during the fade outlasts it: the chorus's stage 2 found
        // this), so neither depends on the host's blocks. From there on the
        // output is the input, as the crossfade's would be.
        std::size_t active = n;
        bool fadedOut = false;
        for (std::size_t i = 0; i < n; ++i)
        {
            auto& f = frames[i];
            f.gate = settings.switching == Switching::crossfade ? fade.next() : 1.0f;
            if (settings.switching == Switching::crossfade && !isOn && !(f.gate > 0.0f))
            {
                active = i;
                fadedOut = true;
                break;
            }
            f.center = center.next();
            f.spread = spread.next();
            f.offset = offset.next();
            f.width = width.next();
            f.feedback = feedback.next();
            f.wet = dryWet.next();
        }
        if (active > 0)
        {
            lfo.process(std::span{lfoValues}.first(active));
            for (std::size_t c = 0; c < numChannels; ++c)
            {
                std::ranges::copy(block.channel(c).first(active),
                                  dry.begin() + static_cast<std::ptrdiff_t>(c * hostSpec.maxBlockSize));
            }

            const auto view = block.subBlock(0, active);
            const auto inner = oversampler.upsample(view);
            processInner(inner, active, numChannels);
            oversampler.downsample(view);

            if (settings.switching == Switching::crossfade)
            {
                for (std::size_t c = 0; c < numChannels; ++c)
                {
                    const auto out = view.channel(c);
                    const float* d = dry.data() + (c * hostSpec.maxBlockSize);
                    for (std::size_t i = 0; i < active; ++i)
                    {
                        const float g = frames[i].gate;
                        out[i] = ((1.0f - g) * d[i]) + (g * out[i]);
                    }
                }
            }
        }
        if (fadedOut)
        {
            running = false; // faded out: stops, and starts fresh when switched on
        }
    }

private:
    struct Frame
    {
        float center = 0.0f;
        float spread = 0.0f;
        float offset = 0.0f;
        float width = 1.0f;
        float feedback = 0.0f;
        float wet = 0.0f;
        float gate = 1.0f;
    };

    struct StageState
    {
        float s1 = 0.0f;
        float s2 = 0.0f;
    };

    struct ChannelState
    {
        std::array<StageState, numStages> stages{};
        std::array<Coefficients, numStages> now{};  ///< in use
        std::array<Coefficients, numStages> step{}; ///< per oversampled sample (the grid)
        float log2Center = 0.0f;                    ///< the last host sample's (innerSample)
        float loopOut = 0.0f;                       ///< the loop's last output (unitDelay)
        float highpass = 0.0f;                      ///< the loop highpass's state
    };

    void resetState() noexcept
    {
        oversampler.reset();
        for (auto& ch : channels)
        {
            ch = {};
        }
        started = false;
        gridCount = 0;
        flushCount = 0;
        lastSpreadOctaves = 0.0f;
    }

    /// The stages' integrator gains for a centre and a spread.
    [[nodiscard]] std::array<float, numStages> stageGains(float log2Center, float spreadUnits) const noexcept
    {
        std::array<float, numStages> g{};
        if (settings.warp == Warp::atCenter)
        {
            const float atCenter = integratorGain(Warp::tan, dsp::fastExp2(log2Center), innerRate);
            for (std::size_t k = 0; k < numStages; ++k)
            {
                g[k] = atCenter * dsp::fastExp2(stageOctaves(k, spreadUnits));
            }
            return g;
        }
        for (std::size_t k = 0; k < numStages; ++k)
        {
            g[k] = integratorGain(settings.warp, dsp::fastExp2(log2Center + stageOctaves(k, spreadUnits)), innerRate);
        }
        return g;
    }

    void setCoefficients(ChannelState& ch, float log2Center, float spreadUnits) noexcept
    {
        const auto g = stageGains(log2Center, spreadUnits);
        for (std::size_t k = 0; k < numStages; ++k)
        {
            ch.now[k] = coefficientsFor(settings.order, g[k]);
        }
    }

    void aimCoefficients(ChannelState& ch, float log2Center, float spreadUnits, float samples) noexcept
    {
        const auto g = stageGains(log2Center, spreadUnits);
        for (std::size_t k = 0; k < numStages; ++k)
        {
            const auto target = coefficientsFor(settings.order, g[k]);
            ch.step[k] = {.a = (target.a - ch.now[k].a) / samples, .b = (target.b - ch.now[k].b) / samples};
        }
    }

    /// The chain's output, its input u solved or delayed, with the states
    /// advanced.
    [[nodiscard]] float runChannel(ChannelState& ch, float x, float k) const noexcept
    {
        const bool first = settings.order == StageOrder::first;
        constexpr float fourR = 4.0f * secondOrderDamping;
        constexpr float twoR = 2.0f * secondOrderDamping;
        float u = x;
        if (settings.loop == Loop::unitDelay)
        {
            u = x + (k * ch.loopOut);
        }
        else if (k > 0.0f)
        {
            // The chain is y = a u + b for the present states.
            float a = 1.0f;
            float b = 0.0f;
            for (std::size_t s = 0; s < numStages; ++s)
            {
                const auto& c = ch.now[s];
                const auto& st = ch.stages[s];
                if (first)
                {
                    const float q = (2.0f * c.a) - 1.0f;
                    a *= q;
                    b = (q * b) + (2.0f * (1.0f - c.a) * st.s1);
                }
                else
                {
                    const float p = c.a * c.b;
                    const float qOffset = st.s1 - (p * (((twoR + c.a) * st.s1) + st.s2));
                    const float q = 1.0f - (fourR * p);
                    a *= q;
                    b = (q * b) - (fourR * qOffset);
                }
            }
            if (highpassG > 0.0f)
            {
                const float m = 1.0f - highpassG;
                a *= m;
                b = m * (b - ch.highpass);
            }
            u = (x + (k * b)) / (1.0f - (k * a));
        }

        float v = u;
        for (std::size_t s = 0; s < numStages; ++s)
        {
            const auto& c = ch.now[s];
            auto& st = ch.stages[s];
            if (first)
            {
                const float t = (v - st.s1) * c.a;
                const float lp = t + st.s1;
                st.s1 = lp + t;
                v = (2.0f * lp) - v;
            }
            else
            {
                const float hp = (v - ((twoR + c.a) * st.s1) - st.s2) * c.b;
                const float t1 = c.a * hp;
                const float bp = t1 + st.s1;
                st.s1 = bp + t1;
                const float t2 = c.a * bp;
                const float lp = t2 + st.s2;
                st.s2 = lp + t2;
                v = v - (fourR * bp);
            }
        }
        float e = v;
        if (highpassG > 0.0f)
        {
            const float t = (v - ch.highpass) * highpassG;
            const float lp = t + ch.highpass;
            ch.highpass = lp + t;
            e = v - lp;
        }
        ch.loopOut = e;
        return v;
    }

    void processInner(const dsp::AudioBlock& inner, std::size_t n, std::size_t numChannels) noexcept
    {
        const auto r = oversampler.ratio();
        const auto rf = static_cast<float>(r);
        for (std::size_t i = 0; i < n; ++i)
        {
            const auto& f = frames[i];
            const float log2Center = centerLog2(f.center + (lfoUnitsAtFullGain * lfoValues[i]));
            std::array<float, 2> centers{};
            for (std::size_t c = 0; c < numChannels; ++c)
            {
                centers[c] = log2Center + channelOctaves(settings.offsetSplit, c, f.offset);
            }

            if (!started)
            {
                for (std::size_t c = 0; c < numChannels; ++c)
                {
                    channels[c].log2Center = centers[c];
                    setCoefficients(channels[c], centers[c], f.spread);
                }
                lastSpreadOctaves = f.spread;
                started = true;
            }
            if (settings.update == Update::hostSample)
            {
                for (std::size_t c = 0; c < numChannels; ++c)
                {
                    setCoefficients(channels[c], centers[c], f.spread);
                }
            }
            else if (settings.update == Update::grid)
            {
                if (gridCount % gridSamples == 0)
                {
                    for (std::size_t c = 0; c < numChannels; ++c)
                    {
                        aimCoefficients(channels[c], centers[c], f.spread, static_cast<float>(gridSamples) * rf);
                    }
                }
                ++gridCount;
            }

            const float k = settings.kMax * f.feedback;
            const float wetGain = compensationGain(settings.compensation, k);
            const float dryGain = settings.mixLaw == MixLaw::linear ? 1.0f - f.wet : 1.0f - (0.5f * f.wet);
            const float mixGain = settings.mixLaw == MixLaw::linear ? f.wet : 0.5f * f.wet;
            for (std::size_t j = 0; j < r; ++j)
            {
                const auto at = (i * r) + j;
                std::array<float, 2> x{};
                std::array<float, 2> y{};
                for (std::size_t c = 0; c < numChannels; ++c)
                {
                    auto& ch = channels[c];
                    if (settings.update == Update::innerSample)
                    {
                        const float t = static_cast<float>(j + 1) / rf;
                        const float l = ch.log2Center + (t * (centers[c] - ch.log2Center));
                        const float s = lastSpreadOctaves + (t * (f.spread - lastSpreadOctaves));
                        setCoefficients(ch, l, s);
                    }
                    else if (settings.update == Update::grid)
                    {
                        for (std::size_t s = 0; s < numStages; ++s)
                        {
                            ch.now[s].a += ch.step[s].a;
                            ch.now[s].b += ch.step[s].b;
                        }
                    }
                    x[c] = inner.channel(c)[at];
                    y[c] = wetGain * runChannel(ch, x[c], k);
                }
                if (numChannels == 2 && settings.widthPlace == WidthPlace::wet)
                {
                    widen(y, f.width);
                }
                std::array<float, 2> out{};
                for (std::size_t c = 0; c < numChannels; ++c)
                {
                    out[c] = (dryGain * x[c]) + (mixGain * y[c]);
                }
                if (numChannels == 2 && settings.widthPlace == WidthPlace::output)
                {
                    widen(out, f.width);
                }
                for (std::size_t c = 0; c < numChannels; ++c)
                {
                    inner.channel(c)[at] = out[c];
                }
            }
            for (std::size_t c = 0; c < numChannels; ++c)
            {
                channels[c].log2Center = centers[c];
            }
            lastSpreadOctaves = f.spread;
            // On the grid counted from the start (once a block until M1.7
            // task 8 found that the blocks then change a decay).
            if (settings.flushStates && ++flushCount == dsp::flushGridSamples)
            {
                flushCount = 0;
                for (auto& ch : channels)
                {
                    ch.loopOut = dsp::flushDenormal(ch.loopOut);
                    ch.highpass = dsp::flushDenormal(ch.highpass);
                    for (auto& st : ch.stages)
                    {
                        st.s1 = dsp::flushDenormal(st.s1);
                        st.s2 = dsp::flushDenormal(st.s2);
                    }
                }
            }
        }
    }

    static void widen(std::array<float, 2>& lr, float w) noexcept
    {
        const float mid = 0.5f * (lr[0] + lr[1]);
        const float side = 0.5f * w * (lr[0] - lr[1]);
        lr[0] = mid + side;
        lr[1] = mid - side;
    }

    Settings settings;
    dsp::Oversampler oversampler;
    dsp::ProcessSpec hostSpec{};
    float innerRate = 0.0f;
    dsp::LinearSmoother center;
    dsp::LinearSmoother spread;
    dsp::LinearSmoother offset;
    dsp::LinearSmoother width;
    dsp::LinearSmoother feedback;
    dsp::LinearSmoother dryWet;
    dsp::LinearSmoother fade;
    dsp::Lfo lfo;
    float highpassG = 0.0f;
    bool isOn = true;
    bool running = false;
    bool started = false;
    std::size_t gridCount = 0;
    float lastSpreadOctaves = 0.0f;
    std::size_t flushCount = 0;
    std::array<ChannelState, 2> channels{};
    std::vector<float> dry;
    std::vector<Frame> frames;
    std::vector<float> lfoValues;
};

} // namespace anoesis::test::phaser
