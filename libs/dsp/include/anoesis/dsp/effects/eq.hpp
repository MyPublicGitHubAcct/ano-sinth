// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/math/fast_math.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

/// The master EQ (M1.7 task 4, decided 2026-11-29; docs/dsp/eq.md): Bass,
/// BassFreq, Treble, TrebleFreq, a 1-pole or 2-pole mode and the automatic
/// normalization, stereo, an on/off switch.
namespace anoesis::dsp::effects
{

// --- The laws -------------------------------------------------------------------------------------

/// Bass's and Treble's range, dB: boost only (the template's 0-15).
inline constexpr float eqMaxBoostDb = 15.0f;
/// BassFreq's and TrebleFreq's ranges, Hz: six octaves each (the template's).
inline constexpr float eqLowestBassHz = 13.75f;
inline constexpr float eqHighestBassHz = 880.0f;
inline constexpr float eqLowestTrebleHz = 440.0f;
inline constexpr float eqHighestTrebleHz = 28160.0f;
inline constexpr float eqFrequencyOctaves = 6.0f;
/// The highest frequency a bilinear (TPT) shelf is warped at, of the rate.
inline constexpr float eqHighestWarpFraction = 0.49f;
/// The normalization's grid: DC and 63 frequencies from 10 Hz to Nyquist.
inline constexpr std::size_t eqGridPoints = 64;
inline constexpr double eqLowestGridHz = 10.0;
/// dB to log2 of the amplitude: log2(10) / 20.
inline constexpr float eqLog2PerDb = 0.16609640474436813f;

/// Bass's or Treble's boost in dB at host value `v` (0-1), linear.
[[nodiscard]] constexpr float eqBoostDbFor(float v) noexcept
{
    return eqMaxBoostDb * std::clamp(v, 0.0f, 1.0f);
}

/// BassFreq at host value `v`: 13.75 Hz x 64^v.
[[nodiscard]] inline float eqBassHzFor(float v) noexcept
{
    return eqLowestBassHz * std::exp2(eqFrequencyOctaves * std::clamp(v, 0.0f, 1.0f));
}

/// TrebleFreq at host value `v`: 440 Hz x 64^v.
[[nodiscard]] inline float eqTrebleHzFor(float v) noexcept
{
    return eqLowestTrebleHz * std::exp2(eqFrequencyOctaves * std::clamp(v, 0.0f, 1.0f));
}

/// A boost's amplitude gain: exactly 1 at 0 dB.
[[nodiscard]] inline float eqGainFor(float db) noexcept
{
    return fastExp2(db * eqLog2PerDb);
}

// --- The shelves ----------------------------------------------------------------------------------

/// Exactly zero (either sign), without -Wfloat-equal's ==.
[[nodiscard]] constexpr bool eqIsZero(float x) noexcept
{
    return x <= 0.0f && x >= 0.0f;
}

enum class ShelfSide : std::uint8_t
{
    bass,   ///< a low shelf: the band below the frequency
    treble, ///< a high shelf: the band above it
};

/// One grid frequency, held in the forms that keep float accurate near DC
/// and Nyquist: tan(w/2) (a bilinear filter's response is its analog
/// prototype's at j tan(w/2)), 1 - cos w (as 2 sin^2(w/2)) and sin w.
struct EqGridPoint
{
    float t = 0.0f;   ///< tan(w/2); unused at Nyquist
    float c1 = 0.0f;  ///< 1 - cos w
    float sin = 0.0f; ///< sin w
    bool nyquist = false;
};

using EqGrid = std::array<EqGridPoint, eqGridPoints>;

/// The normalization's grid at a rate: DC, then 63 frequencies log-spaced
/// from 10 Hz to Nyquist. Computed in double at prepare().
[[nodiscard]] EqGrid eqPeakGrid(double rate) noexcept;

/// A shelf type (docs/dsp/eq.md#as-built): its coefficients for a side, a
/// boost's gain, the knob's frequency (the shelf's corner) and the rate;
/// its step through a state; its |H|^2 at a grid point; and its state's
/// flush and silence. A boost of exactly 1 is the input to the bit.
template <typename S>
concept EqShelf =
    requires {
        typename S::State;
        typename S::Coefficients;
    } && requires(std::add_lvalue_reference_t<typename S::State> state,
                  std::add_lvalue_reference_t<std::add_const_t<typename S::State>> constState,
                  std::add_lvalue_reference_t<std::add_const_t<typename S::Coefficients>> c, ShelfSide side, float x,
                  const EqGridPoint& p) {
        { S::design(side, x, x, x) } noexcept -> std::same_as<typename S::Coefficients>;
        { S::process(state, c, x) } noexcept -> std::same_as<float>;
        { S::power(c, p) } noexcept -> std::same_as<float>;
        { S::flush(state) } noexcept;
        { S::isSilent(constState) } noexcept -> std::same_as<bool>;
        { c.gain } -> std::convertible_to<float>;
    };

/// 1-pole mode: a first-order shelf, y = b0 x + b1 x1 - a1 y1, matched to
/// the analog shelf's magnitude at DC, at Nyquist and at its midpoint (or
/// fs/4 if that is higher), its pole at the knob's frequency. Within 0.4 dB
/// of the analog design at every rate, TrebleFreq above Nyquist included.
struct MatchedShelf
{
    struct Coefficients
    {
        float gain = 1.0f;
        float b0 = 1.0f;
        float b1 = 0.0f;
        float a1 = 0.0f;
        float sum = 1.0f;       ///< b0 + b1, as designed (not rounded from them)
        float onePlusA1 = 1.0f; ///< 1 + a1, as designed
    };

    struct State
    {
        float x1 = 0.0f;
        float y1 = 0.0f;
    };

    [[nodiscard]] static Coefficients design(ShelfSide side, float gain, float hz, float rate) noexcept;

    [[nodiscard]] static float process(State& st, const Coefficients& c, float x) noexcept
    {
        const float y = x + (((c.b0 - 1.0f) * x) + (c.b1 * st.x1) - (c.a1 * st.y1));
        st.x1 = x;
        st.y1 = y;
        return y;
    }

    [[nodiscard]] static float power(const Coefficients& c, const EqGridPoint& p) noexcept
    {
        const float nRe = c.sum - (c.b1 * p.c1);
        const float nIm = c.b1 * p.sin;
        const float dRe = c.onePlusA1 - (c.a1 * p.c1);
        const float dIm = c.a1 * p.sin;
        return ((nRe * nRe) + (nIm * nIm)) / ((dRe * dRe) + (dIm * dIm));
    }

    static void flush(State& st) noexcept;

    [[nodiscard]] static bool isSilent(const State& st) noexcept
    {
        return eqIsZero(st.x1) && eqIsZero(st.y1);
    }
};

/// 2-pole mode: a state-variable (TPT) shelf with Butterworth poles,
/// R = 1/sqrt 2, at the knob's frequency (warped there, clamped at 0.49 fs),
/// and zeros sqrt G above them with the poles' damping: y = x + (G - 1) lp +
/// 2R (sqrt G - 1) bp for the bass, x + (G - 1) hp + 2R (sqrt G - 1) bp for
/// the treble. Monotonic, 7.8 dB over its steepest octave at +15 dB.
struct SvfShelf
{
    static constexpr float damping = 0.70710678118654752f;

    struct Coefficients
    {
        float gain = 1.0f;
        float g = 0.0f;
        float a1 = 1.0f;
        float a2 = 0.0f;
        float a3 = 0.0f;
        float lpMix = 0.0f;
        float bpMix = 0.0f;
        float hpMix = 0.0f;
    };

    struct State
    {
        float ic1 = 0.0f;
        float ic2 = 0.0f;
    };

    [[nodiscard]] static Coefficients design(ShelfSide side, float gain, float hz, float rate) noexcept;

    [[nodiscard]] static float process(State& st, const Coefficients& c, float x) noexcept
    {
        constexpr float k = 2.0f * damping;
        const float v3 = x - st.ic2;
        const float bp = (c.a1 * st.ic1) + (c.a2 * v3);
        const float lp = st.ic2 + (c.a2 * st.ic1) + (c.a3 * v3);
        st.ic1 = (2.0f * bp) - st.ic1;
        st.ic2 = (2.0f * lp) - st.ic2;
        const float hp = x - (k * bp) - lp;
        return x + (c.lpMix * lp) + (c.bpMix * bp) + (c.hpMix * hp);
    }

    [[nodiscard]] static float power(const Coefficients& c, const EqGridPoint& p) noexcept
    {
        if (p.nyquist)
        {
            return (1.0f + c.hpMix) * (1.0f + c.hpMix);
        }
        // At s = j t: D = g^2 - t^2 + j k g t; H = (D + lpMix g^2 + bpMix j g t
        // - hpMix t^2) / D.
        constexpr float k = 2.0f * damping;
        const float g2 = c.g * c.g;
        const float t2 = p.t * p.t;
        const float gt = c.g * p.t;
        const float dRe = g2 - t2;
        const float dIm = k * gt;
        const float nRe = dRe + (c.lpMix * g2) - (c.hpMix * t2);
        const float nIm = dIm + (c.bpMix * gt);
        return ((nRe * nRe) + (nIm * nIm)) / ((dRe * dRe) + (dIm * dIm));
    }

    static void flush(State& st) noexcept;

    [[nodiscard]] static bool isSilent(const State& st) noexcept
    {
        return eqIsZero(st.ic1) && eqIsZero(st.ic2);
    }
};

/// The normalization gain for a mode's two bands: 1 / the largest |Hb Ht|
/// on the grid, exactly 1 when neither band boosts.
template <EqShelf Shelf>
[[nodiscard]] float eqPeakNormalization(const typename Shelf::Coefficients& bass,
                                        const typename Shelf::Coefficients& treble, const EqGrid& grid) noexcept
{
    if (!(bass.gain > 1.0f) && !(treble.gain > 1.0f))
    {
        return 1.0f;
    }
    float most = 0.0f;
    for (const auto& p : grid)
    {
        most = std::max(most, Shelf::power(bass, p) * Shelf::power(treble, p));
    }
    return 1.0f / std::sqrt(most);
}

// --- The EQ ---------------------------------------------------------------------------------------

/// The EQ, as decided (docs/dsp/eq.md#the-decision), over a shelf type for
/// each mode (Equalizer is the decided pair):
///
/// - Bass, then Treble, each the input plus a correction, so 0 dB is the
///   input to the bit. Boost only, 0-15 dB; the frequencies the shelves'
///   corners (their poles), BassFreq 13.75-880 Hz, TrebleFreq 440-28160 Hz.
/// - The output is normalized so the response's largest gain is 0 dB
///   (eqPeakNormalization()): nothing comes out louder than it went in.
///   Recomputed at every 32nd host sample counted from reset() where a knob
///   moved since the last, and reached linearly over the next 32.
/// - Each knob is a 10 ms linear ramp at host samples, Bass and Treble in
///   dB, the frequencies in octaves; the coefficients follow every host
///   sample.
/// - The mode change is a 10 ms crossfade with both modes running; a mode
///   faded out is cleared and starts empty.
/// - The switch is a 10 ms crossfade between the input and the effect.
///   Faded out, the EQ stops at the fade's last sample above 0, its ramps
///   with it, and starts empty when switched on again.
/// - Both channels the same; no oversampling, no latency; the states flushed
///   below FLT_MIN every 64 samples counted from the start
///   (flushGridSamples), so a decay doesn't depend on the host's blocks.
///
/// prepare() allocates; nothing else does. Satisfies BlockProcessor.
/// Doc: docs/dsp/eq.md
template <EqShelf OnePole, EqShelf TwoPole>
class BasicEqualizer
{
public:
    /// Every knob's ramp, the mode's crossfade and the switch's.
    static constexpr float rampSeconds = 0.01f;
    /// The normalization's update interval, host samples.
    static constexpr std::size_t normalizationInterval = 32;

    BasicEqualizer() noexcept;

    /// Bass's boost in dB, 0-15 (clamped).
    void setBass(float db) noexcept;
    void setBassImmediately(float db) noexcept;
    /// BassFreq in Hz, 13.75-880 (clamped).
    void setBassFrequency(float hz) noexcept;
    void setBassFrequencyImmediately(float hz) noexcept;
    /// Treble's boost in dB, 0-15 (clamped).
    void setTreble(float db) noexcept;
    void setTrebleImmediately(float db) noexcept;
    /// TrebleFreq in Hz, 440-28160 (clamped).
    void setTrebleFrequency(float hz) noexcept;
    void setTrebleFrequencyImmediately(float hz) noexcept;
    /// The mode: 1-pole (false) or 2-pole (true), crossfaded.
    void setTwoPole(bool on) noexcept;
    void setTwoPoleImmediately(bool on) noexcept;

    /// The on/off switch, from the next sample processed (the caller splits
    /// its block at the switch's sample): a 10 ms crossfade.
    void setEnabled(bool on) noexcept;
    /// The switch with no crossfade (a preset load, a restored session).
    void setEnabledImmediately(bool on) noexcept;
    [[nodiscard]] bool enabled() const noexcept;

    void prepare(const ProcessSpec& spec);
    void reset() noexcept;
    void process(const AudioBlock& block) noexcept;

    /// No latency: the EQ runs at the host rate.
    [[nodiscard]] static constexpr float latencySamples() noexcept
    {
        return 0.0f;
    }

    /// True when silence in gives exact silence out: switched off and faded
    /// out, or running with every state exactly 0.
    [[nodiscard]] bool isAtRest() const noexcept;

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

    /// A mode's two bands, its normalization and its grid's progress.
    template <EqShelf Shelf>
    struct Mode
    {
        std::array<typename Shelf::Coefficients, 2> bands{}; ///< bass, treble
        float norm = 1.0f;
        float normTarget = 1.0f;
        float normStep = 0.0f;
        std::size_t normRemaining = 0;
        bool normDirty = false;
        bool live = false;
        /// [channel][band]
        std::array<std::array<typename Shelf::State, 2>, 2> states{};
    };

    void restart() noexcept;
    void flushStates() noexcept;
    template <EqShelf Shelf>
    void update(Mode<Shelf>& m, const Frame& f) noexcept;
    template <EqShelf Shelf>
    void stepNormalization(Mode<Shelf>& m) noexcept;

    ProcessSpec hostSpec{};
    LinearSmoother bassDb;
    LinearSmoother trebleDb;
    LinearSmoother bassLog2;
    LinearSmoother trebleLog2;
    LinearSmoother mode;
    LinearSmoother fade;
    bool isOn = true;
    bool running = false;
    bool started = false;
    std::size_t gridCount = 0;
    std::size_t flushCount = 0; ///< samples since the last flush (flushGridSamples)
    Frame last{};
    EqGrid grid{};
    Mode<OnePole> onePole{};
    Mode<TwoPole> twoPole{};
    std::vector<float> dry;
    std::vector<Frame> frames;
};

extern template class BasicEqualizer<MatchedShelf, SvfShelf>;

/// The decided EQ: a matched first-order shelf in 1-pole mode, an SVF shelf
/// in 2-pole mode.
using Equalizer = BasicEqualizer<MatchedShelf, SvfShelf>;

} // namespace anoesis::dsp::effects
