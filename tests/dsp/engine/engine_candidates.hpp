// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The engine's frame (M1.8 task 1, stage 1; docs/dsp/engine-events.md): the
// real VoiceAllocator over 16 dsp::Voices, the global ramps the voices read
// (the filter knobs, Mix A/B, Solo), every other voice knob as a setter on
// every voice, then MainVolume, StereoPeakMeter and OutputGuard, driven by
// one list of events at samples. Every candidate is a setting of one engine.
//
// The axes and their candidates (the expected recommendation first):
//
// - Split: how events split the block.
//   * everyEvent: the voices' call and the output stage end at every
//     parameter event, which takes effect at its sample (the test assemblies'
//     way, LibrarySoloEngine's);
//   * perStage: an event splits only the stages it touches, so a Main Volume
//     change doesn't split the voices;
//   * grid32: every parameter change waits for the next absolute multiple of
//     32 samples (not sample-accurate; measured for the record);
//   * blockStart: every parameter change in a block takes effect at the
//     block's start, as JUCE 9.0.5's plugin wrappers deliver them (VST3 keeps
//     each queue's last point; AU can't schedule; AUv3 ignores the time).
// - SameSample: the order at one sample.
//   * parametersFirst: every parameter at the sample, then the notes there,
//     so a note starts with the knobs it shares a sample with;
//   * notesFirst: the notes, then the parameters;
//   * listOrder: as listed.
// - NoteRoom: the fixed note buffer per allocator call.
//   * splitWhenFull: a full buffer ends the allocator's call there (the
//     allocator's output doesn't depend on its calls), so nothing is lost;
//   * dropWhenFull: the notes past the room are dropped and counted.
//
// Fixed in every candidate: notes are always at their samples; the clock is
// a 64-bit sample count from reset(); a host block longer than prepare()'s
// is processed in chunks; ScopedFlushDenormals opens process(); nothing
// allocates after prepare(). setImmediately() sets a parameter with no ramp,
// outside process() (a restored session). set() and render() are the
// caller-split form: the caller splits its block and calls the setters
// between the pieces.

#pragma once

#include <anoesis/dsp/control/lfo.hpp>
#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/denormals.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/filters/ladder_filter.hpp>
#include <anoesis/dsp/math/pitch.hpp>
#include <anoesis/dsp/modulation/source_context.hpp>
#include <anoesis/dsp/oscillators/min_blep.hpp>
#include <anoesis/dsp/oscillators/waveform.hpp>
#include <anoesis/dsp/output/main_volume.hpp>
#include <anoesis/dsp/output/output_guard.hpp>
#include <anoesis/dsp/output/peak_meter.hpp>
#include <anoesis/dsp/voice/part_solo.hpp>
#include <anoesis/dsp/voice/voice.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>
#include <anoesis/dsp/voice/voice_knobs.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace anoesis::test::engine
{

namespace dsp = anoesis::dsp;

enum class Split : std::uint8_t
{
    everyEvent,
    perStage,
    grid32,
    blockStart,
};

enum class SameSample : std::uint8_t
{
    parametersFirst,
    notesFirst,
    listOrder,
};

enum class NoteRoom : std::uint8_t
{
    splitWhenFull,
    dropWhenFull,
};

struct Settings
{
    Split split = Split::perStage; ///< the decision (2026-12-03)
    SameSample order = SameSample::parametersFirst;
    NoteRoom room = NoteRoom::splitWhenFull;
    std::size_t noteCapacity = 256; ///< notes per allocator call
    std::size_t gridSamples = 32;   ///< grid32's grid
};

/// The engine's parameters in library units. `index` selects the part (0, 1)
/// or the oscillator slot (0-3) where the parameter has one.
enum class Param : std::uint8_t
{
    // Global ramps every voice reads (VoiceKnobs).
    cutoff,           ///< part: Cutoff A/B, knob units 0-10
    resonance,        ///< part: Resonance A/B, knob units 0-10
    controlCutoff,    ///< the Filter Control's Cutoff
    controlResonance, ///< the Filter Control's Resonance
    mix,              ///< part: Mix A/B, internal units 0-15
    keytrack,         ///< the Keytrack knob, 0-10 (a value, no ramp)
    solo,             ///< Solo off (0) or on
    partSelect,       ///< Part select: index 0 or 1
    // Setters on every voice.
    slotVolume,     ///< slot: linear gain
    slotPan,        ///< slot: -1 to 1
    slotDetune,     ///< slot: semitones
    slotVoices,     ///< slot: unison voices 0-8
    slotWaveform,   ///< slot: dsp::Waveform as a number
    slotOctave,     ///< slot: octaves
    slotNote,       ///< slot: semitones
    slotFine,       ///< slot: semitones
    slotPhase,      ///< slot: degrees
    slotRetrigger,  ///< slot: off (0) or on
    slotInvert,     ///< slot: off (0) or on
    slotStereo,     ///< slot: 0-1
    ampAttack,      ///< part: seconds
    ampDecay,       ///< part: seconds
    ampSustain,     ///< part: 0-1
    ampRelease,     ///< part: seconds
    filterInput,    ///< part: dsp::FilterInput as a number
    filterBypass,   ///< part: off (0) or on
    filterResponse, ///< part: dsp::FilterResponse as a number
    filterDrive,    ///< part: linear gain
    warmDrive,      ///< off (0) or on
    masterTune,     ///< A4 in Hz
    // The allocator's settings.
    portamento,     ///< seconds
    portamentoMode, ///< 0 Normal, 1 Slide
    bendRange,      ///< semitones
    // The output stage.
    mainVolume, ///< linear gain
    count,
};

/// Which stages a parameter touches (perStage's rule).
enum class Stage : std::uint8_t
{
    voices,
    output,
};

[[nodiscard]] constexpr Stage stageOf(Param p) noexcept
{
    return p == Param::mainVolume ? Stage::output : Stage::voices;
}

enum class EventKind : std::uint8_t
{
    note,      ///< a VoiceEvent for the allocator (notes, Polyphony, Mono Legato, the bend, the pedal)
    parameter, ///< a Param at its sample
};

/// An event at a sample offset within the block it is passed with, sorted by
/// offset. An offset past the block takes effect after its last sample.
struct EngineEvent
{
    std::size_t offset = 0;
    EventKind kind = EventKind::note;
    dsp::VoiceEvent note{};
    Param param = Param::cutoff;
    std::uint8_t index = 0;
    float value = 0.0f;
};

[[nodiscard]] inline EngineEvent noteOn(std::size_t at, int key, int velocity = 100)
{
    return {
        .offset = at,
        .note = {.kind = dsp::VoiceEventKind::noteOn, .value = key, .velocity = velocity},
    };
}

[[nodiscard]] inline EngineEvent noteOff(std::size_t at, int key)
{
    return {
        .offset = at,
        .note = {.kind = dsp::VoiceEventKind::noteOff, .value = key},
    };
}

[[nodiscard]] inline EngineEvent voiceEvent(std::size_t at, dsp::VoiceEventKind kind, int value)
{
    return {
        .offset = at,
        .note = {.kind = kind, .value = value},
    };
}

[[nodiscard]] inline EngineEvent param(std::size_t at, Param p, float value, std::uint8_t index = 0)
{
    return {
        .offset = at,
        .kind = EventKind::parameter,
        .param = p,
        .index = index,
        .value = value,
    };
}

/// The prototype engine, over any voice built on dsp::Voice (EngineCandidate,
/// below, is dsp::Voice itself).
template <typename V>
class BasicEngineCandidate
{
public:
    using Voice = V;
    using Allocator = dsp::VoiceAllocator<Voice, 16>;
    static constexpr float rampSeconds = 0.01f;
    static constexpr std::size_t partCount = 2;
    static constexpr std::size_t slotCount = 4;
    /// grid32's room for changes carried into the next block.
    static constexpr std::size_t carryRoom = 1024;

    explicit BasicEngineCandidate(const dsp::MinBlepTable& table) : BasicEngineCandidate(table, Settings{}) {}

    BasicEngineCandidate(const dsp::MinBlepTable& table, const Settings& s, std::uint64_t seed = 1)
        : settings(s), allocator(std::make_unique<Allocator>(seed, table))
    {
        for (auto* r : {cutoffs.data(), &cutoffs[1], &controlCutoffRamp})
        {
            r->setRampTime(rampSeconds);
            r->setCurrentAndTarget(5.0f);
        }
        for (auto* r : {resonances.data(), &resonances[1], &controlResonanceRamp})
        {
            r->setRampTime(rampSeconds);
            r->setCurrentAndTarget(0.0f);
        }
        for (auto& r : mixRamps)
        {
            r.setRampTime(rampSeconds);
            r.setCurrentAndTarget(10.0f);
        }
    }

    [[nodiscard]] Allocator& voices() noexcept
    {
        return *allocator;
    }
    [[nodiscard]] const dsp::StereoPeakMeter& meter() const noexcept
    {
        return peakMeter;
    }
    [[nodiscard]] std::size_t guardCount() const noexcept
    {
        return guard.count();
    }
    [[nodiscard]] std::size_t dropped() const noexcept
    {
        return droppedNotes + droppedCarry;
    }
    [[nodiscard]] std::uint64_t time() const noexcept
    {
        return clock;
    }

    /// Task 3's seam: what the voices read of the modulation state, the free
    /// LFOs' global instances, and its ramps, moved on with each piece the
    /// voices render. Null (the default) is task 1's engine.
    void setSources(const dsp::modulation::SourceContext* context, std::array<dsp::Lfo, 2>* globalLfos,
                    std::span<dsp::LinearSmoother> ramps) noexcept
    {
        sources = context;
        freeLfos = globalLfos;
        stateRamps = ramps;
    }

    void prepare(const dsp::ProcessSpec& spec)
    {
        maxBlock = std::max<std::size_t>(spec.maxBlockSize, 1);
        const dsp::ProcessSpec stereo{.sampleRate = spec.sampleRate, .maxBlockSize = maxBlock, .numChannels = 2};
        for (auto* r : rampPointers())
        {
            r->prepare(stereo);
        }
        partSolo.prepare(stereo);
        allocator->prepare(stereo);
        mainVolume.prepare(stereo);
        peakMeter.prepare(stereo);
        guard.prepare(stereo);
        notes.assign(std::max<std::size_t>(settings.noteCapacity, 1), {});
        carry.assign(carryRoom, {});
        merged.assign(carryRoom + 8192, {});
        carryCount = 0;
        droppedNotes = 0;
        droppedCarry = 0;
        clock = 0;
    }

    /// Silence: every voice stopped, every ramp at its target, the clock at 0.
    void reset() noexcept
    {
        (*allocator).reset();
        for (auto* r : rampPointers())
        {
            r->reset();
        }
        partSolo.setImmediately(soloOn, selectedPart);
        mainVolume.reset();
        peakMeter.reset();
        guard.reset();
        carryCount = 0;
        clock = 0;
    }

    /// A parameter with no ramp, outside process() (a restored session).
    void setImmediately(Param p, float value, std::uint8_t index = 0) noexcept
    {
        switch (p)
        {
        case Param::cutoff:
            cutoffs[part(index)].setCurrentAndTarget(value);
            break;
        case Param::resonance:
            resonances[part(index)].setCurrentAndTarget(value);
            break;
        case Param::controlCutoff:
            controlCutoffRamp.setCurrentAndTarget(value);
            break;
        case Param::controlResonance:
            controlResonanceRamp.setCurrentAndTarget(value);
            break;
        case Param::mix:
            mixRamps[part(index)].setCurrentAndTarget(value);
            break;
        case Param::solo:
            soloOn = value > 0.5f;
            partSolo.setImmediately(soloOn, selectedPart);
            break;
        case Param::partSelect:
            selectedPart = part(index);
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

    /// A parameter now (between pieces in the caller-split form, or at its
    /// sample inside process()).
    void set(Param p, float value, std::uint8_t index = 0) noexcept
    {
        const auto s = slot(index);
        const auto k = part(index);
        switch (p)
        {
        case Param::cutoff:
            cutoffs[k].setTarget(value);
            break;
        case Param::resonance:
            resonances[k].setTarget(value);
            break;
        case Param::controlCutoff:
            controlCutoffRamp.setTarget(value);
            break;
        case Param::controlResonance:
            controlResonanceRamp.setTarget(value);
            break;
        case Param::mix:
            mixRamps[k].setTarget(value);
            break;
        case Param::keytrack:
            keytrack = value;
            break;
        case Param::solo:
            soloOn = value > 0.5f;
            partSolo.setSolo(soloOn);
            break;
        case Param::partSelect:
            selectedPart = k;
            partSolo.selectPart(k);
            break;
        case Param::slotVolume:
            each([&](Voice& v) { v.slot(s).setVolume(value); });
            break;
        case Param::slotPan:
            each([&](Voice& v) { v.slot(s).setPan(value); });
            break;
        case Param::slotDetune:
            each([&](Voice& v) { v.slot(s).setDetune(value); });
            break;
        case Param::slotVoices:
            each([&](Voice& v) { v.slot(s).setVoices(static_cast<int>(value)); });
            break;
        case Param::slotWaveform:
            each([&](Voice& v) { v.slot(s).setWaveform(static_cast<dsp::Waveform>(static_cast<int>(value))); });
            break;
        case Param::slotOctave:
            tunings[s].octaves = static_cast<int>(value);
            each([&](Voice& v) { v.slot(s).setTuning(tunings[s]); });
            break;
        case Param::slotNote:
            tunings[s].semitones = static_cast<int>(value);
            each([&](Voice& v) { v.slot(s).setTuning(tunings[s]); });
            break;
        case Param::slotFine:
            tunings[s].fine = value;
            each([&](Voice& v) { v.slot(s).setTuning(tunings[s]); });
            break;
        case Param::slotPhase:
            each([&](Voice& v) { v.slot(s).setPhaseDegrees(value); });
            break;
        case Param::slotRetrigger:
            each([&](Voice& v) { v.slot(s).setRetrigger(value > 0.5f); });
            break;
        case Param::slotInvert:
            each([&](Voice& v) { v.slot(s).setInverted(value > 0.5f); });
            break;
        case Param::slotStereo:
            each([&](Voice& v) { v.slot(s).setStereo(value); });
            break;
        case Param::ampAttack:
            each([&](Voice& v) { v.envelope(k).setAttack(value); });
            break;
        case Param::ampDecay:
            each([&](Voice& v) { v.envelope(k).setDecay(value); });
            break;
        case Param::ampSustain:
            each([&](Voice& v) { v.envelope(k).setSustain(value); });
            break;
        case Param::ampRelease:
            each([&](Voice& v) { v.envelope(k).setRelease(value); });
            break;
        case Param::filterInput:
            each([&](Voice& v) { v.setFilterInput(k, static_cast<dsp::FilterInput>(static_cast<int>(value))); });
            break;
        case Param::filterBypass:
            each([&](Voice& v) { v.setFilterBypassed(k, value > 0.5f); });
            break;
        case Param::filterResponse:
            each([&](Voice& v) { v.setFilterResponse(k, static_cast<dsp::FilterResponse>(static_cast<int>(value))); });
            break;
        case Param::filterDrive:
            each([&](Voice& v) { v.setFilterDrive(k, value); });
            break;
        case Param::warmDrive:
            each([&](Voice& v) { v.setWarm(value > 0.5f); });
            break;
        case Param::masterTune:
            each([&](Voice& v) { v.setMasterTune(value); });
            break;
        case Param::portamento:
            allocator->setPortamento(value);
            break;
        case Param::portamentoMode:
            allocator->setPortamentoMode(value > 0.5f ? dsp::PortamentoMode::slide : dsp::PortamentoMode::normal);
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

    /// The caller-split form: one piece, its notes' offsets within it. The
    /// output is written, not added to.
    void render(const dsp::AudioBlock& piece, std::span<const dsp::VoiceEvent> pieceNotes) noexcept
    {
        const dsp::ScopedFlushDenormals noDenormals;
        piece.clear();
        renderVoices(piece, pieceNotes);
        outputStage(piece);
    }

    /// One host block and its events, sorted by offset. The output is
    /// written, not added to.
    void process(const dsp::AudioBlock& out, std::span<const EngineEvent> events) noexcept
    {
        const dsp::ScopedFlushDenormals noDenormals;
        const auto n = out.numSamples();
        std::size_t e = 0;
        for (std::size_t start = 0; start < n || (start == 0 && n == 0); start += maxBlock)
        {
            const auto length = std::min(maxBlock, n - start);
            const auto last = start + length >= n;
            const auto first = e;
            while (e < events.size() && (last || events[e].offset < start + length))
            {
                ++e;
            }
            processChunk(out.subBlock(start, length), events.subspan(first, e - first), start);
            if (n == 0)
            {
                break;
            }
        }
    }

private:
    [[nodiscard]] static std::size_t part(std::uint8_t index) noexcept
    {
        return std::min<std::size_t>(index, partCount - 1);
    }
    [[nodiscard]] static std::size_t slot(std::uint8_t index) noexcept
    {
        return std::min<std::size_t>(index, slotCount - 1);
    }

    template <typename F>
    void each(const F& f) noexcept
    {
        allocator->forEachVoice(f);
    }

    [[nodiscard]] std::array<dsp::LinearSmoother*, 8> rampPointers() noexcept
    {
        return {
            cutoffs.data(),     &cutoffs[1],           resonances.data(), &resonances[1],
            &controlCutoffRamp, &controlResonanceRamp, mixRamps.data(),   &mixRamps[1],
        };
    }

    [[nodiscard]] dsp::VoiceKnobs knobs() const noexcept
    {
        dsp::VoiceKnobs k;
        k.cutoff = {cutoffs.data(), &cutoffs[1]};
        k.resonance = {resonances.data(), &resonances[1]};
        k.controlCutoff = &controlCutoffRamp;
        k.controlResonance = &controlResonanceRamp;
        k.keytrack = keytrack;
        k.mix = {
            mixRamps.data(),
            &mixRamps[1],
        };
        k.solo = partSolo.gains();
        k.time = clock;
        k.sources = sources;
        return k;
    }

    /// The voices over one piece, its notes within it; the ramps move on.
    /// A full note buffer ends the allocator's call at the note that didn't
    /// fit (splitWhenFull), or drops the rest (dropWhenFull).
    void renderVoices(const dsp::AudioBlock& piece, std::span<const dsp::VoiceEvent> pieceNotes) noexcept
    {
        const auto n = piece.numSamples();
        std::size_t from = 0;
        std::size_t k = 0;
        do
        {
            std::size_t count = 0;
            std::size_t to = n;
            while (k < pieceNotes.size())
            {
                const auto at = std::min(pieceNotes[k].offset, n);
                if (count == notes.size())
                {
                    if (settings.room == NoteRoom::dropWhenFull)
                    {
                        droppedNotes += pieceNotes.size() - k;
                        k = pieceNotes.size();
                        break;
                    }
                    if (at > from)
                    {
                        to = at;
                        break;
                    }
                    // A full buffer at one sample: hand it over without audio.
                    allocator->process(piece.subBlock(from, 0), std::span{notes}.first(count), knobs());
                    count = 0;
                    continue;
                }
                notes[count] = pieceNotes[k];
                notes[count].offset = at - from;
                ++count;
                ++k;
            }
            const auto length = to - from;
            allocator->process(piece.subBlock(from, length), std::span{notes}.first(count), knobs());
            advance(length);
            from = to;
        } while (from < n);
    }

    void advance(std::size_t length) noexcept
    {
        for (auto* r : rampPointers())
        {
            r->skip(length);
        }
        partSolo.skip(length);
        clock += length;
        for (auto& r : stateRamps)
        {
            r.skip(length);
        }
        for (std::size_t done = 0; freeLfos != nullptr && done < length; done += lfoScratch.size())
        {
            for (auto& l : *freeLfos)
            {
                l.process(std::span{lfoScratch}.first(std::min(length - done, lfoScratch.size())));
            }
        }
    }

    void outputStage(const dsp::AudioBlock& piece) noexcept
    {
        mainVolume.process(piece);
        peakMeter.process(piece);
        guard.process(piece);
    }

    /// The events at one sample, from `e`, in the decided order: the
    /// parameters applied (those of `stage` only, when given), the notes
    /// gathered into `pending` with offset 0 (notesFirst hands them over
    /// first). Returns the index past them.
    std::size_t atSample(std::span<const EngineEvent> events, std::size_t e, std::size_t at, std::size_t n,
                         const dsp::AudioBlock& out, std::vector<dsp::VoiceEvent>& pending, std::size_t& pendingCount,
                         bool voicesOnly) noexcept
    {
        std::size_t end = e;
        while (end < events.size() && std::min(events[end].offset, n) == at)
        {
            ++end;
        }
        const auto handOver = [&]
        {
            if (pendingCount > 0)
            {
                renderVoicesNoAudio(out, at, std::span{pending}.first(pendingCount));
                pendingCount = 0;
            }
        };
        const auto apply = [&](const EngineEvent& ev)
        {
            if (!voicesOnly || stageOf(ev.param) == Stage::voices)
            {
                set(ev.param, ev.value, ev.index);
            }
        };
        const auto gather = [&](const EngineEvent& ev)
        {
            if (pendingCount < pending.size())
            {
                pending[pendingCount] = ev.note;
                pending[pendingCount].offset = 0;
                ++pendingCount;
            }
            else
            {
                handOver();
                pending[0] = ev.note;
                pending[0].offset = 0;
                pendingCount = 1;
            }
        };
        switch (settings.order)
        {
        case SameSample::parametersFirst:
            for (std::size_t i = e; i < end; ++i)
            {
                if (events[i].kind == EventKind::parameter)
                {
                    apply(events[i]);
                }
            }
            for (std::size_t i = e; i < end; ++i)
            {
                if (events[i].kind == EventKind::note)
                {
                    gather(events[i]);
                }
            }
            break;
        case SameSample::notesFirst:
            for (std::size_t i = e; i < end; ++i)
            {
                if (events[i].kind == EventKind::note)
                {
                    gather(events[i]);
                }
            }
            handOver();
            for (std::size_t i = e; i < end; ++i)
            {
                if (events[i].kind == EventKind::parameter)
                {
                    apply(events[i]);
                }
            }
            break;
        case SameSample::listOrder:
            for (std::size_t i = e; i < end; ++i)
            {
                if (events[i].kind == EventKind::note)
                {
                    gather(events[i]);
                }
                else
                {
                    handOver();
                    apply(events[i]);
                }
            }
            break;
        }
        return end;
    }

    void renderVoicesNoAudio(const dsp::AudioBlock& out, std::size_t at,
                             std::span<const dsp::VoiceEvent> those) noexcept
    {
        allocator->process(out.subBlock(at, 0), those, knobs());
    }

    /// everyEvent (and, given voicesOnly, perStage's voice pass): the block
    /// split at each parameter event, the notes between passed with the
    /// pieces.
    void splitAtEvents(const dsp::AudioBlock& out, std::span<const EngineEvent> events, bool voicesOnly) noexcept
    {
        const auto n = out.numSamples();
        std::size_t from = 0;
        std::size_t e = 0;
        std::size_t pendingCount = 0;
        auto& pending = pendingNotes;
        while (true)
        {
            // The events at `from`: parameters applied, notes pending.
            while (e < events.size() && std::min(events[e].offset, n) == from)
            {
                e = atSample(events, e, from, n, out, pending, pendingCount, voicesOnly);
            }
            if (from >= n)
            {
                break;
            }
            // The notes up to the next event that splits.
            std::size_t to = n;
            while (e < events.size())
            {
                const auto& ev = events[e];
                const auto at = std::min(ev.offset, n);
                const bool isParameter = ev.kind == EventKind::parameter;
                const bool splits = isParameter && (!voicesOnly || stageOf(ev.param) == Stage::voices);
                if (splits || at >= n)
                {
                    to = at;
                    break;
                }
                if (isParameter)
                {
                    ++e; // the output stage's, in perStage's voice pass
                    continue;
                }
                // parametersFirst: a note listed before a parameter that
                // splits at its sample waits for it (found in stage 2: the
                // note went into the piece before, so its order showed).
                if (settings.order == SameSample::parametersFirst && splitFollows(events, e, at, n, voicesOnly))
                {
                    to = at;
                    break;
                }
                if (pendingCount == pending.size())
                {
                    to = at; // the piece buffer is full: split here
                    break;
                }
                pending[pendingCount] = ev.note;
                pending[pendingCount].offset = at - from;
                ++pendingCount;
                ++e;
            }
            const auto piece = out.subBlock(from, to - from);
            renderVoices(piece, std::span{pending}.first(pendingCount));
            pendingCount = 0;
            if (!voicesOnly)
            {
                outputStage(piece);
            }
            from = to;
        }
        if (pendingCount > 0)
        {
            renderVoicesNoAudio(out, n, std::span{pending}.first(pendingCount));
        }
    }

    /// Whether a parameter that splits this pass comes at `at`, from `e` on.
    [[nodiscard]] static bool splitFollows(std::span<const EngineEvent> events, std::size_t e, std::size_t at,
                                           std::size_t n, bool voicesOnly) noexcept
    {
        for (; e < events.size() && std::min(events[e].offset, n) == at; ++e)
        {
            const auto& ev = events[e];
            if (ev.kind == EventKind::parameter && (!voicesOnly || stageOf(ev.param) == Stage::voices))
            {
                return true;
            }
        }
        return false;
    }

    /// perStage's output pass: Main Volume's events split only the output
    /// stage.
    void outputAtEvents(const dsp::AudioBlock& out, std::span<const EngineEvent> events) noexcept
    {
        const auto n = out.numSamples();
        std::size_t from = 0;
        for (const auto& ev : events)
        {
            if (ev.kind != EventKind::parameter || stageOf(ev.param) != Stage::output)
            {
                continue;
            }
            const auto at = std::min(ev.offset, n);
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

    /// grid32 and blockStart: the parameter events moved (and carried into
    /// the next block when past this one), merged with the notes, sorted.
    std::span<const EngineEvent> moved(std::span<const EngineEvent> events, std::size_t n) noexcept
    {
        std::size_t count = 0;
        const auto push = [&](const EngineEvent& ev)
        {
            if (count < merged.size())
            {
                merged[count] = ev;
                ++count;
            }
            else
            {
                ++droppedCarry;
            }
        };
        // The changes carried from earlier blocks: those still past this one
        // are carried on.
        std::size_t kept = 0;
        for (std::size_t i = 0; i < carryCount; ++i)
        {
            if (carry[i].offset >= n && n > 0)
            {
                carry[kept] = carry[i];
                carry[kept].offset -= n;
                ++kept;
            }
            else
            {
                push(carry[i]);
            }
        }
        carryCount = kept;
        for (const auto& ev : events)
        {
            auto m = ev;
            if (ev.kind == EventKind::parameter)
            {
                if (settings.split == Split::blockStart)
                {
                    m.offset = 0;
                }
                else
                {
                    const auto g = static_cast<std::uint64_t>(settings.gridSamples);
                    const auto absolute = clock + std::min(ev.offset, n);
                    const auto onGrid = ((absolute + g - 1) / g) * g;
                    m.offset = static_cast<std::size_t>(onGrid - clock);
                    if (m.offset >= n && n > 0)
                    {
                        if (carryCount < carry.size())
                        {
                            m.offset -= n;
                            carry[carryCount] = m;
                            ++carryCount;
                        }
                        else
                        {
                            ++droppedCarry;
                        }
                        continue;
                    }
                }
            }
            push(m);
        }
        // Stable by offset, so the list's order is kept at a sample: an
        // insertion sort, which doesn't allocate (the lists are short).
        for (std::size_t i = 1; i < count; ++i)
        {
            const auto x = merged[i];
            std::size_t j = i;
            while (j > 0 && merged[j - 1].offset > x.offset)
            {
                merged[j] = merged[j - 1];
                --j;
            }
            merged[j] = x;
        }
        return std::span<const EngineEvent>{merged}.first(count);
    }

    void processChunk(const dsp::AudioBlock& out, std::span<const EngineEvent> events, std::size_t start) noexcept
    {
        // Offsets relative to this chunk.
        const auto n = out.numSamples();
        std::size_t count = 0;
        for (const auto& ev : events)
        {
            if (count < chunkEvents.size())
            {
                chunkEvents[count] = ev;
                chunkEvents[count].offset = ev.offset - std::min(ev.offset, start);
                ++count;
            }
            else
            {
                ++droppedCarry;
            }
        }
        const auto list = std::span<const EngineEvent>{chunkEvents}.first(count);
        out.clear();
        switch (settings.split)
        {
        case Split::everyEvent:
            splitAtEvents(out, list, false);
            break;
        case Split::perStage:
            splitAtEvents(out, list, true);
            outputAtEvents(out, list);
            break;
        case Split::grid32:
        case Split::blockStart:
            splitAtEvents(out, moved(list, n), false);
            break;
        }
    }

    Settings settings;
    std::unique_ptr<Allocator> allocator;
    std::array<dsp::LinearSmoother, partCount> cutoffs{};
    std::array<dsp::LinearSmoother, partCount> resonances{};
    dsp::LinearSmoother controlCutoffRamp;
    dsp::LinearSmoother controlResonanceRamp;
    std::array<dsp::LinearSmoother, partCount> mixRamps{};
    float keytrack = 0.0f;
    dsp::PartSolo partSolo;
    bool soloOn = false;
    std::size_t selectedPart = 0;
    std::array<dsp::Tuning, slotCount> tunings{};
    dsp::MainVolume mainVolume;
    dsp::StereoPeakMeter peakMeter;
    dsp::OutputGuard guard;
    std::vector<dsp::VoiceEvent> notes;
    std::vector<dsp::VoiceEvent> pendingNotes = std::vector<dsp::VoiceEvent>(4096);
    std::vector<EngineEvent> chunkEvents = std::vector<EngineEvent>(8192);
    std::vector<EngineEvent> carry;
    std::vector<EngineEvent> merged;
    std::size_t carryCount = 0;
    std::size_t droppedNotes = 0;
    std::size_t droppedCarry = 0;
    std::size_t maxBlock = 4096;
    std::uint64_t clock = 0;

    const dsp::modulation::SourceContext* sources = nullptr;
    std::array<dsp::Lfo, 2>* freeLfos = nullptr;
    std::span<dsp::LinearSmoother> stateRamps;
    std::array<float, 512> lfoScratch{};
};

using EngineCandidate = BasicEngineCandidate<dsp::Voice<>>;

} // namespace anoesis::test::engine
