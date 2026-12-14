// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "instance_settings.hpp"

#include <anoesis/dsp/modulation/registry.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brutalis
{

/// What the plugin keeps outside its host parameters, cell by cell
/// (docs/interop/session-state.md#as-built): the interface state, the
/// instance's settings, and the preset's menus. Each is a value in the
/// processor's StateCells.
enum class Cell : std::uint8_t
{
    solo = 0,
    partSelect = 1,
    stepPage = 2,
    masterTune = 3,
    drift = 4,
    realtime = 5,
    render = 6,
    destination = 7,     ///< 16 cells: a slot's destination menu (a Destination as a number)
    miscSource = 23,     ///< 4 cells: a misc slot pair's source menu (a Source as a number)
    keyboardHidden = 27, ///< the editor's keyboard and wheels hidden (1) or shown (0)
    scale = 28,          ///< the editor's zoom, 0.75 to 2 (1 is 100 %)
    deckPage = 29,       ///< the editor's deck: the arpeggiator (0) or an effect's page (1 to 7)
    count = 30,
};

inline constexpr std::size_t cellCount = static_cast<std::size_t>(Cell::count);
inline constexpr std::size_t destinationMenus = 16;
inline constexpr std::size_t miscMenus = 4;
/// The editor's deck's pages: the arpeggiator and the seven effects (M1.11
/// task 4, docs/gui/layout.md#as-built).
inline constexpr std::size_t deckPageCount = 8;
/// The misc pairs' first slot: misc menu m feeds slots 8 + 2m and 9 + 2m.
inline constexpr std::size_t firstMiscSlot = 8;
/// The most engine events the cells send in one block.
inline constexpr std::size_t cellEventRoom = 3 + destinationMenus + (2 * miscMenus);

[[nodiscard]] constexpr std::size_t cellIndex(Cell c, std::size_t offset = 0) noexcept
{
    return static_cast<std::size_t>(c) + offset;
}

/// Every cell's value for a new instance: Solo off, part A, the first step
/// page, `settings`, every menu at None, the keyboard shown, the editor at
/// 100 % (the processor then sets the user's default scale).
[[nodiscard]] std::vector<float> initialCells(const InstanceSettings& settings);

/// The session's layout: its root element, version and sections, and the
/// persisted names of what isn't a row. Permanent once released: every name
/// is in the tracked list tests/golden/parameters/session_names.txt.
namespace session
{

inline constexpr std::string_view root = "brutalis_session";
/// 2 since M1.10 task 2: the patch as a preset, the program and the
/// bank. Version 1 (the rows and menus as sections) is still read.
inline constexpr int version = 2;

inline constexpr std::string_view engineSection = "engine";
inline constexpr std::string_view rowsSection = "rows";
inline constexpr std::string_view menusSection = "menus";
inline constexpr std::string_view interfaceSection = "interface";
inline constexpr std::string_view settingsSection = "settings";
/// The bank and the program (M1.10 task 2; docs/interop/banks.md#as-built):
/// the bank file's path as this system wrote it, and the program number from
/// 1. The patch is a preset section (presets::root) since version 2, and the
/// slots this instance changed a bank section (banks::root).
inline constexpr std::string_view programSection = "program";
/// The slots' references that aren't the bank file's presets, as a bank
/// section within it (docs/interop/preset-actions.md#as-built); absent if
/// none. Its name is in tests/golden/parameters/action_names.txt.
inline constexpr std::string_view referencesSection = "references";

inline constexpr std::string_view seedName = "seed";
inline constexpr std::string_view soloName = "ui.solo";
inline constexpr std::string_view partName = "ui.part";
inline constexpr std::string_view pageName = "ui.step_page";
/// The editor's keyboard and wheels hidden: 1, or 0 for shown (M1.11 task 2,
/// docs/gui/design.md#as-built); absent in sessions before it, which show it.
inline constexpr std::string_view keyboardName = "ui.keyboard_hidden";
/// The editor's zoom, 1 for 100 % (M1.11 task 3, docs/gui/resizing.md#as-built);
/// absent in sessions before it, which open at the user's default.
inline constexpr std::string_view scaleName = "ui.scale";
/// The editor's deck's page, 0 to 7 (M1.11 task 4, docs/gui/layout.md#as-built);
/// absent in sessions before it, which show the first.
inline constexpr std::string_view deckPageName = "ui.page";
inline constexpr std::string_view tuneName = "settings.master_tune";
inline constexpr std::string_view driftName = "settings.drift";
inline constexpr std::string_view realtimeName = "settings.oversampling.realtime";
inline constexpr std::string_view renderName = "settings.oversampling.render";
inline constexpr std::string_view bankFileName = "bank_file";
inline constexpr std::string_view programNumberName = "number";
/// The factory bank's version, for an instance on it (no bank file).
inline constexpr std::string_view factoryBankName = "factory_bank";
/// The AmpEnv A/B link's switch, a patch cell saved among the menus as
/// linkOn or linkOff (docs/interop/amp-envelope-link.md#as-built).
inline constexpr std::string_view linkName = "amp_env.link";
inline constexpr std::string_view linkOn = "on";
inline constexpr std::string_view linkOff = "off";

/// A slot's destination menu, as the table names the slot's amounts:
/// mod.lfo_1.destination_1 for mod.lfo_1.amount_1.
[[nodiscard]] std::string destinationName(std::size_t slot);
/// A misc pair's source menu: mod.misc_1a.source.
[[nodiscard]] std::string miscSourceName(std::size_t misc);

/// Every persisted name but the rows' (which are the parameter IDs): section,
/// name.
[[nodiscard]] std::vector<std::pair<std::string, std::string>> names();

/// A seed as text (hexadecimal), and back; none for text that isn't one.
[[nodiscard]] std::string seedText(std::uint64_t seed);
[[nodiscard]] std::optional<std::uint64_t> seedOf(std::string_view text);

} // namespace session

} // namespace brutalis
