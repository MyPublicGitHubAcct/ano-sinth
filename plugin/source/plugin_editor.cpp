// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "plugin_editor.hpp"

#include "parameter_table.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

namespace brutalis
{

// ---------------------------------------------------------------------------
// EditorControls

EditorControls::EditorControls(PluginProcessor& p) : processor(&p) {}

std::size_t EditorControls::size() const noexcept
{
    return parameterTable().rows.size();
}

float EditorControls::value(std::size_t i) const noexcept
{
    // The host value, 0-1, from the row's atomic (value() is the row's own
    // units).
    return processor->parameter(i).getValue();
}

float EditorControls::defaultValue(std::size_t i) const noexcept
{
    return processor->parameter(i).getDefaultValue();
}

int EditorControls::steps(std::size_t i) const noexcept
{
    const auto& row = parameterTable().rows[i];
    if (row.kind == Kind::toggle)
    {
        return 2;
    }
    return row.kind == Kind::continuous ? 0 : row.steps;
}

juce::String EditorControls::text(std::size_t i, float value) const
{
    return processor->parameter(i).getText(value, 64);
}

void EditorControls::begin(std::size_t i)
{
    processor->beginDrag(i);
}

void EditorControls::set(std::size_t i, float value)
{
    processor->drag(i, value);
}

void EditorControls::end(std::size_t i)
{
    processor->endDrag(i);
}

// ---------------------------------------------------------------------------
// ReadoutDisplay

ReadoutDisplay::ReadoutDisplay(const PluginProcessor& p) : processor(&p), last(p.readout())
{
    setSize(120, 64);
}

bool ReadoutDisplay::update()
{
    // What it draws: the block count changes every block and isn't shown.
    const Readout r = processor->readout();
    const auto same = [](float a, float b)
    {
        return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
    };
    if (same(r.left, last.left) && same(r.right, last.right) && r.overLeft == last.overLeft &&
        r.overRight == last.overRight && r.activeVoices == last.activeVoices && r.maximumVoices == last.maximumVoices)
    {
        return false;
    }
    last = r;
    return true;
}

void ReadoutDisplay::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour(juce::Colour(0xff15181b));
    g.fillRect(bounds);
    const auto bar = [&](float level, bool over, float x)
    {
        const float db = level > 0.0f ? 20.0f * std::log10(level) : -100.0f;
        const float h = std::clamp((db + 60.0f) / 66.0f, 0.0f, 1.0f) * (bounds.getHeight() - 20.0f);
        g.setColour(over ? juce::Colours::red : juce::Colour(0xff50c060));
        g.fillRect(x, bounds.getHeight() - 16.0f - h, 10.0f, h);
    };
    bar(last.left, last.overLeft, 4.0f);
    bar(last.right, last.overRight, 18.0f);
    g.setColour(juce::Colour(0xffc8ccd0));
    g.setFont(juce::FontOptions(11.0f));
    g.drawText(juce::String(last.activeVoices) + " / " + juce::String(last.maximumVoices),
               bounds.withTop(bounds.getHeight() - 14.0f), juce::Justification::centredLeft);
}

// ---------------------------------------------------------------------------
// PluginEditor

namespace
{

constexpr int columns = 20;
constexpr int knobWidth = 48;
constexpr int knobHeight = 64;
constexpr int readoutWidth = 130;
constexpr int keysHeight = 80;
constexpr int wheelWidth = 24;

} // namespace

PluginEditor::PluginEditor(PluginProcessor& p)
    : juce::AudioProcessorEditor(p),
      plugin(&p),
      controls(p),
      meter(p),
      keyboard(keyState, juce::KeyboardComponentBase::horizontalKeyboard),
      refresher(*this),
      timer([this] { (void)tick(); })
{
    knobs.reserve(controls.size());
    for (std::size_t row = 0; row < controls.size(); ++row)
    {
        knobs.push_back(std::make_unique<anoesis::gui::Knob>(controls, row));
        addAndMakeVisible(*knobs.back());
        refresher.add(*knobs.back());
    }
    addAndMakeVisible(meter);
    refresher.add(meter);

    // The keyboard plays through the processor's queue; it shows only its
    // own keys, not a host's (docs/gui/editor.md, recommendation 6).
    keyboard.setWantsKeyboardFocus(false);
    keyState.addListener(this);
    addAndMakeVisible(keyboard);

    bend.setSliderStyle(juce::Slider::LinearBarVertical);
    bend.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    bend.setRange(0.0, 16383.0, 1.0);
    bend.setValue(anoesis::interop::WheelState::bendCentre, juce::dontSendNotification);
    bend.onValueChange = [this]
    {
        plugin->wheelState().setBend(juce::roundToInt(bend.getValue()));
    };
    // A pitch wheel springs back to its centre.
    bend.onDragEnd = [this]
    {
        bend.setValue(anoesis::interop::WheelState::bendCentre, juce::sendNotificationSync);
    };
    addAndMakeVisible(bend);

    mod.setSliderStyle(juce::Slider::LinearBarVertical);
    mod.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    mod.setRange(0.0, 127.0, 1.0);
    mod.setValue(0.0, juce::dontSendNotification);
    mod.onValueChange = [this]
    {
        plugin->wheelState().setMod(juce::roundToInt(mod.getValue()));
    };
    addAndMakeVisible(mod);

    const int knobRows = static_cast<int>((knobs.size() + columns - 1) / columns);
    setSize((columns * knobWidth) + readoutWidth, (knobRows * knobHeight) + keysHeight);
    timer.startTimerHz(refreshHz);
}

PluginEditor::~PluginEditor()
{
    timer.stopTimer();
    // A key still down is released, so no note sticks when the editor closes.
    keyState.allNotesOff(0);
    keyState.removeListener(this);
}

anoesis::gui::Refreshed PluginEditor::tick()
{
    return refresher.tick();
}

anoesis::gui::Knob& PluginEditor::knob(std::size_t row) const
{
    return *knobs[row];
}

void PluginEditor::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff101214));
}

void PluginEditor::resized()
{
    for (std::size_t i = 0; i < knobs.size(); ++i)
    {
        const int c = static_cast<int>(i % columns);
        const int r = static_cast<int>(i / columns);
        knobs[i]->setBounds(c * knobWidth, r * knobHeight, knobWidth, knobHeight);
    }
    meter.setBounds((columns * knobWidth) + 5, 0, readoutWidth - 10, knobHeight);
    auto strip = getLocalBounds().removeFromBottom(keysHeight).reduced(4);
    bend.setBounds(strip.removeFromLeft(wheelWidth));
    strip.removeFromLeft(4);
    mod.setBounds(strip.removeFromLeft(wheelWidth));
    strip.removeFromLeft(8);
    keyboard.setBounds(strip);
}

void PluginEditor::handleNoteOn(juce::MidiKeyboardState* /*source*/, int channel, int note, float velocity)
{
    if (plugin->keyQueue().press(note, velocity, channel))
    {
        return;
    }
    // The queue is full: the key isn't shown down, and no release is sent.
    refusing = true;
    keyState.noteOff(channel, note, 0.0f);
    refusing = false;
}

void PluginEditor::handleNoteOff(juce::MidiKeyboardState* /*source*/, int channel, int note, float /*velocity*/)
{
    if (!refusing)
    {
        plugin->keyQueue().release(note, channel);
    }
}

} // namespace brutalis
