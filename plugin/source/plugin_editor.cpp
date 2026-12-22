// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "plugin_editor.hpp"

#include "brutalis_info.hpp"
#include "brutalis_theme.hpp"
#include "locking.hpp"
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
    setTitle("Voices");
    meter.setTitle("Output level");
    addAndMakeVisible(meter);
    setSize(120, 160);
}

juce::String ReadoutDisplay::spoken() const
{
    return juce::String(last.activeVoices) + " of " + juce::String(last.maximumVoices);
}

std::unique_ptr<juce::AccessibilityHandler> ReadoutDisplay::createAccessibilityHandler()
{
    return anoesis::gui::readOnlyTextHandler(*this, [this] { return spoken(); });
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

ThemedKeyboard::ThemedKeyboard(juce::MidiKeyboardState& keys, const anoesis::gui::Theme& theme)
    : juce::MidiKeyboardComponent(keys, juce::KeyboardComponentBase::horizontalKeyboard), look(&theme)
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

PluginEditor::PluginEditor(PluginProcessor& p, anoesis::gui::Asker* a)
    : juce::AudioProcessorEditor(p),
      plugin(&p),
      asker(a != nullptr ? a : &chooser),
      look(brutalisTheme()),
      lookAndFeel(look),
      table(p),
      menus(p),
      cells(p),
      meter(p, look),
      display(look),
      keyboard(keyState, look),
      bend(look, "Pitch", true),
      mod(look, "Mod", false),
      refresher(designView),
      timer([this] { (void)tick(); })
{
    setLookAndFeel(&lookAndFeel);
    setTitle(info::productName);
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
    // A screen reader can't play it: JUCE gives its keys no elements.
    keyboard.setAccessible(false);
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
    // The browser, MENU and the notices (M1.11 task 5).
    sink = [](anoesis::gui::Menu m, juce::Component& at, int columns)
    {
        anoesis::gui::showMenu(std::move(m), at, columns);
    };
    menuOpener.onClick = [this]
    {
        showMenu(mainMenu(), menuOpener, 1);
    };
    browsing.onNotice = [this](const Notice& n)
    {
        display.notify(n.text, n.warning);
    };
    const auto rename = [this]
    {
        const auto& name = line.tile(BrowserLine::Part::name);
        renamer.setBounds(name.getBounds() + line.getPosition());
        renamer.toFront(true);
        renamer.open();
    };
    browsing.onRename = rename;
    line.onRename = rename;
    line.onBrowse = [this]
    {
        openBrowser(browserPage() == nullptr);
    };
    line.onMenu = [this](anoesis::gui::Menu m, juce::Component& at, int columns)
    {
        showMenu(std::move(m), at, columns);
    };
    line.menuFor = [this](BrowserLine::Part part)
    {
        switch (part)
        {
        case BrowserLine::Part::name:
            return menusOf.learnable(midi::Target::program);
        case BrowserLine::Part::previous:
            return menusOf.learnable(midi::Target::programPrevious);
        case BrowserLine::Part::next:
            return menusOf.learnable(midi::Target::programNext);
        case BrowserLine::Part::dot:
        case BrowserLine::Part::browse:
            break;
        }
        return anoesis::gui::Menu{};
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
    refresher.add(display);
    designView.addChildComponent(renamer);
    connectMenus();

    // Resizable from here, as the Standalone reads it once: JUCE's corner in
    // every format (an AU's only drag), a host's edges where it has them,
    // each through the zoom's constrainer.
    setConstrainer(&zoom.constrainer());
    setResizable(true, true);
    if (resizableCorner != nullptr)
    {
        resizableCorner->setAccessible(false); // for the mouse; MENU > Size does the same
    }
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
    if (id == layout::browserLineId)
    {
        return &line;
    }
    if (id == layout::menuId)
    {
        return &menuOpener;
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
        return &display;
    }
    return nullptr;
}

PluginEditor::~PluginEditor()
{
    timer.stopTimer();
    // JUCE leaves a popup open when its target goes, and it wears this
    // editor's look (this binary's popups only, another instance's included).
    (void)juce::PopupMenu::dismissAllActiveMenus();
    // A file job still running lands before the browser goes.
    (void)worker.finish();
    // A key still down is released, so no note sticks when the editor closes.
    keyState.allNotesOff(0);
    keyState.removeListener(this);
    setLookAndFeel(nullptr);
}

anoesis::gui::Refreshed PluginEditor::tick()
{
    // A file job finished: its result on the message thread first.
    (void)worker.poll();
    const auto r = refresher.tick();
    if (const auto learnt = menusOf.poll())
    {
        display.notify(learnt->text, learnt->warning);
    }
    // A bank opened without the editor (a session's, or a new instance's
    // default): told once, if it went wrong.
    if (const auto news = plugin->takeBankNews())
    {
        if (const auto said = bankNewsNotice(*news))
        {
            display.notify(said->text, said->warning);
        }
    }
    (void)line.update();
    if (auto* shownPage = browserPage())
    {
        (void)shownPage->update();
    }
    if (auto* shownSettings = settingsPage())
    {
        (void)shownSettings->update();
    }
    markControls();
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
    display.watch(c.table(), c.index());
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

anoesis::gui::Menu PluginEditor::sizeMenu()
{
    anoesis::gui::Menu m;
    for (const auto step : zoom.range().steps)
    {
        m.push_back(anoesis::gui::ticked(anoesis::gui::scaleText(step), juce::exactlyEqual(zoom.scale(), step),
                                         [this, step] { setScale(step); }));
    }
    m.push_back(anoesis::gui::separator());
    m.push_back(anoesis::gui::action("Set as Default", [this] { (void)plugin->saveScaleAsDefault(); }));
    return m;
}

anoesis::gui::Menu PluginEditor::mainMenu()
{
    auto showKeys = anoesis::gui::ticked("Show Keyboard", keysShown, [this] { showKeyboard(!keysShown); });
    return brutalis::mainMenu(browsing, menusOf, sizeMenu(), std::move(showKeys), [this] { openSettings(true); });
}

void PluginEditor::showKeyboard(bool shown)
{
    plugin->showKeyboard(shown);
    layOut(shown);
}

// ---------------------------------------------------------------------------
// The browser, the menus and the settings page (M1.11 task 5)

void PluginEditor::setMenuSink(MenuSink s)
{
    sink = std::move(s);
}

void PluginEditor::showMenu(anoesis::gui::Menu m, juce::Component& at, int columns)
{
    if (sink && !m.empty())
    {
        sink(std::move(m), at, columns);
    }
}

std::string PluginEditor::lockPanelOf(const layout::PanelBox& box) const
{
    // The panels of the rows and menus it frames that the view shows, the
    // first; an on box drawn over a tab is the tab's, not the frame's.
    const auto known = lockPanels();
    for (const auto& p : placed)
    {
        const auto& place = *p.place;
        if (place.overlay || !box.bounds.contains(place.bounds) || !layout::shows(place.need, shownView))
        {
            continue;
        }
        const auto panel = panelOf(place.id);
        if (std::ranges::find(known, panel) != known.end())
        {
            return panel;
        }
    }
    return {};
}

anoesis::gui::Panel* PluginEditor::panelFor(std::string_view lockPanel) const
{
    for (const auto& [box, panel] : framed)
    {
        for (const auto& p : placed)
        {
            const auto& place = *p.place;
            if (!place.overlay && box->bounds.contains(place.bounds) && panelOf(place.id) == lockPanel)
            {
                return panel;
            }
        }
    }
    return nullptr;
}

void PluginEditor::connectMenus()
{
    for (std::size_t r = 0; r < controls.size(); ++r)
    {
        controls[r]->onMenu = [this, r](anoesis::gui::Control& c)
        {
            showMenu(menusOf.row(r), c, 1);
        };
    }
    for (std::size_t m = 0; m < menuControls.size(); ++m)
    {
        menuControls[m]->onMenu = [this, m](anoesis::gui::Control& c)
        {
            showMenu(menusOf.cell(m), c, 1);
        };
    }
    cellControls[static_cast<std::size_t>(EditorCell::ampLink)]->onMenu = [this](anoesis::gui::Control& c)
    {
        showMenu(menusOf.cell(linkCell), c, 1);
    };
    cellControls[static_cast<std::size_t>(EditorCell::part)]->onMenu = [this](anoesis::gui::Control& c)
    {
        showMenu(menusOf.part(), c, 1);
    };
    for (const auto& [box, panel] : framed)
    {
        panel->onMenu = [this, frame = box, shown = panel]
        {
            const auto name = lockPanelOf(*frame);
            if (!name.empty())
            {
                showMenu(menusOf.panel(name), *shown, 1);
            }
        };
    }
}

void PluginEditor::markControls()
{
    const auto locks = plugin->locks();
    const auto armed = plugin->settingsStore().midiMap().armedTarget();
    for (std::size_t r = 0; r < controls.size(); ++r)
    {
        (void)controls[r]->setLocked(locks.row(r));
        (void)controls[r]->setLearning(std::cmp_equal(armed, r));
    }
    for (std::size_t m = 0; m < menuControls.size(); ++m)
    {
        (void)menuControls[m]->setLocked(locks.cell(m));
    }
    (void)cellControls[static_cast<std::size_t>(EditorCell::ampLink)]->setLocked(locks.cell(linkCell));
}

juce::Rectangle<int> PluginEditor::pageArea() const
{
    const auto& l = layout::editorLayout();
    const int top = l.wordmark.getBottom() + 6;
    const int bottom = l.size.y - (keysShown ? l.keysHeight : 0) - 6;
    return {6, top, l.size.x - 12, bottom - top};
}

void PluginEditor::hideBrowser()
{
    // Hidden, not deleted: Close is the page's own button.
    if (page != nullptr)
    {
        page->setVisible(false);
    }
    line.setBrowsing(false);
}

void PluginEditor::hideSettings()
{
    if (settingsView != nullptr)
    {
        settingsView->setVisible(false);
    }
}

void PluginEditor::openBrowser(bool open)
{
    if (!open)
    {
        hideBrowser();
        return;
    }
    hideSettings();
    if (page == nullptr)
    {
        page = std::make_unique<BrowserPage>(browsing, look);
        page->onClose = [this]
        {
            hideBrowser();
        };
        page->tabMenu = [this]
        {
            return menusOf.learnable(midi::Target::bank);
        };
        page->onMenu = [this](anoesis::gui::Menu m, juce::Component& at, int columns)
        {
            showMenu(std::move(m), at, columns);
        };
        designView.addChildComponent(*page);
    }
    page->setBounds(pageArea());
    page->showSubBank(browsing.read().subBank);
    page->setVisible(true);
    page->toFront(false);
    line.setBrowsing(true);
}

void PluginEditor::openSettings(bool open)
{
    if (!open)
    {
        hideSettings();
        return;
    }
    hideBrowser();
    if (settingsView == nullptr)
    {
        settingsView = std::make_unique<SettingsPage>(*plugin, *asker, look);
        settingsView->onDone = [this]
        {
            hideSettings();
        };
        designView.addChildComponent(*settingsView);
    }
    settingsView->setBounds(pageArea());
    (void)settingsView->update();
    settingsView->setVisible(true);
    settingsView->toFront(false);
}

bool PluginEditor::wantsFiles(const juce::StringArray& files) const
{
    return Browser::wants(files);
}

void PluginEditor::dropFiles(const juce::StringArray& files)
{
    browsing.drop(files);
}

bool PluginEditor::finishFileWork()
{
    return worker.finish();
}

bool PluginEditor::Design::isInterestedInFileDrag(const juce::StringArray& files)
{
    return editor->wantsFiles(files);
}

void PluginEditor::Design::filesDropped(const juce::StringArray& files, int /*x*/, int /*y*/)
{
    editor->dropFiles(files);
}

std::unique_ptr<juce::AccessibilityHandler> PluginEditor::Design::createAccessibilityHandler()
{
    return createIgnoredAccessibilityHandler(*this);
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
    renamer.setBounds(line.tile(BrowserLine::Part::name).getBounds() + line.getPosition());
    if (page != nullptr)
    {
        page->setBounds(pageArea());
    }
    if (settingsView != nullptr)
    {
        settingsView->setBounds(pageArea());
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
