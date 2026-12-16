// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "controls.hpp"
#include "sweep.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

namespace anoesis::gui
{

namespace
{

using detail::sweepEnd;
using detail::sweepStart;

juce::Path arcPath(juce::Point<float> c, float radius, float from, float to)
{
    juce::Path p;
    p.addCentredArc(c.x, c.y, radius, radius, 0.0f, from, to, true);
    return p;
}

juce::Point<float> along(juce::Point<float> c, float radius, float angle)
{
    return {c.x + (radius * std::sin(angle)), c.y - (radius * std::cos(angle))};
}

/// Continuous, with its default at ½: its arc starts at the centre.
bool isBipolar(const ControlTable& t, std::size_t i)
{
    return t.steps(i) == 0 && std::bit_cast<std::uint32_t>(t.defaultValue(i)) == std::bit_cast<std::uint32_t>(0.5f);
}

int stepCount(const ControlTable& t, std::size_t i)
{
    return std::max(t.steps(i), 2);
}

float stepValue(int step, int steps)
{
    return static_cast<float>(step) / static_cast<float>(steps - 1);
}

int nearestStep(float v, int steps)
{
    return static_cast<int>(std::lround(v * static_cast<float>(steps - 1)));
}

} // namespace

// ---------------------------------------------------------------------------
// Knob

Knob::Knob(ControlTable& table, std::size_t index, const Theme& theme, const Interaction& settings)
    : Control(table, index, theme, settings, Role::knob)
{
    setSize(64, 84);
}

juce::Rectangle<float> Knob::dialArea() const
{
    const auto b = getLocalBounds().toFloat();
    if (form() == Form::compact)
    {
        // The dial alone, as large as the bounds allow.
        return b.withSizeKeepingCentre(std::min(b.getWidth(), b.getHeight()), std::min(b.getWidth(), b.getHeight()));
    }
    const float side = std::max(std::min(b.getWidth(), b.getHeight() - 32.0f), 8.0f);
    return juce::Rectangle<float>(side, side).withCentre({b.getCentreX(), 16.0f + (side * 0.5f)});
}

juce::Point<float> Knob::centre() const
{
    return dialArea().getCentre();
}

void Knob::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto& c = t.colour;
    const auto b = getLocalBounds().toFloat();
    const auto dial = dialArea();
    const auto mid = dial.getCentre();
    const float angle = sweepStart + ((sweepEnd - sweepStart) * shown());
    const float arcFrom = isBipolar(table(), index()) ? 0.0f : sweepStart;
    const float lo = std::min(arcFrom, angle);
    const float hi = std::max(arcFrom, angle);
    const bool full = form() == Form::full;

    if (full)
    {
        drawCaption(g, b.withHeight(15.0f));
    }

    switch (t.knob)
    {
    case KnobShape::slab:
    {
        const float r = (dial.getWidth() * 0.5f) - (t.size.arcWidth * 0.5f) - 1.0f;
        const juce::PathStrokeType stroke(t.size.arcWidth, juce::PathStrokeType::mitered, juce::PathStrokeType::butt);
        g.setColour(c.track);
        g.strokePath(arcPath(mid, r, sweepStart, sweepEnd), stroke);
        g.setColour(c.accent);
        g.strokePath(arcPath(mid, r, lo, hi), stroke);
        const auto body = dial.reduced(t.size.arcWidth + 5.0f);
        g.setColour(c.knobBody);
        g.fillRect(body);
        g.setColour(c.pointer);
        g.drawLine({mid, along(mid, (body.getWidth() * 0.5f) - 2.0f, angle)}, 4.0f);
        break;
    }
    case KnobShape::cap:
    {
        const float r = (dial.getWidth() * 0.5f) - 2.5f;
        const juce::PathStrokeType stroke(t.size.arcWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        g.setColour(c.track);
        g.strokePath(arcPath(mid, r, sweepStart, sweepEnd), stroke);
        g.setColour(c.accent);
        g.strokePath(arcPath(mid, r, lo, hi), stroke);
        const auto cap = dial.reduced(8.0f);
        g.setGradientFill(juce::ColourGradient(c.knobBody.brighter(0.25f), cap.getTopLeft(), c.knobBody.darker(0.3f),
                                               cap.getBottomRight(), false));
        g.fillEllipse(cap);
        g.setColour(c.knobEdge);
        g.drawEllipse(cap, 1.0f);
        const float outer = (cap.getWidth() * 0.5f) - 3.0f;
        g.setColour(c.pointer);
        g.drawLine({along(mid, outer * 0.45f, angle), along(mid, outer, angle)}, 2.5f);
        break;
    }
    case KnobShape::line:
    {
        const float r = (dial.getWidth() * 0.5f) - 2.0f;
        g.setColour(c.track);
        g.strokePath(arcPath(mid, r, sweepStart, sweepEnd), juce::PathStrokeType(1.0f));
        g.setColour(c.accent);
        g.strokePath(arcPath(mid, r, lo, hi),
                     juce::PathStrokeType(t.size.arcWidth, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
        const auto face = dial.reduced(7.0f);
        g.setColour(c.knobBody);
        g.fillEllipse(face);
        g.setColour(c.knobEdge);
        g.drawEllipse(face, t.size.rule);
        for (const float tick : {sweepStart, 0.0f, sweepEnd})
        {
            g.drawLine({along(mid, r + 3.0f, tick), along(mid, r + 6.0f, tick)}, 1.0f);
        }
        g.setColour(c.pointer);
        g.drawLine({mid, along(mid, (face.getWidth() * 0.5f) - 2.0f, angle)}, 1.5f);
        g.fillEllipse(juce::Rectangle<float>(4.0f, 4.0f).withCentre(mid));
        break;
    }
    }

    if (full)
    {
        drawValue(g, b.withTop(b.getBottom() - 15.0f));
    }
    paintFocus(g, b);
}

// ---------------------------------------------------------------------------
// Fader

Fader::Fader(ControlTable& table, std::size_t index, const Theme& theme, const Interaction& settings)
    : Control(table, index, theme, settings, Role::fader)
{
    setSize(44, 140);
}

void Fader::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto& c = t.colour;
    const auto b = getLocalBounds().toFloat();
    drawCaption(g, b.withHeight(15.0f));
    const auto slot = b.withTrimmedTop(20.0f).withTrimmedBottom(22.0f);
    const float x = slot.getCentreX();
    const float thumbH = t.knob == KnobShape::slab ? 10.0f : 8.0f;
    const float travel = slot.getHeight() - thumbH;
    const float y = slot.getY() + (thumbH * 0.5f) + (travel * (1.0f - shown()));
    const float w = t.knob == KnobShape::line ? 2.0f : t.size.arcWidth;

    g.setColour(c.track);
    g.fillRoundedRectangle(juce::Rectangle<float>(w, slot.getHeight()).withCentre(slot.getCentre()), w * 0.5f);
    g.setColour(c.accent);
    g.fillRect(juce::Rectangle<float>(x - (w * 0.5f), y, w, slot.getBottom() - y));

    const auto thumb = juce::Rectangle<float>(slot.getWidth() - 10.0f, thumbH).withCentre({x, y});
    switch (t.knob)
    {
    case KnobShape::slab:
        g.setColour(c.knobBody);
        g.fillRect(thumb);
        g.setColour(c.pointer);
        g.fillRect(thumb.withSizeKeepingCentre(thumb.getWidth(), 3.0f));
        break;
    case KnobShape::cap:
        g.setColour(c.knobBody.brighter(0.15f));
        g.fillRoundedRectangle(thumb, 3.0f);
        g.setColour(c.knobEdge);
        g.drawRoundedRectangle(thumb, 3.0f, 1.0f);
        g.setColour(c.pointer);
        g.drawLine(thumb.getX() + 3.0f, y, thumb.getRight() - 3.0f, y, 2.0f);
        break;
    case KnobShape::line:
        g.setColour(c.knobBody);
        g.fillRect(thumb);
        g.setColour(c.knobEdge);
        g.drawRect(thumb, t.size.rule);
        g.drawLine(thumb.getX(), y, thumb.getRight(), y, 1.0f);
        break;
    }
    drawValue(g, b.withTop(b.getBottom() - 16.0f));
    paintFocus(g, b);
}

// ---------------------------------------------------------------------------
// Stepper

Stepper::Stepper(ControlTable& table, std::size_t index, const Theme& theme, const Interaction& settings)
    : Control(table, index, theme, settings, Role::stepper)
{
    setSize(86, 44);
}

juce::Rectangle<float> Stepper::arrows() const
{
    const auto box = getLocalBounds().toFloat().withTrimmedTop(18.0f).reduced(1.0f, 0.0f);
    return box.reduced(4.0f, 2.0f).removeFromRight(10.0f);
}

void Stepper::clicked(const juce::MouseEvent& e)
{
    // The arrows' column, widened to a finger's width.
    const auto hit = arrows().expanded(4.0f, 2.0f);
    if (!hit.contains(e.mouseDownPosition))
    {
        Control::clicked(e);
        return;
    }
    const int steps = stepCount(table(), index());
    const int now = nearestStep(table().value(index()), steps);
    const int next = std::clamp(e.mouseDownPosition.y < hit.getCentreY() ? now + 1 : now - 1, 0, steps - 1);
    if (next != now)
    {
        gestures().setInOneGesture(stepValue(next, steps));
    }
}

void Stepper::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto& c = t.colour;
    const auto b = getLocalBounds().toFloat();
    drawCaption(g, b.withHeight(15.0f));
    const auto box = b.withTrimmedTop(18.0f).reduced(1.0f, 0.0f);
    switch (t.knob)
    {
    case KnobShape::slab:
        g.setColour(c.lcdBack);
        g.fillRect(box);
        g.setColour(c.panelEdge);
        g.drawRect(box, t.size.rule);
        break;
    case KnobShape::cap:
        g.setColour(c.background);
        g.fillRoundedRectangle(box, t.size.corner * 0.5f);
        g.setColour(c.panelEdge);
        g.drawRoundedRectangle(box, t.size.corner * 0.5f, 1.0f);
        break;
    case KnobShape::line:
        g.setColour(c.knobBody);
        g.fillRoundedRectangle(box, t.size.corner);
        g.setColour(c.knobEdge);
        g.drawRoundedRectangle(box, t.size.corner, t.size.rule);
        break;
    }
    const auto a = arrows();
    juce::Path up;
    up.addTriangle(a.getX(), a.getCentreY() - 2.0f, a.getRight(), a.getCentreY() - 2.0f, a.getCentreX(),
                   a.getCentreY() - 8.0f);
    juce::Path down;
    down.addTriangle(a.getX(), a.getCentreY() + 2.0f, a.getRight(), a.getCentreY() + 2.0f, a.getCentreX(),
                     a.getCentreY() + 8.0f);
    g.setColour(c.accent);
    g.fillPath(up);
    g.fillPath(down);
    g.setColour(t.knob == KnobShape::slab ? c.lcdText : c.value);
    g.setFont(t.valueFont());
    const auto inner = box.reduced(4.0f, 2.0f).withTrimmedRight(12.0f);
    g.drawFittedText(table().text(index(), shown()), inner.toNearestInt(), juce::Justification::centred, 1, 0.75f);
    paintFocus(g, b);
}

// ---------------------------------------------------------------------------
// Toggle

Toggle::Toggle(ControlTable& table, std::size_t index, const Theme& theme, const Interaction& settings)
    : Control(table, index, theme, settings, Role::toggle)
{
    setSize(76, 26);
}

void Toggle::activate()
{
    gestures().setInOneGesture(table().value(index()) >= 0.5f ? 0.0f : 1.0f);
}

void Toggle::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto& c = t.colour;
    const auto b = getLocalBounds().toFloat();
    const bool on = shown() >= 0.5f;
    const auto name = t.caption(caption());
    switch (t.toggle)
    {
    case SwitchShape::block:
    {
        const auto box = b.reduced(1.0f);
        g.setColour(on ? c.accent : c.track);
        g.fillRect(box);
        g.setColour(c.panelEdge);
        g.drawRect(box, t.size.rule);
        g.setColour(on ? c.onAccent : c.label);
        g.setFont(t.captionFont());
        g.drawFittedText(name + (on ? " ON" : " OFF"), box.toNearestInt(), juce::Justification::centred, 1, 0.8f);
        break;
    }
    case SwitchShape::led:
    {
        const auto lamp = juce::Rectangle<float>(10.0f, 10.0f).withCentre({b.getX() + 10.0f, b.getCentreY()});
        if (on)
        {
            g.setColour(c.accent.withAlpha(0.3f));
            g.fillEllipse(lamp.expanded(3.0f));
        }
        g.setColour(on ? c.accent : c.track);
        g.fillEllipse(lamp);
        g.setColour(c.label);
        g.setFont(t.captionFont());
        g.drawFittedText(name, b.withTrimmedLeft(20.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
        break;
    }
    case SwitchShape::box:
    {
        const auto box = juce::Rectangle<float>(13.0f, 13.0f).withCentre({b.getX() + 9.0f, b.getCentreY()});
        g.setColour(on ? c.accent : c.knobBody);
        g.fillRoundedRectangle(box, 2.0f);
        g.setColour(on ? c.accent : c.knobEdge);
        g.drawRoundedRectangle(box, 2.0f, t.size.rule);
        if (on)
        {
            juce::Path tick;
            tick.startNewSubPath(box.getX() + 3.0f, box.getCentreY());
            tick.lineTo(box.getCentreX() - 1.0f, box.getBottom() - 3.5f);
            tick.lineTo(box.getRight() - 3.0f, box.getY() + 3.0f);
            g.setColour(c.onAccent);
            g.strokePath(tick, juce::PathStrokeType(1.8f));
        }
        g.setColour(c.label);
        g.setFont(t.captionFont());
        g.drawFittedText(name, b.withTrimmedLeft(20.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
        break;
    }
    }
    paintFocus(g, b);
}

// ---------------------------------------------------------------------------
// MenuButton

MenuButton::MenuButton(ControlTable& table, std::size_t index, const Theme& theme, const Interaction& settings)
    : Control(table, index, theme, settings, Role::menu)
{
    setSize(120, 44);
}

juce::PopupMenu MenuButton::menu() const
{
    juce::PopupMenu m;
    const int steps = stepCount(table(), index());
    const int now = nearestStep(shown(), steps);
    juce::String under;
    for (int s = 0; s < steps; ++s)
    {
        const auto heading = table().heading(index(), s);
        if (heading.isNotEmpty() && heading != under)
        {
            // Each heading after the first starts a column.
            if (under.isNotEmpty())
            {
                m.addColumnBreak();
            }
            m.addSectionHeader(heading);
            under = heading;
        }
        m.addItem(s + 1, table().text(index(), stepValue(s, steps)), true, s == now);
    }
    return m;
}

void MenuButton::choose(int item)
{
    const int steps = stepCount(table(), index());
    if (item < 1 || item > steps)
    {
        return;
    }
    gestures().setInOneGesture(stepValue(item - 1, steps));
}

void MenuButton::activate()
{
    auto popup = menu();
    // A popup on the desktop takes JUCE's default look, not its target's.
    popup.setLookAndFeel(&getLookAndFeel());
    popup.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),
                        [safe = juce::Component::SafePointer<MenuButton>(this)](int item)
                        {
                            if (safe != nullptr)
                            {
                                safe->choose(item);
                            }
                        });
}

void MenuButton::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto& c = t.colour;
    const auto b = getLocalBounds().toFloat();
    const bool full = form() == Form::full;
    if (full)
    {
        drawCaption(g, b.withHeight(15.0f));
    }
    // Compact: the box alone, from the top.
    const auto box = (full ? b.withTrimmedTop(18.0f) : b).reduced(1.0f, 0.0f);
    const bool slab = t.knob == KnobShape::slab;
    g.setColour(slab ? c.knobBody : c.knobBody.interpolatedWith(c.panel, 0.4f));
    g.fillRoundedRectangle(box, t.size.corner * 0.5f);
    g.setColour(c.panelEdge);
    g.drawRoundedRectangle(box, t.size.corner * 0.5f, t.size.rule * 0.75f);
    auto inner = box.reduced(6.0f, 2.0f);
    const auto arrow = inner.removeFromRight(9.0f);
    juce::Path down;
    down.addTriangle(arrow.getX(), arrow.getCentreY() - 3.0f, arrow.getRight(), arrow.getCentreY() - 3.0f,
                     arrow.getCentreX(), arrow.getCentreY() + 3.0f);
    g.setColour(c.accent);
    g.fillPath(down);
    g.setColour(slab ? c.pointer : c.value);
    g.setFont(t.valueFont());
    g.drawFittedText(table().text(index(), shown()), inner.toNearestInt(), juce::Justification::centredLeft, 1, 0.75f);
    paintFocus(g, b);
}

// ---------------------------------------------------------------------------
// Selector

Selector::Selector(ControlTable& table, std::size_t index, const Theme& theme, const Interaction& settings, Style style)
    : Control(table, index, theme, settings, Role::selector), look(style)
{
    setSize(120, 24);
}

void Selector::setLeading(int px)
{
    leading = std::max(px, 0);
    repaint();
}

int Selector::chosen() const noexcept
{
    return nearestStep(shown(), stepCount(table(), index()));
}

juce::Rectangle<int> Selector::entryArea(int entry) const
{
    const int n = stepCount(table(), index());
    const int w = getWidth() / n;
    const auto cell = juce::Rectangle<int>(entry * w, 0, w, getHeight());
    return cell.withTrimmedLeft(std::min(leading, w));
}

void Selector::mouseDrag(const juce::MouseEvent& /*e*/)
{
    // A selector chooses by a click alone.
}

void Selector::clicked(const juce::MouseEvent& e)
{
    const int n = stepCount(table(), index());
    for (int i = 0; i < n; ++i)
    {
        // Pressed and released on the same entry: a press dragged away
        // chooses nothing.
        const auto area = entryArea(i).toFloat();
        if (area.contains(e.mouseDownPosition))
        {
            if (!area.contains(e.position))
            {
                return;
            }
            if (i != nearestStep(table().value(index()), n))
            {
                gestures().setInOneGesture(stepValue(i, n));
            }
            return;
        }
    }
}

void Selector::activate()
{
    const int n = stepCount(table(), index());
    const int next = (nearestStep(table().value(index()), n) + 1) % n;
    gestures().setInOneGesture(stepValue(next, n));
}

void Selector::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto& c = t.colour;
    const int n = stepCount(table(), index());
    const int now = chosen();
    if (look == Style::segments)
    {
        const auto frame = getLocalBounds().toFloat().reduced(0.5f);
        g.setColour(c.panelEdge);
        g.drawRoundedRectangle(frame, t.size.corner * 0.5f, t.size.rule);
    }
    for (int i = 0; i < n; ++i)
    {
        const auto area = entryArea(i);
        const bool on = i == now;
        const auto text = t.caption(table().text(index(), stepValue(i, n)));
        if (look == Style::segments)
        {
            if (on)
            {
                g.setColour(c.accent);
                g.fillRoundedRectangle(area.toFloat().reduced(2.0f), t.size.corner * 0.4f);
            }
            g.setColour(on ? c.onAccent : c.label);
            g.setFont(t.captionFont());
            g.drawFittedText(text, area.reduced(2, 0), juce::Justification::centred, 1, 0.8f);
            continue;
        }
        g.setColour(on ? c.heading : c.label);
        g.setFont(t.headingFont());
        g.drawFittedText(text, area.reduced(2, 0), juce::Justification::centredLeft, 1, 0.8f);
        if (on)
        {
            g.setColour(c.accent);
            g.fillRect(area.withTop(area.getBottom() - 2).withWidth(std::min(area.getWidth(), 40)));
        }
    }
    paintFocus(g, getLocalBounds().toFloat());
}

} // namespace anoesis::gui
