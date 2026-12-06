// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.9 task 1, stage 1 (docs/interop/parameters.md): candidate parameter
// bindings, on a toy table of their own (nothing here knows Brutalis). A
// binding owns a processor's host parameters and tells the audio thread, once
// a block, which rows changed and to what. Axes, the expected recommendation
// first:
//
//   Mechanism  own    our own AudioProcessorParameterWithID subclass: the
//                     normalised value in a std::atomic<float>, the row's
//                     range, steps, text and default from the table.
//              apvts  juce::AudioProcessorValueTreeState over JUCE's
//                     AudioParameterFloat, AudioParameterBool and
//                     AudioParameterChoice, built from the same table.
//   Delivery   dirty  a change sets the row's bit in an atomic bitset; the
//                     audio thread clears each word with one exchange and
//                     reads the marked rows' values.
//              poll   the audio thread compares every row's value with the
//                     one it last sent.
//              queue  a change pushes {row, value} into a bounded lock-free
//                     multi-producer queue the audio thread drains; a full
//                     queue drops the change and counts it.
//
// With apvts, dirty and queue hear changes through an
// AudioProcessorValueTreeState::Listener per row, and poll reads
// getRawParameterValue(). Every candidate delivers the row's value in its own
// range (denormalised and snapped to its steps); the plugin's law (task 2)
// takes it on to library units.

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace anoesis::test::binding
{

enum class Mechanism : std::uint8_t
{
    own,
    apvts,
};

enum class Delivery : std::uint8_t
{
    dirty,
    poll,
    queue,
};

enum class Kind : std::uint8_t
{
    continuous, ///< a float over [minimum, maximum]
    stepped,    ///< `steps` values from minimum to maximum
    toggle,     ///< off (0) or on (1)
    choice,     ///< `steps` entries, 0 to steps - 1
};

/// One row of a toy table.
struct RowSpec
{
    std::string id;
    std::string name;
    Kind kind = Kind::continuous;
    float minimum = 0.0f;
    float maximum = 1.0f;
    float defaultValue = 0.0f; ///< in the row's range
    int steps = 0;             ///< stepped and choice rows
};

/// A toy table of `count` rows mixing the kinds as a synth's does: mostly
/// knobs 0-10, some bipolar, some switches and menus.
[[nodiscard]] std::vector<RowSpec> toyTable(std::size_t count);

struct Settings
{
    Mechanism mechanism = Mechanism::own;
    Delivery delivery = Delivery::dirty;
    std::size_t queueCapacity = 1024; ///< queue: slots (a power of two)
};

/// A change as the audio thread receives it.
struct Change
{
    std::uint32_t row = 0;
    float value = 0.0f; ///< in the row's range
};

/// Exactly the same float (bit for bit): change detection, not arithmetic.
[[nodiscard]] inline bool same(float a, float b) noexcept
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

/// The normalised value's place in the row's range, snapped to its steps.
[[nodiscard]] float denormalise(const RowSpec& row, float normalised) noexcept;
[[nodiscard]] float normalise(const RowSpec& row, float value) noexcept;

/// A bounded lock-free queue, many producers and one consumer (Vyukov's
/// bounded MPMC queue, used with one consumer). Allocates only at construction.
class ChangeQueue
{
public:
    explicit ChangeQueue(std::size_t capacity);
    /// False (and nothing written) when full.
    bool push(Change c) noexcept;
    bool pop(Change& c) noexcept;

private:
    struct Slot
    {
        std::atomic<std::size_t> sequence{0};
        Change change{};
    };
    std::vector<Slot> slots;
    std::size_t mask;
    std::atomic<std::size_t> head{0}; ///< the next push
    std::atomic<std::size_t> tail{0}; ///< the next pop
};

/// An atomic bitset, one bit per row.
class DirtyBits
{
public:
    explicit DirtyBits(std::size_t rows);
    void mark(std::uint32_t row) noexcept;
    /// Calls f(row) for every marked row, clearing the marks.
    template <typename F>
    void drain(const F& f)
    {
        for (std::size_t w = 0; w < words.size(); ++w)
        {
            auto bits = words[w].exchange(0, std::memory_order_acquire);
            while (bits != 0)
            {
                const auto bit = static_cast<std::uint32_t>(std::countr_zero(bits));
                f(static_cast<std::uint32_t>((w * 64) + bit));
                bits &= bits - 1;
            }
        }
    }

private:
    std::vector<std::atomic<std::uint64_t>> words;
};

/// One candidate binding over a processor's parameters.
class BindingCandidate
{
public:
    BindingCandidate(juce::AudioProcessor& processor, std::span<const RowSpec> rows, Settings settings);
    ~BindingCandidate();
    BindingCandidate(const BindingCandidate&) = delete;
    BindingCandidate& operator=(const BindingCandidate&) = delete;
    BindingCandidate(BindingCandidate&&) = delete;
    BindingCandidate& operator=(BindingCandidate&&) = delete;

    /// The host's parameter for a row.
    [[nodiscard]] juce::AudioProcessorParameter& parameter(std::size_t row) const noexcept;
    [[nodiscard]] std::size_t size() const noexcept;

    /// Audio thread: f(Change) for every row changed since the last call.
    template <typename F>
    void drain(const F& f)
    {
        switch (settings.delivery)
        {
        case Delivery::dirty:
            bits->drain([&](std::uint32_t row) { f(Change{.row = row, .value = current(row)}); });
            break;
        case Delivery::poll:
            for (std::uint32_t row = 0; row < sent.size(); ++row)
            {
                const float v = current(row);
                if (!same(v, sent[row]))
                {
                    sent[row] = v;
                    f(Change{.row = row, .value = v});
                }
            }
            break;
        case Delivery::queue:
        {
            Change c;
            while (queue->pop(c))
            {
                f(c);
            }
            break;
        }
        }
    }

    /// Changes a full queue dropped.
    [[nodiscard]] std::size_t dropped() const noexcept
    {
        return droppedCount.load(std::memory_order_relaxed);
    }

    /// Called by the candidate's parameters and listeners on a change.
    void changed(std::uint32_t row, float value) noexcept;

    /// The row's current value, as drain() would deliver it.
    [[nodiscard]] float current(std::uint32_t row) const noexcept;

private:
    struct Listener;
    Settings settings;
    std::vector<RowSpec> table;
    std::vector<juce::AudioProcessorParameter*> parameters;
    std::vector<const std::atomic<float>*> raw; ///< apvts: denormalised values
    std::vector<float> sent;                    ///< poll: the last value sent
    std::unique_ptr<DirtyBits> bits;
    std::unique_ptr<ChangeQueue> queue;
    std::unique_ptr<juce::AudioProcessorValueTreeState> state;
    std::vector<std::unique_ptr<Listener>> listeners;
    std::atomic<std::size_t> droppedCount{0};
};

/// The smallest AudioProcessor a binding can sit in: no audio, no editor.
class ToyProcessor final : public juce::AudioProcessor
{
public:
    ToyProcessor();

    const juce::String getName() const override
    {
        return "toy";
    }
    void prepareToPlay(double /*sampleRate*/, int /*block*/) override {}
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>& /*buffer*/, juce::MidiBuffer& /*midi*/) override {}
    using juce::AudioProcessor::processBlock;
    double getTailLengthSeconds() const override
    {
        return 0.0;
    }
    bool acceptsMidi() const override
    {
        return false;
    }
    bool producesMidi() const override
    {
        return false;
    }
    bool hasEditor() const override
    {
        return false;
    }
    int getNumPrograms() override
    {
        return 1;
    }
    int getCurrentProgram() override
    {
        return 0;
    }
    void setCurrentProgram(int /*index*/) override {}
    const juce::String getProgramName(int /*index*/) override
    {
        return {};
    }
    void changeProgramName(int /*index*/, const juce::String& /*name*/) override {}
    void getStateInformation(juce::MemoryBlock& /*data*/) override {}
    void setStateInformation(const void* /*data*/, int /*size*/) override {}

private:
    juce::AudioProcessorEditor* createEditor() override
    {
        return nullptr;
    }
};

} // namespace anoesis::test::binding
