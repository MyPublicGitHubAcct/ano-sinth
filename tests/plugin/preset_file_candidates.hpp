// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The preset format's candidates on Brutalis (M1.10 task 1, stage 1;
// docs/interop/preset-format.md): the generic codec of
// tests/interop/preset_candidates.hpp given Brutalis's layout (its 220 rows,
// its menus' keys, its 21 patch cells), saving from the processor as built
// and loading through its one whole-patch load(), unchanged.
//
// Added here, on top of the codec's axes:
// - the keys of the 15 menu rows that have none yet (provisional, from their
//   labels; the arpeggiator's modes and velocity modes and the distortion's
//   types already have theirs), the phaser's LFO rate left a position in
//   the note list;
// - the AmpEnv A/B link's rule for a file with the link on and A != B: part
//   A's values win in the patch built (AL6, decided in M1.4 task 6), or the
//   patch as stored.

#pragma once

#include "preset_candidates.hpp"

#include "plugin_processor.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace anoesis::test::plugin_preset
{

namespace pr = anoesis::test::preset;

enum class LinkRule : std::uint8_t
{
    partAWins,
    asStored,
};

struct Settings
{
    pr::Settings codec;
    LinkRule link = LinkRule::partAWins;
};

/// The format's root element and version in the prototype.
inline constexpr std::string_view root = "brutalis_preset";
inline constexpr int format = 1;

/// Brutalis's layout: the table's rows (with their text and parsing), each
/// menu row's keys, the patch's cells (16 destinations, 4 misc sources, the
/// link) by their session names and keys.
[[nodiscard]] const pr::Layout& layout();
/// The menu rows given provisional keys here: their IDs.
[[nodiscard]] std::vector<std::string> provisionalKeyRows();

/// What a preset of the processor holds now.
[[nodiscard]] pr::Preset capture(const brutalis::PluginProcessor& p, pr::Metadata meta);
[[nodiscard]] std::string save(const brutalis::PluginProcessor& p, pr::Metadata meta, const Settings& s);

/// The link's rule on a loaded patch.
[[nodiscard]] interop::Patch applyLinkRule(interop::Patch patch, LinkRule rule);

/// Decodes, applies the link's rule and calls the processor's load() once;
/// a refused file changes nothing.
pr::Loaded load(brutalis::PluginProcessor& p, std::span<const char> bytes, const Settings& s);

} // namespace anoesis::test::plugin_preset
