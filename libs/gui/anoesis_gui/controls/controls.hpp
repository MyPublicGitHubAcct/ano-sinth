// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "control.hpp"

#include <cstddef>

namespace anoesis::gui
{

/// A rotary control (docs/gui/design.md#as-built): the caption above, a dial
/// in the theme's shape with its arc (from the centre for a bipolar control:
/// continuous, its default ½), and the value's text below. 64 by 84.
class Knob final : public Control
{
public:
    Knob(ControlTable& table, std::size_t index, const Theme& theme, const Interaction& settings);
    void paint(juce::Graphics& g) override;

protected:
    [[nodiscard]] juce::Point<float> centre() const override;

private:
    [[nodiscard]] juce::Rectangle<float> dialArea() const;
};

/// A vertical slider: the caption, a slot with its thumb, the value. 44 by 140.
class Fader final : public Control
{
public:
    Fader(ControlTable& table, std::size_t index, const Theme& theme, const Interaction& settings);
    void paint(juce::Graphics& g) override;
};

/// A value in a box, stepped by a drag, the wheel, the keys or a click on its
/// arrows (up a step, down a step). 86 by 44.
class Stepper final : public Control
{
public:
    Stepper(ControlTable& table, std::size_t index, const Theme& theme, const Interaction& settings);
    void paint(juce::Graphics& g) override;

protected:
    void clicked(const juce::MouseEvent& e) override;

private:
    [[nodiscard]] juce::Rectangle<float> arrows() const;
};

/// A switch in the theme's shape, flipped by a click. 76 by 26.
class Toggle final : public Control
{
public:
    Toggle(ControlTable& table, std::size_t index, const Theme& theme, const Interaction& settings);
    void paint(juce::Graphics& g) override;
    void activate() override;
};

/// The current entry and a ▼; a click opens a menu of every entry, the
/// current one ticked. 120 by 44.
class MenuButton final : public Control
{
public:
    MenuButton(ControlTable& table, std::size_t index, const Theme& theme, const Interaction& settings);
    void paint(juce::Graphics& g) override;
    /// Opens menu(), which sets the chosen entry through choose().
    void activate() override;

    /// Every step's text, item n + 1 for step n, the shown one ticked; a
    /// step with a new heading (ControlTable::heading) starts a column under
    /// it.
    [[nodiscard]] juce::PopupMenu menu() const;
    /// A menu's answer: item n + 1 sets step n in one gesture; 0 (dismissed)
    /// nothing.
    void choose(int item);
};

/// A few entries side by side, the chosen one lit (M1.11 task 4,
/// docs/gui/layout.md#as-built): a click on another entry chooses it in one
/// gesture; a drag chooses nothing. Segments (Part select, a step page) fill
/// the chosen entry with the accent; tabs (a deck's pages) underline it and
/// may leave room at each entry's left for a control drawn over it. A screen
/// reader reads a group whose value is the chosen entry's text; its press
/// chooses the next, wrapping. 120 by 24.
class Selector final : public Control
{
public:
    enum class Style : std::uint8_t
    {
        segments,
        tabs,
    };

    Selector(ControlTable& table, std::size_t index, const Theme& theme, const Interaction& settings,
             Style style = Style::segments);
    void paint(juce::Graphics& g) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void activate() override;

    /// The room at each entry's left that isn't the entry's (0 by default).
    void setLeading(int px);
    /// The entry shown chosen.
    [[nodiscard]] int chosen() const noexcept;
    /// Entry i's area: an equal share of the width, less the leading room.
    [[nodiscard]] juce::Rectangle<int> entryArea(int entry) const;

protected:
    void clicked(const juce::MouseEvent& e) override;

private:
    Style look;
    int leading = 0;
};

} // namespace anoesis::gui
