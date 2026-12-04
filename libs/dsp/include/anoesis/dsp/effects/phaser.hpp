// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/control/lfo.hpp>
#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/denormals.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/resampling/oversampler.hpp>

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <vector>

/// The master phaser (M1.7 task 2, decided 2026-11-28;
/// docs/dsp/phaser.md): six allpass stages, CenterFreq, Spread, LR Offset,
/// Width, an internal LFO, Feedback, Dry/Wet, 2x oversampling, stereo, an
/// on/off switch.
namespace anoesis::dsp::effects
{

// --- The laws -------------------------------------------------------------------------------------

inline constexpr std::size_t phaserStageCount = 6;

/// CenterFreq 0-10 spans 20 Hz to 20 kHz: log2(1000) / 10 octaves a unit
/// (a placeholder for PH2).
inline constexpr float phaserCenterOctavesPerUnit = 0.99657842846620870f;
inline constexpr float phaserLog2LowestCenter = 4.32192809488736235f; // log2(20)
/// Spread: neighbouring stages this many octaves apart per unit (PH3).
inline constexpr float phaserSpreadOctavesPerUnit = 0.2f;
/// LR Offset: the channels' centres this many octaves apart per unit (PH4).
inline constexpr float phaserOffsetOctavesPerUnit = 0.1f;
/// The internal LFO at Gain 10 moves the centre by this many CenterFreq
/// units (PH7: M1.5's scale, an LFO at Gain 10 is +-0.5, times 10).
inline constexpr float phaserLfoUnitsAtFullGain = 5.0f;
/// k at Feedback 100% (PH8).
inline constexpr float phaserMaxFeedback = 0.9f;
/// The one-pole highpass inside the feedback loop (PH10).
inline constexpr float phaserLoopHighpassHz = 30.0f;
/// What a state is flushed below, 2^-100 (-602 dB). FLT_MIN isn't enough: with
/// denormals flushed (ScopedFlushDenormals), a state stops decaying where its
/// next step is a denormal, up to FLT_MIN over the smallest g, about 2^-106.
inline constexpr float phaserQuiet = 0x1p-100f;
[[nodiscard]] inline float flushPhaserState(float x) noexcept
{
    return x > -phaserQuiet && x < phaserQuiet ? 0.0f : x;
}
/// The centre's limits: tan(pi f / fs) stays finite.
inline constexpr float phaserLowestHz = 5.0f;
inline constexpr float phaserHighestFraction = 0.45f; ///< of the oversampled rate

/// log2 of the middle notch's frequency at CenterFreq `units` (the knob and
/// its modulation, clamped to 0-10, plus the internal LFO's sweep, which
/// may take it outside).
[[nodiscard]] constexpr float phaserCenterLog2(float units) noexcept
{
    return phaserLog2LowestCenter + (units * phaserCenterOctavesPerUnit);
}

/// Stage `k`'s offset from the centre in octaves at Spread `spread`: evenly
/// spaced about the centre, so the middle notch stays at it.
[[nodiscard]] constexpr float phaserStageOctaves(std::size_t k, float spread) noexcept
{
    return spread * phaserSpreadOctavesPerUnit *
           (static_cast<float>(k) - (0.5f * static_cast<float>(phaserStageCount - 1)));
}

/// Channel `c`'s offset from the centre in octaves at LR Offset `offset`:
/// the left down and the right up by half each.
[[nodiscard]] constexpr float phaserChannelOctaves(std::size_t c, float offset) noexcept
{
    const float apart = offset * phaserOffsetOctavesPerUnit;
    return c == 1 ? 0.5f * apart : -0.5f * apart;
}

// --- The stages -----------------------------------------------------------------------------------

/// What a phaser stage provides. Each stage is an allpass whose output is
/// linear in its input for its present state, y = gain(c) u + offset(c),
/// which is what lets the phaser solve its feedback loop with no delay:
/// the chain's a and b are composed stage by stage, then
/// u = (x + k b) / (1 - k a).
///
/// - Coefficients: per stage, set from the trapezoidal integrator's gain
///   g = tan(pi f / fs) by coefficients(g).
/// - gain(c), offset(c): the linear form, without advancing.
/// - process(c, u): the output, the state advanced.
/// - flush(): the state flushed below phaserQuiet; atRest(): the state exactly 0.
///
/// A Phase 2 stage is a type meeting this and one explicit instantiation of
/// BasicPhaser in phaser.cpp.
template <typename S>
concept PhaserStage = std::default_initializable<S> && requires(S stage, const S cstage, float x) {
    typename S::Coefficients;
    { S::coefficients(x) } noexcept -> std::same_as<typename S::Coefficients>;
    { S::gain(S::coefficients(x)) } noexcept -> std::same_as<float>;
    { cstage.offset(S::coefficients(x)) } noexcept -> std::same_as<float>;
    { stage.process(S::coefficients(x), x) } noexcept -> std::same_as<float>;
    { stage.flush() } noexcept;
    { cstage.atRest() } noexcept -> std::same_as<bool>;
};

/// A first-order TPT allpass, (w - s) / (w + s): a trapezoidal one-pole
/// lowpass, 2 LP - x. 0 degrees at DC, -90 at its frequency, -180 at the top.
class FirstOrderAllpass
{
public:
    struct Coefficients
    {
        float g = 0.0f; ///< the one-pole's G = g / (1 + g)
    };

    [[nodiscard]] static Coefficients coefficients(float g) noexcept
    {
        return {.g = g / (1.0f + g)};
    }

    [[nodiscard]] static float gain(const Coefficients& c) noexcept
    {
        return (2.0f * c.g) - 1.0f;
    }

    [[nodiscard]] float offset(const Coefficients& c) const noexcept
    {
        return 2.0f * (1.0f - c.g) * state;
    }

    [[nodiscard]] float process(const Coefficients& c, float u) noexcept
    {
        const float t = (u - state) * c.g;
        const float lp = t + state;
        state = lp + t;
        return (2.0f * lp) - u;
    }

    void flush() noexcept
    {
        state = flushPhaserState(state);
    }

    [[nodiscard]] bool atRest() const noexcept
    {
        return state <= 0.0f && state >= 0.0f;
    }

private:
    float state = 0.0f;
};

static_assert(PhaserStage<FirstOrderAllpass>);

// --- The phaser -----------------------------------------------------------------------------------

/// The phaser, as decided (docs/dsp/phaser.md#the-decision), over a stage
/// type (Phaser is the decided one, six first-order allpasses):
///
/// - 2x through its own Oversampler (latencySamples(): 3.18 base-rate
///   samples). Dry/Wet is mixed inside it, linearly.
/// - Every knob is a 10 ms linear ramp at host samples. CenterFreq is
///   clamped to 0-10 before its law (the engine adds the global modulation,
///   Target::phaserFrequency, before calling setCenter()); the internal LFO
///   is added after.
/// - The coefficients are set every host sample and held over its two
///   oversampled samples, prewarped at the centre: g_k = tan(pi f_c / fs)
///   x 2^(stage k's octaves), so the middle notch is exact at any Spread.
///   Spread's ratios are computed only while Spread moves.
/// - The feedback loop is delay-free: k = 0.9 x Feedback, a one-pole 30 Hz
///   highpass inside it, no level compensation.
/// - Width is mid/side on the wet, before the mix. LR Offset moves the
///   channels' centres apart.
/// - The internal LFO is the library's Lfo (a sine), one for both channels,
///   free-running from reset(). Its rate is a note value synced to the
///   host's tempo (setLfoPhaseIncrement() with notePhaseIncrement(), once a
///   block), or Hz where there is no tempo (setLfoRateHz(), the Rack module).
/// - The switch is a 10 ms crossfade between the input and the effect;
///   faded out, the phaser stops and is reset (the LFO runs on from where it
///   was when switched on again, as a free LFO).
/// - Every state is flushed below phaserQuiet every 64 host samples counted from
///   the start (flushGridSamples), so a decay doesn't depend on the blocks.
///
/// prepare() allocates; nothing else does. Satisfies BlockProcessor.
/// Doc: docs/dsp/phaser.md
template <PhaserStage Stage>
class BasicPhaser
{
public:
    /// The knobs' ramps and the switch's crossfade time.
    static constexpr float rampSeconds = 0.01f;

    BasicPhaser() noexcept;

    /// CenterFreq, 0-10 (clamped): the knob plus its modulation.
    void setCenter(float units) noexcept;
    void setCenterImmediately(float units) noexcept;
    /// CenterFreq over `samples` samples in place of the 10 ms ramp: a
    /// modulated CenterFreq, following the engine's grid.
    void rampCenter(float units, std::size_t samples) noexcept;
    /// Spread, 0-10 (clamped).
    void setSpread(float units) noexcept;
    void setSpreadImmediately(float units) noexcept;
    /// LR Offset, -10 to 10 (clamped).
    void setOffset(float units) noexcept;
    void setOffsetImmediately(float units) noexcept;
    /// Width as a fraction, 0 (mono wet) to 1 (clamped).
    void setWidth(float fraction) noexcept;
    void setWidthImmediately(float fraction) noexcept;
    /// Feedback as a fraction, 0 to 1 (clamped).
    void setFeedback(float fraction) noexcept;
    void setFeedbackImmediately(float fraction) noexcept;
    /// Dry/Wet as a fraction, 0 (dry) to 1 (clamped).
    void setDryWet(float fraction) noexcept;
    void setDryWetImmediately(float fraction) noexcept;

    /// The internal LFO's Gain, 0-10 (clamped; the Lfo's own 10 ms ramp).
    /// 0 turns the sweep off.
    void setLfoGain(float units) noexcept;
    /// The LFO's rate as an exact increment (notePhaseIncrement()), once a
    /// block: the synced rate.
    void setLfoPhaseIncrement(std::uint64_t increment) noexcept;
    /// The LFO's rate in Hz, for a host with no tempo.
    void setLfoRateHz(float hz) noexcept;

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
    /// out, or running with every state exactly zero.
    [[nodiscard]] bool isAtRest() const noexcept;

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

    struct Channel
    {
        std::array<Stage, phaserStageCount> stages{};
        std::array<typename Stage::Coefficients, phaserStageCount> coefficients{};
        float highpass = 0.0f; ///< the loop highpass's state
    };

    void restart() noexcept;
    void processInner(const AudioBlock& inner, std::size_t numSamples, std::size_t numChannels) noexcept;
    [[nodiscard]] float runChannel(Channel& channel, float x, float k) const noexcept;

    Oversampler oversampler{OversamplingFactor::two};
    ProcessSpec hostSpec{};
    float innerRate = 0.0f;
    float highpassG = 0.0f;
    LinearSmoother center;
    LinearSmoother spread;
    LinearSmoother offset;
    LinearSmoother width;
    LinearSmoother feedback;
    LinearSmoother dryWet;
    LinearSmoother fade;
    Lfo lfo;
    bool isOn = true;
    bool running = false;
    std::array<Channel, 2> channels{};
    /// Spread's ratios 2^(stage k's octaves), for `ratiosSpread`.
    std::array<float, phaserStageCount> ratios{};
    std::uint32_t ratiosSpread = 0;
    bool ratiosValid = false;
    std::size_t flushCount = 0; ///< host samples since the last flush (flushGridSamples)
    std::vector<float> dry;
    std::vector<Frame> frames;
    std::vector<float> lfoValues;
};

extern template class BasicPhaser<FirstOrderAllpass>;

/// The decided phaser: six first-order allpasses.
using Phaser = BasicPhaser<FirstOrderAllpass>;

} // namespace anoesis::dsp::effects
