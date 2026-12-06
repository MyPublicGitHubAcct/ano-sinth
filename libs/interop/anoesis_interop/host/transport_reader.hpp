// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <cstddef>
#include <cstdint>
#include <optional>

namespace anoesis::interop
{

/// What the host's transport did since the last block.
struct TransportEvents
{
    bool start = false;  ///< stopped to playing
    bool stop = false;   ///< playing to stopped
    bool loop = false;   ///< a jump while playing to the loop's start, the host looping
    bool locate = false; ///< any other jump while playing
};

/// The host's time, read once a block from its play head
/// (docs/interop/host-bridge.md#as-built): the transport's events, and the
/// tempo to send when it changed. One thread (the audio thread); allocates
/// nothing.
class TransportReader
{
public:
    /// The host's play head, read once (AU's calls the host each time):
    /// nothing when there is no play head or it reports nothing.
    [[nodiscard]] static std::optional<juce::AudioPlayHead::PositionInfo> position(juce::AudioPlayHead* head);

    /// Starts over (prepareToPlay()): stopped, no position, no tempo sent.
    void restart() noexcept;

    /// The block of `n` samples at `sampleRate`: what the transport did
    /// before it. A position that doesn't follow on from the last block's is
    /// a jump; one within half a sample of the host's loop start, the host
    /// looping, is a loop.
    [[nodiscard]] TransportEvents read(const std::optional<juce::AudioPlayHead::PositionInfo>& position,
                                       double sampleRate, std::size_t n) noexcept;

    /// The tempo to send for the block: the reported one when it differs
    /// (bitwise) from the last sent, or none has been sent since restart()
    /// or forgetTempo(). A report of 0 or NaN goes too: the engine ignores it
    /// and keeps its last tempo. No report, nothing.
    [[nodiscard]] std::optional<double>
    tempo(const std::optional<juce::AudioPlayHead::PositionInfo>& position) noexcept;

    /// The engine forgot the tempo (its prepare() or reset() puts it back to
    /// 120 BPM): the next report is sent whatever it is.
    void forgetTempo() noexcept
    {
        hasLastBpm = false;
    }

    /// Whether the host played in the last block read.
    [[nodiscard]] bool playing() const noexcept
    {
        return wasPlaying;
    }

private:
    bool wasPlaying = false;
    std::optional<std::int64_t> expectedTime; ///< where the next block starts, while playing
    double lastBpm = 0.0;
    bool hasLastBpm = false;
};

} // namespace anoesis::interop
