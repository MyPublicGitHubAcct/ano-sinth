// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "processor_candidates.hpp"

#include <algorithm>
#include <array>
#include <atomic>

namespace anoesis::test::processor
{

namespace
{

using binding::Kind;
using binding::RowSpec;

std::vector<EngineRow> makeSmallTable()
{
    const auto knob = [](const char* id, const char* name, float def)
    {
        return RowSpec{.id = id, .name = name, .kind = Kind::continuous, .maximum = 10.0f, .defaultValue = def};
    };
    const RowSpec filterType{
        .id = "filter.a.type",
        .name = "Filter A Type",
        .kind = Kind::choice,
        .maximum = 5.0f,
        .steps = 6,
    };
    const RowSpec oscWave{
        .id = "osc.a1.wave",
        .name = "Osc A1 Wave",
        .kind = Kind::choice,
        .maximum = 7.0f,
        .steps = 8,
    };
    const RowSpec arpOn{.id = "arp.on", .name = "Arp On", .kind = Kind::toggle, .maximum = 1.0f};
    return {
        {.row = knob("filter.a.cutoff", "Cutoff A", 5.0f), .param = lib::Param::cutoff},
        {.row = knob("filter.a.resonance", "Resonance A", 0.0f), .param = lib::Param::resonance},
        {.row = filterType, .param = lib::Param::filterResponse},
        {.row = oscWave, .param = lib::Param::slotWaveform},
        // Placeholder laws: knob / 10 to a linear gain.
        {.row = knob("osc.a1.volume", "Osc A1 Volume", 10.0f), .param = lib::Param::slotVolume, .scale = 0.1f},
        {.row = knob("lfo.1.gain", "LFO 1 Gain", 10.0f), .param = lib::Param::lfoGain},
        {.row = knob("main.volume", "Main Volume", 10.0f), .param = lib::Param::mainVolume, .scale = 0.1f},
        {.row = arpOn, .param = lib::Param::arpSwitch},
    };
}

std::atomic<std::uint64_t> nextSeed{1}; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

} // namespace

std::span<const EngineRow> smallTable()
{
    static const auto table = makeSmallTable();
    return table;
}

const dsp::MinBlepTable& sharedTable()
{
    static const dsp::MinBlepTable table{dsp::minBlepTaps};
    return table;
}

std::optional<lib::MidiMessage> toEngine(const juce::MidiMessage& m) noexcept
{
    lib::MidiMessage e;
    e.channel = static_cast<std::uint8_t>(std::clamp(m.getChannel() - 1, 0, 15));
    if (m.isNoteOn(true))
    {
        e.kind = lib::MidiKind::noteOn;
        e.number = m.getNoteNumber();
        e.value = m.getVelocity();
    }
    else if (m.isNoteOff(true))
    {
        e.kind = lib::MidiKind::noteOff;
        e.number = m.getNoteNumber();
    }
    else if (m.isController())
    {
        e.kind = lib::MidiKind::controller;
        e.number = m.getControllerNumber();
        e.value = m.getControllerValue();
    }
    else if (m.isPitchWheel())
    {
        e.kind = lib::MidiKind::pitchBend;
        e.value = m.getPitchWheelValue();
    }
    else if (m.isChannelPressure())
    {
        e.kind = lib::MidiKind::channelPressure;
        e.value = m.getChannelPressureValue();
    }
    else if (m.isAftertouch())
    {
        e.kind = lib::MidiKind::polyPressure;
        e.number = m.getNoteNumber();
        e.value = m.getAfterTouchValue();
    }
    else if (m.isProgramChange())
    {
        e.kind = lib::MidiKind::programChange;
        e.number = m.getProgramChangeNumber();
    }
    else
    {
        return std::nullopt;
    }
    return e;
}

CandidateProcessor::CandidateProcessor(Settings settingsIn)
    : juce::AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      settings(settingsIn)
{
    for (const auto& r : smallTable())
    {
        rows.push_back(r.row);
    }
    if (settings.table == TableOwner::own)
    {
        ownTable = std::make_unique<dsp::MinBlepTable>(dsp::minBlepTaps);
    }
    engineSeed = settings.seed == Seed::fixed ? 1 : nextSeed.fetch_add(1, std::memory_order_relaxed);
    synth = std::make_unique<lib::Synth>(ownTable != nullptr ? *ownTable : sharedTable(), engineSeed);
    binding = std::make_unique<binding::BindingCandidate>(*this, rows, binding::Settings{});
    events.resize(std::max<std::size_t>(settings.eventCapacity, rows.size() + 1));
    // The engine starts at the table's defaults.
    for (const auto& r : smallTable())
    {
        synth->setImmediately(r.param, r.row.defaultValue * r.scale, r.index);
    }
}

CandidateProcessor::~CandidateProcessor() = default;

juce::AudioProcessorParameter& CandidateProcessor::parameter(std::size_t row) const noexcept
{
    return binding->parameter(row);
}

void CandidateProcessor::prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock)
{
    synth->prepare(dsp::ProcessSpec{
        .sampleRate = static_cast<float>(sampleRate),
        .maxBlockSize = static_cast<std::size_t>(std::max(maximumExpectedSamplesPerBlock, 1)),
        .numChannels = 2,
    });
}

void CandidateProcessor::flush(const dsp::AudioBlock& out, std::size_t from, std::size_t to) noexcept
{
    synth->process(out.subBlock(from, to - from), std::span{events.data(), eventCount});
    eventCount = 0;
    ++lastPieces;
}

std::size_t CandidateProcessor::split(const dsp::AudioBlock& out, std::size_t from, std::size_t at) noexcept
{
    // The piece ends before every event at `at`: the engine applies a note
    // at or past a block's end at its last sample, one sample early. Those
    // events move to the next piece's start.
    const auto local = at - from;
    std::size_t first = eventCount;
    while (first > 0 && events[first - 1].offset >= local)
    {
        --first;
    }
    const auto carried = eventCount - first;
    if (first > 0)
    {
        synth->process(out.subBlock(from, local), std::span{events.data(), first});
        ++lastPieces;
        std::move(events.begin() + static_cast<std::ptrdiff_t>(first),
                  events.begin() + static_cast<std::ptrdiff_t>(eventCount), events.begin());
        for (std::size_t i = 0; i < carried; ++i)
        {
            events[i].offset = 0;
        }
        eventCount = carried;
        return at;
    }
    // Every event waiting is at `at` (or the piece is empty so far): render
    // up to it, then the events alone in an empty piece, where the engine
    // applies them at the next piece's first sample, `at` itself.
    if (local > 0)
    {
        synth->process(out.subBlock(from, local), {});
        ++lastPieces;
        for (std::size_t i = 0; i < eventCount; ++i)
        {
            events[i].offset = 0;
        }
    }
    flush(out, at, at);
    return at;
}

void CandidateProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    const auto n = static_cast<std::size_t>(buffer.getNumSamples());
    std::array<float*, 2> channels{buffer.getWritePointer(0), buffer.getWritePointer(1)};
    const dsp::AudioBlock out{channels.data(), channels.size(), n};
    eventCount = 0;
    lastPieces = 0;

    // The parameters first, at the block's start (JUCE gives no offsets).
    binding->drain(
        [&](binding::Change c)
        {
            const auto& r = smallTable()[c.row];
            auto& e = events[eventCount++];
            e = lib::EngineEvent{};
            e.kind = lib::EventKind::parameter;
            e.param = r.param;
            e.index = r.index;
            e.value = c.value * r.scale;
        });

    std::size_t from = 0;
    for (const auto meta : midi)
    {
        const auto m = toEngine(meta.getMessage());
        if (!m)
        {
            continue;
        }
        const auto at = std::min(static_cast<std::size_t>(std::max(meta.samplePosition, 0)), n);
        if (eventCount == events.size())
        {
            if (settings.overflow == Overflow::drop)
            {
                ++droppedEvents;
                continue;
            }
            from = split(out, from, at);
        }
        auto& e = events[eventCount++];
        e = lib::EngineEvent{};
        e.offset = at - from;
        e.kind = lib::EventKind::midi;
        e.midi = *m;
    }
    flush(out, from, n);
}

} // namespace anoesis::test::processor
