// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include <anoesis/dsp/engine/synth.hpp>

#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/core/denormals.hpp>
#include <anoesis/dsp/filters/ladder_filter.hpp>
#include <anoesis/dsp/oscillators/waveform.hpp>
#include <anoesis/dsp/sequencing/arp_modes.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <utility>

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

[[nodiscard]] bool on(float value) noexcept
{
    return value > 0.5f;
}

constexpr std::size_t none = std::numeric_limits<std::size_t>::max();
constexpr int resetControllers = 121;

/// Task 2's events take effect at the block's last sample at the latest.
[[nodiscard]] bool atLastSampleAtLatest(const EngineEvent& e) noexcept
{
    return e.kind == EventKind::midi || e.kind == EventKind::tempo ||
           (e.kind == EventKind::parameter && e.param > Param::mainVolume);
}

[[nodiscard]] bool isController(const EngineEvent& e, int number) noexcept
{
    return e.kind == EventKind::midi && e.midi.kind == MidiKind::controller && e.midi.number == number;
}

/// Task 2's events straight to the allocator: Polyphony, Mono Legato, the
/// bend and CC 121's centred bend.
[[nodiscard]] bool isDirect(const EngineEvent& e) noexcept
{
    if (e.kind == EventKind::parameter)
    {
        return e.param == Param::polyphony || e.param == Param::monoLegato;
    }
    return (e.kind == EventKind::midi && e.midi.kind == MidiKind::pitchBend) || isController(e, resetControllers);
}

[[nodiscard]] VoiceEvent directEvent(const EngineEvent& e) noexcept
{
    if (e.kind == EventKind::note)
    {
        return e.note;
    }
    if (e.kind == EventKind::parameter)
    {
        if (e.param == Param::polyphony)
        {
            return {.kind = VoiceEventKind::polyphony, .value = static_cast<int>(e.value)};
        }
        return {.kind = VoiceEventKind::monoLegato, .value = on(e.value) ? 1 : 0};
    }
    const auto channel = static_cast<int>(e.midi.channel % Synth::channelCount);
    if (e.midi.kind == MidiKind::pitchBend)
    {
        return {.kind = VoiceEventKind::pitchBend, .value = std::clamp(e.midi.value, 0, 16383), .channel = channel};
    }
    return {.kind = VoiceEventKind::pitchBend, .value = 8192, .channel = channel}; // CC 121
}

[[nodiscard]] bool isSwitch(const EngineEvent& e) noexcept
{
    return e.kind == EventKind::parameter && e.param == Param::arpSwitch;
}

[[nodiscard]] bool isArpSettingEvent(const EngineEvent& e) noexcept
{
    return e.kind == EventKind::parameter && isArpSetting(e.param);
}

/// The router's input for `e`, if it has one: the switch, a key (velocity
/// 0 a note-off; keys outside 0-127 ignored), the pedal, All Notes Off (CC
/// 120 and 123) or the pedal up (CC 121).
[[nodiscard]] bool routerInputOf(const EngineEvent& e, std::size_t offset, sequencing::RouterEvent& in) noexcept
{
    using sequencing::RouterInput;
    if (isSwitch(e))
    {
        in = {.offset = offset, .kind = RouterInput::arpSwitch, .on = on(e.value)};
        return true;
    }
    if (e.kind != EventKind::midi)
    {
        return false;
    }
    const auto& m = e.midi;
    const auto channel = static_cast<int>(m.channel % Synth::channelCount);
    switch (m.kind)
    {
    case MidiKind::noteOn:
    case MidiKind::noteOff:
    {
        if (m.number < 0 || m.number > 127)
        {
            return false;
        }
        const bool pressed = m.kind == MidiKind::noteOn && m.value > 0;
        in = {
            .offset = offset,
            .kind = RouterInput::key,
            .on = pressed,
            .key = m.number,
            .channel = channel,
        };
        if (pressed)
        {
            in.velocity = m.value;
        }
        return true;
    }
    case MidiKind::controller:
        switch (m.number)
        {
        case 64:
            in = {.offset = offset, .kind = RouterInput::pedal, .on = m.value >= 64, .channel = channel};
            return true;
        case 120:
        case 123:
            in = {.offset = offset, .kind = RouterInput::allNotesOff, .channel = channel};
            return true;
        case resetControllers:
            in = {.offset = offset, .kind = RouterInput::pedal, .on = false, .channel = channel};
            return true;
        default:
            return false; // the wheel: task 3; a knob's CC: M1.9's map
        }
    case MidiKind::pitchBend:
    case MidiKind::channelPressure:
    case MidiKind::polyPressure:
    case MidiKind::programChange:
        return false;
    }
    return false;
}

} // namespace

Synth::Synth(const MinBlepTable& table, std::uint64_t seed)
    : allocator(std::make_unique<Allocator>(seed, table)), scratch(std::make_unique<RouterScratch>())
{
    for (std::size_t c = 0; c < channelCount; ++c)
    {
        auto& r = arpRouters[c];
        r = std::make_unique<sequencing::ArpRouter>(voiceSeed(seed, Allocator::maxVoices + c));
        r->setPattern(pattern);
        r->setSteps(steps);
        r->setClock(clockSettings);
        r->setSwitchAtReset(false);
        stepVelocityRamps[c] = modulation::ControllerRamp{modulation::stepVelocityRampMilliseconds};
    }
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
    for (std::size_t c = 0; c < channelCount; ++c)
    {
        arpRouters[c]->prepare(static_cast<double>(spec.sampleRate));
        stepVelocityRamps[c].prepare(static_cast<double>(spec.sampleRate));
    }
    noteCount = 0;
    clock = 0;
    carriedCount = 0;
    hasPendingTempo = false;
    droppedCount = 0;
}

void Synth::configureArp(const sequencing::PatternSettings& patternSettings, const sequencing::ArpSteps& stepSettings,
                         const sequencing::ArpClockSettings& clockValues) noexcept
{
    pattern = patternSettings;
    steps = stepSettings;
    clockSettings = clockValues;
    for (auto& r : arpRouters)
    {
        r->setPattern(pattern);
        r->setSteps(steps);
        r->setClock(clockSettings);
        r->setSwitchAtReset(steps.enabled);
    }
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
    for (std::size_t c = 0; c < channelCount; ++c)
    {
        (*arpRouters[c]).reset();
        stepVelocityRamps[c].reset();
    }
    noteCount = 0;
    clock = 0;
    carriedCount = 0;
    hasPendingTempo = false;
    droppedCount = 0;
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
    // Task 2's, here only from setImmediately(): in process() they are events
    // in the stream.
    case Param::polyphony:
        allocator->setPolyphony(static_cast<std::size_t>(std::max(static_cast<int>(value), 0)));
        break;
    case Param::monoLegato:
        allocator->setMonoLegato(on(value));
        break;
    case Param::arpSwitch:
        for (auto& r : arpRouters)
        {
            r->setSwitchAtReset(on(value));
        }
        break;
    case Param::arpMode:
    case Param::arpOctave:
    case Param::arpWrap:
    case Param::arpGate:
    case Param::arpSwing:
    case Param::arpTime:
    case Param::arpTimeMilliseconds:
    case Param::arpSync:
    case Param::arpVelocity:
    case Param::stepVelocity:
    case Param::stepTranspose:
    case Param::stepHold:
        applyArp(p, value, index);
        break;
    case Param::count:
        break;
    }
}

void Synth::applyArp(Param p, float value, std::uint8_t index) noexcept
{
    const auto step = std::min<std::size_t>(index, sequencing::stepCount - 1);
    const auto whole = static_cast<int>(value);
    switch (p)
    {
    case Param::arpMode:
        pattern.mode = static_cast<sequencing::ArpMode>(std::clamp(whole, 0, 9));
        break;
    case Param::arpOctave:
        pattern.octaves = static_cast<std::size_t>(std::clamp(whole, 1, 4));
        break;
    case Param::arpWrap:
        pattern.wrap = static_cast<std::size_t>(std::clamp(whole, 0, 16));
        break;
    case Param::stepTranspose:
        pattern.transpose[step] = whole;
        break;
    case Param::arpVelocity:
        steps.velocity = static_cast<sequencing::VelocityMode>(std::clamp(whole, 0, 4));
        break;
    case Param::stepVelocity:
        steps.steps[step].velocity = whole;
        break;
    case Param::stepHold:
        steps.steps[step].hold = on(value);
        break;
    case Param::arpGate:
        clockSettings.gate = std::clamp(static_cast<double>(value), 0.0, 1.0);
        break;
    case Param::arpSwing:
        clockSettings.swing = std::clamp(static_cast<double>(value), 0.0, 200.0);
        break;
    case Param::arpTime:
        clockSettings.value = syncNoteValues[std::min<std::size_t>(static_cast<std::size_t>(std::max(value, 0.0f)),
                                                                   syncNoteValues.size() - 1)];
        break;
    case Param::arpTimeMilliseconds:
        clockSettings.milliseconds = std::max(static_cast<double>(value), 0.0);
        break;
    case Param::arpSync:
        clockSettings.source = on(value) ? sequencing::ArpTimeSource::synced : sequencing::ArpTimeSource::milliseconds;
        break;
    default:
        return;
    }
    for (auto& r : arpRouters)
    {
        r->setPattern(pattern);
        r->setSteps(steps);
        r->setClock(clockSettings);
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
    beginStream(events, base, n);
    if (n == 0)
    {
        carryEmptyBlock();
    }
    std::size_t from = 0;
    while (true)
    {
        // At `from`: the voice knobs, then the direct events, then the router's.
        while (nextKnobSample() == from)
        {
            const auto& k = stream[knobCursor];
            set(k.param, k.value, k.index);
            ++knobCursor;
        }
        pushNotesAt(out, from);
        if (from >= n)
        {
            break;
        }
        // The notes up to the next voice knob, or to where the buffer is full.
        auto to = std::min(nextKnobSample(), n);
        for (auto at = nextNoteSample(); at < to; at = nextNoteSample())
        {
            if (noteCount == noteCapacity)
            {
                to = at;
                break;
            }
            pushNextNote(at - from);
        }
        handOver(out, from, to);
        from = to;
    }
    if (noteCount > 0)
    {
        handOver(out, n, n);
    }
}

void Synth::beginStream(std::span<const EngineEvent> events, std::size_t base, std::size_t n) noexcept
{
    stream = events;
    streamBase = base;
    streamLength = n;
    streamTime = clock;
    knobCursor = 0;
    noteCursor = 0;
    directCursor = 0;
    inputCursor = 0;
    arpCursor = 0;
    pieceFrom = 0;
    pieceTo = 0;
    routed = {};
    routedNext = 0;
}

std::size_t Synth::sampleIn(const EngineEvent& e) const noexcept
{
    const auto at = sampleOf(e, streamBase, streamLength);
    return atLastSampleAtLatest(e) ? std::min(at, std::max<std::size_t>(streamLength, 1) - 1) : at;
}

std::size_t Synth::nextKnobSample() noexcept
{
    while (knobCursor < stream.size() && !splitsTheVoices(stream[knobCursor]))
    {
        ++knobCursor;
    }
    return knobCursor < stream.size() ? sampleOf(stream[knobCursor], streamBase, streamLength) : none;
}

std::size_t Synth::nextDirect() noexcept
{
    // Task 1's VoiceEvents can take effect after the last sample and task 2's
    // can't, so each has its cursor; between them, the list's order.
    while (noteCursor < stream.size() && stream[noteCursor].kind != EventKind::note)
    {
        ++noteCursor;
    }
    while (directCursor < stream.size() && !isDirect(stream[directCursor]))
    {
        ++directCursor;
    }
    if (noteCursor == stream.size() || directCursor == stream.size())
    {
        return std::min(noteCursor, directCursor);
    }
    const auto a = sampleIn(stream[noteCursor]);
    const auto b = sampleIn(stream[directCursor]);
    return a < b || (a == b && noteCursor < directCursor) ? noteCursor : directCursor;
}

std::size_t Synth::nextRoutedSample() noexcept
{
    while (routedNext == routed.size() && pieceTo < streamLength)
    {
        runPiece();
    }
    return routedNext < routed.size() ? pieceFrom + routed[routedNext].offset : none;
}

std::size_t Synth::nextNoteSample() noexcept
{
    const auto d = nextDirect();
    const auto direct = d < stream.size() ? sampleIn(stream[d]) : none;
    return std::min(direct, nextRoutedSample());
}

void Synth::pushNextNote(std::size_t offset) noexcept
{
    const auto d = nextDirect();
    const auto direct = d < stream.size() ? sampleIn(stream[d]) : none;
    VoiceEvent v;
    if (direct <= nextRoutedSample())
    {
        v = directEvent(stream[d]);
        (d == noteCursor ? noteCursor : directCursor) += 1;
    }
    else
    {
        v = routed[routedNext];
        ++routedNext;
    }
    v.offset = offset;
    notes[noteCount] = v;
    ++noteCount;
}

void Synth::pushNotesAt(const AudioBlock& out, std::size_t at) noexcept
{
    while (nextNoteSample() == at)
    {
        if (noteCount == noteCapacity)
        {
            handOver(out, at, at); // a full buffer at one sample: no audio
        }
        pushNextNote(0);
    }
}

void Synth::runPiece() noexcept
{
    const auto from = pieceTo;
    // The arpeggiator's settings at `from` take effect; the next ends the piece.
    auto to = std::min(streamLength, from + routerPieceSamples);
    for (; arpCursor < stream.size(); ++arpCursor)
    {
        const auto& e = stream[arpCursor];
        if (!isArpSettingEvent(e))
        {
            continue;
        }
        const auto at = sampleIn(e);
        if (at > from)
        {
            to = std::min(to, at);
            break;
        }
        applyArp(e.param, e.value, e.index);
    }
    std::size_t inputCount = 0;
    std::size_t tempoCount = 0;
    to = gatherInputs(from, to, inputCount, tempoCount);
    auto& s = *scratch;
    const sequencing::ArpInput host{.tempo = std::span<const sequencing::ArpTempo>{s.tempo}.first(tempoCount)};
    // Each channel's router: the switches and its channel's inputs, its
    // events on its channel, in the piece's room that is left. Step
    // Velocity's values at their own samples on the channel's ramp: no
    // voice reads them yet (task 3 wires them), so nothing splits there.
    std::array<std::size_t, channelCount + 1> runs{};
    std::size_t used = 0;
    for (std::size_t c = 0; c < channelCount; ++c)
    {
        runs[c] = used;
        std::size_t count = 0;
        for (std::size_t i = 0; i < inputCount; ++i)
        {
            const auto& in = s.inputs[i];
            if (in.kind == sequencing::RouterInput::arpSwitch || std::cmp_equal(in.channel, c))
            {
                s.channelInputs[count] = in;
                ++count;
            }
        }
        const auto w =
            arpRouters[c]->process(to - from, std::span<const sequencing::RouterEvent>{s.channelInputs}.first(count),
                                   host, std::span{s.out}.subspan(used), s.values);
        droppedCount += w.dropped + w.valuesDropped;
        for (std::size_t j = used; j < used + w.count; ++j)
        {
            s.out[j].channel = static_cast<int>(c);
        }
        used += w.count;
        for (std::size_t j = 0; j < w.values; ++j)
        {
            stepVelocityRamps[c].set(streamTime + from + s.values[j].offset, s.values[j].value);
        }
    }
    runs[channelCount] = used;
    mergeRouted(runs);
    pieceFrom = from;
    pieceTo = to;
    routedNext = 0;
}

void Synth::mergeRouted(const std::array<std::size_t, channelCount + 1>& runs) noexcept
{
    // The routers' runs, each sorted, merged by sample; at one sample,
    // channel by channel. One run (the usual case) is taken as it is.
    auto& s = *scratch;
    std::size_t nonEmpty = 0;
    for (std::size_t c = 0; c < channelCount; ++c)
    {
        nonEmpty += runs[c + 1] > runs[c] ? 1U : 0U;
    }
    if (nonEmpty <= 1)
    {
        routed = std::span<const VoiceEvent>{s.out}.first(runs[channelCount]);
        return;
    }
    std::array<std::size_t, channelCount> next{};
    std::copy_n(runs.begin(), channelCount, next.begin());
    for (std::size_t k = 0; k < runs[channelCount]; ++k)
    {
        std::size_t best = channelCount;
        for (std::size_t c = 0; c < channelCount; ++c)
        {
            if (next[c] < runs[c + 1] && (best == channelCount || s.out[next[c]].offset < s.out[next[best]].offset))
            {
                best = c;
            }
        }
        s.merged[k] = s.out[next[best]];
        ++next[best];
    }
    routed = std::span<const VoiceEvent>{s.merged}.first(runs[channelCount]);
}

std::size_t Synth::gatherInputs(std::size_t from, std::size_t to, std::size_t& inputCount,
                                std::size_t& tempoCount) noexcept
{
    auto& s = *scratch;
    const auto addInput = [&](sequencing::RouterEvent in, std::size_t offset)
    {
        if (inputCount < routerInputRoom)
        {
            in.offset = offset;
            s.inputs[inputCount] = in;
            ++inputCount;
        }
        else
        {
            ++droppedCount;
        }
    };
    const auto addTempo = [&](double bpm, std::size_t offset)
    {
        if (tempoCount < routerTempoRoom)
        {
            s.tempo[tempoCount] = {.offset = offset, .bpm = bpm};
            ++tempoCount;
        }
        else
        {
            ++droppedCount;
        }
    };
    const bool blockStart = streamBase == 0 && from == 0;
    if (blockStart && hasPendingTempo)
    {
        addTempo(pendingTempo, 0);
        hasPendingTempo = false;
    }
    const auto isInput = [](const EngineEvent& e)
    {
        sequencing::RouterEvent in;
        return e.kind == EventKind::tempo || routerInputOf(e, 0, in);
    };
    bool carriedHere = blockStart && carriedCount > 0;
    while (true)
    {
        while (inputCursor < stream.size() && !isInput(stream[inputCursor]))
        {
            ++inputCursor;
        }
        auto at = inputCursor < stream.size() ? sampleIn(stream[inputCursor]) : none;
        if (carriedHere)
        {
            at = 0; // the carried inputs, at the block's first sample
        }
        if (at >= to)
        {
            return to;
        }
        // The group at `at`: what it needs, then the switches, then the rest.
        auto end = inputCursor;
        std::size_t inputs = carriedHere ? carriedCount : 0;
        std::size_t tempos = 0;
        for (; end < stream.size() && (!isInput(stream[end]) || sampleIn(stream[end]) == at); ++end)
        {
            if (isInput(stream[end]))
            {
                (stream[end].kind == EventKind::tempo ? tempos : inputs) += 1;
            }
        }
        if (at > from && (inputCount + inputs > routerInputRoom || tempoCount + tempos > routerTempoRoom))
        {
            return at; // the piece ends before it; the next starts with it
        }
        const auto offset = at - from;
        for (const bool switches : {true, false})
        {
            for (std::size_t c = 0; carriedHere && c < carriedCount; ++c)
            {
                if ((s.carried[c].kind == sequencing::RouterInput::arpSwitch) == switches)
                {
                    addInput(s.carried[c], offset);
                }
            }
            for (auto i = inputCursor; i < end; ++i)
            {
                sequencing::RouterEvent in;
                if (isSwitch(stream[i]) == switches && routerInputOf(stream[i], offset, in))
                {
                    addInput(in, offset);
                }
            }
        }
        for (auto i = inputCursor; i < end; ++i)
        {
            if (stream[i].kind == EventKind::tempo)
            {
                addTempo(stream[i].bpm, offset);
            }
        }
        if (carriedHere)
        {
            carriedCount = 0;
            carriedHere = false;
        }
        inputCursor = end;
    }
}

void Synth::carryEmptyBlock() noexcept
{
    // The router can't take an empty block: its inputs wait for the next
    // block's first sample, the switches first; the last tempo too.
    auto& s = *scratch;
    std::size_t count = 0;
    const auto carry = [&](const sequencing::RouterEvent& in)
    {
        if (count < carriedRoom)
        {
            s.inputs[count] = in;
            s.inputs[count].offset = 0;
            ++count;
        }
        else
        {
            ++droppedCount;
        }
    };
    for (const bool switches : {true, false})
    {
        for (std::size_t c = 0; c < carriedCount; ++c)
        {
            if ((s.carried[c].kind == sequencing::RouterInput::arpSwitch) == switches)
            {
                carry(s.carried[c]);
            }
        }
        for (const auto& e : stream)
        {
            sequencing::RouterEvent in;
            if (isSwitch(e) == switches && routerInputOf(e, 0, in))
            {
                carry(in);
            }
        }
    }
    std::copy_n(s.inputs.begin(), count, s.carried.begin());
    carriedCount = count;
    for (const auto& e : stream)
    {
        if (e.kind == EventKind::tempo)
        {
            pendingTempo = e.bpm;
            hasPendingTempo = true;
        }
        else if (isArpSettingEvent(e))
        {
            applyArp(e.param, e.value, e.index);
        }
    }
}

void Synth::renderOutput(const AudioBlock& out, std::span<const EngineEvent> events, std::size_t base) noexcept
{
    const auto n = out.numSamples();
    std::size_t from = 0;
    for (const auto& ev : events)
    {
        if (ev.kind != EventKind::parameter || ev.param != Param::mainVolume)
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
