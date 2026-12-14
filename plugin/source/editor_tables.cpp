// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "editor_tables.hpp"

#include "editor_layout.hpp"
#include "menu_keys.hpp"
#include "session_layout.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>

namespace brutalis
{

namespace
{

namespace mod = anoesis::dsp::modulation;

/// The sources' names, in the slots' order.
constexpr std::array<std::string_view, 8> sourceNames{
    "Mod Env 1", "Mod Env 2", "LFO 1", "LFO 2", "Misc 1A", "Misc 1B", "Misc 2A", "Misc 2B",
};

float valueOfStep(std::size_t k, std::size_t count) noexcept
{
    return count > 1 ? static_cast<float>(k) / static_cast<float>(count - 1) : 0.0f;
}

std::size_t stepOfValue(float v, std::size_t count) noexcept
{
    if (count <= 1)
    {
        return 0;
    }
    const auto last = static_cast<float>(count - 1);
    return static_cast<std::size_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * last));
}

juce::String labelText(std::string_view label)
{
    if (label == "None")
    {
        return "-";
    }
    return juce::String::fromUTF8(label.data(), static_cast<int>(label.size()));
}

juce::String groupName(menus::MenuGroup g)
{
    switch (g)
    {
    case menus::MenuGroup::oscillators:
        return "Oscillators";
    case menus::MenuGroup::filters:
        return "Filters";
    case menus::MenuGroup::misc:
        return "Misc";
    case menus::MenuGroup::none:
        break;
    }
    return {};
}

/// The parse every menu here shares: an entry's text, ignoring case.
std::optional<float> parseEntry(const anoesis::gui::ControlTable& t, std::size_t i, const juce::String& text)
{
    const auto count = static_cast<std::size_t>(std::max(t.steps(i), 2));
    for (std::size_t k = 0; k < count; ++k)
    {
        const float v = valueOfStep(k, count);
        if (t.text(i, v).equalsIgnoreCase(text.trim()))
        {
            return v;
        }
    }
    return std::nullopt;
}

} // namespace

// ---------------------------------------------------------------------------
// ModMenus

std::size_t ModMenus::size() const noexcept
{
    return destinationMenus + miscMenus;
}

float ModMenus::value(std::size_t i) const noexcept
{
    if (i < destinationMenus)
    {
        return valueOfStep(static_cast<std::size_t>(processor->destination(i)), mod::destinationCount);
    }
    return valueOfStep(static_cast<std::size_t>(processor->miscSource(i - destinationMenus)), mod::sourceCount);
}

float ModMenus::defaultValue(std::size_t /*i*/) const noexcept
{
    return 0.0f;
}

int ModMenus::steps(std::size_t i) const noexcept
{
    return static_cast<int>(i < destinationMenus ? mod::destinationCount : mod::sourceCount);
}

juce::String ModMenus::text(std::size_t i, float value) const
{
    if (i < destinationMenus)
    {
        return labelText(menus::destinationKeys.at(stepOfValue(value, mod::destinationCount)).label);
    }
    return labelText(menus::sourceKeys.at(stepOfValue(value, mod::sourceCount)).label);
}

juce::String ModMenus::heading(std::size_t i, int step) const
{
    if (i >= destinationMenus || step < 0 || static_cast<std::size_t>(step) >= menus::destinationKeys.size())
    {
        return {};
    }
    return groupName(menus::destinationKeys.at(static_cast<std::size_t>(step)).group);
}

juce::String ModMenus::name(std::size_t i) const
{
    if (i < destinationMenus)
    {
        return juce::String(std::string(sourceNames.at(i / 2))) + " Destination " + juce::String((i % 2) + 1);
    }
    return juce::String(std::string(sourceNames.at(4 + i - destinationMenus))) + " Source";
}

std::optional<float> ModMenus::parse(std::size_t i, const juce::String& text) const
{
    return parseEntry(*this, i, text);
}

void ModMenus::begin(std::size_t /*i*/) {}

void ModMenus::set(std::size_t i, float value)
{
    if (i < destinationMenus)
    {
        processor->setDestination(i, static_cast<mod::Destination>(stepOfValue(value, mod::destinationCount)));
        return;
    }
    processor->setMiscSource(i - destinationMenus, static_cast<mod::Source>(stepOfValue(value, mod::sourceCount)));
}

void ModMenus::end(std::size_t /*i*/) {}

// ---------------------------------------------------------------------------
// EditorCells

float EditorCells::value(std::size_t i) const noexcept
{
    switch (static_cast<EditorCell>(i))
    {
    case EditorCell::solo:
        return processor->solo() ? 1.0f : 0.0f;
    case EditorCell::ampLink:
        return processor->ampLink() ? 1.0f : 0.0f;
    case EditorCell::part:
        return static_cast<float>(processor->selectedPart());
    case EditorCell::stepPage:
        return static_cast<float>(processor->stepPage());
    case EditorCell::deckPage:
        return valueOfStep(processor->deckPage(), deckPageCount);
    }
    return 0.0f;
}

float EditorCells::defaultValue(std::size_t /*i*/) const noexcept
{
    return 0.0f;
}

int EditorCells::steps(std::size_t i) const noexcept
{
    return static_cast<EditorCell>(i) == EditorCell::deckPage ? static_cast<int>(deckPageCount) : 2;
}

juce::String EditorCells::text(std::size_t i, float value) const
{
    const bool second = value >= 0.5f;
    switch (static_cast<EditorCell>(i))
    {
    case EditorCell::solo:
    case EditorCell::ampLink:
        return second ? "On" : "Off";
    case EditorCell::part:
        return second ? "B" : "A";
    case EditorCell::stepPage:
        return second ? "9-16" : "1-8";
    case EditorCell::deckPage:
    {
        const auto& pages = layout::editorLayout().pages;
        const auto k = stepOfValue(value, deckPageCount);
        return k < pages.size() ? pages[k] : juce::String();
    }
    }
    return {};
}

juce::String EditorCells::name(std::size_t i) const
{
    switch (static_cast<EditorCell>(i))
    {
    case EditorCell::solo:
        return "Solo";
    case EditorCell::ampLink:
        return "AmpEnv Link";
    case EditorCell::part:
        return "Part Select";
    case EditorCell::stepPage:
        return "Step Page";
    case EditorCell::deckPage:
        return "Page";
    }
    return {};
}

std::optional<float> EditorCells::parse(std::size_t i, const juce::String& text) const
{
    return parseEntry(*this, i, text);
}

void EditorCells::begin(std::size_t /*i*/) {}

void EditorCells::set(std::size_t i, float value)
{
    const bool on = value >= 0.5f;
    switch (static_cast<EditorCell>(i))
    {
    case EditorCell::solo:
        processor->setSolo(on);
        return;
    case EditorCell::ampLink:
        processor->setAmpLink(on);
        return;
    case EditorCell::part:
        processor->selectPart(on ? 1 : 0);
        return;
    case EditorCell::stepPage:
        processor->showStepPage(on ? 1 : 0);
        return;
    case EditorCell::deckPage:
        processor->showDeckPage(stepOfValue(value, deckPageCount));
        return;
    }
}

void EditorCells::end(std::size_t /*i*/) {}

} // namespace brutalis
