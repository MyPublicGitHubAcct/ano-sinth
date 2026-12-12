// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "system_clipboard.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

#include <string>

namespace brutalis
{

void SystemClipboard::put(const std::string& text)
{
    juce::SystemClipboard::copyTextToClipboard(juce::String::fromUTF8(text.data(), static_cast<int>(text.size())));
}

std::string SystemClipboard::get() const
{
    return juce::SystemClipboard::getTextFromClipboard().toStdString();
}

} // namespace brutalis
