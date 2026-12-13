// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.11 task 1, stage 1 (docs/gui/editor.md): the three bindings on the toy
// model, the refresh, and the headless harness.

#include "binding_candidates.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace
{

namespace gb = anoesis::test::gui_binding;
using Catch::Matchers::WithinULP;

constexpr std::size_t rowCount = 12;

template <typename B, typename Make>
std::vector<std::unique_ptr<gb::Knob<B>>> knobs(const Make& make)
{
    std::vector<std::unique_ptr<gb::Knob<B>>> out;
    out.reserve(rowCount);
    for (std::size_t r = 0; r < rowCount; ++r)
    {
        out.push_back(std::make_unique<gb::Knob<B>>(make(r)));
    }
    return out;
}

template <typename K>
std::vector<K*> pointers(const std::vector<std::unique_ptr<K>>& owned)
{
    std::vector<K*> out;
    out.reserve(owned.size());
    for (const auto& k : owned)
    {
        out.push_back(k.get());
    }
    return out;
}

/// What every binding must do the same: show the model's value, repaint only
/// on a change, and send a drag's gesture as one begin, its sets, one end.
template <typename B, typename Make>
void checkBinding(gb::ToyRows& rows, const Make& make)
{
    auto owned = knobs<B>(make);
    const auto all = pointers(owned);
    const std::span<gb::Knob<B>* const> view(all);

    // At rest: nothing changes, nothing repaints.
    CHECK(gb::tick(view, false) == 0);

    // A host's change shows at the next tick, once.
    rows.setFromHost(3, 0.75f);
    CHECK(gb::tick(view, false) == 1);
    CHECK_THAT(owned[3]->shown(), WithinULP(0.75f, 0));
    CHECK(owned[3]->repaints() == 1);
    CHECK(gb::tick(view, false) == 0);

    // A change set back before the tick shows nothing.
    rows.setFromHost(2, 0.5f);
    rows.setFromHost(2, rows.defaultValue(2));
    CHECK(gb::tick(view, false) == 0);

    // A drag of 100 px up from 0.25: one begin, a set per move, one end.
    rows.setFromHost(1, 0.25f);
    CHECK(gb::tick(view, false) == 1);
    rows.clearGestures();
    gb::dragBy(*owned[1], {24.0f, 24.0f}, -100.0f, 10, {});
    const auto g = rows.gestures();
    REQUIRE(g.size() == 12);
    CHECK(g.front().kind == gb::Gesture::Kind::begin);
    CHECK(g.back().kind == gb::Gesture::Kind::end);
    CHECK_THAT(rows.value(1), WithinULP(0.75f, 0)); // 100 / 200 of the range
    CHECK(gb::tick(view, false) == 1);
}

} // namespace

TEST_CASE("GUI binding prototype: every binding shows, refreshes and drags the same", "[gui][binding-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    SECTION("PerControl")
    {
        gb::ToyRows rows(rowCount);
        const gb::ToyBindings b(rows);
        checkBinding<gb::PerControl>(rows, [&](std::size_t r) { return b.perControl(r); });
    }
    SECTION("Indexed")
    {
        gb::ToyRows rows(rowCount);
        const gb::ToyBindings b(rows);
        checkBinding<gb::Indexed>(rows, [&](std::size_t r) { return b.indexed(r); });
    }
    SECTION("Closures")
    {
        gb::ToyRows rows(rowCount);
        const gb::ToyBindings b(rows);
        checkBinding<gb::Closures>(rows, [&](std::size_t r) { return b.closures(r); });
    }
}

TEST_CASE("GUI binding prototype: a stepped control sends only its steps", "[gui][binding-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    gb::ToyRows rows(rowCount);
    const gb::ToyBindings b(rows);
    gb::Knob<gb::Indexed> knob(b.indexed(4)); // 5 steps
    REQUIRE(rows.steps(4) == 5);
    rows.setFromHost(4, 0.0f);
    gb::dragBy(knob, {24.0f, 24.0f}, -60.0f, 30, {});
    for (const auto& g : rows.gestures())
    {
        if (g.kind == gb::Gesture::Kind::set)
        {
            const float quarters = g.value * 4.0f;
            CHECK_THAT(quarters, WithinULP(static_cast<float>(static_cast<int>(quarters)), 0));
        }
    }
    CHECK_THAT(rows.value(4), WithinULP(0.25f, 0)); // 60 px of 200 is 0.3, nearest step 0.25
}

TEST_CASE("GUI binding prototype: a knob on a hidden page isn't read", "[gui][binding-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    gb::ToyRows rows(rowCount);
    const gb::ToyBindings b(rows);
    const auto owned = knobs<gb::Indexed>([&](std::size_t r) { return b.indexed(r); });
    const auto all = pointers(owned);
    const std::span<gb::Knob<gb::Indexed>* const> view(all);

    // isShowing() needs a parent chain on the desktop: with none (headless),
    // no knob is showing, so the onlyShowing refresh reads nothing.
    rows.setFromHost(0, 0.9f);
    CHECK(gb::tick(view, true) == 0);
    CHECK(gb::tick(view, false) == 1);
}

TEST_CASE("GUI binding prototype: a gathered tick repaints the union of what changed, once, past its limit",
          "[gui][binding-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    gb::ToyRows rows(rowCount);
    const gb::ToyBindings b(rows);
    auto owned = knobs<gb::Indexed>([&](std::size_t r) { return b.indexed(r); });
    const auto all = pointers(owned);
    const std::span<gb::Knob<gb::Indexed>* const> view(all);
    juce::Component parent;
    parent.setSize(480, 640);
    for (std::size_t i = 0; i < owned.size(); ++i)
    {
        parent.addAndMakeVisible(*owned[i]);
        owned[i]->setBounds(static_cast<int>(i % 10) * 48, static_cast<int>(i / 10) * 64, 48, 64);
    }

    // At rest: nothing changed, nothing to repaint.
    const auto rest = gb::tickGathered(view, false, parent);
    CHECK(rest.changed == 0);
    CHECK(rest.area.isEmpty());

    // Two changes: both shown, neither knob repainting itself, one area
    // that holds both.
    rows.setFromHost(3, 0.75f);
    rows.setFromHost(11, 0.25f);
    const auto two = gb::tickGathered(view, false, parent);
    CHECK(two.changed == 2);
    CHECK_THAT(owned[3]->shown(), WithinULP(0.75f, 0));
    CHECK_THAT(owned[11]->shown(), WithinULP(0.25f, 0));
    CHECK(owned[3]->repaints() == 0);
    CHECK(owned[11]->repaints() == 0);
    CHECK(two.area == owned[3]->getBoundsInParent().getUnion(owned[11]->getBoundsInParent()));
    CHECK(gb::tickGathered(view, false, parent).changed == 0);

    // With a limit, up to that many changes repaint themselves; more are
    // gathered.
    rows.setFromHost(3, 0.5f);
    rows.setFromHost(11, 0.5f);
    const auto few = gb::tickGathered(view, false, parent, 2);
    CHECK(few.changed == 2);
    CHECK(few.area.isEmpty());
    CHECK(owned[3]->repaints() == 1);
    CHECK(owned[11]->repaints() == 1);
    rows.setFromHost(3, 0.25f);
    rows.setFromHost(4, 0.25f);
    rows.setFromHost(11, 0.25f);
    const auto many = gb::tickGathered(view, false, parent, 2);
    CHECK(many.changed == 3);
    CHECK(
        many.area ==
        owned[3]->getBoundsInParent().getUnion(owned[4]->getBoundsInParent()).getUnion(owned[11]->getBoundsInParent()));
    CHECK(owned[4]->repaints() == 0);
}

TEST_CASE("GUI binding prototype: a cached knob shows its new value after a gathered tick", "[gui][binding-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    // A grid of knobs, each keeping its drawing in an image.
    struct Grid
    {
        explicit Grid(const gb::ToyBindings& b)
        {
            owned = knobs<gb::Indexed>([&](std::size_t r) { return b.indexed(r); });
            all = pointers(owned);
            parent.setSize(480, 128);
            for (std::size_t i = 0; i < owned.size(); ++i)
            {
                owned[i]->setBufferedToImage(true);
                parent.addAndMakeVisible(*owned[i]);
                owned[i]->setBounds(static_cast<int>(i % 10) * 48, static_cast<int>(i / 10) * 64, 48, 64);
            }
        }
        std::vector<std::unique_ptr<gb::Knob<gb::Indexed>>> owned;
        std::vector<gb::Knob<gb::Indexed>*> all;
        juce::Component parent;
    };
    gb::ToyRows rows(rowCount);
    const gb::ToyBindings b(rows);
    Grid grid(b);
    const std::span<gb::Knob<gb::Indexed>* const> view(grid.all);
    (void)gb::tickGathered(view, false, grid.parent);
    const auto before = gb::pixelHash(gb::render(grid.parent, 1.0f, gb::Renderer::software));

    for (const std::size_t eachUpTo : {std::size_t{0}, std::size_t{16}})
    {
        CAPTURE(eachUpTo);
        rows.setFromHost(5, eachUpTo == 0 ? 0.9f : 0.1f);
        REQUIRE(gb::tickGathered(view, false, grid.parent, eachUpTo).changed == 1);
        const auto after = gb::pixelHash(gb::render(grid.parent, 1.0f, gb::Renderer::software));
        CHECK(after != before);
        // A grid built afresh at the same values draws the same.
        Grid fresh(b);
        (void)gb::tickGathered(std::span<gb::Knob<gb::Indexed>* const>(fresh.all), false, fresh.parent);
        CHECK(gb::pixelHash(gb::render(fresh.parent, 1.0f, gb::Renderer::software)) == after);
    }
}

TEST_CASE("GUI binding prototype: a double-click resets, inside gestures of its own", "[gui][binding-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    gb::ToyRows rows(rowCount);
    const gb::ToyBindings b(rows);
    gb::Knob<gb::Indexed> knob(b.indexed(7));
    rows.setFromHost(7, 0.123f);
    gb::doubleClick(knob, {24.0f, 24.0f});
    CHECK_THAT(rows.value(7), WithinULP(rows.defaultValue(7), 0));
    // JUCE delivers both presses and releases before mouseDoubleClick(): a
    // knob that opens its gesture on the press sends two empty gestures
    // (begin, end) before the reset's (begin, set, end). Task 2 settles it.
    const auto g = rows.gestures();
    REQUIRE(g.size() == 7);
    CHECK(g[0].kind == gb::Gesture::Kind::begin);
    CHECK(g[1].kind == gb::Gesture::Kind::end);
    CHECK(g[2].kind == gb::Gesture::Kind::begin);
    CHECK(g[3].kind == gb::Gesture::Kind::end);
    CHECK(g[5].kind == gb::Gesture::Kind::set);
}

TEST_CASE("GUI harness prototype: a component draws headless, the same twice", "[gui][binding-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    gb::ToyRows rows(rowCount);
    const gb::ToyBindings b(rows);
    gb::Knob<gb::Indexed> knob(b.indexed(5));

    for (const auto renderer : {gb::Renderer::native, gb::Renderer::software})
    {
        for (const float scale : {1.0f, 2.0f})
        {
            const auto first = gb::render(knob, scale, renderer);
            CHECK(first.getWidth() == juce::roundToInt(48.0f * scale));
            CHECK(gb::pixelHash(first) == gb::pixelHash(gb::render(knob, scale, renderer)));
            // Something was drawn: the body's colour at the dial's centre.
            CHECK(first.getPixelAt(juce::roundToInt(24.0f * scale), juce::roundToInt(14.0f * scale)).getAlpha() == 255);
        }
    }

    // A changed value draws differently.
    const auto before = gb::pixelHash(gb::render(knob, 1.0f, gb::Renderer::software));
    rows.setFromHost(5, 0.9f);
    REQUIRE(knob.refresh());
    CHECK(gb::pixelHash(gb::render(knob, 1.0f, gb::Renderer::software)) != before);
}
