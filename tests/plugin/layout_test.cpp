// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The synth's layout as decided (M1.11 task 4, stage 2;
// docs/gui/layout.md#as-built): A. Part view, as data and as Brutalis's
// editor over the processor. Every item placed once (or elsewhere, with its
// reason), nothing overlapping at any view, the size, the clicks; Part
// select, the deck and the step page shown as the processor's cells say;
// the modulation menus, the cells and the display line; the deck's page in
// the session; cutoff in Hz as a per-user setting.

#include "editor_layout.hpp"
#include "instance_settings.hpp"
#include "menu_keys.hpp"
#include "parameter_table.hpp"
#include "parameter_text.hpp"
#include "plugin_editor.hpp"
#include "plugin_processor.hpp"
#include "session_layout.hpp"

#include "render_script.hpp"

#include <anoesis/test/golden.hpp>
#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <cstddef>
#include <fstream>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace
{

namespace sc = anoesis::test::script;
namespace headless = anoesis::gui::headless;
namespace layout = brutalis::layout;
namespace mod = anoesis::dsp::modulation;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinULP;

constexpr int block = 64;

std::size_t row(std::string_view id)
{
    const auto r = brutalis::rowIndex(id);
    REQUIRE(r.has_value());
    return r.value_or(0);
}

/// A processor of its own: a settings file in a temporary folder.
struct Instance
{
    juce::File root = juce::File::createTempFile("brutalis-layout");
    std::unique_ptr<brutalis::SettingsStore> store;
    std::unique_ptr<brutalis::PluginProcessor> processor;

    Instance()
    {
        REQUIRE(root.createDirectory());
        store = std::make_unique<brutalis::SettingsStore>(root.getChildFile("Brutalis.settings"));
        const brutalis::InstanceSettings settings;
        const brutalis::PluginProcessor::Options options{
            .seed = 3,
            .store = store.get(),
            .settings = settings,
        };
        processor = std::make_unique<brutalis::PluginProcessor>(options);
        processor->setRateAndBufferSizeDetails(sc::rate, block);
        processor->prepareToPlay(sc::rate, block);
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

    [[nodiscard]] brutalis::PluginProcessor& plugin() const
    {
        return *processor;
    }
};

/// Every item the editor holds: the rows, the 20 menus, the 7 cells the
/// editor shows (stage 1's 6 and the deck's page, ui.page), the readouts, the
/// keyboard and its wheels.
std::vector<std::string> editorItems()
{
    std::vector<std::string> ids;
    for (const auto& r : brutalis::parameterTable().rows)
    {
        ids.emplace_back(r.id);
    }
    for (std::size_t s = 0; s < brutalis::destinationMenus; ++s)
    {
        ids.push_back(brutalis::session::destinationName(s));
    }
    for (std::size_t m = 0; m < brutalis::miscMenus; ++m)
    {
        ids.push_back(brutalis::session::miscSourceName(m));
    }
    namespace s = brutalis::session;
    for (const auto n : {s::soloName, s::partName, s::pageName, s::deckPageName, s::linkName})
    {
        ids.emplace_back(n);
    }
    for (const auto n : {layout::meterId, layout::voicesId, layout::keyboardId, layout::bendId, layout::modWheelId})
    {
        ids.emplace_back(n);
    }
    return ids;
}

/// What the session keeps that the editor doesn't show, and why.
std::set<std::string> elsewhere()
{
    namespace s = brutalis::session;
    return {
        std::string{s::tuneName},     // the settings page (task 5)
        std::string{s::driftName},    // the settings page
        std::string{s::realtimeName}, // the settings page
        std::string{s::renderName},   // the settings page
        std::string{s::bankFileName}, // the browser (task 5)
        std::string{s::programNumberName}, std::string{s::factoryBankName},
        std::string{s::seedName},     // the engine's, never shown
        std::string{s::keyboardName}, // MENU's Show Keyboard (task 5)
        std::string{s::scaleName},    // MENU's Size
    };
}

std::vector<layout::View> views()
{
    std::vector<layout::View> all;
    for (int part = 0; part < 2; ++part)
    {
        for (std::size_t page = 0; page < brutalis::deckPageCount; ++page)
        {
            for (int step = 0; step < 2; ++step)
            {
                all.push_back({.part = part, .page = static_cast<int>(page), .stepPage = step});
            }
        }
    }
    return all;
}

void showView(brutalis::PluginProcessor& p, const layout::View& v)
{
    p.selectPart(static_cast<std::size_t>(v.part));
    p.showDeckPage(static_cast<std::size_t>(v.page));
    p.showStepPage(static_cast<std::size_t>(v.stepPage));
}

/// A menu's columns, a heading as "# name".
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

template <typename T>
T& component(const brutalis::PluginEditor& editor, std::string_view id)
{
    auto* c = dynamic_cast<T*>(editor.find(id));
    REQUIRE(c != nullptr);
    return *c;
}

} // namespace

TEST_CASE("Layout: every item placed once, or elsewhere with its reason", "[plugin][layout]")
{
    const auto& a = layout::editorLayout();
    const auto items = editorItems();
    CHECK(items.size() == 250); // stage 1's 251 and the deck's page, less Size and Keys (into MENU)
    for (const auto& id : items)
    {
        CAPTURE(id);
        CHECK(std::ranges::count_if(a.places, [&](const layout::Place& p) { return p.id == id; }) == 1);
    }
    // Nothing placed that isn't an item, but the display line, the browser
    // line and MENU.
    for (const auto& p : a.places)
    {
        CAPTURE(p.id);
        CHECK((std::ranges::find(items, p.id) != items.end() || p.id == layout::displayId ||
               p.id == layout::browserLineId || p.id == layout::menuId));
    }
    // Every name the session keeps is on the editor or elsewhere.
    const auto away = elsewhere();
    for (const auto& [section, name] : brutalis::session::names())
    {
        CAPTURE(section, name);
        const bool shown = std::ranges::find(items, name) != items.end();
        CHECK(shown != away.contains(name));
    }
}

TEST_CASE("Layout: nothing overlaps at any view, inside 1280 x 700 with the keyboard", "[plugin][layout]")
{
    const auto& a = layout::editorLayout();
    CHECK(a.size == juce::Point<int>(1252, 676));
    CHECK(a.keysHeight == 70); // hidden, the design is 70 shorter
    const juce::Rectangle<int> design(0, 0, a.size.x, a.size.y);
    for (const auto& p : a.places)
    {
        CAPTURE(p.id);
        CHECK(design.contains(p.bounds));
    }
    std::set<std::string> found;
    for (const auto& v : views())
    {
        for (std::size_t i = 0; i < a.places.size(); ++i)
        {
            const auto& p = a.places[i];
            if (!layout::shows(p.need, v))
            {
                continue;
            }
            for (std::size_t j = i + 1; j < a.places.size(); ++j)
            {
                const auto& q = a.places[j];
                // An on box sits over its tab's room on purpose.
                const bool over = p.overlay || q.overlay;
                if (layout::shows(q.need, v) && !over && p.bounds.intersects(q.bounds))
                {
                    found.insert(p.id + " and " + q.id);
                }
            }
        }
    }
    CHECK(found.empty());
    // The overlays: each an effect's or the arpeggiator's on box, inside the
    // deck's tabs' room, one per tab.
    const auto* tabs = layout::find(a, brutalis::session::deckPageName);
    REQUIRE(tabs != nullptr);
    int overlays = 0;
    for (const auto& p : a.places)
    {
        if (p.overlay)
        {
            CAPTURE(p.id);
            CHECK(p.id.ends_with(".on"));
            CHECK(tabs->bounds.contains(p.bounds));
            ++overlays;
        }
    }
    CHECK(overlays == 8);
}

TEST_CASE("Layout: one click reaches anything, 150 items at none", "[plugin][layout]")
{
    const auto& a = layout::editorLayout();
    int none = 0;
    int one = 0;
    int most = 0;
    for (const auto& id : editorItems())
    {
        const auto* p = layout::find(a, id);
        REQUIRE(p != nullptr);
        const int n = layout::clicksFromHome(p->need);
        none += n == 0 ? 1 : 0;
        one += n == 1 ? 1 : 0;
        most = std::max(most, n);
    }
    // Stage 1's 151 and the deck's tabs, now a cell of their own, less Size
    // and Keys (into MENU, task 5: a click away there).
    CHECK(none == 150);
    CHECK(one == 100);
    CHECK(most == 1);
    // As measured in stage 1.
    CHECK(layout::clicksFromHome(layout::find(a, "osc.b1.volume")->need) == 1);
    CHECK(layout::clicksFromHome(layout::find(a, "fx.delay.feedback")->need) == 1);
    CHECK(layout::clicksFromHome(layout::find(a, "fx.delay.on")->need) == 0);
    CHECK(layout::clicksFromHome(layout::find(a, "arp.step_09.transpose")->need) == 1);
    CHECK(layout::clicksFromHome(layout::find(a, brutalis::session::destinationName(5))->need) == 0);
}

TEST_CASE("Layout: the editor places every row at its place, shown at exactly the views that need it",
          "[plugin][layout]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    brutalis::PluginEditor editor(inst.plugin());
    const auto& a = layout::editorLayout();
    CHECK(editor.design().getWidth() == a.size.x);
    CHECK(editor.design().getHeight() == a.size.y);

    for (const auto& p : a.places)
    {
        CAPTURE(p.id);
        const auto* c = editor.find(p.id);
        REQUIRE(c != nullptr);
        if (p.id == layout::meterId || p.id == layout::voicesId)
        {
            // One component shows both readouts, over both places.
            const auto both =
                layout::find(a, layout::meterId)->bounds.getUnion(layout::find(a, layout::voicesId)->bounds);
            CHECK(c->getBounds() == both);
        }
        else
        {
            CHECK(c->getBounds() == p.bounds);
        }
    }
    // The amounts are dials alone, the destinations boxes alone.
    using Form = anoesis::gui::Control::Form;
    CHECK(editor.control(row("mod.lfo_1.amount_1")).form() == Form::compact);
    CHECK(editor.control(row("filter.a.cutoff")).form() == Form::full);
    CHECK(component<anoesis::gui::Control>(editor, brutalis::session::destinationName(0)).form() == Form::compact);
    CHECK(component<anoesis::gui::Control>(editor, brutalis::session::miscSourceName(0)).form() == Form::full);
    // Every control's caption is its place's, none where the place has none
    // (a step's velocity, under its transpose).
    CHECK(editor.control(row("filter.a.resonance")).caption() == "Reso");
    CHECK(editor.control(row("arp.step_01.velocity")).caption().isEmpty());
    for (const auto& p : a.places)
    {
        if (const auto* c = dynamic_cast<const anoesis::gui::Control*>(editor.find(p.id)))
        {
            CAPTURE(p.id);
            CHECK(c->caption() == p.caption);
        }
    }

    for (const auto& v : views())
    {
        CAPTURE(v.part, v.page, v.stepPage);
        showView(inst.plugin(), v);
        (void)editor.tick();
        CHECK(editor.view().part == v.part);
        CHECK(editor.view().page == v.page);
        CHECK(editor.view().stepPage == v.stepPage);
        for (const auto& p : a.places)
        {
            CAPTURE(p.id);
            CHECK(editor.find(p.id)->isVisible() == layout::shows(p.need, v));
        }
    }
}

TEST_CASE("Layout: Part select, the deck's tabs and the step page are the processor's cells", "[plugin][layout]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    brutalis::PluginEditor editor(inst.plugin());
    namespace s = brutalis::session;
    auto& part = component<anoesis::gui::Selector>(editor, s::partName);
    auto& deck = component<anoesis::gui::Selector>(editor, s::deckPageName);
    auto& steps = component<anoesis::gui::Selector>(editor, s::pageName);

    // Part select's B: the processor's part B, its panels shown at the tick.
    CHECK_FALSE(editor.control(row("osc.b1.volume")).isVisible());
    headless::click(part, part.entryArea(1).getCentre().toFloat());
    CHECK(inst.plugin().selectedPart() == 1);
    (void)editor.tick();
    CHECK(editor.control(row("osc.b1.volume")).isVisible());
    CHECK_FALSE(editor.control(row("osc.a1.volume")).isVisible());
    // Part A's amp envelope's link shows with either part.
    CHECK(editor.find(s::linkName)->isVisible());

    // The Delay tab (the deck's seventh): the delay's knobs.
    CHECK(editor.control(row("arp.time")).isVisible());
    headless::click(deck, deck.entryArea(6).getCentre().toFloat());
    CHECK(inst.plugin().deckPage() == 6);
    (void)editor.tick();
    CHECK(editor.control(row("fx.delay.feedback")).isVisible());
    CHECK_FALSE(editor.control(row("arp.time")).isVisible());
    // Every on box is shown whichever page is.
    CHECK(editor.control(row("fx.reverb.on")).isVisible());
    CHECK(editor.control(row("arp.on")).isVisible());

    // The step page on the arpeggiator's page.
    inst.plugin().showDeckPage(0);
    (void)editor.tick();
    headless::click(steps, steps.entryArea(1).getCentre().toFloat());
    CHECK(inst.plugin().stepPage() == 1);
    (void)editor.tick();
    CHECK(editor.control(row("arp.step_09.transpose")).isVisible());
    CHECK_FALSE(editor.control(row("arp.step_01.transpose")).isVisible());

    // A host's or a session's change: the selectors follow at the tick.
    inst.plugin().selectPart(0);
    inst.plugin().showDeckPage(4);
    (void)editor.tick();
    CHECK(part.chosen() == 0);
    CHECK(deck.chosen() == 4);
    CHECK(editor.control(row("fx.eq.bass")).isVisible());
}

TEST_CASE("Layout: the deck's page is a session cell, ui.page", "[plugin][layout]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    CHECK(brutalis::session::deckPageName == "ui.page");
    CHECK(brutalis::deckPageCount == 8);
    const Instance inst;
    CHECK(inst.plugin().deckPage() == 0);
    inst.plugin().showDeckPage(5);
    CHECK(inst.plugin().deckPage() == 5);
    inst.plugin().showDeckPage(99); // kept in the deck
    CHECK(inst.plugin().deckPage() == 7);
    inst.plugin().showDeckPage(5);

    juce::MemoryBlock session;
    inst.plugin().getStateInformation(session);
    const Instance other;
    other.plugin().setStateInformation(session.getData(), static_cast<int>(session.getSize()));
    CHECK(other.plugin().deckPage() == 5);
    const brutalis::PluginEditor reopened(other.plugin());
    CHECK(reopened.view().page == 5);
    CHECK(reopened.control(row("fx.reverb.size")).isVisible());

    // A session from before it (the corpus's, version 2): the first page.
    const Instance fresh;
    fresh.plugin().showDeckPage(3);
    juce::MemoryBlock old;
    REQUIRE(
        juce::File(juce::String(
                       (anoesis::test::defaultGoldenDirectory() / "sessions" / "version-2" / "init.session").string()))
            .loadFileAsData(old));
    fresh.plugin().setStateInformation(old.getData(), static_cast<int>(old.getSize()));
    CHECK(fresh.plugin().lastLoad().unknown == 0);
    CHECK(fresh.plugin().deckPage() == 0);
}

TEST_CASE("Layout: a slot's box is the destination menu in three headed columns", "[plugin][layout]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    brutalis::PluginEditor editor(inst.plugin());
    namespace s = brutalis::session;
    auto& slot = component<anoesis::gui::MenuButton>(editor, s::destinationName(5));
    CHECK(slot.table().name(slot.index()) == "LFO 1 Destination 2");

    const auto columns = columnsOf(slot.menu());
    REQUIRE(columns.size() == 3);
    CHECK(columns[0].size() == 14); // "-", the heading and 12
    CHECK(columns[1].size() == 7);
    CHECK(columns[2].size() == 10);
    CHECK(columns[0][0] == "-");
    CHECK(columns[0][1] == "# Oscillators");
    CHECK(columns[1][0] == "# Filters");
    CHECK(columns[2][0] == "# Misc");

    // Chosen: the processor's destination, shown at the tick.
    slot.choose(15);
    CHECK(inst.plugin().destination(5) == static_cast<mod::Destination>(14));
    (void)editor.tick();
    const auto& key = brutalis::menus::destinationKeys.at(14);
    CHECK(slot.table().text(slot.index(), slot.shown()) == juce::String(std::string{key.label}));

    // A misc source: "-" and the 11, no headings.
    auto& source = component<anoesis::gui::MenuButton>(editor, s::miscSourceName(2));
    CHECK(columnsOf(source.menu()).size() == 1);
    CHECK(source.menu().getNumItems() == static_cast<int>(mod::sourceCount));
    source.choose(2);
    CHECK(inst.plugin().miscSource(2) == static_cast<mod::Source>(1));
}

TEST_CASE("Layout: Solo and the AmpEnv link are switches on the processor's cells", "[plugin][layout]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    const brutalis::PluginEditor editor(inst.plugin());
    namespace s = brutalis::session;
    auto& solo = component<anoesis::gui::Toggle>(editor, s::soloName);
    auto& link = component<anoesis::gui::Toggle>(editor, s::linkName);
    solo.activate();
    CHECK(inst.plugin().solo());
    CHECK(solo.update());
    link.activate();
    CHECK(inst.plugin().ampLink());
    inst.plugin().setSolo(false);
    CHECK(solo.update());
    CHECK_THAT(solo.shown(), WithinULP(0.0f, 0));
}

TEST_CASE("Layout: the display line shows the control last pressed, its value as it moves", "[plugin][layout]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    brutalis::PluginEditor editor(inst.plugin());
    const auto& line = editor.displayLine();
    const auto reso = row("filter.a.resonance");
    const float before = inst.plugin().parameter(reso).getValue();

    // A click: the full name and the value, nothing changed.
    auto& knob = editor.control(reso);
    headless::click(knob, knob.getLocalBounds().getCentre().toFloat());
    (void)editor.tick();
    CHECK(line.name() == "Filter A Resonance");
    CHECK(line.value() == inst.plugin().parameter(reso).getText(before, 64));
    CHECK_THAT(inst.plugin().parameter(reso).getValue(), WithinULP(before, 0));

    // A slot's dial, which shows no value of its own: its value as dragged.
    const auto amount = row("mod.lfo_1.amount_1");
    auto& dial = editor.control(amount);
    headless::dragBy(dial, dial.getLocalBounds().getCentre().toFloat(), -25.0f);
    (void)editor.tick();
    CHECK(line.name() == editor.control(amount).table().name(amount));
    const float now = inst.plugin().parameter(amount).getValue();
    CHECK_THAT(now, WithinAbs(0.6f, 1.0e-4f));
    CHECK(line.value() == inst.plugin().parameter(amount).getText(now, 64));

    // A host's change to it: the next tick.
    inst.plugin().parameter(amount).setValueNotifyingHost(0.25f);
    (void)editor.tick();
    CHECK(line.value() == inst.plugin().parameter(amount).getText(0.25f, 64));

    // A menu too, as its press touches it (libs/gui's test presses one): its
    // full name.
    auto& slot = component<anoesis::gui::Control>(editor, brutalis::session::destinationName(0));
    REQUIRE(slot.onTouch);
    slot.onTouch(slot);
    (void)editor.tick();
    CHECK(line.name() == "Mod Env 1 Destination 1");
    CHECK(line.value() == "-");
}

TEST_CASE("Layout: the keyboard is five octaves and a C, C1 to C6", "[plugin][layout]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    const brutalis::PluginEditor editor(inst.plugin());
    const auto& keys = component<juce::MidiKeyboardComponent>(editor, layout::keyboardId);
    CHECK(keys.getRangeStart() == 36);
    CHECK(keys.getRangeEnd() == 96);
    CHECK(keys.getLowestVisibleKey() == 36);
    // All 36 white keys fit the strip.
    CHECK_THAT(keys.getKeyWidth() * 36.0f, WithinAbs(static_cast<float>(keys.getWidth()), 1.0));
}

TEST_CASE("Layout: cutoff in Hz, a per-user setting off by default, each knob's own term", "[plugin][layout]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    CHECK_FALSE(inst.plugin().cutoffInHz());
    const brutalis::PluginEditor editor(inst.plugin());
    const brutalis::EditorControls table(inst.plugin());
    const auto a = row("filter.a.cutoff");
    const auto control = row("filter_control.cutoff");
    const auto reso = row("filter.a.resonance");
    const auto& p = inst.plugin().parameter(a);
    // The knob at 5 (its middle).
    const float middle = 0.5f;
    CHECK(table.text(a, middle) == p.getText(middle, 64));

    CHECK(inst.plugin().setCutoffInHz(true));
    CHECK(inst.plugin().cutoffInHz());
    CHECK(table.text(a, middle) == "146.2 Hz");
    CHECK(table.text(control, middle) == "146.2 Hz");
    CHECK(table.text(row("filter.b.cutoff"), 0.0f) == "4.6 Hz");
    CHECK(table.text(a, 1.0f) == "4.68 kHz");
    // Other rows as the table has them; the host's text unchanged.
    CHECK(table.text(reso, middle) == inst.plugin().parameter(reso).getText(middle, 64));
    CHECK(p.getText(middle, 64) != "146.2 Hz");
    // The knob shows it at its next paint.
    CHECK(editor.control(a).table().text(a, middle) == "146.2 Hz");

    // The user's: kept in the per-user file, read by a new store.
    const brutalis::SettingsStore again(inst.store->file());
    CHECK(again.cutoffInHz());
    CHECK(inst.plugin().setCutoffInHz(false));
    const brutalis::SettingsStore off(inst.store->file());
    CHECK_FALSE(off.cutoffInHz());
}

TEST_CASE("Layout: the Hz text of a cutoff knob's own term", "[plugin][layout]")
{
    CHECK(brutalis::cutoffHzText(5.0f) == "146.2 Hz");
    CHECK(brutalis::cutoffHzText(0.0f) == "4.6 Hz");
    CHECK(brutalis::cutoffHzText(2.5f) == "25.8 Hz");
    CHECK(brutalis::cutoffHzText(7.5f) == "826.8 Hz");
    CHECK(brutalis::cutoffHzText(10.0f) == "4.68 kHz");
}
