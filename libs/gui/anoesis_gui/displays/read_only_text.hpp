// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>

namespace anoesis::gui
{

/// A display's handler for a screen reader (M1.12 task 3,
/// docs/plugin/platforms-and-window.md#as-built): static text, its title the
/// component's, its value what `text` returns whenever the reader asks,
/// read-only. `text` must live as long as the component.
[[nodiscard]] std::unique_ptr<juce::AccessibilityHandler> readOnlyTextHandler(juce::Component& component,
                                                                              std::function<juce::String()> text);

} // namespace anoesis::gui
