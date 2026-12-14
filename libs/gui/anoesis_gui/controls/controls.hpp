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

    /// Every step's text, item n + 1 for step n, the shown one ticked.
    [[nodiscard]] juce::PopupMenu menu() const;
    /// A menu's answer: item n + 1 sets step n in one gesture; 0 (dismissed)
    /// nothing.
    void choose(int item);
};

} // namespace anoesis::gui
