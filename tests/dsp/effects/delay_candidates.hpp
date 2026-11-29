// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The delay's stage-1 candidates (M1.7 task 6; docs/dsp/delay.md), each as a
// setting of one stereo processor built on the library's DelayLine,
// HermiteInterpolator and LinearSmoother. Sylenth1's delay has Delay L and
// Delay R (note values with Sync on, "1/64 -> 1/2" in the template; seconds
// with it off), Feedback, PingPong, Spread ("only influence on the delay in
// pingpong mode… a spread of 0 can create Left-Center-Right delay types,
// while a spread of 10 will create pure pingpong delays"), Width, Low Cut and
// High Cut ("filtering the high or low frequencies at each delay"), Smear
// ("its frequency content is smeared out over time… If it is set to 0, the
// delays will not be smeared out") and Dry/Wet (manual pp. 26-27). The
// candidates:
//
// - **Ping-pong's routing.** Both read the two lines (A, Delay L's time, out
//   on the left; B, Delay R's, on the right) and cross their feedback (A into
//   B, B into A). Then either:
//   - Spread distributes the input between the lines: at 0 the left into A
//     and the right into B, so a centred click comes back left (Delay L),
//     right (Delay R) and centred (both, at L + R) in turn; at 10 both into
//     A, a pure ping-pong; between, A takes L + s R and B (1 - s) R, scaled
//     by 1/sqrt(1 + s^2) so a centred input's echoes keep their power; or
//   - the input summed into A, and Spread pans the lines' outputs, from the
//     centre at 0 to hard left and right at 10 (equal power).
//   Normal mode: each channel its own line and its own feedback. The mode
//   change ramps between the two routings with the knobs.
// - **The times' read:** whole samples (an exact tap, at most half a sample
//   off the note value); or the fractional time through cubic Hermite.
// - **A time change** (a knob, or a tempo change under Sync): a crossfade
//   between a tap at the old time and one at the new (10 ms, a change
//   during a fade waiting for its end); a glide (a ramp of the read, through
//   Hermite while it moves: tape-like, the pitch bends); or a step.
// - **Where the filters and the smear act:** in the loop (every echo
//   filtered and smeared again: each repeat darker and more diffuse than the
//   last), or on the wet (every echo filtered and smeared once, the loop a
//   pure gain).
// - **Low Cut and High Cut:** the template's laws (3.23 Hz x 2^(13 v) and
//   21.12 kHz x 2^(-8 v)), as first-order lowpasses matched to the analog
//   one-pole's magnitude at DC, the cutoff (or fs/4) and Nyquist (eq.md's
//   matched design; the highpass x - lowpass), the same at every rate; as
//   first-order TPT filters (bilinear, prewarped, the cutoff limited to
//   0.49 fs: near Nyquist they cramp, so the open High Cut is brighter at
//   44.1 kHz than at 96); or as TPT SVFs (12 dB/octave, Butterworth).
// - **Smear:**
//   - diffusion: four Schroeder allpasses per line (0.29-1.03 ms, in
//     seconds), their gain 0.7 x Smear (a placeholder), the line read that
//     much earlier, so at Smear 0 (a pure delay of their length) the echo is
//     exactly the line's;
//   - dispersion: eight first-order allpasses per line whose group delay at
//     DC grows with Smear (to 1 ms each at Smear 10, a placeholder), so an
//     echo's low end arrives later than its top: a chirp. At Smear 0 each is
//     a unit delay, compensated the same way.
// - **Feedback:** k = Feedback x a top (0.9, a placeholder; 1 sustains).
// - **Dry/Wet:** equal power (an echo is uncorrelated with the dry over
//   short windows), or linear.
// - **Width:** mid/side on the wet, 0 mono.
// - **The filters' and smear's coefficients:** at every host sample where a
//   knob moved, or on a 32-sample grid counted from reset().
// - **The switch:** skip, or a 10 ms crossfade that fades the lines' input.
// - **Ramps:** Feedback, Spread, Width, the cuts, Dry/Wet and the mode 10 ms
//   linear at host samples, or steps; Smear its own length (a moving
//   allpass gain modulates what passes through it).
// - **Denormals:** every write and state flushed to 0 below a threshold
//   (2^-30, as the reverb's; or FLT_MIN), or never.
// - **The longest time:** the lines sized for maxDelaySeconds (4 s, a
//   placeholder: 1/2 note down to 30 BPM); longer times are clamped.
//
// Laws and ends are working hypotheses (the demo measures them in M1.13).
// Nothing allocates after prepare().

#pragma once

#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/effects/delay_line.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>

namespace anoesis::test::delay
{

namespace dsp = anoesis::dsp;

// --- The settings ------------------------------------------------------------------------------

enum class PingPongInput : std::uint8_t
{
    spreadInput, ///< Spread distributes the input between the two lines
    panOutput,   ///< the input summed into line A; Spread pans the lines' outputs
};

enum class TimeRead : std::uint8_t
{
    wholeSamples, ///< the time rounded to a sample, read by an exact tap
    fractional,   ///< the exact time, read through cubic Hermite
};

enum class TimeChange : std::uint8_t
{
    crossfade, ///< from a tap at the old time to one at the new over timeFadeSeconds
    ramp,      ///< the read glides over timeRampSeconds (through Hermite while it moves)
    step,      ///< the new time at once
};

enum class Place : std::uint8_t
{
    inLoop, ///< the filters and the smear inside the feedback loop: each echo again
    onWet,  ///< on the wet only: each echo once, the loop a pure gain
};

enum class FilterSlope : std::uint8_t
{
    matchedOnePole, ///< first-order, matched to the analog one-pole at DC, the cutoff and Nyquist
    onePole,        ///< first-order TPT (bilinear) lowpass and highpass, 6 dB/octave
    twoPole,        ///< TPT SVF, Butterworth, 12 dB/octave
};

enum class SmearKind : std::uint8_t
{
    diffusion,  ///< four Schroeder allpasses per line
    dispersion, ///< eight first-order allpasses per line: a chirp
};

enum class MixLaw : std::uint8_t
{
    equalPower, ///< sin((1 - w) pi/2) dry + sin(w pi/2) wet: exactly 1 and 0 at the ends
    linear,     ///< (1 - w) dry + w wet
};

enum class CoefficientUpdate : std::uint8_t
{
    hostSample, ///< at every host sample where a cut or Smear moved
    grid,       ///< on a 32-sample grid counted from reset()
};

enum class Switching : std::uint8_t
{
    crossfade, ///< a 10 ms linear crossfade between the input and the effect
    skip,      ///< off: the input; on: a fresh processor from its sample
};

struct Settings
{
    PingPongInput pingPongInput = PingPongInput::spreadInput;
    TimeRead timeRead = TimeRead::wholeSamples;
    TimeChange timeChange = TimeChange::crossfade;
    float timeFadeSeconds = 0.05f; ///< TimeChange::crossfade
    float timeRampSeconds = 0.1f;  ///< TimeChange::ramp
    Place place = Place::inLoop;
    FilterSlope filterSlope = FilterSlope::matchedOnePole;
    SmearKind smearKind = SmearKind::diffusion;
    float maxFeedback = 0.9f;            ///< k at Feedback 100% (a placeholder)
    float maxDiffusion = 0.7f;           ///< the diffusers' gain at Smear 10 (a placeholder)
    float maxDispersionSeconds = 0.001f; ///< each dispersion stage's delay at DC at Smear 10 (a placeholder)
    MixLaw mixLaw = MixLaw::equalPower;
    CoefficientUpdate coefficientUpdate = CoefficientUpdate::hostSample;
    Switching switching = Switching::crossfade;
    bool fadeWrites = true;        ///< the lines' input through the switch's fade
    float rampSeconds = 0.01f;     ///< every knob but the times and Smear; 0 steps
    float smearRampSeconds = 0.1f; ///< Smear's ramp; 0 steps
    float flushBelow = 0x1p-30f;   ///< writes and states below it are 0; 0 never
    float maxDelaySeconds = 4.0f;  ///< the lines' length (a placeholder)
};

// --- The laws ----------------------------------------------------------------------------------

inline constexpr float minDelaySeconds = 0.003f; ///< above the diffusers' 2.44 ms
inline constexpr float fadeSeconds = 0.01f;
inline constexpr std::size_t gridSamples = 32;
inline constexpr float lowCutMinHz = 3.2328f;   ///< the template's converter: 3.2328 e^(9.0109 v)
inline constexpr float lowCutOctaves = 13.0f;   ///< 9.0109 / ln 2
inline constexpr float highCutMaxHz = 21120.0f; ///< 21120 e^(-5.545 v)
inline constexpr float highCutOctaves = 8.0f;   ///< 5.545 / ln 2
inline constexpr float maxCutoffRatio = 0.49f;  ///< cutoffs limited to 0.49 fs
inline constexpr std::size_t diffusersPerLine = 4;
inline constexpr std::size_t dispersionStages = 8;

/// The diffusers' lengths in seconds, per line (A left, B right).
inline constexpr std::array<std::array<float, diffusersPerLine>, 2> diffuserSeconds{
    std::array<float, diffusersPerLine>{0.00029f, 0.00047f, 0.00071f, 0.00097f},
    std::array<float, diffusersPerLine>{0.00031f, 0.00043f, 0.00079f, 0.00103f},
};

/// Low Cut's frequency at the knob `v` (0-1): 3.23 Hz to 26.5 kHz.
[[nodiscard]] inline float lowCutHzFor(float v) noexcept
{
    return lowCutMinHz * std::exp2(lowCutOctaves * v);
}

/// High Cut's frequency at the knob `v` (0-1): 21.12 kHz down to 82.5 Hz.
[[nodiscard]] inline float highCutHzFor(float v) noexcept
{
    return highCutMaxHz * std::exp2(-highCutOctaves * v);
}

/// tan(pi f / fs), f limited to 0.49 fs: a TPT filter's prewarped gain.
[[nodiscard]] inline float prewarp(float hz, float rate) noexcept
{
    return std::tan(std::numbers::pi_v<float> * std::min(hz, maxCutoffRatio * rate) / rate);
}

/// A dispersion stage's coefficient for a group delay of `tau` samples at DC
/// (tau >= 1): (1 - tau) / (1 + tau), so tau 1 is a unit delay.
[[nodiscard]] constexpr float dispersionCoefficient(float tau) noexcept
{
    return (1.0f - tau) / (1.0f + tau);
}

/// A first-order lowpass with unity gain at DC: y = b0 x + b1 x[-1] - a1
/// y[-1] with a1 = b0 + b1 - 1, run as y[-1] + b0 (x - y[-1]) + b1 (x[-1] -
/// y[-1]), so its coefficients' DC gain is exactly 1 however near 1 the pole
/// (a 3 Hz pole is 0.99958, which a1 in float holds only to 1.5e-4 of 1 +
/// a1). Run in float, its output settles within ulp / (b0 + b1) of a
/// constant input (stage 2's test).
struct FirstOrder
{
    float b0 = 1.0f;
    float b1 = 0.0f;
};

/// A first-order lowpass matched to the analog one-pole wc / (s + wc) in
/// magnitude at DC (1), at the cutoff or fs/4 if that is lower, and at
/// Nyquist: eq.md's matched shelf with the shelf's gain taken to 0. Every
/// cutoff, above Nyquist too, has the analog magnitude at those points.
[[nodiscard]] inline FirstOrder matchedLowpass(float hz, float rate) noexcept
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

/// Ping-pong's input to the lines under spreadInput at Spread `s` (0-1):
/// A = (L + s R) c, B = (1 - s) R c, c = 1 / sqrt(1 + s^2).
struct LinePair
{
    float a = 0.0f;
    float b = 0.0f;
};

[[nodiscard]] inline LinePair spreadInputFor(float left, float right, float s) noexcept
{
    const float c = 1.0f / std::sqrt(1.0f + (s * s));
    return {.a = (left + (s * right)) * c, .b = ((1.0f - s) * right) * c};
}

// --- The parts ---------------------------------------------------------------------------------

[[nodiscard]] inline float flushed(float x, float below) noexcept
{
    return std::fabs(x) < below ? 0.0f : x;
}

/// A first-order TPT lowpass; the highpass is x - lowpass.
struct OnePole
{
    float s = 0.0f;

    [[nodiscard]] float lowpass(float x, float bigG, float below) noexcept
    {
        const float v = (x - s) * bigG;
        const float y = v + s;
        s = flushed(y + v, below);
        return y;
    }

    [[nodiscard]] bool isClear() const noexcept
    {
        return s <= 0.0f && s >= 0.0f;
    }
};

/// A first-order section's state.
struct Section
{
    float x1 = 0.0f;
    float y1 = 0.0f;

    [[nodiscard]] float step(float x, const FirstOrder& c, float below) noexcept
    {
        const float y = y1 + (c.b0 * (x - y1)) + (c.b1 * (x1 - y1));
        x1 = x;
        y1 = flushed(y, below);
        return y1;
    }

    [[nodiscard]] bool isClear() const noexcept
    {
        return x1 <= 0.0f && x1 >= 0.0f && y1 <= 0.0f && y1 >= 0.0f;
    }
};

/// A TPT state-variable filter, Butterworth (2R = sqrt 2).
struct Svf
{
    float s1 = 0.0f;
    float s2 = 0.0f;

    struct Out
    {
        float low = 0.0f;
        float high = 0.0f;
    };

    [[nodiscard]] Out step(float x, float g, float h, float below) noexcept
    {
        constexpr float twoR = std::numbers::sqrt2_v<float>;
        const float hp = (x - ((twoR + g) * s1) - s2) * h;
        const float v1 = g * hp;
        const float bp = v1 + s1;
        s1 = flushed(bp + v1, below);
        const float v2 = g * bp;
        const float lp = v2 + s2;
        s2 = flushed(lp + v2, below);
        return {.low = lp, .high = hp};
    }

    [[nodiscard]] bool isClear() const noexcept
    {
        return s1 <= 0.0f && s1 >= 0.0f && s2 <= 0.0f && s2 >= 0.0f;
    }
};

/// The two cuts' coefficients at one moment.
struct CutCoefficients
{
    float highG = 0.0f;    ///< High Cut (a lowpass): tan
    float lowG = 0.0f;     ///< Low Cut (a highpass): tan
    float highBigG = 0.0f; ///< one-pole: g / (1 + g)
    float lowBigG = 0.0f;
    float highH = 0.0f; ///< SVF: 1 / (1 + 2R g + g^2)
    float lowH = 0.0f;
    FirstOrder highMatched{}; ///< matched: High Cut's lowpass
    FirstOrder lowMatched{};  ///< matched: Low Cut's lowpass (the highpass x - it)
};

[[nodiscard]] inline CutCoefficients cutCoefficientsFor(float lowCut, float highCut, float rate,
                                                        FilterSlope slope) noexcept
{
    if (slope == FilterSlope::matchedOnePole)
    {
        return {
            .highMatched = matchedLowpass(highCutHzFor(highCut), rate),
            .lowMatched = matchedLowpass(lowCutHzFor(lowCut), rate),
        };
    }
    const float gh = prewarp(highCutHzFor(highCut), rate);
    const float gl = prewarp(lowCutHzFor(lowCut), rate);
    constexpr float twoR = std::numbers::sqrt2_v<float>;
    return {
        .highG = gh,
        .lowG = gl,
        .highBigG = gh / (1.0f + gh),
        .lowBigG = gl / (1.0f + gl),
        .highH = 1.0f / (1.0f + (twoR * gh) + (gh * gh)),
        .lowH = 1.0f / (1.0f + (twoR * gl) + (gl * gl)),
    };
}

/// One channel's High Cut then Low Cut.
struct Cuts
{
    Section highMatched;
    Section lowMatched;
    OnePole highOne;
    OnePole lowOne;
    Svf highTwo;
    Svf lowTwo;

    [[nodiscard]] float process(float x, const CutCoefficients& c, FilterSlope slope, float below) noexcept
    {
        if (slope == FilterSlope::matchedOnePole)
        {
            const float lp = highMatched.step(x, c.highMatched, below);
            return lp - lowMatched.step(lp, c.lowMatched, below);
        }
        if (slope == FilterSlope::onePole)
        {
            const float lp = highOne.lowpass(x, c.highBigG, below);
            return lp - lowOne.lowpass(lp, c.lowBigG, below);
        }
        const float lp = highTwo.step(x, c.highG, c.highH, below).low;
        return lowTwo.step(lp, c.lowG, c.lowH, below).high;
    }

    void clear() noexcept
    {
        *this = {};
    }

    [[nodiscard]] bool isClear() const noexcept
    {
        return highMatched.isClear() && lowMatched.isClear() && highOne.isClear() && lowOne.isClear() &&
               highTwo.isClear() && lowTwo.isClear();
    }
};

/// A Schroeder allpass of `length` samples: w = x + g w[-M], y = w[-M] - g w.
/// At g = 0 a pure delay of M.
struct Diffuser
{
    dsp::effects::DelayLine line;
    std::size_t length = 1;

    [[nodiscard]] float process(float x, float g) noexcept
    {
        const float d = line.tap(length);
        const float w = x + (g * d);
        line.write(w);
        return d - (g * w);
    }
};

/// A first-order allpass y = a x + x[-1] - a y[-1]: at a = 0 a unit delay.
struct DispersionStage
{
    float x1 = 0.0f;
    float y1 = 0.0f;

    [[nodiscard]] float process(float x, float a, float below) noexcept
    {
        const float y = (a * x) + x1 - (a * y1);
        x1 = x;
        y1 = flushed(y, below);
        return y1;
    }

    [[nodiscard]] bool isClear() const noexcept
    {
        return x1 <= 0.0f && x1 >= 0.0f && y1 <= 0.0f && y1 >= 0.0f;
    }
};

/// One line's smear: its diffusers and its dispersion stages (one is used).
struct Smear
{
    std::array<Diffuser, diffusersPerLine> diffusers;
    std::array<DispersionStage, dispersionStages> stages;

    [[nodiscard]] float process(float x, SmearKind kind, float g, float a, float below) noexcept
    {
        float y = x;
        if (kind == SmearKind::diffusion)
        {
            for (auto& d : diffusers)
            {
                y = d.process(y, g);
            }
            return y;
        }
        for (auto& s : stages)
        {
            y = s.process(y, a, below);
        }
        return y;
    }

    void clear() noexcept
    {
        for (auto& d : diffusers)
        {
            d.line.reset();
        }
        stages = {};
    }

    [[nodiscard]] bool isClear() const noexcept
    {
        return std::ranges::all_of(diffusers, [](const Diffuser& d) { return d.line.isSilent(); }) &&
               std::ranges::all_of(stages, [](const DispersionStage& s) { return s.isClear(); });
    }
};

/// A line's read position and its change (crossfade, ramp or step).
struct Read
{
    float from = 1.0f; ///< samples behind the next write
    float to = 1.0f;
    float pending = 1.0f;
    std::size_t count = 0;     ///< samples left of the crossfade
    dsp::LinearSmoother glide; ///< TimeChange::ramp
};

// --- The processor -----------------------------------------------------------------------------

class Delay
{
public:
    explicit Delay(const Settings& s = {}) noexcept : settings(s)
    {
        fade.setCurrentAndTarget(1.0f);
        width.setCurrentAndTarget(1.0f);
        feedback.setCurrentAndTarget(0.5f);
        spread.setCurrentAndTarget(1.0f);
        dryWet.setCurrentAndTarget(0.0f);
        timeSeconds = {0.25f, 0.25f};
    }

    /// Delay L (line A) and Delay R (line B) in seconds, clamped to
    /// [minDelaySeconds, maxDelaySeconds]. Under Sync, noteSeconds().
    void setTimes(float leftSeconds, float rightSeconds) noexcept
    {
        timeSeconds = {clampTime(leftSeconds), clampTime(rightSeconds)};
        for (std::size_t c = 0; c < 2; ++c)
        {
            const float at = readPosition(c);
            reads[c].pending = at;
            reads[c].glide.setTarget(at);
            if (settings.timeChange == TimeChange::step)
            {
                reads[c].from = at;
                reads[c].to = at;
                reads[c].count = 0;
            }
        }
    }
    void setTimesImmediately(float leftSeconds, float rightSeconds) noexcept
    {
        timeSeconds = {clampTime(leftSeconds), clampTime(rightSeconds)};
        for (std::size_t c = 0; c < 2; ++c)
        {
            const float at = readPosition(c);
            reads[c].from = at;
            reads[c].to = at;
            reads[c].pending = at;
            reads[c].count = 0;
            reads[c].glide.setCurrentAndTarget(at);
        }
    }
    /// Feedback, 0-1 (the knob's 0-100%).
    void setFeedback(float v) noexcept
    {
        feedback.setTarget(std::clamp(v, 0.0f, 1.0f));
    }
    void setFeedbackImmediately(float v) noexcept
    {
        feedback.setCurrentAndTarget(std::clamp(v, 0.0f, 1.0f));
    }
    void setPingPong(bool on) noexcept
    {
        pingPong.setTarget(on ? 1.0f : 0.0f);
    }
    void setPingPongImmediately(bool on) noexcept
    {
        pingPong.setCurrentAndTarget(on ? 1.0f : 0.0f);
    }
    /// Spread, 0-1 (the knob's 0-100%).
    void setSpread(float v) noexcept
    {
        spread.setTarget(std::clamp(v, 0.0f, 1.0f));
    }
    void setSpreadImmediately(float v) noexcept
    {
        spread.setCurrentAndTarget(std::clamp(v, 0.0f, 1.0f));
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
    /// Low Cut, 0-1 (the knob; lowCutHzFor()).
    void setLowCut(float v) noexcept
    {
        lowCut.setTarget(std::clamp(v, 0.0f, 1.0f));
    }
    void setLowCutImmediately(float v) noexcept
    {
        lowCut.setCurrentAndTarget(std::clamp(v, 0.0f, 1.0f));
    }
    /// High Cut, 0-1 (the knob; highCutHzFor()).
    void setHighCut(float v) noexcept
    {
        highCut.setTarget(std::clamp(v, 0.0f, 1.0f));
    }
    void setHighCutImmediately(float v) noexcept
    {
        highCut.setCurrentAndTarget(std::clamp(v, 0.0f, 1.0f));
    }
    /// Smear, 0-1 (the knob's 0-10).
    void setSmear(float v) noexcept
    {
        smear.setTarget(std::clamp(v, 0.0f, 1.0f));
    }
    void setSmearImmediately(float v) noexcept
    {
        smear.setCurrentAndTarget(std::clamp(v, 0.0f, 1.0f));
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
        for (auto* s : {&feedback, &pingPong, &spread, &width, &lowCut, &highCut, &smear, &dryWet})
        {
            s->setRampTime(s == &smear ? settings.smearRampSeconds : settings.rampSeconds);
            s->prepare(spec);
        }
        fade.setRampTime(fadeSeconds);
        fade.prepare(spec);
        crossfadeLength =
            std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(settings.timeFadeSeconds * rate)));
        const auto longest = static_cast<std::size_t>(std::ceil(settings.maxDelaySeconds * rate)) + 4;
        for (std::size_t c = 0; c < 2; ++c)
        {
            lines[c].setFlushThreshold(settings.flushBelow);
            lines[c].prepare(longest);
            compensation[c] = 0.0f;
            for (std::size_t k = 0; k < diffusersPerLine; ++k)
            {
                auto& d = smears[c].diffusers[k];
                d.length =
                    std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(diffuserSeconds[c][k] * rate)));
                d.line.setFlushThreshold(settings.flushBelow);
                d.line.prepare(d.length);
                if (settings.smearKind == SmearKind::diffusion)
                {
                    compensation[c] += static_cast<float>(d.length);
                }
            }
            if (settings.smearKind == SmearKind::dispersion)
            {
                compensation[c] = static_cast<float>(dispersionStages);
            }
            reads[c].glide.setRampTime(settings.timeChange == TimeChange::ramp ? settings.timeRampSeconds : 0.0f);
            reads[c].glide.prepare(spec);
        }
        setTimesImmediately(timeSeconds[0], timeSeconds[1]);
        reset();
    }

    void reset() noexcept
    {
        for (auto* s : {&feedback, &pingPong, &spread, &width, &lowCut, &highCut, &smear, &dryWet})
        {
            s->reset();
        }
        fade.reset();
        for (auto& r : reads)
        {
            r.glide.reset();
            r.from = r.glide.currentValue();
            r.to = r.from;
            r.pending = r.from;
            r.count = 0;
        }
        gridCount = 0;
        running = false;
        resetState();
    }

    [[nodiscard]] float latencySamples() const noexcept
    {
        return 0.0f;
    }

    /// Every line silent for longer than any read reaches, and every filter
    /// and smear state exactly 0.
    [[nodiscard]] bool isAtRest() const noexcept
    {
        for (std::size_t c = 0; c < 2; ++c)
        {
            if (!lines[c].isSilent() || !cuts[c].isClear() || !smears[c].isClear())
            {
                return false;
            }
        }
        return true;
    }

    /// The samples line `c`'s read sits behind the next write (the time less
    /// the smear's compensation), and the compensation.
    [[nodiscard]] float readAt(std::size_t c) const noexcept
    {
        return reads[c].to;
    }
    [[nodiscard]] float compensationSamples(std::size_t c) const noexcept
    {
        return compensation[c];
    }
    [[nodiscard]] const CutCoefficients& cutCoefficients() const noexcept
    {
        return coefficients;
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
            const float k = settings.maxFeedback * feedback.next();
            const float p = pingPong.next();
            const float s = spread.next();
            const float w = width.next();
            const float lc = lowCut.next();
            const float hc = highCut.next();
            const float sm = smear.next();
            const float mix = dryWet.next();
            if (settings.coefficientUpdate == CoefficientUpdate::grid)
            {
                if (gridCount % gridSamples == 0)
                {
                    updateCoefficients(lc, hc, sm);
                }
                ++gridCount;
            }
            else if (lc > lastLowCut || lc < lastLowCut || hc > lastHighCut || hc < lastHighCut || sm > lastSmear ||
                     sm < lastSmear)
            {
                updateCoefficients(lc, hc, sm);
            }

            const float dryL = left[i];
            const float dryR = numChannels > 1 ? right[i] : dryL;

            // The echoes: in the loop, the line's read filtered and smeared,
            // fed back; on the wet, the loop reads the time itself and the
            // wet is filtered and smeared once.
            std::array<float, 2> echo{};
            std::array<float, 2> back{};
            for (std::size_t c = 0; c < 2; ++c)
            {
                const float raw = readLine(c);
                if (settings.place == Place::inLoop)
                {
                    echo[c] = shape(c, raw);
                    back[c] = echo[c];
                }
                else
                {
                    echo[c] = shape(c, raw);
                    back[c] = readLineAt(c, compensation[c]);
                }
            }
            advanceReads();

            const float in = settings.fadeWrites && crossfading ? gate : 1.0f;
            LinePair pp{};
            if (settings.pingPongInput == PingPongInput::spreadInput)
            {
                pp = spreadInputFor(dryL, dryR, s);
            }
            else
            {
                // Summed into A as spreadInput sums it at Spread 10.
                pp = {.a = spreadInputFor(dryL, dryR, 1.0f).a, .b = 0.0f};
            }
            const float inA = ((1.0f - p) * dryL) + (p * pp.a);
            const float inB = ((1.0f - p) * dryR) + (p * pp.b);
            const float fbA = ((1.0f - p) * back[0]) + (p * back[1]);
            const float fbB = ((1.0f - p) * back[1]) + (p * back[0]);
            lines[0].write((in * inA) + (k * fbA));
            lines[1].write((in * inB) + (k * fbB));

            float wetL = echo[0];
            float wetR = echo[1];
            if (settings.pingPongInput == PingPongInput::panOutput)
            {
                const float angle = 0.25f * std::numbers::pi_v<float> * (1.0f - s);
                const float near = std::cos(angle);
                const float far = std::sin(angle);
                wetL = ((1.0f - p) * echo[0]) + (p * ((near * echo[0]) + (far * echo[1])));
                wetR = ((1.0f - p) * echo[1]) + (p * ((far * echo[0]) + (near * echo[1])));
            }
            const float mid = 0.5f * (wetL + wetR);
            const float side = 0.5f * w * (wetL - wetR);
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
    [[nodiscard]] float clampTime(float seconds) const noexcept
    {
        return std::clamp(seconds, minDelaySeconds, settings.maxDelaySeconds);
    }

    /// Line c's read position for its time: in whole samples or exact, less
    /// the smear's compensation.
    [[nodiscard]] float readPosition(std::size_t c) const noexcept
    {
        const float r = rate > 0.0f ? rate : 48000.0f;
        const float exact = timeSeconds[c] * r;
        const float time = settings.timeRead == TimeRead::wholeSamples ? std::round(exact) : exact;
        // In the loop, the line is read early by the smear's delay; on the
        // wet, the loop reads the time and the wet is read early.
        return time - compensation[c];
    }

    [[nodiscard]] float readTap(std::size_t c, float at) const noexcept
    {
        if (settings.timeRead == TimeRead::wholeSamples)
        {
            return lines[c].tap(static_cast<std::size_t>(at));
        }
        return lines[c].read<dsp::effects::HermiteInterpolator>(at);
    }

    /// Line c's output this sample, before this sample's write.
    [[nodiscard]] float readLine(std::size_t c) const noexcept
    {
        const auto& r = reads[c];
        if (settings.timeChange == TimeChange::ramp)
        {
            if (r.glide.isSmoothing())
            {
                return lines[c].read<dsp::effects::HermiteInterpolator>(r.glide.currentValue());
            }
            return readTap(c, r.glide.currentValue());
        }
        const float to = readTap(c, r.to);
        if (r.count == 0)
        {
            return to;
        }
        const float t = 1.0f - (static_cast<float>(r.count) / static_cast<float>(crossfadeLength));
        return (t * to) + ((1.0f - t) * readTap(c, r.from));
    }

    /// On the wet: the loop's own read, `ahead` samples later than the wet's.
    [[nodiscard]] float readLineAt(std::size_t c, float ahead) const noexcept
    {
        const auto& r = reads[c];
        if (settings.timeChange == TimeChange::ramp)
        {
            if (r.glide.isSmoothing())
            {
                return lines[c].read<dsp::effects::HermiteInterpolator>(r.glide.currentValue() + ahead);
            }
            return readTap(c, r.glide.currentValue() + ahead);
        }
        const float to = readTap(c, r.to + ahead);
        if (r.count == 0)
        {
            return to;
        }
        const float t = 1.0f - (static_cast<float>(r.count) / static_cast<float>(crossfadeLength));
        return (t * to) + ((1.0f - t) * readTap(c, r.from + ahead));
    }

    void advanceReads() noexcept
    {
        for (auto& r : reads)
        {
            if (settings.timeChange == TimeChange::ramp)
            {
                static_cast<void>(r.glide.next());
                continue;
            }
            if (r.count > 0)
            {
                --r.count;
            }
            if (r.count == 0 && (r.pending > r.to || r.pending < r.to))
            {
                r.from = r.to;
                r.to = r.pending;
                r.count = crossfadeLength;
            }
        }
    }

    /// The smear, then High Cut and Low Cut.
    [[nodiscard]] float shape(std::size_t c, float x) noexcept
    {
        const float y = smears[c].process(x, settings.smearKind, diffusion, dispersion, settings.flushBelow);
        return cuts[c].process(y, coefficients, settings.filterSlope, settings.flushBelow);
    }

    void updateCoefficients(float lc, float hc, float sm) noexcept
    {
        lastLowCut = lc;
        lastHighCut = hc;
        lastSmear = sm;
        coefficients = cutCoefficientsFor(lc, hc, rate, settings.filterSlope);
        diffusion = settings.maxDiffusion * sm;
        dispersion = dispersionCoefficient(1.0f + (sm * settings.maxDispersionSeconds * rate));
    }

    void resetState() noexcept
    {
        for (std::size_t c = 0; c < 2; ++c)
        {
            lines[c].reset();
            cuts[c].clear();
            smears[c].clear();
        }
        if (rate > 0.0f)
        {
            updateCoefficients(lowCut.currentValue(), highCut.currentValue(), smear.currentValue());
        }
    }

    Settings settings;
    dsp::ProcessSpec hostSpec{};
    float rate = 0.0f;
    dsp::LinearSmoother feedback;
    dsp::LinearSmoother pingPong;
    dsp::LinearSmoother spread;
    dsp::LinearSmoother width;
    dsp::LinearSmoother lowCut;
    dsp::LinearSmoother highCut;
    dsp::LinearSmoother smear;
    dsp::LinearSmoother dryWet;
    dsp::LinearSmoother fade;
    std::array<float, 2> timeSeconds{};
    std::array<Read, 2> reads;
    std::size_t crossfadeLength = 1;
    std::array<dsp::effects::DelayLine, 2> lines;
    std::array<float, 2> compensation{};
    std::array<Cuts, 2> cuts;
    std::array<Smear, 2> smears;
    CutCoefficients coefficients{};
    float diffusion = 0.0f;
    float dispersion = 0.0f;
    std::size_t gridCount = 0;
    float lastLowCut = -1.0f;
    float lastHighCut = -1.0f;
    float lastSmear = -1.0f;
    bool isOn = true;
    bool running = false;
};

} // namespace anoesis::test::delay
