// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The full table on task 1's layer (M1.9 task 2, stage 1;
// docs/interop/parameter-table.md): the plugin's processor as built, with the
// prototype table's rows bound by anoesis::interop::ParameterBinding and its
// outputs sent to the Synth, each only when its value changes.

#pragma once

#include "table_candidates.hpp"

#include <anoesis/dsp/engine/synth.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include "engine_feed.hpp"
#include "render_script.hpp"

#include <juce_audio_processors/juce_audio_processors.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace anoesis::test::table
{

/// A row's spec for the binding.
[[nodiscard]] interop::ParameterSpec specOf(const Row& row);

/// The engine at the table's defaults: every output, then the fixed sources
/// of slots 0-7 (preset state).
void applyDefaults(lib::Synth& synth, const Table& t, std::vector<float>& sent);

/// Every output's value from the rows' values.
[[nodiscard]] float outputValue(const Table& t, const Output& o, const std::vector<float>& values) noexcept;

/// busyScript's notes, and each row in turn moved to 0, to 1, to a random
/// value and back to its default, spread over the script.
[[nodiscard]] script::Script tableScript(const Table& t, std::uint32_t seed = 1);

/// The same through the Synth alone: at the start of each host block, the
/// rows changed in it, then every output recomputed from every row in table
/// order and sent if it changed; the MIDI at its samples.
[[nodiscard]] std::vector<float> renderReference(Settings s, const script::Script& sc, int block);

class TableProcessor final : public juce::AudioProcessor
{
public:
    explicit TableProcessor(Settings settings = Settings());
    ~TableProcessor() override;
    TableProcessor(const TableProcessor&) = delete;
    TableProcessor& operator=(const TableProcessor&) = delete;
    TableProcessor(TableProcessor&&) = delete;
    TableProcessor& operator=(TableProcessor&&) = delete;

    void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;
    using juce::AudioProcessor::processBlock;

    [[nodiscard]] interop::Parameter& parameter(std::size_t row) const noexcept
    {
        return binding.parameter(row);
    }
    [[nodiscard]] const Table& table() const noexcept
    {
        return *rows;
    }
    /// Parameter events sent in the last block.
    [[nodiscard]] std::size_t lastEvents() const noexcept
    {
        return eventCount;
    }
    [[nodiscard]] float sentOutput(std::size_t output) const noexcept
    {
        return sent[output];
    }

    const juce::String getName() const override
    {
        return "TableProcessor";
    }
    bool acceptsMidi() const override
    {
        return true;
    }
    bool producesMidi() const override
    {
        return false;
    }
    double getTailLengthSeconds() const override
    {
        return 0.0;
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
    void changeProgramName(int /*index*/, const juce::String& /*newName*/) override {}
    void getStateInformation(juce::MemoryBlock& /*destData*/) override {}
    void setStateInformation(const void* /*data*/, int /*sizeInBytes*/) override {}

private:
    juce::AudioProcessorEditor* createEditor() override
    {
        return nullptr;
    }

    const Table* rows;
    std::unique_ptr<lib::Synth> synth;
    interop::ParameterBinding binding;
    std::vector<float> values;               ///< each row's value
    std::vector<float> sent;                 ///< each output's value last sent
    std::vector<std::uint32_t> readersStart; ///< row r's outputs: readers[readersStart[r] ...]
    std::vector<std::uint32_t> readers;
    std::vector<std::uint8_t> dirty; ///< per output
    std::size_t eventCount = 0;
    brutalis::EngineFeed feed;
};

} // namespace anoesis::test::table
