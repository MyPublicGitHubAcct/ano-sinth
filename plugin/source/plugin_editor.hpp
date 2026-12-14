// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "plugin_processor.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

#include <cstddef>
#include <memory>
#include <optional>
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
    bool update() override;
    void paint(juce::Graphics& g) override;
    void resized() override;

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

/// Brutalis's editor (M1.11 tasks 1 to 3; docs/gui/editor.md#as-built,
/// docs/gui/design.md#as-built, docs/gui/resizing.md#as-built): a control per
/// row in Brutalis's theme (a knob for a continuous row, a switch, a stepper,
/// a menu for a choice), the readouts, and a keyboard with pitch and mod
/// wheels that a button hides; a placeholder layout until task 4. Every one
/// is in the design, the editor's one child, laid out once at 100 % and
/// drawn under the zoom: the editor's corner, a host's window and the size
/// menu set the scale, which the session keeps. It registers nothing with the
/// processor and keeps no state the processor needs: everything it shows it
/// reads on its tick, at 30 Hz, and every edit is a processor call.
class PluginEditor final : public juce::AudioProcessorEditor, private juce::MidiKeyboardState::Listener
{
public:
    static constexpr int refreshHz = 30;

    explicit PluginEditor(PluginProcessor& p);
    PluginEditor(const PluginEditor&) = delete;
    PluginEditor& operator=(const PluginEditor&) = delete;
    PluginEditor(PluginEditor&&) = delete;
    PluginEditor& operator=(PluginEditor&&) = delete;
    ~PluginEditor() override;

    /// One refresh, as the timer calls it: every control, the readouts,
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
    /// The button that hides and shows the keyboard and the wheels.
    [[nodiscard]] juce::TextButton& keyboardButton() noexcept
    {
        return keysButton;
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
    /// The size menu: the steps, the current one ticked, "Set as default".
    [[nodiscard]] juce::PopupMenu sizeMenu();
    /// The button that shows it (task 5 moves it into the editor's menu).
    [[nodiscard]] juce::TextButton& sizeButton() noexcept
    {
        return sizesButton;
    }

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    /// The editor's one child: the design, under the zoom. It draws and lays
    /// out the editor's own.
    class Design final : public juce::Component
    {
    public:
        explicit Design(PluginEditor& e) : editor(&e) {}

        void paint(juce::Graphics& g) override;
        void resized() override;

    private:
        PluginEditor* editor;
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

    PluginProcessor* plugin;
    anoesis::gui::Theme look; ///< first: every component holds it
    anoesis::gui::ThemeLook lookAndFeel;
    Design designView{*this};
    anoesis::gui::Zoom zoom{designView, editorScales()};
    EditorControls table;
    std::vector<std::unique_ptr<anoesis::gui::Control>> controls;
    ReadoutDisplay meter;
    juce::MidiKeyboardState keyState;
    ThemedKeyboard keyboard;
    anoesis::gui::Wheel bend;
    anoesis::gui::Wheel mod;
    juce::TextButton keysButton;
    juce::TextButton sizesButton;
    bool keysShown = true;
    anoesis::gui::Refresher refresher;
    bool refusing = false; ///< inside a refused press's own note-off
    juce::TimedCallback timer;
};

} // namespace brutalis
