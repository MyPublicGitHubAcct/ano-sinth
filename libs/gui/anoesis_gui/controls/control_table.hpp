// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <juce_core/juce_core.h>

#include <cstddef>
#include <optional>

namespace anoesis::gui
{

/// The controls an editor shows, by index (docs/gui/editor.md#as-built): for
/// control i, its value, default, steps, text, name and parsing, and the
/// gesture that edits it. One object for every control; a component holds the table and its
/// index. Values are 0–1, as a host sees them.
///
/// The message thread calls everything; value() may read a value another
/// thread sets at any moment (an atomic), so a component reads it on its
/// tick and shows what it read.
class ControlTable
{
public:
    ControlTable() = default;
    ControlTable(const ControlTable&) = delete;
    ControlTable& operator=(const ControlTable&) = delete;
    ControlTable(ControlTable&&) = delete;
    ControlTable& operator=(ControlTable&&) = delete;
    virtual ~ControlTable() = default;

    /// The number of controls.
    [[nodiscard]] virtual std::size_t size() const noexcept = 0;
    /// Control i's value now.
    [[nodiscard]] virtual float value(std::size_t i) const noexcept = 0;
    /// The value a reset sets.
    [[nodiscard]] virtual float defaultValue(std::size_t i) const noexcept = 0;
    /// The number of values it takes, evenly spaced over 0–1 (2 for a
    /// switch); 0 for a continuous control.
    [[nodiscard]] virtual int steps(std::size_t i) const noexcept = 0;
    /// The text for a value of control i, as the host shows it.
    [[nodiscard]] virtual juce::String text(std::size_t i, float value) const = 0;
    /// Its full name, as a screen reader reads it (docs/gui/design.md#as-built):
    /// "Osc A1 Phase", where a panel's caption says "Phase".
    [[nodiscard]] virtual juce::String name(std::size_t i) const = 0;
    /// The value a typed text means (a screen reader's), or none for text the
    /// control can't read.
    [[nodiscard]] virtual std::optional<float> parse(std::size_t i, const juce::String& text) const = 0;
    /// The heading a stepped control's step comes under in its menu (M1.11
    /// task 4): each new heading starts a column. Empty for none, as every
    /// step of a table that doesn't override it.
    [[nodiscard]] virtual juce::String heading(std::size_t /*i*/, int /*step*/) const
    {
        return {};
    }
    /// A gesture: begin(), any number of set(), end(). Every edit is one.
    virtual void begin(std::size_t i) = 0;
    virtual void set(std::size_t i, float value) = 0;
    virtual void end(std::size_t i) = 0;
};

} // namespace anoesis::gui
