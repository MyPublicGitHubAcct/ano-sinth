// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "plugin_processor.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace brutalis
{

/// The settings page's controls (M1.11 task 5, docs/gui/browser.md#as-built).
enum class Setting : std::uint8_t
{
    tuning,
    drift,
    realtime,
    render,
    respondToCcs,
    pickup,
    programChanges,
    bankSelect,
    cutoffInHz,
};
inline constexpr std::size_t settingCount = 9;

/// The settings as a control table: master tuning (400-480 Hz), drift (0-10
/// cents), the two oversampling factors (1-16x), the four MIDI switches and
/// cutoff in Hz, each set through the processor or its store. A factor is
/// applied at its gesture's end, so a drag across the steps rebuilds the
/// engine once.
class SettingsTable final : public anoesis::gui::ControlTable
{
public:
    explicit SettingsTable(PluginProcessor& p) : processor(&p) {}

    [[nodiscard]] std::size_t size() const noexcept override
    {
        return settingCount;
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

    /// Engine rebuilds the table asked for (a factor changed).
    [[nodiscard]] std::size_t applied() const noexcept
    {
        return factorChanges;
    }

private:
    void apply(std::size_t i, float value);

    PluginProcessor* processor;
    std::optional<float> pending; ///< a factor's value during its drag
    std::size_t factorChanges = 0;
};

/// MENU ▸ Settings...: a page over the panels, in four columns: this
/// instance's settings (tuning, drift, the two factors, Save as Default),
/// MIDI's (the four switches, Reset Learned CCs), the files' (the content
/// folder, the default bank) and the display's (cutoff in Hz). Done closes
/// it.
class SettingsPage final : public juce::Component
{
public:
    SettingsPage(PluginProcessor& p, anoesis::gui::Asker& asker, const anoesis::gui::Theme& theme);

    [[nodiscard]] anoesis::gui::Control& control(Setting s) const;
    /// The button of that text; null if none.
    [[nodiscard]] juce::TextButton* button(const juce::String& text) const;
    [[nodiscard]] SettingsTable& table() noexcept
    {
        return settings;
    }
    /// Reads every control; true if one changed.
    bool update();

    std::function<void()> onDone;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    PluginProcessor* processor;
    anoesis::gui::Asker* ask;
    const anoesis::gui::Theme* look;
    SettingsTable settings;
    std::vector<std::unique_ptr<anoesis::gui::Control>> controls;
    std::vector<std::unique_ptr<juce::TextButton>> buttons;
};

} // namespace brutalis
