// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include <anoesis/dsp/effects/delay.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace anoesis::dsp::effects
{

// --- The diffusion smear --------------------------------------------------------------------------

void DelayDiffusion4::prepare(float rate, float flushThreshold)
{
    for (std::size_t line = 0; line < 2; ++line)
    {
        length[line] = 0.0f;
        for (std::size_t k = 0; k < 4; ++k)
        {
            const auto at = (line * 4) + k;
            taps[at] = std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(diffuserSeconds[line][k] * rate)));
            diffusers[at].setFlushThreshold(flushThreshold);
            diffusers[at].prepare(taps[at]);
            length[line] += static_cast<float>(taps[at]);
        }
    }
}

void DelayDiffusion4::reset() noexcept
{
    for (auto& d : diffusers)
    {
        d.reset();
    }
}

bool DelayDiffusion4::isSilent() const noexcept
{
    return std::ranges::all_of(diffusers, [](const DelayLine& d) { return d.isSilent(); });
}

// --- The delay ------------------------------------------------------------------------------------

template <DelaySmear Smear>
BasicDelay<Smear>::BasicDelay() noexcept
{
    fade.setCurrentAndTarget(1.0f);
    width.setCurrentAndTarget(1.0f);
    feedback.setCurrentAndTarget(0.5f);
    spread.setCurrentAndTarget(1.0f);
    dryWet.setCurrentAndTarget(0.0f);
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setTimes(float leftSeconds, float rightSeconds) noexcept
{
    timeSeconds[0] = std::clamp(leftSeconds, delayMinSeconds, delayMaxSeconds);
    timeSeconds[1] = std::clamp(rightSeconds, delayMinSeconds, delayMaxSeconds);
    for (std::size_t c = 0; c < 2; ++c)
    {
        reads[c].pending = readPosition(c);
    }
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setTimesImmediately(float leftSeconds, float rightSeconds) noexcept
{
    timeSeconds[0] = std::clamp(leftSeconds, delayMinSeconds, delayMaxSeconds);
    timeSeconds[1] = std::clamp(rightSeconds, delayMinSeconds, delayMaxSeconds);
    for (std::size_t c = 0; c < 2; ++c)
    {
        const auto at = readPosition(c);
        reads[c] = {.from = at, .to = at, .pending = at, .count = 0};
    }
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setFeedback(float fraction) noexcept
{
    feedback.setTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setFeedbackImmediately(float fraction) noexcept
{
    feedback.setCurrentAndTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setPingPong(bool on) noexcept
{
    pingPong.setTarget(on ? 1.0f : 0.0f);
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setPingPongImmediately(bool on) noexcept
{
    pingPong.setCurrentAndTarget(on ? 1.0f : 0.0f);
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setSpread(float fraction) noexcept
{
    spread.setTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setSpreadImmediately(float fraction) noexcept
{
    spread.setCurrentAndTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setWidth(float fraction) noexcept
{
    width.setTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setWidthImmediately(float fraction) noexcept
{
    width.setCurrentAndTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setLowCut(float fraction) noexcept
{
    lowCut.setTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setLowCutImmediately(float fraction) noexcept
{
    lowCut.setCurrentAndTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setHighCut(float fraction) noexcept
{
    highCut.setTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setHighCutImmediately(float fraction) noexcept
{
    highCut.setCurrentAndTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setSmear(float fraction) noexcept
{
    smear.setTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setSmearImmediately(float fraction) noexcept
{
    smear.setCurrentAndTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setDryWet(float fraction) noexcept
{
    dryWet.setTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setDryWetImmediately(float fraction) noexcept
{
    dryWet.setCurrentAndTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setEnabled(bool on) noexcept
{
    if (on == isOn)
    {
        return;
    }
    isOn = on;
    fade.setTarget(on ? 1.0f : 0.0f);
}

template <DelaySmear Smear>
void BasicDelay<Smear>::setEnabledImmediately(bool on) noexcept
{
    isOn = on;
    fade.setCurrentAndTarget(on ? 1.0f : 0.0f);
    running = running && on;
}

template <DelaySmear Smear>
bool BasicDelay<Smear>::enabled() const noexcept
{
    return isOn;
}

template <DelaySmear Smear>
void BasicDelay<Smear>::prepare(const ProcessSpec& spec)
{
    rate = spec.sampleRate;
    numChannels = std::min<std::size_t>(spec.numChannels, 2);
    for (auto* s : {&feedback, &pingPong, &spread, &width, &lowCut, &highCut, &smear, &dryWet, &fade})
    {
        s->setRampTime(s == &smear ? delaySmearRampSeconds : delayRampSeconds);
        s->prepare(spec);
    }
    crossfadeLength = std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(delayTimeFadeSeconds * rate)));
    const auto longest = static_cast<std::size_t>(std::ceil(delayMaxSeconds * rate)) + 4;
    for (auto& line : lines)
    {
        line.setFlushThreshold(delayFlushThreshold);
        line.prepare(longest);
    }
    smearing.prepare(rate, delayFlushThreshold);
    setTimesImmediately(timeSeconds[0], timeSeconds[1]);
    reset();
}

template <DelaySmear Smear>
void BasicDelay<Smear>::reset() noexcept
{
    for (auto* s : {&feedback, &pingPong, &spread, &width, &lowCut, &highCut, &smear, &dryWet, &fade})
    {
        s->reset();
    }
    for (auto& r : reads)
    {
        r.from = r.pending;
        r.to = r.pending;
        r.count = 0;
    }
    running = false;
    restart();
}

template <DelaySmear Smear>
bool BasicDelay<Smear>::isAtRest() const noexcept
{
    if (!running)
    {
        return true;
    }
    for (std::size_t c = 0; c < 2; ++c)
    {
        if (!lines[c].isSilent() || !highCuts[c].isClear() || !lowCuts[c].isClear())
        {
            return false;
        }
    }
    return smearing.isSilent();
}

template <DelaySmear Smear>
std::size_t BasicDelay<Smear>::readPosition(std::size_t line) const noexcept
{
    // The time in whole samples, less the smear's length: the line is read
    // that much early, so the echo's time is exact.
    const float r = rate > 0.0f ? rate : 48000.0f;
    const float time = std::round(timeSeconds[line] * r);
    return static_cast<std::size_t>(time - smearing.lengthSamples(line));
}

template <DelaySmear Smear>
float BasicDelay<Smear>::readLine(std::size_t line) const noexcept
{
    const auto& r = reads[line];
    const float to = lines[line].tap(r.to);
    if (r.count == 0)
    {
        return to;
    }
    const float t = 1.0f - (static_cast<float>(r.count) / static_cast<float>(crossfadeLength));
    return (t * to) + ((1.0f - t) * lines[line].tap(r.from));
}

template <DelaySmear Smear>
void BasicDelay<Smear>::advanceReads() noexcept
{
    for (auto& r : reads)
    {
        if (r.count > 0)
        {
            --r.count;
        }
        if (r.count == 0 && r.pending != r.to)
        {
            r.from = r.to;
            r.to = r.pending;
            r.count = crossfadeLength;
        }
    }
}

template <DelaySmear Smear>
void BasicDelay<Smear>::updateCoefficients(float lowCutValue, float highCutValue, float smearValue) noexcept
{
    lastLowCut = lowCutValue;
    lastHighCut = highCutValue;
    lastSmear = smearValue;
    highCoefficients = delayMatchedLowpass(delayHighCutHzFor(highCutValue), rate);
    lowCoefficients = delayMatchedLowpass(delayLowCutHzFor(lowCutValue), rate);
    smearing.setAmount(smearValue);
}

template <DelaySmear Smear>
void BasicDelay<Smear>::restart() noexcept
{
    for (std::size_t c = 0; c < 2; ++c)
    {
        lines[c].reset();
        highCuts[c] = {};
        lowCuts[c] = {};
    }
    smearing.reset();
    if (rate > 0.0f)
    {
        updateCoefficients(lowCut.currentValue(), highCut.currentValue(), smear.currentValue());
    }
}

template <DelaySmear Smear>
void BasicDelay<Smear>::process(const AudioBlock& block) noexcept
{
    const auto n = block.numSamples();
    const auto channels = std::min(block.numChannels(), numChannels);
    if (n == 0 || channels == 0)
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
    const auto left = block.channel(0);
    const auto right = block.channel(channels > 1 ? 1 : 0);
    for (std::size_t i = 0; i < n; ++i)
    {
        const float gate = fade.next();
        if (!isOn && !(gate > 0.0f))
        {
            // Faded out: stops at its last sample above 0, the ramps with
            // it; starts empty when switched on.
            running = false;
            return;
        }
        const float k = delayMaxFeedback * feedback.next();
        const float p = pingPong.next();
        const float s = spread.next();
        const float w = width.next();
        const float lc = lowCut.next();
        const float hc = highCut.next();
        const float sm = smear.next();
        const float mix = dryWet.next();
        if (lc > lastLowCut || lc < lastLowCut || hc > lastHighCut || hc < lastHighCut || sm > lastSmear ||
            sm < lastSmear)
        {
            updateCoefficients(lc, hc, sm);
        }

        const float dryL = left[i];
        const float dryR = channels > 1 ? right[i] : dryL;

        // Each echo: the line's read, smeared, then High Cut and Low Cut;
        // fed back as it is heard.
        std::array<float, 2> echo{};
        for (std::size_t c = 0; c < 2; ++c)
        {
            const float smeared = smearing.process(c, readLine(c));
            const float lp = highCuts[c].step(smeared, highCoefficients, delayFlushThreshold);
            echo[c] = lp - lowCuts[c].step(lp, lowCoefficients, delayFlushThreshold);
        }
        advanceReads();

        const auto pp = delaySpreadInput(dryL, dryR, s);
        const float inA = ((1.0f - p) * dryL) + (p * pp.a);
        const float inB = ((1.0f - p) * dryR) + (p * pp.b);
        const float fbA = ((1.0f - p) * echo[0]) + (p * echo[1]);
        const float fbB = ((1.0f - p) * echo[1]) + (p * echo[0]);
        lines[0].write((gate * inA) + (k * fbA));
        lines[1].write((gate * inB) + (k * fbB));

        const float mid = 0.5f * (echo[0] + echo[1]);
        const float side = 0.5f * w * (echo[0] - echo[1]);
        const float wl = mid + side;
        const float wr = mid - side;
        if (mix > lastMix || mix < lastMix)
        {
            // Equal power, its two sines only when Dry/Wet moves.
            lastMix = mix;
            dryGain = std::sin(0.5f * std::numbers::pi_v<float> * (1.0f - mix));
            wetGain = std::sin(0.5f * std::numbers::pi_v<float> * mix);
        }
        float outL = (dryGain * dryL) + (wetGain * wl);
        float outR = (dryGain * dryR) + (wetGain * wr);
        outL = ((1.0f - gate) * dryL) + (gate * outL);
        outR = ((1.0f - gate) * dryR) + (gate * outR);
        left[i] = outL;
        if (channels > 1)
        {
            right[i] = outR;
        }
    }
}

template class BasicDelay<DelayDiffusion4>;

} // namespace anoesis::dsp::effects
