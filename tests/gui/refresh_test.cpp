// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The control model, the knob, the limited refresh and the headless harness
// as decided (M1.11 task 1, stage 2; docs/gui/editor.md#as-built), on a toy
// table of the test's own. The knob is task 2's (docs/gui/design.md#as-built):
// its drag 250 px for the range, its gesture opened on the first change.

#include "toy_table.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace gui = anoesis::gui;
namespace headless = anoesis::gui::headless;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinULP;

namespace
{

/// What the knob did to the table, in order.
struct Call
{
    enum class Kind : std::uint8_t
    {
        begin,
        set,
        end,
    };
    Kind kind = Kind::begin;
    std::size_t index = 0;
    float value = 0.0f;
};

/// A toy table: values another thread may set (atomics), every third control
/// with 5 steps, a default of 0.25, and a log of the gestures.
class ToyTable final : public gui::ControlTable
{
public:
    explicit ToyTable(std::size_t n) : values(n) {}

    [[nodiscard]] std::size_t size() const noexcept override
    {
        return values.size();
    }
    [[nodiscard]] float value(std::size_t i) const noexcept override
    {
        return values[i].load(std::memory_order_relaxed);
    }
    [[nodiscard]] float defaultValue(std::size_t /*i*/) const noexcept override
    {
        return 0.25f;
    }
    [[nodiscard]] int steps(std::size_t i) const noexcept override
    {
        return i % 3 == 2 ? 5 : 0;
    }
    [[nodiscard]] juce::String text(std::size_t i, float v) const override
    {
        return juce::String(static_cast<int>(i)) + ":" + juce::String(v, 3);
    }
    [[nodiscard]] juce::String name(std::size_t i) const override
    {
        return "Control " + juce::String(static_cast<int>(i));
    }
    [[nodiscard]] std::optional<float> parse(std::size_t /*i*/, const juce::String& /*text*/) const override
    {
        return std::nullopt;
    }
    void begin(std::size_t i) override
    {
        log.push_back({.kind = Call::Kind::begin, .index = i});
    }
    void set(std::size_t i, float v) override
    {
        log.push_back({.kind = Call::Kind::set, .index = i, .value = v});
        values[i].store(v, std::memory_order_relaxed);
    }
    void end(std::size_t i) override
    {
        log.push_back({.kind = Call::Kind::end, .index = i});
    }

    /// Another thread's (a host's) change.
    void setFromHost(std::size_t i, float v) noexcept
    {
        values[i].store(v, std::memory_order_relaxed);
    }
    std::vector<Call> log;

private:
    std::vector<std::atomic<float>> values;
};

/// A parent holding a knob per control in rows of `columns`, each 48 × 64,
/// with its refresher. The knobs from `nestedFrom` on sit inside a panel at
/// (0, 400), so their bounds in the parent aren't their own.
struct Grid
{
    static constexpr int columns = 4;

    explicit Grid(ToyTable& t, std::size_t nestedFrom = 1000)
        : theme(anoesis::test::gui_toy::toyTheme()), refresher(parent)
    {
        parent.setSize(columns * 48, 800);
        parent.addAndMakeVisible(panel);
        panel.setBounds(0, 400, columns * 48, 400);
        for (std::size_t i = 0; i < t.size(); ++i)
        {
            knobs.push_back(std::make_unique<gui::Knob>(t, i, theme, gui::Interaction{}));
            auto& k = *knobs.back();
            const bool nested = i >= nestedFrom;
            const std::size_t at = nested ? i - nestedFrom : i;
            (nested ? panel : parent).addAndMakeVisible(k);
            k.setBounds(static_cast<int>(at % columns) * 48, static_cast<int>(at / columns) * 64, 48, 64);
            refresher.add(k);
        }
    }

    gui::Theme theme;
    juce::Component parent;
    juce::Component panel;
    std::vector<std::unique_ptr<gui::Knob>> knobs;
    gui::Refresher refresher;
};

} // namespace

TEST_CASE("A knob shows the value its last update read, and says when it changed", "[gui][refresh]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    ToyTable table(3);
    table.setFromHost(1, 0.4f);
    const auto theme = anoesis::test::gui_toy::toyTheme();
    gui::Knob knob(table, 1, theme, {});
    CHECK(knob.index() == 1);
    CHECK_THAT(knob.shown(), WithinULP(0.4f, 0));
    CHECK_FALSE(knob.update());

    table.setFromHost(1, 0.7f);
    CHECK_THAT(knob.shown(), WithinULP(0.4f, 0)); // not until it reads
    CHECK(knob.update());
    CHECK_THAT(knob.shown(), WithinULP(0.7f, 0));
    CHECK_FALSE(knob.update());
}

TEST_CASE("A knob's drag is one gesture, its values the drag's distance on its steps", "[gui][refresh]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    ToyTable table(3);
    table.setFromHost(0, 0.5f);
    const auto theme = anoesis::test::gui_toy::toyTheme();
    gui::Knob continuous(table, 0, theme, {});

    // Up 40 pixels in 8 moves: 0.16 of the range, 0.02 a move.
    headless::dragBy(continuous, {24.0f, 24.0f}, -40.0f, 8);
    REQUIRE(table.log.size() == 10);
    CHECK(table.log.front().kind == Call::Kind::begin);
    CHECK(table.log.back().kind == Call::Kind::end);
    for (std::size_t m = 1; m <= 8; ++m)
    {
        CAPTURE(m);
        CHECK(table.log[m].kind == Call::Kind::set);
        CHECK(table.log[m].index == 0);
        CHECK_THAT(table.log[m].value, WithinAbs(0.5f + (0.02f * static_cast<float>(m)), 1.0e-6));
    }
    CHECK_THAT(table.value(0), WithinAbs(0.66f, 1.0e-6));

    // Past the end it stops at 1; down past 0 it stops at 0.
    table.log.clear();
    headless::dragBy(continuous, {24.0f, 24.0f}, -400.0f, 4);
    CHECK_THAT(table.value(0), WithinULP(1.0f, 0));
    headless::dragBy(continuous, {24.0f, 24.0f}, 800.0f, 4);
    CHECK_THAT(table.value(0), WithinULP(0.0f, 0));

    // A stepped control's values are its steps, 16 px each: 5 steps, a
    // quarter apart, each sent once.
    gui::Knob stepped(table, 2, theme, {});
    table.log.clear();
    headless::dragBy(stepped, {24.0f, 24.0f}, -60.0f, 6);
    REQUIRE(table.log.size() == 5);
    CHECK_THAT(table.log[1].value, WithinULP(0.25f, 0));
    CHECK_THAT(table.log[2].value, WithinULP(0.5f, 0));
    CHECK_THAT(table.log[3].value, WithinULP(0.75f, 0));
    CHECK_THAT(table.value(2), WithinULP(0.75f, 0));
}

TEST_CASE("A knob's double-click sets its default in a gesture of its own", "[gui][refresh]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    ToyTable table(3);
    table.setFromHost(1, 0.9f);
    const auto theme = anoesis::test::gui_toy::toyTheme();
    gui::Knob knob(table, 1, theme, {});
    headless::doubleClick(knob, {24.0f, 24.0f});
    REQUIRE(table.log.size() == 3);
    const auto n = table.log.size();
    CHECK(table.log[n - 3].kind == Call::Kind::begin);
    CHECK(table.log[n - 2].kind == Call::Kind::set);
    CHECK_THAT(table.log[n - 2].value, WithinULP(0.25f, 0));
    CHECK(table.log[n - 1].kind == Call::Kind::end);
    CHECK_THAT(table.value(1), WithinULP(0.25f, 0));
}

TEST_CASE("A tick repaints up to 16 changed controls each, and past that their union once", "[gui][refresh]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    ToyTable table(40);
    Grid grid(table, 24);
    CHECK(grid.refresher.size() == 40);

    // Nothing changed.
    auto r = grid.refresher.tick();
    CHECK(r.changed == 0);
    CHECK(r.repainted == 0);
    CHECK(r.area.isEmpty());

    // Two: each repaints itself.
    table.setFromHost(3, 0.5f);
    table.setFromHost(11, 0.5f);
    r = grid.refresher.tick();
    CHECK(r.changed == 2);
    CHECK(r.repainted == 2);
    CHECK(r.area.isEmpty());
    CHECK_THAT(grid.knobs[3]->shown(), WithinULP(0.5f, 0));
    CHECK_THAT(grid.knobs[11]->shown(), WithinULP(0.5f, 0));

    // Sixteen, the limit: still each.
    for (std::size_t i = 0; i < 16; ++i)
    {
        table.setFromHost(i, 0.75f);
    }
    r = grid.refresher.tick();
    CHECK(r.changed == 16);
    CHECK(r.repainted == 16);

    // Seventeen: their union, once, in the parent's coordinates. Knobs 0-16
    // are rows 0-4 of the parent, so the union is 4 knobs wide, 5 high.
    for (std::size_t i = 0; i < 17; ++i)
    {
        table.setFromHost(i, 0.125f);
    }
    r = grid.refresher.tick();
    CHECK(r.changed == 17);
    CHECK(r.repainted == 0);
    CHECK(r.area == juce::Rectangle<int>(0, 0, 4 * 48, 5 * 64));

    // A nested knob's area is where it is in the parent: knobs 24-39 are
    // the panel's rows 0-3, the panel at y 400; knob 20 is the parent's row 5.
    for (std::size_t i = 20; i < 40; ++i)
    {
        table.setFromHost(i, 0.875f);
    }
    r = grid.refresher.tick();
    CHECK(r.changed == 20);
    CHECK(r.area == juce::Rectangle<int>(0, 5 * 64, 4 * 48, 400 + (4 * 64) - (5 * 64)));
}

TEST_CASE("Every control is read at each tick, shown or not", "[gui][refresh]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    ToyTable table(8);
    Grid grid(table);
    grid.knobs[5]->setVisible(false); // a hidden page's
    table.setFromHost(5, 0.6f);
    CHECK(grid.refresher.tick().changed == 1);
    CHECK_THAT(grid.knobs[5]->shown(), WithinULP(0.6f, 0));
}

TEST_CASE("A knob drawn headless shows its value; a cached one too after a tick past the limit", "[gui][refresh]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    ToyTable table(20);
    Grid grid(table);
    auto& knob = *grid.knobs[0];

    // The software renderer, at 1 and 2: the image is the knob's size times
    // the scale, and the value's arc is drawn at its end.
    table.setFromHost(0, 0.0f);
    (void)grid.refresher.tick();
    const auto low = headless::render(knob);
    CHECK(low.getWidth() == 48);
    CHECK(low.getHeight() == 64);
    CHECK(headless::render(knob, 2.0f).getWidth() == 96);
    table.setFromHost(0, 1.0f);
    (void)grid.refresher.tick();
    const auto high = headless::render(knob);
    CHECK(headless::differingPixels(low, high) > 50);
    CHECK(headless::differingPixels(high, headless::render(knob)) == 0);
    CHECK(headless::differingPixels(high, headless::render(knob, 2.0f)) > 0); // sizes differ

    // The value arc's colour at 3 o'clock (its radius 14 about the dial's
    // centre (24, 32)), lit at 1, and not at 0, where the track is.
    const juce::Point<float> arcEnd{38.0f, 32.0f};
    const auto amber = grid.theme.colour.accent;
    const auto near = [&](juce::Colour c)
    {
        return std::abs(c.getRed() - amber.getRed()) < 40 && std::abs(c.getGreen() - amber.getGreen()) < 40 &&
               std::abs(c.getBlue() - amber.getBlue()) < 40;
    };
    CHECK(near(headless::colourAt(high, arcEnd)));
    CHECK_FALSE(near(headless::colourAt(low, arcEnd)));
    CHECK(near(headless::colourAt(headless::render(knob, 2.0f), arcEnd, 2.0f)));

    // Buffered to an image, every knob changed (past the limit): the parent's
    // repaint draws each new value, not its kept image.
    for (auto& k : grid.knobs)
    {
        k->setBufferedToImage(true);
    }
    const auto before = headless::render(grid.parent);
    for (std::size_t i = 0; i < table.size(); ++i)
    {
        table.setFromHost(i, 0.5f);
    }
    CHECK(grid.refresher.tick().repainted == 0);
    const auto after = headless::render(grid.parent);
    ToyTable fresh(20);
    for (std::size_t i = 0; i < fresh.size(); ++i)
    {
        fresh.setFromHost(i, 0.5f);
    }
    // Drawn through cached images as the grid is: an image composited
    // rounds an anti-aliased edge as a direct draw doesn't.
    Grid expected(fresh);
    for (auto& k : expected.knobs)
    {
        k->setBufferedToImage(true);
    }
    CHECK(headless::differingPixels(before, after) > 0);
    CHECK(headless::differingPixels(after, headless::render(expected.parent)) == 0);
}
