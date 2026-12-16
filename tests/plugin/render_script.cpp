// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "render_script.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>

namespace anoesis::test::script
{

namespace
{

void addNotes(Script& s)
{
    const std::array keys{48, 55, 60, 64, 67};
    for (std::size_t i = 0; i < keys.size(); ++i)
    {
        const int at = 100 + (static_cast<int>(i) * 977);
        s.midi.addEvent(juce::MidiMessage::noteOn(1, keys[i], static_cast<juce::uint8>(90)), at);
        s.midi.addEvent(juce::MidiMessage::noteOff(1, keys[i]), at + 6000);
    }
    s.midi.addEvent(juce::MidiMessage::pitchWheel(1, 12000), 3001);
    s.midi.addEvent(juce::MidiMessage::controllerEvent(1, 1, 90), 4001);
}

} // namespace

Script busyScript(std::size_t rows, int ccPerBurst)
{
    Script s;
    addNotes(s);
    for (int c = 0; c < ccPerBurst; ++c)
    {
        const int at = 5000 + (c % 3);
        if (c % 4 == 3)
        {
            const int key = 36 + (c % 48);
            s.midi.addEvent(juce::MidiMessage::noteOn(1, key, static_cast<juce::uint8>(80)), at);
            s.midi.addEvent(juce::MidiMessage::noteOff(1, key), at + 2000);
        }
        else
        {
            s.midi.addEvent(juce::MidiMessage::controllerEvent(1, 1, c % 128), at);
        }
    }
    for (std::size_t r = 0; r < rows; ++r)
    {
        s.changes.push_back({.sample = 1500 + (static_cast<int>(r) * 1100), .row = r, .normalised = 0.3f});
    }
    return s;
}

Script sweepScript(std::span<const float> startValues)
{
    Script s;
    addNotes(s);
    constexpr int first = 200;
    constexpr int tail = 2400; // the last change's effect, rendered
    constexpr int changesPerRow = 12;
    const auto changes = std::max(1, static_cast<int>(startValues.size()) * changesPerRow);
    const int every = std::clamp((length - first - tail) / changes, 1, 97);
    int at = first;
    for (std::size_t r = 0; r < startValues.size(); ++r)
    {
        for (int step = 0; step <= 10; ++step)
        {
            s.changes.push_back({.sample = at, .row = r, .normalised = static_cast<float>(step) / 10.0f});
            at += every;
        }
        s.changes.push_back({.sample = at, .row = r, .normalised = startValues[r]});
        at += every;
    }
    return s;
}

std::size_t differing(std::span<const float> a, std::span<const float> b)
{
    std::size_t d = 0;
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i)
    {
        d += std::bit_cast<std::uint32_t>(a[i]) == std::bit_cast<std::uint32_t>(b[i]) ? 0U : 1U;
    }
    return d + std::max(a.size(), b.size()) - std::min(a.size(), b.size());
}

float peak(std::span<const float> a)
{
    float p = 0.0f;
    for (const float v : a)
    {
        p = std::max(p, std::abs(v));
    }
    return p;
}

} // namespace anoesis::test::script
