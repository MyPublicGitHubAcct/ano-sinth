// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis_interop/anoesis_interop.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

// Brutalis's preset and panel actions (docs/interop/preset-actions.md#as-built):
// what Randomize draws, the panel menus, and Copy To's twins. The processor's
// calls build their patches from these, over the generic parts in
// anoesis_interop (presets/preset_actions.hpp).
namespace brutalis::actions
{

/// Randomize, the balanced scope: every row but Main Volume, Polyphony, Bend
/// Range and Sync, each over its legal values (a menu's real entries), with
/// the guards and caps; every menu but the link's switch, over its keys.
[[nodiscard]] const std::vector<anoesis::interop::RowDraw>& rowDraws();
[[nodiscard]] const std::vector<anoesis::interop::CellDraw>& cellDraws();
/// Part A's amp envelope onto part B's: the link's pairs.
[[nodiscard]] const std::vector<anoesis::interop::RowMirror>& ampMirrors();
/// `from` randomized: the draws, then, with the link on, part B's amp
/// envelope part A's; then the oscillators sounding (a voice or more)
/// scaled alike to total at most one oscillator at full Volume.
[[nodiscard]] anoesis::interop::Patch randomize(const anoesis::interop::Patch& from,
                                                anoesis::interop::RandomDraws& draws);
/// The seed an instance's Randomize starts from: its engine's seed, mixed so
/// the two streams differ.
[[nodiscard]] std::uint64_t randomSeed(std::uint64_t engineSeed) noexcept;

/// The panel menus: the arpeggiator's and the seven effects'.
enum class Panel : std::uint8_t
{
    arp,
    distortion,
    phaser,
    chorus,
    eq,
    reverb,
    delay,
    comp,
};
inline constexpr std::array panels{
    Panel::arp, Panel::distortion, Panel::phaser, Panel::chorus, Panel::eq, Panel::reverb, Panel::delay, Panel::comp,
};
/// The root of a panel's clipboard text, permanent once released
/// (tests/golden/parameters/action_names.txt).
inline constexpr std::string_view panelRoot = "brutalis_panel";
/// A panel's name, as its text holds it: its rows' prefix (arp, fx.delay).
/// Permanent once released (action_names.txt).
[[nodiscard]] std::string_view panelName(Panel p);
/// The rows its Copy, Paste and Init carry: the panel's rows less its on/off
/// switch.
[[nodiscard]] const anoesis::interop::PanelLayout& panelLayout(Panel p);

/// Copy To's twins, by row prefix: the four oscillators, the two filters,
/// the two amp envelopes, the two mod envelopes, the two LFOs.
inline constexpr auto twins = std::to_array<std::array<std::string_view, 4>>({
    {"osc.a1", "osc.a2", "osc.b1", "osc.b2"},
    {"filter.a", "filter.b", "", ""},
    {"amp_env.a", "amp_env.b", "", ""},
    {"mod_env.1", "mod_env.2", "", ""},
    {"lfo.1", "lfo.2", "", ""},
});
/// Each row `from.<x>` with its `to.<x>`; empty unless they are twins.
[[nodiscard]] std::vector<std::pair<std::size_t, std::size_t>> twinPairs(std::string_view from, std::string_view to);
/// Copy To: `from`'s rows onto `to`'s, everything else as it was; none
/// unless they are twins.
[[nodiscard]] std::optional<anoesis::interop::Patch> copyTo(const anoesis::interop::Patch& patch, std::string_view from,
                                                            std::string_view to);

} // namespace brutalis::actions
