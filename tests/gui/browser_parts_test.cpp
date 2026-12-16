// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.11 task 5, stage 2 (docs/gui/browser.md#as-built): what the browser,
// the menus and the settings page needed of libs/gui, on the toy model:
// menus as data and their popup, the asker, the worker, a tile, a locked
// control's padlock and an armed learn's ring, a panel's menu, and the
// display line's notices.

#include "toy_table.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

namespace
{

namespace gui = anoesis::gui;
namespace headless = anoesis::gui::headless;
namespace toy = anoesis::test::gui_toy;
namespace row = toy::row;

/// A menu of three levels and every kind of entry.
gui::Menu sampleMenu(std::vector<juce::String>& ran)
{
    gui::Menu inner;
    inner.push_back(gui::action("Deep", [&ran] { ran.emplace_back("Deep"); }));
    gui::Menu sub;
    sub.push_back(gui::heading("Heading"));
    sub.push_back(gui::ticked("Ticked", true, [&ran] { ran.emplace_back("Ticked"); }));
    sub.push_back(gui::submenu("Inner", std::move(inner)));
    gui::Menu m;
    m.push_back(gui::action("First", [&ran] { ran.emplace_back("First"); }));
    m.push_back(gui::separator());
    m.push_back(gui::inactive("Off"));
    m.push_back(gui::submenu("Sub", std::move(sub)));
    auto right = gui::action("Right", [&ran] { ran.emplace_back("Right"); });
    right.right = "CC 74";
    m.push_back(right);
    return m;
}

} // namespace

TEST_CASE("Menus as data: texts, paths, choosing, and JUCE's popup with each entry at its ID", "[gui][menus]")
{
    std::vector<juce::String> ran;
    const auto m = sampleMenu(ran);
    CHECK(gui::texts(m) == std::vector<juce::String>{"First", "-", "( ) Off", "Sub", "Right"});
    CHECK(gui::texts(m[3].submenu()) == std::vector<juce::String>{"# Heading", "[x] Ticked", "Inner"});
    CHECK(gui::actions(m) == std::vector<std::vector<juce::String>>{
                                 {"First"},
                                 {"Sub", "Ticked"},
                                 {"Sub", "Inner", "Deep"},
                                 {"Right"},
                             });
    CHECK(gui::choose(m, {"Sub", "Inner", "Deep"}));
    CHECK_FALSE(gui::choose(m, {"Off"}));     // disabled
    CHECK_FALSE(gui::choose(m, {"Sub"}));     // a submenu does nothing itself
    CHECK_FALSE(gui::choose(m, {"Missing"})); // none
    CHECK(gui::find(m, {"Sub", "Heading"}) == nullptr);
    CHECK(ran == std::vector<juce::String>{"Deep"});
    CHECK(m[3].hasSub());
    CHECK_FALSE(m[0].hasSub());
    CHECK(m[0].submenu().empty());

    // JUCE's popup: the IDs in the order the entries come, a submenu's after
    // its own; the right-hand text as the shortcut.
    std::vector<const gui::MenuEntry*> byId;
    const auto popup = gui::popup(m, &byId);
    REQUIRE(byId.size() == 5);
    CHECK(byId[0]->text == "First");
    CHECK(byId[1]->text == "Off");
    CHECK(byId[2]->text == "Ticked");
    CHECK(byId[3]->text == "Deep");
    CHECK(byId[4]->text == "Right");
    std::vector<juce::String> items;
    for (juce::PopupMenu::MenuItemIterator it(popup, true); it.next();)
    {
        const auto& item = it.getItem();
        if (item.itemID > 0)
        {
            items.push_back(juce::String(item.itemID) + " " + item.text + (item.isTicked ? " x" : "") +
                            (item.isEnabled ? "" : " off") + " " + item.shortcutKeyDescription);
        }
    }
    CHECK(items == std::vector<juce::String>{"1 First ", "2 Off off ", "3 Ticked x ", "4 Deep ", "5 Right CC 74"});
}

TEST_CASE("The worker: a job on its own thread, its last part on the message thread at poll()", "[gui][worker]")
{
    gui::Worker worker;
    CHECK_FALSE(worker.busy());
    CHECK_FALSE(worker.poll());
    std::atomic<bool> release{false};
    const auto caller = std::this_thread::get_id();
    std::thread::id ranOn;
    std::thread::id finishedOn;
    REQUIRE(worker.start(
        [&]() -> std::function<void()>
        {
            ranOn = std::this_thread::get_id();
            while (!release.load())
            {
                std::this_thread::yield();
            }
            return [&finishedOn]
            {
                finishedOn = std::this_thread::get_id();
            };
        }));
    CHECK(worker.busy());
    // One at a time.
    CHECK_FALSE(worker.start([]() -> std::function<void()> { return {}; }));
    CHECK_FALSE(worker.poll()); // not finished
    release = true;
    CHECK(worker.finish());
    CHECK_FALSE(worker.busy());
    CHECK(ranOn != caller);
    CHECK(finishedOn == caller);

    // poll() runs a finished job's part and frees the worker.
    int done = 0;
    REQUIRE(worker.start(
        [&done]() -> std::function<void()>
        {
            return [&done]
            {
                ++done;
            };
        }));
    while (!worker.poll())
    {
        std::this_thread::yield();
    }
    CHECK(done == 1);
    CHECK_FALSE(worker.busy());
    // A job with nothing left for the message thread.
    REQUIRE(worker.start([]() -> std::function<void()> { return {}; }));
    CHECK(worker.finish());
    CHECK_FALSE(worker.finish());
}

TEST_CASE("The scripted asker answers at once and records what was asked", "[gui][asker]")
{
    headless::ScriptedAsker asker;
    asker.files.add(juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("a.toy"));
    asker.file = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("b.toy");
    juce::Array<juce::File> opened;
    juce::File saved;
    juce::File folder;
    asker.openFiles("Open", "*.toy", true, [&](const juce::Array<juce::File>& f) { opened = f; });
    asker.saveFile("Save", "*.toy", {}, [&](const juce::File& f) { saved = f; });
    asker.chooseFolder("Folder", {}, [&](const juce::File& f) { folder = f; });
    CHECK(opened.size() == 1);
    CHECK(saved == asker.file);
    CHECK(folder == asker.file);
    CHECK(asker.asked == juce::StringArray{"Open", "Save", "Folder"});
    CHECK(asker.patterns == juce::StringArray{"*.toy", "*.toy", ""});
    const auto flags =
        gui::chooserFlags({juce::FileBrowserComponent::openMode, juce::FileBrowserComponent::canSelectFiles});
    CHECK(flags == (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles));
}

TEST_CASE("A tile: a click presses it, a right-click opens its menu, a screen reader presses it as a button",
          "[gui][tile]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    gui::Tile tile("Next program");
    tile.setSize(30, 20);
    int presses = 0;
    int menus = 0;
    tile.onPress = [&presses]
    {
        ++presses;
    };
    tile.onMenu = [&menus]
    {
        ++menus;
    };
    tile.draw = [](juce::Graphics& g, juce::Rectangle<float> area)
    {
        g.setColour(juce::Colours::red);
        g.fillRect(area);
    };
    headless::click(tile, {10.0f, 10.0f});
    CHECK(presses == 1);
    headless::click(tile, {10.0f, 10.0f}, juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier));
    CHECK(menus == 1);
    CHECK(presses == 1);
    const auto image = headless::render(tile);
    CHECK(headless::colourAt(image, {15.0f, 10.0f}) == juce::Colours::red);
    const auto handler = tile.createAccessibilityHandler();
    REQUIRE(handler != nullptr);
    CHECK(handler->getRole() == juce::AccessibilityRole::button);
    CHECK(handler->getTitle() == "Next program");
    CHECK(handler->getActions().invoke(juce::AccessibilityActionType::press));
    CHECK(presses == 2);
    CHECK(handler->getActions().invoke(juce::AccessibilityActionType::showMenu));
    CHECK(menus == 2);
}

TEST_CASE("A locked control shows a padlock and an armed learn a dashed ring, each in a few pixels", "[gui][marks]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    const gui::Interaction settings;
    toy::ToyRows rows;
    gui::Knob knob(rows, row::volume, theme, settings);
    knob.setSize(46, 64);
    const auto plain = headless::render(knob);
    CHECK_FALSE(knob.locked());
    CHECK(knob.setLocked(true));
    CHECK_FALSE(knob.setLocked(true)); // no change
    CHECK(knob.locked());
    const auto padlocked = headless::render(knob);
    const auto lockPixels = headless::differingPixels(plain, padlocked);
    CHECK(lockPixels > 20);
    CHECK(lockPixels < 120); // the value left readable
    // The padlock in the ink colour at the top right.
    CHECK(headless::colourAt(padlocked, {41.0f, 8.0f}) == theme.colour.heading);

    CHECK(knob.setLocked(false));
    CHECK(headless::differingPixels(plain, headless::render(knob)) == 0);
    CHECK(knob.setLearning(true));
    const auto ringed = headless::render(knob);
    CHECK(headless::differingPixels(plain, ringed) > 100);
    CHECK(knob.learning());
    CHECK(knob.setLearning(false));
    CHECK(headless::differingPixels(plain, headless::render(knob)) == 0);
}

TEST_CASE("A panel with a menu shows its arrow; a click on it or a right-click on the title opens the menu",
          "[gui][panel-menu]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    gui::Panel panel(theme, "Filter A");
    panel.setSize(200, 120);
    const auto plain = headless::render(panel);
    int opened = 0;
    panel.onMenu = [&opened]
    {
        ++opened;
    };
    const auto withArrow = headless::render(panel);
    CHECK(headless::differingPixels(plain, withArrow) > 0);
    const auto arrow = panel.menuArea();
    CHECK(arrow.getRight() <= 200);
    headless::click(panel, arrow.getCentre().toFloat());
    CHECK(opened == 1);
    headless::click(panel, {20.0f, 8.0f}, juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier));
    CHECK(opened == 2);
    headless::click(panel, {20.0f, 8.0f}); // a left click on the title: nothing
    headless::click(panel, {100.0f, 100.0f}, juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier));
    CHECK(opened == 2); // the content: the controls' own menus
}

TEST_CASE("The display line's notice: shown until the next touch, a warning marked, cut with the whole in its tooltip",
          "[gui][notices]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    const toy::ToyRows rows;
    gui::DisplayLine line(theme);
    line.setSize(360, 24);
    line.watch(rows, row::volume);
    (void)line.update();
    CHECK(line.name() == rows.name(row::volume));
    CHECK(line.notice().isEmpty());
    CHECK(gui::DisplayLine(theme).spoken().isEmpty()); // nothing touched yet

    const juce::String longText =
        "Loaded bank Leads and Basses 2026; slots 73, 90, 101 and 1 more were damaged and are Init";
    line.notify(longText, true);
    CHECK(line.notice() == longText);
    CHECK(line.warning());
    CHECK(line.getTooltip() == longText);
    // A screen reader reads the notice, whole, as the line's value.
    const auto handler = line.createAccessibilityHandler();
    REQUIRE(handler != nullptr);
    CHECK(handler->getRole() == juce::AccessibilityRole::staticText);
    CHECK(handler->getTitle() == "Display");
    const auto* spoken = handler->getValueInterface();
    REQUIRE(spoken != nullptr);
    CHECK(spoken->isReadOnly());
    CHECK(spoken->getCurrentValueAsString() == longText);
    // Drawn cut: the start kept, the warning colour, an ellipsis at the end.
    const auto image = headless::render(line);
    bool warningInk = false;
    for (int x = 0; x < 40 && !warningInk; ++x)
    {
        for (int y = 4; y < 20 && !warningInk; ++y)
        {
            warningInk =
                headless::colourAt(image, {static_cast<float>(x), static_cast<float>(y)}) == theme.colour.meterOver;
        }
    }
    CHECK(warningInk);
    CHECK(gui::DisplayLine::cut(longText, theme.lcdFont(), 340.0f).endsWith(juce::String::fromUTF8("\xe2\x80\xa6")));
    CHECK(gui::DisplayLine::cut("Saved", theme.lcdFont(), 340.0f) == "Saved");

    // The next touch shows the control again; the tooltip goes.
    line.watch(rows, row::pan);
    CHECK(line.notice().isEmpty());
    CHECK(line.getTooltip().isEmpty());
    (void)line.update();
    CHECK(line.name() == rows.name(row::pan));
    // And the touched control's name and value.
    CHECK(spoken->getCurrentValueAsString() == line.name() + ": " + line.value());
    line.setLeft("5: Brass");
    CHECK(line.spoken() == "5: Brass, " + line.name() + ": " + line.value());
    line.setLeft({});
    line.notify("Saved Leads.brutalisbank", false);
    CHECK_FALSE(line.warning());
    line.clearNotice();
    CHECK(line.notice().isEmpty());
}
