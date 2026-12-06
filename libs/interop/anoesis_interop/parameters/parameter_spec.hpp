// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <cstdint>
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
};

/// The spacing of the row's legal values: 0 for a continuous row.
[[nodiscard]] float intervalOf(const ParameterSpec& row) noexcept;

/// A normalised value (0 to 1) as the row's value, snapped to its steps as
/// JUCE's NormalisableRange::snapToLegalValue() does.
[[nodiscard]] float denormalise(const ParameterSpec& row, float normalised) noexcept;

/// The row's value as a normalised value, clamped to 0 to 1.
[[nodiscard]] float normalise(const ParameterSpec& row, float value) noexcept;

/// True for a permanent ID's form: one or more sections of `a-z`, `0-9` and
/// `_`, joined by single dots, starting with a letter.
[[nodiscard]] bool isValidParameterId(std::string_view id) noexcept;

} // namespace anoesis::interop
