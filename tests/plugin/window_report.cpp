// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The editor in a real window on macOS (M1.12 task 3, stage 1;
// docs/plugin/platforms-and-window.md): what the headless harness can't see.
// The accessibility tree JUCE builds for a component with a window, MENU
// pressed through its handler (triggerClick(), asynchronous), the popups of
// MENU and of 128 on the screen at 100 % and 150 %, the system's file chooser
// and the editor closed while it or a popup is open, the tooltip window, and
// the editor's CPU in a window. Printed as the write-up's tables. Hidden: it
// opens windows and a file chooser on this machine's desktop. Run in
// relwithdebinfo (and the chooser case in asan) with
//   build/relwithdebinfo/tests/plugin/brutalis_plugin_tests_artefacts/RelWithDebInfo/brutalis_plugin_tests
//   "[window-report]"

#include "browser.hpp"
#include "parameter_table.hpp"
#include "plugin_editor.hpp"
#include "plugin_processor.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <typeinfo>
#include <utility>
#include <vector>

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <unistd.h>
#endif

namespace
{

#ifdef __APPLE__

namespace gui = anoesis::gui;

constexpr double rate = 48000.0;
constexpr int block = 64;

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

std::string_view yesNo(bool b)
{
    return b ? "yes" : "no";
}

std::string rect(juce::Rectangle<int> r)
{
    std::ostringstream s;
    s << r.getWidth() << " x " << r.getHeight() << " at (" << r.getX() << ", " << r.getY() << ")";
    return s.str();
}

/// Runs the main run loop (JUCE's message queue, timers and drawing) for a
/// time: JUCE's modal loops are off in the test runners.
void runFor(int millis)
{
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, millis / 1000.0, 0U);
}

/// Runs the loop until `done` holds, at most `millis`; the milliseconds it
/// took, or -1.
double runUntil(const std::function<bool()>& done, int millis)
{
    const auto start = std::chrono::steady_clock::now();
    const auto end = start + std::chrono::milliseconds(millis);
    while (std::chrono::steady_clock::now() < end)
    {
        if (done())
        {
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        }
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.005, 1U);
    }
    return -1.0;
}

double threadCpu()
{
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return static_cast<double>(t.tv_sec) + (static_cast<double>(t.tv_nsec) * 1e-9);
}

double processCpu()
{
    timespec t{};
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
    return static_cast<double>(t.tv_sec) + (static_cast<double>(t.tv_nsec) * 1e-9);
}

/// This process's windows on the screen, as the window server lists them
/// (bounds only: no screen-recording permission needed).
struct ServerWindows
{
    int count = 0;
    juce::Rectangle<int> largest;
};

ServerWindows serverWindows()
{
    ServerWindows out;
    const CFArrayRef list = CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly, kCGNullWindowID);
    if (list == nullptr)
    {
        return out;
    }
    const auto self = static_cast<int>(getpid());
    for (CFIndex i = 0; i < CFArrayGetCount(list); ++i)
    {
        const auto* info = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(list, i));
        const auto* pidNumber = static_cast<CFNumberRef>(CFDictionaryGetValue(info, kCGWindowOwnerPID));
        int pid = 0;
        if (pidNumber == nullptr || CFNumberGetValue(pidNumber, kCFNumberIntType, &pid) == 0U || pid != self)
        {
            continue;
        }
        ++out.count;
        const auto* boundsDict = static_cast<CFDictionaryRef>(CFDictionaryGetValue(info, kCGWindowBounds));
        CGRect r{};
        if (boundsDict != nullptr && CGRectMakeWithDictionaryRepresentation(boundsDict, &r))
        {
            const auto b = juce::Rectangle<double>(r.origin.x, r.origin.y, r.size.width, r.size.height).toNearestInt();
            if (b.getWidth() * b.getHeight() > out.largest.getWidth() * out.largest.getHeight())
            {
                out.largest = b;
            }
        }
    }
    CFRelease(list);
    return out;
}

/// JUCE's popup menu windows on the desktop (PopupMenu's MenuWindow is a
/// component named "menu").
std::vector<juce::Component*> menuWindows()
{
    std::vector<juce::Component*> out;
    const auto& desktop = juce::Desktop::getInstance();
    for (int i = 0; i < desktop.getNumComponents(); ++i)
    {
        auto* c = desktop.getComponent(i);
        if (c != nullptr && c->getName() == "menu" && c->isShowing())
        {
            out.push_back(c);
        }
    }
    return out;
}

int modalCount()
{
    return juce::ModalComponentManager::getInstance()->getNumModalComponents();
}

/// A popup's shape on the screen: its items are its children, laid out in
/// columns.
struct MenuShape
{
    juce::Rectangle<int> bounds;
    int items = 0;
    int columns = 0;
    int itemHeight = 0;
    double screenScale = 1.0; ///< its height on the screen over its own
    std::string look;         ///< its LookAndFeel's class
    juce::Colour background;
    bool fits = false;
    juce::Rectangle<int> userArea;
};

MenuShape shapeOf(const juce::Component& menu)
{
    MenuShape s;
    s.bounds = menu.getScreenBounds();
    std::set<int> xs;
    for (const auto* child : menu.getChildren())
    {
        if (child->isVisible() && child->getHeight() > 0)
        {
            ++s.items;
            xs.insert(child->getX());
            s.itemHeight = std::max(s.itemHeight, child->getHeight());
        }
    }
    s.columns = static_cast<int>(xs.size());
    const auto& lf = menu.getLookAndFeel();
    s.look = typeid(lf).name();
    s.background = menu.findColour(juce::PopupMenu::backgroundColourId);
    if (menu.getHeight() > 0)
    {
        s.screenScale = static_cast<double>(s.bounds.getHeight()) / menu.getHeight();
    }
    if (const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect(s.bounds))
    {
        s.userArea = display->userBounds.getSmallestIntegerContainer();
        s.fits = s.userArea.contains(s.bounds);
    }
    return s;
}

struct Instance
{
    juce::File root = juce::File::createTempFile("brutalis-window-report");
    std::unique_ptr<brutalis::SettingsStore> store;
    std::unique_ptr<brutalis::PluginProcessor> processor;

    Instance()
    {
        REQUIRE(root.createDirectory());
        store = std::make_unique<brutalis::SettingsStore>(root.getChildFile("Brutalis.settings"));
        (void)store->setContentFolder(root.getChildFile("Content").getFullPathName().toStdString());
        const brutalis::InstanceSettings settings;
        const brutalis::PluginProcessor::Options options{
            .seed = 3,
            .store = store.get(),
            .settings = settings,
        };
        processor = std::make_unique<brutalis::PluginProcessor>(options);
        processor->setRateAndBufferSizeDetails(rate, block);
        processor->prepareToPlay(rate, block);
    }
    ~Instance()
    {
        processor = nullptr;
        store = nullptr;
        (void)root.deleteRecursively();
    }
    Instance(const Instance&) = delete;
    Instance& operator=(const Instance&) = delete;
    Instance(Instance&&) = delete;
    Instance& operator=(Instance&&) = delete;
};

/// The editor as a host shows it: a window of its own on the desktop, the
/// system's chooser as its asker (none given), libs/gui's popups.
struct Shown
{
    std::unique_ptr<brutalis::PluginEditor> editor;
    double openMillis = 0.0;

    explicit Shown(brutalis::PluginProcessor& p)
    {
        const auto start = std::chrono::steady_clock::now();
        editor = std::make_unique<brutalis::PluginEditor>(p);
        editor->setTopLeftPosition(80, 80);
        // Borderless, as a host's view holds it: with a title bar, the
        // editor's fixed aspect would take the bar's height out of the
        // content and open it at 95 %.
        editor->addToDesktop(juce::ComponentPeer::windowHasDropShadow);
        editor->setVisible(true);
        openMillis = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    }
    ~Shown()
    {
        editor = nullptr;
        runFor(100);
    }
    Shown(const Shown&) = delete;
    Shown& operator=(const Shown&) = delete;
    Shown(Shown&&) = delete;
    Shown& operator=(Shown&&) = delete;
};

constexpr std::array roleNames{
    std::pair{juce::AccessibilityRole::button, "button"},
    std::pair{juce::AccessibilityRole::toggleButton, "toggleButton"},
    std::pair{juce::AccessibilityRole::radioButton, "radioButton"},
    std::pair{juce::AccessibilityRole::comboBox, "comboBox"},
    std::pair{juce::AccessibilityRole::image, "image"},
    std::pair{juce::AccessibilityRole::slider, "slider"},
    std::pair{juce::AccessibilityRole::label, "label"},
    std::pair{juce::AccessibilityRole::staticText, "staticText"},
    std::pair{juce::AccessibilityRole::editableText, "editableText"},
    std::pair{juce::AccessibilityRole::menuItem, "menuItem"},
    std::pair{juce::AccessibilityRole::menuBar, "menuBar"},
    std::pair{juce::AccessibilityRole::popupMenu, "popupMenu"},
    std::pair{juce::AccessibilityRole::table, "table"},
    std::pair{juce::AccessibilityRole::list, "list"},
    std::pair{juce::AccessibilityRole::listItem, "listItem"},
    std::pair{juce::AccessibilityRole::group, "group"},
    std::pair{juce::AccessibilityRole::dialogWindow, "dialogWindow"},
    std::pair{juce::AccessibilityRole::window, "window"},
    std::pair{juce::AccessibilityRole::scrollBar, "scrollBar"},
    std::pair{juce::AccessibilityRole::tooltip, "tooltip"},
    std::pair{juce::AccessibilityRole::ignored, "ignored"},
    std::pair{juce::AccessibilityRole::unspecified, "unspecified"},
};

std::string roleName(juce::AccessibilityRole r)
{
    for (const auto& [role, name] : roleNames)
    {
        if (role == r)
        {
            return name;
        }
    }
    return "other";
}

/// What a screen reader walks: every handler under the editor's.
struct Tree
{
    int nodes = 0;
    int ignored = 0;
    int untitled = 0; ///< not ignored, not a group, and no title
    int withValue = 0;
    int pressable = 0;
    std::map<std::string, int> roles;
    std::set<const juce::Component*> components;
    std::vector<std::string> untitledExamples;
};

void walk(const juce::AccessibilityHandler& h, Tree& t) // NOLINT(misc-no-recursion): a tree
{
    for (const auto* child : h.getChildren())
    {
        ++t.nodes;
        t.components.insert(&child->getComponent());
        const auto role = child->getRole();
        ++t.roles[roleName(role)];
        if (child->isIgnored())
        {
            ++t.ignored;
        }
        else if (role != juce::AccessibilityRole::group && child->getTitle().isEmpty())
        {
            ++t.untitled;
            const auto& component = child->getComponent();
            const auto* value = child->getValueInterface();
            t.untitledExamples.push_back(
                roleName(role) + ", " + typeid(component).name() + ", description \"" +
                child->getDescription().toStdString() + "\", value \"" +
                (value != nullptr ? value->getCurrentValueAsString().toStdString() : std::string{}) + "\", children " +
                std::to_string(child->getChildren().size()));
        }
        if (child->getValueInterface() != nullptr)
        {
            ++t.withValue;
        }
        if (child->getActions().contains(juce::AccessibilityActionType::press))
        {
            ++t.pressable;
        }
        walk(*child, t);
    }
}

#endif

} // namespace

TEST_CASE("Window report: opening, focus and the accessibility tree", "[.][window-report]")
{
#ifndef __APPLE__
    SKIP("macOS only: it runs the main run loop");
#else
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    const bool foregroundBefore = juce::Process::isForegroundProcess();
    const ServerWindows before = serverWindows();
    const double cpu0 = threadCpu();
    const auto wall0 = std::chrono::steady_clock::now();
    Shown shown(*inst.processor);
    auto& e = *shown.editor;
    const double untilShowing = runUntil([&] { return e.isShowing() && e.getPeer() != nullptr; }, 2000);
    runFor(500);
    const double openCpu = threadCpu() - cpu0;
    const double openWall = std::chrono::duration<double>(std::chrono::steady_clock::now() - wall0).count();
    const ServerWindows after = serverWindows();

    std::cout << "\n### Opening\n\n| | value |\n|---|---|\n";
    std::cout << "| construct, add to the desktop, show | " << fixed(shown.openMillis, 1) << " ms |\n";
    std::cout << "| until showing with a peer | " << fixed(untilShowing, 1) << " ms |\n";
    std::cout << "| message thread's CPU over the first " << fixed(openWall, 2) << " s | " << fixed(1000.0 * openCpu, 1)
              << " ms |\n";
    std::cout << "| the editor's bounds | " << rect(e.getScreenBounds()) << " |\n";
    std::cout << "| this process's windows on the screen before / after | " << before.count << " / " << after.count
              << " |\n";
    std::cout << "| frontmost process before / after | " << yesNo(foregroundBefore) << " / "
              << yesNo(juce::Process::isForegroundProcess()) << " |\n";

    // The tree a screen reader walks, from the editor's handler down.
    const auto* root = e.getAccessibilityHandler();
    REQUIRE(root != nullptr);
    Tree tree;
    walk(*root, tree);
    std::size_t showingRows = 0;
    std::size_t reachableRows = 0;
    std::size_t hiddenReachable = 0;
    for (std::size_t r = 0; r < e.controlCount(); ++r)
    {
        const auto& c = e.control(r);
        const bool reached = tree.components.contains(&c);
        if (c.isShowing())
        {
            ++showingRows;
            reachableRows += reached ? 1U : 0U;
        }
        else
        {
            hiddenReachable += reached ? 1U : 0U;
        }
    }
    std::cout << "\n### The accessibility tree (100 %)\n\n| | value |\n|---|---|\n";
    std::cout << "| the editor's own handler | " << roleName(root->getRole()) << ", \"" << root->getTitle() << "\" |\n";
    std::cout << "| handlers under it | " << tree.nodes << " |\n";
    const auto direct = root->getChildren();
    std::cout << "| of which its direct children | " << direct.size() << " |\n";
    std::string order;
    for (std::size_t i = 0; i < std::min<std::size_t>(direct.size(), 16); ++i)
    {
        order += (i == 0 ? "" : ", ") + direct[i]->getTitle().toStdString();
    }
    std::cout << "| the first 16 in the reader's order | " << order << " |\n";
    std::cout << "| ignored | " << tree.ignored << " |\n";
    std::cout << "| neither ignored nor a group, with no title | " << tree.untitled << " |\n";
    std::cout << "| with a value | " << tree.withValue << " |\n";
    std::cout << "| with a press action | " << tree.pressable << " |\n";
    std::cout << "| rows' controls showing / reached | " << showingRows << " / " << reachableRows << " |\n";
    std::cout << "| rows' controls hidden but reached | " << hiddenReachable << " |\n";
    for (const auto& [name, n] : tree.roles)
    {
        std::cout << "| role " << name << " | " << n << " |\n";
    }
    for (const auto& example : tree.untitledExamples)
    {
        std::cout << "| untitled | " << example << " |\n";
    }

    // A knob's handler and its screen bounds under the zoom.
    const auto cutoff = brutalis::rowIndex("filter.a.cutoff").value_or(0);
    const auto* knob = e.control(cutoff).getAccessibilityHandler();
    const auto at100 = e.control(cutoff).getScreenBounds();
    e.setScale(1.5f);
    runFor(300);
    const auto at150 = e.control(cutoff).getScreenBounds();
    Tree zoomed;
    walk(*root, zoomed);
    std::cout << "\n### A knob's handler under the zoom\n\n| | 100 % | 150 % |\n|---|---|---|\n";
    std::cout << "| Cutoff A's handler | " << yesNo(knob != nullptr) << " | "
              << yesNo(e.control(cutoff).getAccessibilityHandler() != nullptr) << " |\n";
    if (knob != nullptr)
    {
        std::cout << "| its title / value | \"" << knob->getTitle() << "\" / \""
                  << (knob->getValueInterface() != nullptr ? knob->getValueInterface()->getCurrentValueAsString()
                                                           : juce::String{})
                  << "\" | |\n";
    }
    std::cout << "| its screen bounds | " << rect(at100) << " | " << rect(at150) << " |\n";
    std::cout << "| handlers under the editor | " << tree.nodes << " | " << zoomed.nodes << " |\n";
    e.setScale(1.0f);
#endif
}

TEST_CASE("Window report: MENU pressed through its handler, and the popups", "[.][window-report]")
{
#ifndef __APPLE__
    SKIP("macOS only: it runs the main run loop");
#else
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    auto shown = std::make_unique<Shown>(*inst.processor);
    auto* e = shown->editor.get();
    runFor(400);

    // How long a popup lives while this process isn't the frontmost one (a
    // test runner started from a terminal): JUCE dismisses a popup when no
    // component of the process has focus and the mouse isn't over it.
    const auto lifetime = [&]
    {
        auto& tile = e->browserLine().tile(brutalis::BrowserLine::Part::name);
        gui::headless::click(tile, tile.getLocalBounds().getCentre().toFloat());
        const bool opened = !menuWindows().empty();
        const auto mouse = juce::Desktop::getMousePosition();
        const bool mouseOver = opened && menuWindows().front()->getScreenBounds().contains(mouse);
        const double gone = runUntil([] { return menuWindows().empty(); }, 1500);
        std::ostringstream s;
        s << "opened " << yesNo(opened) << ", the mouse over it " << yesNo(mouseOver) << ", "
          << (gone < 0.0 ? std::string{"still open after 1.5 s"} : "gone after " + fixed(gone, 0) + " ms");
        (void)juce::PopupMenu::dismissAllActiveMenus();
        runFor(300);
        return s.str();
    };
    std::cout << "\n### Focus and a popup's life\n\n| | value |\n|---|---|\n";
    std::cout << "| frontmost, as started | " << yesNo(juce::Process::isForegroundProcess()) << " |\n";
    std::cout << "| the popup of 128, as started | " << lifetime() << " |\n";
    juce::Process::makeForegroundProcess();
    e->toFront(true);
    (void)runUntil([] { return juce::Process::isForegroundProcess(); }, 1000);
    std::cout << "| frontmost, after makeForegroundProcess() alone | " << yesNo(juce::Process::isForegroundProcess())
              << " |\n";
    // A plugin shares its host's application, active while the host is: a
    // test runner becomes one by turning itself into a foreground
    // application (a Dock icon) first.
    juce::Process::setDockIconVisible(true);
    juce::Process::makeForegroundProcess();
    e->toFront(true);
    const double activeAfter = runUntil([] { return juce::Process::isForegroundProcess(); }, 3000);
    runFor(300);
    std::cout << "| frontmost, as a foreground application | " << yesNo(juce::Process::isForegroundProcess()) << " ("
              << fixed(activeAfter, 0) << " ms) |\n";
    std::cout << "| the editor's window focused | " << yesNo(e->getPeer() != nullptr && e->getPeer()->isFocused())
              << " |\n";
    std::cout << "| the popup of 128, frontmost | " << lifetime() << " |\n";

    std::cout << "\n### MENU pressed\n\n| how | a popup at once | a popup after | items |\n|---|---|---|---|\n";
    const auto pressed = [&](std::string_view how, const std::function<void()>& press)
    {
        press();
        const bool atOnce = !menuWindows().empty();
        const double ms = runUntil([] { return !menuWindows().empty(); }, 2000);
        const auto windows = menuWindows();
        const int items = windows.empty() ? 0 : shapeOf(*windows.front()).items;
        std::cout << "| " << how << " | " << yesNo(atOnce) << " | "
                  << (ms < 0.0 ? std::string{"none in 2 s"} : fixed(ms, 1) + " ms") << " | " << items << " |\n";
        (void)juce::PopupMenu::dismissAllActiveMenus();
        runFor(200);
    };
    pressed("the handler's press (VoiceOver's)",
            [&]
            {
                const auto* h = e->menuButton().getAccessibilityHandler();
                REQUIRE(h != nullptr);
                (void)h->getActions().invoke(juce::AccessibilityActionType::press);
            });
    pressed("triggerClick()", [&] { e->menuButton().triggerClick(); });
    pressed("a click (mouse events built by hand)",
            [&]
            {
                auto& b = e->menuButton();
                gui::headless::click(b, b.getLocalBounds().getCentre().toFloat());
            });

    const auto popup = [&](std::string_view which, float scale, const std::function<void()>& open)
    {
        e->setScale(scale);
        runFor(300);
        // Measured as soon as it shows: while this process isn't the active
        // application, JUCE closes it at its mouse timer's next tick unless
        // the mouse is over it.
        open();
        (void)runUntil([] { return !menuWindows().empty(); }, 2000);
        const auto windows = menuWindows();
        if (windows.empty())
        {
            std::cout << "| " << which << " | " << fixed(100.0 * scale, 0) << " % | none | | | | | | |\n";
            return;
        }
        const auto s = shapeOf(*windows.front());
        std::cout << "| " << which << " | " << fixed(100.0 * scale, 0) << " % | " << rect(s.bounds) << " | " << s.items
                  << " | " << s.columns << " | " << s.itemHeight << " | " << fixed(s.screenScale, 2) << " | "
                  << yesNo(s.fits) << " (" << rect(s.userArea) << ") | " << s.look << ", "
                  << s.background.toDisplayString(true) << " |\n";
        (void)juce::PopupMenu::dismissAllActiveMenus();
        runFor(200);
    };
    const auto openPrograms = [&]
    {
        auto& tile = e->browserLine().tile(brutalis::BrowserLine::Part::name);
        gui::headless::click(tile, tile.getLocalBounds().getCentre().toFloat());
    };
    const auto openMenu = [&]
    {
        e->menuButton().triggerClick();
    };
    const auto& palette = e->theme().colour;
    const auto& editorLook = e->getLookAndFeel();
    std::cout << "\n### The popups on the screen\n\nThe editor's LookAndFeel: " << typeid(editorLook).name()
              << "; its popup background: " << e->findColour(juce::PopupMenu::backgroundColourId).toDisplayString(true)
              << "; the theme's panel: " << palette.panel.toDisplayString(true) << "\n\n";
    std::cout << "| popup | scale | bounds | items | columns | item height | scale on "
                 "the screen | fits the display's user area | LookAndFeel, background "
                 "|\n|---|---|---|---|---|---|---|---|---|\n";
    for (const float scale : {1.0f, 1.5f, 2.0f})
    {
        popup("MENU", scale, openMenu);
        popup("the 128 programs", scale, openPrograms);
    }

    // The editor closed while the popup of 128 is open: the popup goes, and
    // no choice runs.
    e->setScale(1.0f);
    runFor(300);
    const auto program = inst.processor->currentProgram();
    openPrograms();
    (void)runUntil([] { return !menuWindows().empty(); }, 2000);
    const auto openBefore = menuWindows().size();
    shown->editor = nullptr;
    const double goneMs = runUntil([] { return menuWindows().empty(); }, 2000);
    runFor(300);
    std::cout << "\n### The editor closed while the popup of 128 is open\n\n| | value |\n|---|---|\n";
    std::cout << "| popups open before | " << openBefore << " |\n";
    std::cout << "| the popup gone after | " << (goneMs < 0.0 ? std::string{"not in 2 s"} : fixed(goneMs, 1) + " ms")
              << " |\n";
    std::cout << "| the program unchanged | " << yesNo(inst.processor->currentProgram() == program) << " |\n";
    shown = nullptr;
#endif
}

TEST_CASE("Window report: a file chooser, and the editor closed while it is open", "[.][window-report]")
{
#ifndef __APPLE__
    SKIP("macOS only: it runs the main run loop");
#else
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    std::cout
        << "\n### The system's file chooser\n\n| case | modal at launch | this process's windows: before / open / "
           "after | the largest open | modal after | the answer ran |\n|---|---|---|---|---|---|\n";

    // ChooserAsker alone, its answer a flag; destroyed while open.
    {
        auto asker = std::make_unique<gui::ChooserAsker>();
        bool answered = false;
        const auto w0 = serverWindows();
        asker->openFiles("Window report", "*.brutalisbank", false,
                         [&answered](const juce::Array<juce::File>& /*files*/) { answered = true; });
        const int modalAtLaunch = modalCount();
        runFor(1500);
        const auto w1 = serverWindows();
        asker = nullptr;
        runFor(800);
        const auto w2 = serverWindows();
        std::cout << "| ChooserAsker, destroyed while open | " << modalAtLaunch << " | " << w0.count << " / "
                  << w1.count << " / " << w2.count << " | " << rect(w1.largest) << " | " << modalCount() << " | "
                  << yesNo(answered) << " |\n";
    }

    // The editor's own: MENU > Bank > Load..., then the editor closed.
    {
        auto shown = std::make_unique<Shown>(*inst.processor);
        auto& e = *shown->editor;
        runFor(400);
        juce::MemoryBlock stateBefore;
        inst.processor->getStateInformation(stateBefore);
        const auto w0 = serverWindows();
        const bool chosen = gui::choose(e.mainMenu(), {"Bank", "Load..."});
        const int modalAtLaunch = modalCount();
        runFor(1500);
        const auto w1 = serverWindows();
        const bool blocked = e.isCurrentlyBlockedByAnotherModalComponent();
        shown = nullptr;
        runFor(800);
        const auto w2 = serverWindows();
        juce::MemoryBlock stateAfter;
        inst.processor->getStateInformation(stateAfter);
        std::cout << "| the editor's Bank > Load..., the editor closed while open | " << modalAtLaunch << " | "
                  << w0.count << " / " << w1.count << " / " << w2.count << " | " << rect(w1.largest) << " | "
                  << modalCount() << " | "
                  << (stateAfter == stateBefore ? "no (the session unchanged)" : "the session changed") << " |\n";
        std::cout << "\n| | value |\n|---|---|\n| the menu action found | " << yesNo(chosen)
                  << " |\n| the editor blocked by the chooser's modal state | " << yesNo(blocked) << " |\n";
    }
#endif
}

TEST_CASE("Window report: the tooltip window", "[.][window-report]")
{
#ifndef __APPLE__
    SKIP("macOS only: it runs the main run loop");
#else
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    const Shown shown(*inst.processor);
    auto& e = *shown.editor;
    runFor(400);

    juce::TooltipWindow* tips = nullptr;
    for (auto* child : e.getChildren())
    {
        if (auto* t = dynamic_cast<juce::TooltipWindow*>(child))
        {
            tips = t;
        }
    }
    REQUIRE(tips != nullptr);
    e.displayLine().notify("Could not load the bank: the file is not a Brutalis bank, or it was written by a later "
                           "version of Brutalis (Bank 7.brutalisbank)",
                           true);
    runFor(200);
    const auto text = e.displayLine().getTooltip();

    std::cout << "\n### The tooltip window\n\n| scale | where asked | shown at once, and later | bounds in the editor "
                 "| inside the editor "
                 "| on the desktop |\n|---|---|---|---|---|---|\n";
    for (const float scale : {1.0f, 1.5f})
    {
        e.setScale(scale);
        runFor(300);
        const auto line = e.displayLine().getScreenBounds();
        const auto corners = std::array{
            std::pair{"the display line", line.getCentre()},
            std::pair{"the editor's bottom right", e.getScreenBounds().getBottomRight() - juce::Point<int>(4, 4)},
        };
        for (const auto& [where, at] : corners)
        {
            // Measured at once: JUCE hides a tip shown by hand at its timer's
            // next tick unless the mouse is over one of its components.
            tips->displayTip(at, text);
            const bool atOnce = tips->isShowing();
            const auto b = tips->getBounds();
            runFor(300);
            std::cout << "| " << fixed(100.0 * scale, 0) << " % | " << where << " | " << yesNo(atOnce) << ", "
                      << yesNo(tips->isShowing()) << " 300 ms later | " << rect(b) << " | "
                      << yesNo(e.getLocalBounds().contains(b)) << " (" << e.getWidth() << " x " << e.getHeight()
                      << ") | " << yesNo(tips->isOnDesktop()) << " |\n";
            tips->hideTip();
            runFor(100);
        }
    }
    e.setScale(1.0f);
    const auto& c = e.theme().colour;
    const auto back = tips->findColour(juce::TooltipWindow::backgroundColourId);
    const auto fore = tips->findColour(juce::TooltipWindow::textColourId);
    std::cout << "\n| colour | value |\n|---|---|\n";
    std::cout << "| the tip's background / text | " << back.toDisplayString(true) << " / " << fore.toDisplayString(true)
              << " |\n";
    std::cout << "| the theme's background / panel / LCD | " << c.background.toDisplayString(true) << " / "
              << c.panel.toDisplayString(true) << " / " << c.lcdBack.toDisplayString(true) << " |\n";
    std::cout << "| the tip's text on its background | " << fixed(gui::contrast(fore, back.withAlpha(1.0f)), 2)
              << " : 1 |\n";
    std::cout << "| the tip's background against the panel | " << fixed(gui::contrast(back.withAlpha(1.0f), c.panel), 2)
              << " : 1 |\n";
    std::cout << "| the tip's text (characters) | " << text.length() << " |\n";
#endif
}

#ifdef __APPLE__
namespace
{

enum class Load : std::uint8_t
{
    rest,
    playing,
    fourRows,
    everyRow,
};

std::string_view loadName(Load l)
{
    switch (l)
    {
    case Load::rest:
        return "at rest";
    case Load::playing:
        return "playing a chord";
    case Load::fourRows:
        return "playing, 4 rows automated at 200 Hz";
    case Load::everyRow:
        return "playing, every row automated at 200 Hz";
    }
    return "";
}

/// The editor in its window for 3 s under a load: one row.
void cpuRow(float scale, Load load)
{
    const Instance inst;
    brutalis::PluginProcessor& p = *inst.processor;
    std::atomic<bool> stop{false};
    std::atomic<double> workerCpu{0.0};
    std::thread audio;
    std::thread host;
    if (load != Load::rest)
    {
        audio = std::thread(
            [&]
            {
                const double start = threadCpu();
                juce::AudioBuffer<float> buffer(2, block);
                juce::MidiBuffer midi;
                const auto period = std::chrono::duration<double>(block / rate);
                auto next = std::chrono::steady_clock::now();
                bool first = true;
                while (!stop.load())
                {
                    midi.clear();
                    if (first)
                    {
                        for (const int n : {48, 55, 60, 64})
                        {
                            midi.addEvent(juce::MidiMessage::noteOn(1, n, 0.8f), 0);
                        }
                        first = false;
                    }
                    p.processBlock(buffer, midi);
                    next += std::chrono::duration_cast<std::chrono::steady_clock::duration>(period);
                    std::this_thread::sleep_until(next);
                }
                workerCpu.fetch_add(threadCpu() - start);
            });
    }
    if (load == Load::fourRows || load == Load::everyRow)
    {
        host = std::thread(
            [&]
            {
                const double start = threadCpu();
                const std::size_t rows = brutalis::parameterTable().rows.size();
                const std::array four{
                    brutalis::rowIndex("filter.a.cutoff").value_or(0),
                    brutalis::rowIndex("filter.a.resonance").value_or(0),
                    brutalis::rowIndex("osc.a1.volume").value_or(0),
                    brutalis::rowIndex("mix.a").value_or(0),
                };
                int step = 0;
                while (!stop.load())
                {
                    const float v = static_cast<float>(step % 100) / 100.0f;
                    if (load == Load::fourRows)
                    {
                        for (const std::size_t r : four)
                        {
                            p.parameter(r).setValue(v);
                        }
                    }
                    else
                    {
                        for (std::size_t r = 0; r < rows; ++r)
                        {
                            p.parameter(r).setValue(v);
                        }
                    }
                    ++step;
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                workerCpu.fetch_add(threadCpu() - start);
            });
    }

    {
        const Shown shown(p);
        shown.editor->setScale(scale);
        runFor(600);
        const double main0 = threadCpu();
        const double process0 = processCpu();
        const double worker0 = workerCpu.load();
        constexpr int millis = 3000;
        runFor(millis);
        const double main1 = threadCpu();
        const double process1 = processCpu();
        stop.store(true);
        if (audio.joinable())
        {
            audio.join();
        }
        if (host.joinable())
        {
            host.join();
        }
        const double seconds = millis / 1000.0;
        const double others = process1 - process0 - (workerCpu.load() - worker0) - (main1 - main0);
        std::cout << "| " << fixed(100.0 * scale, 0) << " % | " << loadName(load) << " | "
                  << fixed(100.0 * (main1 - main0) / seconds, 1) << " | "
                  << fixed(100.0 * std::max(0.0, others) / seconds, 1) << " |\n";
    }
}

} // namespace
#endif

TEST_CASE("Window report: the editor's CPU in a window", "[.][window-report]")
{
#ifndef __APPLE__
    SKIP("macOS only: it runs the main run loop");
#else
    const juce::ScopedJuceInitialiser_GUI juce;
    std::cout << "\n### The editor's CPU in a window, 3 s each (% of one core)\n\n| scale | load | message thread | "
                 "other threads (drawing) |\n|---|---|---|---|\n";
    for (const float scale : {1.0f, 1.5f})
    {
        for (const auto load : {Load::rest, Load::playing, Load::fourRows, Load::everyRow})
        {
            cpuRow(scale, load);
        }
    }
#endif
}
