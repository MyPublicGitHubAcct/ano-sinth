// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The chorus/flanger's stage-1 candidates (M1.7 task 3; docs/dsp/chorus.md),
// each as a setting of one stereo processor built on the library's
// Oversampler and LinearSmoother. Sylenth1's chorus has Delay (ms), Depth,
// Rate, Feedback, Dual Mode, Width and Dry/Wet; "each stage consists of two
// delay lines and two LFOs, so in Dual Mode there are in total four delay
// lines modulating in quadrature phase"; 2x (manual pp. 6, 24-25). The
// candidates:
//
// - **The lines:** one per channel per stage, each read at a delay that the
//   LFO moves. A stage is a left and a right line; Dual adds a second stage.
//   Each channel's line is fed from that channel and feeds back into itself.
// - **The interpolation:** linear (two taps), cubic Hermite (Catmull-Rom,
//   four taps) or a 32-tap Kaiser-windowed sinc (the reference: the band
//   below 0.45 of the line's rate as good as exact).
// - **Depth's law:** the LFO above Delay ("the delay offset", p. 24):
//   Delay + d A (1 + m) / 2; about Delay: Delay + d (A/2) m, floored at
//   0.25 ms; or in proportion to Delay: Delay (1 + d m / 2). A, the sweep at
//   Depth 100%, is a placeholder (10 ms).
// - **The phases:** the lines at 0, 90, 180 and 270 degrees either as the
//   channels opposite (L 0, R 180) and Dual's stage a quarter on, or the
//   channels in quadrature (L 0, R 90) and Dual's stage half a cycle on.
// - **The LFO:** one 32.32 phase for all four lines (each line's value is
//   +-sin or +-cos of it), a sine (the library's fastSinCos, float only;
//   stage 2) or a triangle, evaluated every host sample
//   and interpolated linearly between, every 32 host samples on a grid
//   counted from reset() (the library Lfo's curved rows), or exactly at
//   every oversampled sample (the reference).
// - **Dual's sum:** the channel's two lines x 1/2 or x 1/sqrt(2). Dual Mode
//   ramps in over 10 ms; its lines are written while it is off, so it never
//   starts from stale audio.
// - **Feedback:** each line's output back into its own input, k = kMax x
//   Feedback, positive or negative, uncompensated or x (1 - k).
// - **Width:** mid/side on the wet before the mix, or on the output after it.
// - **Delay's changes:** a ramp of its own length, or a 10 ms crossfade
//   between a tap at the old delay and one at the new (a change during a
//   fade waits for its end). Depth and Dual's fade take the ramp's length.
// - **Dry/Wet:** linear, mixed inside the oversampled domain (the
//   distortion's finding).
// - **The switch:** skip or a 10 ms crossfade, as the phaser's.
// - **Ramps:** Feedback, Width and Dry/Wet a 10 ms linear ramp at host samples,
//   or steps.
//   Rate has none: the phase is continuous, so a new rate never clicks.
// - **Denormals:** every value written into a line flushed below FLT_MIN, or
//   not.
//
// Laws are working hypotheses (the demo measures them in M1.13). Nothing
// allocates after prepare().

#pragma once

#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/denormals.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/math/fast_math.hpp>
#include <anoesis/dsp/resampling/oversampler.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

namespace anoesis::test::chorus
{

namespace dsp = anoesis::dsp;

// --- The settings ------------------------------------------------------------------------------

inline constexpr std::size_t numStages = 2; ///< lines per channel in Dual Mode

enum class Interpolation : std::uint8_t
{
    linear,  ///< two taps
    hermite, ///< four taps, Catmull-Rom
    sinc,    ///< 32 taps, Kaiser-windowed: the reference
};

enum class DepthLaw : std::uint8_t
{
    offset,       ///< Delay + d A (1 + m) / 2: the sweep above Delay
    centre,       ///< Delay + d (A / 2) m, floored: the sweep about Delay
    proportional, ///< Delay (1 + d m / 2): the sweep in proportion to Delay
};

enum class Phases : std::uint8_t
{
    opposite,   ///< L 0, R 180 degrees; Dual's stage a quarter cycle on (90, 270)
    quadrature, ///< L 0, R 90 degrees; Dual's stage half a cycle on (180, 270)
};

enum class LfoShape : std::uint8_t
{
    sine,
    triangle,
};

enum class LfoUpdate : std::uint8_t
{
    hostSample, ///< every host sample, interpolated linearly between
    grid,       ///< every gridSamples host samples from reset(), interpolated
    innerExact, ///< at every oversampled sample, in double: the reference
};

enum class DualSum : std::uint8_t
{
    half,     ///< (a + b) / 2: a correlated signal's level kept
    rootHalf, ///< (a + b) / sqrt(2): an uncorrelated signal's power kept
};

enum class FeedbackSign : std::uint8_t
{
    positive, ///< peaks at multiples of 1 / delay
    negative, ///< peaks at odd multiples of 1 / (2 delay)
};

enum class Compensation : std::uint8_t
{
    none,  ///< the wet as it is: up to 1 / (1 - k) at a peak
    peak,  ///< x (1 - k): peaks at 0 dB
    power, ///< x sqrt(1 - k^2): a flat input's mean power kept
};

enum class WidthPlace : std::uint8_t
{
    wet,    ///< mid/side on the wet, before the mix
    output, ///< mid/side on the mixed output
};

enum class DelayChange : std::uint8_t
{
    ramp,      ///< a linear ramp of lineRampSeconds
    crossfade, ///< a 10 ms crossfade from a tap at the old delay to one at the new
};

enum class Switching : std::uint8_t
{
    skip,      ///< off: the input; on: a fresh processor from its sample
    crossfade, ///< a 10 ms linear crossfade between the input and the effect
};

struct Settings
{
    dsp::OversamplingFactor factor = dsp::OversamplingFactor::two;
    Interpolation interpolation = Interpolation::hermite;
    DepthLaw depthLaw = DepthLaw::offset;
    float depthMs = 10.0f; ///< the sweep at Depth 100% (A)
    Phases phases = Phases::opposite;
    LfoShape lfoShape = LfoShape::sine;
    LfoUpdate lfoUpdate = LfoUpdate::hostSample;
    DualSum dualSum = DualSum::rootHalf;
    FeedbackSign feedbackSign = FeedbackSign::positive;
    float kMax = 0.9f; ///< k at Feedback 100%
    Compensation compensation = Compensation::none;
    WidthPlace widthPlace = WidthPlace::wet;
    DelayChange delayChange = DelayChange::ramp;
    float lineRampSeconds = 0.1f; ///< Delay's (DelayChange::ramp), Depth's and Dual's ramp; 0 steps
    Switching switching = Switching::crossfade;
    float rampSeconds = 0.01f; ///< every other knob's ramp; 0 steps
    bool fadeWrites = true;    ///< the lines' input through the switch's fade, so they fill without a step
    bool flushWrites = true;
};

// --- The laws ----------------------------------------------------------------------------------

inline constexpr float minDelayMs = 1.0f;  ///< the template's range
inline constexpr float maxDelayMs = 40.0f; ///< the template's range
inline constexpr float minRateHz = 0.01f;  ///< the template's range
inline constexpr float maxRateHz = 27.5f;  ///< the template's range
inline constexpr float floorMs = 0.25f;    ///< the centre law's lowest delay
inline constexpr float fadeSeconds = 0.01f;
inline constexpr std::size_t gridSamples = 32;
inline constexpr std::size_t sincTaps = 32;
inline constexpr std::size_t sincPhases = 1024;
inline constexpr double sincBeta = 10.0;

/// The delay in ms at Delay `delayMs`, Depth `depth` (0-1) and LFO value `m`
/// (-1 to 1).
[[nodiscard]] constexpr float delayAt(DepthLaw law, float sweepMs, float delayMs, float depth, float m) noexcept
{
    switch (law)
    {
    case DepthLaw::offset:
        return delayMs + (depth * sweepMs * 0.5f * (1.0f + m));
    case DepthLaw::centre:
        return std::max(delayMs + (depth * sweepMs * 0.5f * m), floorMs);
    case DepthLaw::proportional:
        return delayMs * (1.0f + (0.5f * depth * m));
    }
    return delayMs;
}

/// Line (channel `c`, stage `s`)'s phase, in quarter cycles.
[[nodiscard]] constexpr unsigned quarterOf(Phases phases, std::size_t c, std::size_t s) noexcept
{
    const auto cc = static_cast<unsigned>(c);
    const auto ss = static_cast<unsigned>(s);
    return phases == Phases::opposite ? ((2U * cc) + ss) % 4U : (cc + (2U * ss)) % 4U;
}

/// The LFO's wave at phase `p` cycles (0-1): odd-symmetric, so half a cycle
/// on is its negative.
[[nodiscard]] inline double wave(LfoShape shape, double p) noexcept
{
    if (shape == LfoShape::sine)
    {
        return std::sin(2.0 * std::numbers::pi * p);
    }
    if (p < 0.25)
    {
        return 4.0 * p;
    }
    if (p < 0.75)
    {
        return 2.0 - (4.0 * p);
    }
    return (4.0 * p) - 4.0;
}

/// Kaiser's I0, by its series.
[[nodiscard]] inline double besselI0(double x) noexcept
{
    double sum = 1.0;
    double term = 1.0;
    for (int k = 1; k < 40; ++k)
    {
        const double h = x / (2.0 * k);
        term *= h * h;
        sum += term;
    }
    return sum;
}

/// The sinc reference's table: for each of sincPhases + 1 fractions, the
/// taps' weights, the first tap 15 samples before the read position's floor.
[[nodiscard]] inline std::vector<float> sincTable()
{
    std::vector<float> table((sincPhases + 1) * sincTaps);
    const double half = static_cast<double>(sincTaps) / 2.0;
    const double norm = besselI0(sincBeta);
    for (std::size_t q = 0; q <= sincPhases; ++q)
    {
        const double frac = static_cast<double>(q) / static_cast<double>(sincPhases);
        for (std::size_t t = 0; t < sincTaps; ++t)
        {
            // The tap's distance from the read position, in samples.
            const double x = static_cast<double>(t) - (half - 1.0) - frac;
            const double r = x / half;
            const double window = std::abs(r) < 1.0 ? besselI0(sincBeta * std::sqrt(1.0 - (r * r))) / norm : 0.0;
            const double s = std::abs(x) < 1e-12 ? 1.0 : std::sin(std::numbers::pi * x) / (std::numbers::pi * x);
            table[(q * sincTaps) + t] = static_cast<float>(s * window);
        }
    }
    return table;
}

// --- The processor -----------------------------------------------------------------------------

class Chorus
{
public:
    explicit Chorus(const Settings& s = {}) noexcept : settings(s), oversampler(s.factor)
    {
        fade.setCurrentAndTarget(1.0f);
        width.setCurrentAndTarget(1.0f);
        delay.setCurrentAndTarget(minDelayMs);
        setRateHz(1.0f);
    }

    /// Delay in ms, 1-40.
    void setDelay(float ms) noexcept
    {
        const float v = std::clamp(ms, minDelayMs, maxDelayMs);
        delay.setTarget(v);
        tapPending = v;
    }
    void setDelayImmediately(float ms) noexcept
    {
        const float v = std::clamp(ms, minDelayMs, maxDelayMs);
        delay.setCurrentAndTarget(v);
        tapFrom = v;
        tapTo = v;
        tapPending = v;
        tapCount = 0;
    }
    /// Depth as a fraction, 0 (a constant delay) to 1.
    void setDepth(float d) noexcept
    {
        depth.setTarget(std::clamp(d, 0.0f, 1.0f));
    }
    void setDepthImmediately(float d) noexcept
    {
        depth.setCurrentAndTarget(std::clamp(d, 0.0f, 1.0f));
    }
    /// Rate in Hz, 0.01-27.5: from the next host sample (the grid: the next
    /// grid point), the phase continuous.
    void setRateHz(float hz) noexcept
    {
        rateHz = std::clamp(hz, minRateHz, maxRateHz);
        updateIncrement();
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
    /// Dual Mode: the second stage, ramped in or out.
    void setDual(bool on) noexcept
    {
        dual.setTarget(on ? 1.0f : 0.0f);
    }
    void setDualImmediately(bool on) noexcept
    {
        dual.setCurrentAndTarget(on ? 1.0f : 0.0f);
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
    /// Dry/Wet as a fraction, 0 (dry) to 1.
    void setDryWet(float w) noexcept
    {
        dryWet.setTarget(std::clamp(w, 0.0f, 1.0f));
    }
    void setDryWetImmediately(float w) noexcept
    {
        dryWet.setCurrentAndTarget(std::clamp(w, 0.0f, 1.0f));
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
        for (auto* s : {&feedback, &width, &dryWet})
        {
            s->setRampTime(settings.rampSeconds);
            s->prepare(spec);
        }
        // Delay, Depth and Dual change what the lines read: a 10 ms ramp of
        // Delay or Depth runs the read position backwards (the report's
        // table 8), and Dual's fade clicks at 10 ms.
        for (auto* s : {&depth, &dual})
        {
            s->setRampTime(settings.lineRampSeconds);
            s->prepare(spec);
        }
        delay.setRampTime(settings.delayChange == DelayChange::ramp ? settings.lineRampSeconds : 0.0f);
        delay.prepare(spec);
        fade.setRampTime(fadeSeconds);
        fade.prepare(spec);
        tapLength = std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(fadeSeconds * spec.sampleRate)));

        const float reachMs = maxDelayMs + settings.depthMs + floorMs;
        reach = static_cast<std::size_t>(std::ceil(reachMs * 0.001f * innerRate)) + sincTaps + 2;
        lineSize = std::bit_ceil(reach + 1);
        lineMask = lineSize - 1;
        lines.assign(std::size_t{2} * numStages * lineSize, 0.0f);
        if (settings.interpolation == Interpolation::sinc && table.empty())
        {
            table = sincTable();
        }
        dry.assign(std::size_t{2} * spec.maxBlockSize, 0.0f);
        frames.assign(spec.maxBlockSize, Frame{});
        updateIncrement();
        reset();
    }

    void reset() noexcept
    {
        for (auto* s : {&delay, &depth, &feedback, &dual, &width, &dryWet})
        {
            s->reset();
        }
        fade.reset();
        tapFrom = delay.currentValue();
        tapTo = tapFrom;
        tapPending = delay.targetValue();
        tapCount = 0;
        phase = 0;
        gridCount = 0;
        gridValue = quadAt(0);
        gridStep = {};
        running = false;
        resetState();
    }

    [[nodiscard]] float latencySamples() const noexcept
    {
        return oversampler.latencySamples();
    }

    /// Every line silent for longer than any read reaches, and the
    /// halfbands at rest: silence in gives silence out.
    [[nodiscard]] bool isAtRest() const noexcept
    {
        if (!oversampler.isAtRest())
        {
            return false;
        }
        return std::ranges::all_of(quiet, [&](std::size_t q) { return q >= reach; });
    }

    /// The LFO's phase, 2^64 per cycle.
    [[nodiscard]] std::uint64_t lfoPhase() const noexcept
    {
        return phase;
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
        // LFO (whose phase survives the switch: the phaser's finding) nor
        // the knobs' ramps (a 100 ms Delay ramp outlasts the fade: stage 2's
        // finding), so neither depends on the host's blocks.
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
            if (settings.delayChange == DelayChange::ramp)
            {
                f.delayFrom = delay.next();
                f.delayTo = f.delayFrom;
                f.tap = 1.0f;
            }
            else
            {
                if (tapCount == 0 && (tapPending < tapTo || tapPending > tapTo))
                {
                    tapFrom = tapTo;
                    tapTo = tapPending;
                    tapCount = tapLength;
                }
                f.delayFrom = tapFrom;
                f.delayTo = tapTo;
                if (tapCount > 0)
                {
                    --tapCount;
                    f.tap = 1.0f - (static_cast<float>(tapCount) / static_cast<float>(tapLength));
                }
                else
                {
                    f.tap = 1.0f;
                }
            }
            f.depth = depth.next();
            f.feedback = feedback.next();
            f.dual = dual.next();
            f.width = width.next();
            f.wet = dryWet.next();
        }
        if (active > 0)
        {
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
        float delayFrom = 0.0f; ///< the delay of the tap faded from (DelayChange::crossfade)
        float delayTo = 0.0f;   ///< the delay (of the tap faded to)
        float tap = 1.0f;       ///< the crossfade's position: 1 is delayTo alone
        float depth = 0.0f;
        float feedback = 0.0f;
        float dual = 0.0f;
        float width = 1.0f;
        float wet = 0.0f;
        float gate = 1.0f;
    };

    /// The LFO's two values (the wave a quarter cycle apart).
    struct Quad
    {
        float a = 0.0f; ///< w(p)
        float b = 0.0f; ///< w(p + 1/4)
    };

    void updateIncrement() noexcept
    {
        const float hostRate = hostSpec.sampleRate > 0.0f ? hostSpec.sampleRate : 48000.0f;
        increment = static_cast<std::uint64_t>(static_cast<double>(rateHz) / static_cast<double>(hostRate) * 0x1p64);
    }

    void resetState() noexcept
    {
        oversampler.reset();
        std::ranges::fill(lines, 0.0f);
        quiet.fill(reach);
        writeAt = 0;
        started = false;
    }

    [[nodiscard]] static double cycles(std::uint64_t p) noexcept
    {
        return static_cast<double>(p) * 0x1p-64;
    }

    [[nodiscard]] Quad quadAt(std::uint64_t p) const noexcept
    {
        if (settings.lfoShape == LfoShape::sine)
        {
            // Float only (stage 2: the library's fastSinCos, for STM32 as
            // well as speed; within 9.6e-8 of sin and cos).
            const auto sc = dsp::fastSinCos(p);
            return {.a = sc.sine, .b = sc.cosine};
        }
        constexpr std::uint64_t quarter = std::uint64_t{1} << 62U;
        return {
            .a = static_cast<float>(wave(settings.lfoShape, cycles(p))),
            .b = static_cast<float>(wave(settings.lfoShape, cycles(p + quarter))),
        };
    }

    /// The LFO's value for the line a quarter count `q` on.
    [[nodiscard]] static float lineValue(const Quad& v, unsigned q) noexcept
    {
        switch (q)
        {
        case 0:
            return v.a;
        case 1:
            return v.b;
        case 2:
            return -v.a;
        default:
            return -v.b;
        }
    }

    [[nodiscard]] float* line(std::size_t c, std::size_t s) noexcept
    {
        return lines.data() + (((c * numStages) + s) * lineSize);
    }

    /// Line `buf` read `samples` behind the next write.
    [[nodiscard]] float read(const float* buf, float samples) const noexcept
    {
        const auto whole = static_cast<std::size_t>(samples);
        const float d = samples - static_cast<float>(whole);
        // The position w - samples = (w - whole - 1) + (1 - d).
        const std::size_t i0 = writeAt - whole - 1;
        const float f = 1.0f - d;
        switch (settings.interpolation)
        {
        case Interpolation::linear:
        {
            const float y0 = buf[i0 & lineMask];
            const float y1 = buf[(i0 + 1) & lineMask];
            return y0 + (f * (y1 - y0));
        }
        case Interpolation::hermite:
        {
            const float ym = buf[(i0 - 1) & lineMask];
            const float y0 = buf[i0 & lineMask];
            const float y1 = buf[(i0 + 1) & lineMask];
            const float y2 = buf[(i0 + 2) & lineMask];
            const float c1 = 0.5f * (y1 - ym);
            const float c2 = ym - (2.5f * y0) + (2.0f * y1) - (0.5f * y2);
            const float c3 = (0.5f * (y2 - ym)) + (1.5f * (y0 - y1));
            return (((((c3 * f) + c2) * f) + c1) * f) + y0;
        }
        case Interpolation::sinc:
        {
            const float qf = f * static_cast<float>(sincPhases);
            const auto q = std::min(static_cast<std::size_t>(qf), sincPhases - 1);
            const float t = qf - static_cast<float>(q);
            const float* lo = table.data() + (q * sincTaps);
            const float* hi = lo + sincTaps;
            const std::size_t first = i0 - ((sincTaps / 2) - 1);
            float acc = 0.0f;
            for (std::size_t k = 0; k < sincTaps; ++k)
            {
                const float w = lo[k] + (t * (hi[k] - lo[k]));
                acc += w * buf[(first + k) & lineMask];
            }
            return acc;
        }
        }
        return 0.0f;
    }

    void processInner(const dsp::AudioBlock& inner, std::size_t n, std::size_t numChannels) noexcept
    {
        const auto r = oversampler.ratio();
        const auto rf = static_cast<float>(r);
        const float msToSamples = innerRate / 1000.0f;
        const float sign = settings.feedbackSign == FeedbackSign::positive ? 1.0f : -1.0f;
        const float sweep = settings.depthMs;
        const float lo = floorMs * msToSamples;
        const auto hi = static_cast<float>(reach - sincTaps - 2);
        for (std::size_t i = 0; i < n; ++i)
        {
            const auto& f = frames[i];
            const std::uint64_t before = phase;
            Quad now{};
            if (settings.lfoUpdate == LfoUpdate::grid)
            {
                if (gridCount % gridSamples == 0)
                {
                    const Quad target = quadAt(phase + (increment * gridSamples));
                    gridStep = {
                        .a = (target.a - gridValue.a) / static_cast<float>(gridSamples),
                        .b = (target.b - gridValue.b) / static_cast<float>(gridSamples),
                    };
                }
                ++gridCount;
                gridValue.a += gridStep.a;
                gridValue.b += gridStep.b;
                now = gridValue;
            }
            phase += increment;
            if (settings.lfoUpdate != LfoUpdate::grid)
            {
                now = quadAt(phase);
            }
            if (!started)
            {
                last = {
                    .quad = settings.lfoUpdate == LfoUpdate::grid ? now : quadAt(before),
                    .delayFrom = f.delayFrom,
                    .delayTo = f.delayTo,
                    .depth = f.depth,
                };
                started = true;
            }

            const float k = settings.kMax * f.feedback;
            float wetGain = 1.0f;
            if (settings.compensation == Compensation::peak)
            {
                wetGain = 1.0f - k;
            }
            else if (settings.compensation == Compensation::power)
            {
                wetGain = std::sqrt(1.0f - (k * k));
            }
            const float writeGain = settings.fadeWrites ? f.gate : 1.0f;
            const float norm =
                settings.dualSum == DualSum::half ? 1.0f / (1.0f + f.dual) : 1.0f / std::sqrt(1.0f + (f.dual * f.dual));
            for (std::size_t j = 0; j < r; ++j)
            {
                const auto at = (i * r) + j;
                const float t = static_cast<float>(j + 1) / rf;
                Quad v{};
                if (settings.lfoUpdate == LfoUpdate::innerExact)
                {
                    const double p =
                        cycles(before) + ((static_cast<double>(j + 1) / static_cast<double>(r)) * cycles(increment));
                    v = {
                        .a = static_cast<float>(wave(settings.lfoShape, p - std::floor(p))),
                        .b = static_cast<float>(wave(settings.lfoShape, p + 0.25 - std::floor(p + 0.25))),
                    };
                }
                else
                {
                    v = {
                        .a = last.quad.a + (t * (now.a - last.quad.a)),
                        .b = last.quad.b + (t * (now.b - last.quad.b)),
                    };
                }
                // A ramp is interpolated; the crossfade's taps are constant
                // but at the sample a fade starts.
                const bool ramped = settings.delayChange == DelayChange::ramp;
                const float dFrom = ramped ? last.delayFrom + (t * (f.delayFrom - last.delayFrom)) : f.delayFrom;
                const float dTo = ramped ? last.delayTo + (t * (f.delayTo - last.delayTo)) : f.delayTo;
                const float dep = last.depth + (t * (f.depth - last.depth));

                std::array<float, 2> x{};
                std::array<float, 2> y{};
                for (std::size_t c = 0; c < numChannels; ++c)
                {
                    x[c] = inner.channel(c)[at];
                    std::array<float, numStages> out{};
                    for (std::size_t s = 0; s < numStages; ++s)
                    {
                        float* buf = line(c, s);
                        const bool reading = s == 0 || f.dual > 0.0f;
                        if (reading)
                        {
                            const float m = lineValue(v, quarterOf(settings.phases, c, s));
                            const float to =
                                std::clamp(delayAt(settings.depthLaw, sweep, dTo, dep, m) * msToSamples, lo, hi);
                            float o = read(buf, to);
                            if (f.tap < 1.0f)
                            {
                                const float from =
                                    std::clamp(delayAt(settings.depthLaw, sweep, dFrom, dep, m) * msToSamples, lo, hi);
                                o = (f.tap * o) + ((1.0f - f.tap) * read(buf, from));
                            }
                            out[s] = o;
                        }
                        float w = (writeGain * x[c]) + (sign * k * out[s]);
                        if (settings.flushWrites)
                        {
                            w = dsp::flushDenormal(w);
                        }
                        buf[writeAt & lineMask] = w;
                        auto& q = quiet[(c * numStages) + s];
                        q = w > 0.0f || w < 0.0f ? 0 : std::min(q + 1, reach);
                    }
                    y[c] = wetGain * norm * (out[0] + (f.dual * out[1]));
                }
                ++writeAt;
                if (numChannels == 2 && settings.widthPlace == WidthPlace::wet)
                {
                    widen(y, f.width);
                }
                std::array<float, 2> mixed{};
                for (std::size_t c = 0; c < numChannels; ++c)
                {
                    mixed[c] = ((1.0f - f.wet) * x[c]) + (f.wet * y[c]);
                }
                if (numChannels == 2 && settings.widthPlace == WidthPlace::output)
                {
                    widen(mixed, f.width);
                }
                for (std::size_t c = 0; c < numChannels; ++c)
                {
                    inner.channel(c)[at] = mixed[c];
                }
            }
            last = {.quad = now, .delayFrom = f.delayFrom, .delayTo = f.delayTo, .depth = f.depth};
        }
    }

    static void widen(std::array<float, 2>& lr, float w) noexcept
    {
        const float mid = 0.5f * (lr[0] + lr[1]);
        const float side = 0.5f * w * (lr[0] - lr[1]);
        lr[0] = mid + side;
        lr[1] = mid - side;
    }

    struct Last
    {
        Quad quad{};
        float delayFrom = 0.0f;
        float delayTo = 0.0f;
        float depth = 0.0f;
    };

    Settings settings;
    dsp::Oversampler oversampler;
    dsp::ProcessSpec hostSpec{};
    float innerRate = 0.0f;
    dsp::LinearSmoother delay;
    dsp::LinearSmoother depth;
    dsp::LinearSmoother feedback;
    dsp::LinearSmoother dual;
    dsp::LinearSmoother width;
    dsp::LinearSmoother dryWet;
    dsp::LinearSmoother fade;
    float tapFrom = minDelayMs;
    float tapTo = minDelayMs;
    float tapPending = minDelayMs;
    std::size_t tapCount = 0;
    std::size_t tapLength = 1;
    float rateHz = 1.0f;
    std::uint64_t increment = 0;
    std::uint64_t phase = 0;
    std::size_t gridCount = 0;
    Quad gridValue{};
    Quad gridStep{};
    Last last{};
    bool isOn = true;
    bool running = false;
    bool started = false;
    std::size_t reach = 1;
    std::size_t lineSize = 1;
    std::size_t lineMask = 0;
    std::size_t writeAt = 0;
    std::array<std::size_t, std::size_t{2} * numStages> quiet{};
    std::vector<float> lines;
    std::vector<float> table;
    std::vector<float> dry;
    std::vector<Frame> frames;
};

} // namespace anoesis::test::chorus
