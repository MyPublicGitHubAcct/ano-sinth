// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.11 task 2 (docs/gui/design.md#as-built): the controls and displays as
// built: what each sends through its mouse calls, what a screen reader reads
// through its handler, its focus, and every one drawn headless in every
// shape at 1x and 2x.

#include "toy_table.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <memory>
#include <vector>

namespace
{

namespace gui = anoesis::gui;
namespace headless = anoesis::gui::headless;
namespace toy = anoesis::test::gui_toy;
namespace row = toy::row;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinULP;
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

/// Every item's text and tick in a menu, in order.
std::vector<std::pair<juce::String, bool>> itemsOf(const juce::PopupMenu& m)
{
    std::vector<std::pair<juce::String, bool>> out;
    for (juce::PopupMenu::MenuItemIterator it(m); it.next();)
    {
        out.emplace_back(it.getItem().text, it.getItem().isTicked);
    }
    return out;
}

} // namespace

TEST_CASE("A knob: drag, double-click, a click that shows, a menu click", "[gui][controls]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    const gui::Interaction settings;
    toy::ToyRows rows;
    gui::Knob knob(rows, row::volume, theme, settings);
    CHECK(knob.getWidth() == 64);
    CHECK(knob.getHeight() == 84);
    CHECK(knob.role() == gui::Control::Role::knob);

    SECTION("100 px up from 0.25 is 0.65 at 250 px, in one gesture")
    {
        rows.setFromHost(row::volume, 0.25f);
        headless::dragBy(knob, knob.getLocalBounds().toFloat().getCentre(), -100.0f, 10);
        const auto k = kinds(rows.log);
        REQUIRE(k.size() == 12);
        CHECK(k.front() == Kind::begin);
        CHECK(k.back() == Kind::end);
        CHECK_THAT(rows.value(row::volume), WithinAbs(0.65f, exact));
    }
    SECTION("a double-click: the default in three calls")
    {
        rows.setFromHost(row::volume, 0.1f);
        headless::doubleClick(knob, {32.0f, 40.0f});
        CHECK(oneGesture(rows.log));
        CHECK_THAT(rows.value(row::volume), WithinULP(0.7f, 0));
    }
    SECTION("a Cmd-click: the default")
    {
        rows.setFromHost(row::volume, 0.1f);
        headless::click(knob, {32.0f, 40.0f}, juce::ModifierKeys(juce::ModifierKeys::commandModifier));
        CHECK(oneGesture(rows.log));
        CHECK_THAT(rows.value(row::volume), WithinULP(0.7f, 0));
    }
    SECTION("a click sends nothing and asks to show the value, once")
    {
        int shows = 0;
        knob.onShowValue = [&](gui::Control& c)
        {
            CHECK(&c == &knob);
            ++shows;
        };
        headless::click(knob, {32.0f, 40.0f});
        CHECK(rows.log.empty());
        CHECK(shows == 1);
        headless::dragBy(knob, {32.0f, 40.0f}, -20.0f);
        CHECK(shows == 1);
    }
    SECTION("a right-click asks for the menu, on the press, and changes nothing")
    {
        int menus = 0;
        int shows = 0;
        knob.onMenu = [&](gui::Control&)
        {
            ++menus;
        };
        knob.onShowValue = [&](gui::Control&)
        {
            ++shows;
        };
        headless::click(knob, {32.0f, 40.0f}, juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier));
        CHECK(menus == 1);
        CHECK(shows == 0);
        CHECK(rows.log.empty());
    }
    SECTION("an Alt drag turns around the dial's centre")
    {
        rows.setFromHost(row::volume, 0.0f);
        // The dial is 52 px square under a 16 px caption: centre (32, 42).
        headless::dragBy(knob, {32.0f, 60.0f}, -50.0f, 1, juce::ModifierKeys(juce::ModifierKeys::altModifier));
        CHECK_THAT(rows.value(row::volume), WithinAbs(0.5f, exact));
    }
    SECTION("the wheel and the keys")
    {
        rows.setFromHost(row::volume, 0.5f);
        juce::MouseWheelDetails w{};
        w.deltaY = 0.234375f;
        headless::wheel(knob, {32.0f, 40.0f}, w);
        CHECK_THAT(rows.value(row::volume), WithinAbs(0.52f, exact));
        CHECK(knob.keyPressed(juce::KeyPress(juce::KeyPress::downKey)));
        CHECK_THAT(rows.value(row::volume), WithinAbs(0.51f, exact));
        CHECK(knob.getWantsKeyboardFocus());
    }
}

TEST_CASE("A control shows the value its last update() read", "[gui][controls]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    toy::ToyRows rows;
    gui::Knob knob(rows, row::volume, theme, {});
    CHECK_THAT(knob.shown(), WithinULP(0.7f, 0));
    rows.setFromHost(row::volume, 0.2f);
    CHECK_THAT(knob.shown(), WithinULP(0.7f, 0));
    CHECK(knob.update());
    CHECK_THAT(knob.shown(), WithinULP(0.2f, 0));
    CHECK_FALSE(knob.update());

    // The caption is the table's name until a layout sets a short one; a
    // screen reader reads the name whatever it is.
    CHECK(knob.caption() == "Volume");
    CHECK(knob.getTitle() == "Volume");
    knob.setCaption("Vol");
    CHECK(knob.caption() == "Vol");
    CHECK(knob.getTitle() == "Volume");
}

TEST_CASE("A stepper: its arrows step it, a click elsewhere shows it", "[gui][controls]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    toy::ToyRows rows;
    gui::Stepper stepper(rows, row::octave, theme, {});
    int shows = 0;
    stepper.onShowValue = [&](gui::Control&)
    {
        ++shows;
    };
    // The box is from y 18 to 44, its arrows from x 71 to 81.
    headless::click(stepper, {76.0f, 25.0f});
    CHECK(oneGesture(rows.log));
    CHECK_THAT(rows.value(row::octave), WithinULP(0.625f, 0));
    rows.log.clear();
    headless::click(stepper, {76.0f, 38.0f});
    headless::click(stepper, {76.0f, 38.0f});
    CHECK(kinds(rows.log).size() == 6);
    CHECK_THAT(rows.value(row::octave), WithinULP(0.375f, 0));
    CHECK(shows == 0);
    headless::click(stepper, {30.0f, 30.0f});
    CHECK(shows == 1);

    // At its last step, up sends nothing.
    rows.setFromHost(row::octave, 1.0f);
    rows.log.clear();
    headless::click(stepper, {76.0f, 25.0f});
    CHECK(rows.log.empty());
}

TEST_CASE("A toggle flips on a click, and once on a drag of a step", "[gui][controls]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    toy::ToyRows rows;
    gui::Toggle toggle(rows, row::retrig, theme, {});
    headless::click(toggle, {10.0f, 13.0f});
    CHECK(oneGesture(rows.log));
    CHECK_THAT(rows.value(row::retrig), WithinULP(1.0f, 0));
    headless::click(toggle, {10.0f, 13.0f});
    CHECK_THAT(rows.value(row::retrig), WithinULP(0.0f, 0));
    // A drag of a step flips it once, as a drag: no flip on release.
    rows.log.clear();
    headless::dragBy(toggle, {10.0f, 13.0f}, -20.0f);
    CHECK(oneGesture(rows.log));
    CHECK_THAT(rows.value(row::retrig), WithinULP(1.0f, 0));
}

TEST_CASE("A menu button: every entry, the current one ticked, a choice in one gesture", "[gui][controls]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    toy::ToyRows rows;
    gui::MenuButton button(rows, row::filterType, theme, {});
    const auto items = itemsOf(button.menu());
    REQUIRE(items.size() == 4);
    CHECK(items[0] == std::pair<juce::String, bool>{"Bypass", false});
    CHECK(items[1] == std::pair<juce::String, bool>{"Lowpass", true});
    CHECK(items[3] == std::pair<juce::String, bool>{"Highpass", false});

    button.choose(0); // dismissed
    button.choose(5); // no such item
    CHECK(rows.log.empty());
    button.choose(4);
    CHECK(oneGesture(rows.log));
    CHECK_THAT(rows.value(row::filterType), WithinULP(1.0f, 0));
    CHECK(button.update());
    CHECK(itemsOf(button.menu())[3].second);
}

TEST_CASE("A screen reader reads each control's name, value and actions", "[gui][controls]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    const gui::Interaction settings;
    toy::ToyRows rows;

    SECTION("JUCE gives no handler to a component without a window")
    {
        gui::Knob knob(rows, row::volume, theme, settings);
        CHECK(knob.getAccessibilityHandler() == nullptr);
    }
    SECTION("a knob: a slider with its name and the table's text, set in one gesture")
    {
        gui::Knob knob(rows, row::volume, theme, settings);
        knob.setCaption("Vol");
        const auto h = knob.createAccessibilityHandler();
        REQUIRE(h != nullptr);
        CHECK(h->getRole() == juce::AccessibilityRole::slider);
        CHECK(h->getTitle() == "Volume");
        auto* value = h->getValueInterface();
        REQUIRE(value != nullptr);
        CHECK_FALSE(value->isReadOnly());
        CHECK(value->getCurrentValueAsString() == "7.00");
        value->setValue(0.3);
        CHECK(oneGesture(rows.log));
        CHECK_THAT(rows.value(row::volume), WithinAbs(0.3f, exact));
        CHECK(value->getCurrentValueAsString() == "3.00");
        rows.log.clear();
        value->setValueAsString("5");
        CHECK(oneGesture(rows.log));
        CHECK_THAT(rows.value(row::volume), WithinAbs(0.5f, exact));
        rows.log.clear();
        value->setValueAsString("loud");
        CHECK(rows.log.empty());
        value->setValue(2.0);
        CHECK_THAT(rows.value(row::volume), WithinULP(1.0f, 0));
        CHECK_THAT(value->getRange().getInterval(), WithinULP(0.0, 0));
    }
    SECTION("a fader and a stepper: sliders; a stepper's steps as the interval, its entries as text")
    {
        gui::Fader fader(rows, row::pan, theme, settings);
        CHECK(fader.createAccessibilityHandler()->getRole() == juce::AccessibilityRole::slider);
        gui::Stepper stepper(rows, row::wave, theme, settings);
        const auto h = stepper.createAccessibilityHandler();
        CHECK(h->getRole() == juce::AccessibilityRole::slider);
        auto* value = h->getValueInterface();
        REQUIRE(value != nullptr);
        CHECK(value->getCurrentValueAsString() == "Saw");
        CHECK_THAT(value->getRange().getInterval(), WithinAbs(1.0 / 7.0, 1.0e-12));
        value->setValueAsString("Sine");
        CHECK(value->getCurrentValueAsString() == "Sine");
    }
    SECTION("a toggle: checkable, checked, toggled by its actions")
    {
        gui::Toggle toggle(rows, row::retrig, theme, settings);
        const auto h = toggle.createAccessibilityHandler();
        CHECK(h->getRole() == juce::AccessibilityRole::toggleButton);
        CHECK(h->getCurrentState().isCheckable());
        CHECK_FALSE(h->getCurrentState().isChecked());
        CHECK(h->getActions().invoke(juce::AccessibilityActionType::toggle));
        CHECK(h->getCurrentState().isChecked());
        CHECK(oneGesture(rows.log));
        CHECK(h->getActions().invoke(juce::AccessibilityActionType::press));
        CHECK_FALSE(h->getCurrentState().isChecked());
    }
    SECTION("a menu button: a combo box, read only, with its menu")
    {
        gui::MenuButton menu(rows, row::filterType, theme, settings);
        const auto h = menu.createAccessibilityHandler();
        CHECK(h->getRole() == juce::AccessibilityRole::comboBox);
        REQUIRE(h->getValueInterface() != nullptr);
        CHECK(h->getValueInterface()->isReadOnly());
        CHECK(h->getValueInterface()->getCurrentValueAsString() == "Lowpass");
        CHECK(h->getActions().contains(juce::AccessibilityActionType::showMenu));
        CHECK(h->getActions().contains(juce::AccessibilityActionType::press));
        CHECK_FALSE(h->getCurrentState().isCheckable());
    }
    SECTION("a knob, a fader, a stepper have no actions")
    {
        gui::Knob knob(rows, row::volume, theme, settings);
        CHECK_FALSE(knob.createAccessibilityHandler()->getActions().contains(juce::AccessibilityActionType::press));
    }
}

TEST_CASE("The focus ring: shown on focus, in the theme's colour", "[gui][controls]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    toy::ToyRows rows;
    gui::Knob knob(rows, row::volume, theme, {});
    const auto plain = headless::render(knob);
    knob.focusGained(juce::Component::focusChangedDirectly);
    const auto ring = headless::render(knob);
    CHECK(headless::differingPixels(plain, ring) > 100);
    // The ring's left edge, a 2 px line from x 0 to 2, halfway down.
    CHECK(headless::colourAt(ring, {1.0f, 42.0f}) == theme.colour.focus);
    knob.focusLost(juce::Component::focusChangedDirectly);
    CHECK(headless::differingPixels(plain, headless::render(knob)) == 0);
}

TEST_CASE("Every control drawn headless in every shape, at 1x and 2x", "[gui][controls]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    for (const auto knobShape : {gui::KnobShape::slab, gui::KnobShape::cap, gui::KnobShape::line})
    {
        for (const auto switchShape : {gui::SwitchShape::block, gui::SwitchShape::led, gui::SwitchShape::box})
        {
            INFO("shapes " << static_cast<int>(knobShape) << " " << static_cast<int>(switchShape));
            const auto theme = toy::toyTheme(knobShape, switchShape);
            toy::ToyRows rows;
            std::vector<std::unique_ptr<gui::Control>> controls;
            controls.push_back(std::make_unique<gui::Knob>(rows, row::volume, theme, gui::Interaction{}));
            controls.push_back(std::make_unique<gui::Knob>(rows, row::pan, theme, gui::Interaction{}));
            controls.push_back(std::make_unique<gui::Fader>(rows, row::volume, theme, gui::Interaction{}));
            controls.push_back(std::make_unique<gui::Stepper>(rows, row::octave, theme, gui::Interaction{}));
            controls.push_back(std::make_unique<gui::Toggle>(rows, row::retrig, theme, gui::Interaction{}));
            controls.push_back(std::make_unique<gui::MenuButton>(rows, row::filterType, theme, gui::Interaction{}));
            for (auto& c : controls)
            {
                INFO(c->getTitle());
                rows.setFromHost(c->index(), 0.0f);
                (void)c->update();
                const auto zero = headless::render(*c, 2.0f);
                CHECK(zero.getWidth() == 2 * c->getWidth());
                CHECK(zero.getHeight() == 2 * c->getHeight());
                rows.setFromHost(c->index(), 1.0f);
                (void)c->update();
                const auto one = headless::render(*c, 2.0f);
                CHECK(headless::differingPixels(zero, one) > 20);
                CHECK(headless::differingPixels(headless::render(*c), headless::render(*c)) == 0);
            }
        }
    }
}

TEST_CASE("A bipolar knob's arc starts at the centre", "[gui][controls]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme(gui::KnobShape::cap);
    toy::ToyRows rows;
    gui::Knob pan(rows, row::pan, theme, {});
    gui::Knob volume(rows, row::volume, theme, {});
    rows.setFromHost(row::pan, 0.5f);
    rows.setFromHost(row::volume, 0.5f);
    (void)pan.update();
    (void)volume.update();
    // At ½ the bipolar arc is empty: its lower left (7:30 to 12) is track.
    const auto p = headless::render(pan, 4.0f);
    const auto v = headless::render(volume, 4.0f);
    // The arc's radius is 23.5 around (32, 42): at 9 o'clock, x 8.5.
    CHECK(headless::colourAt(p, {8.5f, 42.0f}, 4.0f) == theme.colour.track);
    CHECK(headless::colourAt(v, {8.5f, 42.0f}, 4.0f) == theme.colour.accent);
}

TEST_CASE("The displays: the LCD's page, the meter's levels, the wheels, a panel", "[gui][controls]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();

    SECTION("the LCD shows a page, its selected line in the selection's colours")
    {
        gui::LcdPanel lcd(theme);
        const auto blank = headless::render(lcd);
        const std::vector<gui::LcdPanel::Line> lines{
            {.name = "Dry/Wet", .value = "25 %"},
            {.name = "Feedback", .value = "40 %"},
        };
        const gui::LcdPanel::Page delay{
            .title = "Delay",
            .lines = lines,
            .selected = 1,
            .enabled = true,
            .footer = "1: Init",
        };
        lcd.show(delay);
        CHECK(lcd.shown().lines.size() == 2);
        const auto page = headless::render(lcd);
        CHECK(headless::differingPixels(blank, page) > 200);
        // The second line's band, at its left: y 6 + 22 + 1 + 4 + 19 = 52.
        CHECK(headless::colourAt(page, {10.0f, 55.0f}) == theme.colour.lcdSelect);
        CHECK(headless::colourAt(page, {10.0f, 36.0f}) == theme.colour.lcdBack);
    }
    SECTION("the meter: true only for new levels; the over lamp lit")
    {
        gui::Meter meter(theme);
        CHECK_FALSE(meter.show({}));
        CHECK(meter.show({.left = 0.5f, .right = 1.0f, .overLeft = false, .overRight = true}));
        CHECK_FALSE(meter.show({.left = 0.5f, .right = 1.0f, .overLeft = false, .overRight = true}));
        const auto image = headless::render(meter);
        CHECK(headless::colourAt(image, {30.0f, 4.0f}) == theme.colour.meterOver);
        CHECK(headless::colourAt(image, {4.0f, 4.0f}) == theme.colour.track);
    }
    SECTION("the wheels: a drag over the height, the pitch's spring back, each move reported")
    {
        gui::Wheel bend(theme, "Pitch", true);
        gui::Wheel mod(theme, "Mod", false);
        CHECK_THAT(bend.position(), WithinULP(0.5f, 0));
        CHECK_THAT(mod.position(), WithinULP(0.0f, 0));
        std::vector<float> moves;
        bend.onMove = [&](float p)
        {
            moves.push_back(p);
        };
        mod.onMove = [&](float p)
        {
            moves.push_back(p);
        };
        // The face is 90 - 16 - 6 = 68 px tall: 34 px is half the range.
        headless::dragBy(mod, {14.0f, 60.0f}, -34.0f, 2);
        CHECK(moves == std::vector<float>{0.25f, 0.5f});
        moves.clear();
        headless::dragBy(bend, {14.0f, 40.0f}, 68.0f, 1);
        CHECK(moves == std::vector<float>{0.0f, 0.5f});
        CHECK_THAT(bend.position(), WithinULP(0.5f, 0));
        moves.clear();
        bend.setPosition(0.8f);
        CHECK(moves.empty());

        const auto h = mod.createAccessibilityHandler();
        CHECK(h->getRole() == juce::AccessibilityRole::slider);
        CHECK(h->getValueInterface()->getCurrentValueAsString() == "50 %");
        h->getValueInterface()->setValue(1.0);
        CHECK(moves == std::vector<float>{1.0f});
    }
    SECTION("a panel: its face and its title")
    {
        gui::Panel panel(theme, "Oscillator");
        panel.setSize(200, 100);
        CHECK(panel.content() == juce::Rectangle<int>(8, 34, 184, 60));
        const auto image = headless::render(panel);
        CHECK(headless::colourAt(image, {100.0f, 60.0f}) == theme.colour.panel);
        // A screen reader reads its title, and skips a panel without one.
        CHECK(panel.createAccessibilityHandler()->getTitle() == "Oscillator");
        CHECK_FALSE(panel.createAccessibilityHandler()->isIgnored());
        gui::Panel frame(theme, {});
        CHECK(frame.createAccessibilityHandler()->isIgnored());
    }
    SECTION("a meter in words, for a screen reader")
    {
        gui::Meter meter(theme);
        meter.setTitle("Output level");
        CHECK(meter.spoken() == "left silent, right silent");
        (void)meter.show({.left = 0.25f, .right = 1.0f, .overLeft = false, .overRight = true});
        const auto h = meter.createAccessibilityHandler();
        CHECK(h->getRole() == juce::AccessibilityRole::staticText);
        CHECK(h->getTitle() == "Output level");
        REQUIRE(h->getValueInterface() != nullptr);
        CHECK(h->getValueInterface()->isReadOnly());
        CHECK(h->getValueInterface()->getCurrentValueAsString() == "left -12 dB, right 0 dB over");
        // The scale's bottom, -60 dB, is the last level said.
        (void)meter.show({.left = 0.0011f, .right = 0.0009f, .overLeft = false, .overRight = false});
        CHECK(meter.spoken() == "left -59 dB, right silent");
    }
    SECTION("a key: white, black, held")
    {
        const juce::Image image(juce::Image::ARGB, 60, 40, true, juce::SoftwareImageType());
        {
            juce::Graphics g(image);
            gui::paintKey(g, theme, {0.0f, 0.0f, 20.0f, 40.0f}, false, false);
            gui::paintKey(g, theme, {20.0f, 0.0f, 20.0f, 40.0f}, false, true);
            gui::paintKey(g, theme, {40.0f, 0.0f, 20.0f, 40.0f}, true, true);
        }
        CHECK(image.getPixelAt(10, 20) == theme.colour.keyWhite);
        CHECK(image.getPixelAt(0, 20) == theme.colour.keyBlack);
        CHECK(image.getPixelAt(30, 20) == theme.colour.keyDown);
        CHECK(image.getPixelAt(50, 20) == theme.colour.keyDown);
    }
}
