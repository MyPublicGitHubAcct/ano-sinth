// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include <anoesis/dsp/effects/phaser.hpp>
#include <anoesis/dsp/math/fast_math.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>

namespace anoesis::dsp::effects
{

namespace
{

/// tan(pi f / fs) for the centre, f limited to [5 Hz, 0.45 fs].
[[nodiscard]] float centerGain(float hz, float innerRate) noexcept
{
    const float limited = std::clamp(hz, phaserLowestHz, phaserHighestFraction * innerRate);
    return std::tan(std::numbers::pi_v<float> * limited / innerRate);
}

/// Width as mid/side: L' = M + w S, R' = M - w S.
void widen(float& left, float& right, float w) noexcept
{
    const float mid = 0.5f * (left + right);
    const float side = 0.5f * w * (left - right);
    left = mid + side;
    right = mid - side;
}

} // namespace

template <PhaserStage Stage>
BasicPhaser<Stage>::BasicPhaser() noexcept
{
    fade.setCurrentAndTarget(1.0f);
    width.setCurrentAndTarget(1.0f);
    lfo.setGain(0.0f);
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::setCenter(float units) noexcept
{
    center.setTarget(std::clamp(units, 0.0f, 10.0f));
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::setCenterImmediately(float units) noexcept
{
    center.setCurrentAndTarget(std::clamp(units, 0.0f, 10.0f));
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::rampCenter(float units, std::size_t samples) noexcept
{
    center.setTargetOver(std::clamp(units, 0.0f, 10.0f), samples);
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::setSpread(float units) noexcept
{
    spread.setTarget(std::clamp(units, 0.0f, 10.0f));
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::setSpreadImmediately(float units) noexcept
{
    spread.setCurrentAndTarget(std::clamp(units, 0.0f, 10.0f));
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::setOffset(float units) noexcept
{
    offset.setTarget(std::clamp(units, -10.0f, 10.0f));
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::setOffsetImmediately(float units) noexcept
{
    offset.setCurrentAndTarget(std::clamp(units, -10.0f, 10.0f));
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::setWidth(float fraction) noexcept
{
    width.setTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::setWidthImmediately(float fraction) noexcept
{
    width.setCurrentAndTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::setFeedback(float fraction) noexcept
{
    feedback.setTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::setFeedbackImmediately(float fraction) noexcept
{
    feedback.setCurrentAndTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::setDryWet(float fraction) noexcept
{
    dryWet.setTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::setDryWetImmediately(float fraction) noexcept
{
    dryWet.setCurrentAndTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::setLfoGain(float units) noexcept
{
    lfo.setGain(std::clamp(units, 0.0f, 10.0f) / 10.0f);
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::setLfoPhaseIncrement(std::uint64_t increment) noexcept
{
    lfo.setPhaseIncrement(increment);
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::setLfoRateHz(float hz) noexcept
{
    lfo.setFrequency(hz);
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::setEnabled(bool on) noexcept
{
    if (on == isOn)
    {
        return;
    }
    isOn = on;
    fade.setTarget(on ? 1.0f : 0.0f);
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::setEnabledImmediately(bool on) noexcept
{
    isOn = on;
    fade.setCurrentAndTarget(on ? 1.0f : 0.0f);
    running = running && on;
}

template <PhaserStage Stage>
bool BasicPhaser<Stage>::enabled() const noexcept
{
    return isOn;
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::prepare(const ProcessSpec& spec)
{
    hostSpec = spec;
    oversampler.prepare(spec);
    innerRate = oversampler.oversampledSpec().sampleRate;
    for (auto* s : {&center, &spread, &offset, &width, &feedback, &dryWet, &fade})
    {
        s->setRampTime(rampSeconds);
        s->prepare(spec);
    }
    lfo.setWaveform(LfoWaveform::sine);
    lfo.prepare(spec);
    const float g = std::tan(std::numbers::pi_v<float> * phaserLoopHighpassHz / innerRate);
    highpassG = g / (1.0f + g);
    dry.assign(std::size_t{2} * spec.maxBlockSize, 0.0f);
    frames.assign(spec.maxBlockSize, Frame{});
    lfoValues.assign(spec.maxBlockSize, 0.0f);
    reset();
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::reset() noexcept
{
    for (auto* s : {&center, &spread, &offset, &width, &feedback, &dryWet, &fade})
    {
        s->reset();
    }
    lfo.reset();
    running = false;
    restart();
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::restart() noexcept
{
    oversampler.reset();
    for (auto& ch : channels)
    {
        ch = {};
    }
    ratiosValid = false;
    flushCount = 0;
}

template <PhaserStage Stage>
float BasicPhaser<Stage>::latencySamples() const noexcept
{
    return oversampler.latencySamples();
}

template <PhaserStage Stage>
bool BasicPhaser<Stage>::isAtRest() const noexcept
{
    if (!running)
    {
        return true;
    }
    for (const auto& ch : channels)
    {
        if (!(ch.highpass <= 0.0f && ch.highpass >= 0.0f) ||
            !std::ranges::all_of(ch.stages, [](const Stage& s) { return s.atRest(); }))
        {
            return false;
        }
    }
    return oversampler.isAtRest();
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::process(const AudioBlock& block) noexcept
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
        restart();
        running = true;
    }

    // A fade-out that ends in this block stops the phaser at its last sample
    // with a gain above 0. Nothing advances past it, neither the LFO (whose
    // phase survives the switch) nor the knobs' ramps (one moved during the
    // fade outlasts it), so neither depends on the host's blocks. From there
    // on the output is the input, as the crossfade's would be.
    std::size_t active = n;
    bool fadedOut = false;
    for (std::size_t i = 0; i < n; ++i)
    {
        auto& f = frames[i];
        f.gate = fade.next();
        if (!isOn && !(f.gate > 0.0f))
        {
            active = i;
            fadedOut = true;
            break;
        }
        f.center = center.next();
        f.spread = spread.next();
        f.offset = offset.next();
        f.width = width.next();
        f.feedback = feedback.next();
        f.wet = dryWet.next();
    }
    if (active > 0)
    {
        lfo.process(std::span{lfoValues}.first(active));
        for (std::size_t c = 0; c < numChannels; ++c)
        {
            std::ranges::copy(block.channel(c).first(active),
                              dry.begin() + static_cast<std::ptrdiff_t>(c * hostSpec.maxBlockSize));
        }

        const auto view = block.subBlock(0, active);
        const auto inner = oversampler.upsample(view);
        processInner(inner, active, numChannels);
        oversampler.downsample(view);

        for (std::size_t c = 0; c < numChannels; ++c)
        {
            const auto out = view.channel(c);
            const float* d = dry.data() + (c * hostSpec.maxBlockSize);
            for (std::size_t i = 0; i < active; ++i)
            {
                const float g = frames[i].gate;
                out[i] = ((1.0f - g) * d[i]) + (g * out[i]);
            }
        }
    }
    if (fadedOut)
    {
        running = false; // faded out: stops, and starts fresh when switched on
    }
}

template <PhaserStage Stage>
float BasicPhaser<Stage>::runChannel(Channel& channel, float x, float k) const noexcept
{
    float u = x;
    if (k > 0.0f)
    {
        // The chain is y = a u + b for the present states; the highpass's
        // linear form closes the loop, which is then solved for u.
        float a = 1.0f;
        float b = 0.0f;
        for (std::size_t s = 0; s < phaserStageCount; ++s)
        {
            const auto& c = channel.coefficients[s];
            const float q = Stage::gain(c);
            a *= q;
            b = (q * b) + channel.stages[s].offset(c);
        }
        const float m = 1.0f - highpassG;
        a *= m;
        b = m * (b - channel.highpass);
        u = (x + (k * b)) / (1.0f - (k * a));
    }

    float v = u;
    for (std::size_t s = 0; s < phaserStageCount; ++s)
    {
        v = channel.stages[s].process(channel.coefficients[s], v);
    }
    const float t = (v - channel.highpass) * highpassG;
    const float lp = t + channel.highpass;
    channel.highpass = lp + t;
    return v;
}

template <PhaserStage Stage>
void BasicPhaser<Stage>::processInner(const AudioBlock& inner, std::size_t numSamples, std::size_t numChannels) noexcept
{
    const auto r = oversampler.ratio();
    for (std::size_t i = 0; i < numSamples; ++i)
    {
        const auto& f = frames[i];
        // Spread's ratios, shared by the channels, only when it moves.
        const auto spreadBits = std::bit_cast<std::uint32_t>(f.spread);
        if (!ratiosValid || spreadBits != ratiosSpread)
        {
            for (std::size_t s = 0; s < phaserStageCount; ++s)
            {
                ratios[s] = fastExp2(phaserStageOctaves(s, f.spread));
            }
            ratiosSpread = spreadBits;
            ratiosValid = true;
        }
        const float log2Center = phaserCenterLog2(f.center + (phaserLfoUnitsAtFullGain * lfoValues[i]));
        for (std::size_t c = 0; c < numChannels; ++c)
        {
            const float g = centerGain(fastExp2(log2Center + phaserChannelOctaves(c, f.offset)), innerRate);
            for (std::size_t s = 0; s < phaserStageCount; ++s)
            {
                channels[c].coefficients[s] = Stage::coefficients(g * ratios[s]);
            }
        }

        const float k = phaserMaxFeedback * f.feedback;
        const float dryGain = 1.0f - f.wet;
        const float wetGain = f.wet;
        for (std::size_t j = 0; j < r; ++j)
        {
            const auto at = (i * r) + j;
            std::array<float, 2> x{};
            std::array<float, 2> y{};
            for (std::size_t c = 0; c < numChannels; ++c)
            {
                x[c] = inner.channel(c)[at];
                y[c] = runChannel(channels[c], x[c], k);
            }
            if (numChannels == 2)
            {
                widen(y[0], y[1], f.width);
            }
            for (std::size_t c = 0; c < numChannels; ++c)
            {
                inner.channel(c)[at] = (dryGain * x[c]) + (wetGain * y[c]);
            }
        }
        // On the grid counted from the start, not at the block's end, so a
        // decay to silence doesn't depend on the host's blocks.
        if (++flushCount == flushGridSamples)
        {
            flushCount = 0;
            for (auto& ch : channels)
            {
                ch.highpass = flushPhaserState(ch.highpass);
                for (auto& s : ch.stages)
                {
                    s.flush();
                }
            }
        }
    }
}

template class BasicPhaser<FirstOrderAllpass>;

} // namespace anoesis::dsp::effects
