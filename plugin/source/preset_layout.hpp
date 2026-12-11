// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis_interop/anoesis_interop.hpp>

#include <span>
#include <string>
#include <string_view>

/// Brutalis's preset file (M1.10 task 1; docs/interop/preset-format.md#as-built):
/// libs/interop's codec given Brutalis's layout. Its root, format, extension
/// and every name are permanent once released (the tracked list
/// tests/golden/parameters/preset_names.txt), and every format's files load
/// the same in every later build (the corpus tests/golden/presets/).
namespace brutalis::presets
{

inline constexpr std::string_view root = "brutalis_preset";
/// The format this build writes. A change in meaning raises it, with a
/// migration step and a corpus folder of its own.
inline constexpr int format = 1;
inline constexpr std::string_view extension = ".brutalis";
/// A name that leaves nothing for a file name.
inline constexpr std::string_view fallbackName = "Preset";

/// The table's 220 rows, its 18 menus of names by key (menus::menuRowKeys),
/// and the patch's 21 cells by their session names: the 16 destinations and
/// 4 misc sources by key, the AmpEnv link as off or on.
[[nodiscard]] const anoesis::interop::PresetLayout& layout();

/// The steps from each older format, in order. None at format 1.
[[nodiscard]] std::span<const anoesis::interop::PresetMigration> migrations();

/// The AmpEnv link's rule for a load (AL6): with the link on, part B's four
/// amp envelope rows take part A's. Applied to the patch a load builds,
/// before its one load().
[[nodiscard]] anoesis::interop::Patch partAWins(anoesis::interop::Patch patch);
/// The same rule in place, for a selection on the audio thread: allocates
/// nothing once the rule's pairs are built, which the first call does (the
/// processor's constructor makes it, with empty spans).
void partAWins(std::span<float> rows, std::span<const float> cells) noexcept;

/// The preset's name as a file name with the extension.
[[nodiscard]] std::string fileName(std::string_view presetName);

} // namespace brutalis::presets
