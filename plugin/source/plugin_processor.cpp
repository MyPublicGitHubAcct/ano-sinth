// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "plugin_processor.hpp"

#include "brutalis_info.hpp"
#include "engine_midi.hpp"

#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis_gui/anoesis_gui.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <vector>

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

/// Every row's host value at its default.
std::vector<float> defaultHostValues()
{
    std::vector<float> values;
    const auto& rows = parameterTable().rows;
    values.reserve(rows.size());
    for (const auto& r : rows)
    {
        values.push_back(normalisedOf(r, r.defaultValue));
    }
    return values;
}

anoesis::dsp::engine::EngineEvent midiEvent(const anoesis::dsp::engine::MidiMessage& m) noexcept
{
    anoesis::dsp::engine::EngineEvent e;
    e.kind = anoesis::dsp::engine::EventKind::midi;
    e.midi = m;
    return e;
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
      outputs(parameterTable()),
      feed(std::max(options.eventCapacity, parameterTable().outputs.size() + 1)),
      timeline(defaultHostValues(), options.pointCapacity, rampGrid)
{
    // The engine starts at the init patch, the table's defaults, which count
    // as sent.
    outputs.applyDefaults(*synth);
    // A shim making this instance takes its points here.
    shim::attachToCreatingShim(*this, *this);
}

PluginProcessor::~PluginProcessor() = default;

anoesis::interop::Parameter& PluginProcessor::parameter(std::size_t row) const noexcept
{
    return binding.parameter(row);
}

void PluginProcessor::prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock)
{
    const auto maxBlock = static_cast<std::size_t>(std::max(maximumExpectedSamplesPerBlock, 1));
    synth->prepare(anoesis::dsp::ProcessSpec{
        .sampleRate = static_cast<float>(sampleRate),
        .maxBlockSize = maxBlock,
        .numChannels = 2,
    });
    // prepare() puts the engine's tempo back to 120 BPM: the host's is sent
    // again.
    transport.restart();
    timeline.prepare(maxBlock);
    fade.prepare(static_cast<std::size_t>(std::lround(fadeSeconds * std::max(sampleRate, 0.0))));
}

void PluginProcessor::reset()
{
    resetPending.store(true, std::memory_order_release);
}

void PluginProcessor::resetEngine() noexcept
{
    (*synth).reset();
    // reset() puts the engine's tempo back to 120 BPM too.
    transport.forgetTempo();
    ++resetCount;
}

void PluginProcessor::hostPoint(int index, int offset, float value, int ramp) noexcept
{
    if (index < 0)
    {
        return;
    }
    timeline.add({.row = static_cast<std::uint32_t>(index), .offset = offset, .value = value, .ramp = ramp});
}

void PluginProcessor::addMidi(const juce::MidiMessage& m, int at) noexcept
{
    if (const auto e = toEngineMidi(m))
    {
        feed.add(static_cast<std::size_t>(std::max(at, 0)), midiEvent(*e));
    }
}

void PluginProcessor::releaseResources() {}

bool PluginProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    return layouts.inputBuses.isEmpty() && layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void PluginProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto n = static_cast<std::size_t>(buffer.getNumSamples());
    if (buffer.getNumChannels() < 2)
    {
        buffer.clear();
        timeline.skip(n);
        return;
    }
    // The host's reset, deferred to here: everything stops.
    if (resetPending.exchange(false, std::memory_order_acquire))
    {
        resetEngine();
        fade.clear();
    }
    const std::array<float*, 2> channels{buffer.getWritePointer(0), buffer.getWritePointer(1)};
    feed.begin(*synth, anoesis::dsp::AudioBlock{channels.data(), channels.size(), n});

    // The host's time, once a block. A start, a loop and a locate reset the
    // engine, crossfaded; a stop releases the notes, leaving the tails.
    const auto position = anoesis::interop::TransportReader::position(getPlayHead());
    const auto events = transport.read(position, getSampleRate(), n);
    counts.starts += static_cast<std::size_t>(events.start);
    counts.stops += static_cast<std::size_t>(events.stop);
    counts.loops += static_cast<std::size_t>(events.loop);
    counts.locates += static_cast<std::size_t>(events.locate);
    if (events.start || events.loop || events.locate)
    {
        fade.capture(*synth);
        resetEngine();
    }
    if (events.stop)
    {
        for (std::uint8_t ch = 0; ch < 16; ++ch)
        {
            feed.add(
                0, midiEvent(
                       {.kind = anoesis::dsp::engine::MidiKind::controller, .channel = ch, .number = 123, .value = 0}));
        }
    }
    if (const auto bpm = transport.tempo(position))
    {
        anoesis::dsp::engine::EngineEvent e;
        e.kind = anoesis::dsp::engine::EventKind::tempo;
        e.bpm = *bpm;
        feed.add(0, e);
        ++tempoCount;
    }

    // The rows changed without points (the editor, the host's own setting,
    // the host's automation where its points didn't fit), at the block's
    // start. Each changed row marks the outputs that read it; each output
    // whose value changed is one event.
    binding.drain(
        [&](anoesis::interop::ParameterChange c)
        {
            if (!timeline.takesPoints(c.row))
            {
                timeline.set(c.row, binding.parameter(c.row).getValue());
                outputs.receive(c.row, c.value);
            }
        });
    parameterEventCount = outputs.send([&](const anoesis::dsp::engine::EngineEvent& e) { feed.add(0, e); });

    // The host's points at their samples, the MIDI between: a parameter and
    // a note at the same sample, the parameter first.
    const auto& rows = parameterTable().rows;
    const auto values = timeline.build(n);
    auto meta = midi.begin();
    for (std::size_t i = 0; i < values.size();)
    {
        const auto at = values[i].offset;
        for (; meta != midi.end() && (*meta).samplePosition < at; ++meta)
        {
            addMidi((*meta).getMessage(), (*meta).samplePosition);
        }
        for (; i < values.size() && values[i].offset == at; ++i)
        {
            outputs.receive(values[i].row, rowValueOf(rows[values[i].row], values[i].value));
        }
        parameterEventCount += outputs.send([&](const anoesis::dsp::engine::EngineEvent& e)
                                            { feed.add(static_cast<std::size_t>(at), e); });
    }
    for (; meta != midi.end(); ++meta)
    {
        addMidi((*meta).getMessage(), (*meta).samplePosition);
    }
    feed.finish();
    fade.mix(channels[0], channels[1], n);

    // Any channel past the two the engine writes is silent.
    for (int ch = 2; ch < buffer.getNumChannels(); ++ch)
    {
        buffer.clear(ch, 0, buffer.getNumSamples());
    }
}

void PluginProcessor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    timeline.skip(static_cast<std::size_t>(buffer.getNumSamples()));
    juce::AudioProcessor::processBlockBypassed(buffer, midi);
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
