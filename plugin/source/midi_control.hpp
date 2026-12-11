// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis_interop/anoesis_interop.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace brutalis::midi
{

/// MIDI control as decided (docs/interop/midi-control.md#as-built): what a CC
/// can drive besides a row (a row is its index in parameterTable().rows).
enum class Target : std::int8_t
{
    none = -1,
    bend = -2,            ///< the pitch bend, centred (64 is the bend at rest)
    program = -3,         ///< a program change with the CC's value (docs/interop/program-change.md#as-built)
    bank = -4,            ///< a bank select, the CC's value the sub-bank
    programNext = -5,     ///< the next program, when the CC rises to 64 or above
    programPrevious = -6, ///< the previous program, likewise
};

[[nodiscard]] constexpr std::int32_t targetNumber(Target t) noexcept
{
    return static_cast<std::int32_t>(t);
}

/// The CCs the engine reads itself (the wheel, the hold pedal, All Sound Off,
/// Reset All Controllers, All Notes Off): never mapped, never learned.
inline constexpr std::array<int, 5> engineCcs{1, 64, 120, 121, 123};

/// One entry of the default map: the manual's (pp. 31-32), less the three
/// CCs the engine reads.
struct DefaultCc
{
    int cc = 0;
    std::string_view id; ///< the row's parameter ID
};

/// The default map, in CC order: 77 knobs. Tracked in
/// tests/golden/parameters/default_ccs.txt.
[[nodiscard]] std::span<const DefaultCc> defaultCcs() noexcept;

/// `map` set to the default map.
void assignDefaults(anoesis::interop::CcMap& map);

/// A target's name in the saved map: a row's ID, or "bend", "program",
/// "bank", "program_next", "program_previous"; empty for none or a number
/// that is neither.
[[nodiscard]] std::string targetName(std::int32_t target);
/// The target a name gives, or none.
[[nodiscard]] std::optional<std::int32_t> targetOf(std::string_view name);

/// The map as the settings file holds it ("cc=name;..."), and back. A load
/// skips what it doesn't know (returned: the entries skipped).
[[nodiscard]] std::string mapText(const anoesis::interop::CcMap& map);
std::size_t loadMapText(anoesis::interop::CcMap& map, std::string_view text);

} // namespace brutalis::midi
