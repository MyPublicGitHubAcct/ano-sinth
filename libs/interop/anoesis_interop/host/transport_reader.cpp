// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "transport_reader.hpp"

#include <bit>
#include <cmath>

namespace anoesis::interop
{

std::optional<juce::AudioPlayHead::PositionInfo> TransportReader::position(juce::AudioPlayHead* head)
{
    if (head == nullptr)
    {
        return std::nullopt;
    }
    if (const auto p = head->getPosition())
    {
        return *p;
    }
    return std::nullopt;
}

void TransportReader::restart() noexcept
{
    wasPlaying = false;
    expectedTime.reset();
    hasLastBpm = false;
}

TransportEvents TransportReader::read(const std::optional<juce::AudioPlayHead::PositionInfo>& position,
                                      double sampleRate, std::size_t n) noexcept
{
    const bool playing = position.has_value() && position->getIsPlaying();
    std::optional<std::int64_t> time;
    if (position.has_value())
    {
        if (const auto t = position->getTimeInSamples())
        {
            time = *t;
        }
    }

    TransportEvents events;
    const bool moved = time.has_value() && expectedTime.has_value() && *time != *expectedTime;
    events.start = playing && !wasPlaying;
    events.stop = wasPlaying && !playing;
    const bool jump = playing && wasPlaying && moved;
    bool loop = false;
    if (jump && position->getIsLooping())
    {
        const auto ppq = position->getPpqPosition();
        const auto range = position->getLoopPoints();
        const auto bpm = position->getBpm();
        if (ppq.hasValue() && range.hasValue() && bpm.hasValue() && sampleRate > 0.0)
        {
            // Within half a sample of the loop's start.
            const double halfSample = 0.5 * *bpm / 60.0 / sampleRate;
            loop = std::abs(*ppq - range->ppqStart) <= halfSample;
        }
    }
    events.loop = jump && loop;
    events.locate = jump && !loop;

    wasPlaying = playing;
    expectedTime.reset();
    if (playing && time.has_value())
    {
        expectedTime = *time + static_cast<std::int64_t>(n);
    }
    return events;
}

std::optional<double> TransportReader::tempo(const std::optional<juce::AudioPlayHead::PositionInfo>& position) noexcept
{
    if (!position.has_value())
    {
        return std::nullopt;
    }
    const auto bpm = position->getBpm();
    if (!bpm.hasValue())
    {
        return std::nullopt;
    }
    if (hasLastBpm && std::bit_cast<std::uint64_t>(*bpm) == std::bit_cast<std::uint64_t>(lastBpm))
    {
        return std::nullopt;
    }
    lastBpm = *bpm;
    hasLastBpm = true;
    return *bpm;
}

} // namespace anoesis::interop
