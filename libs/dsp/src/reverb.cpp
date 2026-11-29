// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include <anoesis/dsp/effects/reverb.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>

namespace anoesis::dsp::effects
{

// --- The FDN --------------------------------------------------------------------------------------

void Fdn8::prepare(float scale, float rate, float flushThreshold)
{
    flushBelow = flushThreshold;
    excursion = excursionSamples * scale;
    for (std::size_t k = 0; k < 8; ++k)
    {
        loopStates[k].length =
            std::max<std::size_t>(4, static_cast<std::size_t>(std::lround(static_cast<float>(lineLengths[k]) * scale)));
        lines[k].setFlushThreshold(flushBelow);
        lines[k].prepare(loopStates[k].length + static_cast<std::size_t>(std::ceil(excursion)) + 2);
    }
    for (std::size_t c = 0; c < 2; ++c)
    {
        for (std::size_t k = 0; k < 4; ++k)
        {
            const auto at = (c * 4) + k;
            diffuserTaps[at] = std::max<std::size_t>(
                1, static_cast<std::size_t>(
                       std::lround(static_cast<float>(diffuserLengths[k] + (c * rightDiffuserOffset)) * scale)));
            diffuserGain[at] = diffuserGains[k];
            diffusers[at].setFlushThreshold(flushBelow);
            diffusers[at].prepare(diffuserTaps[at]);
        }
    }
    for (std::size_t k = 0; k < 2; ++k)
    {
        increments[k] = static_cast<std::uint64_t>(static_cast<double>(lfoHz[k]) / static_cast<double>(rate) * 0x1p64);
    }
}

void Fdn8::reset() noexcept
{
    for (auto& line : lines)
    {
        line.reset();
    }
    for (auto& line : diffusers)
    {
        line.reset();
    }
    for (auto& loop : loopStates)
    {
        loop.clear();
    }
    // The second sine starts an eighth of a cycle on (2^61), so its lines
    // don't start where the first's do.
    phases = {0, std::uint64_t{1} << 61U};
}

bool Fdn8::isSilent() const noexcept
{
    return std::ranges::all_of(lines, [](const DelayLine& l) { return l.isSilent(); }) &&
           std::ranges::all_of(diffusers, [](const DelayLine& l) { return l.isSilent(); }) &&
           std::ranges::all_of(loopStates, [](const ReverbLoop& l) { return l.isClear(); });
}

// --- The reverb -----------------------------------------------------------------------------------

template <ReverbTank Tank>
BasicReverb<Tank>::BasicReverb() noexcept
{
    fade.setCurrentAndTarget(1.0f);
    width.setCurrentAndTarget(1.0f);
    size.setCurrentAndTarget(0.5f);
    dryWet.setCurrentAndTarget(0.0f);
}

template <ReverbTank Tank>
void BasicReverb<Tank>::setSize(float fraction) noexcept
{
    size.setTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <ReverbTank Tank>
void BasicReverb<Tank>::setSizeImmediately(float fraction) noexcept
{
    size.setCurrentAndTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <ReverbTank Tank>
void BasicReverb<Tank>::setDamp(float fraction) noexcept
{
    damp.setTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <ReverbTank Tank>
void BasicReverb<Tank>::setDampImmediately(float fraction) noexcept
{
    damp.setCurrentAndTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <ReverbTank Tank>
void BasicReverb<Tank>::setPredelay(float ms) noexcept
{
    predelayMs = std::clamp(ms, 0.0f, reverbMaxPredelayMs);
    tapPending = predelaySamples();
}

template <ReverbTank Tank>
void BasicReverb<Tank>::setPredelayImmediately(float ms) noexcept
{
    predelayMs = std::clamp(ms, 0.0f, reverbMaxPredelayMs);
    tapFrom = predelaySamples();
    tapTo = tapFrom;
    tapPending = tapFrom;
    tapCount = 0;
}

template <ReverbTank Tank>
void BasicReverb<Tank>::setWidth(float fraction) noexcept
{
    width.setTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <ReverbTank Tank>
void BasicReverb<Tank>::setWidthImmediately(float fraction) noexcept
{
    width.setCurrentAndTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <ReverbTank Tank>
void BasicReverb<Tank>::setDryWet(float fraction) noexcept
{
    dryWet.setTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <ReverbTank Tank>
void BasicReverb<Tank>::setDryWetImmediately(float fraction) noexcept
{
    dryWet.setCurrentAndTarget(std::clamp(fraction, 0.0f, 1.0f));
}

template <ReverbTank Tank>
void BasicReverb<Tank>::setEnabled(bool on) noexcept
{
    if (on == isOn)
    {
        return;
    }
    isOn = on;
    fade.setTarget(on ? 1.0f : 0.0f);
}

template <ReverbTank Tank>
void BasicReverb<Tank>::setEnabledImmediately(bool on) noexcept
{
    isOn = on;
    fade.setCurrentAndTarget(on ? 1.0f : 0.0f);
    running = running && on;
}

template <ReverbTank Tank>
bool BasicReverb<Tank>::enabled() const noexcept
{
    return isOn;
}

template <ReverbTank Tank>
void BasicReverb<Tank>::prepare(const ProcessSpec& spec)
{
    rate = spec.sampleRate;
    numChannels = std::min<std::size_t>(spec.numChannels, 2);
    for (auto* s : {&size, &damp, &width, &dryWet, &fade})
    {
        s->setRampTime(reverbRampSeconds);
        s->prepare(spec);
    }
    tapLength = std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(reverbRampSeconds * rate)));
    const auto maxPredelay = static_cast<std::size_t>(std::ceil(reverbMaxPredelayMs * 0.001f * rate)) + 4;
    for (auto& line : predelayLines)
    {
        line.setFlushThreshold(reverbFlushThreshold);
        line.prepare(maxPredelay);
    }
    tank.prepare(rate / Tank::referenceRate, rate, reverbFlushThreshold);
    shelfPole = reverbShelfPole(rate);
    // The level's reference: the loops' mean squared pass gain at Size 0.
    const float t60 = reverbDecaySecondsFor(0.0f);
    float sum = 0.0f;
    const auto loops = tank.loops();
    for (const auto& loop : loops)
    {
        const float g = reverbPassGain(static_cast<float>(loop.length), rate, t60);
        sum += g * g;
    }
    levelAtZero = std::sqrt(1.0f - (sum / static_cast<float>(loops.size())));
    setPredelayImmediately(predelayMs);
    reset();
}

template <ReverbTank Tank>
void BasicReverb<Tank>::reset() noexcept
{
    for (auto* s : {&size, &damp, &width, &dryWet, &fade})
    {
        s->reset();
    }
    tapFrom = predelaySamples();
    tapTo = tapFrom;
    tapPending = tapFrom;
    tapCount = 0;
    gridCount = 0;
    running = false;
    restart();
}

template <ReverbTank Tank>
bool BasicReverb<Tank>::isAtRest() const noexcept
{
    if (!running)
    {
        return true;
    }
    return std::ranges::all_of(predelayLines, [](const DelayLine& l) { return l.isSilent(); }) && tank.isSilent();
}

template <ReverbTank Tank>
std::size_t BasicReverb<Tank>::predelaySamples() const noexcept
{
    const float r = rate > 0.0f ? rate : 48000.0f;
    return static_cast<std::size_t>(std::lround(predelayMs * 0.001f * r));
}

template <ReverbTank Tank>
float BasicReverb<Tank>::predelayed(const DelayLine& line) const noexcept
{
    const float to = line.tap(tapTo + 1);
    if (tapCount == 0)
    {
        return to;
    }
    const float t = 1.0f - (static_cast<float>(tapCount) / static_cast<float>(tapLength));
    return (t * to) + ((1.0f - t) * line.tap(tapFrom + 1));
}

template <ReverbTank Tank>
void BasicReverb<Tank>::advancePredelay() noexcept
{
    if (tapCount > 0)
    {
        --tapCount;
    }
    if (tapCount == 0 && tapPending != tapTo)
    {
        tapFrom = tapTo;
        tapTo = tapPending;
        tapCount = tapLength;
    }
}

template <ReverbTank Tank>
void BasicReverb<Tank>::updateLoops(float s, float d) noexcept
{
    const float t60 = reverbDecaySecondsFor(s);
    const float ratio = reverbDampRatioFor(d);
    float sum = 0.0f;
    auto loops = tank.loops();
    for (auto& loop : loops)
    {
        const float g0 = reverbPassGain(static_cast<float>(loop.length), rate, t60);
        loop.filter = reverbLoopFilterFor(g0, ratio, shelfPole);
        sum += g0 * g0;
    }
    const float now = std::sqrt(1.0f - (sum / static_cast<float>(loops.size())));
    levelGain = Tank::gainAtUnity * std::sqrt(now * levelAtZero);
}

template <ReverbTank Tank>
void BasicReverb<Tank>::restart() noexcept
{
    for (auto& line : predelayLines)
    {
        line.reset();
    }
    tank.reset();
    if (rate > 0.0f)
    {
        updateLoops(size.currentValue(), damp.currentValue());
    }
}

template <ReverbTank Tank>
void BasicReverb<Tank>::process(const AudioBlock& block) noexcept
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
        const float s = size.next();
        const float d = damp.next();
        const float w = width.next();
        const float mix = dryWet.next();
        if (gridCount % reverbGridSamples == 0)
        {
            updateLoops(s, d);
        }
        ++gridCount;

        const float dryL = left[i];
        const float dryR = channels > 1 ? right[i] : dryL;
        const float g = levelGain * gate;
        predelayLines[0].write(g * dryL);
        predelayLines[1].write(g * dryR);
        const float pl = predelayed(predelayLines[0]);
        const float pr = predelayed(predelayLines[1]);
        advancePredelay();

        const auto wet = tank.step(pl, pr);
        const float mid = 0.5f * (wet.left + wet.right);
        const float side = 0.5f * w * (wet.left - wet.right);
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

template class BasicReverb<Fdn8>;

} // namespace anoesis::dsp::effects
