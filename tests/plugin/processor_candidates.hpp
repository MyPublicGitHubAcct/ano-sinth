// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.9 task 1, stage 1 (docs/interop/parameters.md): the Synth in a JUCE
// processor. A small table of the engine's parameters (the whole table is
// task 2's) bound by the binding prototype, the MIDI parsed into engine
// events at their offsets, the parameters as events at the block's start
// (JUCE gives no offsets: task 3), and the engine's output. Axes, the
// expected recommendation first:
//
//   Overflow   split  a block whose events don't fit the fixed buffer is
//                     rendered in pieces, each with the events that fit; none
//                     is dropped.
//              drop   events past the buffer are dropped and counted.
//   Table      shared one MinBlepTable per process, built on first use (a
//                     function-local static) and shared read-only.
//              own    one per processor.
//   Seed       fixed  every instance seeds its engine with 1, as the render
//                     tool does: two instances given the same notes sound
//                     the same, drift included.
//              count  each instance takes the next value of a process-wide
//                     counter: instances differ, a session's sound depends on
//                     the order its instances were made.

#pragma once

#include "binding_candidates.hpp"

#include <anoesis/dsp/engine/engine_event.hpp>
#include <anoesis/dsp/engine/synth.hpp>
#include <anoesis/dsp/oscillators/min_blep.hpp>

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace anoesis::test::processor
{

namespace lib = anoesis::dsp::engine;

enum class Overflow : std::uint8_t
{
    split,
    drop,
};

enum class TableOwner : std::uint8_t
{
    shared,
    own,
};

enum class Seed : std::uint8_t
{
    fixed,
    count,
};

struct Settings
{
    Overflow overflow = Overflow::split;
    TableOwner table = TableOwner::shared;
    Seed seed = Seed::fixed;
    std::size_t eventCapacity = 1024; ///< engine events per process() call
};

/// A row of the small table: a toy row bound to an engine parameter, with a
/// placeholder law (task 2 decides the real ones).
struct EngineRow
{
    binding::RowSpec row;
    lib::Param param = lib::Param::cutoff;
    std::uint8_t index = 0;
    float scale = 1.0f; ///< library value = row value × scale
};

/// The small table: Cutoff A, Resonance A, Filter A's Response, Osc A1's
/// waveform and Volume, LFO 1 Gain, Main Volume, the arpeggiator's switch.
[[nodiscard]] std::span<const EngineRow> smallTable();

/// JUCE's MIDI message as the engine's, if the engine takes it.
[[nodiscard]] std::optional<lib::MidiMessage> toEngine(const juce::MidiMessage& m) noexcept;

/// The process-wide MinBlepTable.
[[nodiscard]] const dsp::MinBlepTable& sharedTable();

class CandidateProcessor final : public juce::AudioProcessor
{
public:
    explicit CandidateProcessor(Settings settings = {});
    ~CandidateProcessor() override;
    CandidateProcessor(const CandidateProcessor&) = delete;
    CandidateProcessor& operator=(const CandidateProcessor&) = delete;
    CandidateProcessor(CandidateProcessor&&) = delete;
    CandidateProcessor& operator=(CandidateProcessor&&) = delete;

    void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;
    using juce::AudioProcessor::processBlock;

    /// The host's parameter for a row of smallTable().
    [[nodiscard]] juce::AudioProcessorParameter& parameter(std::size_t row) const noexcept;
    [[nodiscard]] lib::Synth& engine() noexcept
    {
        return *synth;
    }
    [[nodiscard]] std::uint64_t seed() const noexcept
    {
        return engineSeed;
    }
    /// MIDI events dropped (Overflow::drop).
    [[nodiscard]] std::size_t dropped() const noexcept
    {
        return droppedEvents;
    }
    /// process() calls in the last block.
    [[nodiscard]] std::size_t pieces() const noexcept
    {
        return lastPieces;
    }

    const juce::String getName() const override
    {
        return "candidate";
    }
    double getTailLengthSeconds() const override
    {
        return 0.0;
    }
    bool acceptsMidi() const override
    {
        return true;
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

    void flush(const dsp::AudioBlock& out, std::size_t from, std::size_t to) noexcept;
    /// A full buffer at sample `at`: render up to it, keep the events at it.
    /// Returns the next piece's start.
    std::size_t split(const dsp::AudioBlock& out, std::size_t from, std::size_t at) noexcept;

    Settings settings;
    std::vector<binding::RowSpec> rows;
    std::unique_ptr<dsp::MinBlepTable> ownTable;
    std::uint64_t engineSeed = 1;
    std::unique_ptr<lib::Synth> synth;
    std::unique_ptr<binding::BindingCandidate> binding;
    std::vector<lib::EngineEvent> events; ///< fixed at construction
    std::size_t eventCount = 0;
    std::size_t droppedEvents = 0;
    std::size_t lastPieces = 0;
};

} // namespace anoesis::test::processor
