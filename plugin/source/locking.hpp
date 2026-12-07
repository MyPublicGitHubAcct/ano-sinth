// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "session_layout.hpp"

#include <anoesis_interop/anoesis_interop.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace brutalis
{

/// What can be locked (docs/interop/locking.md#as-built): every row; the
/// patch's cells: the preset's modulation menus (the 16 destinations, then
/// the 4 misc sources), then the AmpEnv A/B link's switch
/// (docs/interop/amp-envelope-link.md#as-built), 0 off and 1 on; each part,
/// its 35 rows (its two oscillators, its filter, its amp envelope, its Mix);
/// each panel, the rows and menus that share an ID up to its last '.' (the
/// arpeggiator's steps in `arp`). The link's switch is on no part or panel:
/// it is locked on its own.
inline constexpr std::size_t linkCell = destinationMenus + miscMenus;
inline constexpr std::size_t patchCells = linkCell + 1;

enum class Part : std::uint8_t
{
    a,
    b,
};

/// A row's part; none for the shared panels (the Filter Control,
/// modulation, voicing, the arpeggiator, the effects, Main Volume).
[[nodiscard]] std::optional<Part> partOfRow(std::string_view id) noexcept;
/// A row's or menu's panel: osc.a1, fx.delay, mod.lfo_1, arp.
[[nodiscard]] std::string panelOf(std::string_view id);
/// The other part's row that `row` copies to (osc.a1.volume and
/// osc.b1.volume); none for a row of no part.
[[nodiscard]] std::optional<std::size_t> counterpart(std::size_t row);
/// A patch cell's name in the session: a menu's, or the link's.
[[nodiscard]] std::string cellName(std::size_t cell);

/// Rows by ID, cells by menu name, then the groups: part.a, part.b, and
/// panel.<panel> for each panel in the table's order. Every group name is in
/// the tracked list tests/golden/parameters/lock_names.txt.
[[nodiscard]] const anoesis::interop::LockLayout& lockLayout();

/// The init patch: every row at its default, every menu at None, the link
/// off.
[[nodiscard]] anoesis::interop::Patch initPatch();
/// Copy to Part: `to`'s rows take the other part's values; everything else
/// as `from` (the modulation menus are no part's).
[[nodiscard]] anoesis::interop::Patch copyToPart(const anoesis::interop::Patch& from, Part to);

/// Where locks persist (permanent once released; lock_names.txt): the
/// session's section, its entries the locks' names, each 1.
namespace locking
{
inline constexpr std::string_view section = "locks";
inline constexpr std::string_view partA = "part.a";
inline constexpr std::string_view partB = "part.b";
inline constexpr std::string_view panelPrefix = "panel.";
} // namespace locking

} // namespace brutalis
