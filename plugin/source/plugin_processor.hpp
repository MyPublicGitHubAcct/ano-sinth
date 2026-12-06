// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "engine_feed.hpp"
#include "parameter_table.hpp"

#include <anoesis/dsp/engine/synth.hpp>
#include <anoesis/dsp/oscillators/min_blep.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <juce_audio_processors/juce_audio_processors.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace brutalis
{

/// The process-wide minBLEP table, built on first use and shared read-only by
/// every instance (32 ms and 33 KB to build: docs/interop/parameters.md).
[[nodiscard]] const anoesis::dsp::MinBlepTable& sharedMinBlepTable();

/// The Brutalis audio processor: the engine (anoesis::dsp::engine::Synth)
/// driven by the host's parameters and MIDI (docs/interop/parameters.md).
class PluginProcessor final : public juce::AudioProcessor
{
public:
    /// Engine events per Synth::process() call; a block with more is rendered
    /// in pieces (EngineFeed).
    static constexpr std::size_t defaultEventCapacity = 1024;

    struct Options
    {
        /// The engine's seed; none draws one for this instance (task 4 saves
        /// it with the session).
        std::optional<std::uint64_t> seed;
        std::size_t eventCapacity = defaultEventCapacity;
    };

    PluginProcessor();
    explicit PluginProcessor(Options options);
    ~PluginProcessor() override;
    PluginProcessor(const PluginProcessor&) = delete;
    PluginProcessor& operator=(const PluginProcessor&) = delete;
    PluginProcessor(PluginProcessor&&) = delete;
    PluginProcessor& operator=(PluginProcessor&&) = delete;

    void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override;

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;
    using juce::AudioProcessor::processBlock;

    /// The host parameter for a row of parameterTable().
    [[nodiscard]] anoesis::interop::Parameter& parameter(std::size_t row) const noexcept;
    /// The engine's seed.
    [[nodiscard]] std::uint64_t seed() const noexcept
    {
        return engineSeed;
    }
    /// The value last sent to the engine for a row, in the row's range. Read
    /// it only while no block is being processed.
    [[nodiscard]] float sentValue(std::size_t row) const noexcept
    {
        return sent[row];
    }
    /// Synth::process() calls in the last block.
    [[nodiscard]] std::size_t pieces() const noexcept
    {
        return feed.pieces();
    }

    bool hasEditor() const override;

    const juce::String getName() const override;
    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

protected:
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;

private:
    // Private in juce::AudioProcessor since JUCE 9: callers must use
    // createEditorAndMakeActive() so the processor tracks its active editor.
    juce::AudioProcessorEditor* createEditor() override;

    std::uint64_t engineSeed;
    std::unique_ptr<anoesis::dsp::engine::Synth> synth;
    anoesis::interop::ParameterBinding binding;
    std::vector<float> sent; ///< audio thread: each row's value last sent
    EngineFeed feed;

    JUCE_LEAK_DETECTOR(PluginProcessor)
};

} // namespace brutalis
