// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>

namespace anoesis::gui
{

/// A drawn area that a click presses (M1.11 task 5,
/// docs/gui/browser.md#as-built): a browser's arrow, a program's row, a
/// sub-bank's tab. Its drawing is a function of its owner's state; a left
/// click calls onPress, a right-click (or Ctrl-click on macOS) onMenu, read
/// on the press as the controls read it. A screen reader reaches it as a
/// button named by its title, pressed by its press action.
class Tile final : public juce::Component
{
public:
    explicit Tile(const juce::String& title);

    std::function<void(juce::Graphics&, juce::Rectangle<float>)> draw;
    std::function<void()> onPress;
    std::function<void()> onMenu;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    /// JUCE's getAccessibilityHandler() gives none to a component with no
    /// window, so a headless test calls this.
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    bool menuPress = false;
};

} // namespace anoesis::gui
