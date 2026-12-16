// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The editor in a real window on macOS (M1.12 task 3, as decided;
// docs/plugin/platforms-and-window.md#as-built): what the headless harness
// can't see. The accessibility tree a screen reader walks, MENU pressed
// through its handler, the popups' look, size and end, the system's file
// chooser closed with the editor, and the tooltip. Labelled "window" in
// CTest: it opens windows on this desktop. A popup and a tip are measured as
// they first show, since how long JUCE keeps one depends on the mouse and on
// which application is active. Elsewhere than macOS the cases skip: they run
// the main run loop.

#include "window_support.hpp"

#include "browser.hpp"
#include "brutalis_info.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#ifdef __APPLE__

namespace
{

using brutalis::test::window::Instance;
using brutalis::test::window::MenuShape;
using brutalis::test::window::menuWindows;
using brutalis::test::window::modalCount;
using brutalis::test::window::runFor;
using brutalis::test::window::runUntil;
using brutalis::test::window::shapeOf;
using brutalis::test::window::Shown;
using brutalis::test::window::Tree;
using brutalis::test::window::walk;
using Catch::Matchers::WithinAbs;

namespace gui = anoesis::gui;

/// Long enough for a busy machine under ThreadSanitizer, where one turn of the
/// loop has taken 5 s; a popup comes in tens of milliseconds otherwise.
constexpr int patience = 10000;

Tree treeOf(brutalis::PluginEditor& e)
{
    const auto* root = e.getAccessibilityHandler();
    REQUIRE(root != nullptr);
    Tree t;
    walk(*root, t);
    return t;
}

juce::String valueOf(juce::Component& c)
{
    const auto* h = c.getAccessibilityHandler();
    REQUIRE(h != nullptr);
    const auto* v = h->getValueInterface();
    REQUIRE(v != nullptr);
    CHECK(v->isReadOnly());
    return v->getCurrentValueAsString();
}

/// The popup of 128, opened by a click on the program's name (it shows at
/// once).
void openPrograms(brutalis::PluginEditor& e)
{
    auto& tile = e.browserLine().tile(brutalis::BrowserLine::Part::name);
    gui::headless::click(tile, tile.getLocalBounds().getCentre().toFloat());
}

void closeMenus()
{
    (void)juce::PopupMenu::dismissAllActiveMenus();
    (void)runUntil([] { return modalCount() == 0; }, patience);
}

/// The popups on the screen at one moment, and the first one's look and shape.
struct PopupRead
{
    std::size_t count = 0;
    const juce::LookAndFeel* look = nullptr;
    MenuShape shape;
};

PopupRead readPopup()
{
    const auto windows = menuWindows();
    PopupRead r{.count = windows.size()};
    if (!windows.empty())
    {
        r.look = &windows.front()->getLookAndFeel();
        r.shape = shapeOf(*windows.front());
    }
    return r;
}

/// The popup as it first shows wears the editor's theme at the editor's
/// scale, and fits the display.
void checkPopup(const brutalis::PluginEditor& e, float scale, const PopupRead& popup)
{
    REQUIRE(popup.count == 1);
    CHECK(popup.look == &e.getLookAndFeel());
    const auto& s = popup.shape;
    CHECK(s.background.toString() == e.findColour(juce::PopupMenu::backgroundColourId).toString());
    CHECK_THAT(s.screenScale, WithinAbs(scale, 0.02));
    CHECK(s.fits);
}

const juce::TooltipWindow* tooltipIn(const juce::Component& parent)
{
    const auto& children = parent.getChildren();
    for (const auto* c : children)
    {
        if (const auto* t = dynamic_cast<const juce::TooltipWindow*>(c))
        {
            return t;
        }
    }
    return nullptr;
}

} // namespace

#endif

TEST_CASE("Window: a screen reader reaches every showing control, and nothing without a title", "[plugin][window]")
{
#ifndef __APPLE__
    SKIP("macOS only: it runs the main run loop");
#else
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    const Shown shown(*inst.processor);
    auto& e = *shown.editor;
    REQUIRE(runUntil([&] { return e.isShowing() && e.getPeer() != nullptr; }, patience) >= 0.0);

    const auto tree = treeOf(e);
    CHECK(e.getAccessibilityHandler()->getTitle() == brutalis::info::productName);
    for (const auto& untitled : tree.untitledExamples)
    {
        UNSCOPED_INFO(untitled);
    }
    CHECK(tree.untitled == 0);
    int showing = 0;
    for (std::size_t r = 0; r < e.controlCount(); ++r)
    {
        const auto& c = e.control(r);
        CAPTURE(c.getTitle().toStdString());
        showing += c.isShowing() ? 1 : 0;
        CHECK(tree.components.contains(&c) == c.isShowing());
    }
    CHECK(showing > 100);

    // What is only drawn isn't there: the design, the line around its tiles,
    // the keyboard, the corner.
    CHECK_FALSE(tree.components.contains(&e.design()));
    CHECK_FALSE(tree.components.contains(&e.browserLine()));
    CHECK_FALSE(tree.components.contains(e.find(brutalis::layout::keyboardId)));
    CHECK_FALSE(tree.components.contains(e.resizableCorner.get()));
    CHECK(tree.components.contains(&e.browserLine().tile(brutalis::BrowserLine::Part::name)));

    // The readouts and the display line read their values.
    auto* readouts = e.find(brutalis::layout::voicesId);
    REQUIRE(readouts != nullptr);
    CHECK(tree.components.contains(readouts));
    CHECK(readouts->getTitle() == "Voices");
    CHECK(valueOf(*readouts).startsWith("0 of "));
    auto& line = e.displayLine();
    CHECK(tree.components.contains(&line));
    auto& cutoff = e.control(brutalis::rowIndex("filter.a.cutoff").value_or(0));
    gui::headless::click(cutoff, cutoff.getLocalBounds().getCentre().toFloat());
    (void)e.tick();
    CHECK(valueOf(line).startsWith("Filter A Cutoff"));
    CHECK(valueOf(line).endsWith(line.value()));

    // The pages over the panels: nothing without a title there either.
    e.openBrowser(true);
    const auto browsing = treeOf(e);
    for (const auto& untitled : browsing.untitledExamples)
    {
        UNSCOPED_INFO(untitled);
    }
    CHECK(browsing.untitled == 0);
    e.openSettings(true);
    const auto settings = treeOf(e);
    for (const auto& untitled : settings.untitledExamples)
    {
        UNSCOPED_INFO(untitled);
    }
    CHECK(settings.untitled == 0);
    e.openSettings(false);

    // The handlers' bounds follow the zoom.
    const auto at100 = cutoff.getScreenBounds();
    e.setScale(1.5f);
    runFor(50);
    CHECK_THAT(cutoff.getScreenBounds().getWidth(), WithinAbs(1.5 * at100.getWidth(), 1.0));
    CHECK(treeOf(e).nodes == tree.nodes);
#endif
}

TEST_CASE("Window: MENU pressed as VoiceOver presses it opens its popup, in the theme and at the zoom",
          "[plugin][window]")
{
#ifndef __APPLE__
    SKIP("macOS only: it runs the main run loop");
#else
    const float scale = GENERATE(1.0f, 1.5f);
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    const Shown shown(*inst.processor);
    auto& e = *shown.editor;
    e.setScale(scale);
    runFor(50);
    const auto* h = e.menuButton().getAccessibilityHandler();
    REQUIRE(h != nullptr);
    REQUIRE(h->getActions().invoke(juce::AccessibilityActionType::press));
    // The press posts the click: the popup comes with the message loop.
    CHECK(menuWindows().empty());
    // Read by a message queued right behind the click. JUCE closes a popup the
    // mouse isn't over at its timer's next tick, and one turn of a slow build's
    // loop can open it and close it, so a poll between turns may never see it.
    std::optional<PopupRead> popup;
    REQUIRE(juce::MessageManager::callAsync([&popup] { popup = readPopup(); }));
    REQUIRE(runUntil([&popup] { return popup.has_value(); }, patience) >= 0.0);
    const auto read = popup.value_or(PopupRead{});
    checkPopup(e, scale, read);
    CHECK(read.shape.items == static_cast<int>(e.mainMenu().size()));
    closeMenus();
#endif
}

TEST_CASE("Window: the popup of 128 and a control's own popup wear the theme", "[plugin][window]")
{
#ifndef __APPLE__
    SKIP("macOS only: it runs the main run loop");
#else
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    const Shown shown(*inst.processor);
    auto& e = *shown.editor;
    runFor(50);
    openPrograms(e);
    const auto programs = readPopup();
    checkPopup(e, 1.0f, programs);
    CHECK(programs.shape.items == 128);
    CHECK(programs.shape.columns == 4);
    closeMenus();

    // A choice row's own list (libs/gui's MenuButton shows it itself).
    auto& wave = e.control(brutalis::rowIndex("osc.a1.wave").value_or(0));
    REQUIRE(wave.role() == gui::Control::Role::menu);
    gui::headless::click(wave, wave.getLocalBounds().getCentre().toFloat());
    checkPopup(e, 1.0f, readPopup());
    closeMenus();
#endif
}

TEST_CASE("Window: the editor takes its popup with it, and a choice on its way does nothing", "[plugin][window]")
{
#ifndef __APPLE__
    SKIP("macOS only: it runs the main run loop");
#else
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    auto shown = std::make_unique<Shown>(*inst.processor);
    runFor(50);
    const auto program = inst.processor->currentProgram();

    SECTION("closed while the popup is open")
    {
        openPrograms(*shown->editor);
        REQUIRE(menuWindows().size() == 1);
        shown->editor = nullptr;
        CHECK(menuWindows().empty());
    }
    SECTION("closed after a choice, before the message loop brings it")
    {
        openPrograms(*shown->editor);
        REQUIRE(menuWindows().size() == 1);
        menuWindows().front()->exitModalState(42);
        shown->editor = nullptr;
    }
    CHECK(runUntil([] { return modalCount() == 0; }, patience) >= 0.0);
    runFor(50);
    CHECK(inst.processor->currentProgram() == program);
#endif
}

TEST_CASE("Window: a menu's choice runs, and not once its target is gone", "[plugin][window]")
{
#ifndef __APPLE__
    SKIP("macOS only: it runs the main run loop");
#else
    const bool deleted = GENERATE(false, true);
    CAPTURE(deleted);
    const juce::ScopedJuceInitialiser_GUI juce;
    auto target = std::make_unique<juce::Component>();
    target->setBounds(200, 200, 60, 20);
    target->addToDesktop(0);
    target->setVisible(true);
    int chosen = 0;
    gui::showMenu({gui::action("One", [&chosen] { ++chosen; })}, *target);
    REQUIRE(menuWindows().size() == 1);
    // As a click on the first item ends the popup: its answer comes with the
    // message loop.
    menuWindows().front()->exitModalState(1);
    CHECK(chosen == 0);
    if (deleted)
    {
        target = nullptr;
    }
    REQUIRE(runUntil([] { return modalCount() == 0 && menuWindows().empty(); }, patience) >= 0.0);
    runFor(50);
    CHECK(chosen == (deleted ? 0 : 1));
#endif
}

TEST_CASE("Window: a file chooser closes with the editor, and its answer never runs", "[plugin][window]")
{
#ifndef __APPLE__
    SKIP("macOS only: it runs the main run loop");
#else
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;

    SECTION("the asker alone")
    {
        auto asker = std::make_unique<gui::ChooserAsker>();
        bool answered = false;
        asker->openFiles("Window test", "*.brutalisbank", false,
                         [&answered](const juce::Array<juce::File>& /*files*/) { answered = true; });
        CHECK(modalCount() == 1);
        runFor(300);
        asker = nullptr;
        CHECK(runUntil([] { return modalCount() == 0; }, patience) >= 0.0);
        runFor(200);
        CHECK_FALSE(answered);
    }
    SECTION("the editor's Bank > Load...")
    {
        juce::MemoryBlock before;
        {
            const Shown shown(*inst.processor);
            auto& e = *shown.editor;
            runFor(50);
            inst.processor->getStateInformation(before);
            REQUIRE(gui::choose(e.mainMenu(), {"Bank", "Load..."}));
            CHECK(modalCount() == 1);
            runFor(300);
            CHECK(e.isCurrentlyBlockedByAnotherModalComponent());
        }
        CHECK(runUntil([] { return modalCount() == 0; }, patience) >= 0.0);
        runFor(200);
        juce::MemoryBlock after;
        inst.processor->getStateInformation(after);
        CHECK(after == before);
    }
#endif
}

TEST_CASE("Window: the tooltip wears the display's colours, follows the zoom and stays in the editor",
          "[plugin][window]")
{
#ifndef __APPLE__
    SKIP("macOS only: it runs the main run loop");
#else
    const float scale = GENERATE(1.0f, 1.5f);
    CAPTURE(scale);
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    const Shown shown(*inst.processor);
    auto& e = *shown.editor;
    e.setScale(scale);
    runFor(50);
    auto* tips = const_cast<juce::TooltipWindow*>( // NOLINT(cppcoreguidelines-pro-type-const-cast): the editor's own
        tooltipIn(e.design()));
    REQUIRE(tips != nullptr);
    e.displayLine().notify("Could not load the bank: the file is not a Brutalis bank, or it was written by a later "
                           "version of Brutalis (Bank 7.brutalisbank)",
                           true);
    const auto text = e.displayLine().getTooltip();
    REQUIRE(text.isNotEmpty());
    const auto& c = e.theme().colour;
    CHECK(tips->findColour(juce::TooltipWindow::backgroundColourId) == c.lcdBack);
    CHECK(tips->findColour(juce::TooltipWindow::textColourId) == c.lcdText);

    const auto editor = e.getScreenBounds();
    std::optional<juce::Rectangle<int>> own;
    for (const auto at : {e.displayLine().getScreenBounds().getCentre(), editor.getBottomRight() - juce::Point(4, 4)})
    {
        tips->displayTip(at, text);
        REQUIRE(tips->isShowing());
        const auto onScreen = tips->getScreenBounds();
        CHECK(editor.contains(onScreen));
        CHECK_THAT(onScreen.getWidth(), WithinAbs(scale * static_cast<float>(tips->getWidth()), 1.5));
        // Its own size is the same at every scale: the zoom does the rest.
        CHECK(tips->getHeight() == own.value_or(tips->getBounds()).getHeight());
        own = tips->getBounds();
        tips->hideTip();
    }
#endif
}
