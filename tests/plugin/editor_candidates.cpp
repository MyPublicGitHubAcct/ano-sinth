// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "editor_candidates.hpp"

#include "parameter_table.hpp"

#include <juce_audio_devices/juce_audio_devices.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <mutex>
#include <utility>

namespace anoesis::test::editor
{

// ---------------------------------------------------------------------------
// ProcessorTable

ProcessorTable::ProcessorTable(brutalis::PluginProcessor& p)
    : processor(&p), rows(brutalis::parameterTable().rows.size())
{
}

std::size_t ProcessorTable::size() const noexcept
{
    return rows;
}

float ProcessorTable::value(std::size_t i) const noexcept
{
    return processor->parameter(i).value();
}

void ProcessorTable::values(std::span<float> out) const noexcept
{
    const std::size_t n = std::min(out.size(), rows);
    for (std::size_t i = 0; i < n; ++i)
    {
        out[i] = processor->parameter(i).value();
    }
}

float ProcessorTable::defaultValue(std::size_t i) const noexcept
{
    return processor->parameter(i).getDefaultValue();
}

int ProcessorTable::steps(std::size_t i) const noexcept
{
    const auto& row = brutalis::parameterTable().rows[i];
    if (row.kind == brutalis::Kind::toggle)
    {
        return 2;
    }
    return row.kind == brutalis::Kind::continuous ? 0 : row.steps;
}

std::string ProcessorTable::text(std::size_t i, float v) const
{
    return processor->parameter(i).getText(v, 64).toStdString();
}

void ProcessorTable::begin(std::size_t i)
{
    processor->beginDrag(i);
}

void ProcessorTable::set(std::size_t i, float v)
{
    processor->drag(i, v);
}

void ProcessorTable::end(std::size_t i)
{
    processor->endDrag(i);
}

// ---------------------------------------------------------------------------
// Readouts

Readouts::Readouts(const brutalis::PluginProcessor& p) : processor(&p), last(p.readout())
{
    setSize(120, 64);
}

bool Readouts::refresh()
{
    const brutalis::Readout r = processor->readout();
    const bool same = std::bit_cast<std::uint32_t>(r.left) == std::bit_cast<std::uint32_t>(last.left) &&
                      std::bit_cast<std::uint32_t>(r.right) == std::bit_cast<std::uint32_t>(last.right) &&
                      r.overLeft == last.overLeft && r.overRight == last.overRight &&
                      r.activeVoices == last.activeVoices && r.maximumVoices == last.maximumVoices;
    if (same)
    {
        return false;
    }
    last = r;
    repaint();
    return true;
}

void Readouts::paint(juce::Graphics& g)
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
// PrototypeEditor

namespace
{

constexpr int columns = 20;
constexpr int knobWidth = 48;
constexpr int knobHeight = 64;

} // namespace

PrototypeEditor::PrototypeEditor(brutalis::PluginProcessor& p, Refresh r, Repaint how)
    : juce::AudioProcessorEditor(p), table(p), meter(p), repaintHow(how)
{
    knobs.reserve(table.size());
    knobPointers.reserve(table.size());
    for (std::size_t row = 0; row < table.size(); ++row)
    {
        knobs.push_back(std::make_unique<gb::Knob<gb::Indexed>>(gb::Indexed{.table = &table, .index = row}));
        knobPointers.push_back(knobs.back().get());
        addAndMakeVisible(*knobs.back());
    }
    addAndMakeVisible(meter);
    const int rowsOfKnobs = static_cast<int>((table.size() + columns - 1) / columns);
    setSize((columns * knobWidth) + 130, rowsOfKnobs * knobHeight);

    switch (r)
    {
    case Refresh::manual:
        break;
    case Refresh::timer30:
    case Refresh::timer60:
        timer = std::make_unique<juce::TimedCallback>([this] { (void)tick(); });
        timer->startTimerHz(r == Refresh::timer30 ? 30 : 60);
        break;
    case Refresh::vblank:
        vblank = juce::VBlankAttachment(this, [this] { (void)tick(); });
        break;
    }
}

PrototypeEditor::~PrototypeEditor()
{
    if (timer != nullptr)
    {
        timer->stopTimer();
    }
    vblank = juce::VBlankAttachment();
}

std::size_t PrototypeEditor::tick()
{
    const auto start = std::chrono::steady_clock::now();
    const std::span<gb::Knob<gb::Indexed>* const> all(knobPointers);
    std::size_t changed =
        repaintHow == Repaint::each ? gb::tick(all, false) : gb::tickGathered(all, false, *this).changed;
    if (meter.refresh())
    {
        ++changed;
    }
    ++tickCount;
    tickTime += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    return changed;
}

gb::Knob<gb::Indexed>& PrototypeEditor::knob(std::size_t row) const
{
    return *knobs[row];
}

void PrototypeEditor::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff101214));
}

void PrototypeEditor::resized()
{
    for (std::size_t i = 0; i < knobs.size(); ++i)
    {
        const int c = static_cast<int>(i % columns);
        const int r = static_cast<int>(i / columns);
        knobs[i]->setBounds(c * knobWidth, r * knobHeight, knobWidth, knobHeight);
    }
    meter.setBounds((columns * knobWidth) + 5, 0, 120, knobHeight);
}

// ---------------------------------------------------------------------------
// The keyboards

namespace
{

class StateKeyboard final : public KeyboardInput
{
public:
    bool press(int note, float velocity) override
    {
        state.noteOn(1, note, velocity);
        return true;
    }
    void release(int note) override
    {
        state.noteOff(1, note, 0.0f);
    }
    void take(juce::MidiBuffer& midi, int samples) override
    {
        // Adds the keys' messages to the block's MIDI, spread over the block
        // by their arrival times (true: "inject indirect events"). It also
        // reads the block's own MIDI, so the keys a host plays show down.
        state.processNextMidiBuffer(midi, 0, samples, true);
    }

private:
    juce::MidiKeyboardState state;
};

class CollectorKeyboard final : public KeyboardInput
{
public:
    explicit CollectorKeyboard(double sampleRate)
    {
        collector.reset(sampleRate);
    }
    bool press(int note, float velocity) override
    {
        auto m = juce::MidiMessage::noteOn(1, note, velocity);
        m.setTimeStamp(juce::Time::getMillisecondCounterHiRes() * 0.001);
        collector.addMessageToQueue(m);
        return true;
    }
    void release(int note) override
    {
        auto m = juce::MidiMessage::noteOff(1, note);
        m.setTimeStamp(juce::Time::getMillisecondCounterHiRes() * 0.001);
        collector.addMessageToQueue(m);
    }
    void take(juce::MidiBuffer& midi, int samples) override
    {
        juce::MidiBuffer fromKeys;
        collector.removeNextBlockOfMessages(fromKeys, samples);
        midi.addEvents(fromKeys, 0, samples, 0);
    }

private:
    juce::MidiMessageCollector collector;
};

/// Three bytes of a channel message.
struct Short
{
    std::uint8_t status = 0;
    std::uint8_t data1 = 0;
    std::uint8_t data2 = 0;
};

class FifoKeyboard final : public KeyboardInput
{
public:
    explicit FifoKeyboard(int capacity) : fifo(capacity), slots(static_cast<std::size_t>(capacity))
    {
        held.reserve(128);
    }
    bool press(int note, float velocity) override
    {
        const auto v = static_cast<std::uint8_t>(std::clamp(juce::roundToInt(velocity * 127.0f), 1, 127));
        return push({.status = 0x90, .data1 = static_cast<std::uint8_t>(note), .data2 = v});
    }
    void release(int note) override
    {
        const Short off{.status = 0x80, .data1 = static_cast<std::uint8_t>(note), .data2 = 0};
        if (!push(off))
        {
            held.push_back(off);
        }
    }
    void retry() override
    {
        std::erase_if(held, [this](const Short& m) { return push(m); });
    }
    void take(juce::MidiBuffer& midi, int /*samples*/) override
    {
        const auto scope = fifo.read(fifo.getNumReady());
        const auto add = [&](int start, int count)
        {
            for (int i = start; i < start + count; ++i)
            {
                const Short& m = slots[static_cast<std::size_t>(i)];
                const std::array<std::uint8_t, 3> bytes{m.status, m.data1, m.data2};
                midi.addEvent(bytes.data(), 3, 0);
            }
        };
        add(scope.startIndex1, scope.blockSize1);
        add(scope.startIndex2, scope.blockSize2);
    }
    [[nodiscard]] std::size_t heldBack() const noexcept
    {
        return held.size();
    }

private:
    bool push(const Short& m)
    {
        const auto scope = fifo.write(1);
        if (scope.blockSize1 == 0)
        {
            return false;
        }
        slots[static_cast<std::size_t>(scope.startIndex1)] = m;
        return true;
    }

    juce::AbstractFifo fifo;
    std::vector<Short> slots;
    std::vector<Short> held; ///< releases waiting for room; the message thread's
};

} // namespace

std::unique_ptr<KeyboardInput> stateKeyboard()
{
    return std::make_unique<StateKeyboard>();
}

std::unique_ptr<KeyboardInput> collectorKeyboard(double sampleRate)
{
    return std::make_unique<CollectorKeyboard>(sampleRate);
}

std::unique_ptr<KeyboardInput> fifoKeyboard(int capacity)
{
    return std::make_unique<FifoKeyboard>(capacity);
}

// ---------------------------------------------------------------------------
// WheelState

void WheelState::setBend(int value14) noexcept
{
    bend.store(static_cast<std::uint32_t>(std::clamp(value14, 0, 16383)), std::memory_order_relaxed);
    changed.fetch_or(1U, std::memory_order_release);
}

void WheelState::setMod(int value7) noexcept
{
    mod.store(static_cast<std::uint32_t>(std::clamp(value7, 0, 127)), std::memory_order_relaxed);
    changed.fetch_or(2U, std::memory_order_release);
}

void WheelState::take(juce::MidiBuffer& midi) noexcept
{
    const std::uint32_t c = changed.exchange(0U, std::memory_order_acquire);
    if ((c & 1U) != 0U)
    {
        midi.addEvent(juce::MidiMessage::pitchWheel(1, static_cast<int>(bend.load(std::memory_order_relaxed))), 0);
    }
    if ((c & 2U) != 0U)
    {
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 1, static_cast<int>(mod.load(std::memory_order_relaxed))),
                      0);
    }
}

// ---------------------------------------------------------------------------
// KeyboardFront

KeyboardFront::KeyboardFront(brutalis::PluginProcessor& p, KeyboardInput& k, WheelState* w)
    : processor(&p), keyboard(&k), wheels(w)
{
    merged.ensureSize(8192);
}

void KeyboardFront::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    merged.clear();
    keyboard->take(merged, buffer.getNumSamples());
    if (wheels != nullptr)
    {
        wheels->take(merged);
    }
    merged.addEvents(midi, 0, buffer.getNumSamples(), 0);
    processor->processBlock(buffer, merged);
}

} // namespace anoesis::test::editor
