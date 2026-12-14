// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "interaction.hpp"
#include "sweep.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>

namespace anoesis::gui
{

namespace
{

using detail::sweepEnd;
using detail::sweepStart;

float snappedTo(float v, int steps)
{
    if (steps <= 1)
    {
        return v;
    }
    const auto last = static_cast<float>(steps - 1);
    return std::round(v * last) / last;
}

bool sameBits(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

} // namespace

Gesturer::Gesturer(ControlTable& t, std::size_t index, const Interaction& settings)
    : table(&t), control(index), s(settings)
{
}

void Gesturer::press(juce::Point<float> at, juce::ModifierKeys mods, juce::Point<float> centre)
{
    menu = false;
    shown = false;
    open = false;
    pressed = false;
    // JUCE reads Ctrl-click on macOS as a menu click, so the reset there is
    // Cmd-click: its command key (docs/gui/design.md, table 5).
    if (mods.isPopupMenu())
    {
        menu = true;
        return;
    }
    if (mods.isCommandDown())
    {
        setInOneGesture(table->defaultValue(control));
        return;
    }
    pressed = true;
    rotary = mods.isAltDown();
    fine = mods.isShiftDown();
    anchorValue = table->value(control);
    lastSent = anchorValue;
    anchorY = at.y;
    dial = centre;
}

void Gesturer::drag(juce::Point<float> at, juce::ModifierKeys mods)
{
    if (!pressed)
    {
        return;
    }
    const int steps = table->steps(control);
    float v = 0.0f;
    if (rotary)
    {
        const float angle = std::atan2(at.x - dial.x, dial.y - at.y);
        v = snappedTo(std::clamp((angle - sweepStart) / (sweepEnd - sweepStart), 0.0f, 1.0f), steps);
    }
    else
    {
        // Shift pressed or released mid-drag continues from where the value
        // is, so the value never jumps.
        const bool nowFine = mods.isShiftDown();
        if (nowFine != fine)
        {
            anchorValue = lastSent;
            anchorY = at.y;
            fine = nowFine;
        }
        const float pixels = anchorY - at.y;
        if (steps > 1)
        {
            const auto n = static_cast<float>(static_cast<int>(pixels / s.pixelsPerStep));
            v = snappedTo(std::clamp(anchorValue + (n * stepSize()), 0.0f, 1.0f), steps);
        }
        else
        {
            const float ratio = fine ? s.fineRatio : 1.0f;
            v = std::clamp(anchorValue + (pixels / s.dragPixels * ratio), 0.0f, 1.0f);
        }
    }
    send(v);
}

void Gesturer::release()
{
    if (!pressed)
    {
        return;
    }
    // Nothing sent: the click asks to see the value.
    shown = !open;
    if (open)
    {
        table->end(control);
    }
    pressed = false;
    open = false;
}

void Gesturer::doubleClick()
{
    setInOneGesture(table->defaultValue(control));
}

void Gesturer::wheel(const juce::MouseWheelDetails& w)
{
    if (pressed)
    {
        return;
    }
    float delta = std::abs(w.deltaX) > std::abs(w.deltaY) ? -w.deltaX : w.deltaY;
    if (w.isReversed)
    {
        delta = -delta;
    }
    if (std::abs(delta) <= 0.0f)
    {
        return;
    }
    const int steps = table->steps(control);
    const float current = table->value(control);
    const float direction = delta > 0.0f ? 1.0f : -1.0f;
    const auto target = [&] -> std::optional<float>
    {
        if (!w.isSmooth)
        {
            // A notch is a notch: the platform's delta differs (Windows 0.23,
            // macOS about 0.04 for one line), so only its sign counts.
            return current + (direction * (steps > 1 ? stepSize() : s.wheelNotch));
        }
        if (steps > 1)
        {
            wheelCarry += delta * s.smoothWheel;
            if (std::abs(wheelCarry) < stepSize())
            {
                return std::nullopt;
            }
            const float oneStep = wheelCarry > 0.0f ? stepSize() : -stepSize();
            wheelCarry = 0.0f;
            return current + oneStep;
        }
        return current + (delta * s.smoothWheel);
    }();
    if (!target.has_value())
    {
        return;
    }
    const float v = snappedTo(std::clamp(target.value_or(current), 0.0f, 1.0f), steps);
    if (!sameBits(v, current))
    {
        setInOneGesture(v);
    }
}

bool Gesturer::key(const juce::KeyPress& k)
{
    const int code = k.getKeyCode();
    const bool shift = k.getModifiers().isShiftDown();
    const int steps = table->steps(control);
    const float current = table->value(control);
    float step = shift ? s.keyFineStep : s.keyStep;
    if (steps > 1)
    {
        step = stepSize();
    }
    const auto target = [&] -> std::optional<float>
    {
        if (code == juce::KeyPress::upKey || code == juce::KeyPress::rightKey)
        {
            return current + step;
        }
        if (code == juce::KeyPress::downKey || code == juce::KeyPress::leftKey)
        {
            return current - step;
        }
        if (code == juce::KeyPress::pageUpKey)
        {
            return current + (10.0f * step);
        }
        if (code == juce::KeyPress::pageDownKey)
        {
            return current - (10.0f * step);
        }
        if (code == juce::KeyPress::homeKey)
        {
            return 0.0f;
        }
        if (code == juce::KeyPress::endKey)
        {
            return 1.0f;
        }
        if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey)
        {
            return table->defaultValue(control);
        }
        return std::nullopt;
    }();
    if (!target.has_value())
    {
        return false;
    }
    const float v = snappedTo(std::clamp(target.value_or(current), 0.0f, 1.0f), steps);
    if (!sameBits(v, current))
    {
        setInOneGesture(v);
    }
    return true;
}

void Gesturer::setInOneGesture(float v)
{
    table->begin(control);
    table->set(control, v);
    table->end(control);
    lastSent = v;
}

void Gesturer::send(float v)
{
    if (sameBits(v, lastSent))
    {
        return;
    }
    if (!open)
    {
        table->begin(control);
        open = true;
    }
    table->set(control, v);
    lastSent = v;
}

float Gesturer::stepSize() const
{
    const int steps = table->steps(control);
    return steps > 1 ? 1.0f / static_cast<float>(steps - 1) : 0.0f;
}

} // namespace anoesis::gui
