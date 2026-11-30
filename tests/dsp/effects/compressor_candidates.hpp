// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The compressor's stage-1 candidates (M1.7 task 7; docs/dsp/compressor.md),
// each as a setting of one stereo processor built on the library's
// LinearSmoother, DelayLine and Oversampler. Sylenth1's compressor is a
// "Stereo compressor with attack, release, threshold and ratio settings"
// (manual p. 6). Ratio: "a ratio of 4:1 means that the input level would
// have to increase by 4 dB to create a 1 dB increase in the output… When
// the ratio is set to 100:1, the compressor works like a limiter";
// Threshold: "the minimum amplitude level above which the compressor starts
// working… 0dB… -30dB"; Attack: "how fast the compressor responds… If set to
// a small value, the compressor will reduce the gain immediately after the
// threshold has been exceeded"; Release: "the compressor will take some time
// to increase the gain until it reaches its uncompressed value" (p. 28).
// The knobs arrive in their own units: Threshold in dB, Ratio as R (the
// knob's law is M1.9's; ratioFor() is the converter's fit), Attack and
// Release in seconds. The candidates:
//
// - **The detector:** the peak (|x| each sample), or the RMS (a 5 ms mean
//   square, a placeholder). A sine's RMS is 3 dB under its peak, so an RMS
//   detector lets a sine's peaks 3 dB past the limit at 100:1.
// - **The ballistics** (Giannoulis, Massberg and Reiss 2012):
//   - logBranching: the gain computer on the instantaneous level, its gain
//     reduction c (dB) smoothed by one pole, the attack's while c rises and
//     the release's while it falls: the times the knobs' in dB, whatever the
//     level or ratio;
//   - logDecoupled: the release's pole first, held up by c (a peak hold that
//     decays), then the attack's pole: smooth corners, the release slower;
//   - linearLevel: a branching one-pole follower on |x| (or the RMS) in the
//     linear domain, then the gain computer, nothing after it: the times
//     depend on how far over the threshold the level goes.
// - **The knee:** hard (the curve bends at Threshold), or soft (6 dB wide,
//   a placeholder; Sylenth1 has no knee knob).
// - **Stereo:** one detector on max(|L|, |R|) (linked, the image kept); on
//   the channels' power average; or each channel its own (unlinked).
// - **What a time means:** the one-pole's time constant (63%), or the time
//   to 90% (tau = t / ln 10).
// - **Make-up:** none (the compressor only turns down), or automatic (the
//   gain reduction of a 0 dBFS level added back: (1 - 1/R) x -Threshold).
// - **Lookahead:** none, or 1 ms (the audio delayed, the detector not: a
//   latency of 48 samples at 48 kHz).
// - **Oversampling:** 1x, or 2x through the library's Oversampler (the gain
//   changes fast enough at 0.1 ms to make sidebands).
// - **Ramps:** Threshold and Ratio (as the slope 1 - 1/R) 50 ms linear at
//   host samples (decided), or 10 ms, or steps. Attack and Release take
//   effect at once (a time changes no level).
// - **The switch:** a 10 ms crossfade (the detector starting empty), or skip.
// - **Denormals:** each state flushed to 0 below a threshold: the gain
//   reduction below 2^-22 dB (below which the gain already rounds to 1, so
//   the flush changes nothing),
//   the levels below 2^-30 and the mean square below 2^-60; or all below
//   FLT_MIN; or never.
//
// Laws and placeholders are working hypotheses (the demo measures them in
// M1.13). Nothing allocates after prepare().

#pragma once

#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/effects/delay_line.hpp>
#include <anoesis/dsp/resampling/oversampler.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <vector>

namespace anoesis::test::compressor
{

namespace dsp = anoesis::dsp;

// --- The settings ------------------------------------------------------------------------------

enum class Detector : std::uint8_t
{
    peak, ///< |x| each sample
    rms,  ///< a mean square over rmsSeconds
};

enum class Ballistics : std::uint8_t
{
    logBranching, ///< the gain reduction smoothed in dB, attack while it rises, release while it falls
    logDecoupled, ///< the release's pole held up by the target, then the attack's pole
    linearLevel,  ///< a branching follower on the linear level, then the gain computer
};

enum class Knee : std::uint8_t
{
    hard, ///< the curve bends at Threshold
    soft, ///< a quadratic knee kneeDb wide, centred on Threshold
};

enum class StereoLink : std::uint8_t
{
    maxLinked,   ///< one detector on max(|L|, |R|)
    powerLinked, ///< one detector on sqrt((L^2 + R^2) / 2)
    unlinked,    ///< each channel its own detector and gain
};

enum class TimeMeaning : std::uint8_t
{
    timeConstant,  ///< the knob's time is the one-pole's tau (63% of a step)
    ninetyPercent, ///< the knob's time is the time to 90% (tau = t / ln 10)
};

enum class MakeUp : std::uint8_t
{
    none,      ///< the compressor only turns down
    automatic, ///< (1 - 1/R) x -Threshold dB added back: a 0 dBFS level kept at 0 dBFS
};

enum class Switching : std::uint8_t
{
    crossfade, ///< a 10 ms linear crossfade between the input and the effect
    skip,      ///< off: the input; on: a fresh processor from its sample
};

enum class Flush : std::uint8_t
{
    gainUlp, ///< gain reduction below 2^-22 dB, levels below 2^-30, mean squares below 2^-60
    fltMin,  ///< every state below FLT_MIN
    never,   ///< nothing flushed
};

struct Settings
{
    Detector detector = Detector::peak;
    Ballistics ballistics = Ballistics::logBranching;
    Knee knee = Knee::hard;
    float kneeDb = 6.0f; ///< Knee::soft's width (a placeholder)
    StereoLink link = StereoLink::maxLinked;
    TimeMeaning timeMeaning = TimeMeaning::timeConstant;
    MakeUp makeUp = MakeUp::none;
    float lookaheadSeconds = 0.0f; ///< the audio's delay against the detector (0 or 1 ms)
    dsp::OversamplingFactor oversampling = dsp::OversamplingFactor::none;
    float rampSeconds = 0.05f; ///< Threshold and Ratio (the decision: 50 ms); 0 steps
    Switching switching = Switching::crossfade;
    Flush flush = Flush::gainUlp;
    float rmsSeconds = 0.005f; ///< Detector::rms's mean square (a placeholder)
};

// --- The laws ----------------------------------------------------------------------------------

inline constexpr float minThresholdDb = -30.0f;
inline constexpr float maxThresholdDb = 0.0f;
inline constexpr float minRatio = 1.0f;
inline constexpr float maxRatio = 100.0f;
inline constexpr float minAttackSeconds = 0.0001f; ///< the template's 0.1 ms
inline constexpr float maxAttackSeconds = 0.3f;    ///< 300 ms
inline constexpr float minReleaseSeconds = 0.001f; ///< 1 ms
inline constexpr float maxReleaseSeconds = 0.5f;   ///< 500 ms
inline constexpr float fadeSeconds = 0.01f;
/// The ratio's law's constant: 1/R = 1 - 0.99 v, so v = 1 is 100:1.
inline constexpr float ratioSlopeAtTop = 0.99f;
/// 20 / ln 10 and its inverse: dB from a natural log, a gain from dB.
inline constexpr float dbPerNeper = 20.0f / std::numbers::ln10_v<float>;
inline constexpr float log2TenOver20 = std::numbers::ln10_v<float> / (20.0f * std::numbers::ln2_v<float>);

/// Threshold at the knob `v` (0-1): -30 to 0 dB, linear in dB (the template).
[[nodiscard]] inline float thresholdDbFor(float v) noexcept
{
    return minThresholdDb + ((maxThresholdDb - minThresholdDb) * v);
}

/// Ratio at the knob `v` (0-1): 1 / (1 - 0.99 v), 1:1 to 100:1. The
/// converter's 189-entry table, fitted: within 0.8% of every entry. The
/// gain reduction per dB over the threshold, 1 - 1/R = 0.99 v, is linear in
/// the knob.
[[nodiscard]] inline float ratioFor(float v) noexcept
{
    return 1.0f / (1.0f - (ratioSlopeAtTop * v));
}

/// The alternative: 100^v, the ratio exponential in the knob.
[[nodiscard]] inline float exponentialRatioFor(float v) noexcept
{
    return std::pow(maxRatio, v);
}

/// Attack at the knob `v`: 0.1-300 ms, exponential (the knob's alternative
/// is linear in ms, the converter's generic reading).
[[nodiscard]] inline float attackSecondsFor(float v) noexcept
{
    return minAttackSeconds * std::pow(maxAttackSeconds / minAttackSeconds, v);
}

/// Release at the knob `v`: 1-500 ms, exponential.
[[nodiscard]] inline float releaseSecondsFor(float v) noexcept
{
    return minReleaseSeconds * std::pow(maxReleaseSeconds / minReleaseSeconds, v);
}

/// The slope a ratio sets: the gain reduction per dB over the threshold.
[[nodiscard]] inline float slopeFor(float ratio) noexcept
{
    return 1.0f - (1.0f / std::clamp(ratio, minRatio, maxRatio));
}

/// The gain computer: the gain reduction in dB (>= 0) for a level `levelDb`,
/// a threshold `thresholdDb`, a slope (1 - 1/R) and a knee.
[[nodiscard]] inline float gainReductionDb(float levelDb, float thresholdDb, float slope, Knee knee,
                                           float kneeDb) noexcept
{
    const float over = levelDb - thresholdDb;
    if (knee == Knee::hard || kneeDb <= 0.0f)
    {
        return over > 0.0f ? slope * over : 0.0f;
    }
    if (2.0f * over < -kneeDb)
    {
        return 0.0f;
    }
    if (2.0f * over > kneeDb)
    {
        return slope * over;
    }
    const float into = over + (0.5f * kneeDb);
    return slope * (into * into) / (2.0f * kneeDb);
}

/// The level below which the gain computer gives no reduction: the
/// threshold, or the knee's lower edge (linear amplitude).
[[nodiscard]] inline float quietBelow(float thresholdDb, Knee knee, float kneeDb) noexcept
{
    const float edge = knee == Knee::soft ? thresholdDb - (0.5f * kneeDb) : thresholdDb;
    return std::exp2(edge * log2TenOver20);
}

/// A one-pole's coefficient for a knob's time in seconds at `rate`.
[[nodiscard]] inline float poleFor(float seconds, float rate, TimeMeaning meaning) noexcept
{
    const float tau = meaning == TimeMeaning::ninetyPercent ? seconds / std::numbers::ln10_v<float> : seconds;
    return std::exp(-1.0f / (tau * rate));
}

// --- The parts ---------------------------------------------------------------------------------

[[nodiscard]] inline float flushed(float x, float below) noexcept
{
    return std::fabs(x) < below ? 0.0f : x;
}

/// The thresholds each state is flushed below.
struct FlushLevels
{
    float gainReduction = 0.0f; ///< dB
    float level = 0.0f;         ///< amplitude
    float meanSquare = 0.0f;    ///< power
};

[[nodiscard]] inline FlushLevels flushLevelsFor(Flush f) noexcept
{
    switch (f)
    {
    case Flush::gainUlp:
        return {.gainReduction = 0x1p-22f, .level = 0x1p-30f, .meanSquare = 0x1p-60f};
    case Flush::fltMin:
    {
        constexpr float m = std::numeric_limits<float>::min();
        return {.gainReduction = m, .level = m, .meanSquare = m};
    }
    case Flush::never:
        return {};
    }
    return {};
}

/// The coefficients at the inner rate.
struct Poles
{
    float attack = 0.0f;
    float release = 0.0f;
    float rms = 0.0f;
};

/// One detector: its mean square, its linear level, its gain reduction.
struct DetectorState
{
    float meanSquare = 0.0f;
    float level = 0.0f;     ///< Ballistics::linearLevel's follower
    float held = 0.0f;      ///< Ballistics::logDecoupled's release stage, dB
    float reduction = 0.0f; ///< the smoothed gain reduction, dB (>= 0)

    /// Advances on the detector's input `d` (>= 0) and returns the gain
    /// reduction in dB.
    [[nodiscard]] float step(float d, float thresholdDb, float slope, float quiet, const Settings& s, const Poles& p,
                             const FlushLevels& f) noexcept
    {
        // The level, linear: the peak, or the root of the mean square.
        float linear = d;
        if (s.detector == Detector::rms)
        {
            meanSquare = flushed((p.rms * meanSquare) + ((1.0f - p.rms) * (d * d)), f.meanSquare);
            linear = std::sqrt(meanSquare);
        }
        if (s.ballistics == Ballistics::linearLevel)
        {
            const float a = linear > level ? p.attack : p.release;
            level = flushed((a * level) + ((1.0f - a) * linear), f.level);
            reduction = level > quiet
                            ? gainReductionDb(dbPerNeper * std::log(level), thresholdDb, slope, s.knee, s.kneeDb)
                            : 0.0f;
            return reduction;
        }
        const float c = linear > quiet
                            ? gainReductionDb(dbPerNeper * std::log(linear), thresholdDb, slope, s.knee, s.kneeDb)
                            : 0.0f;
        if (s.ballistics == Ballistics::logBranching)
        {
            const float a = c > reduction ? p.attack : p.release;
            reduction = flushed((a * reduction) + ((1.0f - a) * c), f.gainReduction);
            return reduction;
        }
        held = flushed(std::max(c, (p.release * held) + ((1.0f - p.release) * c)), f.gainReduction);
        reduction = flushed((p.attack * reduction) + ((1.0f - p.attack) * held), f.gainReduction);
        return reduction;
    }

    [[nodiscard]] bool isClear() const noexcept
    {
        const auto zero = [](float v)
        {
            return v <= 0.0f && v >= 0.0f;
        };
        return zero(meanSquare) && zero(level) && zero(held) && zero(reduction);
    }
};

/// A gain from a reduction and a make-up, both dB: exactly 1 when both are 0.
[[nodiscard]] inline float gainFor(float reductionDb, float makeUpDb) noexcept
{
    const float db = makeUpDb - reductionDb;
    if (db <= 0.0f && db >= 0.0f)
    {
        return 1.0f;
    }
    return std::exp2(db * log2TenOver20);
}

// --- The processor -----------------------------------------------------------------------------

class Compressor
{
public:
    explicit Compressor(const Settings& s = {}) noexcept : settings(s)
    {
        fade.setCurrentAndTarget(1.0f);
        threshold.setCurrentAndTarget(-20.0f);
        slope.setCurrentAndTarget(slopeFor(4.0f));
    }

    /// Threshold in dB, clamped to -30..0.
    void setThresholdDb(float db) noexcept
    {
        threshold.setTarget(std::clamp(db, minThresholdDb, maxThresholdDb));
    }
    void setThresholdDbImmediately(float db) noexcept
    {
        threshold.setCurrentAndTarget(std::clamp(db, minThresholdDb, maxThresholdDb));
    }
    /// Ratio as R, clamped to 1..100 (ramped as the slope 1 - 1/R).
    void setRatio(float ratio) noexcept
    {
        slope.setTarget(slopeFor(ratio));
    }
    void setRatioImmediately(float ratio) noexcept
    {
        slope.setCurrentAndTarget(slopeFor(ratio));
    }
    /// Attack and Release in seconds, clamped to their ranges; at once.
    void setAttackSeconds(float seconds) noexcept
    {
        attackSeconds = std::clamp(seconds, minAttackSeconds, maxAttackSeconds);
        updatePoles();
    }
    void setReleaseSeconds(float seconds) noexcept
    {
        releaseSeconds = std::clamp(seconds, minReleaseSeconds, maxReleaseSeconds);
        updatePoles();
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
        oversampler.setFactor(settings.oversampling);
        oversampler.prepare({.sampleRate = spec.sampleRate, .maxBlockSize = spec.maxBlockSize, .numChannels = 2});
        innerRate = spec.sampleRate * static_cast<float>(oversampler.ratio());
        for (auto* s : {&threshold, &slope})
        {
            s->setRampTime(settings.rampSeconds);
            s->prepare(spec);
        }
        fade.setRampTime(fadeSeconds);
        fade.prepare(spec);
        lookahead = static_cast<std::size_t>(std::lround(settings.lookaheadSeconds * innerRate));
        for (auto& line : lines)
        {
            line.setFlushThreshold(0.0f);
            line.prepare(std::max<std::size_t>(1, lookahead));
        }
        frames.assign(std::max<std::size_t>(1, spec.maxBlockSize), Frame{});
        dry.assign(2 * std::max<std::size_t>(1, spec.maxBlockSize), 0.0f);
        chunkOffset = frames.size();
        flush = flushLevelsFor(settings.flush);
        updatePoles();
        reset();
    }

    void reset() noexcept
    {
        threshold.reset();
        slope.reset();
        fade.reset();
        running = false;
        resetState();
    }

    /// The lookahead and the oversampler's round trip, in host samples.
    [[nodiscard]] float latencySamples() const noexcept
    {
        const float ahead = static_cast<float>(lookahead) / static_cast<float>(oversampler.ratio());
        return ahead + (settings.oversampling == dsp::OversamplingFactor::none ? 0.0f : oversampler.latencySamples());
    }

    /// Every detector state 0, the lookahead lines and the oversampler silent.
    [[nodiscard]] bool isAtRest() const noexcept
    {
        return std::ranges::all_of(detectors, [](const DetectorState& d) { return d.isClear(); }) &&
               std::ranges::all_of(lines, [](const dsp::effects::DelayLine& l) { return l.isSilent(); }) &&
               (settings.oversampling == dsp::OversamplingFactor::none || oversampler.isAtRest());
    }

    /// Channel c's smoothed gain reduction, dB (for measurement).
    [[nodiscard]] float gainReductionDbNow(std::size_t c) const noexcept
    {
        return detectors[settings.link == StereoLink::unlinked ? c : 0].reduction;
    }
    [[nodiscard]] const DetectorState& detectorState(std::size_t c) const noexcept
    {
        return detectors[c];
    }

    void process(const dsp::AudioBlock& block) noexcept
    {
        const auto n = block.numSamples();
        const auto numChannels = std::min<std::size_t>({block.numChannels(), hostSpec.numChannels, 2});
        if (n == 0 || numChannels == 0)
        {
            return;
        }
        const auto chunk = std::max<std::size_t>(1, hostSpec.maxBlockSize);
        for (std::size_t from = 0; from < n; from += chunk)
        {
            if (!processChunk(block.subBlock(from, std::min(chunk, n - from)), numChannels))
            {
                return;
            }
        }
    }

private:
    struct Frame
    {
        float gate = 1.0f;
        float thresholdDb = 0.0f;
        float slope = 0.0f;
        float quiet = 1.0f;
    };

    /// Returns false when the fade-out ended in it (the rest is the input).
    bool processChunk(const dsp::AudioBlock& block, std::size_t numChannels) noexcept
    {
        const auto n = block.numSamples();
        if (!running)
        {
            if (!isOn)
            {
                return false;
            }
            resetState();
            running = true;
        }
        const bool crossfading = settings.switching == Switching::crossfade;
        // The knobs per host sample, up to the fade-out's last sample above 0.
        std::size_t m = 0;
        for (; m < n; ++m)
        {
            const float gate = crossfading ? fade.next() : 1.0f;
            if (crossfading && !isOn && !(gate > 0.0f))
            {
                running = false;
                break;
            }
            const float t = threshold.next();
            const float s = slope.next();
            if (t > lastThreshold || t < lastThreshold)
            {
                lastThreshold = t;
                lastQuiet = quietBelow(t, settings.knee, settings.kneeDb);
            }
            frames[m] = {.gate = gate, .thresholdDb = t, .slope = s, .quiet = lastQuiet};
        }
        if (m == 0)
        {
            return running;
        }
        const auto left = block.channel(0);
        const auto right = block.channel(numChannels > 1 ? 1 : 0);
        for (std::size_t i = 0; i < m; ++i)
        {
            dry[i] = left[i];
            dry[chunkOffset + i] = numChannels > 1 ? right[i] : left[i];
        }
        const auto active = block.subBlock(0, m);
        if (settings.oversampling == dsp::OversamplingFactor::none)
        {
            for (std::size_t i = 0; i < m; ++i)
            {
                auto y = compress(dry[i], dry[chunkOffset + i], frames[i]);
                left[i] = y[0];
                if (numChannels > 1)
                {
                    right[i] = y[1];
                }
            }
        }
        else
        {
            const auto inner = oversampler.upsample(active);
            const auto ratio = oversampler.ratio();
            const auto innerLeft = inner.channel(0);
            const auto innerRight = inner.channel(inner.numChannels() > 1 ? 1 : 0);
            for (std::size_t j = 0; j < m * ratio; ++j)
            {
                const float xr = inner.numChannels() > 1 ? innerRight[j] : innerLeft[j];
                auto y = compress(innerLeft[j], xr, frames[j / ratio]);
                innerLeft[j] = y[0];
                if (inner.numChannels() > 1)
                {
                    innerRight[j] = y[1];
                }
            }
            oversampler.downsample(active);
        }
        if (crossfading)
        {
            for (std::size_t i = 0; i < m; ++i)
            {
                const float gate = frames[i].gate;
                left[i] = ((1.0f - gate) * dry[i]) + (gate * left[i]);
                if (numChannels > 1)
                {
                    right[i] = ((1.0f - gate) * dry[chunkOffset + i]) + (gate * right[i]);
                }
            }
        }
        // Faded out at m < n: the rest of the block is the input.
        return m == n;
    }

    /// One sample of both channels.
    [[nodiscard]] std::array<float, 2> compress(float xl, float xr, const Frame& f) noexcept
    {
        std::array<float, 2> x{xl, xr};
        std::array<float, 2> delayed = x;
        if (lookahead > 0)
        {
            for (std::size_t c = 0; c < 2; ++c)
            {
                delayed[c] = lines[c].tap(lookahead);
                lines[c].write(x[c]);
            }
        }
        const float makeUp = settings.makeUp == MakeUp::automatic ? -f.thresholdDb * f.slope : 0.0f;
        if (settings.link == StereoLink::unlinked)
        {
            std::array<float, 2> y{};
            for (std::size_t c = 0; c < 2; ++c)
            {
                const float r =
                    detectors[c].step(std::fabs(x[c]), f.thresholdDb, f.slope, f.quiet, settings, poles, flush);
                y[c] = gainFor(r, makeUp) * delayed[c];
            }
            return y;
        }
        const float d = settings.link == StereoLink::maxLinked ? std::max(std::fabs(x[0]), std::fabs(x[1]))
                                                               : std::sqrt(0.5f * ((x[0] * x[0]) + (x[1] * x[1])));
        const float g = gainFor(detectors[0].step(d, f.thresholdDb, f.slope, f.quiet, settings, poles, flush), makeUp);
        return {g * delayed[0], g * delayed[1]};
    }

    void updatePoles() noexcept
    {
        const float r = innerRate > 0.0f ? innerRate : 48000.0f;
        poles = {
            .attack = poleFor(attackSeconds, r, settings.timeMeaning),
            .release = poleFor(releaseSeconds, r, settings.timeMeaning),
            .rms = std::exp(-1.0f / (settings.rmsSeconds * r)),
        };
    }

    void resetState() noexcept
    {
        detectors = {};
        for (auto& line : lines)
        {
            line.reset();
        }
        oversampler.reset();
    }

    Settings settings;
    dsp::ProcessSpec hostSpec{};
    float innerRate = 0.0f;
    dsp::LinearSmoother threshold;
    dsp::LinearSmoother slope;
    dsp::LinearSmoother fade;
    float attackSeconds = 0.01f;
    float releaseSeconds = 0.1f;
    Poles poles{};
    FlushLevels flush{};
    std::array<DetectorState, 2> detectors{};
    std::array<dsp::effects::DelayLine, 2> lines;
    std::size_t lookahead = 0;
    dsp::Oversampler oversampler;
    std::vector<Frame> frames;
    std::vector<float> dry;
    std::size_t chunkOffset = 0;
    float lastThreshold = std::numeric_limits<float>::max(); ///< no threshold yet
    float lastQuiet = 1.0f;
    bool isOn = true;
    bool running = false;
};

} // namespace anoesis::test::compressor
