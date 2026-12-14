// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

// The browser, the menus and the settings page, M1.11 task 5, stage 1
// (docs/gui/browser.md): every menu the editor would show, as data built from
// the real processor, so its entries can be read and each one chosen; the
// browser's state and actions; what a load reports, as text; the control,
// panel and part menus with locking and MIDI learn; two settings candidates
// (a page, or menus only); two browser candidates (a line in the header, or a
// page of the 128); three lock marks and the learn ring; and the views drawn
// over task 4's editor so they can be rendered.
//
// Everything a menu entry does is a processor call that already exists,
// except the calls stage 2 must add (each marked "stage 2" below), which the
// prototype emulates from the calls it has.

#include "midi_control.hpp"
#include "plugin_editor.hpp"
#include "plugin_processor.hpp"
#include "preset_actions.hpp"

#include <anoesis_gui/anoesis_gui.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace brutalis::browser_candidates
{

// ---------------------------------------------------------------------------
// Menus as data

/// One entry of a menu as the editor would show it. Choosing it runs `act`:
/// one processor call, or a question to the user (a file chooser) first.
struct Entry
{
    juce::String text;
    juce::String right; ///< drawn at the entry's right: a category, a CC
    bool enabled = true;
    bool ticked = false;
    bool separator = false;
    bool heading = false; ///< a section header (JUCE's addSectionHeader())
    std::function<void()> act;
    /// A submenu, if any. Shared, so that copying an entry doesn't copy
    /// its submenus entry by entry.
    std::shared_ptr<const std::vector<Entry>> sub;

    [[nodiscard]] bool hasSub() const noexcept
    {
        return sub != nullptr && !sub->empty();
    }
    /// The submenu, or an empty one.
    [[nodiscard]] const std::vector<Entry>& submenu() const;
};
using Menu = std::vector<Entry>;

[[nodiscard]] Entry action(const juce::String& text, std::function<void()> act);
[[nodiscard]] Entry ticked(const juce::String& text, bool on, std::function<void()> act);
[[nodiscard]] Entry inactive(const juce::String& text);
[[nodiscard]] Entry separator();
[[nodiscard]] Entry heading(const juce::String& text);
[[nodiscard]] Entry submenu(const juce::String& text, Menu entries);

/// As JUCE shows it: item IDs from 1 in the order the entries come, a
/// submenu's after its own; `right` as the item's shortcut text.
[[nodiscard]] juce::PopupMenu popup(const Menu& m);
/// The entry the texts lead to, one text per level; null if none.
[[nodiscard]] const Entry* find(const Menu& m, const std::vector<juce::String>& path);
/// Chooses it. False if there is none, it is disabled, or it does nothing.
bool choose(const Menu& m, const std::vector<juce::String>& path);
/// One level's texts: "-" for a separator, "# " and the text for a heading,
/// "[x] " before a ticked entry, "( ) " before a disabled one.
[[nodiscard]] std::vector<juce::String> texts(const Menu& m);
/// Every enabled entry that does something, as its path of texts.
[[nodiscard]] std::vector<std::vector<juce::String>> actions(const Menu& m);

// ---------------------------------------------------------------------------
// Questions to the user: the file choosers

/// What the editor asks of the user before a file action, answered later on
/// the message thread. The editor's is JUCE's native chooser, launched
/// asynchronously; the tests answer at once.
class Asker
{
public:
    Asker() = default;
    Asker(const Asker&) = delete;
    Asker& operator=(const Asker&) = delete;
    Asker(Asker&&) = delete;
    Asker& operator=(Asker&&) = delete;
    virtual ~Asker() = default;

    using Files = std::function<void(const juce::Array<juce::File>&)>;
    using OneFile = std::function<void(const juce::File&)>;
    /// Files to open; none if the user cancelled.
    virtual void openFiles(const juce::String& title, const juce::String& patterns, bool several, Files done) = 0;
    /// A file to write; a default File if cancelled.
    virtual void saveFile(const juce::String& title, const juce::String& patterns, const juce::File& suggested,
                          OneFile done) = 0;
    /// A folder; a default File if cancelled.
    virtual void chooseFolder(const juce::String& title, const juce::File& start, OneFile done) = 0;
};

/// The tests' answers, given at once, with what was asked.
class ScriptedAsker final : public Asker
{
public:
    juce::Array<juce::File> files; ///< openFiles()'s answer
    juce::File file;               ///< saveFile()'s and chooseFolder()'s
    juce::StringArray asked;       ///< the titles, in order
    juce::StringArray patterns;    ///< the patterns, in order

    void openFiles(const juce::String& title, const juce::String& pattern, bool several, Files done) override;
    void saveFile(const juce::String& title, const juce::String& pattern, const juce::File& suggested,
                  OneFile done) override;
    void chooseFolder(const juce::String& title, const juce::File& start, OneFile done) override;
};

/// JUCE's native chooser, launched asynchronously and kept until it answers.
/// Never run headless: the console runner has no window to put it on.
class ChooserAsker final : public Asker
{
public:
    void openFiles(const juce::String& title, const juce::String& pattern, bool several, Files done) override;
    void saveFile(const juce::String& title, const juce::String& pattern, const juce::File& suggested,
                  OneFile done) override;
    void chooseFolder(const juce::String& title, const juce::File& start, OneFile done) override;

private:
    std::unique_ptr<juce::FileChooser> chooser;
};

// ---------------------------------------------------------------------------
// What a load reports

/// A line for the display line's left half: what happened, and a warning
/// when something wasn't loaded as it was saved.
struct Notice
{
    juce::String text;
    bool warning = false;
};

/// One preset file loaded into the current slot.
[[nodiscard]] Notice presetNotice(const anoesis::interop::PresetLoad& load, const juce::String& file, std::size_t slot);
/// Preset files into consecutive slots from `first` (0-based).
[[nodiscard]] Notice filesNotice(const anoesis::interop::FilesLoad& load, std::size_t first, std::size_t files);
/// A bank file loaded, or refused (nothing changed).
[[nodiscard]] Notice bankNotice(const PluginProcessor::BankReport& report, const juce::String& bank);
/// A bank or preset written, or not.
[[nodiscard]] Notice savedNotice(bool written, const juce::String& file);
/// A refusal's reason in words ("missing": "not found").
[[nodiscard]] juce::String reasonText(const std::string& error);
/// Slot numbers as the LCD shows them, 1-based: "73", "73 and 90",
/// "73, 90 and 101", "73, 90, 101 and 4 more".
[[nodiscard]] juce::String slotList(std::span<const std::size_t> slots);

// ---------------------------------------------------------------------------
// The browser

/// "137: Name", as the manual's LCD shows a program.
[[nodiscard]] juce::String programTitle(std::size_t slot, const std::string& name);

/// What the browser shows, read at the editor's tick.
struct Shown
{
    std::size_t slot = 0;
    juce::String title; ///< "137: Name"
    bool edited = false;
    std::size_t subBank = 0;
    juce::String bank; ///< the bank file's name, "Factory", or "Init"
};

/// The browser's state and actions over the processor, shared by both
/// candidates; the views below only lay it out.
class Browser
{
public:
    Browser(PluginProcessor& p, Asker& asker);

    [[nodiscard]] Shown read() const;
    /// The popup of 128: a sub-bank's programs, "137: Name", the current one
    /// ticked, each preset's category at its right.
    [[nodiscard]] Menu programs(std::size_t subBank) const;
    /// The preset actions: Load…, Save As…, Copy, Paste, Insert, Delete,
    /// Rename…, Init, Randomize, Reset.
    [[nodiscard]] Menu presetMenu();
    /// The Bank menu: Load…, Save As…, the bank folder's files in natural
    /// order (the loaded one ticked), Factory on its own, Set as Default,
    /// Export Presets…, Import Presets…
    [[nodiscard]] Menu bankMenu();

    /// A slot chosen in the popup or the page.
    bool select(std::size_t slot);
    void next();
    void previous();
    /// Rename…: the editor opens its rename box.
    std::function<void()> onRename;
    /// The rename box's Enter.
    bool rename(const juce::String& name);
    /// The rename box's text when it opens: the current name.
    [[nodiscard]] juce::String currentName() const;

    /// Whether a drag of these files is one the browser takes: any preset or
    /// bank file.
    [[nodiscard]] static bool wants(const juce::StringArray& files);
    /// A drop: the first bank file if there is one (the rest ignored, said
    /// so); else the preset files, in natural order of their names, into
    /// consecutive slots from the current one.
    void drop(const juce::StringArray& files);

    /// The last notice, until cleared.
    [[nodiscard]] const std::optional<Notice>& notice() const noexcept
    {
        return last;
    }
    void clearNotice() noexcept
    {
        last.reset();
    }

    // Stage 2's calls, emulated here from those that exist.

    /// The patch playing written as a preset file through a temporary file
    /// (stage 2: PluginProcessor::savePresetFile()).
    bool savePresetFile(const juce::File& file);
    /// Each slot that isn't the init preset written as "NNN Name.brutalis"
    /// into `folder` (stage 2: PluginProcessor::exportPresets(), decided in
    /// M1.10 task 2 and not yet built). Returns the files written.
    std::size_t exportPresets(const juce::File& folder);
    /// A folder's preset files in natural order into consecutive slots from
    /// the current one (loadPresetFiles()).
    void importPresets(const juce::File& folder);
    /// A slot's metadata (stage 2: a call that copies one preset's, not the
    /// whole bank as bank() does).
    [[nodiscard]] anoesis::interop::PresetMetadata meta(std::size_t slot) const;
    /// Consecutive slots' metadata from one copy of the bank.
    [[nodiscard]] std::vector<anoesis::interop::PresetMetadata> metas(std::size_t first, std::size_t count) const;

private:
    void loadBankFile(const juce::File& file);
    void loadFiles(const juce::Array<juce::File>& files);

    PluginProcessor* processor;
    Asker* ask;
    std::optional<Notice> last;
};

// ---------------------------------------------------------------------------
// The control, part and panel menus: locking and MIDI learn

/// Every lock panel's name (the lock layout's "panel.*" groups, less the
/// prefix): osc.a1, filter.a, fx.delay, arp...
[[nodiscard]] std::vector<std::string> lockPanels();
/// The panel a row belongs to, as lockPanels() names it.
[[nodiscard]] std::string panelOfRow(std::size_t row);

class ControlMenus
{
public:
    explicit ControlMenus(PluginProcessor& p);

    /// A control's right-click menu: its name as a heading; Lock or Unlock
    /// (inactive "Locked by <panel or part>" when a group holds it); MIDI
    /// Learn, or Cancel Learn while armed; Forget CC n when a CC drives it.
    [[nodiscard]] Menu row(std::size_t row);
    /// A modulation menu's or the link's: Lock or Unlock only (they aren't
    /// learnable, M1.9 task 5).
    [[nodiscard]] Menu cell(std::size_t cell);
    /// Part select's: lock each part, and Copy to Part A or B.
    [[nodiscard]] Menu part();
    /// A panel's ▼: Copy, Paste, Init (the arpeggiator and the effects);
    /// Copy To ▸ its twins; Lock Panel or Unlock Panel.
    [[nodiscard]] Menu panel(const std::string& name);
    /// The program name's, a sub-bank button's, an arrow's: Learn or Forget.
    [[nodiscard]] Menu learnable(midi::Target target);
    /// MENU's Locks: lock each part, Unlock All, Save Locks as Default.
    [[nodiscard]] Menu locksMenu();
    /// MENU's MIDI: the four switches and Reset to Defaults.
    [[nodiscard]] Menu midiMenu();

    /// The editor's tick: a learn armed here that has finished, and what it
    /// took from another target, once. An armed learn cancelled says nothing.
    std::optional<Notice> poll();
    /// The target a learn waits for, or none (any instance's: one map).
    [[nodiscard]] std::int32_t armed() const noexcept;
    /// Esc: the learn cancelled.
    void cancelLearn();

private:
    [[nodiscard]] Menu learnEntries(std::int32_t target);
    void arm(std::int32_t target);
    void setRowLock(std::size_t row, bool on);
    void setCellLock(std::size_t cell, bool on);
    void setGroupLock(const std::string& group, bool on);

    PluginProcessor* processor;
    std::int32_t watched = anoesis::interop::CcMap::none;
    std::array<std::int32_t, anoesis::interop::CcMap::ccCount> before{};
};

/// A learn target's name for a notice: a row's name, or "the program".
[[nodiscard]] juce::String targetText(std::int32_t target);

// ---------------------------------------------------------------------------
// The settings

enum class Setting : std::uint8_t
{
    tuning,
    drift,
    realtime,
    render,
    respondToCcs,
    pickup,
    programChanges,
    bankSelect,
    cutoffInHz,
};
inline constexpr std::size_t settingCount = 9;

/// The settings page's controls as a control table: master tuning (400-480
/// Hz), drift (0-10 cents), the two factors (1-16x), the four MIDI switches
/// and cutoff in Hz, each set through the processor or its store. A factor
/// is applied at its gesture's end, so a drag across the steps rebuilds the
/// engine once.
class SettingsTable final : public anoesis::gui::ControlTable
{
public:
    explicit SettingsTable(PluginProcessor& p) : processor(&p) {}

    [[nodiscard]] std::size_t size() const noexcept override
    {
        return settingCount;
    }
    [[nodiscard]] float value(std::size_t i) const noexcept override;
    [[nodiscard]] float defaultValue(std::size_t i) const noexcept override;
    [[nodiscard]] int steps(std::size_t i) const noexcept override;
    [[nodiscard]] juce::String text(std::size_t i, float value) const override;
    [[nodiscard]] juce::String name(std::size_t i) const override;
    [[nodiscard]] std::optional<float> parse(std::size_t i, const juce::String& text) const override;
    void begin(std::size_t i) override;
    void set(std::size_t i, float value) override;
    void end(std::size_t i) override;

    /// Engine rebuilds the table asked for (a factor changed).
    [[nodiscard]] std::size_t applied() const noexcept
    {
        return factorChanges;
    }

private:
    void apply(std::size_t i, float value);

    PluginProcessor* processor;
    std::optional<float> pending; ///< a factor's value during its drag
    std::size_t factorChanges = 0;
};

/// Candidate B: the settings in MENU ▸ Settings, as menus of values (the
/// tuning and drift as lists), the switches ticked.
[[nodiscard]] Menu settingsMenu(PluginProcessor& p, Asker& asker);

/// The files settings both candidates show: the content folder (Choose…,
/// Show, Default), the default bank (Set the Current Bank, Factory).
[[nodiscard]] Menu filesMenu(const PluginProcessor& p, Asker& asker);

enum class SettingsForm : std::uint8_t
{
    page,  ///< A: MENU ▸ Settings… opens a page over the panels
    menus, ///< B: MENU ▸ Settings ▸ …
};

/// MENU: Preset ▸, Bank ▸, Locks ▸, MIDI ▸, Size ▸, Show Keyboard, and
/// Settings… (A) or Settings ▸ (B).
[[nodiscard]] Menu mainMenu(Browser& browser, ControlMenus& controls, PluginProcessor& p, Asker& asker,
                            SettingsForm form, const std::function<void()>& openSettings);

// ---------------------------------------------------------------------------
// The views

/// What a candidate's view does with a menu it opens: the tests and the
/// renders take it; the editor would show popup(menu).
using MenuSink = std::function<void(Menu, juce::Rectangle<int>)>;

enum class BrowserForm : std::uint8_t
{
    line, ///< A: the header's line (Sylenth1's LCD top): the popup of 128
    page, ///< B: the header's line and a Browse button opening a page of the 128
};

/// The header's browser: the arrows, the rename dot, "137: Name" and the
/// edited mark, the four sub-bank buttons (A) or Browse (B), the display
/// line's notice, and MENU. A click acts on the Browser or opens a menu.
class BrowserStrip final : public juce::Component
{
public:
    enum class Part : std::uint8_t
    {
        previous,
        next,
        dot,
        name,
        subBank1,
        subBank2,
        subBank3,
        subBank4,
        browse,
        notice,
        menu,
    };

    BrowserStrip(Browser& b, const anoesis::gui::Theme& theme, BrowserForm form);

    /// Reads the browser; true if what it shows changed.
    bool update();
    [[nodiscard]] juce::Rectangle<int> area(Part p) const;
    [[nodiscard]] bool has(Part p) const;

    MenuSink onMenu;                   ///< a click on the name, a sub-bank, MENU; a right-click
    std::function<void()> onBrowse;    ///< B's Browse
    std::function<void()> onRename;    ///< the dot
    std::function<Menu(Part)> menuFor; ///< the right-click menu of a part (learn), from the editor
    std::function<Menu()> mainMenuFor; ///< MENU's

    void paint(juce::Graphics& g) override;
    void resized() override;
    /// A right-click (or Ctrl-click on macOS) is read on the press, as
    /// libs/gui's controls read it.
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

private:
    [[nodiscard]] std::optional<Part> hit(juce::Point<int> at) const;
    bool menuPress = false;

    Browser* browser;
    const anoesis::gui::Theme* look;
    BrowserForm shape;
    Shown shown;
    std::vector<std::pair<Part, juce::Rectangle<int>>> parts;
};

/// The rename box over the name: a JUCE Label edited in place, Enter
/// applying, Esc and a click elsewhere cancelling (the manual's p. 12).
/// `discardOnFocusLoss` false is JUCE's default, which applies the text
/// instead (measured).
class RenameBox final : public juce::Label
{
public:
    RenameBox(Browser& b, bool discardOnFocusLoss);
    /// Shows the box with the current name, its text selected.
    void open();
    /// Enter and Esc as the box's TextEditor delivers them (it posts them to
    /// the message loop, which a console test runs no part of).
    void enter()
    {
        if (auto* e = getCurrentTextEditor())
        {
            textEditorReturnKeyPressed(*e);
        }
    }
    void escape()
    {
        if (auto* e = getCurrentTextEditor())
        {
            textEditorEscapeKeyPressed(*e);
        }
    }
    /// A click elsewhere while it is open, as JUCE's modal state reports it.
    void clickElsewhere()
    {
        inputAttemptWhenModal();
    }

private:
    Browser* browser;
};

/// Candidate B's page: the sub-bank tabs, the sub-bank's 128 in four columns
/// (number, name, category, author), and the preset actions as buttons.
class BrowserPage final : public juce::Component
{
public:
    BrowserPage(Browser& b, const anoesis::gui::Theme& theme);

    void showSubBank(std::size_t subBank);
    [[nodiscard]] std::size_t subBankShown() const noexcept
    {
        return sub;
    }
    /// The cell of a slot of the shown sub-bank; the tab of a sub-bank; an
    /// action's button by its text.
    [[nodiscard]] juce::Rectangle<int> cellArea(std::size_t slotInSubBank) const;
    [[nodiscard]] juce::Rectangle<int> tabArea(std::size_t subBank) const;
    [[nodiscard]] juce::Rectangle<int> buttonArea(const juce::String& text) const;
    /// The page's buttons as a menu of one level (for the clicks table).
    [[nodiscard]] Menu buttons() const;

    void paint(juce::Graphics& g) override;
    void mouseUp(const juce::MouseEvent& e) override;

private:
    Browser* browser;
    const anoesis::gui::Theme* look;
    std::size_t sub = 0;
    std::vector<anoesis::interop::PresetMetadata> metas; ///< the shown sub-bank's, read when shown
};

/// Candidate A's settings page: the instance's settings (tuning, drift, the
/// two factors, Save as Default), MIDI's (the four switches, Reset Learned
/// CCs), the files' (the content folder, the default bank) and the display's
/// (cutoff in Hz), each a libs/gui control or a button; Done closes it.
class SettingsPage final : public juce::Component
{
public:
    SettingsPage(PluginProcessor& p, Asker& asker, const anoesis::gui::Theme& theme);

    [[nodiscard]] anoesis::gui::Control& control(Setting s) const;
    [[nodiscard]] juce::TextButton* button(const juce::String& text) const;
    [[nodiscard]] SettingsTable& table() noexcept
    {
        return settings;
    }
    /// Reads every control; true if one changed.
    bool update();

    std::function<void()> onDone;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    PluginProcessor* processor;
    Asker* ask;
    const anoesis::gui::Theme* look;
    SettingsTable settings;
    std::vector<std::unique_ptr<anoesis::gui::Control>> controls;
    std::vector<std::unique_ptr<juce::TextButton>> buttons;
};

/// The lock marks drawn over a locked control.
enum class LockMark : std::uint8_t
{
    padlock, ///< a small padlock at the control's top right
    tint,    ///< the control's area tinted and edged in the heading colour
    bar,     ///< a bar along the control's left edge
};
inline constexpr std::array lockMarks{LockMark::padlock, LockMark::tint, LockMark::bar};
[[nodiscard]] std::string_view markName(LockMark m);
/// The mark over a control's bounds (in the coordinates of `g`).
void paintLockMark(juce::Graphics& g, juce::Rectangle<float> control, LockMark mark, const anoesis::gui::Theme& theme);
/// The colour the mark draws in, and what it stands on, for its contrast.
[[nodiscard]] std::pair<juce::Colour, juce::Colour> markColours(LockMark mark, const anoesis::gui::Theme& theme);
/// The ring an armed learn draws around its control.
void paintLearnRing(juce::Graphics& g, juce::Rectangle<float> control, const anoesis::gui::Theme& theme);

// ---------------------------------------------------------------------------
// Where the views sit over task 4's editor (the design at 100 %)

/// The header's room the strip takes: from after Sync to the right edge
/// (the display line, Size and Keys today).
[[nodiscard]] juce::Rectangle<int> stripArea();
/// The page's and the settings page's room: below the header, above the
/// keyboard.
[[nodiscard]] juce::Rectangle<int> pageArea();

/// The popup's layout as JUCE 9.0.5 works it out (PopupMenu's
/// insertColumnBreaks() and workOutManualSize()), for a display of `screen`
/// logical pixels and the editor's zoom `scale`: columns, its size on the
/// screen, and whether it scrolls. `minColumns` is
/// PopupMenu::Options::withMinimumNumColumns().
struct PopupSize
{
    int columns = 1;
    int itemHeight = 0;
    juce::Point<int> size; ///< on the screen, in logical pixels
    bool scrolls = false;
};
[[nodiscard]] PopupSize popupSize(const Menu& m, juce::Point<int> screen, float scale, juce::LookAndFeel& lnf,
                                  int minColumns = 1);

/// A menu drawn as JUCE would draw it at 100 %, in the columns popupSize()
/// finds, with ThemeLook's item drawing: for the owner's images only.
[[nodiscard]] juce::Image drawMenu(const Menu& m, juce::Point<int> screen, juce::LookAndFeel& lnf, int minColumns = 1);

} // namespace brutalis::browser_candidates
