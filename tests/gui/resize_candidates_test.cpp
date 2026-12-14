// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.11 task 3, stage 1: the resizing candidates on the toy design
// (docs/gui/resizing.md).

#include "resize_candidates.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <cmath>

namespace
{

namespace gr = anoesis::test::gui_resize;
namespace toy = anoesis::test::gui_toy;
namespace headless = anoesis::gui::headless;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinULP;

constexpr juce::Point<int> design{gr::ToyDesign::width, gr::ToyDesign::height};

/// The bounds a constrainer gives a request, as a corner's drag asks.
juce::Rectangle<int> constrained(gr::ScaleConstrainer& c, juce::Rectangle<int> request)
{
    juce::Component probe;
    probe.setBounds(0, 0, design.x, design.y);
    c.setBoundsForComponent(&probe, request, false, false, true, true);
    return probe.getBounds();
}

/// What JUCE 9.0.5's VST3 wrapper answers a host's checkSizeConstraint() with
/// (juce_audio_plugin_client_VST3.cpp): the limits and the fixed aspect read
/// from the constrainer's getters; checkBounds() is never called.
juce::Point<int> vst3Answer(const juce::ComponentBoundsConstrainer& c, juce::Point<int> request)
{
    auto w = std::clamp(static_cast<float>(request.x), static_cast<float>(c.getMinimumWidth()),
                        static_cast<float>(c.getMaximumWidth()));
    auto h = std::clamp(static_cast<float>(request.y), static_cast<float>(c.getMinimumHeight()),
                        static_cast<float>(c.getMaximumHeight()));
    const auto aspect = static_cast<float>(c.getFixedAspectRatio());
    if (aspect > 0.0f)
    {
        if (w / h > aspect)
        {
            w = h * aspect;
        }
        else
        {
            h = w / aspect;
        }
    }
    return {juce::roundToInt(w), juce::roundToInt(h)};
}

} // namespace

TEST_CASE("Resize candidates: the scale arithmetic", "[gui][resize-candidates]")
{
    CHECK_THAT(gr::fitScale(design, {0, 0, 700, 325}), WithinAbs(1.25, 1e-6));
    // The smaller side decides.
    CHECK_THAT(gr::fitScale(design, {0, 0, 1120, 300}), WithinAbs(300.0 / 260.0, 1e-6));
    const gr::ScaleLimits limits;
    CHECK_THAT(gr::nearestStep(1.30f, limits.steps), WithinULP(1.25f, 0));
    CHECK_THAT(gr::nearestStep(1.40f, limits.steps), WithinULP(1.5f, 0));
    CHECK_THAT(gr::nearestStep(5.0f, limits.steps), WithinULP(2.0f, 0));
    CHECK(gr::sizeAt(design, 1.25f) == juce::Point<int>{700, 325});
    // Two rectangles that touch at 100 % touch at any scale: edges are
    // rounded, not origins and sizes.
    for (const float s : {1.1f, 1.25f, 1.33f, 1.5f, 1.75f})
    {
        const auto a = gr::scaled({0, 0, 37, 10}, s);
        const auto b = gr::scaled({37, 0, 41, 10}, s);
        CHECK(a.getRight() == b.getX());
    }
}

TEST_CASE("Resize candidates: the constrainer, free, aspect and steps", "[gui][resize-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    SECTION("free: any size in the limits")
    {
        gr::ScaleConstrainer c(design, gr::Sizing::free, {});
        CHECK(constrained(c, {0, 0, 900, 300}).getWidth() == 900);
        CHECK(constrained(c, {0, 0, 900, 300}).getHeight() == 300);
        CHECK(constrained(c, {0, 0, 100, 100}) == juce::Rectangle<int>{0, 0, 420, 195});
        CHECK(constrained(c, {0, 0, 4000, 4000}) == juce::Rectangle<int>{0, 0, 1120, 520});
    }
    SECTION("aspect: the design's proportions at any scale")
    {
        gr::ScaleConstrainer c(design, gr::Sizing::aspect, {});
        // JUCE's rule when a corner moves both edges: the side that grew
        // more relative to the old size is kept, here the height.
        const auto b = constrained(c, {0, 0, 760, 500});
        CHECK(b.getWidth() == 1077);
        CHECK(b.getHeight() == 500);
    }
    SECTION("steps: the nearest step")
    {
        gr::ScaleConstrainer c(design, gr::Sizing::steps, {});
        CHECK(constrained(c, {0, 0, 760, 353}) == juce::Rectangle<int>{0, 0, 700, 325});
        CHECK(constrained(c, {0, 0, 800, 372}) == juce::Rectangle<int>{0, 0, 840, 390});
        // ...but a VST3 host's checkSizeConstraint() gets only the limits and
        // the aspect: a size between steps, which onSize() then snaps behind
        // the host's back.
        const auto answer = vst3Answer(c, {760, 353});
        CHECK(answer == juce::Point<int>{760, 353});
        CHECK(gr::sizeAt(design, gr::nearestStep(gr::fitScale(design, {0, 0, answer.x, answer.y}), c.limits().steps)) !=
              answer);
    }
}

TEST_CASE("Resize candidates: a transform keeps the design, a reflow lays it out again", "[gui][resize-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    toy::ToyRows rows;
    const auto theme = toy::toyTheme();
    const juce::Rectangle<int> knobAt{20, 40, 64, 84};

    SECTION("transform")
    {
        gr::ResizableFrame frame(rows, theme, gr::Scaling::transform, gr::Sizing::aspect);
        frame.setScale(1.25f);
        CHECK(frame.getBounds().getWidth() == 700);
        CHECK_THAT(frame.scale(), WithinULP(1.25f, 0));
        CHECK(frame.design().getBounds() == juce::Rectangle<int>{0, 0, design.x, design.y});
        CHECK(frame.design().volumeKnob().getBounds() == knobAt);
        CHECK_THAT(frame.design().theme().size.caption, WithinULP(theme.size.caption, 0));
        // Where the knob is on the frame: its rectangle times the scale.
        const auto onFrame =
            frame.getLocalArea(&frame.design().volumeKnob(), frame.design().volumeKnob().getLocalBounds().toFloat());
        CHECK_THAT(onFrame.getX(), WithinAbs(25.0, 1e-4));
        CHECK_THAT(onFrame.getWidth(), WithinAbs(80.0, 1e-4));
        CHECK_THAT(frame.unusedShare(), WithinAbs(0.0, 1e-6));
    }
    SECTION("reflow")
    {
        gr::ResizableFrame frame(rows, theme, gr::Scaling::reflow, gr::Sizing::aspect);
        frame.setScale(1.25f);
        CHECK(frame.design().getBounds() == juce::Rectangle<int>{0, 0, 700, 325});
        CHECK(frame.design().volumeKnob().getBounds() == juce::Rectangle<int>{25, 50, 80, 105});
        CHECK_THAT(frame.design().theme().size.caption, WithinAbs(theme.size.caption * 1.25f, 1e-5));
        CHECK_THAT(frame.design().theme().size.rule, WithinAbs(theme.size.rule * 1.25f, 1e-5));
    }
}

TEST_CASE("Resize candidates: what each draws", "[gui][resize-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    toy::ToyRows rows;
    const auto theme = toy::toyTheme();
    gr::ResizableFrame transform(rows, theme, gr::Scaling::transform, gr::Sizing::aspect);
    gr::ResizableFrame reflow(rows, theme, gr::Scaling::reflow, gr::Sizing::aspect);

    SECTION("at 100 % the two are the same, pixel for pixel")
    {
        CHECK(headless::differingPixels(headless::render(transform), headless::render(reflow)) == 0);
    }
    SECTION("a zoom of 2 under a transform draws what a display of twice the density draws")
    {
        const auto atDensity = headless::render(transform.design(), 2.0f);
        transform.setScale(2.0f);
        const auto zoomed = headless::render(transform);
        REQUIRE(zoomed.getBounds() == atDensity.getBounds());
        CHECK(headless::differingPixels(zoomed, atDensity) == 0);
    }
    SECTION("at 200 % a reflow isn't the design: the components' own pixel sizes don't scale")
    {
        transform.setScale(2.0f);
        reflow.setScale(2.0f);
        const auto a = headless::render(transform);
        const auto b = headless::render(reflow);
        REQUIRE(a.getBounds() == b.getBounds());
        CHECK(headless::differingPixels(a, b) > 1000);
    }
}

TEST_CASE("Resize candidates: a drag's pixels at 200 %", "[gui][resize-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    // 100 px of the frame, down from the knob's centre: 0.4 of the range at
    // 100 % (250 px for the whole).
    const auto dragDown = [](gr::ResizableFrame& frame)
    {
        auto& knob = frame.design().volumeKnob();
        const auto centre = frame.getLocalPoint(&knob, knob.getLocalBounds().getCentre().toFloat());
        const auto from = knob.getLocalPoint(&frame, centre);
        const auto to = knob.getLocalPoint(&frame, centre.translated(0.0f, 100.0f));
        headless::dragBy(knob, from, to.y - from.y);
    };
    SECTION("transform: the drag is the design's pixels, so twice the screen's")
    {
        toy::ToyRows rows;
        gr::ResizableFrame frame(rows, theme, gr::Scaling::transform, gr::Sizing::aspect);
        frame.setScale(2.0f);
        dragDown(frame);
        CHECK_THAT(rows.value(toy::row::volume), WithinAbs(0.7 - 0.2, 1e-5));
    }
    SECTION("reflow: the drag is the screen's pixels")
    {
        toy::ToyRows rows;
        gr::ResizableFrame frame(rows, theme, gr::Scaling::reflow, gr::Sizing::aspect);
        frame.setScale(2.0f);
        dragDown(frame);
        CHECK_THAT(rows.value(toy::row::volume), WithinAbs(0.7 - 0.4, 1e-5));
    }
}

TEST_CASE("Resize candidates: a free size leaves bands; a fixed aspect leaves none", "[gui][resize-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    toy::ToyRows rows;
    const auto theme = toy::toyTheme();
    gr::ResizableFrame free(rows, theme, gr::Scaling::transform, gr::Sizing::free);
    free.setBounds(0, 0, 1120, 260);
    CHECK_THAT(free.scale(), WithinULP(1.0f, 0));
    CHECK_THAT(free.unusedShare(), WithinAbs(0.5, 1e-6));
    // The band is the background, the design centred.
    CHECK(free.designArea().getX() > 279.0f);

    gr::ResizableFrame aspect(rows, theme, gr::Scaling::transform, gr::Sizing::aspect);
    aspect.constrainer().setBoundsForComponent(&aspect, {0, 0, 1120, 260}, false, false, true, true);
    CHECK(aspect.getHeight() == 520);
    CHECK_THAT(aspect.unusedShare(), WithinAbs(0.0, 1e-6));
}
