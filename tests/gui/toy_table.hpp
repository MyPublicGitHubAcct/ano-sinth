// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

// A toy control table for libs/gui's tests (M1.11 task 2): six controls of
// each kind, values a "host" sets at any moment, and a log of every gesture
// call in order.

#include <anoesis_gui/anoesis_gui.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace anoesis::test::gui_toy
{

struct Call
{
    enum class Kind : std::uint8_t
    {
        begin,
        set,
        end,
    };
    Kind kind = Kind::begin;
    std::size_t index = 0;
    float value = 0.0f;
};

namespace row
{
inline constexpr std::size_t volume = 0;     ///< 0-10, "7.00", default 0.7
inline constexpr std::size_t pan = 1;        ///< -1 to 1, bipolar, default ½
inline constexpr std::size_t octave = 2;     ///< 9 steps, -4 to +4, default ½
inline constexpr std::size_t wave = 3;       ///< 8 entries by name
inline constexpr std::size_t retrig = 4;     ///< a switch, Off
inline constexpr std::size_t filterType = 5; ///< 4 entries, Lowpass
inline constexpr std::size_t count = 6;
} // namespace row

class ToyRows final : public gui::ControlTable
{
public:
    ToyRows() : values{0.7f, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f / 3.0f} {}

    [[nodiscard]] std::size_t size() const noexcept override
    {
        return row::count;
    }
    [[nodiscard]] float value(std::size_t i) const noexcept override
    {
        return values[i];
    }
    [[nodiscard]] float defaultValue(std::size_t i) const noexcept override
    {
        switch (i)
        {
        case row::volume:
            return 0.7f;
        case row::pan:
        case row::octave:
            return 0.5f;
        case row::filterType:
            return 1.0f / 3.0f;
        default:
            return 0.0f;
        }
    }
    [[nodiscard]] int steps(std::size_t i) const noexcept override
    {
        switch (i)
        {
        case row::octave:
            return 9;
        case row::wave:
            return 8;
        case row::retrig:
            return 2;
        case row::filterType:
            return 4;
        default:
            return 0;
        }
    }
    [[nodiscard]] juce::String text(std::size_t i, float v) const override
    {
        switch (i)
        {
        case row::volume:
            return {v * 10.0f, 2};
        case row::pan:
            return {(v * 2.0f) - 1.0f, 2};
        case row::octave:
            return juce::String(juce::roundToInt(v * 8.0f) - 4);
        case row::wave:
            return entries(i)[juce::roundToInt(v * 7.0f)];
        case row::retrig:
            return v >= 0.5f ? "On" : "Off";
        default:
            return entries(i)[juce::roundToInt(v * 3.0f)];
        }
    }
    [[nodiscard]] juce::String name(std::size_t i) const override
    {
        const juce::StringArray names{"Volume", "Pan", "Octave", "Wave", "Retrigger", "Filter Type"};
        return names[static_cast<int>(i)];
    }
    [[nodiscard]] std::optional<float> parse(std::size_t i, const juce::String& t) const override
    {
        const auto s = t.trim();
        const auto list = entries(i);
        if (!list.isEmpty())
        {
            const int at = list.indexOf(s, true);
            if (at < 0)
            {
                return std::nullopt;
            }
            return static_cast<float>(at) / static_cast<float>(list.size() - 1);
        }
        if (!s.containsOnly("0123456789.-+ "))
        {
            return std::nullopt;
        }
        const auto n = s.getFloatValue();
        switch (i)
        {
        case row::volume:
            return std::clamp(n / 10.0f, 0.0f, 1.0f);
        case row::pan:
            return std::clamp((n + 1.0f) * 0.5f, 0.0f, 1.0f);
        default:
            return std::clamp((n + 4.0f) / 8.0f, 0.0f, 1.0f);
        }
    }
    void begin(std::size_t i) override
    {
        log.push_back({.kind = Call::Kind::begin, .index = i, .value = 0.0f});
    }
    void set(std::size_t i, float v) override
    {
        values[i] = v;
        log.push_back({.kind = Call::Kind::set, .index = i, .value = v});
    }
    void end(std::size_t i) override
    {
        log.push_back({.kind = Call::Kind::end, .index = i, .value = 0.0f});
    }

    /// A host's change: no gesture.
    void setFromHost(std::size_t i, float v)
    {
        values[i] = v;
    }

    std::vector<Call> log;

private:
    static juce::StringArray entries(std::size_t i)
    {
        if (i == row::wave)
        {
            return {"Saw", "Sine", "Triangle", "Pulse", "HPulse", "QPulse", "TriSaw", "Noise"};
        }
        if (i == row::filterType)
        {
            return {"Bypass", "Lowpass", "Bandpass", "Highpass"};
        }
        if (i == row::retrig)
        {
            return {"Off", "On"};
        }
        return {};
    }

    std::vector<float> values;
};

/// A light theme of the toy's own, every pair passing AA, in a shape.
inline gui::Theme toyTheme(gui::KnobShape knob = gui::KnobShape::line, gui::SwitchShape toggle = gui::SwitchShape::box)
{
    const auto hex = [](std::uint32_t rgb)
    {
        return juce::Colour(0xff000000U | rgb);
    };
    return {
        .name = "Toy",
        .colour =
            {
                .background = hex(0xdcddd8),
                .panel = hex(0xf5f3ed),
                .panelEdge = hex(0x1b1f23),
                .heading = hex(0x1b1f23),
                .label = hex(0x4b5158),
                .value = hex(0x1b1f23),
                .accent = hex(0x1f5bc4),
                .onAccent = hex(0xffffff),
                .track = hex(0xc5c9cd),
                .knobBody = hex(0xffffff),
                .knobEdge = hex(0x1b1f23),
                .pointer = hex(0x1b1f23),
                .focus = hex(0xd2421a),
                .lcdBack = hex(0xffffff),
                .lcdText = hex(0x1b1f23),
                .lcdDim = hex(0x5a6168),
                .lcdSelect = hex(0x1f5bc4),
                .lcdSelectText = hex(0xffffff),
                .meterLow = hex(0x1b1f23),
                .meterHigh = hex(0x1f5bc4),
                .meterOver = hex(0xd2421a),
                .keyWhite = hex(0xffffff),
                .keyBlack = hex(0x1b1f23),
                .keyDown = hex(0x2f6fd8),
                .wheel = hex(0xffffff),
                .wheelRidge = hex(0xc5c9cd),
            },
        .size =
            {
                .corner = 2.0f,
                .rule = 1.25f,
                .arcWidth = 2.0f,
                .caption = 11.5f,
                .valueText = 11.0f,
                .heading = 13.0f,
                .lcdText = 13.0f,
                .upperCase = false,
                .segmentedMeter = false,
            },
        .knob = knob,
        .toggle = toggle,
    };
}

} // namespace anoesis::test::gui_toy
