// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The distortion's stage-1 candidates (M1.7 task 1; docs/dsp/distortion.md),
// each as a setting of one stereo processor built on the library's
// Oversampler and LinearSmoother. The five types are Sylenth1's menu, in its
// order (manual p. 22; a third-party preset template's host values k/4):
// Overdrive, Foldback, Clip, Decimate, Bitcrush. The candidates:
//
// - **Overdrive's shape:** tanh, the filter's cubic (Warm Drive off), or an
//   asymmetric tanh (a bias, then a 10 Hz DC blocker: even harmonics).
// - **Foldback's shape:** a triangle fold (reflecting at +-1) or a sine fold
//   (its fundamental, smooth).
// - **Clip:** hard at +-1.
// - **Amount's drive law** for the three shapers: 0 to +36 dB linear in dB,
//   or 1 to 63.1 linear in gain. **Make-up** after the shape: none, 1/g or
//   1/sqrt(g).
// - **Decimate:** a sample-and-hold whose hold is (2^(0.8 A) - 1) / 48 kHz,
//   counted in seconds (the same at every host rate, fractional holds; a
//   32.32 fixed-point phase in oversampled samples) or as round(2^(0.8 A))
//   whole host samples.
// - **Bitcrush:** 16 - 1.5 A bits, continuous or rounded to whole bits; a
//   mid-tread (round), floor (truncate) or mid-rise quantiser.
// - **Where the crushers run:** inside the oversampler, like the shapers, or
//   at the host rate (no oversampling for those two types).
// - **Dry/Wet:** mixed inside the oversampled domain, or after it at the
//   host rate (the dry as it came, or delayed by the round trip's latency
//   rounded to whole samples); linear or equal-power.
// - **The on/off switch:** skip (off is the input, on starts fresh at its
//   sample) or a 10 ms crossfade between the input and the effect.
// - **Ramps:** Amount and Dry/Wet as 10 ms linear ramps at the host rate (each
//   host sample's value held over its oversampled samples), or steps.
//
// Laws are working hypotheses (the demo measures them in M1.13). Nothing
// allocates after prepare(). A type that changes between a shaper and a
// crusher under CrushRate::host needs a prepare() (its oversampling factor
// changes).

#pragma once

#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/denormals.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/math/fast_math.hpp>
#include <anoesis/dsp/resampling/oversampler.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

namespace anoesis::test::distortion
{

namespace dsp = anoesis::dsp;

// --- The settings ------------------------------------------------------------------------------

/// The Type menu, in Sylenth1's order (host value k/4).
enum class Type : std::uint8_t
{
    overdrive,
    foldback,
    clip,
    decimate,
    bitcrush,
};
inline constexpr std::array allTypes{Type::overdrive, Type::foldback, Type::clip, Type::decimate, Type::bitcrush};
inline constexpr std::array<const char*, 5> typeNames{"Overdrive", "Foldback", "Clip", "Decimate", "Bitcrush"};

[[nodiscard]] constexpr bool isCrusher(Type t) noexcept
{
    return t == Type::decimate || t == Type::bitcrush;
}

enum class OverdriveShape : std::uint8_t
{
    tanh,       ///< tanh(v): odd harmonics, soft knee
    cubic,      ///< v - 4/27 v^3 to |v| = 1.5, then +-1 (the filter's Warm Drive off)
    asymmetric, ///< tanh(v + b) - tanh(b), DC-blocked: odd and even harmonics
};

enum class FoldShape : std::uint8_t
{
    triangle, ///< reflects at +-1: a corner at every fold
    sine,     ///< sin(pi/2 v): the triangle's fundamental, smooth
};

enum class DriveLaw : std::uint8_t
{
    decibels, ///< 0 to maxDriveDb, linear in dB
    linear,   ///< 1 to 10^(maxDriveDb/20), linear in gain
};

enum class MakeUp : std::uint8_t
{
    none,       ///< the shape's output as it is (peaks stay within +-1)
    inverse,    ///< divided by the drive: unity small-signal gain
    squareRoot, ///< divided by sqrt(drive): between the two
};

enum class Quantiser : std::uint8_t
{
    midTread, ///< round(x L) / L: a zero level, no DC on a symmetric signal
    floor,    ///< floor(x L) / L: truncation, half a step of DC
    midRise,  ///< (floor(x L) + 1/2) / L: no zero level, silence becomes DC
};

enum class BitsLaw : std::uint8_t
{
    continuous, ///< 16 - 1.5 A bits, fractional levels
    integer,    ///< rounded to whole bits: 15 steps across the knob
};

enum class HoldClock : std::uint8_t
{
    absoluteHz,  ///< the hold in seconds, fractional holds: the same at every host rate
    hostSamples, ///< whole host samples, round(2^(0.8 A))
};

enum class CrushRate : std::uint8_t
{
    inside, ///< Decimate and Bitcrush at the oversampled rate
    host,   ///< at the host rate, not oversampled
};

enum class MixPlace : std::uint8_t
{
    oversampled,   ///< dry and wet mixed inside: both through the same round trip
    hostUnaligned, ///< after downsampling, the dry as it came
    hostDelayed,   ///< after downsampling, the dry delayed by round(latency)
};

enum class MixLaw : std::uint8_t
{
    linear,     ///< (1 - w) dry + w wet
    equalPower, ///< cos(w pi/2) dry + sin(w pi/2) wet
};

enum class Switching : std::uint8_t
{
    skip,      ///< off: the input; on: a fresh processor from its sample
    crossfade, ///< a 10 ms linear crossfade between the input and the effect
};

struct Settings
{
    dsp::OversamplingFactor factor = dsp::OversamplingFactor::four;
    OverdriveShape overdrive = OverdriveShape::tanh;
    FoldShape fold = FoldShape::triangle;
    DriveLaw driveLaw = DriveLaw::decibels;
    MakeUp makeUp = MakeUp::none;
    Quantiser quantiser = Quantiser::midTread;
    BitsLaw bitsLaw = BitsLaw::continuous;
    HoldClock holdClock = HoldClock::absoluteHz;
    CrushRate crushRate = CrushRate::inside;
    MixPlace mixPlace = MixPlace::oversampled;
    MixLaw mixLaw = MixLaw::linear;
    Switching switching = Switching::crossfade;
    float rampSeconds = 0.01f; ///< Amount's and Dry/Wet's ramps; 0 steps
};

// --- The shapes and laws -----------------------------------------------------------------------

inline constexpr double maxDriveDb = 36.0;
inline constexpr float asymmetricBias = 0.3f;
inline constexpr float fadeSeconds = 0.01f;
inline constexpr float dcBlockerHz = 10.0f;

[[nodiscard]] inline float shapeOverdrive(OverdriveShape shape, float v) noexcept
{
    switch (shape)
    {
    case OverdriveShape::tanh:
        return dsp::fastTanh(v);
    case OverdriveShape::cubic:
    {
        if (v >= 1.5f)
        {
            return 1.0f;
        }
        if (v <= -1.5f)
        {
            return -1.0f;
        }
        return v - ((4.0f / 27.0f) * v * v * v);
    }
    case OverdriveShape::asymmetric:
        return dsp::fastTanh(v + asymmetricBias) - dsp::fastTanh(asymmetricBias);
    }
    return v;
}

[[nodiscard]] inline float shapeFold(FoldShape shape, float v) noexcept
{
    if (shape == FoldShape::sine)
    {
        return std::sin(0.5f * std::numbers::pi_v<float> * v);
    }
    float t = (v + 1.0f) * 0.25f;
    t -= std::floor(t);
    return 1.0f - std::fabs((4.0f * t) - 2.0f);
}

[[nodiscard]] inline float shapeClip(float v) noexcept
{
    return std::clamp(v, -1.0f, 1.0f);
}

[[nodiscard]] inline float quantise(Quantiser q, float x, float levels) noexcept
{
    switch (q)
    {
    case Quantiser::midTread:
        return std::round(x * levels) / levels;
    case Quantiser::floor:
        return std::floor(x * levels) / levels;
    case Quantiser::midRise:
        return (std::floor(x * levels) + 0.5f) / levels;
    }
    return x;
}

/// The shapers' drive at Amount `a` (0-10).
[[nodiscard]] inline float driveGain(DriveLaw law, float a) noexcept
{
    if (law == DriveLaw::decibels)
    {
        constexpr auto octavesPerUnit = static_cast<float>(maxDriveDb / (10.0 * 20.0 * 0.30102999566398120));
        return dsp::fastExp2(a * octavesPerUnit);
    }
    static const auto top = static_cast<float>(std::pow(10.0, maxDriveDb / 20.0));
    return 1.0f + (a * (top - 1.0f) / 10.0f);
}

[[nodiscard]] inline float makeUpGain(MakeUp m, float drive) noexcept
{
    switch (m)
    {
    case MakeUp::none:
        return 1.0f;
    case MakeUp::inverse:
        return 1.0f / drive;
    case MakeUp::squareRoot:
        return 1.0f / std::sqrt(drive);
    }
    return 1.0f;
}

/// Bitcrush's bits at Amount `a`: 16 at 0, 1 at 10.
[[nodiscard]] inline float crushBits(BitsLaw law, float a) noexcept
{
    const float bits = std::max(1.0f, 16.0f - (1.5f * a));
    return law == BitsLaw::integer ? std::round(bits) : bits;
}

/// Decimate's hold at Amount `a`, in seconds: 0 at 0 (every sample passes),
/// 255 / 48 kHz at 10 (188 Hz).
[[nodiscard]] inline float holdSeconds(float a) noexcept
{
    return (dsp::fastExp2(0.8f * a) - 1.0f) / 48000.0f;
}

/// Decimate's hold in whole host samples: 1 at 0, 256 at 10.
[[nodiscard]] inline std::size_t holdHostSamples(float a) noexcept
{
    return static_cast<std::size_t>(std::lround(dsp::fastExp2(0.8f * a)));
}

// --- The processor -----------------------------------------------------------------------------

class Distortion
{
public:
    explicit Distortion(const Settings& s = {}) noexcept : settings(s), oversampler(s.factor)
    {
        fade.setCurrentAndTarget(1.0f);
    }

    void setType(Type t) noexcept
    {
        type = t;
    }

    void setAmount(float a) noexcept
    {
        amount.setTarget(std::clamp(a, 0.0f, 10.0f));
    }
    void setAmountImmediately(float a) noexcept
    {
        amount.setCurrentAndTarget(std::clamp(a, 0.0f, 10.0f));
    }
    /// Dry/Wet as a fraction, 0 (dry) to 1 (wet).
    void setDryWet(float w) noexcept
    {
        dryWet.setTarget(std::clamp(w, 0.0f, 1.0f));
    }
    void setDryWetImmediately(float w) noexcept
    {
        dryWet.setCurrentAndTarget(std::clamp(w, 0.0f, 1.0f));
    }

    /// The on/off switch, at the start of the next process() (the caller
    /// splits its block at the switch's sample).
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
        const auto factor =
            isCrusher(type) && settings.crushRate == CrushRate::host ? dsp::OversamplingFactor::none : settings.factor;
        oversampler.setFactor(factor);
        oversampler.prepare(spec);
        innerRate = oversampler.oversampledSpec().sampleRate;

        for (auto* s : {&amount, &dryWet})
        {
            s->setRampTime(settings.rampSeconds);
            s->prepare(spec);
        }
        fade.setRampTime(fadeSeconds);
        fade.prepare(spec);

        delaySamples = settings.mixPlace == MixPlace::hostDelayed
                           ? static_cast<std::size_t>(std::lround(oversampler.latencySamples()))
                           : 0;
        dry.assign(spec.numChannels * spec.maxBlockSize, 0.0f);
        amounts.assign(spec.maxBlockSize, 0.0f);
        wets.assign(spec.maxBlockSize, 0.0f);
        gates.assign(spec.maxBlockSize, 0.0f);
        ring.assign(spec.numChannels * std::max<std::size_t>(delaySamples, 1), 0.0f);
        channels.assign(spec.numChannels, ChannelState{});
        reset();
    }

    void reset() noexcept
    {
        amount.reset();
        dryWet.reset();
        fade.reset();
        running = false;
        resetState();
    }

    [[nodiscard]] float latencySamples() const noexcept
    {
        return oversampler.latencySamples();
    }
    [[nodiscard]] std::size_t dryDelaySamples() const noexcept
    {
        return delaySamples;
    }
    [[nodiscard]] std::size_t ratio() const noexcept
    {
        return oversampler.ratio();
    }

    void process(const dsp::AudioBlock& block) noexcept
    {
        const auto n = std::min(block.numSamples(), hostSpec.maxBlockSize);
        const auto numChannels = std::min(block.numChannels(), channels.size());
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

        // Once a fade-out has ended the output is the input, and the knobs'
        // ramps stop there (the chorus's stage 2 found them running on to
        // the end of the host's block).
        bool stopped = false;
        for (std::size_t i = 0; i < n; ++i)
        {
            gates[i] = settings.switching == Switching::crossfade ? fade.next() : 1.0f;
            stopped = stopped || (settings.switching == Switching::crossfade && !isOn && !(gates[i] > 0.0f));
            amounts[i] = stopped ? amount.currentValue() : amount.next();
            wets[i] = stopped ? dryWet.currentValue() : dryWet.next();
        }
        for (std::size_t c = 0; c < numChannels; ++c)
        {
            std::ranges::copy(block.channel(c).first(n),
                              dry.begin() + static_cast<std::ptrdiff_t>(c * hostSpec.maxBlockSize));
        }

        const auto view = block.subBlock(0, n);
        const auto inner = oversampler.upsample(view);
        processInner(inner, n, numChannels);
        oversampler.downsample(view);

        if (settings.mixPlace != MixPlace::oversampled)
        {
            mixAtHostRate(view, n, numChannels);
        }
        if (settings.switching == Switching::crossfade)
        {
            for (std::size_t c = 0; c < numChannels; ++c)
            {
                const auto out = view.channel(c);
                const float* d = dryChannel(c);
                for (std::size_t i = 0; i < n; ++i)
                {
                    out[i] = ((1.0f - gates[i]) * d[i]) + (gates[i] * out[i]);
                }
            }
            if (!isOn && !fade.isSmoothing())
            {
                running = false; // faded out: stops, and starts fresh when switched on
            }
        }
    }

private:
    struct ChannelState
    {
        float held = 0.0f;
        float dcIn = 0.0f;
        float dcOut = 0.0f;
    };

    struct Mix
    {
        float dryGain = 1.0f;
        float wetGain = 0.0f;
    };

    [[nodiscard]] Mix mixGains(float w) const noexcept
    {
        if (settings.mixLaw == MixLaw::linear)
        {
            return {.dryGain = 1.0f - w, .wetGain = w};
        }
        if (w >= 1.0f)
        {
            return {.dryGain = 0.0f, .wetGain = 1.0f};
        }
        const float angle = 0.5f * std::numbers::pi_v<float> * w;
        return {.dryGain = std::cos(angle), .wetGain = std::sin(angle)};
    }

    float* dryChannel(std::size_t c) noexcept
    {
        return dry.data() + (c * hostSpec.maxBlockSize);
    }

    void resetState() noexcept
    {
        oversampler.reset();
        for (auto& ch : channels)
        {
            ch = {};
        }
        std::ranges::fill(ring, 0.0f);
        ringPosition = 0;
        holdPhase = 0;
        holdCount = 0;
    }

    /// Decimate's clock, once per oversampled sample: true when this sample
    /// is taken.
    bool advanceHold(float a, std::size_t r) noexcept
    {
        if (settings.holdClock == HoldClock::absoluteHz)
        {
            // A 32.32 fixed-point phase in oversampled samples (the library's
            // form: no double on a single-precision FPU). The hold's length
            // is the float product, scaled exactly by 2^32.
            const float lengthSamples = holdSeconds(a) * innerRate;
            if (lengthSamples <= 1.0f)
            {
                holdPhase = 0;
                return true;
            }
            const auto length = static_cast<std::uint64_t>(lengthSamples * 4294967296.0f);
            if (length > 0 && holdPhase >= length)
            {
                holdPhase %= length;
            }
            constexpr std::uint64_t one = std::uint64_t{1} << 32U;
            const bool take = holdPhase < one;
            holdPhase += one;
            return take;
        }
        const auto hostHold = holdHostSamples(a);
        const auto length = hostHold <= 1 ? std::size_t{1} : hostHold * r;
        if (holdCount >= length)
        {
            holdCount = 0;
        }
        const bool take = holdCount == 0;
        ++holdCount;
        return take;
    }

    void processInner(const dsp::AudioBlock& inner, std::size_t n, std::size_t numChannels) noexcept
    {
        const auto r = oversampler.ratio();
        const float dcPole = 1.0f - (2.0f * std::numbers::pi_v<float> * dcBlockerHz / innerRate);
        const bool mixInside = settings.mixPlace == MixPlace::oversampled;
        const bool dcBlock = type == Type::overdrive && settings.overdrive == OverdriveShape::asymmetric;

        for (std::size_t i = 0; i < n; ++i)
        {
            const float a = amounts[i];
            const float g = driveGain(settings.driveLaw, a);
            const float m = makeUpGain(settings.makeUp, g);
            const float levels = dsp::fastExp2(crushBits(settings.bitsLaw, a) - 1.0f);
            const auto gains = mixGains(wets[i]);
            for (std::size_t j = 0; j < r; ++j)
            {
                const auto k = (i * r) + j;
                const bool take = type == Type::decimate && advanceHold(a, r);
                for (std::size_t c = 0; c < numChannels; ++c)
                {
                    float& sample = inner.channel(c)[k];
                    const float x = sample;
                    auto& st = channels[c];
                    float s = 0.0f;
                    switch (type)
                    {
                    case Type::overdrive:
                        s = shapeOverdrive(settings.overdrive, g * x) * m;
                        if (dcBlock)
                        {
                            const float y = s - st.dcIn + (dcPole * st.dcOut);
                            st.dcIn = s;
                            st.dcOut = y;
                            s = y;
                        }
                        break;
                    case Type::foldback:
                        s = shapeFold(settings.fold, g * x) * m;
                        break;
                    case Type::clip:
                        s = shapeClip(g * x) * m;
                        break;
                    case Type::decimate:
                        if (take)
                        {
                            st.held = x;
                        }
                        s = st.held;
                        break;
                    case Type::bitcrush:
                        s = quantise(settings.quantiser, x, levels);
                        break;
                    }
                    sample = mixInside ? (gains.dryGain * x) + (gains.wetGain * s) : s;
                }
            }
        }
        for (auto& st : channels)
        {
            st.dcOut = dsp::flushDenormal(st.dcOut);
        }
    }

    void mixAtHostRate(const dsp::AudioBlock& view, std::size_t n, std::size_t numChannels) noexcept
    {
        const auto ringLength = std::max<std::size_t>(delaySamples, 1);
        std::size_t position = ringPosition;
        for (std::size_t c = 0; c < numChannels; ++c)
        {
            const auto out = view.channel(c);
            const float* d = dryChannel(c);
            float* line = ring.data() + (c * ringLength);
            position = ringPosition;
            for (std::size_t i = 0; i < n; ++i)
            {
                float x = d[i];
                if (delaySamples > 0)
                {
                    const float delayed = line[position];
                    line[position] = x;
                    x = delayed;
                    position = position + 1 == ringLength ? 0 : position + 1;
                }
                const auto gains = mixGains(wets[i]);
                out[i] = (gains.dryGain * x) + (gains.wetGain * out[i]);
            }
        }
        ringPosition = position;
    }

    Settings settings;
    Type type = Type::overdrive;
    dsp::Oversampler oversampler;
    dsp::ProcessSpec hostSpec{};
    float innerRate = 0.0f;
    dsp::LinearSmoother amount;
    dsp::LinearSmoother dryWet;
    dsp::LinearSmoother fade;
    bool isOn = true;
    bool running = false;
    std::size_t delaySamples = 0;
    std::vector<float> dry;
    std::vector<float> amounts;
    std::vector<float> wets;
    std::vector<float> gates;
    std::vector<float> ring;
    std::size_t ringPosition = 0;
    std::vector<ChannelState> channels;
    std::uint64_t holdPhase = 0;
    std::size_t holdCount = 0;
};

} // namespace anoesis::test::distortion
