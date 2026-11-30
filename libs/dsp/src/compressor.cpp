// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include <anoesis/dsp/effects/compressor.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace anoesis::dsp::effects
{

template <CompressorDetector Detector>
BasicCompressor<Detector>::BasicCompressor() noexcept
{
    fade.setCurrentAndTarget(1.0f);
    threshold.setCurrentAndTarget(-20.0f);
    slope.setCurrentAndTarget(compressorSlopeFor(4.0f));
    updatePoles();
}

template <CompressorDetector Detector>
void BasicCompressor<Detector>::setThresholdDb(float db) noexcept
{
    threshold.setTarget(std::clamp(db, compressorMinThresholdDb, compressorMaxThresholdDb));
}

template <CompressorDetector Detector>
void BasicCompressor<Detector>::setThresholdDbImmediately(float db) noexcept
{
    threshold.setCurrentAndTarget(std::clamp(db, compressorMinThresholdDb, compressorMaxThresholdDb));
}

template <CompressorDetector Detector>
void BasicCompressor<Detector>::setRatio(float ratio) noexcept
{
    slope.setTarget(compressorSlopeFor(ratio));
}

template <CompressorDetector Detector>
void BasicCompressor<Detector>::setRatioImmediately(float ratio) noexcept
{
    slope.setCurrentAndTarget(compressorSlopeFor(ratio));
}

template <CompressorDetector Detector>
void BasicCompressor<Detector>::setAttackSeconds(float seconds) noexcept
{
    attackSeconds = std::clamp(seconds, compressorMinAttackSeconds, compressorMaxAttackSeconds);
    updatePoles();
}

template <CompressorDetector Detector>
void BasicCompressor<Detector>::setReleaseSeconds(float seconds) noexcept
{
    releaseSeconds = std::clamp(seconds, compressorMinReleaseSeconds, compressorMaxReleaseSeconds);
    updatePoles();
}

template <CompressorDetector Detector>
void BasicCompressor<Detector>::setEnabled(bool on) noexcept
{
    if (on == isOn)
    {
        return;
    }
    isOn = on;
    fade.setTarget(on ? 1.0f : 0.0f);
}

template <CompressorDetector Detector>
void BasicCompressor<Detector>::setEnabledImmediately(bool on) noexcept
{
    isOn = on;
    fade.setCurrentAndTarget(on ? 1.0f : 0.0f);
    running = running && on;
}

template <CompressorDetector Detector>
bool BasicCompressor<Detector>::enabled() const noexcept
{
    return isOn;
}

template <CompressorDetector Detector>
void BasicCompressor<Detector>::prepare(const ProcessSpec& spec) noexcept
{
    rate = spec.sampleRate;
    numChannels = std::min<std::size_t>(spec.numChannels, 2);
    threshold.setRampTime(compressorRampSeconds);
    threshold.prepare(spec);
    slope.setRampTime(compressorRampSeconds);
    slope.prepare(spec);
    fade.setRampTime(compressorFadeSeconds);
    fade.prepare(spec);
    updatePoles();
    reset();
}

template <CompressorDetector Detector>
void BasicCompressor<Detector>::reset() noexcept
{
    threshold.reset();
    slope.reset();
    fade.reset();
    running = false;
    detector.reset();
}

template <CompressorDetector Detector>
float BasicCompressor<Detector>::gainReductionDb() const noexcept
{
    return detector.reductionDb();
}

template <CompressorDetector Detector>
bool BasicCompressor<Detector>::isAtRest() const noexcept
{
    return (!running && !isOn) || detector.isClear();
}

template <CompressorDetector Detector>
void BasicCompressor<Detector>::updatePoles() noexcept
{
    const float r = rate > 0.0f ? rate : 48000.0f;
    detector.setPoles(compressorPoleFor(attackSeconds, r), compressorPoleFor(releaseSeconds, r));
}

template <CompressorDetector Detector>
void BasicCompressor<Detector>::process(const AudioBlock& block) noexcept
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
        detector.reset(); // switched on: the detector starts empty
        running = true;
    }
    const auto left = block.channel(0);
    const auto right = block.channel(channels > 1 ? 1 : 0);
    for (std::size_t i = 0; i < n; ++i)
    {
        const float gate = fade.next();
        if (!isOn && !(gate > 0.0f))
        {
            // Faded out: stops at its last sample above 0, the ramps with it;
            // the rest of the block is the input.
            running = false;
            return;
        }
        const float t = threshold.next();
        const float s = slope.next();
        if (t > lastThreshold || t < lastThreshold)
        {
            lastThreshold = t;
            quiet = Detector::quietBelow(t);
        }
        const float dryL = left[i];
        const float dryR = channels > 1 ? right[i] : dryL;
        const float d = std::max(std::fabs(dryL), std::fabs(dryR));
        const float g = compressorGainFor(detector.step(d, t, s, quiet));
        left[i] = ((1.0f - gate) * dryL) + (gate * (g * dryL));
        if (channels > 1)
        {
            right[i] = ((1.0f - gate) * dryR) + (gate * (g * dryR));
        }
    }
}

template class BasicCompressor<PeakLogDetector>;

} // namespace anoesis::dsp::effects
