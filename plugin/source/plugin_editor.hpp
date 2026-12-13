// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "plugin_processor.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

#include <cstddef>
#include <memory>
#include <vector>

namespace brutalis
{

/// Every row of the processor as libs/gui's control table
/// (docs/gui/editor.md#as-built): the row's atomic, its default, the table's
/// steps and text, and the processor's drag, so a linked amp envelope knob
/// opens its partner's gesture with its own.
class EditorControls final : public anoesis::gui::ControlTable
{
public:
    explicit EditorControls(PluginProcessor& p);

    [[nodiscard]] std::size_t size() const noexcept override;
    [[nodiscard]] float value(std::size_t i) const noexcept override;
    [[nodiscard]] float defaultValue(std::size_t i) const noexcept override;
    [[nodiscard]] int steps(std::size_t i) const noexcept override;
    [[nodiscard]] juce::String text(std::size_t i, float value) const override;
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
    explicit ReadoutDisplay(const PluginProcessor& p);

    [[nodiscard]] const Readout& shown() const noexcept
    {
        return last;
    }
    bool update() override;
    void paint(juce::Graphics& g) override;

private:
    const PluginProcessor* processor;
    Readout last;
};

/// Brutalis's editor (M1.11 task 1, docs/gui/editor.md#as-built): a knob per
/// row, the readouts, and a keyboard with pitch and mod wheels; a placeholder
/// layout until tasks 2 and 4. It registers nothing with the processor and
/// keeps no state the processor needs: everything it shows it reads on its
/// tick, at 30 Hz, and every edit is a processor call.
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

    /// One refresh, as the timer calls it: every knob and the readouts.
    anoesis::gui::Refreshed tick();

    /// The row's knob.
    [[nodiscard]] anoesis::gui::Knob& knob(std::size_t row) const;
    [[nodiscard]] std::size_t knobCount() const noexcept
    {
        return knobs.size();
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
    [[nodiscard]] juce::Slider& bendWheel() noexcept
    {
        return bend;
    }
    [[nodiscard]] juce::Slider& modWheel() noexcept
    {
        return mod;
    }

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void handleNoteOn(juce::MidiKeyboardState* source, int channel, int note, float velocity) override;
    void handleNoteOff(juce::MidiKeyboardState* source, int channel, int note, float velocity) override;

    PluginProcessor* plugin;
    EditorControls controls;
    std::vector<std::unique_ptr<anoesis::gui::Knob>> knobs;
    ReadoutDisplay meter;
    juce::MidiKeyboardState keyState;
    juce::MidiKeyboardComponent keyboard;
    juce::Slider bend;
    juce::Slider mod;
    anoesis::gui::Refresher refresher;
    bool refusing = false; ///< inside a refused press's own note-off
    juce::TimedCallback timer;
};

} // namespace brutalis
