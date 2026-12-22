// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "plugin_processor.hpp"

#include <anoesis_gui/anoesis_gui.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

/// The browser (M1.11 task 5, docs/gui/browser.md#as-built): B. the page, as
/// the project owner chose. The header's line (the arrows, the rename dot,
/// "137: Name" and the edited mark, Browse) and the page Browse opens over the
/// panels; the preset and bank menus; the rename box; drops; and the notices
/// a file action leaves on the display line. Every action is a processor
/// call; a bank's file work and a load of several preset files run on the
/// editor's worker.
namespace brutalis
{

/// A line for the display line: what happened, and a warning when something
/// wasn't loaded or written as asked.
struct Notice
{
    juce::String text;
    bool warning = false;
};

/// "137: Name", as the LCD shows a program (slot 0-based).
[[nodiscard]] juce::String programTitle(std::size_t slot, const std::string& name);
/// A refusal's reason in words ("missing": "not found").
[[nodiscard]] juce::String reasonText(const std::string& error);
/// Slot numbers as the LCD shows them, 1-based: "73", "73 and 90",
/// "73, 90 and 101", "73, 90, 101 and 4 more".
[[nodiscard]] juce::String slotList(std::span<const std::size_t> slots);
/// One preset file loaded into a slot (0-based).
[[nodiscard]] Notice presetNotice(const anoesis::interop::PresetLoad& load, const juce::String& file, std::size_t slot);
/// Preset files into consecutive slots from `first` (0-based); `names` the
/// files', in the order loaded.
[[nodiscard]] Notice filesNotice(const anoesis::interop::FilesLoad& load, std::size_t first,
                                 std::span<const juce::String> names);
/// A bank file loaded, or refused (nothing changed).
[[nodiscard]] Notice bankNotice(const PluginProcessor::BankReport& report, const juce::String& bank);
/// What a bank opened without the editor asking says, if anything: a file
/// that couldn't be read, or one read with damage.
[[nodiscard]] std::optional<Notice> bankNewsNotice(const PluginProcessor::BankNews& news);
/// A bank or preset written, or not.
[[nodiscard]] Notice savedNotice(bool written, const juce::String& file);

/// What the line shows, read at the editor's tick.
struct Shown
{
    std::size_t slot = 0;
    juce::String title; ///< "137: Name"
    bool edited = false;
    std::size_t subBank = 0;
    juce::String bank; ///< the bank file's name, "Factory", or "Init"
};

/// The browser's state and actions over the processor; the views lay it out.
/// The asker and the worker must outlive it.
class Browser
{
public:
    Browser(PluginProcessor& p, anoesis::gui::Asker& asker, anoesis::gui::Worker& jobs);

    [[nodiscard]] Shown read() const;
    /// The popup of 128: a sub-bank's programs, "137: Name", the current one
    /// ticked, each preset's category at its right.
    [[nodiscard]] anoesis::gui::Menu programs(std::size_t subBank) const;
    /// Load..., Save As..., Copy, Paste, Insert, Delete, Rename..., Init,
    /// Randomize, Reset (enabled only when edited).
    [[nodiscard]] anoesis::gui::Menu presetMenu();
    /// Load..., Save As..., the bank folder's files in natural order (the
    /// loaded one ticked), Factory on its own, Set as Default, Export
    /// Presets..., Import Presets....
    [[nodiscard]] anoesis::gui::Menu bankMenu();
    /// A sub-bank's slots' metadata, for the page.
    [[nodiscard]] std::vector<anoesis::interop::PresetMetadata> metas(std::size_t first, std::size_t count) const;

    bool select(std::size_t slot);
    void next();
    void previous();
    /// Rename...: the editor opens its rename box.
    std::function<void()> onRename;
    /// The rename box's Enter.
    bool rename(const juce::String& name);
    /// The rename box's text when it opens.
    [[nodiscard]] juce::String currentName() const;

    /// Whether a drag of these files is one the browser takes: any preset or
    /// bank file, the extension in any case.
    [[nodiscard]] static bool wants(const juce::StringArray& files);
    /// A drop: the first bank file if there is one (the presets dropped with
    /// it not loaded, said so); else the preset files, in natural order of
    /// their names, into consecutive slots from the current one.
    void drop(const juce::StringArray& files);

    /// The bank loaded from a file, its read on the worker.
    void loadBank(const juce::File& file);
    /// Preset files into consecutive slots from the current one, read on
    /// the worker.
    void loadPresets(const juce::Array<juce::File>& files);

    /// Each notice as it is set (the editor puts it on the display line).
    std::function<void(const Notice&)> onNotice;
    /// The last notice, until the next.
    [[nodiscard]] const std::optional<Notice>& notice() const noexcept
    {
        return last;
    }

private:
    void say(const Notice& n);
    /// Runs a file job on the worker; says so if one is running.
    void work(const juce::String& doing, anoesis::gui::Worker::Job job);
    void saveBank(const juce::File& file);
    void exportPresets(const juce::File& folder);

    PluginProcessor* processor;
    anoesis::gui::Asker* ask;
    anoesis::gui::Worker* worker;
    std::optional<Notice> last;
};

/// The header's line (B): the arrows, the rename dot, "137: Name" with
/// "edited" at its right, and Browse, each a libs/gui Tile (a screen reader's
/// button). A click on the name opens its sub-bank's popup of 128 in four
/// columns; a right-click on the name or an arrow offers MIDI learn.
class BrowserLine final : public juce::Component
{
public:
    enum class Part : std::uint8_t
    {
        previous,
        next,
        dot,
        name,
        browse,
    };

    BrowserLine(Browser& b, const anoesis::gui::Theme& theme);

    /// Reads the browser; true if what it shows changed (repainted).
    bool update();
    [[nodiscard]] const Shown& shown() const noexcept
    {
        return showing;
    }
    [[nodiscard]] anoesis::gui::Tile& tile(Part p) const;
    /// Browse lit while the page is open.
    void setBrowsing(bool open);

    /// A menu to show at a part (the popup of 128 asking four columns, a
    /// learn menu): the menu, the part, the columns.
    std::function<void(anoesis::gui::Menu, juce::Component&, int)> onMenu;
    /// The learn menu of a part (the name, an arrow); empty for none.
    std::function<anoesis::gui::Menu(Part)> menuFor;
    std::function<void()> onBrowse;
    std::function<void()> onRename;

    void resized() override;
    /// A screen reader skips the line itself and reads its parts.
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    void paintPart(juce::Graphics& g, Part p, juce::Rectangle<float> area) const;

    Browser* browser;
    const anoesis::gui::Theme* look;
    Shown showing;
    bool browsing = false;
    std::vector<std::unique_ptr<anoesis::gui::Tile>> tiles; ///< by Part
};

/// The rename box over the name: a JUCE Label edited in place, Enter
/// applying, Esc and a click elsewhere cancelling (the manual's p. 12;
/// JUCE's default applies the text when focus leaves). Shown only while
/// editing.
class RenameBox final : public juce::Label
{
public:
    explicit RenameBox(Browser& b);
    /// Shows the box with the current name, its text selected.
    void open();
    /// Enter and Esc as the box's TextEditor delivers them (it posts them to
    /// the message loop, which a console test runs no part of).
    void enter();
    void escape();
    /// A click elsewhere while it is open, as JUCE's modal state reports it.
    void clickElsewhere();

protected:
    void editorAboutToBeHidden(juce::TextEditor* box) override;

private:
    Browser* browser;
};

/// The page Browse opens over the panels: four sub-bank tabs, the sub-bank's
/// 128 in four columns of 32 (number, name, category, author; the current one
/// lit), and the preset actions as buttons. A click on a row loads it and
/// leaves the page open; Close closes it. A right-click on a tab offers MIDI
/// learn of bank select. Each tab and row is a libs/gui Tile.
class BrowserPage final : public juce::Component
{
public:
    BrowserPage(Browser& b, const anoesis::gui::Theme& theme);

    void showSubBank(std::size_t subBank);
    [[nodiscard]] std::size_t subBankShown() const noexcept
    {
        return sub;
    }
    /// Reads the shown sub-bank and the current slot; true if either changed.
    bool update();

    [[nodiscard]] anoesis::gui::Tile& row(std::size_t slotInSubBank) const;
    [[nodiscard]] anoesis::gui::Tile& tab(std::size_t subBank) const;
    [[nodiscard]] juce::TextButton* button(const juce::String& text) const;
    /// The buttons' texts, in order.
    [[nodiscard]] static std::span<const std::string_view> buttonTexts();

    std::function<void()> onClose;
    /// A tab's right-click menu (learn of bank select).
    std::function<anoesis::gui::Menu()> tabMenu;
    std::function<void(anoesis::gui::Menu, juce::Component&, int)> onMenu;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void paintRow(juce::Graphics& g, std::size_t i, juce::Rectangle<float> area) const;

    Browser* browser;
    const anoesis::gui::Theme* look;
    std::size_t sub = 0;
    std::size_t current = 0;
    std::vector<anoesis::interop::PresetMetadata> metas; ///< the shown sub-bank's
    std::vector<std::unique_ptr<anoesis::gui::Tile>> tabs;
    std::vector<std::unique_ptr<anoesis::gui::Tile>> rows;
    std::vector<std::unique_ptr<juce::TextButton>> buttons;
};

} // namespace brutalis
