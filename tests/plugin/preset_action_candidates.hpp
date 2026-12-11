// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The preset and panel actions' candidates on Brutalis (M1.10 task 4,
// stage 1; docs/interop/preset-actions.md), over the generic ones in
// tests/interop/action_candidates.hpp and task 3's processor, unchanged:
// - **Randomize's four scopes**: everything (every row and menu); the
//   sound (all but Main Volume, Polyphony, Bend Range and Sync); the sound
//   with guards (ranges that keep a patch audible); with its levels capped
//   as well; and with the oscillators' volumes then scaled to total at most
//   the init patch's one oscillator at 10.
//   The link's switch is never drawn; with it on, part B's amp envelope
//   takes part A's draw.
// - **The panel menus**: the arpeggiator's and the seven effects', each
//   panel's rows less its switch; Copy and Paste as text under
//   `brutalis_panel`; Init at the init patch's values.
// - **Copy To**: one oscillator, filter, amp envelope, mod envelope or LFO
//   onto its twin.
// - **Reset and edited**: a front on the processor keeping each slot's
//   reference, as the bank file holds it or as the slot was last loaded;
//   edited by every row, or by the unlocked rows only.

#pragma once

#include "action_candidates.hpp"

#include "plugin_processor.hpp"

#include <anoesis_interop/anoesis_interop.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace anoesis::test::plugin_actions
{

namespace ac = anoesis::test::actions;
using interop::Patch;

enum class Scope : std::uint8_t
{
    everything, ///< every row over its legal values, every menu over its keys
    sound,      ///< as everything, but Main Volume, Polyphony, Bend Range and Sync kept
    guarded,    ///< as sound, with ranges keeping a patch audible
    levelled,   ///< as guarded, with the levels and gains capped as well
    balanced,   ///< as levelled, the oscillators sounding scaled to total at most 10 of Volume
};
inline constexpr std::array scopes{Scope::everything, Scope::sound, Scope::guarded, Scope::levelled, Scope::balanced};
[[nodiscard]] std::string_view scopeName(Scope s) noexcept;

/// The rows a scope keeps (by ID), and the guards' ranges.
[[nodiscard]] const std::vector<ac::RowDraw>& rowDraws(Scope s);
[[nodiscard]] const std::vector<ac::CellDraw>& cellDraws();
/// Part A's amp envelope onto part B's (the link's pairs).
[[nodiscard]] const std::vector<ac::Mirror>& ampMirrors();
/// `from` randomized: the link's switch kept; with it on, an equal pair.
[[nodiscard]] Patch randomize(const Patch& from, Scope s, ac::Draws& draws);

/// The eight panel menus: arp, then fx.distortion to fx.comp.
[[nodiscard]] const std::vector<ac::Panel>& panelMenus();
[[nodiscard]] const ac::Panel& panelMenu(std::string_view name);
inline constexpr std::string_view panelRoot = "brutalis_panel";
[[nodiscard]] std::string copyPanel(const Patch& patch, const ac::Panel& panel);
[[nodiscard]] std::optional<Patch> pastePanel(const Patch& onto, const ac::Panel& panel, std::string_view text);
/// The panel at the init patch's values.
[[nodiscard]] Patch initPanel(const Patch& onto, const ac::Panel& panel);

/// The twins Copy To joins: each kind's members, by prefix.
using Twin = std::array<std::string_view, 4>;
inline constexpr std::array twins{
    Twin{"osc.a1", "osc.a2", "osc.b1", "osc.b2"},
    Twin{"filter.a", "filter.b", "", ""},
    Twin{"amp_env.a", "amp_env.b", "", ""},
    Twin{"mod_env.1", "mod_env.2", "", ""},
    Twin{"lfo.1", "lfo.2", "", ""},
};
/// Each row `from.<x>` with its `to.<x>`; empty if they aren't twins.
[[nodiscard]] std::vector<std::pair<std::size_t, std::size_t>> twinPairs(std::string_view from, std::string_view to);
/// `from`'s rows onto `to`'s; everything else as it was.
[[nodiscard]] Patch copyTo(const Patch& patch, std::string_view from, std::string_view to);

enum class Reference : std::uint8_t
{
    bankFile,   ///< the slot as the bank file holds it (task 2's base)
    lastLoaded, ///< the slot as last loaded into it: the bank, or a preset file
};

enum class Edited : std::uint8_t
{
    everyRow, ///< any row or menu differing from the reference
    unlocked, ///< only the rows and menus no lock holds
};

/// Reset and edited in front of the processor: the processor as built does
/// the loads; the front keeps the references.
class Front
{
public:
    Front(brutalis::PluginProcessor& p, Reference r);

    bool select(std::size_t slot);
    interop::FilesLoad loadPresetFiles(std::span<const juce::File> files);
    /// Clear: the init patch over the locks.
    void clear();
    void randomize(Scope s, std::uint64_t seed);
    /// The current slot's reference, part A winning, over the locks.
    void reset();
    [[nodiscard]] bool edited(Edited rule) const;
    [[nodiscard]] std::size_t differences(Edited rule) const;
    [[nodiscard]] const interop::Preset& reference(std::size_t slot) const
    {
        return references.at(slot);
    }

private:
    brutalis::PluginProcessor* processor;
    Reference kind;
    std::vector<interop::Preset> references;
};

} // namespace anoesis::test::plugin_actions
