// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

// The editor in a real window on macOS (M1.12 task 3;
// docs/plugin/platforms-and-window.md#as-built): what the window tests
// (window_test.cpp) and the report (window_report.cpp) share. The main run
// loop run for a time, JUCE's popups found on the desktop and measured, a
// fresh processor, the editor shown as a host's view holds it, and the
// accessibility tree walked as a screen reader does. macOS only: elsewhere it
// is empty and the cases skip.

#ifdef __APPLE__

#include "parameter_table.hpp"
#include "plugin_editor.hpp"
#include "plugin_processor.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <CoreFoundation/CoreFoundation.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

namespace brutalis::test::window
{

namespace gui = anoesis::gui;

inline constexpr double rate = 48000.0;
inline constexpr int block = 64;

/// Runs the main run loop (JUCE's message queue, timers and drawing) for a
/// time: JUCE's modal loops are off in the test runners.
inline void runFor(int millis)
{
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, millis / 1000.0, 0U);
}

/// Runs the loop until `done` holds, at most `millis`; the milliseconds it
/// took, or -1.
inline double runUntil(const std::function<bool()>& done, int millis)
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
    // The last turn may have run past the end, and done it.
    if (done())
    {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    }
    return -1.0;
}

/// JUCE's popup menu windows on the desktop (PopupMenu's MenuWindow is a
/// component named "menu").
inline std::vector<juce::Component*> menuWindows()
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

inline int modalCount()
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

inline MenuShape shapeOf(const juce::Component& menu)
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
    juce::File root = juce::File::createTempFile("brutalis-window");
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

inline constexpr std::array roleNames{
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

inline std::string roleName(juce::AccessibilityRole r)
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

inline void walk(const juce::AccessibilityHandler& h, Tree& t) // NOLINT(misc-no-recursion): a tree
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

} // namespace brutalis::test::window

#endif
