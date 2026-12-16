// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Resizing as decided (M1.11 task 3, stage 2; docs/gui/resizing.md#as-built):
// the range, the constrainer, the zoom and the size menu, on stage 1's toy
// design of the library's own components.

#include "resize_candidates.hpp"
#include "toy_table.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <limits>
#include <vector>

namespace
{

namespace gui = anoesis::gui;
namespace gr = anoesis::test::gui_resize;
namespace toy = anoesis::test::gui_toy;
namespace headless = anoesis::gui::headless;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinULP;

constexpr juce::Point<int> design{gr::ToyDesign::width, gr::ToyDesign::height};

/// An editor as the library expects one: the design its one child, fitted by
/// the zoom on every resize.
class ZoomedEditor final : public juce::Component
{
public:
    ZoomedEditor(toy::ToyRows& rows, const gui::Theme& theme) : content(rows, theme), zoom(content)
    {
        addAndMakeVisible(content);
        zoom.setDesignSize(design);
        setScale(1.0f);
    }

    void setScale(float s)
    {
        const auto size = zoom.choose(s);
        setSize(size.x, size.y);
        resized();
    }
    void resized() override
    {
        (void)zoom.fit(getLocalBounds());
    }
    void paint(juce::Graphics& g) override
    {
        g.fillAll(content.theme().colour.background);
    }

    gr::ToyDesign content;
    gui::Zoom zoom;
};

/// The bounds a constrainer gives a request, as a corner's drag asks.
juce::Rectangle<int> constrained(gui::ScaleConstrainer& c, juce::Rectangle<int> request)
{
    juce::Component probe;
    probe.setBounds(0, 0, design.x, design.y);
    c.setBoundsForComponent(&probe, request, false, false, true, true);
    return probe.getBounds();
}

} // namespace

TEST_CASE("Zoom: the decided range, 75 % to 200 %, steps of 25 %", "[gui][zoom]")
{
    const gui::ScaleRange r;
    CHECK_THAT(r.minimum, WithinULP(0.75f, 0));
    CHECK_THAT(r.maximum, WithinULP(2.0f, 0));
    CHECK(r.steps == std::vector<float>{0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f});
    CHECK_THAT(r.clamp(1.3f), WithinULP(1.3f, 0));
    CHECK_THAT(r.clamp(0.5f), WithinULP(0.75f, 0));
    CHECK_THAT(r.clamp(3.0f), WithinULP(2.0f, 0));
    CHECK_THAT(r.clamp(std::numeric_limits<float>::quiet_NaN()), WithinULP(1.0f, 0));
    CHECK_THAT(r.clamp(std::numeric_limits<float>::infinity()), WithinULP(1.0f, 0));
    const gui::ScaleRange high{.minimum = 1.5f, .maximum = 3.0f, .steps = {}};
    CHECK_THAT(high.clamp(std::numeric_limits<float>::quiet_NaN()), WithinULP(1.5f, 0));

    CHECK(gui::sizeAt(design, 1.25f) == juce::Point<int>{700, 325});
    CHECK(gui::sizeAt(design, 0.75f) == juce::Point<int>{420, 195});
    CHECK_THAT(gui::fitScale(design, {0, 0, 1120, 600}), WithinULP(2.0f, 0));
    CHECK_THAT(gui::fitScale(design, {0, 0, 840, 1000}), WithinULP(1.5f, 0));
    CHECK_THAT(gui::fitScale({0, 0}, {0, 0, 100, 100}), WithinULP(1.0f, 0));
    CHECK(gui::scaleText(1.25f) == "125 %");
    CHECK(gui::scaleText(0.75f) == "75 %");
}

TEST_CASE("Zoom: the constrainer keeps the limits and the design's aspect", "[gui][zoom]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    gui::ScaleConstrainer c;
    c.setDesign(design);
    CHECK(c.design() == design);
    CHECK(c.getMinimumWidth() == 420);
    CHECK(c.getMinimumHeight() == 195);
    CHECK(c.getMaximumWidth() == 1120);
    CHECK(c.getMaximumHeight() == 520);
    CHECK_THAT(c.getFixedAspectRatio(), WithinAbs(560.0 / 260.0, 1e-12));

    CHECK(constrained(c, {0, 0, 100, 50}) == juce::Rectangle<int>{0, 0, 420, 195});
    CHECK(constrained(c, {0, 0, 3000, 2000}) == juce::Rectangle<int>{0, 0, 1120, 520});
    // JUCE's rule when both edges move: the side that grew more wins.
    CHECK(constrained(c, {0, 0, 760, 500}) == juce::Rectangle<int>{0, 0, 1077, 500});

    // A shorter design (a keyboard hidden): the limits and the aspect follow.
    c.setDesign({560, 200});
    CHECK(c.getMinimumHeight() == 150);
    CHECK(c.getMaximumHeight() == 400);
    CHECK_THAT(c.getFixedAspectRatio(), WithinAbs(560.0 / 200.0, 1e-12));
}

TEST_CASE("Zoom: a chosen scale is met exactly; any other size is fitted, in the range", "[gui][zoom]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    toy::ToyRows rows;
    ZoomedEditor editor(rows, toy::toyTheme());
    const juce::Rectangle<int> knobAt{20, 40, 64, 84};

    editor.setScale(1.25f);
    CHECK(editor.getBounds().getWidth() == 700);
    CHECK(editor.getBounds().getHeight() == 325);
    CHECK_THAT(editor.zoom.scale(), WithinULP(1.25f, 0));
    // The design keeps its own bounds and its children theirs; the transform
    // alone scales it.
    CHECK(editor.content.getBounds() == juce::Rectangle<int>{0, 0, design.x, design.y});
    CHECK(editor.content.volumeKnob().getBounds() == knobAt);
    const auto onEditor =
        editor.getLocalArea(&editor.content.volumeKnob(), editor.content.volumeKnob().getLocalBounds().toFloat());
    CHECK_THAT(onEditor.getX(), WithinAbs(25.0, 1e-4));
    CHECK_THAT(onEditor.getWidth(), WithinAbs(80.0, 1e-4));

    // A size from the corner or a host: the largest scale that fits, centred.
    editor.setSize(800, 400);
    CHECK_THAT(editor.zoom.scale(), WithinULP(800.0f / 560.0f, 0));
    const auto area = editor.getLocalArea(&editor.content, editor.content.getLocalBounds().toFloat());
    CHECK_THAT(area.getX(), WithinAbs(0.0, 1e-4));
    CHECK_THAT(area.getY(), WithinAbs(14.0, 1e-4)); // (400 - 371) / 2, a whole pixel
    CHECK(editor.content.getBounds() == juce::Rectangle<int>{0, 0, design.x, design.y});

    // Out of the range: the nearer end.
    editor.setSize(3000, 3000);
    CHECK_THAT(editor.zoom.scale(), WithinULP(2.0f, 0));
    editor.setSize(100, 100);
    CHECK_THAT(editor.zoom.scale(), WithinULP(0.75f, 0));
    // A scale chosen out of the range: its end.
    editor.setScale(5.0f);
    CHECK_THAT(editor.zoom.scale(), WithinULP(2.0f, 0));
    CHECK(editor.getWidth() == 1120);

    // A new design size keeps its place under the zoom.
    editor.zoom.setDesignSize({560, 200});
    CHECK(editor.content.getBounds() == juce::Rectangle<int>{0, 0, 560, 200});
    CHECK(editor.zoom.constrainer().design() == juce::Point<int>{560, 200});
}

TEST_CASE("Zoom: a zoom draws what a display of that density draws", "[gui][zoom]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    toy::ToyRows rows;
    ZoomedEditor editor(rows, toy::toyTheme());
    for (const float s : {1.5f, 2.0f})
    {
        CAPTURE(s);
        editor.setScale(1.0f);
        const auto atDensity = headless::render(editor, s);
        editor.setScale(s);
        const auto zoomed = headless::render(editor);
        REQUIRE(zoomed.getBounds() == atDensity.getBounds());
        CHECK(headless::differingPixels(zoomed, atDensity) == 0);
    }
}

TEST_CASE("Zoom: a drag is in the design's pixels", "[gui][zoom]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    for (const float s : {1.0f, 2.0f})
    {
        CAPTURE(s);
        toy::ToyRows rows;
        ZoomedEditor editor(rows, toy::toyTheme());
        editor.setScale(s);
        // 100 px of the editor down from the knob's centre: 0.4 of the range
        // at 100 % (250 px of the design for the whole), half that at 200 %.
        auto& knob = editor.content.volumeKnob();
        const auto centre = editor.getLocalPoint(&knob, knob.getLocalBounds().getCentre().toFloat());
        const auto from = knob.getLocalPoint(&editor, centre);
        const auto to = knob.getLocalPoint(&editor, centre.translated(0.0f, 100.0f));
        headless::dragBy(knob, from, to.y - from.y);
        CHECK_THAT(rows.value(toy::row::volume), WithinAbs(0.7 - (0.4 / s), 1e-5));
    }
}

TEST_CASE("Zoom: the size menu offers the steps, ticks the current one, and sets the default", "[gui][zoom]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    std::vector<float> chosen;
    int defaults = 0;
    const gui::ScaleRange range;
    const auto menu =
        gui::sizeMenu(range, 1.25f, [&chosen](float s) { chosen.push_back(s); }, [&defaults] { ++defaults; });

    std::vector<juce::String> names;
    std::vector<juce::String> ticked;
    for (juce::PopupMenu::MenuItemIterator it(menu); it.next();)
    {
        auto& item = it.getItem();
        if (item.isSeparator)
        {
            names.emplace_back("-");
            continue;
        }
        names.push_back(item.text);
        if (item.isTicked)
        {
            ticked.push_back(item.text);
        }
        REQUIRE(item.action != nullptr);
        item.action();
    }
    CHECK(names ==
          std::vector<juce::String>{"75 %", "100 %", "125 %", "150 %", "175 %", "200 %", "-", "Set as default"});
    CHECK(ticked == std::vector<juce::String>{"125 %"});
    CHECK(chosen == std::vector<float>{0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f});
    CHECK(defaults == 1);
}

TEST_CASE("Zoom: the theme draws the editor's corner", "[gui][zoom]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    gui::ThemeLook look(theme);
    juce::Component holder;
    holder.setSize(40, 40);
    juce::ResizableCornerComponent corner(&holder, nullptr);
    corner.setLookAndFeel(&look);
    corner.setBounds(0, 0, 40, 40);
    const auto image = headless::render(corner);
    std::size_t edge = 0;
    std::size_t jucesOwn = 0;
    for (int y = 0; y < image.getHeight(); ++y)
    {
        for (int x = 0; x < image.getWidth(); ++x)
        {
            const auto c = image.getPixelAt(x, y);
            edge += (c == theme.colour.panelEdge) ? 1U : 0U;
            jucesOwn += (c == juce::Colours::lightgrey || c == juce::Colours::darkgrey) ? 1U : 0U;
        }
    }
    CHECK(edge > 20);
    CHECK(jucesOwn == 0);
    corner.setLookAndFeel(nullptr);
}
