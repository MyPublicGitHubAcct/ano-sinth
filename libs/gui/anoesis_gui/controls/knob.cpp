// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "knob.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace anoesis::gui
{

namespace
{

/// A stepped value's nearest step; a continuous value as it is.
float snapped(float v, int steps)
{
    if (steps <= 1)
    {
        return v;
    }
    const auto last = static_cast<float>(steps - 1);
    return std::round(v * last) / last;
}

} // namespace

Knob::Knob(ControlTable& t, std::size_t index) : table(&t), control(index), shownValue(t.value(index))
{
    setSize(48, 64);
}

bool Knob::update()
{
    const float v = table->value(control);
    if (std::bit_cast<std::uint32_t>(v) == std::bit_cast<std::uint32_t>(shownValue))
    {
        return false;
    }
    shownValue = v;
    return true;
}

void Knob::paint(juce::Graphics& g)
{
    constexpr float start = std::numbers::pi_v<float> * 1.25f;
    constexpr float sweep = std::numbers::pi_v<float> * 1.5f;
    const auto bounds = getLocalBounds().toFloat();
    const auto dial = bounds.withHeight(bounds.getWidth()).reduced(4.0f);
    const auto centre = dial.getCentre();
    const float radius = dial.getWidth() * 0.5f;

    g.setColour(juce::Colour(0xff202428));
    g.fillEllipse(dial);

    juce::Path track;
    track.addCentredArc(centre.x, centre.y, radius - 3.0f, radius - 3.0f, 0.0f, -start, -start + sweep, true);
    g.setColour(juce::Colour(0xff3a4048));
    g.strokePath(track, juce::PathStrokeType(3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float angle = -start + (sweep * shownValue);
    juce::Path arc;
    arc.addCentredArc(centre.x, centre.y, radius - 3.0f, radius - 3.0f, 0.0f, -start, angle, true);
    g.setColour(juce::Colour(0xffe0a030));
    g.strokePath(arc, juce::PathStrokeType(3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const juce::Point<float> tip(centre.x + ((radius - 8.0f) * std::sin(angle)),
                                 centre.y - ((radius - 8.0f) * std::cos(angle)));
    g.setColour(juce::Colours::white);
    g.drawLine({centre, tip}, 2.0f);

    g.setColour(juce::Colour(0xffc8ccd0));
    g.setFont(juce::FontOptions(11.0f));
    g.drawText(table->text(control, shownValue), bounds.withTop(dial.getBottom() + 2.0f),
               juce::Justification::centredTop);
}

void Knob::mouseDown(const juce::MouseEvent& /*e*/)
{
    pressValue = table->value(control);
    dragging = true;
    table->begin(control);
}

void Knob::mouseDrag(const juce::MouseEvent& e)
{
    if (!dragging)
    {
        return;
    }
    const float moved = -static_cast<float>(e.getDistanceFromDragStartY()) / dragPixels;
    table->set(control, snapped(std::clamp(pressValue + moved, 0.0f, 1.0f), table->steps(control)));
}

void Knob::mouseUp(const juce::MouseEvent& /*e*/)
{
    if (dragging)
    {
        dragging = false;
        table->end(control);
    }
}

void Knob::mouseDoubleClick(const juce::MouseEvent& /*e*/)
{
    table->begin(control);
    table->set(control, table->defaultValue(control));
    table->end(control);
}

} // namespace anoesis::gui
