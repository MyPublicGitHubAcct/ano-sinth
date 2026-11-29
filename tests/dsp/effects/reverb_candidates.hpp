// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The reverb's stage-1 candidates (M1.7 task 5; docs/dsp/reverb.md), each as
// a setting of one stereo processor built on the library's LinearSmoother,
// HermiteInterpolator and fastSinCos. Sylenth1's reverb has Size, Damp,
// PreDelay, Width and Dry/Wet: Size is "the size of the simulated room… a
// high value will generate a slowly decaying reverb", Damp "attenuates the
// higher frequencies", PreDelay "a delay to start of the reverb", Width 0
// "mono" (manual p. 27). The candidates:
//
// - **The topology:**
//   - parallel combs (Schroeder and Moorer, the shape of the public-domain
//     Freeverb): per channel eight feedback combs, each with a lowpass in its
//     loop, summed, then four allpasses in series; the right channel's lines
//     23 samples longer;
//   - an FDN (a feedback delay network, Jot): four input allpasses per
//     channel, then eight lines mixed through a normalised 8x8 Hadamard
//     matrix, each with its own gain and lowpass;
//   - a plate (Dattorro's figure-of-eight tank, 1997): a mono input through
//     four allpasses into two halves that feed each other, each half a
//     modulated allpass, a delay, a lowpass, an allpass and a delay, and the
//     output summed from seven taps per channel.
//   Line lengths are fixed (the room doesn't grow while it rings: changing a
//   length glides the tail's pitch, chorus.md), scaled to the sample rate or
//   not.
// - **Size's law:** the decay time (T60) exponential between two placeholder
//   ends, each loop's gain from its own length (every line decays at the same
//   rate); or the classic feedback law, g = 0.7 + 0.28 x Size on every loop
//   pass (Freeverb's), the same for every line, so the decay time follows the
//   lines' lengths.
// - **Damp's law:** a filter in each loop. Either the decay at Nyquist a ratio
//   of the decay at DC (16^Damp times faster), every loop's filter from its
//   own length so the whole tail darkens evenly, through a first-order shelf
//   with a fixed crossover (bilinear, warped there), or through Jot's one-pole
//   absorbent filter; or a one-pole lowpass of pole 0.4 x Damp (Freeverb's
//   coefficient, the same at every sample rate); or a one-pole lowpass of
//   cutoff 20 kHz down to 500 Hz. At Damp 0 all but the cutoff law are a pure
//   gain.
// - **The input:** stereo (each channel into its own lines; the plate is
//   always mono), or the channels summed to mono.
// - **The level:** half-way in dB between keeping the wet's power on a steady
//   input as Size changes (the input x sqrt(1 - g^2)) and keeping its onset
//   (the input's gain fixed), or either of those.
// - **Modulation:** the FDN's lines and the plate's two tank allpasses read
//   at a delay moved by slow sines (cubic Hermite), or fixed.
// - **PreDelay:** 0-200 ms in whole samples, on both channels before the
//   reverb; a change either a 10 ms crossfade between a tap at the old delay
//   and one at the new, or a ramp of its own length.
// - **The loops' update:** the gains and lowpasses recomputed at every host
//   sample where Size or Damp moved, or on a 32-sample grid counted from
//   reset().
// - **Dry/Wet:** equal power (the wet is uncorrelated with the dry), or
//   linear.
// - **Width:** mid/side on the wet, 0 mono.
// - **The switch:** skip, or a 10 ms crossfade that fades the reverb's input
//   too (the chorus's finding).
// - **Ramps:** Size, Damp, Width and Dry/Wet 10 ms linear at host samples,
//   or steps.
// - **Denormals:** every line write and loop state flushed to 0 below a
//   threshold (FLT_MIN, or lower), or not at all.
//
// Laws and ends are working hypotheses (the demo measures them in M1.13).
// Nothing allocates after prepare().

#pragma once

#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/effects/delay_line.hpp>
#include <anoesis/dsp/math/fast_math.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

namespace anoesis::test::reverb
{

namespace dsp = anoesis::dsp;

// --- The settings ------------------------------------------------------------------------------

enum class Topology : std::uint8_t
{
    combs, ///< eight lowpass-feedback combs per channel, summed, then four allpasses
    fdn,   ///< four allpasses per channel into eight lines through a Hadamard matrix
    plate, ///< Dattorro's figure-of-eight tank, a mono input
};

enum class SizeLaw : std::uint8_t
{
    decayTime, ///< T60 exponential in Size; each loop's gain from its own length
    feedback,  ///< g = 0.7 + 0.28 x Size on every loop pass, the same for every line
};

enum class DampLaw : std::uint8_t
{
    decayShelf,  ///< the decay above the crossover 16^Damp times faster: a first-order shelf per loop
    decayRatio,  ///< the decay at Nyquist 16^Damp times faster than at DC: Jot's one-pole per loop
    coefficient, ///< a one-pole lowpass of pole 0.4 x Damp, the same at every rate
    cutoff,      ///< a one-pole lowpass of cutoff 20 kHz x (1/40)^Damp
};

enum class Input : std::uint8_t
{
    stereo, ///< each channel into its own lines (the plate: always mono)
    mono,   ///< (L + R) / 2 into every line
};

enum class Level : std::uint8_t
{
    half,  ///< half-way, in dB, between power and none
    power, ///< the wet's power on a steady input the same at every Size
    none,  ///< the input's gain fixed: the onset the same at every Size
};

enum class MixLaw : std::uint8_t
{
    equalPower, ///< sin((1 - w) pi/2) dry + sin(w pi/2) wet: exactly 1 and 0 at the ends
    linear,     ///< (1 - w) dry + w wet
};

enum class PredelayChange : std::uint8_t
{
    crossfade, ///< a 10 ms crossfade from a tap at the old delay to one at the new
    ramp,      ///< a linear ramp of predelayRampSeconds, read through Hermite
};

enum class LoopUpdate : std::uint8_t
{
    grid,       ///< on a 32-sample grid counted from reset()
    hostSample, ///< at every host sample where Size or Damp moved
};

enum class Switching : std::uint8_t
{
    crossfade, ///< a 10 ms linear crossfade between the input and the effect
    skip,      ///< off: the input; on: a fresh processor from its sample
};

struct Settings
{
    Topology topology = Topology::fdn;
    SizeLaw sizeLaw = SizeLaw::decayTime;
    float minDecaySeconds = 0.6f;  ///< T60 at Size 0 (decayTime; a placeholder)
    float maxDecaySeconds = 10.7f; ///< T60 at Size 10 (decayTime; a placeholder)
    DampLaw dampLaw = DampLaw::decayShelf;
    float maxDampRatio = 16.0f;  ///< decayShelf, decayRatio: the treble's decay at Damp 10, x faster
    float crossoverHz = 2000.0f; ///< decayShelf: where the shelf is halfway (a placeholder)
    Input input = Input::stereo;
    Level level = Level::half;
    bool modulated = true;   ///< the FDN's lines and the plate's tank allpasses
    bool scaleToRate = true; ///< the lines' lengths in seconds (else in samples at the reference rate)
    MixLaw mixLaw = MixLaw::equalPower;
    PredelayChange predelayChange = PredelayChange::crossfade;
    float predelayRampSeconds = 0.1f;
    LoopUpdate loopUpdate = LoopUpdate::grid;
    Switching switching = Switching::crossfade;
    bool fadeWrites = true;                               ///< the reverb's input through the switch's fade
    float rampSeconds = 0.01f;                            ///< Size, Damp, Width, Dry/Wet; 0 steps
    float flushBelow = std::numeric_limits<float>::min(); ///< writes and states below it are 0; 0 never
};

// --- The laws ----------------------------------------------------------------------------------

inline constexpr float maxPredelayMs = 200.0f; ///< the template's range
inline constexpr float fadeSeconds = 0.01f;
inline constexpr std::size_t gridSamples = 32;
inline constexpr float minCutoffHz = 500.0f; ///< DampLaw::cutoff at Damp 10
inline constexpr float maxCutoffHz = 20000.0f;

/// The decay time (T60, seconds) at Size `size` (0-1) under decayTime.
[[nodiscard]] inline float decaySecondsFor(const Settings& s, float size) noexcept
{
    return s.minDecaySeconds * std::pow(s.maxDecaySeconds / s.minDecaySeconds, size);
}

/// A loop pass's gain under the feedback law.
[[nodiscard]] constexpr float feedbackGainFor(float size) noexcept
{
    return 0.7f + (0.28f * size);
}

/// The gain of a pass `lengthSamples` long that decays 60 dB in `t60` s.
[[nodiscard]] inline float gainForDecay(float lengthSamples, float rate, float t60) noexcept
{
    return std::pow(10.0f, -3.0f * lengthSamples / (rate * t60));
}

/// A first-order loop filter y = b x + b1 x[-1] + a y[-1]: its DC gain
/// (b + b1) / (1 - a) and its Nyquist gain (b - b1) / (1 + a).
struct LoopFilter
{
    float a = 0.0f;
    float b = 1.0f;
    float b1 = 0.0f;
};

/// Jot's one-pole absorbent filter with DC gain `g0` and Nyquist gain
/// `gNyquist`: its pole (g0 - gN) / (g0 + gN) nears 1 as gN / g0 shrinks.
[[nodiscard]] constexpr LoopFilter absorbent(float g0, float gNyquist) noexcept
{
    const float a = (g0 - gNyquist) / (g0 + gNyquist);
    return {.a = a, .b = g0 * (1.0f - a)};
}

/// A first-order shelf with DC gain `g0`, Nyquist gain `gNyquist` and its
/// pole at `pole` (the crossover, warped): gN x + (g0 - gN) LP(x), LP the
/// bilinear one-pole (1 - p)/2 (x + x[-1]) + p LP[-1], folded into one
/// section. At gN = g0 it is the gain alone, to the bit.
[[nodiscard]] constexpr LoopFilter shelf(float g0, float gNyquist, float pole) noexcept
{
    if (gNyquist >= g0)
    {
        return {.a = 0.0f, .b = g0, .b1 = 0.0f};
    }
    const float k = (g0 - gNyquist) * 0.5f * (1.0f - pole);
    return {.a = pole, .b = gNyquist + k, .b1 = k - (pole * gNyquist)};
}

/// A loop's filter: its pass gain `g0` at DC under the damp law at Damp `damp`
/// (0-1).
[[nodiscard]] inline LoopFilter loopFilterFor(const Settings& s, float g0, float damp, float rate) noexcept
{
    switch (s.dampLaw)
    {
    case DampLaw::decayShelf:
    {
        const float ratio = std::pow(s.maxDampRatio, damp);
        const float t = std::tan(std::numbers::pi_v<float> * std::min(s.crossoverHz, 0.45f * rate) / rate);
        return shelf(g0, std::pow(g0, ratio), (1.0f - t) / (1.0f + t));
    }
    case DampLaw::decayRatio:
    {
        // log g is proportional to 1 / T60: a decay r times faster is g^r.
        const float ratio = std::pow(s.maxDampRatio, damp);
        return absorbent(g0, std::pow(g0, ratio));
    }
    case DampLaw::coefficient:
    {
        const float a = 0.4f * damp;
        return {.a = a, .b = g0 * (1.0f - a)};
    }
    case DampLaw::cutoff:
    {
        const float hz = maxCutoffHz * std::pow(minCutoffHz / maxCutoffHz, damp);
        const float a = std::exp(-2.0f * std::numbers::pi_v<float> * hz / rate);
        return {.a = a, .b = g0 * (1.0f - a)};
    }
    }
    return {.a = 0.0f, .b = g0};
}

/// The normalised 8-point Hadamard transform, in place: orthogonal, so the
/// FDN's loop loses nothing but its gains.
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

// --- The building blocks -----------------------------------------------------------------------

/// A delay line read at whole samples (tap) or through cubic Hermite (read),
/// both counted behind the next write: tap(1) is the last sample written.
class Line
{
public:
    void prepare(std::size_t maxDelaySamples)
    {
        reach = maxDelaySamples + dsp::effects::DelayLine::guardSamples + 1;
        buffer.assign(std::bit_ceil(reach + 1), 0.0f);
        mask = buffer.size() - 1;
        reset();
    }

    void reset() noexcept
    {
        std::ranges::fill(buffer, 0.0f);
        writeAt = 0;
        quiet = reach;
    }

    [[nodiscard]] float tap(std::size_t d) const noexcept
    {
        return buffer[(writeAt - d) & mask];
    }

    /// d >= 2 (Hermite's taps after the read position).
    [[nodiscard]] float read(float d) const noexcept
    {
        const auto whole = static_cast<std::size_t>(d);
        const float frac = d - static_cast<float>(whole);
        const std::size_t at = writeAt - whole - 1;
        std::array<float, 4> taps{};
        for (std::size_t k = 0; k < 4; ++k)
        {
            taps[k] = buffer[(at - 1 + k) & mask];
        }
        return dsp::effects::HermiteInterpolator::interpolate(taps, 1.0f - frac);
    }

    void write(float x, float flushBelow) noexcept
    {
        const float v = std::fabs(x) < flushBelow ? 0.0f : x;
        buffer[writeAt & mask] = v;
        ++writeAt;
        quiet = v > 0.0f || v < 0.0f ? 0 : std::min(quiet + 1, reach);
    }

    [[nodiscard]] bool isSilent() const noexcept
    {
        return quiet >= reach;
    }

private:
    std::vector<float> buffer;
    std::size_t mask = 0;
    std::size_t writeAt = 0;
    std::size_t reach = 1;
    std::size_t quiet = 1;
};

/// A Schroeder allpass of `length` samples and coefficient g: w = x + g
/// w[-M], y = w[-M] - g w. Its delay may be moved (read through Hermite).
struct Allpass
{
    Line line;
    std::size_t length = 1;
    float g = 0.5f;

    [[nodiscard]] float process(float x, float flushBelow) noexcept
    {
        const float d = line.tap(length);
        const float w = x + (g * d);
        line.write(w, flushBelow);
        return d - (g * w);
    }

    [[nodiscard]] float processAt(float x, float delay, float flushBelow) noexcept
    {
        const float d = line.read(delay);
        const float w = x + (g * d);
        line.write(w, flushBelow);
        return d - (g * w);
    }
};

/// A loop: its length per pass (samples), its filter and the filter's state.
struct Loop
{
    std::size_t length = 1;
    LoopFilter filter{};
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

// --- The topologies ----------------------------------------------------------------------------

/// What every topology does: prepare at a rate, reset, its loops (for the
/// gains), one stereo step, silence.
struct Wet
{
    float left = 0.0f;
    float right = 0.0f;
};

/// Eight lowpass-feedback combs per channel, then four allpasses. The
/// lengths are the public-domain Freeverb's (Jezar, 2000) at 44.1 kHz.
class Combs
{
public:
    static constexpr float referenceRate = 44100.0f;
    static constexpr std::array<std::size_t, 8> combLengths{1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
    static constexpr std::array<std::size_t, 4> allpassLengths{556, 441, 341, 225};
    static constexpr std::size_t spread = 23;
    static constexpr float gainAtUnity = 0.35355339059327373f; // 1 / sqrt(8): eight uncorrelated combs

    void prepare(float scale)
    {
        for (std::size_t c = 0; c < 2; ++c)
        {
            for (std::size_t k = 0; k < 8; ++k)
            {
                auto& loop = loops[(c * 8) + k];
                loop.length = scaled(combLengths[k] + (c * spread), scale);
                combs[(c * 8) + k].prepare(loop.length);
            }
            for (std::size_t k = 0; k < 4; ++k)
            {
                auto& ap = allpasses[(c * 4) + k];
                ap.length = scaled(allpassLengths[k] + (c * spread), scale);
                ap.g = 0.5f;
                ap.line.prepare(ap.length);
            }
        }
    }

    void reset() noexcept
    {
        for (auto& line : combs)
        {
            line.reset();
        }
        for (auto& ap : allpasses)
        {
            ap.line.reset();
        }
        for (auto& loop : loops)
        {
            loop.clear();
        }
    }

    [[nodiscard]] std::span<Loop> loopsView() noexcept
    {
        return loops;
    }

    [[nodiscard]] Wet step(float inLeft, float inRight, float flushBelow) noexcept
    {
        std::array<float, 2> in{inLeft, inRight};
        std::array<float, 2> out{};
        for (std::size_t c = 0; c < 2; ++c)
        {
            float sum = 0.0f;
            for (std::size_t k = 0; k < 8; ++k)
            {
                auto& line = combs[(c * 8) + k];
                auto& loop = loops[(c * 8) + k];
                const float o = line.tap(loop.length);
                line.write(in[c] + loop.process(o, flushBelow), flushBelow);
                sum += o;
            }
            for (std::size_t k = 0; k < 4; ++k)
            {
                sum = allpasses[(c * 4) + k].process(sum, flushBelow);
            }
            out[c] = sum;
        }
        return {.left = out[0], .right = out[1]};
    }

    [[nodiscard]] bool isSilent() const noexcept
    {
        return std::ranges::all_of(combs, [](const Line& l) { return l.isSilent(); }) &&
               std::ranges::all_of(allpasses, [](const Allpass& a) { return a.line.isSilent(); }) &&
               std::ranges::all_of(loops, [](const Loop& l) { return l.isClear(); });
    }

private:
    [[nodiscard]] static std::size_t scaled(std::size_t n, float scale) noexcept
    {
        return std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(static_cast<float>(n) * scale)));
    }

    std::array<Line, 16> combs;
    std::array<Loop, 16> loops;
    std::array<Allpass, 8> allpasses;
};

/// Four allpasses per channel, then eight lines through a Hadamard matrix.
/// Stereo: the left channel into the even lines, the right into the odd; mono:
/// one chain into all eight. The left output reads the lines + - + - ..., the
/// right + + - - ..., orthogonal patterns.
class Fdn
{
public:
    static constexpr float referenceRate = 44100.0f;
    static constexpr std::array<std::size_t, 8> lineLengths{1307, 1637, 1811, 1933, 2113, 2351, 2647, 2963};
    static constexpr std::array<std::size_t, 4> diffuserLengths{211, 157, 563, 409};
    static constexpr std::array<float, 4> diffuserGains{0.7f, 0.7f, 0.6f, 0.6f};
    static constexpr float excursionSamples = 12.0f; ///< at the reference rate
    static constexpr std::array<float, 2> lfoHz{0.9f, 1.3f};
    /// sqrt(8) for unit vectors in and out, less the 1.9 dB the report
    /// measured over it: the wet's power at Size 0 the input's.
    static constexpr float gainAtUnity = 2.27f;

    void prepare(float scale, float rate)
    {
        excursion = excursionSamples * scale;
        for (std::size_t k = 0; k < 8; ++k)
        {
            loops[k].length = std::max<std::size_t>(
                4, static_cast<std::size_t>(std::lround(static_cast<float>(lineLengths[k]) * scale)));
            lines[k].prepare(loops[k].length + static_cast<std::size_t>(std::ceil(excursion)) + 2);
        }
        for (std::size_t c = 0; c < 2; ++c)
        {
            for (std::size_t k = 0; k < 4; ++k)
            {
                auto& ap = diffusers[(c * 4) + k];
                ap.length = std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(
                                                         static_cast<float>(diffuserLengths[k] + (c * 13)) * scale)));
                ap.g = diffuserGains[k];
                ap.line.prepare(ap.length);
            }
        }
        for (std::size_t k = 0; k < 2; ++k)
        {
            increments[k] =
                static_cast<std::uint64_t>(static_cast<double>(lfoHz[k]) / static_cast<double>(rate) * 0x1p64);
        }
    }

    void reset() noexcept
    {
        for (auto& line : lines)
        {
            line.reset();
        }
        for (auto& ap : diffusers)
        {
            ap.line.reset();
        }
        for (auto& loop : loops)
        {
            loop.clear();
        }
        phases = {0, std::uint64_t{1} << 61U};
    }

    [[nodiscard]] std::span<Loop> loopsView() noexcept
    {
        return loops;
    }

    [[nodiscard]] Wet step(float inLeft, float inRight, bool mono, bool modulated, float flushBelow) noexcept
    {
        std::array<float, 8> inject{};
        if (mono)
        {
            float x = 0.5f * (inLeft + inRight);
            for (std::size_t k = 0; k < 4; ++k)
            {
                x = diffusers[k].process(x, flushBelow);
            }
            constexpr float share = 0.35355339059327373f; // 1 / sqrt(8)
            inject.fill(share * x);
        }
        else
        {
            float l = inLeft;
            float r = inRight;
            for (std::size_t k = 0; k < 4; ++k)
            {
                l = diffusers[k].process(l, flushBelow);
                r = diffusers[4 + k].process(r, flushBelow);
            }
            for (std::size_t k = 0; k < 8; k += 2)
            {
                inject[k] = 0.5f * l;
                inject[k + 1] = 0.5f * r;
            }
        }

        std::array<float, 8> out{};
        if (modulated)
        {
            const auto a = dsp::fastSinCos(phases[0]);
            const auto b = dsp::fastSinCos(phases[1]);
            const std::array<float, 8> m{a.sine, a.cosine, -a.sine, -a.cosine, b.sine, b.cosine, -b.sine, -b.cosine};
            for (std::size_t k = 0; k < 8; ++k)
            {
                // The read moves about the line's length, never below it by
                // more than the excursion.
                out[k] = lines[k].read(static_cast<float>(loops[k].length) + (excursion * m[k]));
            }
            phases[0] += increments[0];
            phases[1] += increments[1];
        }
        else
        {
            for (std::size_t k = 0; k < 8; ++k)
            {
                out[k] = lines[k].tap(loops[k].length);
            }
        }
        std::array<float, 8> fb{};
        for (std::size_t k = 0; k < 8; ++k)
        {
            fb[k] = loops[k].process(out[k], flushBelow);
        }
        hadamard8(fb);
        for (std::size_t k = 0; k < 8; ++k)
        {
            lines[k].write(fb[k] + inject[k], flushBelow);
        }
        constexpr float c = 0.35355339059327373f;
        const float left = c * ((out[0] - out[1]) + (out[2] - out[3]) + (out[4] - out[5]) + (out[6] - out[7]));
        const float right = c * ((out[0] + out[1]) - (out[2] + out[3]) + (out[4] + out[5]) - (out[6] + out[7]));
        return {.left = left, .right = right};
    }

    [[nodiscard]] bool isSilent() const noexcept
    {
        return std::ranges::all_of(lines, [](const Line& l) { return l.isSilent(); }) &&
               std::ranges::all_of(diffusers, [](const Allpass& a) { return a.line.isSilent(); }) &&
               std::ranges::all_of(loops, [](const Loop& l) { return l.isClear(); });
    }

private:
    std::array<Line, 8> lines;
    std::array<Loop, 8> loops;
    std::array<Allpass, 8> diffusers;
    float excursion = 0.0f;
    std::array<std::uint64_t, 2> phases{};
    std::array<std::uint64_t, 2> increments{};
};

/// Dattorro's plate (J. Audio Eng. Soc. 45(9), 1997, figure 1 and table 2),
/// its lengths at 29,761 Hz. Each half: a modulated allpass (-0.7), a delay,
/// the loop's filter (the half's whole gain), an allpass (0.5), a delay;
/// each half's end feeds the other's start.
class Plate
{
public:
    static constexpr float referenceRate = 29761.0f;
    static constexpr std::array<std::size_t, 4> diffuserLengths{142, 107, 379, 277};
    static constexpr std::array<float, 4> diffuserGains{0.75f, 0.75f, 0.625f, 0.625f};
    // Per half: modulated allpass, delay 1, allpass, delay 2.
    static constexpr std::array<std::size_t, 4> leftLengths{672, 4453, 1800, 3720};
    static constexpr std::array<std::size_t, 4> rightLengths{908, 4217, 2656, 3163};
    static constexpr float excursionSamples = 16.0f; ///< at the reference rate
    static constexpr float lfoHz = 1.0f;
    static constexpr float outputGain = 0.6f;
    static constexpr float gainAtUnity =
        1.04f; ///< measured (the report, table 5): the wet's power at Size 0 the input's

    void prepare(float scale, float rate)
    {
        const auto sc = [scale](std::size_t n)
        {
            return std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(static_cast<float>(n) * scale)));
        };
        excursion = excursionSamples * scale;
        for (std::size_t k = 0; k < 4; ++k)
        {
            diffusers[k].length = sc(diffuserLengths[k]);
            diffusers[k].g = diffuserGains[k];
            diffusers[k].line.prepare(diffusers[k].length);
        }
        for (std::size_t h = 0; h < 2; ++h)
        {
            const auto& len = h == 0 ? leftLengths : rightLengths;
            auto& half = halves[h];
            half.modLength = sc(len[0]);
            half.mod.length = half.modLength;
            half.mod.g = -0.7f;
            half.mod.line.prepare(half.modLength + static_cast<std::size_t>(std::ceil(excursion)) + 2);
            half.delay1Length = sc(len[1]);
            half.delay1.prepare(half.delay1Length);
            half.ap.length = sc(len[2]);
            half.ap.g = 0.5f;
            half.ap.line.prepare(half.ap.length);
            half.delay2Length = sc(len[3]);
            half.delay2.prepare(half.delay2Length);
            loops[h].length = half.modLength + half.delay1Length + half.ap.length + half.delay2Length;
        }
        const auto t = [&](std::size_t n)
        {
            return sc(n);
        };
        // Table 2: the left output, then the right; + adds, - subtracts.
        leftTaps = {t(266), t(2974), t(1913), t(1996), t(1990), t(187), t(1066)};
        rightTaps = {t(353), t(3627), t(1228), t(2673), t(2111), t(335), t(121)};
        increment = static_cast<std::uint64_t>(static_cast<double>(lfoHz) / static_cast<double>(rate) * 0x1p64);
    }

    void reset() noexcept
    {
        for (auto& ap : diffusers)
        {
            ap.line.reset();
        }
        for (auto& half : halves)
        {
            half.mod.line.reset();
            half.delay1.reset();
            half.ap.line.reset();
            half.delay2.reset();
        }
        for (auto& loop : loops)
        {
            loop.clear();
        }
        phase = 0;
    }

    [[nodiscard]] std::span<Loop> loopsView() noexcept
    {
        return loops;
    }

    [[nodiscard]] Wet step(float inLeft, float inRight, bool modulated, float flushBelow) noexcept
    {
        float x = 0.5f * (inLeft + inRight);
        for (auto& ap : diffusers)
        {
            x = ap.process(x, flushBelow);
        }
        // Each half's end, before this sample's writes, feeds the other.
        const float endLeft = halves[0].delay2.tap(halves[0].delay2Length);
        const float endRight = halves[1].delay2.tap(halves[1].delay2Length);
        std::array<float, 2> m{0.0f, 0.0f};
        if (modulated)
        {
            const auto sc = dsp::fastSinCos(phase);
            m = {sc.sine, sc.cosine};
            phase += increment;
        }
        const std::array<float, 2> in{x + endRight, x + endLeft};
        for (std::size_t h = 0; h < 2; ++h)
        {
            auto& half = halves[h];
            const float a =
                modulated
                    ? half.mod.processAt(in[h], static_cast<float>(half.modLength) + (excursion * m[h]), flushBelow)
                    : half.mod.process(in[h], flushBelow);
            const float b = half.delay1.tap(half.delay1Length);
            half.delay1.write(a, flushBelow);
            const float c = loops[h].process(b, flushBelow);
            half.delay2.write(half.ap.process(c, flushBelow), flushBelow);
        }
        const auto& l = halves[0];
        const auto& r = halves[1];
        const float left =
            outputGain * (r.delay1.tap(leftTaps[0]) + r.delay1.tap(leftTaps[1]) - r.ap.line.tap(leftTaps[2]) +
                          r.delay2.tap(leftTaps[3]) - l.delay1.tap(leftTaps[4]) - l.ap.line.tap(leftTaps[5]) -
                          l.delay2.tap(leftTaps[6]));
        const float right =
            outputGain * (l.delay1.tap(rightTaps[0]) + l.delay1.tap(rightTaps[1]) - l.ap.line.tap(rightTaps[2]) +
                          l.delay2.tap(rightTaps[3]) - r.delay1.tap(rightTaps[4]) - r.ap.line.tap(rightTaps[5]) -
                          r.delay2.tap(rightTaps[6]));
        return {.left = left, .right = right};
    }

    [[nodiscard]] bool isSilent() const noexcept
    {
        const bool diffused = std::ranges::all_of(diffusers, [](const Allpass& a) { return a.line.isSilent(); });
        const bool tank = std::ranges::all_of(
            halves, [](const Half& h)
            { return h.mod.line.isSilent() && h.delay1.isSilent() && h.ap.line.isSilent() && h.delay2.isSilent(); });
        return diffused && tank && std::ranges::all_of(loops, [](const Loop& l) { return l.isClear(); });
    }

private:
    struct Half
    {
        Allpass mod;
        std::size_t modLength = 1;
        Line delay1;
        std::size_t delay1Length = 1;
        Allpass ap;
        Line delay2;
        std::size_t delay2Length = 1;
    };

    std::array<Allpass, 4> diffusers;
    std::array<Half, 2> halves;
    std::array<Loop, 2> loops;
    std::array<std::size_t, 7> leftTaps{};
    std::array<std::size_t, 7> rightTaps{};
    float excursion = 0.0f;
    std::uint64_t phase = 0;
    std::uint64_t increment = 0;
};

// --- The processor -----------------------------------------------------------------------------

class Reverb
{
public:
    explicit Reverb(const Settings& s = {}) noexcept : settings(s)
    {
        fade.setCurrentAndTarget(1.0f);
        width.setCurrentAndTarget(1.0f);
        size.setCurrentAndTarget(0.5f);
        dryWet.setCurrentAndTarget(0.0f);
    }

    /// Size, 0-1 (the knob's 0-10).
    void setSize(float v) noexcept
    {
        size.setTarget(std::clamp(v, 0.0f, 1.0f));
    }
    void setSizeImmediately(float v) noexcept
    {
        size.setCurrentAndTarget(std::clamp(v, 0.0f, 1.0f));
    }
    /// Damp, 0-1 (the knob's 0-10).
    void setDamp(float v) noexcept
    {
        damp.setTarget(std::clamp(v, 0.0f, 1.0f));
    }
    void setDampImmediately(float v) noexcept
    {
        damp.setCurrentAndTarget(std::clamp(v, 0.0f, 1.0f));
    }
    /// PreDelay in ms, 0-200, taken in whole samples.
    void setPredelay(float ms) noexcept
    {
        predelayMs = std::clamp(ms, 0.0f, maxPredelayMs);
        predelay.setTarget(static_cast<float>(predelaySamples()));
        tapPending = predelaySamples();
    }
    void setPredelayImmediately(float ms) noexcept
    {
        predelayMs = std::clamp(ms, 0.0f, maxPredelayMs);
        predelay.setCurrentAndTarget(static_cast<float>(predelaySamples()));
        tapFrom = predelaySamples();
        tapTo = tapFrom;
        tapPending = tapFrom;
        tapCount = 0;
    }
    /// Width, 0 (mono) to 1.
    void setWidth(float v) noexcept
    {
        width.setTarget(std::clamp(v, 0.0f, 1.0f));
    }
    void setWidthImmediately(float v) noexcept
    {
        width.setCurrentAndTarget(std::clamp(v, 0.0f, 1.0f));
    }
    /// Dry/Wet, 0 (dry) to 1.
    void setDryWet(float v) noexcept
    {
        dryWet.setTarget(std::clamp(v, 0.0f, 1.0f));
    }
    void setDryWetImmediately(float v) noexcept
    {
        dryWet.setCurrentAndTarget(std::clamp(v, 0.0f, 1.0f));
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
        rate = spec.sampleRate;
        for (auto* s : {&size, &damp, &width, &dryWet})
        {
            s->setRampTime(settings.rampSeconds);
            s->prepare(spec);
        }
        fade.setRampTime(fadeSeconds);
        fade.prepare(spec);
        predelay.setRampTime(settings.predelayChange == PredelayChange::ramp ? settings.predelayRampSeconds : 0.0f);
        predelay.prepare(spec);
        tapLength = std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(fadeSeconds * rate)));
        const auto maxPre = static_cast<std::size_t>(std::ceil(maxPredelayMs * 0.001f * rate)) + 4;
        for (auto& line : predelayLines)
        {
            line.prepare(maxPre);
        }
        const auto scaleFor = [&](float reference)
        {
            return settings.scaleToRate ? rate / reference : 1.0f;
        };
        switch (settings.topology)
        {
        case Topology::combs:
            combs.prepare(scaleFor(Combs::referenceRate));
            break;
        case Topology::fdn:
            fdn.prepare(scaleFor(Fdn::referenceRate), rate);
            break;
        case Topology::plate:
            plate.prepare(scaleFor(Plate::referenceRate), rate);
            break;
        }
        // The level's reference: the mean squared pass gain at Size 0.
        meanSquareAtZero = meanSquareGain(0.0f);
        setPredelayImmediately(predelayMs);
        reset();
    }

    void reset() noexcept
    {
        for (auto* s : {&size, &damp, &width, &dryWet})
        {
            s->reset();
        }
        fade.reset();
        predelay.reset();
        tapFrom = static_cast<std::size_t>(predelay.currentValue());
        tapTo = tapFrom;
        tapPending = tapFrom;
        tapCount = 0;
        gridCount = 0;
        running = false;
        resetState();
    }

    [[nodiscard]] float latencySamples() const noexcept
    {
        return 0.0f;
    }

    /// Every line silent for longer than any read reaches, and every loop
    /// state exactly 0.
    [[nodiscard]] bool isAtRest() const noexcept
    {
        if (!std::ranges::all_of(predelayLines, [](const Line& l) { return l.isSilent(); }))
        {
            return false;
        }
        switch (settings.topology)
        {
        case Topology::combs:
            return combs.isSilent();
        case Topology::fdn:
            return fdn.isSilent();
        case Topology::plate:
            return plate.isSilent();
        }
        return true;
    }

    /// The loops' current filters (for the tests and the report).
    [[nodiscard]] std::span<Loop> loops() noexcept
    {
        switch (settings.topology)
        {
        case Topology::combs:
            return combs.loopsView();
        case Topology::fdn:
            return fdn.loopsView();
        case Topology::plate:
            return plate.loopsView();
        }
        return {};
    }

    [[nodiscard]] float inputGain() const noexcept
    {
        return levelGain;
    }

    /// The decay time at DC, in seconds, of a loop `lengthSamples` long at
    /// Size `s` (0-1): the law's T60 under decayTime, the pass gain's under
    /// feedback.
    [[nodiscard]] float decaySecondsAt(float s, float lengthSamples) const noexcept
    {
        if (settings.sizeLaw == SizeLaw::decayTime)
        {
            return decaySecondsFor(settings, s);
        }
        return -3.0f * lengthSamples / (rate * std::log10(feedbackGainFor(s)));
    }

    void process(const dsp::AudioBlock& block) noexcept
    {
        const auto n = block.numSamples();
        const auto numChannels = std::min<std::size_t>({block.numChannels(), hostSpec.numChannels, 2});
        if (n == 0 || numChannels == 0)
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
        const bool crossfading = settings.switching == Switching::crossfade;
        const bool mono = settings.input == Input::mono;
        const float flush = settings.flushBelow;
        const auto left = block.channel(0);
        const auto right = block.channel(numChannels > 1 ? 1 : 0);
        for (std::size_t i = 0; i < n; ++i)
        {
            const float gate = crossfading ? fade.next() : 1.0f;
            if (crossfading && !isOn && !(gate > 0.0f))
            {
                // Faded out: stops at its last sample above 0, the ramps with
                // it; starts fresh when switched on.
                running = false;
                return;
            }
            const float s = size.next();
            const float d = damp.next();
            const float w = width.next();
            const float mix = dryWet.next();
            if (settings.loopUpdate == LoopUpdate::grid)
            {
                if (gridCount % gridSamples == 0)
                {
                    updateLoops(s, d);
                }
                ++gridCount;
            }
            else if (s > lastSize || s < lastSize || d > lastDamp || d < lastDamp)
            {
                updateLoops(s, d);
            }

            const float dryL = left[i];
            const float dryR = numChannels > 1 ? right[i] : dryL;
            const float g = levelGain * (settings.fadeWrites && crossfading ? gate : 1.0f);
            predelayLines[0].write(g * dryL, flush);
            predelayLines[1].write(g * dryR, flush);
            const float pl = predelayed(predelayLines[0]);
            const float pr = predelayed(predelayLines[1]);
            advancePredelay();

            Wet wet{};
            switch (settings.topology)
            {
            case Topology::combs:
                wet = mono ? combs.step(0.5f * (pl + pr), 0.5f * (pl + pr), flush) : combs.step(pl, pr, flush);
                break;
            case Topology::fdn:
                wet = fdn.step(pl, pr, mono, settings.modulated, flush);
                break;
            case Topology::plate:
                wet = plate.step(pl, pr, settings.modulated, flush);
                break;
            }
            const float mid = 0.5f * (wet.left + wet.right);
            const float side = 0.5f * w * (wet.left - wet.right);
            const float wl = mid + side;
            const float wr = mid - side;
            float dryGain = 1.0f - mix;
            float wetGain = mix;
            if (settings.mixLaw == MixLaw::equalPower)
            {
                dryGain = std::sin(0.5f * std::numbers::pi_v<float> * (1.0f - mix));
                wetGain = std::sin(0.5f * std::numbers::pi_v<float> * mix);
            }
            float outL = (dryGain * dryL) + (wetGain * wl);
            float outR = (dryGain * dryR) + (wetGain * wr);
            if (crossfading)
            {
                outL = ((1.0f - gate) * dryL) + (gate * outL);
                outR = ((1.0f - gate) * dryR) + (gate * outR);
            }
            left[i] = outL;
            if (numChannels > 1)
            {
                right[i] = outR;
            }
        }
    }

private:
    [[nodiscard]] std::size_t predelaySamples() const noexcept
    {
        const float r = rate > 0.0f ? rate : 48000.0f;
        return static_cast<std::size_t>(std::lround(predelayMs * 0.001f * r));
    }

    /// The predelay line's output this sample (its input already written).
    [[nodiscard]] float predelayed(const Line& line) const noexcept
    {
        if (settings.predelayChange == PredelayChange::ramp)
        {
            const float at = predelay.currentValue();
            if (!predelay.isSmoothing())
            {
                return line.tap(static_cast<std::size_t>(at) + 1);
            }
            return line.read(std::max(at + 1.0f, 2.0f));
        }
        const float to = line.tap(tapTo + 1);
        if (tapCount == 0)
        {
            return to;
        }
        const float t = 1.0f - (static_cast<float>(tapCount) / static_cast<float>(tapLength));
        return (t * to) + ((1.0f - t) * line.tap(tapFrom + 1));
    }

    void advancePredelay() noexcept
    {
        if (settings.predelayChange == PredelayChange::ramp)
        {
            static_cast<void>(predelay.next());
            return;
        }
        if (tapCount > 0)
        {
            --tapCount;
        }
        if (tapCount == 0 && tapPending != tapTo)
        {
            tapFrom = tapTo;
            tapTo = tapPending;
            tapCount = tapLength;
        }
    }

    [[nodiscard]] float meanSquareGain(float s) noexcept
    {
        float sum = 0.0f;
        const auto all = loops();
        for (const auto& loop : all)
        {
            const float g = settings.sizeLaw == SizeLaw::feedback
                                ? feedbackGainFor(s)
                                : gainForDecay(static_cast<float>(loop.length), rate, decaySecondsFor(settings, s));
            sum += g * g;
        }
        return all.empty() ? 0.0f : sum / static_cast<float>(all.size());
    }

    [[nodiscard]] float unityGain() const noexcept
    {
        switch (settings.topology)
        {
        case Topology::combs:
            return Combs::gainAtUnity;
        case Topology::fdn:
            return Fdn::gainAtUnity;
        case Topology::plate:
            return Plate::gainAtUnity;
        }
        return 1.0f;
    }

    void updateLoops(float s, float d) noexcept
    {
        lastSize = s;
        lastDamp = d;
        const float t60 = decaySecondsFor(settings, s);
        float sum = 0.0f;
        auto all = loops();
        for (auto& loop : all)
        {
            const float g0 = settings.sizeLaw == SizeLaw::feedback
                                 ? feedbackGainFor(s)
                                 : gainForDecay(static_cast<float>(loop.length), rate, t60);
            loop.filter = loopFilterFor(settings, g0, d, rate);
            sum += g0 * g0;
        }
        const float meanSquare = sum / static_cast<float>(all.size());
        const float atZero = std::sqrt(1.0f - meanSquareAtZero);
        const float now = std::sqrt(1.0f - meanSquare);
        switch (settings.level)
        {
        case Level::power:
            levelGain = unityGain() * now;
            break;
        case Level::half:
            levelGain = unityGain() * std::sqrt(now * atZero);
            break;
        case Level::none:
            levelGain = unityGain() * atZero;
            break;
        }
    }

    void resetState() noexcept
    {
        for (auto& line : predelayLines)
        {
            line.reset();
        }
        combs.reset();
        fdn.reset();
        plate.reset();
        if (rate > 0.0f)
        {
            updateLoops(size.currentValue(), damp.currentValue());
        }
    }

    Settings settings;
    dsp::ProcessSpec hostSpec{};
    float rate = 0.0f;
    dsp::LinearSmoother size;
    dsp::LinearSmoother damp;
    dsp::LinearSmoother width;
    dsp::LinearSmoother dryWet;
    dsp::LinearSmoother fade;
    dsp::LinearSmoother predelay; ///< in samples (PredelayChange::ramp)
    float predelayMs = 0.0f;
    std::size_t tapFrom = 0;
    std::size_t tapTo = 0;
    std::size_t tapPending = 0;
    std::size_t tapCount = 0;
    std::size_t tapLength = 1;
    std::array<Line, 2> predelayLines;
    Combs combs;
    Fdn fdn;
    Plate plate;
    std::size_t gridCount = 0;
    float lastSize = -1.0f;
    float lastDamp = -1.0f;
    float levelGain = 1.0f;
    float meanSquareAtZero = 0.0f;
    bool isOn = true;
    bool running = false;
};

} // namespace anoesis::test::reverb
