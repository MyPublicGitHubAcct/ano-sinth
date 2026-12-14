// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "browser.hpp"
#include "midi_control.hpp"
#include "plugin_processor.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

/// The editor's menus (M1.11 task 5, docs/gui/browser.md#as-built): each
/// control's, modulation menu's, panel's and Part select's, and MENU, built
/// as data at the click from the processor's state. Every entry is a
/// processor call or a store's switch.
namespace brutalis
{

/// Every lock panel's name (the lock layout's "panel.*" groups, less the
/// prefix): osc.a1, filter.a, fx.delay, arp...
[[nodiscard]] std::vector<std::string> lockPanels();
/// A lock panel's name as a reader sees it ("osc.a1": "Osc A1").
[[nodiscard]] juce::String panelTitle(const std::string& panel);
/// A learn target's name for a notice: a row's name, or "the program".
[[nodiscard]] juce::String targetText(std::int32_t target);

class ControlMenus
{
public:
    explicit ControlMenus(PluginProcessor& p);

    /// A control's right-click menu: its name as a heading; Lock or Unlock
    /// (inactive "Locked with <panel or part>" when a group holds it); MIDI
    /// Learn, or Cancel Learn while armed; Forget CC n when a CC drives it.
    [[nodiscard]] anoesis::gui::Menu row(std::size_t row);
    /// A modulation menu's or the link's: Lock or Unlock only (they aren't
    /// learnable, M1.9 task 5).
    [[nodiscard]] anoesis::gui::Menu cell(std::size_t cell);
    /// Part select's: lock each part, and Copy to Part A or B.
    [[nodiscard]] anoesis::gui::Menu part();
    /// A panel's ▼: Copy, Paste, Init (the arpeggiator and the effects);
    /// Copy To ▸ its twins; Lock Panel or Unlock Panel.
    [[nodiscard]] anoesis::gui::Menu panel(const std::string& name);
    /// The program name's, the arrows', a sub-bank tab's: Learn or Forget.
    [[nodiscard]] anoesis::gui::Menu learnable(midi::Target target);
    /// MENU's Locks: lock each part, Unlock All, Save Locks as Default.
    [[nodiscard]] anoesis::gui::Menu locksMenu();

    /// The editor's tick: a learn armed here that has finished, and what it
    /// took from another target (the map's own record of it), once.
    std::optional<Notice> poll();
    /// The target a learn waits for, or none (any instance's: one map).
    [[nodiscard]] std::int32_t armed() const noexcept;
    /// Esc: the learn cancelled.
    void cancelLearn();

private:
    [[nodiscard]] anoesis::gui::Menu learnEntries(std::int32_t target);
    void arm(std::int32_t target);
    void setRowLock(std::size_t row, bool on);
    void setCellLock(std::size_t cell, bool on);
    void setGroupLock(const std::string& group, bool on);

    PluginProcessor* processor;
    std::int32_t watched = anoesis::interop::CcMap::none;
    std::uint32_t seen = 0; ///< the map's learn count last read
};

/// MENU: Preset ▸, Bank ▸, Locks ▸, Size ▸ (`size`, the editor's), Show
/// Keyboard (`keyboard`, the editor's), Settings….
[[nodiscard]] anoesis::gui::Menu mainMenu(Browser& browser, ControlMenus& controls, anoesis::gui::Menu size,
                                          anoesis::gui::MenuEntry keyboard, std::function<void()> openSettings);

} // namespace brutalis
