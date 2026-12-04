// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include <anoesis/dsp/effects/distortion.hpp>
#include <anoesis/dsp/effects/waveshapers.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace anoesis::dsp::effects
{

Distortion::Distortion() noexcept
{
    fade.setCurrentAndTarget(1.0f);
}

void Distortion::setType(DistortionType type) noexcept
{
    currentType = static_cast<std::size_t>(type) < distortionTypeCount ? type : DistortionType::overdrive;
}

DistortionType Distortion::type() const noexcept
{
    return currentType;
}

void Distortion::setAmount(float value) noexcept
{
    amount.setTarget(std::clamp(value, 0.0f, 10.0f));
}

void Distortion::setAmountImmediately(float value) noexcept
{
    amount.setCurrentAndTarget(std::clamp(value, 0.0f, 10.0f));
}

void Distortion::rampAmount(float value, std::size_t samples) noexcept
{
    amount.setTargetOver(std::clamp(value, 0.0f, 10.0f), samples);
}

void Distortion::setDryWet(float value) noexcept
{
    dryWet.setTarget(std::clamp(value, 0.0f, 1.0f));
}

void Distortion::setDryWetImmediately(float value) noexcept
{
    dryWet.setCurrentAndTarget(std::clamp(value, 0.0f, 1.0f));
}

void Distortion::setEnabled(bool on) noexcept
{
    if (on == isOn)
    {
        return;
    }
    isOn = on;
    fade.setTarget(on ? 1.0f : 0.0f);
}

void Distortion::setEnabledImmediately(bool on) noexcept
{
    isOn = on;
    fade.setCurrentAndTarget(on ? 1.0f : 0.0f);
    running = running && on;
}

bool Distortion::enabled() const noexcept
{
    return isOn;
}

void Distortion::prepare(const ProcessSpec& spec)
{
    hostSpec = spec;
    oversampler.prepare(spec);
    innerRate = oversampler.oversampledSpec().sampleRate;
    for (auto* s : {&amount, &dryWet, &fade})
    {
        s->setRampTime(rampSeconds);
        s->prepare(spec);
    }
    dry.assign(spec.numChannels * spec.maxBlockSize, 0.0f);
    amounts.assign(spec.maxBlockSize, 0.0f);
    wets.assign(spec.maxBlockSize, 0.0f);
    gates.assign(spec.maxBlockSize, 0.0f);
    held.assign(spec.numChannels, 0.0f);
    reset();
}

void Distortion::reset() noexcept
{
    amount.reset();
    dryWet.reset();
    fade.reset();
    running = false;
    restart();
}

void Distortion::restart() noexcept
{
    oversampler.reset();
    std::ranges::fill(held, 0.0f);
    holdPhase = 0;
}

float Distortion::latencySamples() const noexcept
{
    return oversampler.latencySamples();
}

bool Distortion::isAtRest() const noexcept
{
    if (!running)
    {
        return true;
    }
    const bool heldZero = std::ranges::all_of(held, [](float h) { return h <= 0.0f && h >= 0.0f; });
    return heldZero && oversampler.isAtRest();
}

float* Distortion::dryChannel(std::size_t channel) noexcept
{
    return dry.data() + (channel * hostSpec.maxBlockSize);
}

void Distortion::process(const AudioBlock& block) noexcept
{
    const auto n = std::min(block.numSamples(), hostSpec.maxBlockSize);
    const auto numChannels = std::min(block.numChannels(), held.size());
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
        restart();
        running = true;
    }

    // Once a fade-out has ended the output is the input, and the knobs'
    // ramps stop there: one moved during the fade would otherwise run on to
    // the end of the host's block, and the sound when switched on again
    // would depend on the blocks.
    bool stopped = false;
    for (std::size_t i = 0; i < n; ++i)
    {
        gates[i] = fade.next();
        stopped = stopped || (!isOn && !(gates[i] > 0.0f));
        amounts[i] = stopped ? amount.currentValue() : amount.next();
        wets[i] = stopped ? dryWet.currentValue() : dryWet.next();
    }
    for (std::size_t c = 0; c < numChannels; ++c)
    {
        std::ranges::copy(block.channel(c).first(n), dryChannel(c));
    }

    const auto view = block.subBlock(0, n);
    const auto inner = oversampler.upsample(view);
    switch (currentType)
    {
    case DistortionType::overdrive:
        processInner<DistortionType::overdrive>(inner, n, numChannels);
        break;
    case DistortionType::foldback:
        processInner<DistortionType::foldback>(inner, n, numChannels);
        break;
    case DistortionType::clip:
        processInner<DistortionType::clip>(inner, n, numChannels);
        break;
    case DistortionType::decimate:
        processInner<DistortionType::decimate>(inner, n, numChannels);
        break;
    case DistortionType::bitcrush:
        processInner<DistortionType::bitcrush>(inner, n, numChannels);
        break;
    }
    oversampler.downsample(view);

    // The switch's crossfade, against the input as it came.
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

bool Distortion::nextHold(bool passAll, std::uint64_t holdLength) noexcept
{
    constexpr std::uint64_t one = std::uint64_t{1} << 32U;
    if (passAll)
    {
        holdPhase = 0;
        return true;
    }
    if (holdLength > 0 && holdPhase >= holdLength)
    {
        holdPhase %= holdLength;
    }
    const bool take = holdPhase < one;
    holdPhase += one;
    return take;
}

template <DistortionType Type>
void Distortion::processInner(const AudioBlock& inner, std::size_t numSamples, std::size_t numChannels) noexcept
{
    constexpr std::size_t r = 4;
    constexpr bool isShaper = distortionTypeRows[static_cast<std::size_t>(Type)].kind == DistortionKind::shaper;
    for (std::size_t i = 0; i < numSamples; ++i)
    {
        const float a = amounts[i];
        const float w = wets[i];
        const float dryGain = 1.0f - w;
        const float drive = isShaper ? distortionDrive(a) : 1.0f;
        const float levels = Type == DistortionType::bitcrush ? bitcrushLevels(a) : 1.0f;
        // Decimate's hold in oversampled samples: the float product, scaled
        // exactly by 2^32 into the 32.32 phase's units.
        const float lengthSamples = Type == DistortionType::decimate ? decimateHoldSeconds(a) * innerRate : 0.0f;
        const bool passAll = lengthSamples <= 1.0f;
        const std::uint64_t holdLength = passAll ? 0 : static_cast<std::uint64_t>(lengthSamples * 4294967296.0f);

        for (std::size_t j = 0; j < r; ++j)
        {
            const auto k = (i * r) + j;
            const bool take = Type != DistortionType::decimate || nextHold(passAll, holdLength);
            for (std::size_t c = 0; c < numChannels; ++c)
            {
                float& sample = inner.channel(c)[k];
                const float x = sample;
                float s = 0.0f;
                if constexpr (Type == DistortionType::overdrive)
                {
                    s = overdrive(drive * x);
                }
                else if constexpr (Type == DistortionType::foldback)
                {
                    s = foldback(drive * x);
                }
                else if constexpr (Type == DistortionType::clip)
                {
                    s = hardClip(drive * x);
                }
                else if constexpr (Type == DistortionType::decimate)
                {
                    if (take)
                    {
                        held[c] = x;
                    }
                    s = held[c];
                }
                else
                {
                    s = quantise(x, levels);
                }
                sample = (dryGain * x) + (w * s);
            }
        }
    }
}

} // namespace anoesis::dsp::effects
