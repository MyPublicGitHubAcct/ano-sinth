// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "plugin_editor.hpp"

#include "brutalis_theme.hpp"
#include "parameter_table.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <string>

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

juce::String EditorControls::name(std::size_t i) const
{
    const auto n = parameterTable().rows[i].name;
    return juce::String::fromUTF8(n.data(), static_cast<int>(n.size()));
}

std::optional<float> EditorControls::parse(std::size_t i, const juce::String& text) const
{
    return processor->parameter(i).valueForText(text);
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

ReadoutDisplay::ReadoutDisplay(const PluginProcessor& p, const anoesis::gui::Theme& theme)
    : processor(&p), look(&theme), meter(theme), last(p.readout())
{
    (void)meter.show({.left = last.left, .right = last.right, .overLeft = last.overLeft, .overRight = last.overRight});
    addAndMakeVisible(meter);
    setSize(120, 160);
}

bool ReadoutDisplay::update()
{
    // What it draws: the block count changes every block and isn't shown.
    const Readout r = processor->readout();
    const bool levels =
        meter.show({.left = r.left, .right = r.right, .overLeft = r.overLeft, .overRight = r.overRight});
    if (!levels && r.activeVoices == last.activeVoices && r.maximumVoices == last.maximumVoices)
    {
        return false;
    }
    last = r;
    return true;
}

void ReadoutDisplay::resized()
{
    meter.setBounds(getLocalBounds().removeFromLeft(34));
}

void ReadoutDisplay::paint(juce::Graphics& g)
{
    const auto& t = *look;
    auto text = getLocalBounds().toFloat().withTrimmedLeft(42.0f);
    g.setColour(t.colour.label);
    g.setFont(t.captionFont());
    g.drawText(t.caption("Voices"), text.removeFromTop(16.0f).toNearestInt(), juce::Justification::centredLeft);
    g.setColour(t.colour.value);
    g.setFont(t.valueFont());
    g.drawText(juce::String(last.activeVoices) + " / " + juce::String(last.maximumVoices),
               text.removeFromTop(16.0f).toNearestInt(), juce::Justification::centredLeft);
}

// ---------------------------------------------------------------------------
// ThemedKeyboard

ThemedKeyboard::ThemedKeyboard(juce::MidiKeyboardState& state, const anoesis::gui::Theme& theme)
    : juce::MidiKeyboardComponent(state, juce::KeyboardComponentBase::horizontalKeyboard), look(&theme)
{
    const auto& c = theme.colour;
    setColour(whiteNoteColourId, c.keyWhite);
    setColour(blackNoteColourId, c.keyBlack);
    setColour(keySeparatorLineColourId, c.keyBlack);
    setColour(keyDownOverlayColourId, c.keyDown);
    setColour(mouseOverKeyOverlayColourId, c.accent.withAlpha(0.15f));
    setColour(textLabelColourId, c.label);
    setColour(upDownButtonBackgroundColourId, c.panel);
    setColour(upDownButtonArrowColourId, c.accent);
}

void ThemedKeyboard::drawWhiteNote(int note, juce::Graphics& g, juce::Rectangle<float> area, bool isDown, bool isOver,
                                   juce::Colour /*lineColour*/, juce::Colour textColour)
{
    anoesis::gui::paintKey(g, *look, area, false, isDown);
    if (isOver && !isDown)
    {
        g.setColour(findColour(mouseOverKeyOverlayColourId));
        g.fillRect(area);
    }
    const auto text = getWhiteNoteText(note);
    if (text.isNotEmpty())
    {
        g.setColour(textColour);
        g.setFont(look->captionFont().withHeight(std::min(look->size.caption, area.getWidth() * 0.6f)));
        g.drawText(text, area.withTrimmedLeft(1.0f).withTrimmedBottom(2.0f), juce::Justification::centredBottom, false);
    }
}

void ThemedKeyboard::drawBlackNote(int /*note*/, juce::Graphics& g, juce::Rectangle<float> area, bool isDown,
                                   bool isOver, juce::Colour /*noteFillColour*/)
{
    anoesis::gui::paintKey(g, *look, area, true, isDown);
    if (isOver && !isDown)
    {
        g.setColour(findColour(mouseOverKeyOverlayColourId));
        g.fillRect(area);
    }
}

// ---------------------------------------------------------------------------
// The scales

const anoesis::gui::ScaleRange& editorScales()
{
    static const anoesis::gui::ScaleRange range;
    return range;
}

// ---------------------------------------------------------------------------
// The wheels

int bendOf(float position) noexcept
{
    const float p = std::clamp(position, 0.0f, 1.0f);
    if (p <= 0.5f)
    {
        return static_cast<int>(std::lround(p * 2.0f * 8192.0f));
    }
    return 8192 + static_cast<int>(std::lround((p - 0.5f) * 2.0f * 8191.0f));
}

int modOf(float position) noexcept
{
    return static_cast<int>(std::lround(std::clamp(position, 0.0f, 1.0f) * 127.0f));
}

// ---------------------------------------------------------------------------
// PluginEditor

namespace
{

constexpr int columns = 22;
constexpr int cellWidth = 56;
constexpr int cellHeight = 76;
constexpr int readoutWidth = 130;
constexpr int readoutHeight = 196;
constexpr int keysHeight = 96;
constexpr int wheelWidth = 28;

int controlRows(std::size_t count)
{
    return static_cast<int>((count + columns - 1) / columns);
}

std::unique_ptr<anoesis::gui::Control> controlFor(EditorControls& table, std::size_t row,
                                                  const anoesis::gui::Theme& theme)
{
    const anoesis::gui::Interaction settings;
    switch (parameterTable().rows[row].kind)
    {
    case Kind::continuous:
        return std::make_unique<anoesis::gui::Knob>(table, row, theme, settings);
    case Kind::toggle:
        return std::make_unique<anoesis::gui::Toggle>(table, row, theme, settings);
    case Kind::stepped:
        return std::make_unique<anoesis::gui::Stepper>(table, row, theme, settings);
    case Kind::choice:
        return std::make_unique<anoesis::gui::MenuButton>(table, row, theme, settings);
    }
    return std::make_unique<anoesis::gui::Knob>(table, row, theme, settings);
}

} // namespace

PluginEditor::PluginEditor(PluginProcessor& p)
    : juce::AudioProcessorEditor(p),
      plugin(&p),
      look(brutalisTheme()),
      lookAndFeel(look),
      table(p),
      meter(p, look),
      keyboard(keyState, look),
      bend(look, "Pitch", true),
      mod(look, "Mod", false),
      refresher(designView),
      timer([this] { (void)tick(); })
{
    setLookAndFeel(&lookAndFeel);
    addAndMakeVisible(designView);

    controls.reserve(table.size());
    for (std::size_t row = 0; row < table.size(); ++row)
    {
        controls.push_back(controlFor(table, row, look));
        designView.addAndMakeVisible(*controls.back());
        refresher.add(*controls.back());
    }
    designView.addAndMakeVisible(meter);
    refresher.add(meter);

    // The keyboard plays through the processor's queue; it shows only its
    // own keys, not a host's (docs/gui/editor.md, recommendation 6).
    keyboard.setWantsKeyboardFocus(false);
    keyState.addListener(this);
    designView.addChildComponent(keyboard);

    bend.onMove = [this](float position)
    {
        plugin->wheelState().setBend(bendOf(position));
    };
    mod.onMove = [this](float position)
    {
        plugin->wheelState().setMod(modOf(position));
    };
    designView.addChildComponent(bend);
    designView.addChildComponent(mod);

    keysButton.setClickingTogglesState(false);
    keysButton.onClick = [this]
    {
        plugin->showKeyboard(!plugin->keyboardShown());
        layOut(plugin->keyboardShown());
    };
    designView.addAndMakeVisible(keysButton);

    sizesButton.setButtonText("Size");
    sizesButton.onClick = [this]
    {
        sizeMenu().showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&sizesButton).withDeletionCheck(*this));
    };
    designView.addAndMakeVisible(sizesButton);

    // Resizable from here, as the Standalone reads it once: JUCE's corner in
    // every format (an AU's only drag), a host's edges where it has them,
    // each through the zoom's constrainer.
    setConstrainer(&zoom.constrainer());
    setResizable(true, true);
    layOut(plugin->keyboardShown());
    timer.startTimerHz(refreshHz);
}

PluginEditor::~PluginEditor()
{
    timer.stopTimer();
    // A key still down is released, so no note sticks when the editor closes.
    keyState.allNotesOff(0);
    keyState.removeListener(this);
    setLookAndFeel(nullptr);
}

anoesis::gui::Refreshed PluginEditor::tick()
{
    const auto r = refresher.tick();
    // A session loaded, or another editor's button: the keyboard follows.
    if (plugin->keyboardShown() != keysShown)
    {
        layOut(plugin->keyboardShown());
    }
    // A session loaded: the editor follows its scale.
    if (!juce::exactlyEqual(plugin->editorScale(), zoom.scale()))
    {
        setScale(plugin->editorScale());
    }
    return r;
}

anoesis::gui::Control& PluginEditor::control(std::size_t row) const
{
    return *controls[row];
}

void PluginEditor::layOut(bool keyboardShown)
{
    keysShown = keyboardShown;
    keyboard.setVisible(keyboardShown);
    bend.setVisible(keyboardShown);
    mod.setVisible(keyboardShown);
    keysButton.setButtonText(keyboardShown ? "Hide keys" : "Show keys");
    keysButton.setToggleState(keyboardShown, juce::dontSendNotification);
    const int top = std::max(controlRows(controls.size()) * cellHeight, readoutHeight);
    zoom.setDesignSize({(columns * cellWidth) + readoutWidth, top + (keyboardShown ? keysHeight : 0)});
    layOutDesign();
    setScale(plugin->editorScale());
}

void PluginEditor::setScale(float scale)
{
    const auto size = zoom.choose(scale);
    setSize(size.x, size.y);
    // Also when the size didn't change: the scale chosen is met exactly.
    fitDesign();
}

void PluginEditor::fitDesign()
{
    if (getWidth() <= 0 || getHeight() <= 0 || zoom.designSize().x <= 0)
    {
        return;
    }
    plugin->setEditorScale(zoom.fit(getLocalBounds()));
}

juce::PopupMenu PluginEditor::sizeMenu()
{
    return anoesis::gui::sizeMenu(
        zoom.range(), zoom.scale(), [this](float s) { setScale(s); }, [this] { (void)plugin->saveScaleAsDefault(); });
}

void PluginEditor::paint(juce::Graphics& g)
{
    // Under the design; a band of a pixel at most where a size rounds.
    g.fillAll(look.colour.panel);
}

void PluginEditor::resized()
{
    fitDesign();
}

void PluginEditor::Design::paint(juce::Graphics& g)
{
    editor->paintDesign(g);
}

void PluginEditor::Design::resized()
{
    editor->layOutDesign();
}

void PluginEditor::paintDesign(juce::Graphics& g)
{
    g.fillAll(look.colour.panel);
    if (keysShown)
    {
        g.setColour(look.colour.background);
        g.fillRect(designView.getLocalBounds().removeFromBottom(keysHeight));
    }
}

void PluginEditor::layOutDesign()
{
    for (std::size_t i = 0; i < controls.size(); ++i)
    {
        const int c = static_cast<int>(i % columns);
        const int r = static_cast<int>(i / columns);
        const juce::Rectangle<int> cell(c * cellWidth, r * cellHeight, cellWidth, cellHeight);
        auto& control = *controls[i];
        // A knob fills its cell; the others keep their height, centred in it.
        int h = 44;
        if (control.role() == anoesis::gui::Control::Role::knob)
        {
            h = cellHeight;
        }
        else if (control.role() == anoesis::gui::Control::Role::toggle)
        {
            h = 26;
        }
        control.setBounds(cell.withSizeKeepingCentre(cellWidth, h));
    }
    auto side = juce::Rectangle<int>(columns * cellWidth, 0, readoutWidth, readoutHeight).reduced(5);
    keysButton.setBounds(side.removeFromBottom(24));
    side.removeFromBottom(6);
    sizesButton.setBounds(side.removeFromBottom(24));
    side.removeFromBottom(8);
    meter.setBounds(side);

    if (keysShown)
    {
        auto strip = designView.getLocalBounds().removeFromBottom(keysHeight).reduced(6);
        bend.setBounds(strip.removeFromLeft(wheelWidth));
        strip.removeFromLeft(6);
        mod.setBounds(strip.removeFromLeft(wheelWidth));
        strip.removeFromLeft(10);
        keyboard.setBounds(strip);
    }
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
