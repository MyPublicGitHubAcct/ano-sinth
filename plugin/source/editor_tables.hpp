// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "plugin_processor.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>

namespace brutalis
{

/// The modulation menus as a control table (M1.11 task 4,
/// docs/gui/layout.md#as-built): the 16 slots' destinations, then the four
/// misc pairs' sources, each set through the processor. "None" reads "-";
/// a destination's entries are headed by their group (Oscillators, Filters,
/// Misc), so its popup is three columns (M1.5 task 5's M1).
class ModMenus final : public anoesis::gui::ControlTable
{
public:
    explicit ModMenus(PluginProcessor& p) : processor(&p) {}

    [[nodiscard]] std::size_t size() const noexcept override;
    [[nodiscard]] float value(std::size_t i) const noexcept override;
    [[nodiscard]] float defaultValue(std::size_t i) const noexcept override;
    [[nodiscard]] int steps(std::size_t i) const noexcept override;
    [[nodiscard]] juce::String text(std::size_t i, float value) const override;
    [[nodiscard]] juce::String heading(std::size_t i, int step) const override;
    [[nodiscard]] juce::String name(std::size_t i) const override;
    [[nodiscard]] std::optional<float> parse(std::size_t i, const juce::String& text) const override;
    void begin(std::size_t i) override;
    void set(std::size_t i, float value) override;
    void end(std::size_t i) override;

private:
    PluginProcessor* processor;
};

/// The cells the editor shows as controls, in this order.
enum class EditorCell : std::uint8_t
{
    solo,     ///< a switch
    ampLink,  ///< a switch
    part,     ///< A or B
    stepPage, ///< 1-8 or 9-16
    deckPage, ///< the deck's page (the session's ui.page)
};
inline constexpr std::size_t editorCellCount = 5;

/// Those cells as a control table, each set through the processor.
class EditorCells final : public anoesis::gui::ControlTable
{
public:
    explicit EditorCells(PluginProcessor& p) : processor(&p) {}

    [[nodiscard]] std::size_t size() const noexcept override
    {
        return editorCellCount;
    }
    [[nodiscard]] float value(std::size_t i) const noexcept override;
    [[nodiscard]] float defaultValue(std::size_t i) const noexcept override;
    [[nodiscard]] int steps(std::size_t i) const noexcept override;
    [[nodiscard]] juce::String text(std::size_t i, float value) const override;
    [[nodiscard]] juce::String name(std::size_t i) const override;
    [[nodiscard]] std::optional<float> parse(std::size_t i, const juce::String& text) const override;
    void begin(std::size_t i) override;
    void set(std::size_t i, float value) override;
    void end(std::size_t i) override;

private:
    PluginProcessor* processor;
};

} // namespace brutalis
