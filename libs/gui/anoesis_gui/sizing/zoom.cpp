// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "zoom.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace anoesis::gui
{

float ScaleRange::clamp(float scale) const noexcept
{
    if (!std::isfinite(scale))
    {
        scale = 1.0f;
    }
    return std::clamp(scale, minimum, maximum);
}

float fitScale(juce::Point<int> design, juce::Rectangle<int> area) noexcept
{
    if (design.x <= 0 || design.y <= 0)
    {
        return 1.0f;
    }
    return std::min(static_cast<float>(area.getWidth()) / static_cast<float>(design.x),
                    static_cast<float>(area.getHeight()) / static_cast<float>(design.y));
}

juce::Point<int> sizeAt(juce::Point<int> design, float scale) noexcept
{
    return {juce::roundToInt(static_cast<float>(design.x) * scale),
            juce::roundToInt(static_cast<float>(design.y) * scale)};
}

juce::String scaleText(float scale)
{
    return juce::String(juce::roundToInt(scale * 100.0f)) + " %";
}

// ---------------------------------------------------------------------------
// ScaleConstrainer

ScaleConstrainer::ScaleConstrainer(ScaleRange range) : scales(std::move(range)) {}

void ScaleConstrainer::setDesign(juce::Point<int> design)
{
    designSize = design;
    if (design.x <= 0 || design.y <= 0)
    {
        return;
    }
    const auto low = sizeAt(design, scales.minimum);
    const auto high = sizeAt(design, scales.maximum);
    setSizeLimits(low.x, low.y, high.x, high.y);
    setFixedAspectRatio(static_cast<double>(design.x) / static_cast<double>(design.y));
}

// ---------------------------------------------------------------------------
// Zoom

Zoom::Zoom(juce::Component& design, ScaleRange range) : content(&design), sizes(std::move(range)) {}

void Zoom::setDesignSize(juce::Point<int> size)
{
    sizes.setDesign(size);
    // The design keeps its own bounds; the transform alone scales and places
    // it, so its layout runs once per design size, never per zoom.
    content->setBounds(0, 0, size.x, size.y);
}

juce::Point<int> Zoom::choose(float scale)
{
    chosen = sizes.range().clamp(scale);
    return sizeAt(sizes.design(), chosen);
}

float Zoom::fit(juce::Rectangle<int> area)
{
    const auto design = sizes.design();
    if (area.getWidth() == sizeAt(design, chosen).x && area.getHeight() == sizeAt(design, chosen).y)
    {
        current = chosen;
    }
    else
    {
        current = sizes.range().clamp(fitScale(design, area));
    }
    const auto size = sizeAt(design, current);
    // Centred on whole pixels, so that a design at a whole scale stays on
    // the pixel grid.
    const int x = area.getX() + ((area.getWidth() - size.x) / 2);
    const int y = area.getY() + ((area.getHeight() - size.y) / 2);
    content->setTransform(
        juce::AffineTransform::scale(current).translated(static_cast<float>(x), static_cast<float>(y)));
    return current;
}

juce::PopupMenu sizeMenu(const ScaleRange& range, float current, const std::function<void(float)>& choose,
                         const std::function<void()>& setDefault)
{
    juce::PopupMenu menu;
    for (const float step : range.steps)
    {
        juce::PopupMenu::Item item(scaleText(step));
        item.setTicked(std::abs(step - current) < 0.0005f);
        item.setAction([choose, step] { choose(step); });
        menu.addItem(std::move(item));
    }
    menu.addSeparator();
    juce::PopupMenu::Item save("Set as default");
    save.setAction(setDefault);
    menu.addItem(std::move(save));
    return menu;
}

} // namespace anoesis::gui
