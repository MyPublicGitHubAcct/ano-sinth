// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace anoesis::interop
{

/// What kind of control a host parameter is, which decides its steps, its
/// text and how JUCE's wrappers present it.
enum class ParameterKind : std::uint8_t
{
    continuous, ///< a float over [minimum, maximum]
    stepped,    ///< `steps` values, evenly spaced from minimum to maximum
    toggle,     ///< off (0) or on (1)
    choice,     ///< `steps` entries, 0 to steps - 1
};

/// Every row's current value, in its own range, for a row's text and parsing
/// (a synced knob's text follows a Sync switch). ParameterBinding is one.
class RowValues
{
public:
    RowValues() = default;
    RowValues(const RowValues&) = delete;
    RowValues& operator=(const RowValues&) = delete;
    RowValues(RowValues&&) = delete;
    RowValues& operator=(RowValues&&) = delete;
    virtual ~RowValues() = default;

    /// Any thread.
    [[nodiscard]] virtual float rowValue(std::size_t row) const noexcept = 0;
};

/// One host parameter as a plugin's table describes it
/// (docs/interop/parameters.md). Values are in the row's own range (the
/// knob's units); the plugin's law takes them on to whatever its engine uses.
struct ParameterSpec
{
    /// Permanent once released: `a-z`, `0-9`, `.` and `_`, dotted by section
    /// (isValidParameterId()).
    std::string id;
    std::string name;
    ParameterKind kind = ParameterKind::continuous;
    float minimum = 0.0f;
    float maximum = 1.0f;
    float defaultValue = 0.0f; ///< in the row's range
    int steps = 0;             ///< stepped and choice rows
    /// AU's version hint: 1 for the first release, higher for each later batch.
    int versionHint = 1;
    /// Choice rows: each entry's text (empty: the entry's number).
    std::vector<std::string> labels;
    /// The row's own text for its value (in its range), which may read other
    /// rows; empty for its kind's: two decimals, On and Off, a choice's label.
    /// Called on any thread, never by the audio thread's processing.
    std::function<std::string(float value, const RowValues& rows)> text;
    /// The row's own parsing of a host's text to its value, or nothing for
    /// text it can't read (the parameter then keeps its value); empty for its
    /// kind's.
    std::function<std::optional<float>(std::string_view text, const RowValues& rows)> parse;
};

/// What converting a row's values reads of it: its kind, range, default and
/// steps. Trivially copyable, with no container, so the audio thread can make
/// one as it goes; a ParameterSpec's strings and labels would be containers,
/// which MSVC's debug library allocates for even when empty.
struct ParameterRange
{
    ParameterKind kind = ParameterKind::continuous;
    float minimum = 0.0f;
    float maximum = 1.0f;
    float defaultValue = 0.0f; ///< in the row's range
    int steps = 0;             ///< stepped and choice rows
};

/// The spec's ParameterRange.
[[nodiscard]] constexpr ParameterRange rangeOf(const ParameterSpec& row) noexcept
{
    return {
        .kind = row.kind,
        .minimum = row.minimum,
        .maximum = row.maximum,
        .defaultValue = row.defaultValue,
        .steps = row.steps,
    };
}

/// The spacing of the row's legal values: 0 for a continuous row.
[[nodiscard]] float intervalOf(const ParameterRange& row) noexcept;
[[nodiscard]] float intervalOf(const ParameterSpec& row) noexcept;

/// A normalised value (0 to 1) as the row's value, snapped to its steps as
/// JUCE's NormalisableRange::snapToLegalValue() does.
[[nodiscard]] float denormalise(const ParameterRange& row, float normalised) noexcept;
[[nodiscard]] float denormalise(const ParameterSpec& row, float normalised) noexcept;

/// The row's value as a normalised value, clamped to 0 to 1.
[[nodiscard]] float normalise(const ParameterRange& row, float value) noexcept;
[[nodiscard]] float normalise(const ParameterSpec& row, float value) noexcept;

/// The row's value at a host value, as an engine takes it
/// (docs/interop/session-state.md#as-built): the default itself at the
/// default's host value, else denormalise(). A default off the host's grid
/// (10 on 0 to 15) comes back from its host value a rounding off, so without
/// this a host or a session setting a row to its default would put the
/// engine a rounding away from it.
[[nodiscard]] float valueAt(const ParameterRange& row, float normalised) noexcept;
[[nodiscard]] float valueAt(const ParameterSpec& row, float normalised) noexcept;

/// True for a permanent ID's form: one or more sections of `a-z`, `0-9` and
/// `_`, joined by single dots, starting with a letter.
[[nodiscard]] bool isValidParameterId(std::string_view id) noexcept;

} // namespace anoesis::interop
