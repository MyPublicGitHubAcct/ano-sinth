// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "read_only_text.hpp"

#include <utility>

namespace anoesis::gui
{

namespace
{

class ReadOnlyText final : public juce::AccessibilityTextValueInterface
{
public:
    explicit ReadOnlyText(std::function<juce::String()> t) : text(std::move(t)) {}

    [[nodiscard]] bool isReadOnly() const override
    {
        return true;
    }
    [[nodiscard]] juce::String getCurrentValueAsString() const override
    {
        return text();
    }
    void setValueAsString(const juce::String& /*newValue*/) override {}

private:
    std::function<juce::String()> text;
};

} // namespace

std::unique_ptr<juce::AccessibilityHandler> readOnlyTextHandler(juce::Component& component,
                                                                std::function<juce::String()> text)
{
    return std::make_unique<juce::AccessibilityHandler>(
        component, juce::AccessibilityRole::staticText, juce::AccessibilityActions{},
        juce::AccessibilityHandler::Interfaces{std::make_unique<ReadOnlyText>(std::move(text))});
}

} // namespace anoesis::gui
