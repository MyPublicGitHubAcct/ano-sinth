// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "../refresh/refresher.hpp"
#include "control_table.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>

namespace anoesis::gui
{

/// A rotary control on one control of a table (docs/gui/editor.md#as-built).
/// A placeholder until the visual design (M1.11 task 2): an arc, a pointer
/// and the value's text. A vertical drag opens a gesture on the press, sets
/// values as it moves (`dragPixels` for the whole range, a stepped control's
/// value on its nearest step) and closes it on the release; a double-click
/// sets the default in a gesture of its own. It shows the value its last
/// update() read.
class Knob final : public LiveComponent
{
public:
    /// The drag's pixels for the whole range.
    static constexpr float dragPixels = 200.0f;

    Knob(ControlTable& table, std::size_t index);

    [[nodiscard]] std::size_t index() const noexcept
    {
        return control;
    }
    /// The value it shows.
    [[nodiscard]] float shown() const noexcept
    {
        return shownValue;
    }

    bool update() override;
    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;

private:
    ControlTable* table;
    std::size_t control;
    float shownValue = 0.0f;
    float pressValue = 0.0f;
    bool dragging = false;
};

} // namespace anoesis::gui
