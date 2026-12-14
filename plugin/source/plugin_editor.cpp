// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "plugin_editor.hpp"

#include "brutalis_theme.hpp"
#include "parameter_table.hpp"
#include "parameter_text.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <string>

namespace brutalis
{

// ---------------------------------------------------------------------------
// EditorControls

namespace
{

/// A knob whose term the user may see in Hz (docs/gui/layout.md#as-built).
bool isCutoffKnob(std::string_view id)
{
    return id == "filter.a.cutoff" || id == "filter.b.cutoff" || id == "filter_control.cutoff";
}

} // namespace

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
    // Cutoff in Hz (the user's setting, task 4): the knob's own term. The
    // host's text is the parameter's, unchanged.
    if (isCutoffKnob(parameterTable().rows[i].id) && processor->cutoffInHz())
    {
        const auto knob = anoesis::interop::denormalise(processor->parameter(i).spec(), value);
        return {cutoffHzText(knob)};
    }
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

/// The keyboard strip's items, hidden with it.
bool inKeyStrip(std::string_view id)
{
    return id == layout::keyboardId || id == layout::bendId || id == layout::modWheelId;
}

/// The menu a session name is, if it is one.
std::optional<std::size_t> menuOf(std::string_view id)
{
    for (std::size_t m = 0; m < destinationMenus + miscMenus; ++m)
    {
        const auto name =
            m < destinationMenus ? session::destinationName(m) : session::miscSourceName(m - destinationMenus);
        if (name == id)
        {
            return m;
        }
    }
    return std::nullopt;
}

/// The cell a session name is, if the editor shows it as a control.
std::optional<EditorCell> cellOf(std::string_view id)
{
    if (id == session::soloName)
    {
        return EditorCell::solo;
    }
    if (id == session::linkName)
    {
        return EditorCell::ampLink;
    }
    if (id == session::partName)
    {
        return EditorCell::part;
    }
    if (id == session::pageName)
    {
        return EditorCell::stepPage;
    }
    if (id == session::deckPageName)
    {
        return EditorCell::deckPage;
    }
    return std::nullopt;
}

} // namespace

PluginEditor::PluginEditor(PluginProcessor& p)
    : juce::AudioProcessorEditor(p),
      plugin(&p),
      look(brutalisTheme()),
      lookAndFeel(look),
      table(p),
      menus(p),
      cells(p),
      meter(p, look),
      line(look),
      keyboard(keyState, look),
      bend(look, "Pitch", true),
      mod(look, "Mod", false),
      refresher(designView),
      timer([this] { (void)tick(); })
{
    setLookAndFeel(&lookAndFeel);
    addAndMakeVisible(designView);
    const auto& l = layout::editorLayout();

    // The panels first, behind what they frame.
    panels.reserve(l.panels.size());
    for (const auto& box : l.panels)
    {
        panels.push_back(std::make_unique<anoesis::gui::Panel>(look, box.title));
        designView.addAndMakeVisible(*panels.back());
        framed.emplace_back(&box, panels.back().get());
    }

    controls.reserve(table.size());
    for (std::size_t row = 0; row < table.size(); ++row)
    {
        controls.push_back(controlFor(table, row, look));
    }
    const anoesis::gui::Interaction interaction;
    menuControls.reserve(menus.size());
    for (std::size_t m = 0; m < menus.size(); ++m)
    {
        menuControls.push_back(std::make_unique<anoesis::gui::MenuButton>(menus, m, look, interaction));
    }
    cellControls.reserve(cells.size());
    for (std::size_t c = 0; c < cells.size(); ++c)
    {
        const auto cell = static_cast<EditorCell>(c);
        if (cell == EditorCell::solo || cell == EditorCell::ampLink)
        {
            cellControls.push_back(std::make_unique<anoesis::gui::Toggle>(cells, c, look, interaction));
            continue;
        }
        const auto style = cell == EditorCell::deckPage ? anoesis::gui::Selector::Style::tabs
                                                        : anoesis::gui::Selector::Style::segments;
        auto selector = std::make_unique<anoesis::gui::Selector>(cells, c, look, interaction, style);
        if (cell == EditorCell::deckPage)
        {
            selector->setLeading(l.tabLeading);
        }
        cellControls.push_back(std::move(selector));
    }

    // The readouts' component, the keyboard and the buttons.
    keyboard.setWantsKeyboardFocus(false);
    // Five octaves and a C, as the manual's keyboard (p. 29).
    keyboard.setAvailableRange(layout::lowestKey, layout::highestKey);
    keyboard.setScrollButtonsVisible(false);
    // The keyboard plays through the processor's queue; it shows only its
    // own keys, not a host's (docs/gui/editor.md, recommendation 6).
    keyState.addListener(this);
    bend.onMove = [this](float position)
    {
        plugin->wheelState().setBend(bendOf(position));
    };
    mod.onMove = [this](float position)
    {
        plugin->wheelState().setMod(modOf(position));
    };
    keysButton.setClickingTogglesState(false);
    keysButton.onClick = [this]
    {
        plugin->showKeyboard(!plugin->keyboardShown());
        layOut(plugin->keyboardShown());
    };
    sizesButton.setButtonText("Size");
    sizesButton.onClick = [this]
    {
        sizeMenu().showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&sizesButton).withDeletionCheck(*this));
    };

    // Every place in the layout's order, so what comes later is drawn over
    // what came before (an on box over its tab's room).
    placed.reserve(l.places.size());
    for (const auto& place : l.places)
    {
        auto* c = componentFor(place);
        if (c == nullptr)
        {
            continue;
        }
        placed.push_back({.component = c, .place = &place});
        if (place.id == layout::voicesId)
        {
            continue; // drawn by the meter's component
        }
        designView.addChildComponent(*c);
        if (auto* live = dynamic_cast<anoesis::gui::Control*>(c))
        {
            // The place's caption, none if it has none (a screen reader
            // reads the table's name, the title, whatever it is).
            live->setCaption(place.caption);
            if (place.compact)
            {
                live->setForm(anoesis::gui::Control::Form::compact);
            }
            live->onTouch = [this](anoesis::gui::Control& touchedControl)
            {
                touched(touchedControl);
            };
            refresher.add(*live);
        }
    }
    refresher.add(meter);
    refresher.add(line);
    line.setLeft(juce::String(plugin->currentProgram() + 1).paddedLeft('0', 3) + "  " +
                 juce::String(plugin->programName(plugin->currentProgram())));

    // Resizable from here, as the Standalone reads it once: JUCE's corner in
    // every format (an AU's only drag), a host's edges where it has them,
    // each through the zoom's constrainer.
    setConstrainer(&zoom.constrainer());
    setResizable(true, true);
    shownView = processorView();
    layOut(plugin->keyboardShown());
    timer.startTimerHz(refreshHz);
}

juce::Component* PluginEditor::componentFor(const layout::Place& place)
{
    const std::string_view id = place.id;
    if (const auto row = rowIndex(id))
    {
        return controls[*row].get();
    }
    if (const auto m = menuOf(id))
    {
        auto& c = *menuControls[*m];
        return &c;
    }
    if (const auto cell = cellOf(id))
    {
        return cellControls[static_cast<std::size_t>(*cell)].get();
    }
    if (id == session::keyboardName)
    {
        return &keysButton;
    }
    if (id == session::scaleName)
    {
        return &sizesButton;
    }
    if (id == layout::meterId || id == layout::voicesId)
    {
        return &meter;
    }
    if (id == layout::keyboardId)
    {
        return &keyboard;
    }
    if (id == layout::bendId)
    {
        return &bend;
    }
    if (id == layout::modWheelId)
    {
        return &mod;
    }
    if (id == layout::displayId)
    {
        return &line;
    }
    return nullptr;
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
    // Part select, the deck's tab and the step page, from any way in.
    const auto v = processorView();
    if (v.part != shownView.part || v.page != shownView.page || v.stepPage != shownView.stepPage)
    {
        show(v);
    }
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

layout::View PluginEditor::processorView() const noexcept
{
    return {
        .part = static_cast<int>(plugin->selectedPart()),
        .page = static_cast<int>(plugin->deckPage()),
        .stepPage = static_cast<int>(plugin->stepPage()),
    };
}

anoesis::gui::Control& PluginEditor::control(std::size_t row) const
{
    return *controls[row];
}

juce::Component* PluginEditor::find(std::string_view id) const
{
    for (const auto& p : placed)
    {
        if (p.place->id == id)
        {
            return p.component;
        }
    }
    return nullptr;
}

void PluginEditor::touched(anoesis::gui::Control& c)
{
    line.watch(c.table(), c.index());
}

void PluginEditor::show(const layout::View& v)
{
    shownView = v;
    for (const auto& p : placed)
    {
        const bool strip = inKeyStrip(p.place->id);
        p.component->setVisible(layout::shows(p.place->need, v) && (!strip || keysShown));
    }
    for (const auto& [box, panel] : framed)
    {
        panel->setVisible(layout::shows(box->need, v));
    }
}

void PluginEditor::layOut(bool keyboardShown)
{
    keysShown = keyboardShown;
    keysButton.setButtonText(keyboardShown ? "Hide keys" : "Show keys");
    keysButton.setToggleState(keyboardShown, juce::dontSendNotification);
    show(shownView);
    const auto& l = layout::editorLayout();
    zoom.setDesignSize({l.size.x, l.size.y - (keyboardShown ? 0 : l.keysHeight)});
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
    g.fillAll(look.colour.background);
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
    const auto& l = layout::editorLayout();
    g.fillAll(look.colour.background);
    g.setColour(look.colour.heading);
    g.setFont(look.headingFont().withHeight(18.0f));
    g.drawText("BRUTALIS", l.wordmark, juce::Justification::centredLeft, false);
    if (keysShown)
    {
        if (const auto* keys = layout::find(l, layout::keyboardId))
        {
            g.setColour(look.colour.panel);
            g.fillRect(keys->bounds.withX(0).withWidth(designView.getWidth()).expanded(0, 2));
        }
    }
}

void PluginEditor::layOutDesign()
{
    const auto& l = layout::editorLayout();
    for (const auto& p : placed)
    {
        if (p.place->id == layout::voicesId)
        {
            continue;
        }
        auto b = p.place->bounds;
        if (p.place->id == layout::meterId)
        {
            // One component shows both readouts.
            if (const auto* voices = layout::find(l, layout::voicesId))
            {
                b = b.getUnion(voices->bounds);
            }
        }
        p.component->setBounds(b);
    }
    for (const auto& [box, panel] : framed)
    {
        panel->setBounds(box->bounds);
    }
    // 36 white keys across the strip.
    keyboard.setKeyWidth(static_cast<float>(keyboard.getWidth()) / 36.0f);
    keyboard.setLowestVisibleKey(layout::lowestKey);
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
