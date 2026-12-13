// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "key_queue.hpp"

#include <algorithm>
#include <array>

namespace anoesis::interop
{

namespace
{

std::uint8_t channelBits(int channel) noexcept
{
    return static_cast<std::uint8_t>(std::clamp(channel, 1, 16) - 1);
}

std::uint8_t noteBits(int note) noexcept
{
    return static_cast<std::uint8_t>(std::clamp(note, 0, 127));
}

} // namespace

// AbstractFifo keeps one slot empty, so `capacity` messages take one more.
KeyQueue::KeyQueue(int capacity)
    : fifo(std::max(capacity, 1) + 1), slots(static_cast<std::size_t>(std::max(capacity, 1) + 1))
{
    held.reserve(128);
}

bool KeyQueue::press(int note, float velocity, int channel)
{
    // A release still kept would reach the block after this press, and
    // silence it: the press waits for the room the releases need.
    if (!held.empty())
    {
        return false;
    }
    const auto v = static_cast<std::uint8_t>(std::clamp(juce::roundToInt(velocity * 127.0f), 1, 127));
    return push(
        {.status = static_cast<std::uint8_t>(0x90U | channelBits(channel)), .data1 = noteBits(note), .data2 = v});
}

void KeyQueue::release(int note, int channel)
{
    const Message off{.status = static_cast<std::uint8_t>(0x80U | channelBits(channel)), .data1 = noteBits(note)};
    if (!held.empty() || !push(off))
    {
        held.push_back(off);
    }
}

void KeyQueue::retry()
{
    // In order: a release kept stays behind any kept before it.
    std::size_t sent = 0;
    while (sent < held.size() && push(held[sent]))
    {
        ++sent;
    }
    held.erase(held.begin(), held.begin() + static_cast<std::ptrdiff_t>(sent));
}

bool KeyQueue::push(Message m) noexcept
{
    const auto scope = fifo.write(1);
    if (scope.blockSize1 == 0)
    {
        return false;
    }
    slots[static_cast<std::size_t>(scope.startIndex1)] = m;
    return true;
}

void KeyQueue::drain(juce::MidiBuffer& midi) noexcept
{
    const auto scope = fifo.read(fifo.getNumReady());
    const auto add = [&](int start, int count)
    {
        for (int i = start; i < start + count; ++i)
        {
            const Message& m = slots[static_cast<std::size_t>(i)];
            const std::array<std::uint8_t, 3> bytes{m.status, m.data1, m.data2};
            (void)midi.addEvent(bytes.data(), 3, 0);
        }
    };
    add(scope.startIndex1, scope.blockSize1);
    add(scope.startIndex2, scope.blockSize2);
}

void WheelState::setBend(int value14) noexcept
{
    bend.store(static_cast<std::uint32_t>(std::clamp(value14, 0, 16383)), std::memory_order_relaxed);
    moved.fetch_or(bendMoved, std::memory_order_release);
}

void WheelState::setMod(int value7) noexcept
{
    mod.store(static_cast<std::uint32_t>(std::clamp(value7, 0, 127)), std::memory_order_relaxed);
    moved.fetch_or(modMoved, std::memory_order_release);
}

void WheelState::drain(juce::MidiBuffer& midi) noexcept
{
    const std::uint32_t m = moved.exchange(0U, std::memory_order_acquire);
    if ((m & bendMoved) != 0U)
    {
        (void)midi.addEvent(juce::MidiMessage::pitchWheel(1, static_cast<int>(bend.load(std::memory_order_relaxed))),
                            0);
    }
    if ((m & modMoved) != 0U)
    {
        (void)midi.addEvent(
            juce::MidiMessage::controllerEvent(1, 1, static_cast<int>(mod.load(std::memory_order_relaxed))), 0);
    }
}

EditorMidi::EditorMidi(int capacity) : queue(capacity)
{
    // A MidiBuffer stores a message as its sample (4 bytes), its size (2) and
    // its bytes (3 for every message here).
    constexpr std::size_t bytesPerMessage = 4 + 2 + 3;
    buffer.ensureSize((static_cast<std::size_t>(std::max(capacity, 1)) + 2U) * bytesPerMessage);
}

const juce::MidiBuffer& EditorMidi::take() noexcept
{
    buffer.clear();
    queue.drain(buffer);
    wheelState.drain(buffer);
    return buffer;
}

} // namespace anoesis::interop
