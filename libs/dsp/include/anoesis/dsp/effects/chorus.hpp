// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/effects/delay_line.hpp>
#include <anoesis/dsp/resampling/oversampler.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

/// The master chorus/flanger (M1.7 task 3, decided 2026-11-29;
/// docs/dsp/chorus.md): Delay, Depth, Rate, Feedback, Dual Mode, Width,
/// Dry/Wet, 2x oversampling, stereo, an on/off switch.
namespace anoesis::dsp::effects
{

// --- The laws -------------------------------------------------------------------------------------

/// A stage is one line per channel; Dual Mode adds the second stage.
inline constexpr std::size_t chorusStageCount = 2;
/// Delay's range, ms (the template's).
inline constexpr float chorusMinDelayMs = 1.0f;
inline constexpr float chorusMaxDelayMs = 40.0f;
/// The sweep at Depth 100%, ms (a placeholder for CH3): under
/// 1 / (pi x 27.5 Hz), so the read never stands still.
inline constexpr float chorusSweepMs = 10.0f;
/// Rate's range, Hz (the template's).
inline constexpr float chorusMinRateHz = 0.01f;
inline constexpr float chorusMaxRateHz = 27.5f;
/// k at Feedback 100% (a placeholder for CH8).
inline constexpr float chorusMaxFeedback = 0.9f;
/// The lines hold this much: the longest delay and sweep, and a margin.
inline constexpr float chorusReachMs = 50.25f;

/// The delay in ms at Delay `delayMs`, Depth `depth` (0-1) and LFO value
/// `m` (-1 to 1): the sweep above Delay, "the delay offset" (p. 24).
[[nodiscard]] constexpr float chorusDelayMs(float delayMs, float depth, float m) noexcept
{
    return delayMs + (depth * chorusSweepMs * 0.5f * (1.0f + m));
}

/// Line (channel `c`, stage `s`)'s LFO phase in quarter cycles: L and R
/// opposite, Dual's stage a quarter on (0, 180, then 90, 270 degrees).
[[nodiscard]] constexpr unsigned chorusQuarter(std::size_t c, std::size_t s) noexcept
{
    return ((2U * static_cast<unsigned>(c)) + static_cast<unsigned>(s)) % 4U;
}

// --- The chorus -----------------------------------------------------------------------------------

/// The chorus, as decided (docs/dsp/chorus.md#the-decision), over an
/// interpolator (Chorus is the decided one, cubic Hermite):
///
/// - 2x through its own Oversampler (latencySamples(): 3.18 base-rate
///   samples). Dry/Wet is mixed inside it, linearly.
/// - A stage is one DelayLine per channel, fed from that channel and
///   feeding back into itself (k = 0.9 x Feedback, positive, uncompensated).
///   Dual Mode adds a second stage; its lines are always written, and the
///   channel's two are summed (a + b) / sqrt(2).
/// - Each line is read at Delay + Depth x 10 ms x (1 + m) / 2, m its LFO
///   value: one 32.32 phase, a sine, evaluated every host sample and
///   interpolated across the oversampled samples; the four lines at 0, 180
///   (stage 1, L and R) and 90, 270 degrees (stage 2). Rate is in Hz, never
///   synced, with no ramp (the phase is continuous).
/// - Delay and Depth are 100 ms linear ramps, as is Dual's fade; Feedback,
///   Width and Dry/Wet 10 ms. All at host samples.
/// - Width is mid/side on the wet, before the mix.
/// - The switch is a 10 ms crossfade between the input and the effect, which
///   fades the lines' input too, so they fill without a step. Faded out, the
///   chorus stops at the fade's last sample above 0, and starts with empty
///   lines when switched on again; the LFO's phase runs on from where it
///   stopped.
///
/// prepare() allocates; nothing else does. Satisfies BlockProcessor.
/// Doc: docs/dsp/chorus.md
template <DelayInterpolator Interpolator>
class BasicChorus
{
public:
    /// Feedback's, Width's and Dry/Wet's ramps and the switch's crossfade.
    static constexpr float rampSeconds = 0.01f;
    /// Delay's and Depth's ramps and Dual's fade: they change what the lines
    /// read, and a 10 ms ramp would run the read backwards.
    static constexpr float lineRampSeconds = 0.1f;

    BasicChorus() noexcept;

    /// Delay in ms, 1-40 (clamped).
    void setDelay(float ms) noexcept;
    void setDelayImmediately(float ms) noexcept;
    /// Depth as a fraction, 0 (a constant delay) to 1 (clamped).
    void setDepth(float fraction) noexcept;
    void setDepthImmediately(float fraction) noexcept;
    /// Rate in Hz, 0.01-27.5 (clamped), from the next host sample.
    void setRateHz(float hz) noexcept;
    /// Feedback as a fraction, 0 to 1 (clamped).
    void setFeedback(float fraction) noexcept;
    void setFeedbackImmediately(float fraction) noexcept;
    /// Dual Mode: the second stage, faded in or out.
    void setDual(bool on) noexcept;
    void setDualImmediately(bool on) noexcept;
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

    /// The round trip's delay in base-rate samples, for delay compensation.
    [[nodiscard]] float latencySamples() const noexcept;

    /// True when silence in gives exact silence out: switched off and faded
    /// out, or running with every line silent and the halfbands at rest.
    [[nodiscard]] bool isAtRest() const noexcept;

private:
    struct Frame
    {
        float delay = 0.0f;
        float depth = 0.0f;
        float feedback = 0.0f;
        float dual = 0.0f;
        float width = 1.0f;
        float wet = 0.0f;
        float gate = 1.0f;
    };

    /// The LFO's wave a quarter cycle apart: every line is +-a or +-b.
    struct Quad
    {
        float a = 0.0f;
        float b = 0.0f;
    };

    /// The previous host sample's, interpolated from.
    struct Last
    {
        Quad quad{};
        float delay = 0.0f;
        float depth = 0.0f;
    };

    void updateIncrement() noexcept;
    void restart() noexcept;
    void processInner(const AudioBlock& inner, std::size_t numSamples, std::size_t numChannels) noexcept;
    [[nodiscard]] DelayLine& line(std::size_t c, std::size_t s) noexcept;

    Oversampler oversampler{OversamplingFactor::two};
    ProcessSpec hostSpec{};
    float innerRate = 0.0f;
    LinearSmoother delay;
    LinearSmoother depth;
    LinearSmoother feedback;
    LinearSmoother dual;
    LinearSmoother width;
    LinearSmoother dryWet;
    LinearSmoother fade;
    float rateHz = 1.0f;
    std::uint64_t increment = 0;
    std::uint64_t phase = 0;
    Last last{};
    bool isOn = true;
    bool running = false;
    bool started = false;
    std::array<DelayLine, std::size_t{2} * chorusStageCount> lines{};
    std::vector<float> dry;
    std::vector<Frame> frames;
};

extern template class BasicChorus<HermiteInterpolator>;

/// The decided chorus: cubic Hermite interpolation.
using Chorus = BasicChorus<HermiteInterpolator>;

} // namespace anoesis::dsp::effects
