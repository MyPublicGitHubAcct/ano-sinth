// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "control.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <utility>

namespace anoesis::gui
{

namespace
{

class ControlValue final : public juce::AccessibilityValueInterface
{
public:
    explicit ControlValue(Control& c) : control(&c) {}

    [[nodiscard]] bool isReadOnly() const override
    {
        return control->role() == Control::Role::menu;
    }
    [[nodiscard]] double getCurrentValue() const override
    {
        return control->table().value(control->index());
    }
    [[nodiscard]] juce::String getCurrentValueAsString() const override
    {
        const auto& t = control->table();
        return t.text(control->index(), t.value(control->index()));
    }
    void setValue(double v) override
    {
        control->gestures().setInOneGesture(std::clamp(static_cast<float>(v), 0.0f, 1.0f));
    }
    void setValueAsString(const juce::String& text) override
    {
        const auto v = control->table().parse(control->index(), text);
        if (v.has_value())
        {
            setValue(v.value_or(0.0f));
        }
    }
    [[nodiscard]] AccessibleValueRange getRange() const override
    {
        const int steps = control->table().steps(control->index());
        const double interval = steps > 1 ? 1.0 / static_cast<double>(steps - 1) : 0.0;
        return {{.min = 0.0, .max = 1.0}, interval};
    }

private:
    Control* control;
};

juce::AccessibilityRole roleOf(Control::Role r)
{
    switch (r)
    {
    case Control::Role::knob:
    case Control::Role::fader:
    case Control::Role::stepper:
        return juce::AccessibilityRole::slider;
    case Control::Role::selector:
        return juce::AccessibilityRole::group;
    case Control::Role::toggle:
        return juce::AccessibilityRole::toggleButton;
    case Control::Role::menu:
        return juce::AccessibilityRole::comboBox;
    }
    return juce::AccessibilityRole::slider;
}

class ControlHandler final : public juce::AccessibilityHandler
{
public:
    ControlHandler(Control& c, juce::AccessibilityActions actions)
        : juce::AccessibilityHandler(c, roleOf(c.role()), std::move(actions),
                                     Interfaces{std::make_unique<ControlValue>(c)}),
          control(&c)
    {
    }

    [[nodiscard]] juce::AccessibleState getCurrentState() const override
    {
        auto state = juce::AccessibilityHandler::getCurrentState();
        if (control->role() == Control::Role::toggle)
        {
            state = state.withCheckable();
            if (control->table().value(control->index()) >= 0.5f)
            {
                state = state.withChecked();
            }
        }
        return state;
    }

private:
    Control* control;
};

} // namespace

Control::Control(ControlTable& table, std::size_t index, const Theme& theme, const Interaction& settings, Role role)
    : shownValue(table.value(index)),
      rows(&table),
      control(index),
      look(&theme),
      kind(role),
      gesturer(table, index, settings),
      shortName(table.name(index))
{
    setWantsKeyboardFocus(true);
    setTitle(table.name(index));
}

bool Control::update()
{
    const float v = rows->value(control);
    if (std::bit_cast<std::uint32_t>(v) == std::bit_cast<std::uint32_t>(shownValue))
    {
        return false;
    }
    shownValue = v;
    return true;
}

void Control::setCaption(juce::String text)
{
    shortName = std::move(text);
    repaint();
}

void Control::setForm(Form f)
{
    drawn = f;
    repaint();
}

void Control::showFocus(bool on)
{
    focusShown = on;
}

void Control::mouseDown(const juce::MouseEvent& e)
{
    if (onTouch)
    {
        onTouch(*this);
    }
    gesturer.press(e.position, e.mods, centre());
    if (gesturer.menuRequested() && onMenu)
    {
        onMenu(*this);
    }
}

void Control::mouseDrag(const juce::MouseEvent& e)
{
    gesturer.drag(e.position, e.mods);
}

void Control::mouseUp(const juce::MouseEvent& e)
{
    gesturer.release();
    if (gesturer.clickedToShow())
    {
        clicked(e);
    }
}

void Control::mouseDoubleClick(const juce::MouseEvent& /*e*/)
{
    gesturer.doubleClick();
}

void Control::mouseWheelMove(const juce::MouseEvent& /*e*/, const juce::MouseWheelDetails& w)
{
    gesturer.wheel(w);
}

bool Control::keyPressed(const juce::KeyPress& k)
{
    return gesturer.key(k);
}

void Control::focusGained(FocusChangeType /*cause*/)
{
    focusShown = true;
    repaint();
}

void Control::focusLost(FocusChangeType /*cause*/)
{
    focusShown = false;
    repaint();
}

std::unique_ptr<juce::AccessibilityHandler> Control::createAccessibilityHandler()
{
    juce::AccessibilityActions actions;
    const auto press = [this]
    {
        activate();
    };
    if (kind == Role::toggle)
    {
        actions.addAction(juce::AccessibilityActionType::toggle, press);
        actions.addAction(juce::AccessibilityActionType::press, press);
    }
    if (kind == Role::menu)
    {
        actions.addAction(juce::AccessibilityActionType::showMenu, press);
        actions.addAction(juce::AccessibilityActionType::press, press);
    }
    if (kind == Role::selector)
    {
        actions.addAction(juce::AccessibilityActionType::press, press);
    }
    return std::make_unique<ControlHandler>(*this, std::move(actions));
}

void Control::activate() {}

void Control::clicked(const juce::MouseEvent& /*e*/)
{
    if (kind == Role::toggle || kind == Role::menu)
    {
        activate();
        return;
    }
    if (onShowValue)
    {
        onShowValue(*this);
    }
}

juce::Point<float> Control::centre() const
{
    return getLocalBounds().toFloat().getCentre();
}

void Control::paintFocus(juce::Graphics& g, juce::Rectangle<float> around) const
{
    if (!focusShown)
    {
        return;
    }
    g.setColour(look->colour.focus);
    g.drawRoundedRectangle(around.reduced(1.0f), std::max(look->size.corner, 2.0f), 2.0f);
}

void Control::drawCaption(juce::Graphics& g, juce::Rectangle<float> area) const
{
    g.setColour(look->colour.label);
    g.setFont(look->captionFont());
    g.drawFittedText(look->caption(shortName), area.toNearestInt(), juce::Justification::centred, 1, 0.8f);
}

void Control::drawValue(juce::Graphics& g, juce::Rectangle<float> area) const
{
    g.setColour(look->colour.value);
    g.setFont(look->valueFont());
    g.drawFittedText(rows->text(control, shownValue), area.toNearestInt(), juce::Justification::centred, 1, 0.75f);
}

} // namespace anoesis::gui
