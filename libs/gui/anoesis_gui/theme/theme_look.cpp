// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "theme_look.hpp"

#include <algorithm>

namespace anoesis::gui
{

ThemeLook::ThemeLook(const Theme& theme) : look(&theme)
{
    const auto& c = theme.colour;
    // The popup's face is the knobs' (white on a light theme); a dark theme's
    // menus are a shade above its panels.
    const auto face = luminance(c.panel) < 0.2 ? c.panel.brighter(0.1f) : c.knobBody;

    setColour(juce::PopupMenu::backgroundColourId, face);
    setColour(juce::PopupMenu::textColourId, c.value);
    setColour(juce::PopupMenu::headerTextColourId, c.heading);
    setColour(juce::PopupMenu::highlightedBackgroundColourId, c.accent);
    setColour(juce::PopupMenu::highlightedTextColourId, c.onAccent);

    setColour(juce::TooltipWindow::backgroundColourId, c.lcdBack);
    setColour(juce::TooltipWindow::textColourId, c.lcdText);
    setColour(juce::TooltipWindow::outlineColourId, c.panelEdge);

    setColour(juce::ResizableWindow::backgroundColourId, c.background);
    setColour(juce::DocumentWindow::textColourId, c.heading);

    setColour(juce::TextButton::buttonColourId, c.knobBody);
    setColour(juce::TextButton::buttonOnColourId, c.accent);
    setColour(juce::TextButton::textColourOffId, c.value);
    setColour(juce::TextButton::textColourOnId, c.onAccent);
    setColour(juce::ComboBox::outlineColourId, c.panelEdge);

    setColour(juce::Label::textColourId, c.label);
    setColour(juce::TextEditor::backgroundColourId, c.lcdBack);
    setColour(juce::TextEditor::textColourId, c.lcdText);
    setColour(juce::TextEditor::highlightColourId, c.lcdSelect);
    setColour(juce::TextEditor::highlightedTextColourId, c.lcdSelectText);
    setColour(juce::TextEditor::outlineColourId, c.panelEdge);
    setColour(juce::TextEditor::focusedOutlineColourId, c.focus);
    setColour(juce::CaretComponent::caretColourId, c.lcdText);
    setColour(juce::ScrollBar::thumbColourId, c.track);
}

juce::Font ThemeLook::getPopupMenuFont()
{
    return look->valueFont().withHeight(look->size.valueText + 2.0f);
}

void ThemeLook::drawPopupMenuSectionHeader(juce::Graphics& g, const juce::Rectangle<int>& area,
                                           const juce::String& sectionName)
{
    const auto& c = look->colour;
    const auto text = area.reduced(12, 0).withTrimmedBottom(3);
    g.setFont(look->headingFont());
    g.setColour(c.heading);
    g.drawFittedText(look->caption(sectionName), text, juce::Justification::bottomLeft, 1);
    g.setColour(c.accent);
    g.fillRect(juce::Rectangle<float>(static_cast<float>(text.getX()), static_cast<float>(area.getBottom()) - 2.0f,
                                      static_cast<float>(text.getWidth()), 1.5f));
}

void ThemeLook::drawCornerResizer(juce::Graphics& g, int w, int h, bool isMouseOver, bool isMouseDragging)
{
    const auto width = static_cast<float>(w);
    const auto height = static_cast<float>(h);
    const float thickness = std::max(1.5f, std::min(width, height) * 0.075f);
    g.setColour((isMouseOver || isMouseDragging) ? look->colour.accent : look->colour.panelEdge);
    for (int i = 1; i <= 3; ++i)
    {
        const float f = 0.25f * static_cast<float>(i);
        g.drawLine(width * f, height, width, height * f, thickness);
    }
}

void ThemeLook::drawTooltip(juce::Graphics& g, const juce::String& text, int width, int height)
{
    g.fillAll(findColour(juce::TooltipWindow::backgroundColourId));
    juce::LookAndFeel_V4::drawTooltip(g, text, width, height);
}

juce::Font ThemeLook::getTextButtonFont(juce::TextButton& /*button*/, int buttonHeight)
{
    return look->captionFont().withHeight(std::min(look->size.caption, static_cast<float>(buttonHeight) * 0.6f));
}

} // namespace anoesis::gui
