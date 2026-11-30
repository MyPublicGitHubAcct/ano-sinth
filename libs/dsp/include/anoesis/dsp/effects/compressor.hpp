// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/process_spec.hpp>

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <limits>
#include <numbers>

/// The master compressor (M1.7 task 7, decided 2026-11-29;
/// docs/dsp/compressor.md): Threshold, Ratio, Attack and Release, stereo
/// and linked, an on/off switch.
namespace anoesis::dsp::effects
{

// --- The laws -------------------------------------------------------------------------------------

/// The knobs' ranges (the template's): Threshold dB, Ratio as R, Attack and
/// Release in seconds.
inline constexpr float compressorMinThresholdDb = -30.0f;
inline constexpr float compressorMaxThresholdDb = 0.0f;
inline constexpr float compressorMinRatio = 1.0f;
inline constexpr float compressorMaxRatio = 100.0f;
inline constexpr float compressorMinAttackSeconds = 0.0001f;
inline constexpr float compressorMaxAttackSeconds = 0.3f;
inline constexpr float compressorMinReleaseSeconds = 0.001f;
inline constexpr float compressorMaxReleaseSeconds = 0.5f;
/// Ratio's law: 1/R = 1 - 0.99 v, so the knob's top is 100:1 (the
/// converter's table, fitted: CP1).
inline constexpr float compressorRatioSlopeAtTop = 0.99f;
/// Threshold's and Ratio's ramps, s: at a fast attack the gain follows a
/// ramp in steps at the waveform's peaks, so 50 ms, not 10 (table 8).
inline constexpr float compressorRampSeconds = 0.05f;
/// The switch's crossfade, s.
inline constexpr float compressorFadeSeconds = 0.01f;
/// The gain reduction below this is 0: below 2^-22 dB the gain already
/// rounds to 1, so the flush changes no output sample (table 10).
inline constexpr float compressorReductionFlushDb = 0x1p-22f;
/// 20 / ln 10, dB from a natural log; ln 10 / (20 ln 2), a gain's log2 per dB.
inline constexpr float compressorDbPerNeper = 20.0f / std::numbers::ln10_v<float>;
inline constexpr float compressorLog2PerDb = std::numbers::ln10_v<float> / (20.0f * std::numbers::ln2_v<float>);

/// Threshold at the knob `v` (0-1): -30 to 0 dB, linear in dB (CP2).
[[nodiscard]] inline float compressorThresholdDbFor(float v) noexcept
{
    return compressorMinThresholdDb + ((compressorMaxThresholdDb - compressorMinThresholdDb) * v);
}

/// Ratio at the knob `v` (0-1): 1 / (1 - 0.99 v), 1:1 to 100:1; the
/// reduction per dB over the threshold, 1 - 1/R = 0.99 v, linear in the knob.
[[nodiscard]] inline float compressorRatioFor(float v) noexcept
{
    return 1.0f / (1.0f - (compressorRatioSlopeAtTop * v));
}

/// Attack at the knob `v` (0-1): 0.1 ms x 3000^v, exponential (CP3).
[[nodiscard]] inline float compressorAttackSecondsFor(float v) noexcept
{
    return compressorMinAttackSeconds * std::pow(compressorMaxAttackSeconds / compressorMinAttackSeconds, v);
}

/// Release at the knob `v` (0-1): 1 ms x 500^v, exponential (CP3).
[[nodiscard]] inline float compressorReleaseSecondsFor(float v) noexcept
{
    return compressorMinReleaseSeconds * std::pow(compressorMaxReleaseSeconds / compressorMinReleaseSeconds, v);
}

/// The slope a ratio sets (clamped to 1-100): the gain reduction per dB over
/// the threshold, 1 - 1/R.
[[nodiscard]] inline float compressorSlopeFor(float ratio) noexcept
{
    return 1.0f - (1.0f / std::clamp(ratio, compressorMinRatio, compressorMaxRatio));
}

/// The hard-knee gain computer: the reduction in dB (>= 0) for a level, a
/// threshold and a slope.
[[nodiscard]] inline float compressorGainReductionDb(float levelDb, float thresholdDb, float slope) noexcept
{
    const float over = levelDb - thresholdDb;
    return over > 0.0f ? slope * over : 0.0f;
}

/// The threshold's amplitude: a level at or under it takes no reduction (no
/// logarithm needed).
[[nodiscard]] inline float compressorQuietBelow(float thresholdDb) noexcept
{
    return std::exp2(thresholdDb * compressorLog2PerDb);
}

/// A one-pole's coefficient for a time constant of `seconds` at `rate`: 63%
/// of a step in that time.
[[nodiscard]] inline float compressorPoleFor(float seconds, float rate) noexcept
{
    return std::exp(-1.0f / (seconds * rate));
}

/// The gain for a reduction in dB: exactly 1 at 0.
[[nodiscard]] inline float compressorGainFor(float reductionDb) noexcept
{
    const float db = 0.0f - reductionDb;
    if (db <= 0.0f && db >= 0.0f)
    {
        return 1.0f;
    }
    return std::exp2(db * compressorLog2PerDb);
}

// --- The detector ---------------------------------------------------------------------------------

/// What a detector provides: the level its computer starts reducing at
/// (quietBelow, an amplitude, cached by the compressor while Threshold
/// stands still), its attack's and release's poles, a step on the
/// detector's input (>= 0) with the threshold, the slope and that amplitude
/// that returns the gain reduction in dB, its reduction now, a reset, and
/// whether every state is 0. A Phase 2 RMS, feedback or opto detector, or a
/// soft knee, is a type meeting this.
template <typename D>
concept CompressorDetector = requires(D d, const D& cd, float x, float thresholdDb, float slope, float quiet) {
    { D::quietBelow(thresholdDb) } noexcept -> std::same_as<float>;
    { d.setPoles(x, x) } noexcept;
    { d.step(x, thresholdDb, slope, quiet) } noexcept -> std::same_as<float>;
    { cd.reductionDb() } noexcept -> std::same_as<float>;
    { d.reset() } noexcept;
    { cd.isClear() } noexcept -> std::same_as<bool>;
};

/// The decided detector: the peak, |x| each sample, through the hard-knee
/// computer, its reduction smoothed in dB by one pole, the attack's while it
/// rises and the release's while it falls (so the knobs' times hold at every
/// level and ratio, table 3), flushed below 2^-22 dB.
class PeakLogDetector
{
public:
    [[nodiscard]] static float quietBelow(float thresholdDb) noexcept
    {
        return compressorQuietBelow(thresholdDb);
    }

    void setPoles(float attackPole, float releasePole) noexcept
    {
        attack = attackPole;
        release = releasePole;
    }

    [[nodiscard]] float step(float x, float thresholdDb, float slope, float quiet) noexcept
    {
        const float c =
            x > quiet ? compressorGainReductionDb(compressorDbPerNeper * std::log(x), thresholdDb, slope) : 0.0f;
        const float a = c > reduction ? attack : release;
        const float y = (a * reduction) + ((1.0f - a) * c);
        reduction = std::fabs(y) < compressorReductionFlushDb ? 0.0f : y;
        return reduction;
    }

    [[nodiscard]] float reductionDb() const noexcept
    {
        return reduction;
    }

    void reset() noexcept
    {
        reduction = 0.0f;
    }

    [[nodiscard]] bool isClear() const noexcept
    {
        return reduction <= 0.0f && reduction >= 0.0f;
    }

private:
    float attack = 0.0f;
    float release = 0.0f;
    float reduction = 0.0f;
};

static_assert(CompressorDetector<PeakLogDetector>);

// --- The compressor -------------------------------------------------------------------------------

/// The compressor, as decided (docs/dsp/compressor.md#the-decision), over a
/// detector (Compressor is the decided one, PeakLogDetector):
///
/// - One detector on max(|L|, |R|), one gain for both channels: the image
///   holds.
/// - The static curve: the hard knee at Threshold, the slope 1 - 1/R above
///   it; no make-up, so the compressor only turns down. Under the threshold
///   (or at 1:1) the gain is exactly 1 and the output the input to the bit.
/// - Attack and Release are the one-pole's time constants, taking effect at
///   once (a time changes no level).
/// - Threshold (dB) and Ratio (as the slope) are 50 ms linear ramps at host
///   samples.
/// - The switch is a 10 ms crossfade between the input and the effect.
///   Faded out, the compressor stops at the fade's last sample above 0, its
///   ramps with it. On again, the detector starts empty.
/// - No lookahead, no oversampling, no latency, no dry/wet.
///
/// Nothing allocates. Satisfies BlockProcessor.
/// Doc: docs/dsp/compressor.md
template <CompressorDetector Detector>
class BasicCompressor
{
public:
    BasicCompressor() noexcept;

    /// Threshold, dB (clamped to -30-0): a 50 ms ramp.
    void setThresholdDb(float db) noexcept;
    void setThresholdDbImmediately(float db) noexcept;
    /// Ratio as R (clamped to 1-100; ratio:1): a 50 ms ramp of 1 - 1/R.
    void setRatio(float ratio) noexcept;
    void setRatioImmediately(float ratio) noexcept;
    /// Attack and Release, s (clamped to 0.1-300 ms and 1-500 ms): at once.
    void setAttackSeconds(float seconds) noexcept;
    void setReleaseSeconds(float seconds) noexcept;

    /// The on/off switch, from the next sample processed (the caller splits
    /// its block at the switch's sample): a 10 ms crossfade.
    void setEnabled(bool on) noexcept;
    /// The switch with no crossfade (a preset load, a restored session).
    void setEnabledImmediately(bool on) noexcept;
    [[nodiscard]] bool enabled() const noexcept;

    void prepare(const ProcessSpec& spec) noexcept;
    void reset() noexcept;
    void process(const AudioBlock& block) noexcept;

    /// No latency: no lookahead, no oversampling.
    [[nodiscard]] static constexpr float latencySamples() noexcept
    {
        return 0.0f;
    }

    /// The gain reduction now, dB (>= 0): for a meter or a CV out.
    [[nodiscard]] float gainReductionDb() const noexcept;

    /// True when silence in gives exact silence out and nothing is left to
    /// run: switched off and faded out, or the detector's every state 0.
    [[nodiscard]] bool isAtRest() const noexcept;

private:
    void updatePoles() noexcept;

    float rate = 0.0f;
    std::size_t numChannels = 2;
    LinearSmoother threshold;
    LinearSmoother slope;
    LinearSmoother fade;
    float attackSeconds = 0.01f;
    float releaseSeconds = 0.1f;
    Detector detector;
    float lastThreshold = std::numeric_limits<float>::max(); ///< none yet
    float quiet = 1.0f;
    bool isOn = true;
    bool running = false;
};

extern template class BasicCompressor<PeakLogDetector>;

/// The decided compressor: the peak, smoothed in dB.
using Compressor = BasicCompressor<PeakLogDetector>;

} // namespace anoesis::dsp::effects
