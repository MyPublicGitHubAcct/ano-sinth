// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "plugin_processor.hpp"

#include "brutalis_info.hpp"
#include "engine_midi.hpp"

#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis_gui/anoesis_gui.hpp>

#include <algorithm>
#include <array>
#include <random>

namespace brutalis
{

namespace
{

/// A seed of 64 random bits for a new instance.
std::uint64_t drawSeed()
{
    std::random_device device;
    return (std::uint64_t{device()} << 32U) ^ std::uint64_t{device()};
}

} // namespace

const anoesis::dsp::MinBlepTable& sharedMinBlepTable()
{
    static const anoesis::dsp::MinBlepTable table{anoesis::dsp::minBlepTaps};
    return table;
}

PluginProcessor::PluginProcessor() : PluginProcessor(Options{}) {}

PluginProcessor::PluginProcessor(Options options)
    : juce::AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      engineSeed(options.seed.has_value() ? *options.seed : drawSeed()),
      synth(std::make_unique<anoesis::dsp::engine::Synth>(sharedMinBlepTable(), engineSeed)),
      binding(*this, parameterSpecs()),
      feed(std::max(options.eventCapacity, parameterTable().size() + 1))
{
    // The engine starts at the table's defaults, which count as sent.
    for (const auto& row : parameterTable())
    {
        synth->setImmediately(row.param, row.toEngine(row.spec.defaultValue), row.index);
        sent.push_back(row.spec.defaultValue);
    }
}

PluginProcessor::~PluginProcessor() = default;

anoesis::interop::Parameter& PluginProcessor::parameter(std::size_t row) const noexcept
{
    return binding.parameter(row);
}

void PluginProcessor::prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock)
{
    synth->prepare(anoesis::dsp::ProcessSpec{
        .sampleRate = static_cast<float>(sampleRate),
        .maxBlockSize = static_cast<std::size_t>(std::max(maximumExpectedSamplesPerBlock, 1)),
        .numChannels = 2,
    });
}

void PluginProcessor::releaseResources() {}

bool PluginProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    return layouts.inputBuses.isEmpty() && layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void PluginProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    const juce::ScopedNoDenormals noDenormals;
    if (buffer.getNumChannels() < 2)
    {
        buffer.clear();
        return;
    }
    const auto n = static_cast<std::size_t>(buffer.getNumSamples());
    const std::array<float*, 2> channels{buffer.getWritePointer(0), buffer.getWritePointer(1)};
    feed.begin(*synth, anoesis::dsp::AudioBlock{channels.data(), channels.size(), n});

    // The changed parameters first, at the block's start: JUCE's wrappers
    // set them before the block and give no offsets (task 3).
    const auto table = parameterTable();
    binding.drain(
        [&](anoesis::interop::ParameterChange c)
        {
            const auto& row = table[c.row];
            anoesis::dsp::engine::EngineEvent e;
            e.kind = anoesis::dsp::engine::EventKind::parameter;
            e.param = row.param;
            e.index = row.index;
            e.value = row.toEngine(c.value);
            sent[c.row] = c.value;
            feed.add(0, e);
        });

    // Then the MIDI at its samples.
    for (const auto meta : midi)
    {
        const auto m = toEngineMidi(meta.getMessage());
        if (!m)
        {
            continue;
        }
        anoesis::dsp::engine::EngineEvent e;
        e.kind = anoesis::dsp::engine::EventKind::midi;
        e.midi = *m;
        feed.add(static_cast<std::size_t>(std::max(meta.samplePosition, 0)), e);
    }
    feed.finish();

    // Any channel past the two the engine writes is silent.
    for (int ch = 2; ch < buffer.getNumChannels(); ++ch)
    {
        buffer.clear(ch, 0, buffer.getNumSamples());
    }
}

juce::AudioProcessorEditor* PluginProcessor::createEditor()
{
    // JUCE's API transfers ownership of a raw pointer to the caller.
    return new juce::GenericAudioProcessorEditor(*this); // NOLINT(cppcoreguidelines-owning-memory)
}

bool PluginProcessor::hasEditor() const
{
    return true;
}

const juce::String PluginProcessor::getName() const
{
    return info::productName;
}

bool PluginProcessor::acceptsMidi() const
{
    return true;
}

bool PluginProcessor::producesMidi() const
{
    return false;
}

bool PluginProcessor::isMidiEffect() const
{
    return false;
}

double PluginProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

int PluginProcessor::getNumPrograms()
{
    return 1; // Hosts misbehave if this is 0. Programs arrive with presets (M1.10).
}

int PluginProcessor::getCurrentProgram()
{
    return 0;
}

void PluginProcessor::setCurrentProgram(int /*index*/) {}

const juce::String PluginProcessor::getProgramName(int /*index*/)
{
    return {};
}

void PluginProcessor::changeProgramName(int /*index*/, const juce::String& /*newName*/) {}

void PluginProcessor::getStateInformation(juce::MemoryBlock& /*destData*/) {}

void PluginProcessor::setStateInformation(const void* /*data*/, int /*sizeInBytes*/) {}

} // namespace brutalis

// JUCE's plugin wrappers call this to create the processor.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    // JUCE's API transfers ownership of a raw pointer to the caller.
    return new brutalis::PluginProcessor(); // NOLINT(cppcoreguidelines-owning-memory)
}
