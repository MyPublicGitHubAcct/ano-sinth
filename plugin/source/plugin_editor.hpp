// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "browser.hpp"
#include "editor_layout.hpp"
#include "editor_menus.hpp"
#include "editor_tables.hpp"
#include "plugin_processor.hpp"
#include "settings_page.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brutalis
{

/// Every row of the processor as libs/gui's control table
/// (docs/gui/editor.md#as-built, docs/gui/design.md#as-built): the row's
/// atomic, its default, the table's steps, name and text, the row's parsing,
/// and the processor's drag, so a linked amp envelope knob opens its
/// partner's gesture with its own.
class EditorControls final : public anoesis::gui::ControlTable
{
public:
    explicit EditorControls(PluginProcessor& p);

    [[nodiscard]] std::size_t size() const noexcept override;
    [[nodiscard]] float value(std::size_t i) const noexcept override;
    [[nodiscard]] float defaultValue(std::size_t i) const noexcept override;
    [[nodiscard]] int steps(std::size_t i) const noexcept override;
    [[nodiscard]] juce::String text(std::size_t i, float value) const override;
    [[nodiscard]] juce::String name(std::size_t i) const override;
    [[nodiscard]] std::optional<float> parse(std::size_t i, const juce::String& text) const override;
    void begin(std::size_t i) override;
    void set(std::size_t i, float value) override;
    void end(std::size_t i) override;

private:
    PluginProcessor* processor;
};

/// The meter and the Voices display: the readout the last update() read,
/// through the processor's sequence lock, so never a mix of two blocks.
class ReadoutDisplay final : public anoesis::gui::LiveComponent
{
public:
    ReadoutDisplay(const PluginProcessor& p, const anoesis::gui::Theme& theme);

    [[nodiscard]] const Readout& shown() const noexcept
    {
        return last;
    }
    /// What a screen reader reads under the title "Voices": "3 of 16". The
    /// meter in it is "Output level".
    [[nodiscard]] juce::String spoken() const;
    bool update() override;
    void paint(juce::Graphics& g) override;
    void resized() override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    const PluginProcessor* processor;
    const anoesis::gui::Theme* look;
    anoesis::gui::Meter meter;
    Readout last;
};

/// JUCE's keyboard with its keys drawn from the theme.
class ThemedKeyboard final : public juce::MidiKeyboardComponent
{
public:
    ThemedKeyboard(juce::MidiKeyboardState& state, const anoesis::gui::Theme& theme);

    void drawWhiteNote(int note, juce::Graphics& g, juce::Rectangle<float> area, bool isDown, bool isOver,
                       juce::Colour lineColour, juce::Colour textColour) override;
    void drawBlackNote(int note, juce::Graphics& g, juce::Rectangle<float> area, bool isDown, bool isOver,
                       juce::Colour noteFillColour) override;

private:
    const anoesis::gui::Theme* look;
};

/// The scales Brutalis's editor may take (docs/gui/resizing.md#as-built):
/// 75 % to 200 % for a drag, the size menu's steps of 25 %.
[[nodiscard]] const anoesis::gui::ScaleRange& editorScales();

/// The pitch wheel's position as a bend, 0 to 16383, its centre ½ exactly 8192.
[[nodiscard]] int bendOf(float position) noexcept;
/// The mod wheel's position as CC 1, 0 to 127.
[[nodiscard]] int modOf(float position) noexcept;

/// Brutalis's editor (M1.11 tasks 1 to 5; docs/gui/editor.md#as-built,
/// docs/gui/design.md#as-built, docs/gui/resizing.md#as-built,
/// docs/gui/layout.md#as-built, docs/gui/browser.md#as-built): the layout
/// decided in task 4 (A. Part view,
/// layout::editorLayout()) composed of libs/gui's components: a control per
/// row in Brutalis's theme (a knob for a continuous row, a switch, a stepper,
/// a menu for a choice; a slot's amount a dial alone), the 20 modulation
/// menus, Solo, the link, Part select, the step page and the deck's tabs on
/// the processor's cells, the readouts, the display line, and a keyboard with
/// pitch and mod wheels that MENU hides. In the header, the browser's line
/// (B, the page: the arrows, the rename dot, "137: Name", Browse) and MENU;
/// over the panels, the browser's page or the settings page; on every
/// control, panel and Part select, a menu, and on a locked control its
/// padlock; the editor takes dropped preset and bank files; a bank's file
/// work runs on its worker. Part select shows one part; the
/// deck shows the arpeggiator or an effect; each follows the processor's
/// cells at the tick. Every one is in the design, the editor's one child,
/// laid out once at 100 % and drawn under the zoom: the editor's corner, a
/// host's window and the size menu set the scale, which the session keeps.
/// It registers nothing with the processor and keeps no state the processor
/// needs: everything it shows it reads on its tick, at 30 Hz, and every edit
/// is a processor call.
class PluginEditor final : public juce::AudioProcessorEditor, private juce::MidiKeyboardState::Listener
{
public:
    static constexpr int refreshHz = 30;

    /// `asker`: where file questions go; none, the system's chooser (a test
    /// gives its own). It must outlive the editor.
    explicit PluginEditor(PluginProcessor& p, anoesis::gui::Asker* asker = nullptr);
    PluginEditor(const PluginEditor&) = delete;
    PluginEditor& operator=(const PluginEditor&) = delete;
    PluginEditor(PluginEditor&&) = delete;
    PluginEditor& operator=(PluginEditor&&) = delete;
    ~PluginEditor() override;

    /// One refresh, as the timer calls it: every control, the readouts, the
    /// display line, the view (the part, the deck's page, the step page),
    /// whether the keyboard is shown, and the session's scale.
    anoesis::gui::Refreshed tick();

    [[nodiscard]] const anoesis::gui::Theme& theme() const noexcept
    {
        return look;
    }
    /// The row's control.
    [[nodiscard]] anoesis::gui::Control& control(std::size_t row) const;
    [[nodiscard]] std::size_t controlCount() const noexcept
    {
        return controls.size();
    }
    /// The component placed for a layout's item (a row's ID, a menu's or a
    /// cell's session name, or one of layout's IDs); null for none.
    [[nodiscard]] juce::Component* find(std::string_view id) const;
    /// The view shown: the part, the deck's page, the step page (the
    /// processor's, at the last tick).
    [[nodiscard]] const layout::View& view() const noexcept
    {
        return shownView;
    }
    [[nodiscard]] const anoesis::gui::DisplayLine& displayLine() const noexcept
    {
        return display;
    }
    /// The tooltip's reader (JUCE's getTooltip() isn't const).
    [[nodiscard]] anoesis::gui::DisplayLine& displayLine() noexcept
    {
        return display;
    }
    [[nodiscard]] const ReadoutDisplay& readouts() const noexcept
    {
        return meter;
    }
    /// The keyboard's keys, as the keyboard shows them (message thread).
    [[nodiscard]] juce::MidiKeyboardState& keys() noexcept
    {
        return keyState;
    }
    [[nodiscard]] anoesis::gui::Wheel& bendWheel() noexcept
    {
        return bend;
    }
    [[nodiscard]] anoesis::gui::Wheel& modWheel() noexcept
    {
        return mod;
    }
    /// The keyboard and the wheels as laid out (the session's, at the last
    /// tick).
    [[nodiscard]] bool keyboardVisible() const noexcept
    {
        return keysShown;
    }

    /// The editor's zoom (the session's, at the last tick or resize).
    [[nodiscard]] float scale() const noexcept
    {
        return zoom.scale();
    }
    /// The editor at a scale (kept in editorScales()), as the size menu sets
    /// one; the session follows.
    void setScale(float scale);
    /// The design: every control, at 100 %, under the zoom.
    [[nodiscard]] const juce::Component& design() const noexcept
    {
        return designView;
    }
    /// MENU's Size: the steps, the current one ticked, "Set as Default".
    [[nodiscard]] anoesis::gui::Menu sizeMenu();
    /// MENU (M1.11 task 5), as built at its click.
    [[nodiscard]] anoesis::gui::Menu mainMenu();
    [[nodiscard]] juce::TextButton& menuButton() noexcept
    {
        return menuOpener;
    }
    /// Shows the keyboard and the wheels, or hides them; the session keeps
    /// it.
    void showKeyboard(bool shown);

    // The browser, the menus and the settings page (M1.11 task 5,
    // docs/gui/browser.md#as-built).

    /// Where a menu goes: the popup at a component, asking for at least
    /// `columns` columns. libs/gui's showMenu() unless a test catches it.
    using MenuSink = std::function<void(anoesis::gui::Menu, juce::Component&, int)>;
    void setMenuSink(MenuSink sink);
    [[nodiscard]] Browser& browser() noexcept
    {
        return browsing;
    }
    [[nodiscard]] BrowserLine& browserLine() noexcept
    {
        return line;
    }
    [[nodiscard]] RenameBox& renameBox() noexcept
    {
        return renamer;
    }
    [[nodiscard]] ControlMenus& controlMenus() noexcept
    {
        return menusOf;
    }
    /// The browser's page, open or closed (none); opening it closes the
    /// settings page.
    void openBrowser(bool open);
    [[nodiscard]] BrowserPage* browserPage() const noexcept
    {
        return page != nullptr && page->isVisible() ? page.get() : nullptr;
    }
    /// The settings page, open or closed (none); opening it closes the
    /// browser's page.
    void openSettings(bool open);
    [[nodiscard]] SettingsPage* settingsPage() const noexcept
    {
        return settingsView != nullptr && settingsView->isVisible() ? settingsView.get() : nullptr;
    }
    /// The frame of the panel a lock panel is ("filter.a", "fx.delay": the
    /// deck's, showing its page); none if no frame is.
    [[nodiscard]] anoesis::gui::Panel* panelFor(std::string_view lockPanel) const;
    /// A drag of files over the editor: whether it takes them, and the drop
    /// (the design's own calls).
    [[nodiscard]] bool wantsFiles(const juce::StringArray& files) const;
    void dropFiles(const juce::StringArray& files);
    /// Waits for the worker's file job and applies it (closing does too).
    bool finishFileWork();

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    /// The editor's one child: the design, under the zoom. It draws and lays
    /// out the editor's own.
    // A drop target is a component (JUCE finds it by walking up from the
    // mouse) and a FileDragAndDropTarget: two bases by JUCE's design.
    class Design final : public juce::Component, // NOLINT(misc-multiple-inheritance)
                         public juce::FileDragAndDropTarget
    {
    public:
        explicit Design(PluginEditor& e) : editor(&e) {}

        void paint(juce::Graphics& g) override;
        void resized() override;
        bool isInterestedInFileDrag(const juce::StringArray& files) override;
        void filesDropped(const juce::StringArray& files, int x, int y) override;
        /// A screen reader skips it: only drawn. What is in it is read.
        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    private:
        PluginEditor* editor;
    };

    /// A component at a place of the layout.
    struct Placed
    {
        juce::Component* component = nullptr;
        const layout::Place* place = nullptr;
    };

    void paintDesign(juce::Graphics& g);
    void layOutDesign();
    /// The design fitted to the editor's bounds, and the session told the
    /// scale.
    void fitDesign();
    void handleNoteOn(juce::MidiKeyboardState* source, int channel, int note, float velocity) override;
    void handleNoteOff(juce::MidiKeyboardState* source, int channel, int note, float velocity) override;
    /// Shows or hides the keyboard and the wheels, and sizes the design and
    /// the editor at the session's scale.
    void layOut(bool keyboardShown);
    /// Shows what the view shows, hides the rest.
    void show(const layout::View& v);
    /// The processor's view now.
    [[nodiscard]] layout::View processorView() const noexcept;
    /// The component for a place, made if it is the editor's to own.
    juce::Component* componentFor(const layout::Place& place);
    /// Shows the control on the display line, as a press touches it.
    void touched(anoesis::gui::Control& c);
    /// The menus: each control's, panel's and Part select's, the line's.
    void connectMenus();
    void showMenu(anoesis::gui::Menu m, juce::Component& at, int columns);
    /// The lock marks and the learn rings, from the processor's locks and
    /// the map's armed target.
    void markControls();
    /// The lock panel a frame shows now (the deck's: its page's).
    [[nodiscard]] std::string lockPanelOf(const layout::PanelBox& box) const;
    /// The room over the panels, for a page.
    [[nodiscard]] juce::Rectangle<int> pageArea() const;
    /// Each page hidden, the other left as it is.
    void hideBrowser();
    void hideSettings();

    PluginProcessor* plugin;
    anoesis::gui::ChooserAsker chooser;
    anoesis::gui::Asker* asker;
    anoesis::gui::Theme look; ///< first: every component holds it
    anoesis::gui::ThemeLook lookAndFeel;
    Design designView{*this};
    anoesis::gui::Zoom zoom{designView, editorScales()};
    EditorControls table;
    ModMenus menus;
    EditorCells cells;
    std::vector<std::unique_ptr<anoesis::gui::Control>> controls;     ///< by row
    std::vector<std::unique_ptr<anoesis::gui::Control>> menuControls; ///< by menu
    std::vector<std::unique_ptr<anoesis::gui::Control>> cellControls; ///< by EditorCell
    std::vector<std::unique_ptr<anoesis::gui::Panel>> panels;
    ReadoutDisplay meter;
    anoesis::gui::DisplayLine display;
    juce::MidiKeyboardState keyState;
    ThemedKeyboard keyboard;
    anoesis::gui::Wheel bend;
    anoesis::gui::Wheel mod;
    anoesis::gui::Worker worker;
    Browser browsing{*plugin, *asker, worker};
    ControlMenus menusOf{*plugin};
    BrowserLine line{browsing, look};
    RenameBox renamer{browsing};
    juce::TextButton menuOpener{"MENU"};
    std::unique_ptr<BrowserPage> page;
    std::unique_ptr<SettingsPage> settingsView;
    MenuSink sink;
    /// Shows the components' tooltips (the display line's whole notice): a
    /// plugin's editor must make its own. The design's child, so the zoom
    /// scales it (docs/plugin/platforms-and-window.md#as-built).
    juce::TooltipWindow tips{&designView};
    std::vector<Placed> placed;
    std::vector<std::pair<const layout::PanelBox*, anoesis::gui::Panel*>> framed;
    layout::View shownView;
    bool keysShown = true;
    anoesis::gui::Refresher refresher;
    bool refusing = false; ///< inside a refused press's own note-off
    juce::TimedCallback timer;
};

} // namespace brutalis
