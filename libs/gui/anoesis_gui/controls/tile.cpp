// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "tile.hpp"

#include <utility>

namespace anoesis::gui
{

Tile::Tile(const juce::String& title)
{
    setTitle(title);
    setWantsKeyboardFocus(false);
}

void Tile::paint(juce::Graphics& g)
{
    if (draw)
    {
        draw(g, getLocalBounds().toFloat());
    }
}

void Tile::mouseDown(const juce::MouseEvent& e)
{
    menuPress = e.mods.isPopupMenu();
}

void Tile::mouseUp(const juce::MouseEvent& e)
{
    const bool menu = std::exchange(menuPress, false);
    if (!getLocalBounds().contains(e.getPosition()))
    {
        return;
    }
    if (menu)
    {
        if (onMenu)
        {
            onMenu();
        }
        return;
    }
    if (onPress)
    {
        onPress();
    }
}

std::unique_ptr<juce::AccessibilityHandler> Tile::createAccessibilityHandler()
{
    auto actions = juce::AccessibilityActions().addAction(juce::AccessibilityActionType::press,
                                                          [this]
                                                          {
                                                              if (onPress)
                                                              {
                                                                  onPress();
                                                              }
                                                          });
    if (onMenu)
    {
        actions.addAction(juce::AccessibilityActionType::showMenu, [this] { onMenu(); });
    }
    return std::make_unique<juce::AccessibilityHandler>(*this, juce::AccessibilityRole::button, std::move(actions));
}

} // namespace anoesis::gui
