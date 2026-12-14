// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

/// Brutalis's layout (M1.11 task 4, docs/gui/layout.md#as-built): A. Part
/// view, as data. Every item of the editor has a place (a rectangle of the
/// design at 100 %) and the view it needs: a part (Part select shows one), a
/// page of the deck (the arpeggiator and the seven effects), a step page.
/// The editor composes its components from it; the tests measure it.
namespace brutalis::layout
{

/// What a view must be for a place to show: -1 for any.
struct Need
{
    int part = -1;
    int page = -1;
    int stepPage = -1;
};

/// A view of the editor: the part shown, the deck's page, the arpeggiator's
/// step page, as the processor's cells hold them. The home view is View{}.
struct View
{
    int part = 0;
    int page = 0;
    int stepPage = 0;
};

[[nodiscard]] bool shows(const Need& need, const View& view) noexcept;
/// The clicks from the home view to a view that shows a place: one for the
/// part, one for the page, one for the step page.
[[nodiscard]] int clicksFromHome(const Need& need) noexcept;

/// An item's place: its row's ID, its menu's or cell's session name, or one
/// of the IDs below.
struct Place
{
    std::string id;
    Need need;
    juce::Rectangle<int> bounds;
    juce::String caption; ///< the short caption shown; empty for none
    bool compact = false; ///< a control drawn in its compact form (a dial alone, a box alone)
    bool overlay = false; ///< drawn over another place on purpose (an on box in its tab's room)
};

/// A panel's frame: its title and the view it needs.
struct PanelBox
{
    juce::String title;
    Need need;
    juce::Rectangle<int> bounds;
};

struct Layout
{
    /// The design's size at 100 % with the keyboard shown.
    juce::Point<int> size;
    /// The keyboard's strip and the gap above it, at the bottom: hidden, the
    /// design is this much shorter.
    int keysHeight = 0;
    /// The deck's pages' names, in order (the session's ui.page).
    std::vector<juce::String> pages;
    /// The room at each tab's left, for its on box.
    int tabLeading = 0;
    /// Where the wordmark is drawn.
    juce::Rectangle<int> wordmark;
    std::vector<PanelBox> panels;
    std::vector<Place> places;
};

/// The layout: built once.
[[nodiscard]] const Layout& editorLayout();
/// The place with `id`, if any.
[[nodiscard]] const Place* find(const Layout& layout, std::string_view id);

/// The IDs of what is neither a row, a menu nor a session cell.
inline constexpr std::string_view meterId = "readout.meter";
inline constexpr std::string_view voicesId = "readout.voices";
inline constexpr std::string_view keyboardId = "keys.keyboard";
inline constexpr std::string_view bendId = "keys.bend";
inline constexpr std::string_view modWheelId = "keys.mod";
inline constexpr std::string_view displayId = "display";
/// The browser line (M1.11 task 5, docs/gui/browser.md#as-built): the
/// arrows, the dot, "137: Name" and Browse.
inline constexpr std::string_view browserLineId = "browser.line";
/// MENU: the preset, bank, locks, size, keyboard and settings menu.
inline constexpr std::string_view menuId = "browser.menu";

/// The keyboard's keys: five octaves and a C, C1 to C6 in JUCE's names
/// (middle C is C3), as the manual's (p. 29).
inline constexpr int lowestKey = 36;
inline constexpr int highestKey = 96;

} // namespace brutalis::layout
