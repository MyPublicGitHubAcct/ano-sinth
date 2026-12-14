// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "resize_candidates.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace anoesis::test::gui_resize
{

float fitScale(juce::Point<int> design, juce::Rectangle<int> area) noexcept
{
    if (design.x <= 0 || design.y <= 0)
    {
        return 1.0f;
    }
    return std::min(static_cast<float>(area.getWidth()) / static_cast<float>(design.x),
                    static_cast<float>(area.getHeight()) / static_cast<float>(design.y));
}

float nearestStep(float scale, const std::vector<float>& steps) noexcept
{
    if (steps.empty())
    {
        return scale;
    }
    float best = steps.front();
    for (const float s : steps)
    {
        if (std::abs(s - scale) < std::abs(best - scale))
        {
            best = s;
        }
    }
    return best;
}

juce::Point<int> sizeAt(juce::Point<int> design, float scale) noexcept
{
    return {juce::roundToInt(static_cast<float>(design.x) * scale),
            juce::roundToInt(static_cast<float>(design.y) * scale)};
}

juce::Rectangle<int> scaled(juce::Rectangle<int> r, float scale) noexcept
{
    return (r.toFloat() * scale).toNearestIntEdges();
}

gui::Theme scaledTheme(const gui::Theme& base, float scale)
{
    gui::Theme t = base;
    t.size.corner *= scale;
    t.size.rule *= scale;
    t.size.arcWidth *= scale;
    t.size.caption *= scale;
    t.size.valueText *= scale;
    t.size.heading *= scale;
    t.size.lcdText *= scale;
    return t;
}

// ---------------------------------------------------------------------------
// ScaleConstrainer

ScaleConstrainer::ScaleConstrainer(juce::Point<int> design, Sizing sizing, ScaleLimits limits)
    : designSize(design), kind(sizing), range(std::move(limits))
{
    const auto low = sizeAt(designSize, range.minimum);
    const auto high = sizeAt(designSize, range.maximum);
    setSizeLimits(low.x, low.y, high.x, high.y);
    if (kind != Sizing::free)
    {
        setFixedAspectRatio(static_cast<double>(designSize.x) / static_cast<double>(designSize.y));
    }
}

void ScaleConstrainer::checkBounds(juce::Rectangle<int>& bounds, const juce::Rectangle<int>& previous,
                                   const juce::Rectangle<int>& limits, bool stretchingTop, bool stretchingLeft,
                                   bool stretchingBottom, bool stretchingRight)
{
    juce::ComponentBoundsConstrainer::checkBounds(bounds, previous, limits, stretchingTop, stretchingLeft,
                                                  stretchingBottom, stretchingRight);
    if (kind != Sizing::steps)
    {
        return;
    }
    const float s = nearestStep(fitScale(designSize, bounds), range.steps);
    const auto size = sizeAt(designSize, s);
    // A side dragged from the left or the top keeps the other edge.
    const int x = stretchingLeft ? bounds.getRight() - size.x : bounds.getX();
    const int y = stretchingTop ? bounds.getBottom() - size.y : bounds.getY();
    bounds = {x, y, size.x, size.y};
}

// ---------------------------------------------------------------------------
// ToyDesign

template <typename T, typename... Args>
T& ToyDesign::add(juce::Rectangle<int> at, Args&&... args)
{
    auto made = std::make_unique<T>(std::forward<Args>(args)...);
    T& c = *made;
    addAndMakeVisible(c);
    placed.push_back({.component = &c, .at = at});
    owned.push_back(std::move(made));
    return c;
}

template <typename T>
T& ToyDesign::addControl(juce::Rectangle<int> at, gui_toy::ToyRows& rows, std::size_t index,
                         const gui::Interaction& settings)
{
    T& c = add<T>(at, rows, index, current, settings);
    live.push_back(&c);
    return c;
}

ToyDesign::ToyDesign(gui_toy::ToyRows& rows, const gui::Theme& theme) : base(theme), current(theme)
{
    namespace row = gui_toy::row;
    const gui::Interaction settings;

    // The panels first, so their frames are under their controls.
    (void)add<gui::Panel>({8, 8, 288, 244}, current, juce::String("Oscillator"));
    (void)add<gui::Panel>({304, 8, 136, 244}, current, juce::String("Filter"));

    volume = &addControl<gui::Knob>({20, 40, 64, 84}, rows, row::volume, settings);
    (void)addControl<gui::Knob>({92, 40, 64, 84}, rows, row::pan, settings);
    (void)addControl<gui::Stepper>({174, 60, 86, 44}, rows, row::octave, settings);
    (void)addControl<gui::MenuButton>({20, 150, 120, 44}, rows, row::wave, settings);
    (void)addControl<gui::Toggle>({164, 160, 76, 26}, rows, row::retrig, settings);

    (void)addControl<gui::MenuButton>({312, 40, 120, 44}, rows, row::filterType, settings);
    (void)addControl<gui::Fader>({316, 100, 44, 140}, rows, row::volume, settings);
    (void)addControl<gui::Knob>({368, 128, 64, 84}, rows, row::pan, settings);

    auto& lcd = add<gui::LcdPanel>({448, 8, 104, 120}, current);
    const gui::LcdPanel::Page page{
        .title = "Delay",
        .lines =
            {
                {.name = "Time", .value = "1/8"},
                {.name = "Mix", .value = "24 %"},
            },
        .selected = 0,
        .enabled = true,
        .footer = "A1",
    };
    lcd.show(page);
    auto& meter = add<gui::Meter>({448, 140, 34, 112}, current);
    (void)meter.show({.left = 0.5f, .right = 0.3f, .overLeft = false, .overRight = false});
    auto& wheel = add<gui::Wheel>({496, 140, 28, 112}, current, juce::String("Mod"), false);
    wheel.setPosition(0.4f);

    for (auto* c : live)
    {
        (void)c->update();
    }
    setSize(width, height);
    layOut(1.0f);
}

ToyDesign::~ToyDesign()
{
    removeAllChildren();
}

void ToyDesign::layOut(float scale)
{
    layoutScale = scale;
    current = scaledTheme(base, scale);
    for (const auto& p : placed)
    {
        p.component->setBounds(scaled(p.at, scale));
    }
    repaint();
}

void ToyDesign::paint(juce::Graphics& g)
{
    g.fillAll(current.colour.background);
}

// ---------------------------------------------------------------------------
// ResizableFrame

ResizableFrame::ResizableFrame(gui_toy::ToyRows& rows, const gui::Theme& theme, Scaling scaling, Sizing sizing,
                               ScaleLimits limits)
    : mode(scaling), sizes({ToyDesign::width, ToyDesign::height}, sizing, std::move(limits)), content(rows, theme)
{
    addAndMakeVisible(content);
    setSize(ToyDesign::width, ToyDesign::height);
}

void ResizableFrame::setScale(float scale)
{
    const auto size = sizeAt({ToyDesign::width, ToyDesign::height}, scale);
    sizes.setBoundsForComponent(this, getBounds().withSize(size.x, size.y), false, false, false, false);
}

juce::Rectangle<float> ResizableFrame::designArea() const
{
    if (mode == Scaling::transform)
    {
        return content.getBoundsInParent().toFloat().transformedBy(content.getTransform());
    }
    return content.getBoundsInParent().toFloat();
}

double ResizableFrame::unusedShare() const
{
    const auto whole = static_cast<double>(getWidth()) * static_cast<double>(getHeight());
    if (whole <= 0.0)
    {
        return 0.0;
    }
    const auto a = designArea().getIntersection(getLocalBounds().toFloat());
    return 1.0 - (static_cast<double>(a.getWidth()) * static_cast<double>(a.getHeight()) / whole);
}

void ResizableFrame::paint(juce::Graphics& g)
{
    g.fillAll(content.theme().colour.background);
}

void ResizableFrame::resized()
{
    const juce::Point<int> design{ToyDesign::width, ToyDesign::height};
    current = fitScale(design, getLocalBounds());
    const auto size = sizeAt(design, current);
    const int x = (getWidth() - size.x) / 2;
    const int y = (getHeight() - size.y) / 2;
    if (mode == Scaling::transform)
    {
        // The design keeps its 100 % bounds; the transform scales it and
        // places it. (JUCE asserts if an editor transforms itself: the host's
        // scale is the editor's, so the child carries ours.)
        content.setBounds(0, 0, design.x, design.y);
        content.setTransform(
            juce::AffineTransform::scale(current).translated(static_cast<float>(x), static_cast<float>(y)));
        if (!juce::exactlyEqual(content.laidOutAt(), 1.0f))
        {
            content.layOut(1.0f);
        }
    }
    else
    {
        content.setTransform({});
        content.setBounds(x, y, size.x, size.y);
        content.layOut(current);
    }
}

} // namespace anoesis::test::gui_resize
