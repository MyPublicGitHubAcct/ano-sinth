// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "theme.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

namespace anoesis::gui
{

/// JUCE's own widgets in a theme (docs/gui/design.md#as-built): popup menus
/// (their face, text, highlight and section headings in the theme's fonts,
/// headings underlined in the accent), buttons, text and windows. Set on an
/// editor, it reaches every menu shown for one of its components. The theme
/// must outlive it.
class ThemeLook final : public juce::LookAndFeel_V4
{
public:
    explicit ThemeLook(const Theme& theme);

    [[nodiscard]] const Theme& theme() const noexcept
    {
        return *look;
    }

    juce::Font getPopupMenuFont() override;
    void drawPopupMenuSectionHeader(juce::Graphics& g, const juce::Rectangle<int>& area,
                                    const juce::String& sectionName) override;
    juce::Font getTextButtonFont(juce::TextButton& button, int buttonHeight) override;
    /// An editor's corner (docs/gui/resizing.md#as-built): three rules in
    /// the panel's edge colour, the accent under the mouse.
    void drawCornerResizer(juce::Graphics& g, int w, int h, bool isMouseOver, bool isMouseDragging) override;

private:
    const Theme* look;
};

} // namespace anoesis::gui
