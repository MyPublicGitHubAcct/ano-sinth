// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.11 task 2 (docs/gui/design.md#as-built): the interaction as decided, by
// the exact values and gestures each action sends (the stage-1 prototype's
// answers).

#include "toy_table.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <vector>

namespace
{

namespace gui = anoesis::gui;
namespace toy = anoesis::test::gui_toy;
namespace row = toy::row;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinULP;
using Kind = toy::Call::Kind;

constexpr float exact = 1.0e-6f;
const juce::Point<float> centre{32.0f, 40.0f};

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

std::vector<float> sets(const std::vector<toy::Call>& log)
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

bool oneGesture(const std::vector<toy::Call>& log)
{
    return kinds(log) == std::vector<Kind>{Kind::begin, Kind::set, Kind::end};
}

juce::ModifierKeys held(int flags)
{
    return juce::ModifierKeys(flags).withFlags(juce::ModifierKeys::leftButtonModifier);
}

} // namespace

TEST_CASE("The decided numbers", "[gui][interaction]")
{
    const gui::Interaction s;
    CHECK_THAT(s.dragPixels, WithinULP(250.0f, 0));
    CHECK_THAT(s.fineRatio, WithinULP(0.1f, 0));
    CHECK_THAT(s.pixelsPerStep, WithinULP(16.0f, 0));
    CHECK_THAT(s.wheelNotch, WithinULP(0.02f, 0));
    CHECK_THAT(s.smoothWheel, WithinULP(0.5f, 0));
    CHECK_THAT(s.keyStep, WithinULP(0.01f, 0));
    CHECK_THAT(s.keyFineStep, WithinULP(0.001f, 0));
}

TEST_CASE("A drag: 250 px for the range, Shift a tenth from where it is, Alt by angle", "[gui][interaction]")
{
    toy::ToyRows rows;
    const gui::Interaction settings;

    SECTION("100 px up from 0.25 is 0.65, in one gesture opened on the first change")
    {
        rows.setFromHost(row::volume, 0.25f);
        gui::Gesturer g(rows, row::volume, settings);
        g.press({32.0f, 100.0f}, held(0), centre);
        CHECK(rows.log.empty());
        CHECK(g.isDragging());
        for (int m = 1; m <= 10; ++m)
        {
            g.drag({32.0f, 100.0f - (10.0f * static_cast<float>(m))}, held(0));
        }
        g.release();
        CHECK_FALSE(g.isDragging());
        const auto k = kinds(rows.log);
        REQUIRE(k.size() == 12);
        CHECK(k.front() == Kind::begin);
        CHECK(k.back() == Kind::end);
        CHECK_THAT(sets(rows.log).back(), WithinAbs(0.65f, exact));
        CHECK_FALSE(g.clickedToShow());
    }
    SECTION("past the end: clamped, and each value once")
    {
        rows.setFromHost(row::volume, 0.9f);
        gui::Gesturer g(rows, row::volume, settings);
        g.press({32.0f, 300.0f}, held(0), centre);
        g.drag({32.0f, 200.0f}, held(0));
        g.drag({32.0f, 100.0f}, held(0));
        g.release();
        CHECK(sets(rows.log) == std::vector<float>{1.0f});
    }
    SECTION("Shift: a tenth")
    {
        rows.setFromHost(row::volume, 0.25f);
        gui::Gesturer g(rows, row::volume, settings);
        g.press({32.0f, 100.0f}, held(juce::ModifierKeys::shiftModifier), centre);
        g.drag({32.0f, 0.0f}, held(juce::ModifierKeys::shiftModifier));
        g.release();
        CHECK_THAT(sets(rows.log).back(), WithinAbs(0.29f, exact));
    }
    SECTION("Shift pressed mid-drag continues from where the value is")
    {
        rows.setFromHost(row::volume, 0.25f);
        gui::Gesturer g(rows, row::volume, settings);
        g.press({32.0f, 100.0f}, held(0), centre);
        g.drag({32.0f, 50.0f}, held(0));
        g.drag({32.0f, 40.0f}, held(juce::ModifierKeys::shiftModifier));
        g.drag({32.0f, 0.0f}, held(juce::ModifierKeys::shiftModifier));
        g.release();
        const auto v = sets(rows.log);
        REQUIRE(v.size() == 2);
        CHECK_THAT(v[0], WithinAbs(0.45f, exact));
        CHECK_THAT(v[1], WithinAbs(0.466f, exact));
        CHECK(oneGesture(std::vector<toy::Call>{rows.log.front(), rows.log[1], rows.log.back()}));
    }
    SECTION("and released mid-drag, the same")
    {
        rows.setFromHost(row::volume, 0.25f);
        gui::Gesturer g(rows, row::volume, settings);
        g.press({32.0f, 100.0f}, held(juce::ModifierKeys::shiftModifier), centre);
        g.drag({32.0f, 0.0f}, held(juce::ModifierKeys::shiftModifier)); // 0.29
        g.drag({32.0f, -10.0f}, held(0));                               // from 0.29 at -10
        g.drag({32.0f, -60.0f}, held(0));                               // +0.2
        g.release();
        const auto v = sets(rows.log);
        REQUIRE(v.size() == 2);
        CHECK_THAT(v[0], WithinAbs(0.29f, exact));
        CHECK_THAT(v[1], WithinAbs(0.49f, exact));
    }
    SECTION("Alt: a rotary drag follows the pointer's angle")
    {
        rows.setFromHost(row::volume, 0.0f);
        gui::Gesturer g(rows, row::volume, settings);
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
    SECTION("Alt on a stepped control: the nearest step")
    {
        rows.setFromHost(row::octave, 0.0f);
        gui::Gesturer g(rows, row::octave, settings);
        g.press({32.0f, 60.0f}, held(juce::ModifierKeys::altModifier), centre);
        g.drag({62.0f, 40.0f}, held(juce::ModifierKeys::altModifier)); // 5/6: step 6.67 -> 7
        g.release();
        CHECK(sets(rows.log) == std::vector<float>{0.875f});
    }
}

TEST_CASE("A click sends nothing and asks to show the value", "[gui][interaction]")
{
    toy::ToyRows rows;
    const gui::Interaction settings;
    gui::Gesturer g(rows, row::volume, settings);

    SECTION("a click")
    {
        g.press(centre, held(0), centre);
        g.release();
        CHECK(rows.log.empty());
        CHECK(g.clickedToShow());
    }
    SECTION("a move that changes nothing")
    {
        g.press(centre, held(0), centre);
        g.drag({centre.x + 5.0f, centre.y}, held(0)); // sideways
        g.release();
        CHECK(rows.log.empty());
        CHECK(g.clickedToShow());
    }
    SECTION("a drag that changed something isn't a click, even back where it began")
    {
        g.press(centre, held(0), centre);
        g.drag({centre.x, centre.y - 25.0f}, held(0));
        g.drag(centre, held(0));
        g.release();
        CHECK(kinds(rows.log) == std::vector<Kind>{Kind::begin, Kind::set, Kind::set, Kind::end});
        CHECK_FALSE(g.clickedToShow());
    }
    SECTION("the next press forgets the last click")
    {
        g.press(centre, held(0), centre);
        g.release();
        g.press(centre, held(0), centre);
        CHECK_FALSE(g.clickedToShow());
    }
}

TEST_CASE("The reset: a double-click or Cmd-click, each one gesture", "[gui][interaction]")
{
    toy::ToyRows rows;
    rows.setFromHost(row::volume, 0.1f);
    const gui::Interaction settings;
    gui::Gesturer g(rows, row::volume, settings);

    SECTION("a double-click")
    {
        // As JUCE delivers one: both presses and releases, then the call.
        for (int i = 0; i < 2; ++i)
        {
            g.press(centre, held(0), centre);
            g.release();
        }
        g.doubleClick();
        CHECK(oneGesture(rows.log));
        CHECK_THAT(rows.value(row::volume), WithinULP(0.7f, 0));
    }
    SECTION("Cmd-click (Ctrl-click off macOS) resets, and doesn't drag")
    {
        g.press(centre, held(juce::ModifierKeys::commandModifier), centre);
        CHECK_FALSE(g.isDragging());
        g.drag({centre.x, centre.y - 50.0f}, held(juce::ModifierKeys::commandModifier));
        g.release();
        CHECK(oneGesture(rows.log));
        CHECK_THAT(rows.value(row::volume), WithinULP(0.7f, 0));
        CHECK_FALSE(g.clickedToShow());
    }
}

TEST_CASE("The menu click: a right-click, and Ctrl-click on macOS", "[gui][interaction]")
{
    toy::ToyRows rows;
    rows.setFromHost(row::volume, 0.1f);
    const gui::Interaction settings;
    gui::Gesturer g(rows, row::volume, settings);

    g.press(centre, juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier), centre);
    g.drag({centre.x, centre.y - 50.0f}, juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier));
    g.release();
    CHECK(g.menuRequested());
    CHECK_FALSE(g.clickedToShow());
    CHECK(rows.log.empty());

    g.press(centre, held(juce::ModifierKeys::ctrlModifier), centre);
    g.release();
#if JUCE_MAC
    CHECK(g.menuRequested());
    CHECK(rows.log.empty());
#else
    // Off macOS Ctrl is the command key: the reset.
    CHECK_FALSE(g.menuRequested());
    CHECK(oneGesture(rows.log));
#endif

    g.press(centre, held(0), centre);
    CHECK_FALSE(g.menuRequested());
}

TEST_CASE("A stepped control under a drag: 16 px a step, each step once", "[gui][interaction]")
{
    toy::ToyRows rows;
    const gui::Interaction settings;
    const auto drag50 = [&](std::size_t control)
    {
        rows.log.clear();
        gui::Gesturer g(rows, control, settings);
        g.press({32.0f, 100.0f}, held(0), centre);
        for (int m = 1; m <= 20; ++m)
        {
            g.drag({32.0f, 100.0f - (2.5f * static_cast<float>(m))}, held(0));
        }
        g.release();
        return sets(rows.log);
    };

    rows.setFromHost(row::octave, 0.5f);
    const auto v = drag50(row::octave);
    REQUIRE(v.size() == 3);
    CHECK_THAT(v[0], WithinULP(0.625f, 0));
    CHECK_THAT(v[1], WithinULP(0.75f, 0));
    CHECK_THAT(v[2], WithinULP(0.875f, 0));
    CHECK(kinds(rows.log).size() == 5);

    // A switch flips at 16 px, not at half of 250.
    rows.setFromHost(row::retrig, 0.0f);
    CHECK(drag50(row::retrig) == std::vector<float>{1.0f});

    // 15 px is no step; down a step at -16.
    rows.setFromHost(row::octave, 0.5f);
    rows.log.clear();
    gui::Gesturer g(rows, row::octave, settings);
    g.press({32.0f, 100.0f}, held(0), centre);
    g.drag({32.0f, 85.0f}, held(0));
    CHECK(rows.log.empty());
    g.drag({32.0f, 116.0f}, held(0));
    g.release();
    CHECK(sets(rows.log) == std::vector<float>{0.375f});
}

TEST_CASE("A wheel's notch is 2 % or one step, whatever the platform's delta", "[gui][interaction]")
{
    toy::ToyRows rows;
    const gui::Interaction settings;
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
        rows.setFromHost(row::volume, 0.5f);
        gui::Gesturer g(rows, row::volume, settings);
        g.wheel(notch(delta, false));
        INFO("delta " << delta);
        CHECK(oneGesture(rows.log));
        CHECK_THAT(rows.value(row::volume), WithinAbs(0.52f, exact));
        g.wheel(notch(-delta, false));
        CHECK_THAT(rows.value(row::volume), WithinAbs(0.5f, exact));
    }
    SECTION("a stepped control: one step a notch")
    {
        rows.setFromHost(row::octave, 0.5f);
        gui::Gesturer g(rows, row::octave, settings);
        g.wheel(notch(-0.234375f, false));
        CHECK_THAT(rows.value(row::octave), WithinULP(0.375f, 0));
    }
    SECTION("a trackpad: its delta's share of the range; a stepped control a step when it adds up")
    {
        rows.setFromHost(row::volume, 0.5f);
        gui::Gesturer g(rows, row::volume, settings);
        g.wheel(notch(0.02f, true));
        CHECK_THAT(rows.value(row::volume), WithinAbs(0.51f, exact));

        rows.setFromHost(row::octave, 0.5f);
        rows.log.clear();
        gui::Gesturer s(rows, row::octave, settings);
        s.wheel(notch(0.125f, true)); // 0.0625 of a 0.125 step
        CHECK(rows.log.empty());
        s.wheel(notch(0.125f, true));
        CHECK(oneGesture(rows.log));
        CHECK_THAT(rows.value(row::octave), WithinULP(0.625f, 0));
        rows.log.clear();
        s.wheel(notch(0.125f, true)); // the carry starts again after a step
        CHECK(rows.log.empty());
    }
    SECTION("at the end: nothing sent")
    {
        rows.setFromHost(row::volume, 1.0f);
        rows.log.clear();
        gui::Gesturer g(rows, row::volume, settings);
        g.wheel(notch(0.234375f, false));
        CHECK(rows.log.empty());
    }
    SECTION("not while dragging")
    {
        rows.setFromHost(row::volume, 0.5f);
        rows.log.clear();
        gui::Gesturer g(rows, row::volume, settings);
        g.press(centre, held(0), centre);
        g.wheel(notch(0.234375f, false));
        CHECK(rows.log.empty());
    }
}

TEST_CASE("Keys move a focused control, each press one gesture", "[gui][interaction]")
{
    toy::ToyRows rows;
    const gui::Interaction settings;
    rows.setFromHost(row::volume, 0.5f);
    gui::Gesturer g(rows, row::volume, settings);

    CHECK(g.key(juce::KeyPress(juce::KeyPress::upKey)));
    CHECK_THAT(rows.value(row::volume), WithinAbs(0.51f, exact));
    CHECK(g.key(juce::KeyPress(juce::KeyPress::downKey, juce::ModifierKeys::shiftModifier, 0)));
    CHECK_THAT(rows.value(row::volume), WithinAbs(0.509f, exact));
    CHECK(g.key(juce::KeyPress(juce::KeyPress::pageUpKey)));
    CHECK_THAT(rows.value(row::volume), WithinAbs(0.609f, exact));
    CHECK(g.key(juce::KeyPress(juce::KeyPress::deleteKey)));
    CHECK_THAT(rows.value(row::volume), WithinULP(0.7f, 0));
    CHECK_FALSE(g.key(juce::KeyPress('a')));
    CHECK(kinds(rows.log).size() == 12);
    CHECK(g.key(juce::KeyPress(juce::KeyPress::homeKey)));
    CHECK_THAT(rows.value(row::volume), WithinULP(0.0f, 0));
    CHECK(g.key(juce::KeyPress(juce::KeyPress::endKey)));
    CHECK_THAT(rows.value(row::volume), WithinULP(1.0f, 0));
    // At the end: handled, nothing sent.
    rows.log.clear();
    CHECK(g.key(juce::KeyPress(juce::KeyPress::rightKey)));
    CHECK(rows.log.empty());

    rows.setFromHost(row::octave, 0.5f);
    gui::Gesturer steps(rows, row::octave, settings);
    CHECK(steps.key(juce::KeyPress(juce::KeyPress::upKey)));
    CHECK_THAT(rows.value(row::octave), WithinULP(0.625f, 0));
    CHECK(steps.key(juce::KeyPress(juce::KeyPress::pageDownKey)));
    CHECK_THAT(rows.value(row::octave), WithinULP(0.0f, 0));
}
