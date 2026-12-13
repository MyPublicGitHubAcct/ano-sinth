// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.11 task 2, stage 1 (docs/gui/design.md): the directions' contrast, the
// candidate interactions' gestures and values, the components drawn headless
// in every direction, and what a screen reader reads through each handler.

#include "design_candidates.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <memory>
#include <vector>

namespace
{

namespace gd = anoesis::test::gui_design;
namespace headless = anoesis::gui::headless;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinULP;
using Kind = gd::Call::Kind;

constexpr float exact = 1.0e-6f;

std::vector<Kind> kinds(const std::vector<gd::Call>& log)
{
    std::vector<Kind> out;
    out.reserve(log.size());
    for (const auto& c : log)
    {
        out.push_back(c.kind);
    }
    return out;
}

std::vector<float> sets(const std::vector<gd::Call>& log)
{
    std::vector<float> out;
    for (const auto& c : log)
    {
        if (c.kind == Kind::set)
        {
            out.push_back(c.value);
        }
    }
    return out;
}

/// One gesture holding one set.
bool oneGesture(const std::vector<gd::Call>& log)
{
    return kinds(log) == std::vector<Kind>{Kind::begin, Kind::set, Kind::end};
}

juce::ModifierKeys held(int flags)
{
    return juce::ModifierKeys(flags).withFlags(juce::ModifierKeys::leftButtonModifier);
}

const juce::Point<float> centre{32.0f, 40.0f};

} // namespace

TEST_CASE("Every direction's text and states meet WCAG 2.2 AA", "[gui][design-candidates]")
{
    CHECK_THAT(gd::contrast(juce::Colours::white, juce::Colours::black), WithinAbs(21.0, 1.0e-9));
    CHECK_THAT(gd::contrast(juce::Colours::white, juce::Colours::white), WithinAbs(1.0, 1.0e-9));
    // #767676 on white is the usual 4.54:1.
    CHECK_THAT(gd::contrast(juce::Colour(0xff767676), juce::Colours::white), WithinAbs(4.54, 0.01));

    const gd::FontSet system;
    for (const auto& theme : gd::directions(system))
    {
        for (const auto& p : gd::contrastPairs(theme))
        {
            INFO(theme.name << ": " << p.what << " " << gd::contrast(p.fore, p.back));
            CHECK(gd::contrast(p.fore, p.back) >= p.minimum);
        }
    }
}

TEST_CASE("A drag sends the candidate's values in one gesture", "[gui][design-candidates]")
{
    gd::DesignRows rows(gd::toyControls());
    const gd::Interaction settings; // 250 px, Shift 1/10, opened on the first move

    SECTION("through the knob: 100 px up from 0.25 is 0.65 at 250 px")
    {
        const juce::ScopedJuceInitialiser_GUI juce;
        const gd::Theme theme = gd::instrument(gd::Typefaces{});
        gd::ThemedKnob knob(rows, gd::row::volume, theme, settings);
        rows.setFromHost(gd::row::volume, 0.25f);
        headless::dragBy(knob, knob.getLocalBounds().toFloat().getCentre(), -100.0f, 10);
        const auto k = kinds(rows.log);
        REQUIRE(k.size() == 12);
        CHECK(k.front() == Kind::begin);
        CHECK(k.back() == Kind::end);
        CHECK_THAT(sets(rows.log).back(), WithinAbs(0.65f, exact));
    }
    SECTION("Shift: a tenth")
    {
        gd::Gesturer g(rows, gd::row::volume, settings);
        rows.setFromHost(gd::row::volume, 0.25f);
        g.press({32.0f, 100.0f}, held(juce::ModifierKeys::shiftModifier), centre);
        g.drag({32.0f, 0.0f}, held(juce::ModifierKeys::shiftModifier));
        g.release();
        CHECK_THAT(sets(rows.log).back(), WithinAbs(0.29f, exact));
    }
    SECTION("Shift pressed mid-drag continues from where the value is, or jumps")
    {
        for (const bool reanchors : {true, false})
        {
            rows.log.clear();
            rows.setFromHost(gd::row::volume, 0.25f);
            gd::Interaction s = settings;
            s.fineReanchors = reanchors;
            gd::Gesturer g(rows, gd::row::volume, s);
            g.press({32.0f, 100.0f}, held(0), centre);
            g.drag({32.0f, 50.0f}, held(0));
            g.drag({32.0f, 40.0f}, held(juce::ModifierKeys::shiftModifier));
            g.drag({32.0f, 0.0f}, held(juce::ModifierKeys::shiftModifier));
            g.release();
            const auto v = sets(rows.log);
            INFO("reanchors " << (reanchors ? "yes" : "no"));
            CHECK_THAT(v.front(), WithinAbs(0.45f, exact));
            if (reanchors)
            {
                // No jump: the value stays at Shift's press and moves by a tenth.
                REQUIRE(v.size() == 2);
                CHECK_THAT(v[1], WithinAbs(0.466f, exact));
            }
            else
            {
                // From the press's anchor at a tenth: it jumps back to 0.274.
                REQUIRE(v.size() == 3);
                CHECK_THAT(v[1], WithinAbs(0.274f, exact));
                CHECK_THAT(v[2], WithinAbs(0.29f, exact));
            }
        }
    }
    SECTION("Alt: a rotary drag follows the pointer's angle")
    {
        rows.setFromHost(gd::row::volume, 0.0f);
        gd::Gesturer g(rows, gd::row::volume, settings);
        g.press({32.0f, 60.0f}, held(juce::ModifierKeys::altModifier), centre);
        g.drag({32.0f, 10.0f}, held(juce::ModifierKeys::altModifier)); // 12 o'clock
        g.drag({62.0f, 40.0f}, held(juce::ModifierKeys::altModifier)); // 3 o'clock
        g.drag({2.0f, 40.0f}, held(juce::ModifierKeys::altModifier));  // 9 o'clock
        g.drag({20.0f, 70.0f}, held(juce::ModifierKeys::altModifier)); // below the sweep: its start
        g.release();
        const auto v = sets(rows.log);
        REQUIRE(v.size() == 4);
        CHECK_THAT(v[0], WithinAbs(0.5f, exact));
        CHECK_THAT(v[1], WithinAbs(5.0f / 6.0f, exact));
        CHECK_THAT(v[2], WithinAbs(1.0f / 6.0f, exact));
        CHECK_THAT(v[3], WithinULP(0.0f, 0));
    }
}

TEST_CASE("A click shows the value; a gesture opened on the press sends an empty one", "[gui][design-candidates]")
{
    gd::DesignRows rows(gd::toyControls());
    gd::Interaction settings;

    SECTION("opened on the first move: nothing")
    {
        gd::Gesturer g(rows, gd::row::volume, settings);
        g.press(centre, held(0), centre);
        g.release();
        CHECK(rows.log.empty());
        CHECK(g.clickedToShow());
    }
    SECTION("opened on the press: begin and end")
    {
        settings.open = gd::GestureOpen::onPress;
        gd::Gesturer g(rows, gd::row::volume, settings);
        g.press(centre, held(0), centre);
        g.release();
        CHECK(kinds(rows.log) == std::vector<Kind>{Kind::begin, Kind::end});
        CHECK(g.clickedToShow());
    }
    SECTION("a move that changes nothing opens nothing, and still shows the value")
    {
        gd::Gesturer g(rows, gd::row::volume, settings);
        g.press(centre, held(0), centre);
        g.drag({centre.x + 5.0f, centre.y}, held(0)); // sideways
        g.release();
        CHECK(rows.log.empty());
        CHECK(g.clickedToShow());
    }
}

TEST_CASE("A double-click resets in one gesture, or in three", "[gui][design-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const gd::Theme theme = gd::concrete(gd::Typefaces{});
    for (const auto open : {gd::GestureOpen::onFirstMove, gd::GestureOpen::onPress})
    {
        gd::DesignRows rows(gd::toyControls());
        gd::Interaction settings;
        settings.open = open;
        gd::ThemedKnob knob(rows, gd::row::volume, theme, settings);
        rows.setFromHost(gd::row::volume, 0.1f);
        headless::doubleClick(knob, {32.0f, 40.0f});
        CHECK_THAT(rows.value(gd::row::volume), WithinULP(0.7f, 0));
        if (open == gd::GestureOpen::onFirstMove)
        {
            CHECK(oneGesture(rows.log));
        }
        else
        {
            // Each press's empty gesture, then the reset's: seven calls.
            CHECK(kinds(rows.log) ==
                  std::vector<Kind>{Kind::begin, Kind::end, Kind::begin, Kind::end, Kind::begin, Kind::set, Kind::end});
        }
    }
}

TEST_CASE("The reset click and the menu click", "[gui][design-candidates]")
{
    gd::DesignRows rows(gd::toyControls());
    rows.setFromHost(gd::row::volume, 0.1f);

    SECTION("Cmd-click (Ctrl-click off macOS) resets, and doesn't drag")
    {
        const gd::Interaction settings;
        gd::Gesturer g(rows, gd::row::volume, settings);
        g.press(centre, held(juce::ModifierKeys::commandModifier), centre);
        g.drag({centre.x, centre.y - 50.0f}, held(juce::ModifierKeys::commandModifier));
        g.release();
        CHECK(oneGesture(rows.log));
        CHECK_THAT(rows.value(gd::row::volume), WithinULP(0.7f, 0));
    }
    SECTION("a right-click asks for the menu and changes nothing")
    {
        const gd::Interaction settings;
        gd::Gesturer g(rows, gd::row::volume, settings);
        g.press(centre, juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier), centre);
        g.release();
        CHECK(g.menuRequested());
        CHECK(rows.log.empty());
    }
    SECTION("Ctrl-click as the reset: on macOS JUCE reads it as the menu click")
    {
        gd::Interaction settings;
        settings.reset = gd::ResetClick::ctrl;
        gd::Gesturer g(rows, gd::row::volume, settings);
        g.press(centre, held(juce::ModifierKeys::ctrlModifier), centre);
        g.release();
#if JUCE_MAC
        CHECK(g.menuRequested());
        CHECK(rows.log.empty());
#else
        CHECK_FALSE(g.menuRequested());
        CHECK(oneGesture(rows.log));
#endif
    }
}

TEST_CASE("A stepped control under a drag sends only its steps, each once", "[gui][design-candidates]")
{
    gd::DesignRows rows(gd::toyControls());
    const auto drag50 = [&](const gd::Interaction& s, std::size_t control)
    {
        rows.log.clear();
        gd::Gesturer g(rows, control, s);
        g.press({32.0f, 100.0f}, held(0), centre);
        for (int m = 1; m <= 20; ++m)
        {
            g.drag({32.0f, 100.0f - (2.5f * static_cast<float>(m))}, held(0));
        }
        g.release();
        return sets(rows.log);
    };

    SECTION("16 px a step: 50 px is 3 of Octave's 9")
    {
        rows.setFromHost(gd::row::octave, 0.5f);
        const gd::Interaction s;
        const auto v = drag50(s, gd::row::octave);
        REQUIRE(v.size() == 3);
        CHECK_THAT(v[0], WithinULP(0.625f, 0));
        CHECK_THAT(v[1], WithinULP(0.75f, 0));
        CHECK_THAT(v[2], WithinULP(0.875f, 0));
    }
    SECTION("snapped from 250 px: 50 px is 2 of Octave's 9, and a switch needs 125 px")
    {
        gd::Interaction s;
        s.stepped = gd::SteppedDrag::snap;
        rows.setFromHost(gd::row::octave, 0.5f);
        const auto v = drag50(s, gd::row::octave);
        REQUIRE(v.size() == 2);
        CHECK_THAT(v[0], WithinULP(0.625f, 0));
        CHECK_THAT(v[1], WithinULP(0.75f, 0));
        rows.setFromHost(gd::row::retrig, 0.0f);
        CHECK(drag50(s, gd::row::retrig).empty());
        const gd::Interaction byPixels;
        CHECK(drag50(byPixels, gd::row::retrig) == std::vector<float>{1.0f});
    }
}

TEST_CASE("A wheel's notch is one step whatever the platform's delta", "[gui][design-candidates]")
{
    gd::DesignRows rows(gd::toyControls());
    const gd::Interaction settings;
    const auto notch = [](float deltaY, bool smooth)
    {
        juce::MouseWheelDetails w{};
        w.deltaY = deltaY;
        w.isSmooth = smooth;
        return w;
    };

    for (const float delta : {0.234375f, 10.0f / 256.0f})
    {
        rows.log.clear();
        rows.setFromHost(gd::row::volume, 0.5f);
        gd::Gesturer g(rows, gd::row::volume, settings);
        g.wheel(notch(delta, false));
        INFO("delta " << delta);
        CHECK(oneGesture(rows.log));
        CHECK_THAT(rows.value(gd::row::volume), WithinAbs(0.52f, exact));
    }
    SECTION("a stepped control: one step a notch")
    {
        rows.log.clear();
        rows.setFromHost(gd::row::octave, 0.5f);
        gd::Gesturer g(rows, gd::row::octave, settings);
        g.wheel(notch(-0.234375f, false));
        CHECK_THAT(rows.value(gd::row::octave), WithinULP(0.375f, 0));
    }
    SECTION("a trackpad: its delta's share of the range")
    {
        rows.log.clear();
        rows.setFromHost(gd::row::volume, 0.5f);
        gd::Gesturer g(rows, gd::row::volume, settings);
        g.wheel(notch(0.02f, true));
        CHECK_THAT(rows.value(gd::row::volume), WithinAbs(0.51f, exact));
    }
}

TEST_CASE("Keys move a focused control, each press one gesture", "[gui][design-candidates]")
{
    gd::DesignRows rows(gd::toyControls());
    const gd::Interaction settings;
    rows.setFromHost(gd::row::volume, 0.5f);
    gd::Gesturer g(rows, gd::row::volume, settings);

    CHECK(g.key(juce::KeyPress(juce::KeyPress::upKey)));
    CHECK_THAT(rows.value(gd::row::volume), WithinAbs(0.51f, exact));
    CHECK(g.key(juce::KeyPress(juce::KeyPress::downKey, juce::ModifierKeys::shiftModifier, 0)));
    CHECK_THAT(rows.value(gd::row::volume), WithinAbs(0.509f, exact));
    CHECK(g.key(juce::KeyPress(juce::KeyPress::pageUpKey)));
    CHECK_THAT(rows.value(gd::row::volume), WithinAbs(0.609f, exact));
    CHECK(g.key(juce::KeyPress(juce::KeyPress::deleteKey)));
    CHECK_THAT(rows.value(gd::row::volume), WithinULP(0.7f, 0));
    CHECK_FALSE(g.key(juce::KeyPress('a')));
    CHECK(kinds(rows.log).size() == 12);

    rows.setFromHost(gd::row::octave, 0.5f);
    gd::Gesturer steps(rows, gd::row::octave, settings);
    CHECK(steps.key(juce::KeyPress(juce::KeyPress::upKey)));
    CHECK_THAT(rows.value(gd::row::octave), WithinULP(0.625f, 0));
}

TEST_CASE("A screen reader reads each control's name, value and actions", "[gui][design-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    gd::DesignRows rows(gd::toyControls());
    const gd::Interaction settings;
    const gd::Theme theme = gd::drafting(gd::Typefaces{});

    SECTION("JUCE gives no handler to a component without a window")
    {
        gd::ThemedKnob knob(rows, gd::row::volume, theme, settings);
        CHECK(knob.getAccessibilityHandler() == nullptr);
    }
    SECTION("a knob: a slider with its name and the table's text, set in one gesture")
    {
        gd::ThemedKnob knob(rows, gd::row::volume, theme, settings);
        const auto h = knob.createAccessibilityHandler();
        REQUIRE(h != nullptr);
        CHECK(h->getRole() == juce::AccessibilityRole::slider);
        CHECK(h->getTitle() == "Volume");
        auto* value = h->getValueInterface();
        REQUIRE(value != nullptr);
        CHECK(value->getCurrentValueAsString() == "7.00");
        value->setValue(0.3);
        CHECK(oneGesture(rows.log));
        CHECK_THAT(rows.value(gd::row::volume), WithinAbs(0.3f, exact));
        CHECK(value->getCurrentValueAsString() == "3.00");
        rows.log.clear();
        value->setValueAsString("5");
        CHECK(oneGesture(rows.log));
        CHECK_THAT(rows.value(gd::row::volume), WithinAbs(0.5f, exact));
        CHECK_THAT(value->getRange().getInterval(), WithinULP(0.0, 0));
    }
    SECTION("a stepper: its steps as the interval, its entries as text")
    {
        gd::ThemedStepper stepper(rows, gd::row::wave, theme, settings);
        const auto h = stepper.createAccessibilityHandler();
        auto* value = h->getValueInterface();
        REQUIRE(value != nullptr);
        CHECK(value->getCurrentValueAsString() == "Saw");
        CHECK_THAT(value->getRange().getInterval(), WithinAbs(1.0 / 7.0, 1.0e-12));
        value->setValueAsString("Sine");
        CHECK(value->getCurrentValueAsString() == "Sine");
    }
    SECTION("a toggle: checkable, checked, toggled by its action")
    {
        gd::ThemedToggle toggle(rows, gd::row::retrig, theme, settings);
        const auto h = toggle.createAccessibilityHandler();
        CHECK(h->getRole() == juce::AccessibilityRole::toggleButton);
        CHECK(h->getCurrentState().isCheckable());
        CHECK_FALSE(h->getCurrentState().isChecked());
        CHECK(h->getActions().invoke(juce::AccessibilityActionType::toggle));
        CHECK(h->getCurrentState().isChecked());
        CHECK(oneGesture(rows.log));
    }
    SECTION("a menu button: a combo box, read only, with its menu")
    {
        gd::ThemedMenuButton menu(rows, gd::row::filterType, theme, settings);
        const auto h = menu.createAccessibilityHandler();
        CHECK(h->getRole() == juce::AccessibilityRole::comboBox);
        REQUIRE(h->getValueInterface() != nullptr);
        CHECK(h->getValueInterface()->isReadOnly());
        CHECK(h->getValueInterface()->getCurrentValueAsString() == "Lowpass");
        CHECK(h->getActions().contains(juce::AccessibilityActionType::showMenu));
    }
}

TEST_CASE("Every direction draws every component headless", "[gui][design-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const gd::FontSet system;
    const gd::Interaction settings;
    for (const auto& theme : gd::directions(system))
    {
        INFO(theme.name);
        gd::DesignRows rows(gd::toyControls());

        // A knob at 0 and at 1 differ, and its focus ring shows.
        gd::ThemedKnob knob(rows, gd::row::volume, theme, settings);
        rows.setFromHost(gd::row::volume, 0.0f);
        (void)knob.update();
        const auto zero = headless::render(knob, 2.0f);
        rows.setFromHost(gd::row::volume, 1.0f);
        (void)knob.update();
        const auto one = headless::render(knob, 2.0f);
        CHECK(zero.getWidth() == 128);
        CHECK(headless::differingPixels(zero, one) > 100);
        knob.showFocus(true);
        CHECK(headless::differingPixels(one, headless::render(knob, 2.0f)) > 100);

        // The sheet and the whole panel are drawn, the panel in its colours.
        gd::ComponentSheet sheet(rows, theme, settings);
        const auto s = headless::render(sheet);
        CHECK(s.getWidth() == sheet.getWidth());
        gd::WholePanel panel(rows, theme, settings);
        const auto p = headless::render(panel);
        CHECK(headless::colourAt(p, {5.0f, 5.0f}) == theme.colour.background);
        CHECK(panel.controls().size() == 22);
    }
}
