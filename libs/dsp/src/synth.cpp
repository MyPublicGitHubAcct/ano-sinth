// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include <anoesis/dsp/engine/synth.hpp>

#include <anoesis/dsp/core/denormals.hpp>
#include <anoesis/dsp/filters/ladder_filter.hpp>
#include <anoesis/dsp/oscillators/waveform.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace anoesis::dsp::engine
{

namespace
{

[[nodiscard]] std::size_t partOf(std::uint8_t index) noexcept
{
    return std::min<std::size_t>(index, Synth::partCount - 1);
}

[[nodiscard]] std::size_t slotOf(std::uint8_t index) noexcept
{
    return std::min<std::size_t>(index, Synth::slotCount - 1);
}

/// An event's sample in the chunk that starts at `base` and is `n` long:
/// one before the chunk at its start, one past it at its end.
[[nodiscard]] std::size_t sampleOf(const EngineEvent& e, std::size_t base, std::size_t n) noexcept
{
    return std::min(e.offset - std::min(e.offset, base), n);
}

[[nodiscard]] bool splitsTheVoices(const EngineEvent& e) noexcept
{
    return e.kind == EventKind::parameter && splitsVoices(e.param);
}

/// Whether a voice knob changes at `at` among the events from `e` on.
[[nodiscard]] bool voiceKnobAt(std::span<const EngineEvent> events, std::size_t e, std::size_t at, std::size_t base,
                               std::size_t n) noexcept
{
    for (; e < events.size() && sampleOf(events[e], base, n) == at; ++e)
    {
        if (splitsTheVoices(events[e]))
        {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool on(float value) noexcept
{
    return value > 0.5f;
}

} // namespace

Synth::Synth(const MinBlepTable& table, std::uint64_t seed) : allocator(std::make_unique<Allocator>(seed, table))
{
    for (auto* r : {cutoffs.data(), &cutoffs[1], &controlCutoff})
    {
        r->setRampTime(rampSeconds);
        r->setCurrentAndTarget(5.0f);
    }
    for (auto* r : {resonances.data(), &resonances[1], &controlResonance})
    {
        r->setRampTime(rampSeconds);
        r->setCurrentAndTarget(0.0f);
    }
    for (auto& r : mixes)
    {
        r.setRampTime(rampSeconds);
        r.setCurrentAndTarget(10.0f);
    }
}

void Synth::prepare(const ProcessSpec& spec) noexcept
{
    maxBlock = std::max<std::size_t>(spec.maxBlockSize, 1);
    const ProcessSpec stereo{.sampleRate = spec.sampleRate, .maxBlockSize = maxBlock, .numChannels = 2};
    for (auto* r : ramps())
    {
        r->prepare(stereo);
    }
    partSolo.prepare(stereo);
    allocator->prepare(stereo);
    mainVolume.prepare(stereo);
    peakMeter.prepare(stereo);
    guard.prepare(stereo);
    noteCount = 0;
    clock = 0;
}

void Synth::reset() noexcept
{
    (*allocator).reset();
    for (auto* r : ramps())
    {
        r->reset();
    }
    partSolo.setImmediately(soloOn, selectedPart);
    mainVolume.reset();
    peakMeter.reset();
    guard.reset();
    noteCount = 0;
    clock = 0;
}

void Synth::setImmediately(Param p, float value, std::uint8_t index) noexcept
{
    switch (p)
    {
    case Param::cutoff:
        cutoffs[partOf(index)].setCurrentAndTarget(value);
        break;
    case Param::resonance:
        resonances[partOf(index)].setCurrentAndTarget(value);
        break;
    case Param::controlCutoff:
        controlCutoff.setCurrentAndTarget(value);
        break;
    case Param::controlResonance:
        controlResonance.setCurrentAndTarget(value);
        break;
    case Param::mix:
        mixes[partOf(index)].setCurrentAndTarget(value);
        break;
    case Param::solo:
        soloOn = on(value);
        partSolo.setImmediately(soloOn, selectedPart);
        break;
    case Param::partSelect:
        selectedPart = partOf(index);
        partSolo.setImmediately(soloOn, selectedPart);
        break;
    case Param::mainVolume:
        mainVolume.setGainImmediately(value);
        break;
    default:
        set(p, value, index);
        break;
    }
}

void Synth::set(Param p, float value, std::uint8_t index) noexcept
{
    const auto s = slotOf(index);
    const auto k = partOf(index);
    switch (p)
    {
    case Param::cutoff:
        cutoffs[k].setTarget(value);
        break;
    case Param::resonance:
        resonances[k].setTarget(value);
        break;
    case Param::controlCutoff:
        controlCutoff.setTarget(value);
        break;
    case Param::controlResonance:
        controlResonance.setTarget(value);
        break;
    case Param::mix:
        mixes[k].setTarget(value);
        break;
    case Param::keytrack:
        keytrack = value;
        break;
    case Param::solo:
        soloOn = on(value);
        partSolo.setSolo(soloOn);
        break;
    case Param::partSelect:
        selectedPart = k;
        partSolo.selectPart(k);
        break;
    case Param::slotVolume:
        forEachVoice([&](Voice& v) { v.slot(s).setVolume(value); });
        break;
    case Param::slotPan:
        forEachVoice([&](Voice& v) { v.slot(s).setPan(value); });
        break;
    case Param::slotDetune:
        forEachVoice([&](Voice& v) { v.slot(s).setDetune(value); });
        break;
    case Param::slotVoices:
        forEachVoice([&](Voice& v) { v.slot(s).setVoices(static_cast<int>(value)); });
        break;
    case Param::slotWaveform:
        forEachVoice([&](Voice& v) { v.slot(s).setWaveform(static_cast<Waveform>(static_cast<int>(value))); });
        break;
    case Param::slotOctave:
        tunings[s].octaves = static_cast<int>(value);
        forEachVoice([&](Voice& v) { v.slot(s).setTuning(tunings[s]); });
        break;
    case Param::slotNote:
        tunings[s].semitones = static_cast<int>(value);
        forEachVoice([&](Voice& v) { v.slot(s).setTuning(tunings[s]); });
        break;
    case Param::slotFine:
        tunings[s].fine = value;
        forEachVoice([&](Voice& v) { v.slot(s).setTuning(tunings[s]); });
        break;
    case Param::slotPhase:
        forEachVoice([&](Voice& v) { v.slot(s).setPhaseDegrees(value); });
        break;
    case Param::slotRetrigger:
        forEachVoice([&](Voice& v) { v.slot(s).setRetrigger(on(value)); });
        break;
    case Param::slotInvert:
        forEachVoice([&](Voice& v) { v.slot(s).setInverted(on(value)); });
        break;
    case Param::slotStereo:
        forEachVoice([&](Voice& v) { v.slot(s).setStereo(value); });
        break;
    case Param::ampAttack:
        forEachVoice([&](Voice& v) { v.envelope(k).setAttack(value); });
        break;
    case Param::ampDecay:
        forEachVoice([&](Voice& v) { v.envelope(k).setDecay(value); });
        break;
    case Param::ampSustain:
        forEachVoice([&](Voice& v) { v.envelope(k).setSustain(value); });
        break;
    case Param::ampRelease:
        forEachVoice([&](Voice& v) { v.envelope(k).setRelease(value); });
        break;
    case Param::filterInput:
        forEachVoice([&](Voice& v) { v.setFilterInput(k, static_cast<FilterInput>(static_cast<int>(value))); });
        break;
    case Param::filterBypass:
        forEachVoice([&](Voice& v) { v.setFilterBypassed(k, on(value)); });
        break;
    case Param::filterResponse:
        forEachVoice([&](Voice& v) { v.setFilterResponse(k, static_cast<FilterResponse>(static_cast<int>(value))); });
        break;
    case Param::filterDrive:
        forEachVoice([&](Voice& v) { v.setFilterDrive(k, value); });
        break;
    case Param::warmDrive:
        forEachVoice([&](Voice& v) { v.setWarm(on(value)); });
        break;
    case Param::masterTune:
        forEachVoice([&](Voice& v) { v.setMasterTune(value); });
        break;
    case Param::portamento:
        allocator->setPortamento(value);
        break;
    case Param::portamentoMode:
        allocator->setPortamentoMode(on(value) ? PortamentoMode::slide : PortamentoMode::normal);
        break;
    case Param::bendRange:
        allocator->setBendRange(value);
        break;
    case Param::mainVolume:
        mainVolume.setGain(value);
        break;
    case Param::count:
        break;
    }
}

std::array<LinearSmoother*, 8> Synth::ramps() noexcept
{
    return {
        cutoffs.data(), &cutoffs[1],       resonances.data(), &resonances[1],
        &controlCutoff, &controlResonance, mixes.data(),      &mixes[1],
    };
}

VoiceKnobs Synth::knobs() const noexcept
{
    VoiceKnobs k;
    k.cutoff = {cutoffs.data(), &cutoffs[1]};
    k.resonance = {resonances.data(), &resonances[1]};
    k.controlCutoff = &controlCutoff;
    k.controlResonance = &controlResonance;
    k.keytrack = keytrack;
    k.mix = {mixes.data(), &mixes[1]};
    k.solo = partSolo.gains();
    k.time = clock;
    return k;
}

void Synth::process(const AudioBlock& out, std::span<const EngineEvent> events) noexcept
{
    const ScopedFlushDenormals noDenormals;
    const auto n = out.numSamples();
    std::size_t e = 0;
    std::size_t start = 0;
    // Once for an empty block, so its events take effect.
    while (true)
    {
        const auto length = std::min(maxBlock, n - start);
        const auto last = start + length >= n;
        const auto first = e;
        while (e < events.size() && (last || events[e].offset < start + length))
        {
            ++e;
        }
        processChunk(out.subBlock(start, length), events.subspan(first, e - first), start);
        start += length;
        if (start >= n)
        {
            break;
        }
    }
}

void Synth::processChunk(const AudioBlock& out, std::span<const EngineEvent> events, std::size_t base) noexcept
{
    out.clear();
    renderVoices(out, events, base);
    renderOutput(out, events, base);
}

void Synth::handOver(const AudioBlock& out, std::size_t from, std::size_t to) noexcept
{
    allocator->process(out.subBlock(from, to - from), std::span<const VoiceEvent>{notes}.first(noteCount), knobs());
    noteCount = 0;
    for (auto* r : ramps())
    {
        r->skip(to - from);
    }
    partSolo.skip(to - from);
    clock += to - from;
}

void Synth::renderVoices(const AudioBlock& out, std::span<const EngineEvent> events, std::size_t base) noexcept
{
    const auto n = out.numSamples();
    const auto push = [&](const EngineEvent& ev, std::size_t offset)
    {
        notes[noteCount] = ev.note;
        notes[noteCount].offset = offset;
        ++noteCount;
    };
    std::size_t from = 0;
    std::size_t e = 0;
    while (true)
    {
        // The events at `from`: the voice knobs, then the notes.
        std::size_t end = e;
        while (end < events.size() && sampleOf(events[end], base, n) == from)
        {
            ++end;
        }
        for (std::size_t i = e; i < end; ++i)
        {
            if (splitsTheVoices(events[i]))
            {
                set(events[i].param, events[i].value, events[i].index);
            }
        }
        for (std::size_t i = e; i < end; ++i)
        {
            if (events[i].kind == EventKind::note)
            {
                if (noteCount == noteCapacity)
                {
                    handOver(out, from, from); // a full buffer at one sample: no audio
                }
                push(events[i], 0);
            }
        }
        e = end;
        if (from >= n)
        {
            break;
        }
        // The notes up to the next sample where a voice knob changes, or
        // where the buffer is full.
        std::size_t to = n;
        std::size_t checked = from;
        while (e < events.size())
        {
            const auto at = sampleOf(events[e], base, n);
            if (at >= n)
            {
                to = n;
                break;
            }
            if (at != checked)
            {
                checked = at;
                if (voiceKnobAt(events, e, at, base, n))
                {
                    to = at;
                    break;
                }
            }
            if (events[e].kind == EventKind::note)
            {
                if (noteCount == noteCapacity)
                {
                    to = at;
                    break;
                }
                push(events[e], at - from);
            }
            ++e;
        }
        handOver(out, from, to);
        from = to;
    }
    if (noteCount > 0)
    {
        handOver(out, n, n);
    }
}

void Synth::renderOutput(const AudioBlock& out, std::span<const EngineEvent> events, std::size_t base) noexcept
{
    const auto n = out.numSamples();
    std::size_t from = 0;
    for (const auto& ev : events)
    {
        if (ev.kind != EventKind::parameter || splitsVoices(ev.param))
        {
            continue;
        }
        const auto at = sampleOf(ev, base, n);
        if (at > from)
        {
            outputStage(out.subBlock(from, at - from));
            from = at;
        }
        set(ev.param, ev.value, ev.index);
    }
    if (from < n)
    {
        outputStage(out.subBlock(from, n - from));
    }
}

void Synth::outputStage(const AudioBlock& piece) noexcept
{
    mainVolume.process(piece);
    peakMeter.process(piece);
    guard.process(piece);
}

} // namespace anoesis::dsp::engine
