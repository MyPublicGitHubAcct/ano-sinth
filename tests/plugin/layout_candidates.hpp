// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

// The synth's layout, M1.11 task 4, stage 1 (docs/gui/layout.md): what
// Brutalis's editor holds, three original arrangements of it on task 3's
// frame, and a view that composes libs/gui's components over the real
// processor in each, so they can be measured and rendered.
//
// - editorItems(): every row of the table (220), the 20 modulation menus, the
//   editor's cells (Solo, Part select, the step page, the AmpEnv link, the
//   keyboard's hidden state, the scale), the two readouts and the keyboard
//   with its wheels; elsewhere() what the editor leaves to task 5, and why.
// - arrange(): where each item sits in a candidate, and in which view (a
//   part, a page, a step page) it shows.
// - CandidateView: the arrangement as components on a PluginProcessor, each
//   control the kind the editor gives its row, every edit a processor call.

#include "plugin_editor.hpp"
#include "plugin_processor.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace brutalis::layout_candidates
{

enum class ItemKind : std::uint8_t
{
    row,     ///< a host parameter (the table's row)
    menu,    ///< a modulation menu: 16 destinations, then 4 misc sources
    cell,    ///< interface state and the AmpEnv link
    readout, ///< the meter and the Voices display
    keys,    ///< the keyboard and its wheels
};

/// The cells the editor shows, in this order.
enum class EditorCell : std::uint8_t
{
    solo,
    part,
    stepPage,
    ampLink,
    keyboardHidden,
    scale,
};
inline constexpr std::size_t editorCellCount = 6;

struct Item
{
    ItemKind kind = ItemKind::row;
    std::size_t index = 0;
    std::string id; ///< the row's ID, the menu's or cell's session name, or our own
};

/// Every item the editor holds: the rows, menus, cells, readouts and keys.
[[nodiscard]] std::vector<Item> editorItems();

/// What the editor doesn't hold, and why.
struct Elsewhere
{
    std::string id;
    std::string reason;
};
[[nodiscard]] std::vector<Elsewhere> elsewhere();

/// What a view must be for a place to show: -1 for any.
struct Need
{
    int part = -1;
    int page = -1;
    int stepPage = -1;
};

/// A view of the editor: the part shown (where Part select chooses it), the
/// page shown, the arpeggiator's step page. The home view is View{}.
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

struct Place
{
    std::string id;
    Need need;
    juce::Rectangle<int> bounds;
    juce::String caption; ///< the short caption shown; empty for none
};

struct PanelBox
{
    juce::String title;
    Need need;
    juce::Rectangle<int> bounds;
};

/// A page's tab: a click on it shows the page.
struct Tab
{
    juce::String name;
    int page = 0;
    juce::Rectangle<int> bounds;
};

enum class Candidate : std::uint8_t
{
    partView,  ///< A: Part select shows one part; modulation always shown; effects and arpeggiator on pages
    bothParts, ///< B: both parts shown; modulation, arpeggiator and effects on pages
    pages,     ///< C: four pages (Voice, Modulation, Effects, Arpeggiator) under one always-shown header
};
inline constexpr std::array candidates{Candidate::partView, Candidate::bothParts, Candidate::pages};
[[nodiscard]] std::string_view nameOf(Candidate c) noexcept;

struct Arrangement
{
    Candidate candidate = Candidate::partView;
    /// The design's size at 100 % with the keyboard shown.
    juce::Point<int> size;
    /// The keyboard's strip, at the bottom; hidden, the design is this much
    /// shorter.
    int keysHeight = 0;
    /// Whether Part select chooses the part shown (A) or only the part Solo
    /// plays (B, C).
    bool partSelectShows = false;
    std::vector<juce::String> pages;
    std::vector<Tab> tabs;
    std::vector<PanelBox> panels;
    std::vector<Place> places;
};

[[nodiscard]] Arrangement arrange(Candidate c);

// ---------------------------------------------------------------------------
// Measures

/// Items placed nowhere, and items placed more than once.
struct Reach
{
    std::vector<std::string> missing;
    std::vector<std::string> twice;
    std::vector<std::string> unknown; ///< placed but no item of the editor
};
[[nodiscard]] Reach reach(const Arrangement& a);

/// Two places, or a place and a tab, shown together whose bounds intersect;
/// a place outside the design or its panel.
[[nodiscard]] std::vector<std::string> collisions(const Arrangement& a);

/// Every view a candidate can show.
[[nodiscard]] std::vector<View> views(const Arrangement& a);

/// How many items each count of clicks reaches.
struct Clicks
{
    std::array<int, 4> items{}; ///< 0, 1, 2, 3 clicks
    double mean = 0.0;
    int most = 0;
    int shownAtHome = 0;
};
/// Over the editor's items, or over a kind only.
[[nodiscard]] Clicks clicks(const Arrangement& a, std::optional<ItemKind> kind = std::nullopt);

/// The clicks to the item with `id` (-1 if it isn't placed).
[[nodiscard]] int clicksTo(const Arrangement& a, std::string_view id);

// ---------------------------------------------------------------------------
// The view

/// A destination slot's popup (M1.5 task 5's M1): "-", then the 27 in three
/// columns headed Oscillators, Filters and Misc; item k + 1 for entry k, the
/// current entry ticked.
[[nodiscard]] juce::PopupMenu destinationPopup(std::size_t current);

/// The modulation menus as a control table: 16 destination menus, then 4
/// misc sources, each set through the processor.
class ModMenus final : public anoesis::gui::ControlTable
{
public:
    explicit ModMenus(PluginProcessor& p) : processor(&p) {}

    [[nodiscard]] std::size_t size() const noexcept override;
    [[nodiscard]] float value(std::size_t i) const noexcept override;
    [[nodiscard]] float defaultValue(std::size_t i) const noexcept override;
    [[nodiscard]] int steps(std::size_t i) const noexcept override;
    [[nodiscard]] juce::String text(std::size_t i, float value) const override;
    [[nodiscard]] juce::String name(std::size_t i) const override;
    [[nodiscard]] std::optional<float> parse(std::size_t i, const juce::String& text) const override;
    void begin(std::size_t i) override;
    void set(std::size_t i, float value) override;
    void end(std::size_t i) override;

private:
    PluginProcessor* processor;
};

/// Solo and the AmpEnv link as a control table of two switches.
class CellSwitches final : public anoesis::gui::ControlTable
{
public:
    explicit CellSwitches(PluginProcessor& p) : processor(&p) {}

    [[nodiscard]] std::size_t size() const noexcept override
    {
        return 2;
    }
    [[nodiscard]] float value(std::size_t i) const noexcept override;
    [[nodiscard]] float defaultValue(std::size_t i) const noexcept override;
    [[nodiscard]] int steps(std::size_t i) const noexcept override;
    [[nodiscard]] juce::String text(std::size_t i, float value) const override;
    [[nodiscard]] juce::String name(std::size_t i) const override;
    [[nodiscard]] std::optional<float> parse(std::size_t i, const juce::String& text) const override;
    void begin(std::size_t i) override;
    void set(std::size_t i, float value) override;
    void end(std::size_t i) override;

private:
    PluginProcessor* processor;
};

/// Two or more choices side by side, the current one filled: Part select and
/// the step page. A click chooses.
class Segments final : public juce::Component
{
public:
    Segments(const anoesis::gui::Theme& theme, juce::StringArray names);

    [[nodiscard]] int selected() const noexcept
    {
        return current;
    }
    void select(int index);
    std::function<void(int)> onSelect;

    void paint(juce::Graphics& g) override;
    void mouseUp(const juce::MouseEvent& e) override;

private:
    const anoesis::gui::Theme* look;
    juce::StringArray labels;
    int current = 0;
};

/// A strip of page names, the current one underlined.
class TabStrip final : public juce::Component
{
public:
    TabStrip(const anoesis::gui::Theme& theme, std::vector<Tab> tabs, juce::Point<int> origin);

    void select(int page);
    std::function<void(int)> onSelect;

    void paint(juce::Graphics& g) override;
    void mouseUp(const juce::MouseEvent& e) override;
    /// The tab's area in the strip's own coordinates.
    [[nodiscard]] juce::Rectangle<int> area(const Tab& t) const;

private:
    const anoesis::gui::Theme* look;
    std::vector<Tab> all;
    juce::Point<int> at;
    int current = 0;
};

/// The display line in the header: the program (task 5's browser) and the
/// last value a click or a drag showed.
class DisplayStrip final : public juce::Component
{
public:
    explicit DisplayStrip(const anoesis::gui::Theme& theme) : look(&theme) {}

    void show(juce::String name, juce::String value);
    [[nodiscard]] const juce::String& name() const noexcept
    {
        return shownName;
    }
    [[nodiscard]] const juce::String& value() const noexcept
    {
        return shownValue;
    }
    void paint(juce::Graphics& g) override;

private:
    const anoesis::gui::Theme* look;
    juce::String shownName{"Init"};
    juce::String shownValue;
};

/// An arrangement as components over a processor, at a view.
class CandidateView final : public juce::Component
{
public:
    CandidateView(PluginProcessor& p, Arrangement arrangement);
    CandidateView(const CandidateView&) = delete;
    CandidateView& operator=(const CandidateView&) = delete;
    CandidateView(CandidateView&&) = delete;
    CandidateView& operator=(CandidateView&&) = delete;
    ~CandidateView() override;

    void setView(View v);
    [[nodiscard]] const View& view() const noexcept
    {
        return shown;
    }
    [[nodiscard]] const Arrangement& arrangement() const noexcept
    {
        return layout;
    }
    /// The component placed for an item, if any.
    [[nodiscard]] juce::Component* find(std::string_view id) const;
    /// The row's control, if placed.
    [[nodiscard]] anoesis::gui::Control* control(std::size_t row) const;
    /// Every control placed (rows, menus, switches).
    [[nodiscard]] std::vector<anoesis::gui::Control*> placedControls() const;
    /// The components shown at the current view.
    [[nodiscard]] int shownCount() const;
    [[nodiscard]] TabStrip& tabStrip() noexcept
    {
        return tabs;
    }
    [[nodiscard]] Segments& partSelect() noexcept
    {
        return part;
    }
    [[nodiscard]] Segments& stepPages() noexcept
    {
        return stepPage;
    }
    [[nodiscard]] const DisplayStrip& display() const noexcept
    {
        return lcd;
    }

    void paint(juce::Graphics& g) override;

private:
    struct Placed
    {
        juce::Component* component = nullptr;
        Need need;
    };

    void put(juce::Component& c, const Place& p);

    PluginProcessor* processor;
    Arrangement layout;
    anoesis::gui::Theme look;
    anoesis::gui::ThemeLook lookAndFeel;
    EditorControls rows;
    ModMenus menus;
    CellSwitches switches;
    /// Before the components: the keyboard leaves its listeners when destroyed.
    juce::MidiKeyboardState keyState;
    std::vector<std::unique_ptr<juce::Component>> owned;
    std::vector<std::unique_ptr<anoesis::gui::Panel>> panelViews;
    std::vector<Placed> placed;
    std::vector<std::pair<std::string, juce::Component*>> byId;
    std::vector<std::pair<std::size_t, anoesis::gui::Control*>> rowControls;
    Segments part;
    Segments stepPage;
    TabStrip tabs;
    DisplayStrip lcd;
    View shown;
};

// ---------------------------------------------------------------------------
// Cutoff in Hz (v3.040, F27)

/// A cutoff knob's Hz as v3.040's option shows it under F27's hypothesis:
/// the knob's own term, anchor x 2^knob, the other knob left out.
[[nodiscard]] float ownTermHz(float knob) noexcept;
/// The cutoff the part's knob and the Filter Control's give together, with
/// no keytrack or modulation, held below 0.495 of the sample rate.
[[nodiscard]] float staticCutoffHz(float knob, float control, double sampleRate) noexcept;
/// Hz as a readout shows it: "146.2 Hz", "4.68 kHz".
[[nodiscard]] juce::String hzText(float hz);

} // namespace brutalis::layout_candidates
