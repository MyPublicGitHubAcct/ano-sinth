// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/effects/delay_line.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <numbers>

/// The master delay (M1.7 task 6, decided 2026-11-29; docs/dsp/delay.md):
/// Delay L and R, Feedback, PingPong, Spread, Width, Low Cut, High Cut,
/// Smear and Dry/Wet, stereo, an on/off switch.
namespace anoesis::dsp::effects
{

// --- The laws -------------------------------------------------------------------------------------

/// The times' range, s: above the smear's 2.44 ms, and 1/2 at 30 BPM (the
/// top a placeholder for DL3).
inline constexpr float delayMinSeconds = 0.003f;
inline constexpr float delayMaxSeconds = 4.0f;
/// k at Feedback 100% (a placeholder for DL5).
inline constexpr float delayMaxFeedback = 0.9f;
/// Low Cut: 3.2328 Hz x 2^(13 v); High Cut: 21.12 kHz x 2^(-8 v) (the
/// template's converter, DL9).
inline constexpr float delayLowCutMinHz = 3.2328f;
inline constexpr float delayLowCutOctaves = 13.0f;
inline constexpr float delayHighCutMaxHz = 21120.0f;
inline constexpr float delayHighCutOctaves = 8.0f;
/// Every line write and filter and smear state below this magnitude is 0:
/// -181 dB, as the reverb's.
inline constexpr float delayFlushThreshold = 0x1p-30f;
/// The knobs' ramps but Smear's, and the switch's crossfade, s.
inline constexpr float delayRampSeconds = 0.01f;
/// Smear's ramp, s: a moving allpass gain modulates what passes through it
/// (table 8).
inline constexpr float delaySmearRampSeconds = 0.1f;
/// A time change's crossfade of taps, s (table 7).
inline constexpr float delayTimeFadeSeconds = 0.05f;

/// The 16 synced values, shortest first (the knob's order, DL1): 1/64,
/// 1/32T, 1/64D, ... 1/4D, 1/2, a contiguous run of syncNoteValues without
/// 1/2D and 1/64T. Under Sync, a time is noteSeconds(value, bpm).
inline constexpr std::array<NoteValue, 16> delaySyncNoteValues = []
{
    std::array<NoteValue, 16> values{};
    std::size_t at = 0;
    for (const auto& n : syncNoteValues)
    {
        const auto w = n.wholeNotes();
        if (w <= Ratio{1, 2} && w >= Ratio{1, 64})
        {
            values[at] = n;
            ++at;
        }
    }
    std::ranges::reverse(values);
    return values;
}();

/// Low Cut's frequency at the knob `v` (0-1): 3.23 Hz to 26.5 kHz.
[[nodiscard]] inline float delayLowCutHzFor(float v) noexcept
{
    return delayLowCutMinHz * std::exp2(delayLowCutOctaves * v);
}

/// High Cut's frequency at the knob `v` (0-1): 21.12 kHz down to 82.5 Hz.
[[nodiscard]] inline float delayHighCutHzFor(float v) noexcept
{
    return delayHighCutMaxHz * std::exp2(-delayHighCutOctaves * v);
}

/// A first-order lowpass with unity gain at DC: y = b0 x + b1 x[-1] - a1
/// y[-1] with a1 = b0 + b1 - 1, run as y[-1] + b0 (x - y[-1]) + b1 (x[-1] -
/// y[-1]), so its coefficients' DC gain is exactly 1 however near 1 its pole
/// (a 3 Hz pole's 1 + a1 in float would be 1.5e-4 off). In float its output
/// settles on a constant input within ulp / (b0 + b1): 1.1e-4 at 3.23 Hz.
struct DelayLowpassCoefficients
{
    float b0 = 1.0f;
    float b1 = 0.0f;
};

/// The lowpass matched to the analog one-pole wc / (s + wc) in magnitude at
/// DC (1), at the cutoff or fs/4 if that is lower, and at Nyquist (the EQ's
/// matched design with the shelf's gain at 0): the same at every rate, a
/// cutoff above Nyquist too.
[[nodiscard]] inline DelayLowpassCoefficients delayMatchedLowpass(float hz, float rate) noexcept
{
    const float wc = 2.0f * std::numbers::pi_v<float> * hz;
    const float nyquist = std::numbers::pi_v<float> * rate;
    const float wm = std::min(wc / rate, 0.5f * std::numbers::pi_v<float>);
    const float om = wm * rate;
    const float hPi2 = (wc * wc) / ((nyquist * nyquist) + (wc * wc));
    // ((1 + a1) / (1 - a1))^2 = tan^2(wm / 2) (|H(wm)|^2 - |H(pi)|^2) /
    // (|H(0)|^2 - |H(wm)|^2).
    const float t = std::tan(0.5f * wm) * wc *
                    std::sqrt(((nyquist * nyquist) - (om * om)) / ((om * om) * ((nyquist * nyquist) + (wc * wc))));
    const float sum = 2.0f * t / (t + 1.0f);
    const float difference = std::sqrt(hPi2) * (2.0f / (t + 1.0f));
    return {.b0 = 0.5f * (sum + difference), .b1 = 0.5f * (sum - difference)};
}

/// A matched lowpass's state.
struct DelayLowpass
{
    float x1 = 0.0f;
    float y1 = 0.0f;

    [[nodiscard]] float step(float x, const DelayLowpassCoefficients& c, float flushBelow) noexcept
    {
        const float y = y1 + (c.b0 * (x - y1)) + (c.b1 * (x1 - y1));
        x1 = x;
        y1 = std::fabs(y) < flushBelow ? 0.0f : y;
        return y1;
    }

    [[nodiscard]] bool isClear() const noexcept
    {
        return x1 <= 0.0f && x1 >= 0.0f && y1 <= 0.0f && y1 >= 0.0f;
    }
};

/// The two lines' inputs in ping-pong.
struct DelayLinePair
{
    float a = 0.0f;
    float b = 0.0f;
};

/// Ping-pong's input to the lines at Spread `s` (0-1): A (L + s R) c, B
/// (1 - s) R c, c = 1 / sqrt(1 + s^2), so a centred input's echoes keep
/// their power. At 0 each channel into its own line (Left-Center-Right), at
/// 1 both into A (a pure ping-pong).
[[nodiscard]] inline DelayLinePair delaySpreadInput(float left, float right, float s) noexcept
{
    const float c = 1.0f / std::sqrt(1.0f + (s * s));
    return {.a = (left + (s * right)) * c, .b = ((1.0f - s) * right) * c};
}

// --- The smear ------------------------------------------------------------------------------------

/// What a smear provides (docs/dsp/delay.md#as-built): prepare() at a rate
/// and a flush threshold; its length per line in samples at amount 0 (a
/// pure delay, which the line is read early by, so the echo's time stays
/// exact); the amount (Smear, 0-1), set where the delay's coefficients are;
/// one sample of line 0 or 1; reset() and silence. A Phase 2 smear
/// (dispersion, a tape wow) is a type meeting this.
template <typename S>
concept DelaySmear = requires(S& smear, const S& constSmear, float x, std::size_t line) {
    smear.prepare(x, x);
    { smear.reset() } noexcept;
    { constSmear.lengthSamples(line) } noexcept -> std::same_as<float>;
    { smear.setAmount(x) } noexcept;
    { smear.process(line, x) } noexcept -> std::same_as<float>;
    { constSmear.isSilent() } noexcept -> std::same_as<bool>;
};

/// The decided smear: diffusion, four Schroeder allpasses per line (w = x +
/// g w[-M], y = w[-M] - g w), their lengths in seconds, their gain 0.7 x
/// Smear (a placeholder for DL10). At Smear 0 a pure delay of their length.
class DelayDiffusion4
{
public:
    static constexpr float maxGain = 0.7f;
    /// The diffusers' lengths, s, per line (A left, B right).
    static constexpr std::array<std::array<float, 4>, 2> diffuserSeconds{
        std::array<float, 4>{0.00029f, 0.00047f, 0.00071f, 0.00097f},
        std::array<float, 4>{0.00031f, 0.00043f, 0.00079f, 0.00103f},
    };

    /// Sizes the diffusers at `rate`, every write flushed below
    /// `flushThreshold`. Allocates.
    void prepare(float rate, float flushThreshold);
    void reset() noexcept;

    [[nodiscard]] float lengthSamples(std::size_t line) const noexcept
    {
        return length[line];
    }

    void setAmount(float smear) noexcept
    {
        gain = maxGain * smear;
    }

    [[nodiscard]] float process(std::size_t line, float x) noexcept
    {
        float y = x;
        for (std::size_t k = 0; k < 4; ++k)
        {
            auto& d = diffusers[(line * 4) + k];
            const float tapped = d.tap(taps[(line * 4) + k]);
            const float w = y + (gain * tapped);
            d.write(w);
            y = tapped - (gain * w);
        }
        return y;
    }

    [[nodiscard]] bool isSilent() const noexcept;

private:
    std::array<DelayLine, 8> diffusers;
    std::array<std::size_t, 8> taps{};
    std::array<float, 2> length{};
    float gain = 0.0f;
};

static_assert(DelaySmear<DelayDiffusion4>);

// --- The delay ------------------------------------------------------------------------------------

/// The delay, as decided (docs/dsp/delay.md#the-decision), over a smear
/// (Delay is the decided one, DelayDiffusion4):
///
/// - Two lines: A has Delay L's time and comes out on the left, B Delay R's
///   on the right. Normal mode: each channel into its own line, each line
///   feeding back into itself. Ping-pong: each line feeds the other, and
///   Spread distributes the input (delaySpreadInput()). The PingPong switch
///   is a 10 ms ramp between the two routings.
/// - The times in seconds, clamped to 3 ms-4 s, rounded to whole samples
///   and read by an exact tap; under Sync the caller passes noteSeconds(). A
///   change is a 50 ms crossfade from a tap at the old time to one at the
///   new; a change during it waits for its end.
/// - In the loop, each echo through the smear, then High Cut and Low Cut:
///   first-order lowpasses matched to the analog one-pole
///   (delayMatchedLowpass()), Low Cut the input less its lowpass. The line
///   is read early by the smear's length, so the echo's time is exact. Their
///   coefficients are recomputed at every host sample where a cut or Smear
///   moved.
/// - Feedback: k = 0.9 x Feedback. Width is mid/side on the wet. Dry/Wet is
///   equal power, sin((1 - w) pi/2) and sin(w pi/2): exactly 1 and 0 at the
///   ends.
/// - Feedback, PingPong, Spread, Width, the cuts and Dry/Wet are 10 ms
///   linear ramps at host samples; Smear 100 ms.
/// - The switch is a 10 ms crossfade between the input and the effect,
///   which fades the lines' input too. Faded out, the delay stops at the
///   fade's last sample above 0, its ramps with it; the echoes are cut. On
///   again, it starts empty.
/// - Every line write and filter and smear state is flushed to 0 below
///   2^-30. No oversampling, no latency.
///
/// prepare() allocates (two lines of 4 s); nothing else does. Satisfies
/// BlockProcessor.
/// Doc: docs/dsp/delay.md
template <DelaySmear Smear>
class BasicDelay
{
public:
    BasicDelay() noexcept;

    /// Delay L (line A) and Delay R (line B), s (clamped to 3 ms-4 s): a
    /// 50 ms crossfade to the new times.
    void setTimes(float leftSeconds, float rightSeconds) noexcept;
    void setTimesImmediately(float leftSeconds, float rightSeconds) noexcept;
    /// Feedback as a fraction, 0 to 1 (the knob's 0-100%; clamped).
    void setFeedback(float fraction) noexcept;
    void setFeedbackImmediately(float fraction) noexcept;
    /// Ping-pong mode on or off: a 10 ms ramp between the routings.
    void setPingPong(bool on) noexcept;
    void setPingPongImmediately(bool on) noexcept;
    /// Spread as a fraction, 0 (Left-Center-Right) to 1 (pure ping-pong).
    void setSpread(float fraction) noexcept;
    void setSpreadImmediately(float fraction) noexcept;
    /// Width as a fraction, 0 (mono echoes) to 1 (clamped).
    void setWidth(float fraction) noexcept;
    void setWidthImmediately(float fraction) noexcept;
    /// Low Cut as a fraction, 0 to 1 (the knob; delayLowCutHzFor()).
    void setLowCut(float fraction) noexcept;
    void setLowCutImmediately(float fraction) noexcept;
    /// High Cut as a fraction, 0 to 1 (the knob; delayHighCutHzFor()).
    void setHighCut(float fraction) noexcept;
    void setHighCutImmediately(float fraction) noexcept;
    /// Smear as a fraction, 0 to 1 (the knob's 0-10): a 100 ms ramp.
    void setSmear(float fraction) noexcept;
    void setSmearImmediately(float fraction) noexcept;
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

    /// No latency: the delay runs at the host rate.
    [[nodiscard]] static constexpr float latencySamples() noexcept
    {
        return 0.0f;
    }

    /// True when silence in gives exact silence out: switched off and faded
    /// out, or running with every line silent for its whole length and every
    /// filter and smear state 0.
    [[nodiscard]] bool isAtRest() const noexcept;

private:
    /// A line's read: samples behind the next write, and its crossfade.
    struct Read
    {
        std::size_t from = 1;
        std::size_t to = 1;
        std::size_t pending = 1;
        std::size_t count = 0;
    };

    [[nodiscard]] std::size_t readPosition(std::size_t line) const noexcept;
    [[nodiscard]] float readLine(std::size_t line) const noexcept;
    void advanceReads() noexcept;
    void updateCoefficients(float lowCutValue, float highCutValue, float smearValue) noexcept;
    void restart() noexcept;

    float rate = 0.0f;
    std::size_t numChannels = 2;
    LinearSmoother feedback;
    LinearSmoother pingPong;
    LinearSmoother spread;
    LinearSmoother width;
    LinearSmoother lowCut;
    LinearSmoother highCut;
    LinearSmoother smear;
    LinearSmoother dryWet;
    LinearSmoother fade;
    std::array<float, 2> timeSeconds{0.25f, 0.25f};
    std::array<Read, 2> reads{};
    std::size_t crossfadeLength = 1;
    std::array<DelayLine, 2> lines;
    Smear smearing;
    std::array<DelayLowpass, 2> highCuts{};
    std::array<DelayLowpass, 2> lowCuts{};
    DelayLowpassCoefficients highCoefficients{};
    DelayLowpassCoefficients lowCoefficients{};
    float lastLowCut = -1.0f;
    float lastHighCut = -1.0f;
    float lastSmear = -1.0f;
    float lastMix = -1.0f;
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    bool isOn = true;
    bool running = false;
};

extern template class BasicDelay<DelayDiffusion4>;

/// The decided delay: diffusion in the loop.
using Delay = BasicDelay<DelayDiffusion4>;

} // namespace anoesis::dsp::effects
