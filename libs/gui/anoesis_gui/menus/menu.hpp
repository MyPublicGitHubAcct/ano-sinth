// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

/// Menus as data (M1.11 task 5, docs/gui/browser.md#as-built): a menu is a
/// list of entries built at the click, apart from the juce::PopupMenu that
/// shows it, so a test reads every entry's text and chooses one as a click
/// would, with no window and no modal loop.
namespace anoesis::gui
{

/// One entry: its text, the text at its right (a category, a CC), whether it
/// is enabled or ticked, a separator, a section heading, what choosing it
/// does, and a submenu.
struct MenuEntry
{
    juce::String text;
    juce::String right;
    bool enabled = true;
    bool ticked = false;
    bool separator = false;
    bool heading = false;
    std::function<void()> act;
    /// The submenu, if any; shared, so copying an entry doesn't copy it.
    std::shared_ptr<const std::vector<MenuEntry>> sub;

    [[nodiscard]] bool hasSub() const noexcept
    {
        return sub != nullptr && !sub->empty();
    }
    /// The submenu, or an empty one.
    [[nodiscard]] const std::vector<MenuEntry>& submenu() const;
};
using Menu = std::vector<MenuEntry>;

[[nodiscard]] MenuEntry action(const juce::String& text, std::function<void()> act);
[[nodiscard]] MenuEntry ticked(const juce::String& text, bool on, std::function<void()> act);
[[nodiscard]] MenuEntry inactive(const juce::String& text);
[[nodiscard]] MenuEntry separator();
[[nodiscard]] MenuEntry heading(const juce::String& text);
[[nodiscard]] MenuEntry submenu(const juce::String& text, Menu entries);

/// As JUCE shows it: item IDs from 1 in the order the entries come, a
/// submenu's after its own, `right` as the item's shortcut text. `byId`, if
/// given, receives each item's entry at its ID - 1.
[[nodiscard]] juce::PopupMenu popup(const Menu& m, std::vector<const MenuEntry*>* byId = nullptr);
/// The entry the texts lead to, one text per level; null if none.
[[nodiscard]] const MenuEntry* find(const Menu& m, const std::vector<juce::String>& path);
/// Chooses it. False if there is none, it is disabled, or it does nothing.
bool choose(const Menu& m, const std::vector<juce::String>& path);
/// One level's texts: "-" for a separator, "# " and the text for a heading,
/// "[x] " before a ticked entry, "( ) " before a disabled one.
[[nodiscard]] std::vector<juce::String> texts(const Menu& m);
/// Every enabled entry that does something, as its path of texts.
[[nodiscard]] std::vector<std::vector<juce::String>> actions(const Menu& m);

/// Shows the menu at `target` asynchronously (never a modal loop) and runs
/// the chosen entry's action when the user chooses one, if `target` still
/// exists when the choice arrives. The popup wears the target's LookAndFeel:
/// whoever owns that closes its popups before it goes
/// (PopupMenu::dismissAllActiveMenus()), since JUCE leaves a popup open when
/// its target is deleted. `minColumns` asks JUCE for at least that many columns
/// (PopupMenu::Options::withMinimumNumColumns): a long list fits the screen
/// in four rather than scrolling in two (docs/gui/browser.md, table 2).
void showMenu(Menu m, juce::Component& target, int minColumns = 1);

} // namespace anoesis::gui
