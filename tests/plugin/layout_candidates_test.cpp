// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The synth's layout candidates (M1.11 task 4, stage 1; docs/gui/layout.md):
// what the editor holds, each candidate reaching all of it once without a
// collision at any view, the clicks to each item, the views a click opens,
// and every control in a candidate a processor call.

#include "layout_candidates.hpp"

#include "parameter_table.hpp"
#include "plugin_processor.hpp"
#include "session_layout.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace
{

namespace lc = brutalis::layout_candidates;
namespace headless = anoesis::gui::headless;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

struct Fixture
{
    juce::ScopedJuceInitialiser_GUI juce;
    juce::File root = juce::File::createTempFile("brutalis-layout");
    std::unique_ptr<brutalis::SettingsStore> store;
    std::unique_ptr<brutalis::PluginProcessor> processor;

    Fixture()
    {
        (void)root.createDirectory();
        store = std::make_unique<brutalis::SettingsStore>(root.getChildFile("Brutalis.settings"));
        const brutalis::InstanceSettings settings;
        processor = std::make_unique<brutalis::PluginProcessor>(
            brutalis::PluginProcessor::Options{.seed = 5, .store = store.get(), .settings = settings});
        processor->setRateAndBufferSizeDetails(48000.0, 256);
        processor->prepareToPlay(48000.0, 256);
    }
    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;
    Fixture(Fixture&&) = delete;
    Fixture& operator=(Fixture&&) = delete;
    ~Fixture()
    {
        processor = nullptr;
        (void)root.deleteRecursively();
    }
};

} // namespace

TEST_CASE("Layout candidates: what the editor holds", "[plugin][layout-candidates]")
{
    const auto items = lc::editorItems();
    const auto count = [&](lc::ItemKind k)
    {
        return std::ranges::count_if(items, [k](const lc::Item& i) { return i.kind == k; });
    };
    CHECK(count(lc::ItemKind::row) == 220);
    CHECK(count(lc::ItemKind::menu) == 20);
    CHECK(count(lc::ItemKind::cell) == 6);
    CHECK(count(lc::ItemKind::readout) == 2);
    CHECK(count(lc::ItemKind::keys) == 3);

    // Every name the session keeps outside the rows is on the editor, or
    // elsewhere with a reason. ui.page came with the decision (stage 2); the
    // candidates' decks are their views' own, as measured.
    const auto away = lc::elsewhere();
    for (const auto& [section, name] : brutalis::session::names())
    {
        if (name == brutalis::session::deckPageName)
        {
            continue;
        }
        const bool onEditor = std::ranges::any_of(items, [&](const lc::Item& i) { return i.id == name; });
        const bool left = std::ranges::any_of(away, [&](const lc::Elsewhere& e) { return e.id == name; });
        INFO(section << " " << name);
        CHECK(onEditor != left);
    }
    for (const auto& e : away)
    {
        CHECK(!e.reason.empty());
    }
}

TEST_CASE("Layout candidates: each reaches everything once, without a collision, in 1280 x 700",
          "[plugin][layout-candidates]")
{
    for (const auto c : lc::candidates)
    {
        const auto a = lc::arrange(c);
        INFO(std::string(lc::nameOf(c)) << ": " << a.size.x << " x " << a.size.y);
        const auto r = lc::reach(a);
        CHECK(r.missing.empty());
        CHECK(r.twice.empty());
        CHECK(r.unknown.empty());
        const auto hits = lc::collisions(a);
        for (const auto& h : hits)
        {
            UNSCOPED_INFO(h);
        }
        CHECK(hits.empty());
        // Task 3's decision: the design fits 1280 x 800 at 100 % with the
        // keyboard, less 100 px for a host's and the system's bars.
        CHECK(a.size.x <= 1280);
        CHECK(a.size.y <= 700);
        CHECK(a.keysHeight > 0);
    }
}

TEST_CASE("Layout candidates: the clicks to each item", "[plugin][layout-candidates]")
{
    const auto a = lc::arrange(lc::Candidate::partView);
    const auto b = lc::arrange(lc::Candidate::bothParts);
    const auto c = lc::arrange(lc::Candidate::pages);

    // A: part B behind Part select; the effects behind their tabs; the
    // arpeggiator's second page behind the page switch.
    CHECK(lc::clicksTo(a, "osc.a1.volume") == 0);
    CHECK(lc::clicksTo(a, "osc.b1.volume") == 1);
    CHECK(lc::clicksTo(a, "mod.lfo_1.amount_1") == 0);
    CHECK(lc::clicksTo(a, "fx.delay.feedback") == 1);
    CHECK(lc::clicksTo(a, "fx.delay.on") == 0);
    CHECK(lc::clicksTo(a, "arp.step_09.velocity") == 1);
    CHECK(lc::clicks(a).most == 1);

    // B: both parts and the modulation at home; the arpeggiator a tab away.
    CHECK(lc::clicksTo(b, "osc.b1.volume") == 0);
    CHECK(lc::clicksTo(b, "mod.lfo_1.amount_1") == 0);
    CHECK(lc::clicksTo(b, "arp.step_01.velocity") == 1);
    CHECK(lc::clicksTo(b, "arp.step_09.velocity") == 2);
    CHECK(lc::clicks(b).most == 2);

    // C: the Voice page at home; every other page a tab away.
    CHECK(lc::clicksTo(c, "osc.b1.volume") == 0);
    CHECK(lc::clicksTo(c, "mod.lfo_1.amount_1") == 1);
    CHECK(lc::clicksTo(c, "fx.delay.on") == 1);
    CHECK(lc::clicksTo(c, "arp.step_09.velocity") == 2);

    // The header and the keyboard are always shown.
    for (const auto* arr : {&a, &b, &c})
    {
        for (const auto* id : {"ui.solo", "ui.part", "tempo.sync", "ui.keyboard_hidden", "ui.scale", "keys.keyboard"})
        {
            INFO(id);
            CHECK(lc::clicksTo(*arr, id) == 0);
        }
    }
}

TEST_CASE("Layout candidates: a view's controls are processor calls", "[plugin][layout-candidates]")
{
    const Fixture f;
    auto& p = *f.processor;
    lc::CandidateView view(p, lc::arrange(lc::Candidate::partView));
    const auto row = brutalis::rowIndex("osc.b1.volume").value_or(0);

    SECTION("Part select shows part B")
    {
        auto* b1 = view.control(row);
        REQUIRE(b1 != nullptr);
        CHECK_FALSE(b1->isVisible());
        auto& part = view.partSelect();
        headless::click(part, {static_cast<float>(part.getWidth()) * 0.75f, 12.0f});
        CHECK(p.selectedPart() == 1);
        CHECK(view.view().part == 1);
        CHECK(b1->isVisible());
        CHECK_FALSE(view.control(brutalis::rowIndex("osc.a1.volume").value_or(0))->isVisible());
    }

    SECTION("a drag on a knob moves its row")
    {
        auto* knob = view.control(brutalis::rowIndex("filter.a.cutoff").value_or(0));
        REQUIRE(knob != nullptr);
        (void)knob->update();
        const float before = p.parameter(brutalis::rowIndex("filter.a.cutoff").value_or(0)).getValue();
        headless::dragBy(*knob, knob->getLocalBounds().getCentre().toFloat(), -50.0f);
        const float after = p.parameter(brutalis::rowIndex("filter.a.cutoff").value_or(0)).getValue();
        CHECK_THAT(after - before, WithinAbs(0.2, 1e-4));
    }

    SECTION("a slot's amount and its destination")
    {
        const auto amount = brutalis::rowIndex("mod.lfo_1.amount_1").value_or(0);
        auto* dial = view.control(amount);
        REQUIRE(dial != nullptr);
        CHECK(dial->getWidth() < 40);
        headless::dragBy(*dial, dial->getLocalBounds().getCentre().toFloat(), -25.0f);
        CHECK_THAT(p.parameter(amount).getValue(), WithinAbs(0.6, 1e-4));

        auto* slot = dynamic_cast<anoesis::gui::Control*>(view.find("mod.lfo_1.destination_1"));
        REQUIRE(slot != nullptr);
        slot->gestures().setInOneGesture(14.0f / 27.0f); // Cutoff B
        CHECK(p.destination(4) == anoesis::dsp::modulation::Destination::cutoffB);
        (void)slot->update();
        CHECK(slot->table().text(slot->index(), slot->shown()) == "Cutoff B");
        CHECK(slot->table().text(slot->index(), 0.0f) == "-");

        auto* source = dynamic_cast<anoesis::gui::Control*>(view.find("mod.misc_2a.source"));
        REQUIRE(source != nullptr);
        source->gestures().setInOneGesture(1.0f); // Step Velocity, the last
        CHECK(p.miscSource(2) == anoesis::dsp::modulation::Source::stepVelocity);
    }

    SECTION("Solo and the AmpEnv link")
    {
        auto* solo = dynamic_cast<anoesis::gui::Control*>(view.find("ui.solo"));
        auto* link = dynamic_cast<anoesis::gui::Control*>(view.find("amp_env.link"));
        REQUIRE(solo != nullptr);
        REQUIRE(link != nullptr);
        solo->activate();
        link->activate();
        CHECK(p.solo());
        CHECK(p.ampLink());
    }

    SECTION("the step page and the deck's tabs")
    {
        auto* step9 = view.find("arp.step_09.transpose");
        auto* step1 = view.find("arp.step_01.transpose");
        REQUIRE(step9 != nullptr);
        REQUIRE(step1 != nullptr);
        CHECK(step1->isVisible());
        CHECK_FALSE(step9->isVisible());
        auto& pages = view.stepPages();
        headless::click(pages, {static_cast<float>(pages.getWidth()) * 0.75f, 12.0f});
        CHECK(p.stepPage() == 1);
        CHECK(step9->isVisible());
        CHECK_FALSE(step1->isVisible());

        auto* feedback = view.find("fx.delay.feedback");
        REQUIRE(feedback != nullptr);
        CHECK_FALSE(feedback->isVisible());
        const auto& a = view.arrangement();
        const auto delay = std::ranges::find_if(a.tabs, [](const lc::Tab& t) { return t.name == "Delay"; });
        REQUIRE(delay != a.tabs.end());
        auto& strip = view.tabStrip();
        headless::click(strip, strip.area(*delay).getCentre().toFloat());
        CHECK(feedback->isVisible());
        CHECK_FALSE(step9->isVisible());
    }

    SECTION("a click shows a knob's value on the display line")
    {
        auto* knob = view.control(brutalis::rowIndex("filter.a.resonance").value_or(0));
        REQUIRE(knob != nullptr);
        (void)knob->update();
        const float before = knob->shown();
        headless::click(*knob, knob->getLocalBounds().getCentre().toFloat());
        CHECK(view.display().name() == "Filter A Resonance");
        CHECK(view.display().value() == knob->table().text(knob->index(), before));
        CHECK_THAT(knob->table().value(knob->index()), WithinAbs(before, 1e-6));
    }
}

TEST_CASE("Layout candidates: the destination popup's three headed columns", "[plugin][layout-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto menu = lc::destinationPopup(14);
    std::vector<std::string> headers;
    std::vector<int> perColumn{0};
    int items = 0;
    int ticked = 0;
    juce::PopupMenu::MenuItemIterator it(menu);
    while (it.next())
    {
        const auto& item = it.getItem();
        if (item.isSectionHeader)
        {
            headers.push_back(item.text.toStdString());
        }
        else if (item.itemID > 0)
        {
            ++items;
            ++perColumn.back();
            ticked += item.isTicked ? item.itemID : 0;
        }
        if (item.shouldBreakAfter)
        {
            perColumn.push_back(0);
        }
    }
    CHECK(items == 28);
    CHECK(headers == std::vector<std::string>{"Oscillators", "Filters", "Misc"});
    // "-" and the 12 oscillator entries, then 6, then 9.
    CHECK(perColumn == std::vector<int>{13, 6, 9});
    CHECK(ticked == 15); // entry 14, Cutoff B
}

TEST_CASE("Layout candidates: cutoff in Hz", "[plugin][layout-candidates]")
{
    // F27's hypothesis: a knob's own term, 146.16 Hz at 5.
    CHECK_THAT(lc::ownTermHz(5.0f), WithinRel(146.16, 1e-4));
    CHECK_THAT(lc::ownTermHz(0.0f), WithinRel(4.5675, 1e-5));
    // Both knobs at their defaults: 4,677 Hz; at the top, held below 0.495 fs.
    CHECK_THAT(lc::staticCutoffHz(5.0f, 5.0f, 48000.0), WithinRel(4677.1, 1e-4));
    CHECK_THAT(lc::staticCutoffHz(10.0f, 10.0f, 48000.0), WithinRel(23760.0, 1e-5));
    CHECK(lc::hzText(146.16f) == "146.2 Hz");
    CHECK(lc::hzText(4677.1f) == "4.68 kHz");
}
