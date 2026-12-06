// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "engine_feed.hpp"
#include "engine_outputs.hpp"
#include "parameter_table.hpp"
#include "reset_fade.hpp"
#include "shims/host_points.hpp"

#include <anoesis/dsp/engine/synth.hpp>
#include <anoesis/dsp/oscillators/min_blep.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace brutalis
{

/// The process-wide minBLEP table, built on first use and shared read-only by
/// every instance (32 ms and 33 KB to build: docs/interop/parameters.md).
[[nodiscard]] const anoesis::dsp::MinBlepTable& sharedMinBlepTable();

/// The Brutalis audio processor: the engine (anoesis::dsp::engine::Synth)
/// driven by the host's parameters and MIDI (docs/interop/parameters.md),
/// through the parameter table (docs/interop/parameter-table.md), and by the
/// host's time (docs/interop/host-bridge.md#as-built): its automation points
/// at their samples, through the shims in front of JUCE's wrappers; its tempo;
/// its transport (a start, a loop and a locate reset the engine, crossfaded;
/// a stop releases the notes); its reset.
class PluginProcessor final : public juce::AudioProcessor, public shim::PointSink
{
public:
    /// Engine events per Synth::process() call; a block with more is rendered
    /// in pieces (EngineFeed). At least one more than the table's outputs, so
    /// a block's parameter events always fit in its first piece.
    static constexpr std::size_t defaultEventCapacity = 1024;
    /// The host's automation points a block holds; a row whose points don't
    /// fit takes its value at the block's start.
    static constexpr std::size_t defaultPointCapacity = 4096;
    /// The samples between values along a host's line, on a grid counted from
    /// prepareToPlay(): the engine's modulation grid (M1.5).
    static constexpr int rampGrid = 32;
    /// A transport reset's crossfade.
    static constexpr double fadeSeconds = 0.003;

    struct Options
    {
        /// The engine's seed; none draws one for this instance (task 4 saves
        /// it with the session).
        std::optional<std::uint64_t> seed;
        std::size_t eventCapacity = defaultEventCapacity;
        std::size_t pointCapacity = defaultPointCapacity;
    };

    /// The transport's events seen since construction.
    struct TransportCounts
    {
        std::size_t starts = 0;
        std::size_t stops = 0;
        std::size_t loops = 0;
        std::size_t locates = 0;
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

    /// The host's reset (VST3's setProcessing(false), AU's Reset), from any
    /// thread: the next block resets the engine before it renders.
    void reset() override;

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;
    using juce::AudioProcessor::processBlock;
    /// The host's bypass (JUCE's): the points that came for the block are
    /// dropped.
    void processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;
    using juce::AudioProcessor::processBlockBypassed;

    /// A host automation point for the next block, from a shim, on the audio
    /// thread before the block: from `offset`, parameter `index` holds
    /// `value`, reached along a line over the `ramp` samples before it.
    void hostPoint(int index, int offset, float value, int ramp) noexcept override;

    /// The host parameter for a row of parameterTable().rows.
    [[nodiscard]] anoesis::interop::Parameter& parameter(std::size_t row) const noexcept;
    /// The engine's seed.
    [[nodiscard]] std::uint64_t seed() const noexcept
    {
        return engineSeed;
    }
    /// A row's value as the audio thread last received it, in the row's
    /// range, and an output's value as last sent to the engine. Read them
    /// only while no block is being processed.
    [[nodiscard]] float receivedValue(std::size_t row) const noexcept
    {
        return outputs.rowValue(row);
    }
    [[nodiscard]] float sentOutput(std::size_t output) const noexcept
    {
        return outputs.sentValue(output);
    }
    /// Parameter events sent to the engine in the last block.
    [[nodiscard]] std::size_t parameterEvents() const noexcept
    {
        return parameterEventCount;
    }
    /// Synth::process() calls in the last block.
    [[nodiscard]] std::size_t pieces() const noexcept
    {
        return feed.pieces();
    }
    /// Tempo events sent to the engine since construction.
    [[nodiscard]] std::size_t tempoEvents() const noexcept
    {
        return tempoCount;
    }
    /// Host points dropped since construction (a block with more than the
    /// capacity).
    [[nodiscard]] std::size_t droppedPoints() const noexcept
    {
        return timeline.dropped();
    }
    /// Engine resets since construction (the transport's and the host's).
    [[nodiscard]] std::size_t resets() const noexcept
    {
        return resetCount;
    }
    [[nodiscard]] const TransportCounts& transportCounts() const noexcept
    {
        return counts;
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

    void resetEngine() noexcept;
    void addMidi(const juce::MidiMessage& m, int at) noexcept;

    std::uint64_t engineSeed;
    std::unique_ptr<anoesis::dsp::engine::Synth> synth;
    anoesis::interop::ParameterBinding binding;
    EngineOutputs outputs; ///< the audio thread's
    std::size_t parameterEventCount = 0;
    EngineFeed feed;
    anoesis::interop::AutomationTimeline timeline; ///< the audio thread's
    anoesis::interop::TransportReader transport;   ///< the audio thread's
    ResetFade fade;
    std::atomic<bool> resetPending{false};
    std::size_t tempoCount = 0;
    std::size_t resetCount = 0;
    TransportCounts counts;

    JUCE_LEAK_DETECTOR(PluginProcessor)
};

} // namespace brutalis
