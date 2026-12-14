// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.11 task 4, stage 2 (docs/gui/layout.md#as-built): what the synth's
// layout needed of libs/gui, on the toy model: a control's compact form (a
// dial alone, a menu's box alone), a menu's headed columns, a selector of a
// few entries (segments or tabs), a control's touch, and the display line.

#include "toy_table.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

namespace
{

namespace gui = anoesis::gui;
namespace headless = anoesis::gui::headless;
namespace toy = anoesis::test::gui_toy;
namespace row = toy::row;
using Catch::Matchers::WithinAbs;
using Kind = toy::Call::Kind;

constexpr float exact = 1.0e-6f;

std::vector<Kind> kinds(const std::vector<toy::Call>& log)
{
    std::vector<Kind> out;
    out.reserve(log.size());
    for (const auto& c : log)
    {
        out.push_back(c.kind);
    }
    return out;
}

bool oneGesture(const std::vector<toy::Call>& log)
{
    return kinds(log) == std::vector<Kind>{Kind::begin, Kind::set, Kind::end};
}

/// One menu of eight entries: "-", then three under "Shapes", two under
/// "Pulses" and two under "Other", as a destination menu's headings are.
class HeadedRows final : public gui::ControlTable
{
public:
    [[nodiscard]] std::size_t size() const noexcept override
    {
        return 1;
    }
    [[nodiscard]] float value(std::size_t /*i*/) const noexcept override
    {
        return current;
    }
    [[nodiscard]] float defaultValue(std::size_t /*i*/) const noexcept override
    {
        return 0.0f;
    }
    [[nodiscard]] int steps(std::size_t /*i*/) const noexcept override
    {
        return 8;
    }
    [[nodiscard]] juce::String text(std::size_t /*i*/, float v) const override
    {
        return labels().at(static_cast<std::size_t>(juce::roundToInt(v * 7.0f)));
    }
    [[nodiscard]] juce::String heading(std::size_t /*i*/, int step) const override
    {
        if (step <= 0)
        {
            return {};
        }
        if (step <= 3)
        {
            return "Shapes";
        }
        return step <= 5 ? "Pulses" : "Other";
    }
    [[nodiscard]] juce::String name(std::size_t /*i*/) const override
    {
        return "Destination";
    }
    [[nodiscard]] std::optional<float> parse(std::size_t /*i*/, const juce::String& /*text*/) const override
    {
        return std::nullopt;
    }
    void begin(std::size_t /*i*/) override {}
    void set(std::size_t /*i*/, float v) override
    {
        current = v;
    }
    void end(std::size_t /*i*/) override {}

    float current = 0.0f;

private:
    static const std::array<juce::String, 8>& labels()
    {
        static const std::array<juce::String, 8> all{"-", "Saw", "Sine", "Tri", "Pulse", "HPulse", "Noise", "Hold"};
        return all;
    }
};

/// A menu as columns: each column's entries, a heading as "# name".
std::vector<std::vector<juce::String>> columnsOf(const juce::PopupMenu& m)
{
    std::vector<std::vector<juce::String>> out(1);
    for (juce::PopupMenu::MenuItemIterator it(m); it.next();)
    {
        const auto& item = it.getItem();
        out.back().push_back(item.isSectionHeader ? "# " + item.text : item.text);
        if (item.shouldBreakAfter)
        {
            out.emplace_back();
        }
    }
    return out;
}

} // namespace

TEST_CASE("A compact knob is its dial alone, and drags as a full one", "[gui][layout-controls]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    const gui::Interaction settings;
    toy::ToyRows rows;
    gui::Knob knob(rows, row::pan, theme, settings);
    CHECK(knob.form() == gui::Control::Form::full);
    knob.setForm(gui::Control::Form::compact);
    CHECK(knob.form() == gui::Control::Form::compact);
    knob.setSize(28, 28);

    // No caption and no value text: a caption changes nothing drawn.
    const auto before = headless::render(knob, 2.0f);
    knob.setCaption("A much longer caption");
    CHECK(headless::differingPixels(before, headless::render(knob, 2.0f)) == 0);
    // A full knob draws it.
    gui::Knob full(rows, row::pan, theme, settings);
    full.setSize(46, 64);
    const auto drawn = headless::render(full, 2.0f);
    full.setCaption("A much longer caption");
    CHECK(headless::differingPixels(drawn, headless::render(full, 2.0f)) > 0);

    // The dial fills it: its arc reaches within 4 px of its right edge (a
    // full knob's 28 px box leaves an 8 px dial, ink no further than 18).
    rows.setFromHost(row::pan, 1.0f);
    (void)knob.update();
    const auto image = headless::render(knob);
    int right = -1;
    for (int x = 0; x < image.getWidth(); ++x)
    {
        if (image.getPixelAt(x, 14).getAlpha() > 0)
        {
            right = x;
        }
    }
    CHECK(right >= 24);

    // A drag is the full knob's: 100 px up from 0.25 is 0.65.
    rows.setFromHost(row::pan, 0.25f);
    (void)knob.update();
    headless::dragBy(knob, {14.0f, 14.0f}, -100.0f, 10);
    REQUIRE_FALSE(rows.log.empty());
    CHECK(rows.log.front().kind == Kind::begin);
    CHECK(rows.log.back().kind == Kind::end);
    CHECK_THAT(rows.value(row::pan), WithinAbs(0.65f, 1.0e-5f));
}

TEST_CASE("A compact menu is its box alone, filling its height", "[gui][layout-controls]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    const gui::Interaction settings;
    toy::ToyRows rows;
    gui::MenuButton menu(rows, row::wave, theme, settings);
    menu.setForm(gui::Control::Form::compact);
    menu.setSize(94, 26);
    const auto before = headless::render(menu);
    menu.setCaption("Caption");
    CHECK(headless::differingPixels(before, headless::render(menu)) == 0);
    // The box from the top: its face where a full menu's caption would be.
    const auto face = theme.colour.knobBody.interpolatedWith(theme.colour.panel, 0.4f);
    CHECK(headless::colourAt(before, {20.0f, 4.0f}) == face);

    gui::MenuButton full(rows, row::wave, theme, settings);
    full.setSize(94, 44);
    CHECK(headless::colourAt(headless::render(full), {20.0f, 4.0f}).getAlpha() == 0);
    // The menu and its choice are the same in either form.
    CHECK(menu.menu().getNumItems() == full.menu().getNumItems());
    menu.choose(4);
    CHECK(oneGesture(rows.log));
    CHECK_THAT(rows.value(row::wave), WithinAbs(3.0f / 7.0f, exact));
}

TEST_CASE("A menu's entries under their headings, each heading starting a column", "[gui][layout-controls]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    HeadedRows rows;
    rows.current = 5.0f / 7.0f;
    gui::MenuButton button(rows, 0, theme, gui::Interaction{});

    // "-" has no heading: it stays above the first.
    const std::vector<std::vector<juce::String>> expected{
        {"-", "# Shapes", "Saw", "Sine", "Tri"},
        {"# Pulses", "Pulse", "HPulse"},
        {"# Other", "Noise", "Hold"},
    };
    CHECK(columnsOf(button.menu()) == expected);

    // The items keep their numbers (step n is item n + 1), the shown one ticked.
    int ticked = 0;
    const auto shownMenu = button.menu(); // the iterator holds a pointer to it
    for (juce::PopupMenu::MenuItemIterator it(shownMenu); it.next();)
    {
        const auto& item = it.getItem();
        if (item.isTicked)
        {
            ticked = item.itemID;
        }
    }
    CHECK(ticked == 6);
    button.choose(7);
    CHECK_THAT(rows.current, WithinAbs(6.0f / 7.0f, exact));

    // A table without headings: one column, no heading (the toy's wave).
    toy::ToyRows plain;
    const gui::MenuButton wave(plain, row::wave, theme, gui::Interaction{});
    const auto columns = columnsOf(wave.menu());
    REQUIRE(columns.size() == 1);
    CHECK(columns.front().size() == 8);
}

TEST_CASE("A selector: a click on an entry chooses it in one gesture; a drag chooses nothing", "[gui][layout-controls]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    const gui::Interaction settings;
    toy::ToyRows rows;
    gui::Selector selector(rows, row::filterType, theme, settings);
    selector.setSize(240, 24);
    CHECK(selector.role() == gui::Control::Role::selector);
    CHECK(selector.chosen() == 1); // Lowpass

    // Four entries side by side.
    for (int i = 0; i < 4; ++i)
    {
        CHECK(selector.entryArea(i) == juce::Rectangle<int>(i * 60, 0, 60, 24));
    }

    SECTION("a click on another entry")
    {
        headless::click(selector, selector.entryArea(3).getCentre().toFloat());
        CHECK(oneGesture(rows.log));
        CHECK_THAT(rows.value(row::filterType), WithinAbs(1.0f, exact));
        (void)selector.update();
        CHECK(selector.chosen() == 3);
    }
    SECTION("a click on the chosen entry sends nothing")
    {
        headless::click(selector, selector.entryArea(1).getCentre().toFloat());
        CHECK(rows.log.empty());
    }
    SECTION("a drag sends nothing")
    {
        headless::dragBy(selector, selector.entryArea(0).getCentre().toFloat(), -80.0f);
        headless::dragBy(selector, selector.entryArea(2).getCentre().toFloat(), 80.0f);
        CHECK(rows.log.empty());
    }
    SECTION("the chosen segment is filled with the accent")
    {
        const auto image = headless::render(selector);
        const auto inside = selector.entryArea(1).reduced(4).getTopLeft().toFloat();
        CHECK(headless::colourAt(image, inside) == theme.colour.accent);
        const auto other = selector.entryArea(2).reduced(4).getTopLeft().toFloat();
        CHECK(headless::colourAt(image, other) != theme.colour.accent);
    }
    SECTION("a screen reader reads a group whose value is the entry, and sets one by its text")
    {
        const auto h = selector.createAccessibilityHandler();
        REQUIRE(h != nullptr);
        CHECK(h->getRole() == juce::AccessibilityRole::group);
        CHECK(h->getTitle() == "Filter Type");
        auto* value = h->getValueInterface();
        REQUIRE(value != nullptr);
        CHECK_FALSE(value->isReadOnly());
        CHECK(value->getCurrentValueAsString() == "Lowpass");
        value->setValueAsString("Highpass");
        CHECK(oneGesture(rows.log));
        CHECK_THAT(rows.value(row::filterType), WithinAbs(1.0f, exact));
        // Its press: the next entry, wrapping.
        rows.log.clear();
        REQUIRE(h->getActions().invoke(juce::AccessibilityActionType::press));
        CHECK(oneGesture(rows.log));
        CHECK_THAT(rows.value(row::filterType), WithinAbs(0.0f, exact));
    }
}

TEST_CASE("A selector as tabs: room at each entry's left, the chosen one underlined", "[gui][layout-controls]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    const gui::Interaction settings;
    toy::ToyRows rows;
    gui::Selector tabs(rows, row::filterType, theme, settings, gui::Selector::Style::tabs);
    tabs.setLeading(20);
    tabs.setSize(400, 22);
    CHECK(tabs.entryArea(2) == juce::Rectangle<int>(220, 0, 80, 22));

    // A click in the room at an entry's left is the on box's, not the tab's.
    headless::click(tabs, {205.0f, 11.0f});
    CHECK(rows.log.empty());
    headless::click(tabs, tabs.entryArea(2).getCentre().toFloat());
    CHECK(oneGesture(rows.log));
    (void)tabs.update();

    // The chosen tab underlined in the accent; another not.
    const auto image = headless::render(tabs);
    CHECK(headless::colourAt(image, {225.0f, 21.0f}) == theme.colour.accent);
    CHECK(headless::colourAt(image, {125.0f, 21.0f}) != theme.colour.accent);
}

TEST_CASE("A control's press is a touch; the display line shows the touched control, read at each update",
          "[gui][layout-controls]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    const gui::Interaction settings;
    toy::ToyRows rows;
    gui::DisplayLine line(theme);
    line.setSize(400, 24);
    line.setLeft("001  Init");
    CHECK(line.left() == "001  Init");
    CHECK(line.name().isEmpty());
    CHECK_FALSE(line.update());

    gui::Knob knob(rows, row::volume, theme, settings);
    int touches = 0;
    knob.onTouch = [&](gui::Control& c)
    {
        ++touches;
        line.watch(c.table(), c.index());
    };
    // A press touches, whether or not it then changes anything.
    headless::click(knob, knob.getLocalBounds().getCentre().toFloat());
    CHECK(touches == 1);
    CHECK(line.update());
    CHECK(line.name() == "Volume");
    CHECK(line.value() == "7.00");
    CHECK_FALSE(line.update());

    // A drag's values, and a host's, as the update reads them.
    headless::dragBy(knob, knob.getLocalBounds().getCentre().toFloat(), 50.0f);
    CHECK(touches == 2);
    CHECK(line.update());
    CHECK(line.value() == "5.00");
    rows.setFromHost(row::volume, 0.3f);
    CHECK(line.update());
    CHECK(line.value() == "3.00");

    // Drawn: the program on the left, the value on the right, on the LCD's
    // face (inside the frame, left of the text).
    const auto image = headless::render(line);
    CHECK(headless::colourAt(image, {4.0f, 12.0f}) == theme.colour.lcdBack);
    line.setLeft("002  Pad");
    CHECK(headless::differingPixels(image, headless::render(line)) > 0);
}
