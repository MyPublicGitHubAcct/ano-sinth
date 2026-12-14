// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "control_table.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>

namespace anoesis::gui
{

/// The interaction's numbers (docs/gui/design.md#as-built). The rules are
/// fixed: the gesture opens on the first move that changes the value; Shift
/// is fine and continues from where the value is; Alt drags by angle;
/// Cmd-click (macOS) or Ctrl-click resets; a right-click (and Ctrl-click on
/// macOS) asks for the menu; a stepped control moves a fixed distance a step.
/// Working values until the demo answers the inventory's UI5-UI13.
struct Interaction
{
    float dragPixels = 250.0f;   ///< a vertical drag's pixels for the whole range
    float fineRatio = 0.1f;      ///< Shift's share of a drag
    float pixelsPerStep = 16.0f; ///< a stepped control's drag
    float wheelNotch = 0.02f;    ///< a wheel's notch, whatever the platform's delta
    float smoothWheel = 0.5f;    ///< a trackpad's delta's share of the range
    float keyStep = 0.01f;       ///< an arrow key
    float keyFineStep = 0.001f;  ///< Shift and an arrow key
};

/// What one control of a table does with the platform's events, apart from
/// any drawing: the values it sets and the gestures around them. Every value
/// it sets is inside a gesture; it never opens one it doesn't fill.
class Gesturer
{
public:
    Gesturer(ControlTable& table, std::size_t index, const Interaction& settings);

    /// A press at a point; `centre` is what an Alt drag turns around.
    void press(juce::Point<float> at, juce::ModifierKeys mods, juce::Point<float> centre);
    void drag(juce::Point<float> at, juce::ModifierKeys mods);
    void release();
    /// The default, in a gesture of its own.
    void doubleClick();
    void wheel(const juce::MouseWheelDetails& w);
    /// An arrow (Shift: fine), Page Up or Down (ten), Home, End, or Delete or
    /// Backspace (the default); false for any other key.
    bool key(const juce::KeyPress& k);
    /// A value in a gesture of its own (a screen reader's, a menu's choice).
    void setInOneGesture(float v);

    /// The last press was a menu click (right-click; Ctrl-click on macOS).
    [[nodiscard]] bool menuRequested() const noexcept
    {
        return menu;
    }
    /// The last press and release changed nothing: a click, to show the value.
    [[nodiscard]] bool clickedToShow() const noexcept
    {
        return shown;
    }
    [[nodiscard]] bool isDragging() const noexcept
    {
        return pressed;
    }

private:
    void send(float v);
    [[nodiscard]] float stepSize() const;

    ControlTable* table;
    std::size_t control;
    Interaction s;
    bool pressed = false;
    bool open = false;
    bool rotary = false;
    bool fine = false;
    bool menu = false;
    bool shown = false;
    float anchorValue = 0.0f;
    float anchorY = 0.0f;
    float lastSent = 0.0f;
    juce::Point<float> dial;
    float wheelCarry = 0.0f;
};

} // namespace anoesis::gui
