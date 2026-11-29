// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include <anoesis/dsp/effects/chorus.hpp>
#include <anoesis/dsp/math/fast_math.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace anoesis::dsp::effects
{

namespace
{

/// Width as mid/side: L' = M + w S, R' = M - w S.
void widen(std::array<float, 2>& lr, float w) noexcept
{
    const float mid = 0.5f * (lr[0] + lr[1]);
    const float side = 0.5f * w * (lr[0] - lr[1]);
    lr[0] = mid + side;
    lr[1] = mid - side;
}

/// The sine at a 32.32 phase, and a quarter cycle on (its cosine).
struct Wave
{
    float a = 0.0f;
    float b = 0.0f;
};

[[nodiscard]] Wave waveAt(std::uint64_t phase) noexcept
{
    const auto sc = fastSinCos(phase);
    return {.a = sc.sine, .b = sc.cosine};
}

/// The LFO's value for a line a quarter count `q` on.
[[nodiscard]] float lineValue(float a, float b, unsigned q) noexcept
{
    switch (q)
    {
    case 0:
        return a;
    case 1:
        return b;
    case 2:
        return -a;
    default:
        return -b;
    }
}

} // namespace

template <DelayInterpolator Interpolator>
BasicChorus<Interpolator>::BasicChorus() noexcept
{
    fade.setCurrentAndTarget(1.0f);
    width.setCurrentAndTarget(1.0f);
    delay.setCurrentAndTarget(chorusMinDelayMs);
    updateIncrement();
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::setDelay(float ms) noexcept
{
    delay.setTarget(std::clamp(ms, chorusMinDelayMs, chorusMaxDelayMs));
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::setDelayImmediately(float ms) noexcept
{
    delay.setCurrentAndTarget(std::clamp(ms, chorusMinDelayMs, chorusMaxDelayMs));
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::setDepth(float fraction) noexcept
{
    depth.setTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::setDepthImmediately(float fraction) noexcept
{
    depth.setCurrentAndTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::setRateHz(float hz) noexcept
{
    rateHz = std::clamp(hz, chorusMinRateHz, chorusMaxRateHz);
    updateIncrement();
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::setFeedback(float fraction) noexcept
{
    feedback.setTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::setFeedbackImmediately(float fraction) noexcept
{
    feedback.setCurrentAndTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::setDual(bool on) noexcept
{
    dual.setTarget(on ? 1.0f : 0.0f);
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::setDualImmediately(bool on) noexcept
{
    dual.setCurrentAndTarget(on ? 1.0f : 0.0f);
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::setWidth(float fraction) noexcept
{
    width.setTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::setWidthImmediately(float fraction) noexcept
{
    width.setCurrentAndTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::setDryWet(float fraction) noexcept
{
    dryWet.setTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::setDryWetImmediately(float fraction) noexcept
{
    dryWet.setCurrentAndTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::setEnabled(bool on) noexcept
{
    if (on == isOn)
    {
        return;
    }
    isOn = on;
    fade.setTarget(on ? 1.0f : 0.0f);
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::setEnabledImmediately(bool on) noexcept
{
    isOn = on;
    fade.setCurrentAndTarget(on ? 1.0f : 0.0f);
    running = running && on;
}

template <DelayInterpolator Interpolator>
bool BasicChorus<Interpolator>::enabled() const noexcept
{
    return isOn;
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::prepare(const ProcessSpec& spec)
{
    hostSpec = spec;
    oversampler.prepare(spec);
    innerRate = oversampler.oversampledSpec().sampleRate;
    for (auto* s : {&feedback, &width, &dryWet})
    {
        s->setRampTime(rampSeconds);
        s->prepare(spec);
    }
    for (auto* s : {&delay, &depth, &dual})
    {
        s->setRampTime(lineRampSeconds);
        s->prepare(spec);
    }
    fade.setRampTime(rampSeconds);
    fade.prepare(spec);
    const auto longest = static_cast<std::size_t>(std::ceil(chorusReachMs * 0.001f * innerRate));
    for (auto& l : lines)
    {
        l.prepare(longest);
    }
    dry.assign(std::size_t{2} * spec.maxBlockSize, 0.0f);
    frames.assign(spec.maxBlockSize, Frame{});
    updateIncrement();
    reset();
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::reset() noexcept
{
    for (auto* s : {&delay, &depth, &feedback, &dual, &width, &dryWet})
    {
        s->reset();
    }
    fade.reset();
    phase = 0;
    running = false;
    restart();
}

template <DelayInterpolator Interpolator>
float BasicChorus<Interpolator>::latencySamples() const noexcept
{
    return oversampler.latencySamples();
}

template <DelayInterpolator Interpolator>
bool BasicChorus<Interpolator>::isAtRest() const noexcept
{
    if (!running)
    {
        return true;
    }
    return oversampler.isAtRest() && std::ranges::all_of(lines, [](const DelayLine& l) { return l.isSilent(); });
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::updateIncrement() noexcept
{
    const float hostRate = hostSpec.sampleRate > 0.0f ? hostSpec.sampleRate : 48000.0f;
    increment = static_cast<std::uint64_t>(static_cast<double>(rateHz) / static_cast<double>(hostRate) * 0x1p64);
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::restart() noexcept
{
    oversampler.reset();
    for (auto& l : lines)
    {
        l.reset();
    }
    started = false;
}

template <DelayInterpolator Interpolator>
DelayLine& BasicChorus<Interpolator>::line(std::size_t c, std::size_t s) noexcept
{
    return lines[(c * chorusStageCount) + s];
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::process(const AudioBlock& block) noexcept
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

    // A fade-out that ends in this block stops the chorus at its last sample
    // with a gain above 0. Nothing advances past it, neither the LFO (whose
    // phase survives the switch) nor the knobs' ramps (a 100 ms Delay ramp
    // outlasts the fade), so neither depends on the host's blocks.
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
        f.delay = delay.next();
        f.depth = depth.next();
        f.feedback = feedback.next();
        f.dual = dual.next();
        f.width = width.next();
        f.wet = dryWet.next();
    }
    if (active > 0)
    {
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
        running = false; // faded out: stops, and starts with empty lines when switched on
    }
}

template <DelayInterpolator Interpolator>
void BasicChorus<Interpolator>::processInner(const AudioBlock& inner, std::size_t numSamples,
                                             std::size_t numChannels) noexcept
{
    const auto r = oversampler.ratio();
    const auto rf = static_cast<float>(r);
    const float msToSamples = innerRate / 1000.0f;
    // Delay >= 1 ms and the sweep <= 10 ms keep every read inside these; the
    // clamp only guards the line.
    const float lo = chorusMinDelayMs * msToSamples;
    const auto hi = static_cast<float>(lines[0].maxDelaySamples());
    for (std::size_t i = 0; i < numSamples; ++i)
    {
        const auto& f = frames[i];
        const std::uint64_t before = phase;
        phase += increment;
        const Wave now = waveAt(phase);
        if (!started)
        {
            const Wave then = waveAt(before);
            last = {.quad = {.a = then.a, .b = then.b}, .delay = f.delay, .depth = f.depth};
            started = true;
        }

        const float k = chorusMaxFeedback * f.feedback;
        const float writeGain = f.gate;
        const float norm = 1.0f / std::sqrt(1.0f + (f.dual * f.dual));
        const bool second = f.dual > 0.0f;
        for (std::size_t j = 0; j < r; ++j)
        {
            const auto at = (i * r) + j;
            const float t = static_cast<float>(j + 1) / rf;
            const float a = last.quad.a + (t * (now.a - last.quad.a));
            const float b = last.quad.b + (t * (now.b - last.quad.b));
            const float d = last.delay + (t * (f.delay - last.delay));
            const float dep = last.depth + (t * (f.depth - last.depth));

            std::array<float, 2> x{};
            std::array<float, 2> y{};
            for (std::size_t c = 0; c < numChannels; ++c)
            {
                x[c] = inner.channel(c)[at];
                std::array<float, chorusStageCount> out{};
                for (std::size_t s = 0; s < chorusStageCount; ++s)
                {
                    auto& l = line(c, s);
                    if (s == 0 || second)
                    {
                        const float m = lineValue(a, b, chorusQuarter(c, s));
                        const float samples = std::clamp(chorusDelayMs(d, dep, m) * msToSamples, lo, hi);
                        out[s] = l.template read<Interpolator>(samples);
                    }
                    l.write((writeGain * x[c]) + (k * out[s]));
                }
                y[c] = norm * (out[0] + (f.dual * out[1]));
            }
            if (numChannels == 2)
            {
                widen(y, f.width);
            }
            for (std::size_t c = 0; c < numChannels; ++c)
            {
                inner.channel(c)[at] = ((1.0f - f.wet) * x[c]) + (f.wet * y[c]);
            }
        }
        last = {.quad = {.a = now.a, .b = now.b}, .delay = f.delay, .depth = f.depth};
    }
}

template class BasicChorus<HermiteInterpolator>;

} // namespace anoesis::dsp::effects
