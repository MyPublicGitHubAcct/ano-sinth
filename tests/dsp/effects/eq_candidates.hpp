// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The EQ's stage-1 candidates (M1.7 task 4; docs/dsp/eq.md), each as a
// setting of one stereo processor built on the library's LinearSmoother.
// Sylenth1's equalizer has Bass, BassFreq, Treble and TrebleFreq, boosts only
// ("If the Bass and Treble knob are both set to 0, the sound will be
// unchanged"), "will automatically normalize the volume level whenever bass
// or treble is added" (manual p. 25), and since v2.2 has a "2-pole equalizer
// mode for steeper curves". The template gives Bass and Treble 0-15 dB,
// BassFreq 13.75-880 Hz and TrebleFreq 440-28160 Hz, both six octaves,
// exponential, and the mode as 1-Pole or 2-Pole. The candidates:
//
// - **The shelves:** each band is the input plus a correction, so 0 dB is
//   the input to the bit: bass y = x + (G - 1) lp, treble y = x + (G - 1) hp.
//   1-pole mode is one first-order section (6 dB an octave at most). 2-pole
//   mode is one of:
//   - **a shelf**: a state-variable filter (R = 1/sqrt 2) with zeros of the
//     poles' damping, sqrt G above them: y = x + (G - 1) lp + 2R (sqrt G - 1) bp;
//   - **the band added**: the same filter, y = x + (G - 1) lp alone (its zeros'
//     Q grows with G);
//   - **a cascade**: two first-order sections of sqrt G each.
// - **What the frequency means:** the boosted band's **corner** (the pole at
//   the knob: the boost full below BassFreq and fading above it), the
//   shelf's **midpoint** (half the boost in dB at the knob), or its **outer
//   end** (the zero at the knob: the boost gone by BassFreq). The cutoff is
//   the knob's frequency over r^alpha for the bass and times it for the
//   treble, r = G in 1-pole mode and sqrt G in 2-pole, alpha 0, 1/2 or 1.
// - **The frequency map** (TrebleFreq reaches 28.16 kHz, above Nyquist at
//   44.1 and 48 kHz):
//   - bilinear: TPT, g = tan(pi f / fs) at the knob's frequency, clamped at
//     0.49 fs, then scaled by the ratio above (the design warped about the
//     knob, the phaser's lesson);
//   - unwarped: TPT, g = pi f / fs times the ratio: any f;
//   - exponential: first-order sections only, the classic one-pole
//     lp += a (x - lp), a = 1 - exp(-2 pi f_c / fs): any f;
//   - matched: first-order sections only, a direct-form section whose
//     magnitude matches the analog design's at DC, at Nyquist, and at the
//     shelf's midpoint (or fs/4 if that is higher), in closed form.
//   The state-variable shapes take bilinear for exponential and matched.
// - **The normalization:** a gain on the output:
//   - none;
//   - each band by its own boost, 1 / (Gb Gt);
//   - by the larger boost, 1 / max(Gb, Gt);
//   - by the response's peak: its largest |H| on 64 frequencies, DC and 63
//     log-spaced from 10 Hz to Nyquist, each held as tan(w/2), 1 - cos w and
//     sin w so that float stays accurate near DC;
//   - by its loudness: the K-weighted (ITU-R BS.1770) power of pink noise,
//     64 frequencies log-spaced over 20 Hz-20 kHz.
//   Recomputed at each host sample where a knob moved, or on a 32-sample grid
//   counted from reset(), interpolated linearly (a grid point late).
// - **The mode change:** hard (the new mode's filters start empty at the
//   sample) or a 10 ms crossfade between the two modes.
// - **The switch:** skip or a 10 ms crossfade, as the other effects'.
// - **Ramps:** each knob a 10 ms linear ramp at host samples (Bass and Treble
//   in dB, the frequencies in octaves), or steps.
// - **Denormals:** the states flushed below FLT_MIN every 64 samples
//   counted from the start (flushGridSamples; once a block until M1.7 task 8
//   found that the blocks then change a decay), or not.
//
// Laws are working hypotheses (the demo measures them in M1.13). Nothing
// allocates after prepare().

#pragma once

#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/denormals.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/math/fast_math.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

namespace anoesis::test::eq
{

namespace dsp = anoesis::dsp;

// --- The settings ------------------------------------------------------------------------------

enum class Shape : std::uint8_t
{
    shelf,   ///< 2-pole: an SVF shelf, zeros with the poles' damping, sqrt G above them (monotonic)
    added,   ///< 2-pole: the SVF's x + (G - 1) lp alone (the zeros' Q grows with G)
    cascade, ///< 2-pole: two first-order sections of sqrt G each
};

enum class Meaning : std::uint8_t
{
    corner,   ///< the boosted band's corner: the pole at the knob
    midpoint, ///< half the boost (in dB) at the knob
    outerEnd, ///< the zero at the knob: the boost gone (bass) or begun (treble) there
};

enum class Map : std::uint8_t
{
    bilinear,    ///< TPT, g = tan(pi f / fs) at the knob, clamped at highestCutoffFraction fs, times the ratio
    unwarped,    ///< TPT, g = pi f / fs times the ratio: any f
    exponential, ///< first-order: lp += a (x - lp), a = 1 - exp(-2 pi f_c / fs); SVF shapes bilinear
    matched,     ///< first-order: the analog magnitude at DC, Nyquist and the midpoint; SVF shapes bilinear
};

enum class Normalization : std::uint8_t
{
    none,     ///< the boosts as they are
    each,     ///< 1 / (Gb Gt)
    larger,   ///< 1 / max(Gb, Gt)
    peak,     ///< 1 / the response's largest |H| on the grid
    loudness, ///< 1 / sqrt(the K-weighted mean of |H|^2 over pink noise)
};

enum class Switching : std::uint8_t
{
    skip,      ///< off: the input; on: a fresh processor from its sample
    crossfade, ///< a 10 ms linear crossfade between the input and the effect
};

enum class ModeChange : std::uint8_t
{
    hard,      ///< the new mode's filters start empty at the sample
    crossfade, ///< 10 ms between the two modes, both running meanwhile
};

struct Settings
{
    Shape twoPoleShape = Shape::shelf;
    Meaning meaning = Meaning::corner;
    Map map = Map::matched; ///< the SVF shapes take bilinear
    Normalization normalization = Normalization::peak;
    Switching switching = Switching::crossfade;
    ModeChange modeChange = ModeChange::crossfade;
    float rampSeconds = 0.01f; ///< every knob's ramp; 0 steps
    /// The normalization's update: every host sample a knob moved (1), or at
    /// every N-th host sample counted from reset() where one moved since the
    /// last, interpolated linearly over the next N (a grid point late).
    std::size_t normalizationInterval = 32;
    bool flushStates = true;
};

// --- The laws ----------------------------------------------------------------------------------

inline constexpr float maxBoostDb = 15.0f;
inline constexpr float lowestBassHz = 13.75f;
inline constexpr float highestBassHz = 880.0f;
inline constexpr float lowestTrebleHz = 440.0f;
inline constexpr float highestTrebleHz = 28160.0f;
inline constexpr float frequencyOctaves = 6.0f; ///< each frequency knob's span
inline constexpr float highestCutoffFraction = 0.49f;
inline constexpr float twoPoleDamping = 0.70710678118654752f; ///< R: Butterworth poles
inline constexpr std::size_t gridPoints = 64;
inline constexpr float fadeSeconds = 0.01f;
inline constexpr double lowestGridHz = 10.0;
inline constexpr double lowestPinkHz = 20.0;
inline constexpr double highestPinkHz = 20000.0;
/// dB to log2 of the amplitude: log2(10) / 20.
inline constexpr float log2PerDb = 0.16609640474436813f;

/// Bass or Treble's boost in dB at host value `v` (0-1), linear (the template).
[[nodiscard]] constexpr float boostDbFor(float v) noexcept
{
    return maxBoostDb * std::clamp(v, 0.0f, 1.0f);
}

/// BassFreq at host value `v`: 13.75 Hz x 64^v (the template's converter).
[[nodiscard]] inline float bassHzFor(float v) noexcept
{
    return lowestBassHz * std::exp2(frequencyOctaves * std::clamp(v, 0.0f, 1.0f));
}

/// TrebleFreq at host value `v`: 440 Hz x 64^v.
[[nodiscard]] inline float trebleHzFor(float v) noexcept
{
    return lowestTrebleHz * std::exp2(frequencyOctaves * std::clamp(v, 0.0f, 1.0f));
}

/// A boost's amplitude gain: exactly 1 at 0 dB.
[[nodiscard]] inline float gainFor(float db) noexcept
{
    return dsp::fastExp2(db * log2PerDb);
}

/// The factor between the knob's frequency and the filter's cutoff: the
/// bass's cutoff is the knob over it, the treble's the knob times it.
[[nodiscard]] inline float cutoffRatio(Meaning meaning, bool twoPole, float gain) noexcept
{
    const float r = twoPole ? std::sqrt(gain) : gain;
    switch (meaning)
    {
    case Meaning::corner:
        return 1.0f;
    case Meaning::midpoint:
        return std::sqrt(r);
    case Meaning::outerEnd:
        return r;
    }
    return 1.0f;
}

/// The TPT integrator's gain for a frequency `hz` (bilinear or unwarped).
[[nodiscard]] inline float integratorGain(Map map, float hz, float rate) noexcept
{
    if (map == Map::unwarped)
    {
        return std::numbers::pi_v<float> * hz / rate;
    }
    return std::tan(std::numbers::pi_v<float> * std::min(hz, highestCutoffFraction * rate) / rate);
}

/// The ITU-R BS.1770 K-weighting's power gain at `hz` (its two published
/// 48 kHz biquads, read at the same frequency at any rate).
[[nodiscard]] inline double kWeightingPower(double hz) noexcept
{
    const double w = 2.0 * std::numbers::pi * std::min(hz, 23999.0) / 48000.0;
    const std::complex<double> z1 = std::polar(1.0, -w);
    const std::complex<double> z2 = z1 * z1;
    const auto shelf = (1.53512485958697 - (2.69169618940638 * z1) + (1.19839281085285 * z2)) /
                       (1.0 - (1.69065929318241 * z1) + (0.73248077421585 * z2));
    const auto highpass = (1.0 - (2.0 * z1) + z2) / (1.0 - (1.99004745483398 * z1) + (0.99007225036621 * z2));
    return std::norm(shelf * highpass);
}

enum class Side : std::uint8_t
{
    bass,
    treble,
};

/// A first-order section. TPT: `a` is g / (1 + g); exponential: `a` is
/// 1 - p; both y = x + lpMix lp + hpMix (x - lp). Matched: y = b0 x + b1 x1 -
/// a1 y1.
struct Section
{
    float a = 0.0f;
    float g = 0.0f;
    float lpMix = 0.0f;
    float hpMix = 0.0f;
    float b0 = 1.0f;
    float b1 = 0.0f;
    float a1 = 0.0f;
    float sum = 1.0f;       ///< b0 + b1, as designed (not rounded from them)
    float onePlusA1 = 1.0f; ///< 1 + a1, as designed
};

/// One band's coefficients: `sections` first-order sections, or the SVF's
/// a1, a2, a3 and its corrections' mixes.
struct Band
{
    float gain = 1.0f;
    bool svf = false;
    std::size_t sections = 1;
    Section section;
    float g = 0.0f;
    float a1 = 1.0f;
    float a2 = 0.0f;
    float a3 = 0.0f;
    float lpMix = 0.0f;
    float bpMix = 0.0f;
    float hpMix = 0.0f;
};

/// A matched first-order shelf of gain `gain` with its pole at `cutoffHz`:
/// the analog magnitude at DC, at Nyquist and at the midpoint (or fs/4).
[[nodiscard]] inline Section matchedSection(Side side, float gain, float cutoffHz, float rate) noexcept
{
    Section s;
    if (!(gain > 1.0f))
    {
        return s; // the identity, to the bit
    }
    const float wc = 2.0f * std::numbers::pi_v<float> * cutoffHz;
    const auto mag2 = [&](float w)
    {
        const float w2 = w * w;
        const float wc2 = wc * wc;
        const float g2 = gain * gain;
        return side == Side::bass ? (w2 + (g2 * wc2)) / (w2 + wc2) : ((g2 * w2) + wc2) / (w2 + wc2);
    };
    const float h0 = side == Side::bass ? gain : 1.0f;
    const float nyquist = std::numbers::pi_v<float> * rate;
    const float hPi2 = mag2(nyquist);
    const float mid = side == Side::bass ? wc * std::sqrt(gain) : wc / std::sqrt(gain);
    const float wm = std::min(mid / rate, 0.5f * std::numbers::pi_v<float>);
    // Matching |H|^2 at DC, wm and Nyquist leaves ((1 + a1) / (1 - a1))^2 =
    // tan^2(wm / 2) (|H(wm)|^2 - |H(pi)|^2) / (|H(0)|^2 - |H(wm)|^2), and for
    // either shelf the gain cancels out of that ratio: only the pole sets a1.
    const float om = wm * rate;
    const float t = std::tan(0.5f * wm) * wc *
                    std::sqrt(((nyquist * nyquist) - (om * om)) / ((om * om) * ((nyquist * nyquist) + (wc * wc))));
    s.a1 = (t - 1.0f) / (t + 1.0f);
    s.onePlusA1 = 2.0f * t / (t + 1.0f);
    s.sum = h0 * s.onePlusA1;
    const float difference = std::sqrt(hPi2) * (2.0f / (t + 1.0f));
    s.b0 = 0.5f * (s.sum + difference);
    s.b1 = 0.5f * (s.sum - difference);
    return s;
}

/// A first-order section of gain `gain` for the knob's `hz`.
[[nodiscard]] inline Section sectionFor(Map map, Side side, float gain, float hz, float ratio, float rate) noexcept
{
    const float cutoff = side == Side::bass ? hz / ratio : hz * ratio;
    if (map == Map::matched)
    {
        return matchedSection(side, gain, cutoff, rate);
    }
    Section s;
    if (map == Map::exponential)
    {
        s.a = 1.0f - std::exp(-2.0f * std::numbers::pi_v<float> * cutoff / rate);
    }
    else
    {
        const float atKnob = integratorGain(map, hz, rate);
        s.g = side == Side::bass ? atKnob / ratio : atKnob * ratio;
        s.a = s.g / (1.0f + s.g);
    }
    s.lpMix = side == Side::bass ? gain - 1.0f : 0.0f;
    s.hpMix = side == Side::treble ? gain - 1.0f : 0.0f;
    return s;
}

/// A band's coefficients for a boost `gain` at the knob's `hz`.
[[nodiscard]] inline Band bandFor(const Settings& s, bool twoPole, Side side, float gain, float hz, float rate) noexcept
{
    Band b{.gain = gain};
    const float ratio = cutoffRatio(s.meaning, twoPole, gain);
    if (!twoPole || s.twoPoleShape == Shape::cascade)
    {
        b.sections = twoPole ? 2 : 1;
        b.section = sectionFor(s.map, side, twoPole ? std::sqrt(gain) : gain, hz, ratio, rate);
        return b;
    }
    // Warped at the knob's frequency, then scaled: the analog design warped
    // about the knob, so its point there (the corner, the midpoint or the
    // zero) is exact (the phaser's lesson).
    const Map map = s.map == Map::unwarped ? Map::unwarped : Map::bilinear;
    const float atKnob = integratorGain(map, hz, rate);
    const float g = side == Side::bass ? atKnob / ratio : atKnob * ratio;
    constexpr float k = 2.0f * twoPoleDamping;
    b.svf = true;
    b.g = g;
    b.a1 = 1.0f / (1.0f + (g * (g + k)));
    b.a2 = g * b.a1;
    b.a3 = g * b.a2;
    b.lpMix = side == Side::bass ? gain - 1.0f : 0.0f;
    b.hpMix = side == Side::treble ? gain - 1.0f : 0.0f;
    b.bpMix = s.twoPoleShape == Shape::shelf ? k * (std::sqrt(gain) - 1.0f) : 0.0f;
    return b;
}

/// A section's response at z^-1 = `z1`, in T (float as the processor's
/// normalization computes it, double for measurement).
template <typename T>
[[nodiscard]] std::complex<T> sectionResponse(Map map, const Section& c, std::complex<T> z1) noexcept
{
    const T one{1};
    if (map == Map::matched)
    {
        return (T(c.b0) + (T(c.b1) * z1)) / (one + (T(c.a1) * z1));
    }
    std::complex<T> lp;
    if (map == Map::exponential)
    {
        lp = T(c.a) / (one - ((one - T(c.a)) * z1));
    }
    else
    {
        const T g = c.g;
        lp = g * (one + z1) / ((one + g) - ((one - g) * z1));
    }
    return one + (T(c.lpMix) * lp) + (T(c.hpMix) * (one - lp));
}

/// A band's response at z^-1 = `z1` and z^-2 = `z2`.
template <typename T>
[[nodiscard]] std::complex<T> bandResponse(const Settings& s, const Band& b, std::complex<T> z1,
                                           std::complex<T> z2) noexcept
{
    const T one{1};
    if (!b.svf)
    {
        const auto h = sectionResponse(s.map, b.section, z1);
        return b.sections == 2 ? h * h : h;
    }
    const T k = T(2) * T(twoPoleDamping);
    const T g = b.g;
    const std::complex<T> d =
        (one + (g * k) + (g * g)) + (T(2) * ((g * g) - one) * z1) + ((one - (g * k) + (g * g)) * z2);
    const std::complex<T> lp = g * g * (one + z1) * (one + z1) / d;
    const std::complex<T> bp = g * (one - z2) / d;
    const std::complex<T> hp = (one - z1) * (one - z1) / d;
    return one + (T(b.lpMix) * lp) + (T(b.bpMix) * bp) + (T(b.hpMix) * hp);
}

/// One grid frequency, held in the forms that keep float accurate near DC
/// and Nyquist: tan(w/2) (a bilinear filter's response is its analog
/// prototype's at j tan(w/2)), 1 - cos w (as 2 sin^2(w/2)) and sin w for the
/// direct forms. Built from z^-1 directly, float cancels near DC: the first
/// prototype's peak law was off by +3.6/-4.7 dB over random settings.
struct GridPoint
{
    float t = 0.0f;   ///< tan(w/2); unused at Nyquist
    float c1 = 0.0f;  ///< 1 - cos w
    float sin = 0.0f; ///< sin w
    bool nyquist = false;
    float weight = 1.0f;
};

struct Grid
{
    std::array<GridPoint, gridPoints> points{};
    float weightSum = 0.0f;
};

/// `gridPoints` frequencies log-spaced from `lowHz` to `highHz` (DC first if
/// `withDc`; `highHz` at Nyquist is Nyquist), each weighted by the
/// K-weighting if `kWeighted` (and the two ends by half: the trapezoid rule
/// over log frequency, pink noise's equal power per octave), else by 1.
[[nodiscard]] inline Grid logGrid(double lowHz, double highHz, double rate, bool withDc, bool kWeighted) noexcept
{
    Grid grid;
    const std::size_t first = withDc ? 1 : 0;
    const auto steps = static_cast<double>(gridPoints - first - 1);
    for (std::size_t i = first; i < gridPoints; ++i)
    {
        const double t = static_cast<double>(i - first) / steps;
        const double hz = lowHz * std::pow(highHz / lowHz, t);
        const double w = 2.0 * std::numbers::pi * hz / rate;
        auto& p = grid.points[i];
        p.nyquist = i + 1 == gridPoints && !(hz < 0.5 * rate);
        p.t = p.nyquist ? 0.0f : static_cast<float>(std::tan(0.5 * w));
        p.c1 = static_cast<float>(2.0 * std::sin(0.5 * w) * std::sin(0.5 * w));
        p.sin = p.nyquist ? 0.0f : static_cast<float>(std::sin(w));
        p.weight = kWeighted ? static_cast<float>(kWeightingPower(hz)) : 1.0f;
        if (kWeighted && (i == first || i + 1 == gridPoints))
        {
            p.weight *= 0.5f; // the trapezoid rule: a boosted end isn't counted twice over
        }
    }
    for (const auto& p : grid.points)
    {
        grid.weightSum += p.weight;
    }
    return grid;
}

/// |H|^2 of a section at a grid point, in float, as |N|^2 / |D|^2 with
/// real arithmetic only (a complex float division is the slow, Annex G path).
[[nodiscard]] inline float sectionPower(Map map, const Section& c, const GridPoint& p) noexcept
{
    float nRe = 0.0f;
    float nIm = 0.0f;
    float dRe = 0.0f;
    float dIm = 0.0f;
    if (map == Map::matched)
    {
        nRe = c.sum - (c.b1 * p.c1);
        nIm = c.b1 * p.sin;
        dRe = c.onePlusA1 - (c.a1 * p.c1);
        dIm = c.a1 * p.sin;
    }
    else if (map == Map::exponential)
    {
        // lp = a / D, D = a + (1 - a)(1 - z^-1): H = (D (1 + hpMix) + a (lpMix - hpMix)) / D.
        const float pole = 1.0f - c.a;
        dRe = c.a + (pole * p.c1);
        dIm = pole * p.sin;
        nRe = (dRe * (1.0f + c.hpMix)) + (c.a * (c.lpMix - c.hpMix));
        nIm = dIm * (1.0f + c.hpMix);
    }
    else
    {
        if (p.nyquist)
        {
            return (1.0f + c.hpMix) * (1.0f + c.hpMix);
        }
        // lp = g / (g + j t): H = (g (1 + lpMix) + j t (1 + hpMix)) / (g + j t).
        nRe = c.g * (1.0f + c.lpMix);
        nIm = p.t * (1.0f + c.hpMix);
        dRe = c.g;
        dIm = p.t;
    }
    return ((nRe * nRe) + (nIm * nIm)) / ((dRe * dRe) + (dIm * dIm));
}

/// |H|^2 of a band at a grid point, in float (real arithmetic only).
[[nodiscard]] inline float bandPower(const Settings& s, const Band& b, const GridPoint& p) noexcept
{
    if (!b.svf)
    {
        const float h = sectionPower(s.map, b.section, p);
        return b.sections == 2 ? h * h : h;
    }
    if (p.nyquist)
    {
        return (1.0f + b.hpMix) * (1.0f + b.hpMix);
    }
    // At s = j t: D = g^2 - t^2 + j k g t; H = (D + lpMix g^2 + bpMix j g t -
    // hpMix t^2) / D.
    constexpr float k = 2.0f * twoPoleDamping;
    const float g2 = b.g * b.g;
    const float t2 = p.t * p.t;
    const float gt = b.g * p.t;
    const float dRe = g2 - t2;
    const float dIm = k * gt;
    const float nRe = dRe + (b.lpMix * g2) - (b.hpMix * t2);
    const float nIm = dIm + (b.bpMix * gt);
    return ((nRe * nRe) + (nIm * nIm)) / ((dRe * dRe) + (dIm * dIm));
}

/// The two grids at a rate.
struct Grids
{
    Grid peak;
    Grid pink;
};

[[nodiscard]] inline Grids gridsFor(double rate) noexcept
{
    return {
        .peak = logGrid(lowestGridHz, 0.5 * rate, rate, true, false),
        .pink = logGrid(lowestPinkHz, std::min(highestPinkHz, 0.5 * rate), rate, false, true),
    };
}

/// The normalization gain for the bands `bass` and `treble`.
[[nodiscard]] inline float normalizationFor(const Settings& s, const Band& bass, const Band& treble,
                                            const Grids& grids) noexcept
{
    switch (s.normalization)
    {
    case Normalization::none:
        return 1.0f;
    case Normalization::each:
        return 1.0f / (bass.gain * treble.gain);
    case Normalization::larger:
        return 1.0f / std::max(bass.gain, treble.gain);
    case Normalization::peak:
    {
        if (!(bass.gain > 1.0f) && !(treble.gain > 1.0f))
        {
            return 1.0f;
        }
        float most = 0.0f;
        for (const auto& p : grids.peak.points)
        {
            most = std::max(most, bandPower(s, bass, p) * bandPower(s, treble, p));
        }
        return 1.0f / std::sqrt(most);
    }
    case Normalization::loudness:
    {
        if (!(bass.gain > 1.0f) && !(treble.gain > 1.0f))
        {
            return 1.0f;
        }
        float sum = 0.0f;
        for (const auto& p : grids.pink.points)
        {
            sum += p.weight * bandPower(s, bass, p) * bandPower(s, treble, p);
        }
        return 1.0f / std::sqrt(sum / grids.pink.weightSum);
    }
    }
    return 1.0f;
}

// --- The processor -----------------------------------------------------------------------------

class Equalizer
{
public:
    explicit Equalizer(const Settings& s = {}) noexcept : settings(s)
    {
        fade.setCurrentAndTarget(1.0f);
        bassLog2.setCurrentAndTarget(std::log2(110.0f));
        trebleLog2.setCurrentAndTarget(std::log2(3520.0f));
    }

    /// Bass's boost in dB, 0-15.
    void setBass(float db) noexcept
    {
        bassDb.setTarget(std::clamp(db, 0.0f, maxBoostDb));
    }
    void setBassImmediately(float db) noexcept
    {
        bassDb.setCurrentAndTarget(std::clamp(db, 0.0f, maxBoostDb));
    }
    /// BassFreq in Hz, 13.75-880.
    void setBassFrequency(float hz) noexcept
    {
        bassLog2.setTarget(std::log2(std::clamp(hz, lowestBassHz, highestBassHz)));
    }
    void setBassFrequencyImmediately(float hz) noexcept
    {
        bassLog2.setCurrentAndTarget(std::log2(std::clamp(hz, lowestBassHz, highestBassHz)));
    }
    /// Treble's boost in dB, 0-15.
    void setTreble(float db) noexcept
    {
        trebleDb.setTarget(std::clamp(db, 0.0f, maxBoostDb));
    }
    void setTrebleImmediately(float db) noexcept
    {
        trebleDb.setCurrentAndTarget(std::clamp(db, 0.0f, maxBoostDb));
    }
    /// TrebleFreq in Hz, 440-28160.
    void setTrebleFrequency(float hz) noexcept
    {
        trebleLog2.setTarget(std::log2(std::clamp(hz, lowestTrebleHz, highestTrebleHz)));
    }
    void setTrebleFrequencyImmediately(float hz) noexcept
    {
        trebleLog2.setCurrentAndTarget(std::log2(std::clamp(hz, lowestTrebleHz, highestTrebleHz)));
    }
    /// The mode: 1-pole (false) or 2-pole (true).
    void setTwoPole(bool on) noexcept
    {
        mode.setTarget(on ? 1.0f : 0.0f);
    }
    void setTwoPoleImmediately(bool on) noexcept
    {
        mode.setCurrentAndTarget(on ? 1.0f : 0.0f);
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
        for (auto* s : {&bassDb, &trebleDb, &bassLog2, &trebleLog2})
        {
            s->setRampTime(settings.rampSeconds);
            s->prepare(spec);
        }
        mode.setRampTime(settings.modeChange == ModeChange::crossfade ? fadeSeconds : 0.0f);
        mode.prepare(spec);
        fade.setRampTime(fadeSeconds);
        fade.prepare(spec);
        grids = gridsFor(spec.sampleRate);
        dry.assign(std::size_t{2} * spec.maxBlockSize, 0.0f);
        frames.assign(spec.maxBlockSize, Frame{});
        reset();
    }

    void reset() noexcept
    {
        for (auto* s : {&bassDb, &trebleDb, &bassLog2, &trebleLog2, &mode})
        {
            s->reset();
        }
        fade.reset();
        running = false;
        resetState();
    }

    [[nodiscard]] static constexpr float latencySamples() noexcept
    {
        return 0.0f;
    }

    /// Every state exactly zero: silence in gives silence out.
    [[nodiscard]] bool isAtRest() const noexcept
    {
        for (const auto& ch : channels)
        {
            for (const auto& m : ch)
            {
                for (const auto& b : m)
                {
                    if (std::fpclassify(b.ic1) != FP_ZERO || std::fpclassify(b.ic2) != FP_ZERO)
                    {
                        return false;
                    }
                    for (const auto& st : b.sections)
                    {
                        if (std::fpclassify(st.s) != FP_ZERO || std::fpclassify(st.x1) != FP_ZERO ||
                            std::fpclassify(st.y1) != FP_ZERO)
                        {
                            return false;
                        }
                    }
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
        // sample with a gain above 0, the knobs' ramps with it (the chorus's
        // stage 2 found that a ramp run on past it depends on the host's
        // blocks). From there on the output is the input.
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
            f.bassDb = bassDb.next();
            f.trebleDb = trebleDb.next();
            f.bassLog2 = bassLog2.next();
            f.trebleLog2 = trebleLog2.next();
            f.mode = mode.next();
        }
        for (std::size_t c = 0; c < numChannels; ++c)
        {
            std::ranges::copy(block.channel(c).first(active),
                              dry.begin() + static_cast<std::ptrdiff_t>(c * hostSpec.maxBlockSize));
        }
        for (std::size_t i = 0; i < active; ++i)
        {
            const auto& f = frames[i];
            const std::array<bool, 2> live{f.mode < 1.0f, f.mode > 0.0f};
            const bool moved = !started || !same(f.bassDb, last.bassDb) || !same(f.trebleDb, last.trebleDb) ||
                               !same(f.bassLog2, last.bassLog2) || !same(f.trebleLog2, last.trebleLog2);
            for (std::size_t m = 0; m < 2; ++m)
            {
                if (!live[m])
                {
                    if (modes[m].live)
                    {
                        clearMode(m); // a mode faded out starts empty next time
                    }
                    continue;
                }
                if (moved || !modes[m].live)
                {
                    updateMode(m, f);
                }
            }
            started = true;
            last = f;
            if (settings.normalizationInterval > 1)
            {
                for (std::size_t m = 0; m < 2; ++m)
                {
                    if (live[m])
                    {
                        stepNormalization(modes[m]);
                    }
                }
                ++gridCount;
            }
            for (std::size_t c = 0; c < numChannels; ++c)
            {
                const float x = block.channel(c)[i];
                float y = 0.0f;
                if (!live[1])
                {
                    y = modes[0].norm * runMode(channels[c][0], modes[0], x);
                }
                else if (!live[0])
                {
                    y = modes[1].norm * runMode(channels[c][1], modes[1], x);
                }
                else
                {
                    const float y1 = modes[0].norm * runMode(channels[c][0], modes[0], x);
                    const float y2 = modes[1].norm * runMode(channels[c][1], modes[1], x);
                    y = ((1.0f - f.mode) * y1) + (f.mode * y2);
                }
                block.channel(c)[i] = y;
            }
            if (settings.flushStates && ++flushCount == dsp::flushGridSamples)
            {
                flushCount = 0;
                flushAll();
            }
        }
        if (settings.switching == Switching::crossfade)
        {
            for (std::size_t c = 0; c < numChannels; ++c)
            {
                const auto out = block.channel(c);
                const float* d = dry.data() + (c * hostSpec.maxBlockSize);
                for (std::size_t i = 0; i < active; ++i)
                {
                    const float g = frames[i].gate;
                    if (g < 1.0f)
                    {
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
        float bassDb = 0.0f;
        float trebleDb = 0.0f;
        float bassLog2 = 0.0f;
        float trebleLog2 = 0.0f;
        float mode = 0.0f;
        float gate = 1.0f;
    };

    struct SectionState
    {
        float s = 0.0f;  ///< TPT or exponential
        float x1 = 0.0f; ///< matched
        float y1 = 0.0f; ///< matched
    };

    struct BandState
    {
        std::array<SectionState, 2> sections{};
        float ic1 = 0.0f; ///< SVF
        float ic2 = 0.0f;
    };

    /// [mode][band]: 1-pole and 2-pole, bass and treble.
    using ChannelState = std::array<std::array<BandState, 2>, 2>;

    struct ModeState
    {
        Band bass;
        Band treble;
        float norm = 1.0f;
        float normTarget = 1.0f;
        float normStep = 0.0f;
        std::size_t normRemaining = 0;
        bool normDirty = false;
        bool live = false;
    };

    [[nodiscard]] static bool same(float a, float b) noexcept
    {
        return a <= b && a >= b;
    }

    void resetState() noexcept
    {
        for (auto& ch : channels)
        {
            ch = {};
        }
        for (auto& m : modes)
        {
            m = {};
        }
        started = false;
        gridCount = 0;
        flushCount = 0;
    }

    void flushAll() noexcept
    {
        for (auto& ch : channels)
        {
            for (auto& m : ch)
            {
                for (auto& b : m)
                {
                    b.ic1 = dsp::flushDenormal(b.ic1);
                    b.ic2 = dsp::flushDenormal(b.ic2);
                    for (auto& st : b.sections)
                    {
                        st.s = dsp::flushDenormal(st.s);
                        st.x1 = dsp::flushDenormal(st.x1);
                        st.y1 = dsp::flushDenormal(st.y1);
                    }
                }
            }
        }
    }

    void clearMode(std::size_t m) noexcept
    {
        modes[m].live = false;
        for (auto& ch : channels)
        {
            ch[m] = {};
        }
    }

    void updateMode(std::size_t m, const Frame& f) noexcept
    {
        const bool twoPole = m == 1;
        const float rate = hostSpec.sampleRate;
        auto& ms = modes[m];
        ms.bass = bandFor(settings, twoPole, Side::bass, gainFor(f.bassDb), dsp::fastExp2(f.bassLog2), rate);
        ms.treble = bandFor(settings, twoPole, Side::treble, gainFor(f.trebleDb), dsp::fastExp2(f.trebleLog2), rate);
        if (settings.normalizationInterval <= 1 || !ms.live)
        {
            ms.norm = normalizationFor(settings, ms.bass, ms.treble, grids);
            ms.normTarget = ms.norm;
            ms.normRemaining = 0;
            ms.normDirty = false;
        }
        else
        {
            ms.normDirty = true;
        }
        ms.live = true;
    }

    /// The grid's normalization: aimed at each grid point where a knob moved
    /// since the last, reached linearly by the next.
    void stepNormalization(ModeState& ms) noexcept
    {
        const std::size_t interval = settings.normalizationInterval;
        if (gridCount % interval == 0 && ms.normDirty)
        {
            ms.normTarget = normalizationFor(settings, ms.bass, ms.treble, grids);
            ms.normStep = (ms.normTarget - ms.norm) / static_cast<float>(interval);
            ms.normRemaining = interval;
            ms.normDirty = false;
        }
        if (ms.normRemaining > 0)
        {
            --ms.normRemaining;
            ms.norm = ms.normRemaining == 0 ? ms.normTarget : ms.norm + ms.normStep;
        }
    }

    [[nodiscard]] float runSection(SectionState& st, const Section& c, float x) const noexcept
    {
        if (settings.map == Map::matched)
        {
            const float y = x + (((c.b0 - 1.0f) * x) + (c.b1 * st.x1) - (c.a1 * st.y1));
            st.x1 = x;
            st.y1 = y;
            return y;
        }
        float lp = 0.0f;
        if (settings.map == Map::exponential)
        {
            lp = st.s + (c.a * (x - st.s));
            st.s = lp;
        }
        else
        {
            const float v = (x - st.s) * c.a;
            lp = v + st.s;
            st.s = lp + v;
        }
        return x + (c.lpMix * lp) + (c.hpMix * (x - lp));
    }

    [[nodiscard]] float runBand(BandState& st, const Band& b, float x) const noexcept
    {
        if (!b.svf)
        {
            float y = runSection(st.sections[0], b.section, x);
            if (b.sections == 2)
            {
                y = runSection(st.sections[1], b.section, y);
            }
            return y;
        }
        constexpr float k = 2.0f * twoPoleDamping;
        const float v3 = x - st.ic2;
        const float bp = (b.a1 * st.ic1) + (b.a2 * v3);
        const float lp = st.ic2 + (b.a2 * st.ic1) + (b.a3 * v3);
        st.ic1 = (2.0f * bp) - st.ic1;
        st.ic2 = (2.0f * lp) - st.ic2;
        const float hp = x - (k * bp) - lp;
        return x + (b.lpMix * lp) + (b.bpMix * bp) + (b.hpMix * hp);
    }

    [[nodiscard]] float runMode(std::array<BandState, 2>& st, const ModeState& m, float x) const noexcept
    {
        return runBand(st[1], m.treble, runBand(st[0], m.bass, x));
    }

    Settings settings;
    dsp::ProcessSpec hostSpec{};
    dsp::LinearSmoother bassDb;
    dsp::LinearSmoother trebleDb;
    dsp::LinearSmoother bassLog2;
    dsp::LinearSmoother trebleLog2;
    dsp::LinearSmoother mode;
    dsp::LinearSmoother fade;
    bool isOn = true;
    bool running = false;
    bool started = false;
    std::size_t gridCount = 0;
    std::size_t flushCount = 0;
    Frame last{};
    Grids grids{};
    std::array<ModeState, 2> modes{};
    std::array<ChannelState, 2> channels{};
    std::vector<float> dry;
    std::vector<Frame> frames;
};

} // namespace anoesis::test::eq
