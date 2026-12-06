// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Scripts of host changes and MIDI, rendered through a processor at a host
// block (M1.9 task 1): shared by the stage-1 prototype's tests and the
// plugin's.

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <cstddef>
#include <span>
#include <vector>

namespace anoesis::test::script
{

inline constexpr double rate = 48000.0;
inline constexpr int length = 24000;

/// A host change: row, normalised value, at a sample (applied by the host
/// before the block that contains it).
struct HostChange
{
    int sample = 0;
    std::size_t row = 0;
    float normalised = 0.0f;
};

struct Script
{
    juce::MidiBuffer midi;
    std::vector<HostChange> changes;
};

/// Notes, a chord, CCs and the bend, and a change to each of `rows` rows,
/// with a long silence at the end; `ccPerBurst` events more in one burst (the
/// wheel, and every fourth a short note, so an event that is lost is heard).
[[nodiscard]] Script busyScript(std::size_t rows, int ccPerBurst = 0);

/// busyScript's notes, with every row stepped through 0, 0.1, ... 1 and back
/// to its value at the start, one change every 97 samples, or closer when
/// that many rows wouldn't fit (every change inside the render, with time
/// after the last to hear it).
[[nodiscard]] Script sweepScript(std::span<const float> startValues);

/// The output, interleaved, of a script through a processor at a host block,
/// prepared for `announced`.
template <typename P>
std::vector<float> render(P& p, const Script& s, int block, int announced)
{
    p.setRateAndBufferSizeDetails(rate, announced);
    p.prepareToPlay(rate, announced);
    std::vector<float> out;
    out.reserve(static_cast<std::size_t>(length) * 2);
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer midi;
    for (int start = 0; start < length; start += block)
    {
        const int n = std::min(block, length - start);
        buffer.setSize(2, n, false, false, true);
        for (const auto& c : s.changes)
        {
            if (c.sample >= start && c.sample < start + n)
            {
                p.parameter(c.row).setValueNotifyingHost(c.normalised);
            }
        }
        midi.clear();
        midi.addEvents(s.midi, start, n, -start);
        p.processBlock(buffer, midi);
        for (int i = 0; i < n; ++i)
        {
            out.push_back(buffer.getSample(0, i));
            out.push_back(buffer.getSample(1, i));
        }
    }
    return out;
}

/// Samples that differ in any bit, and any difference in length.
[[nodiscard]] std::size_t differing(std::span<const float> a, std::span<const float> b);
[[nodiscard]] float peak(std::span<const float> a);

} // namespace anoesis::test::script
