// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.11 task 1, stage 1 (docs/gui/editor.md): an editor on the real
// processor. Every row a placeholder knob, bound through the indexed binding
// of tests/gui/binding_candidates.hpp onto the row's atomic, the table's text
// and the processor's drag (beginDrag(), drag(), endDrag()); the readouts
// (the meter and the Voices display) read through the processor's sequence
// lock; one refresh, called by a test or by a timer or the display's vblank.
// And three ways for an on-screen keyboard's notes and the wheels to reach
// the block, each a front in front of the processor's processBlock(), as the
// processor itself would merge them at the block's start.

#pragma once

#include "../gui/binding_candidates.hpp"

#include "plugin_processor.hpp"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace anoesis::test::editor
{

namespace gb = anoesis::test::gui_binding;

/// Every row of the processor, through the indexed binding.
class ProcessorTable final : public gb::ControlTable
{
public:
    explicit ProcessorTable(brutalis::PluginProcessor& p);

    [[nodiscard]] std::size_t size() const noexcept override;
    [[nodiscard]] float value(std::size_t i) const noexcept override;
    void values(std::span<float> out) const noexcept override;
    [[nodiscard]] float defaultValue(std::size_t i) const noexcept override;
    [[nodiscard]] int steps(std::size_t i) const noexcept override;
    [[nodiscard]] std::string text(std::size_t i, float v) const override;
    void begin(std::size_t i) override;
    void set(std::size_t i, float v) override;
    void end(std::size_t i) override;

private:
    brutalis::PluginProcessor* processor;
    std::size_t rows;
};

/// The meter and the Voices display: what they show is the readout the last
/// refresh read.
class Readouts final : public juce::Component
{
public:
    explicit Readouts(const brutalis::PluginProcessor& p);
    /// Read the readout; repaint if it differs from the one shown.
    bool refresh();
    [[nodiscard]] const brutalis::Readout& shown() const noexcept
    {
        return last;
    }
    void paint(juce::Graphics& g) override;

private:
    const brutalis::PluginProcessor* processor;
    brutalis::Readout last;
};

/// How the editor's refresh is called.
enum class Refresh : std::uint8_t
{
    manual,  ///< only by tick() (the tests)
    timer30, ///< a juce::Timer at 30 Hz
    timer60, ///< at 60 Hz
    vblank,  ///< juce::VBlankAttachment: each frame of the display (needs a window)
};

/// How a tick repaints the knobs that changed.
enum class Repaint : std::uint8_t
{
    each,     ///< each changed knob repaints itself (gb::tick)
    gathered, ///< the editor repaints the union of the changed knobs once (gb::tickGathered)
};

/// The prototype editor: a knob per row in a grid, the readouts beside them.
class PrototypeEditor final : public juce::AudioProcessorEditor
{
public:
    PrototypeEditor(brutalis::PluginProcessor& p, Refresh r, Repaint how = Repaint::each);
    PrototypeEditor(const PrototypeEditor&) = delete;
    PrototypeEditor& operator=(const PrototypeEditor&) = delete;
    PrototypeEditor(PrototypeEditor&&) = delete;
    PrototypeEditor& operator=(PrototypeEditor&&) = delete;
    ~PrototypeEditor() override;

    /// One refresh: every knob and the readouts. Returns what changed.
    std::size_t tick();
    [[nodiscard]] gb::Knob<gb::Indexed>& knob(std::size_t row) const;
    [[nodiscard]] const Readouts& readouts() const noexcept
    {
        return meter;
    }
    [[nodiscard]] std::size_t ticks() const noexcept
    {
        return tickCount;
    }
    /// The message thread's time inside tick(), summed (seconds).
    [[nodiscard]] double tickSeconds() const noexcept
    {
        return tickTime;
    }
    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    ProcessorTable table;
    std::vector<std::unique_ptr<gb::Knob<gb::Indexed>>> knobs;
    std::vector<gb::Knob<gb::Indexed>*> knobPointers;
    Readouts meter;
    Repaint repaintHow;
    std::size_t tickCount = 0;
    double tickTime = 0.0;
    std::unique_ptr<juce::TimedCallback> timer;
    juce::VBlankAttachment vblank;
};

// ---------------------------------------------------------------------------
// The keyboard and the wheels

/// What an on-screen keyboard sends: a key pressed or released, on channel 1.
/// The message thread calls press() and release(); the audio thread calls
/// take() at the start of each block, which adds what has arrived to the
/// block's MIDI at sample 0.
class KeyboardInput
{
public:
    KeyboardInput() = default;
    KeyboardInput(const KeyboardInput&) = delete;
    KeyboardInput& operator=(const KeyboardInput&) = delete;
    KeyboardInput(KeyboardInput&&) = delete;
    KeyboardInput& operator=(KeyboardInput&&) = delete;
    virtual ~KeyboardInput() = default;

    /// Returns whether the press was taken (false: the key isn't shown down).
    virtual bool press(int note, float velocity) = 0;
    virtual void release(int note) = 0;
    /// The message thread's tick: anything held back is tried again.
    virtual void retry() {}
    /// The audio thread, at a block's start; `samples` is the block's length.
    virtual void take(juce::MidiBuffer& midi, int samples) = 0;
};

/// JUCE's MidiKeyboardState: the keyboard component's own model. The audio
/// thread's processNextMidiBuffer() takes the lock press() and release() take.
[[nodiscard]] std::unique_ptr<KeyboardInput> stateKeyboard();
/// JUCE's MidiMessageCollector: timestamped messages, spread over the block
/// by their arrival time; locked the same way.
[[nodiscard]] std::unique_ptr<KeyboardInput> collectorKeyboard(double sampleRate);
/// A lock-free single-producer single-consumer queue of `capacity` messages
/// (juce::AbstractFifo). A press that finds it full is refused; a release
/// that finds it full is kept on the message thread and retried at the next
/// tick, so no key sticks.
[[nodiscard]] std::unique_ptr<KeyboardInput> fifoKeyboard(int capacity);

/// The wheels as a state, not a history: the message thread stores the last
/// value; the audio thread sends one pitch-wheel and one CC 1 message at the
/// block's start when either has changed since the last block.
class WheelState
{
public:
    void setBend(int value14) noexcept; ///< 0–16383, 8192 at rest
    void setMod(int value7) noexcept;   ///< 0–127
    void take(juce::MidiBuffer& midi) noexcept;

private:
    std::atomic<std::uint32_t> bend{8192U};
    std::atomic<std::uint32_t> mod{0U};
    std::atomic<std::uint32_t> changed{0U}; ///< bit 0: the bend, bit 1: the mod wheel
};

/// The processor with a keyboard and the wheels in front: the block's MIDI is
/// the host's with theirs added at sample 0, as the processor would add them
/// itself.
class KeyboardFront
{
public:
    KeyboardFront(brutalis::PluginProcessor& p, KeyboardInput& k, WheelState* w);
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi);
    /// The last block's merged MIDI (what the processor was given).
    [[nodiscard]] const juce::MidiBuffer& lastMidi() const noexcept
    {
        return merged;
    }

private:
    brutalis::PluginProcessor* processor;
    KeyboardInput* keyboard;
    WheelState* wheels;
    juce::MidiBuffer merged;
};

} // namespace anoesis::test::editor
