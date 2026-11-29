// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/effects/delay_line.hpp>
#include <anoesis/dsp/math/fast_math.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>

/// The master reverb (M1.7 task 5, decided 2026-11-29; docs/dsp/reverb.md):
/// Size, Damp, PreDelay, Width and Dry/Wet, stereo, an on/off switch.
namespace anoesis::dsp::effects
{

// --- The laws -------------------------------------------------------------------------------------

/// The decay time (T60) at Size 0 and at Size 10, s (placeholders for RV2).
inline constexpr float reverbMinDecaySeconds = 0.6f;
inline constexpr float reverbMaxDecaySeconds = 10.7f;
/// At Damp 10 the treble decays this many times faster than the bass
/// (a placeholder for RV6).
inline constexpr float reverbMaxDampRatio = 16.0f;
/// Where Damp's shelf is halfway, Hz (a placeholder for RV6), and the
/// highest share of the rate it may reach.
inline constexpr float reverbCrossoverHz = 2000.0f;
inline constexpr float reverbHighestCrossoverFraction = 0.45f;
/// PreDelay's range, ms (the template's).
inline constexpr float reverbMaxPredelayMs = 200.0f;
/// Every line write and loop state below this magnitude is 0: -181 dB, far
/// under any audible level, so a tail reaches 0 4-5 times sooner than at
/// FLT_MIN (table 10).
inline constexpr float reverbFlushThreshold = 0x1p-30f;
/// Every knob's ramp and the switch's crossfade, s; PreDelay's crossfade
/// of taps lasts as long.
inline constexpr float reverbRampSeconds = 0.01f;
/// The loops' gains and filters are recomputed every this many host
/// samples, counted from reset().
inline constexpr std::size_t reverbGridSamples = 32;

/// T60 (s) at Size `size` (0-1): exponential, each tenth x1.33.
[[nodiscard]] inline float reverbDecaySecondsFor(float size) noexcept
{
    return reverbMinDecaySeconds * std::pow(reverbMaxDecaySeconds / reverbMinDecaySeconds, size);
}

/// The gain of a pass `lengthSamples` long that decays 60 dB in `t60` s.
[[nodiscard]] inline float reverbPassGain(float lengthSamples, float rate, float t60) noexcept
{
    return std::pow(10.0f, -3.0f * lengthSamples / (rate * t60));
}

/// How many times faster the treble decays at Damp `damp` (0-1): 16^damp.
[[nodiscard]] inline float reverbDampRatioFor(float damp) noexcept
{
    return std::pow(reverbMaxDampRatio, damp);
}

/// The pole of Damp's shelf at a rate: its crossover through the bilinear
/// transform, warped there.
[[nodiscard]] inline float reverbShelfPole(float rate) noexcept
{
    const float t =
        std::tan(std::numbers::pi_v<float> * std::min(reverbCrossoverHz, reverbHighestCrossoverFraction * rate) / rate);
    return (1.0f - t) / (1.0f + t);
}

/// A first-order loop filter y = b x + b1 x[-1] + a y[-1]: its DC gain
/// (b + b1) / (1 - a) and its Nyquist gain (b - b1) / (1 + a).
struct ReverbLoopFilter
{
    float a = 0.0f;
    float b = 1.0f;
    float b1 = 0.0f;
};

/// A first-order shelf with DC gain `g0`, Nyquist gain `gNyquist` and its
/// pole at `pole`: gN x + (g0 - gN) LP(x), LP the bilinear one-pole
/// (1 - p)/2 (x + x[-1]) + p LP[-1], folded into one section. At gN = g0 it
/// is the gain alone, to the bit.
[[nodiscard]] constexpr ReverbLoopFilter reverbShelf(float g0, float gNyquist, float pole) noexcept
{
    if (gNyquist >= g0)
    {
        return {.a = 0.0f, .b = g0, .b1 = 0.0f};
    }
    const float k = (g0 - gNyquist) * 0.5f * (1.0f - pole);
    return {.a = pole, .b = gNyquist + k, .b1 = k - (pole * gNyquist)};
}

/// A loop's filter for its pass gain `g0`: the treble's pass gain g0^ratio
/// (a decay `ratio` times faster) through the shelf at `pole`.
[[nodiscard]] inline ReverbLoopFilter reverbLoopFilterFor(float g0, float ratio, float pole) noexcept
{
    return reverbShelf(g0, std::pow(g0, ratio), pole);
}

/// The normalised 8-point Hadamard transform, in place: orthogonal, so a
/// network's loop loses nothing but its gains.
inline void hadamard8(std::array<float, 8>& v) noexcept
{
    for (std::size_t h = 1; h < 8; h *= 2)
    {
        for (std::size_t i = 0; i < 8; i += 2 * h)
        {
            for (std::size_t j = i; j < i + h; ++j)
            {
                const float x = v[j];
                const float y = v[j + h];
                v[j] = x + y;
                v[j + h] = x - y;
            }
        }
    }
    constexpr float norm = 0.35355339059327373f; // 1 / sqrt(8)
    for (auto& x : v)
    {
        x *= norm;
    }
}

// --- The tank -------------------------------------------------------------------------------------

/// A loop of a tank: its length per pass (samples), its filter and state.
struct ReverbLoop
{
    std::size_t length = 1;
    ReverbLoopFilter filter{};
    float state = 0.0f;
    float last = 0.0f; ///< the previous input

    [[nodiscard]] float process(float x, float flushBelow) noexcept
    {
        const float y = (filter.b * x) + (filter.b1 * last) + (filter.a * state);
        last = x;
        state = std::fabs(y) < flushBelow ? 0.0f : y;
        return state;
    }

    void clear() noexcept
    {
        state = 0.0f;
        last = 0.0f;
    }

    [[nodiscard]] bool isClear() const noexcept
    {
        return state <= 0.0f && state >= 0.0f && last <= 0.0f && last >= 0.0f;
    }
};

/// A tank's stereo output for one sample.
struct ReverbFrame
{
    float left = 0.0f;
    float right = 0.0f;
};

/// What a tank provides (docs/dsp/reverb.md#as-built): its reference rate
/// (the lengths' unit) and its gain at unity (the input gain that makes the
/// wet's power the input's at Size 0); prepare() at a scale (the rate over
/// the reference, for lengths in seconds), the rate and the flush
/// threshold; its loops, whose filters the reverb sets; one stereo step;
/// reset() and silence. A Phase 2 tank (a plate, a shimmer) is a type
/// meeting this.
template <typename T>
concept ReverbTank = requires {
    { T::referenceRate } -> std::convertible_to<float>;
    { T::gainAtUnity } -> std::convertible_to<float>;
} && requires(T& tank, const T& constTank, float x) {
    tank.prepare(x, x, x);
    { tank.reset() } noexcept;
    { tank.loops() } noexcept -> std::same_as<std::span<ReverbLoop>>;
    { tank.step(x, x) } noexcept -> std::same_as<ReverbFrame>;
    { constTank.isSilent() } noexcept -> std::same_as<bool>;
};

/// The decided tank: an 8-line feedback delay network (Jot). Four Schroeder
/// allpasses per channel (0.7, 0.7, 0.6, 0.6; the right's 13 samples
/// longer), the left into the even lines and the right into the odd, the
/// lines mixed through the normalised Hadamard matrix, each with its own
/// loop filter. Each line's delay moves +-12 samples at 44.1 kHz with two
/// sines (0.9 and 1.3 Hz) in quadrature, read through cubic Hermite. The
/// left output reads the lines + - + - ..., the right + + - - ..., orthogonal
/// patterns.
class Fdn8
{
public:
    static constexpr float referenceRate = 44100.0f;
    /// Prime lengths at the reference rate, 29.6-67.2 ms.
    static constexpr std::array<std::size_t, 8> lineLengths{1307, 1637, 1811, 1933, 2113, 2351, 2647, 2963};
    static constexpr std::array<std::size_t, 4> diffuserLengths{211, 157, 563, 409};
    static constexpr std::array<float, 4> diffuserGains{0.7f, 0.7f, 0.6f, 0.6f};
    static constexpr std::size_t rightDiffuserOffset = 13;
    static constexpr float excursionSamples = 12.0f; ///< at the reference rate
    static constexpr std::array<float, 2> lfoHz{0.9f, 1.3f};
    /// sqrt(8) for unit vectors in and out, less the 1.9 dB measured over it
    /// (reverb.md, table 5).
    static constexpr float gainAtUnity = 2.27f;

    /// Sizes the lines for `scale` (the rate over the reference) at `rate`,
    /// every write and state flushed below `flushThreshold`. Allocates.
    void prepare(float scale, float rate, float flushThreshold);
    void reset() noexcept;

    [[nodiscard]] std::span<ReverbLoop> loops() noexcept
    {
        return loopStates;
    }

    [[nodiscard]] ReverbFrame step(float inLeft, float inRight) noexcept
    {
        std::array<float, 8> inject{};
        float l = inLeft;
        float r = inRight;
        for (std::size_t k = 0; k < 4; ++k)
        {
            l = diffuse(k, l);
            r = diffuse(4 + k, r);
        }
        for (std::size_t k = 0; k < 8; k += 2)
        {
            inject[k] = 0.5f * l;
            inject[k + 1] = 0.5f * r;
        }

        const auto a = fastSinCos(phases[0]);
        const auto b = fastSinCos(phases[1]);
        const std::array<float, 8> m{a.sine, a.cosine, -a.sine, -a.cosine, b.sine, b.cosine, -b.sine, -b.cosine};
        std::array<float, 8> out{};
        for (std::size_t k = 0; k < 8; ++k)
        {
            out[k] = lines[k].read<HermiteInterpolator>(static_cast<float>(loopStates[k].length) + (excursion * m[k]));
        }
        phases[0] += increments[0];
        phases[1] += increments[1];

        std::array<float, 8> fb{};
        for (std::size_t k = 0; k < 8; ++k)
        {
            fb[k] = loopStates[k].process(out[k], flushBelow);
        }
        hadamard8(fb);
        for (std::size_t k = 0; k < 8; ++k)
        {
            lines[k].write(fb[k] + inject[k]);
        }
        constexpr float c = 0.35355339059327373f; // 1 / sqrt(8)
        const float left = c * ((out[0] - out[1]) + (out[2] - out[3]) + (out[4] - out[5]) + (out[6] - out[7]));
        const float right = c * ((out[0] + out[1]) - (out[2] + out[3]) + (out[4] + out[5]) - (out[6] + out[7]));
        return {.left = left, .right = right};
    }

    [[nodiscard]] bool isSilent() const noexcept;

private:
    /// Diffuser `k`'s Schroeder allpass: w = x + g w[-M], y = w[-M] - g w.
    [[nodiscard]] float diffuse(std::size_t k, float x) noexcept
    {
        auto& line = diffusers[k];
        const float d = line.tap(diffuserTaps[k]);
        const float w = x + (diffuserGain[k] * d);
        line.write(w);
        return d - (diffuserGain[k] * w);
    }

    std::array<DelayLine, 8> lines;
    std::array<ReverbLoop, 8> loopStates;
    std::array<DelayLine, 8> diffusers;
    std::array<std::size_t, 8> diffuserTaps{};
    std::array<float, 8> diffuserGain{};
    float excursion = 0.0f;
    float flushBelow = reverbFlushThreshold;
    std::array<std::uint64_t, 2> phases{};
    std::array<std::uint64_t, 2> increments{};
};

static_assert(ReverbTank<Fdn8>);

// --- The reverb -----------------------------------------------------------------------------------

/// The reverb, as decided (docs/dsp/reverb.md#the-decision), over a tank
/// (Reverb is the decided one, Fdn8):
///
/// - The input is predelayed on both channels by PreDelay (0-200 ms in whole
///   samples); a change is a 10 ms crossfade from a tap at the old delay to
///   one at the new (a change during it waits for its end). Then the tank.
/// - Size is the decay time, 0.6 s x (10.7 / 0.6)^Size; each loop's gain is
///   set from its own length, so every line decays at T60. Damp makes the
///   treble decay 16^Damp times faster above a 2 kHz crossover, through a
///   first-order shelf in each loop. Both, with the input's level, are
///   recomputed every 32 host samples counted from reset().
/// - The level is half-way in dB between keeping a steady input's wet power
///   and keeping a click's onset as Size changes: the input x (sqrt(1 -
///   g^2) sqrt(1 - g0^2))^(1/2) x the tank's gain at unity, g^2 the loops'
///   mean squared gain and g0^2 its value at Size 0.
/// - Width is mid/side on the wet. Dry/Wet is equal power, sin((1 - w)
///   pi/2) and sin(w pi/2): exactly 1 and 0 at the ends.
/// - Size, Damp, Width and Dry/Wet are 10 ms linear ramps at host samples.
/// - The switch is a 10 ms crossfade between the input and the effect,
///   which fades the reverb's input too. Faded out, the reverb stops at the
///   fade's last sample above 0, its ramps with it; the tail is cut. On
///   again, it starts empty.
/// - Every line write and loop state is flushed to 0 below 2^-30. No
///   oversampling, no latency.
///
/// prepare() allocates; nothing else does. Satisfies BlockProcessor.
/// Doc: docs/dsp/reverb.md
template <ReverbTank Tank>
class BasicReverb
{
public:
    BasicReverb() noexcept;

    /// Size as a fraction, 0 to 1 (the knob's 0-10; clamped).
    void setSize(float fraction) noexcept;
    void setSizeImmediately(float fraction) noexcept;
    /// Damp as a fraction, 0 to 1 (the knob's 0-10; clamped).
    void setDamp(float fraction) noexcept;
    void setDampImmediately(float fraction) noexcept;
    /// PreDelay in ms, 0-200 (clamped), taken in whole samples: crossfaded.
    void setPredelay(float ms) noexcept;
    void setPredelayImmediately(float ms) noexcept;
    /// Width as a fraction, 0 (mono wet) to 1 (clamped).
    void setWidth(float fraction) noexcept;
    void setWidthImmediately(float fraction) noexcept;
    /// Dry/Wet as a fraction, 0 (dry) to 1 (clamped).
    void setDryWet(float fraction) noexcept;
    void setDryWetImmediately(float fraction) noexcept;

    /// The on/off switch, from the next sample processed (the caller splits
    /// its block at the switch's sample): a 10 ms crossfade.
    void setEnabled(bool on) noexcept;
    /// The switch with no crossfade (a preset load, a restored session).
    void setEnabledImmediately(bool on) noexcept;
    [[nodiscard]] bool enabled() const noexcept;

    void prepare(const ProcessSpec& spec);
    void reset() noexcept;
    void process(const AudioBlock& block) noexcept;

    /// No latency: the reverb runs at the host rate.
    [[nodiscard]] static constexpr float latencySamples() noexcept
    {
        return 0.0f;
    }

    /// True when silence in gives exact silence out: switched off and faded
    /// out, or running with every line silent and every loop state 0.
    [[nodiscard]] bool isAtRest() const noexcept;

private:
    [[nodiscard]] std::size_t predelaySamples() const noexcept;
    [[nodiscard]] float predelayed(const DelayLine& line) const noexcept;
    void advancePredelay() noexcept;
    void updateLoops(float size, float damp) noexcept;
    void restart() noexcept;

    float rate = 0.0f;
    std::size_t numChannels = 2;
    LinearSmoother size;
    LinearSmoother damp;
    LinearSmoother width;
    LinearSmoother dryWet;
    LinearSmoother fade;
    float predelayMs = 0.0f;
    std::size_t tapFrom = 0;
    std::size_t tapTo = 0;
    std::size_t tapPending = 0;
    std::size_t tapCount = 0;
    std::size_t tapLength = 1;
    std::array<DelayLine, 2> predelayLines;
    Tank tank;
    float shelfPole = 0.0f;
    float levelAtZero = 1.0f; ///< sqrt(1 - g0^2) at Size 0
    float levelGain = 1.0f;
    std::size_t gridCount = 0;
    float lastMix = -1.0f;
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    bool isOn = true;
    bool running = false;
};

extern template class BasicReverb<Fdn8>;

/// The decided reverb: the 8-line FDN.
using Reverb = BasicReverb<Fdn8>;

} // namespace anoesis::dsp::effects
