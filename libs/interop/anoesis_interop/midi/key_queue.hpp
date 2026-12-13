// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace anoesis::interop
{

/// The notes an on-screen keyboard plays, from the message thread into the
/// audio thread's next block (docs/gui/editor.md#as-built, recommendation 6).
/// A lock-free queue with one writer (the message thread) and one reader (the
/// audio thread), so the audio thread never waits for the GUI.
///
/// A press that finds the queue full is refused: the key isn't shown down,
/// so nothing sticks. A release that finds it full is kept on the writer's
/// side and sent by retry(), the writer's next tick. Allocates only at
/// construction and when a release is kept.
class KeyQueue
{
public:
    static constexpr int defaultCapacity = 256;

    /// Room for `capacity` messages.
    explicit KeyQueue(int capacity = defaultCapacity);

    /// The writer: a note-on, velocity 0–1 sent as 1–127. False if the queue
    /// is full, or a release still waits for room (it would reach the block
    /// after this press and silence it), and the press was refused.
    bool press(int note, float velocity, int channel = 1);
    /// The writer: a note-off, sent now or kept for retry().
    void release(int note, int channel = 1);
    /// The writer's tick: the releases kept, sent while there is room.
    void retry();
    /// The writer: the releases kept.
    [[nodiscard]] std::size_t heldBack() const noexcept
    {
        return held.size();
    }

    /// The reader, at a block's start: every waiting message into `midi` at
    /// sample 0, in the order sent. `midi` must have room for capacity
    /// messages (MidiBuffer::ensureSize), or adding may allocate.
    void drain(juce::MidiBuffer& midi) noexcept;

private:
    struct Message
    {
        std::uint8_t status = 0;
        std::uint8_t data1 = 0;
        std::uint8_t data2 = 0;
    };
    bool push(Message m) noexcept;

    juce::AbstractFifo fifo;
    std::vector<Message> slots;
    std::vector<Message> held; ///< the writer's
};

/// The pitch and mod wheels on screen, as states, not histories (recommendation
/// 7): the writer stores each wheel's last value; the reader sends, at a
/// block's start, one pitch-wheel message and one CC 1 for each wheel moved
/// since its last read, at its last value, on channel 1. Lock-free.
class WheelState
{
public:
    static constexpr int bendCentre = 8192;

    /// The writer: the pitch wheel, 0–16383 (8192 at rest).
    void setBend(int value14) noexcept;
    /// The writer: the mod wheel, 0–127.
    void setMod(int value7) noexcept;

    /// The reader, at a block's start.
    void drain(juce::MidiBuffer& midi) noexcept;

private:
    static constexpr std::uint32_t bendMoved = 1U;
    static constexpr std::uint32_t modMoved = 2U;

    std::atomic<std::uint32_t> bend{static_cast<std::uint32_t>(bendCentre)};
    std::atomic<std::uint32_t> mod{0U};
    std::atomic<std::uint32_t> moved{0U};
};

/// What an editor plays into the audio thread (docs/gui/editor.md#as-built):
/// its keyboard's queue, its wheels' state, and the buffer the audio thread
/// takes them into, with room reserved at construction for a full queue and
/// both wheels, so taking them never allocates.
class EditorMidi
{
public:
    explicit EditorMidi(int capacity = KeyQueue::defaultCapacity);

    /// The writer's (the message thread's).
    [[nodiscard]] KeyQueue& keys() noexcept
    {
        return queue;
    }
    [[nodiscard]] WheelState& wheels() noexcept
    {
        return wheelState;
    }

    /// The reader, at a block's start: the keys' messages in order, then each
    /// wheel moved, all at sample 0. Valid until the next take().
    [[nodiscard]] const juce::MidiBuffer& take() noexcept;

private:
    KeyQueue queue;
    WheelState wheelState;
    juce::MidiBuffer buffer;
};

} // namespace anoesis::interop
