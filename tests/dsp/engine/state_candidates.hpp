// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The engine's modulation state (M1.8 task 3, stage 1; docs/dsp/
// engine-modulation.md): the modulation::Patch, the mod wheel's and channel
// pressure's ramps, the free LFOs' global instances, the mod envelopes' and
// LFOs' knobs and tempo sync, around task 2's engine. Every candidate is a
// setting.
//
// The library's Synth doesn't pass its voices a SourceContext, and stage 1
// changes nothing in libs/dsp, so the voices run in task 1's frame
// (BasicEngineCandidate, which renders as the Synth to the bit) with task 2's
// MIDI (BasicMidiEngine) in front of it. With no modulation the whole is the
// library's Synth, to the bit (tested), and it calls none of the Synth's
// code, so a stubbed Synth can't silence it.
//
// Each voice is the library's dsp::Voice, given its own SourceContext
// (StateVoice): its note's channel's controllers, and the knobs as they stand
// at its own grid points.
//
// The axes and their candidates:
//
// - Knob, for the mod envelopes' knobs, LFO Rate, LFO Gain and LFO Offset:
//   * step: the new value from each voice's next grid point (today);
//   * ramp: a global 10 ms ramp read at the voice's grid points: an
//     envelope's and Rate at the point, Gain and Offset for the segment's
//     end, so each runs linearly between its points.
// - Controllers (CC 1, channel pressure, CC 121):
//   * perChannel: a ramp per MIDI channel, each voice reading its note's;
//   * global: one ramp, set from every channel.
// - Crossing, a sounding voice taken to another channel (a steal, a legato
//   note), whose controllers stand elsewhere:
//   * glide: from the old channel's values to the new one's over 5 ms;
//   * step.
// - Splits: where a controller's value (the wheel, pressure, Step Velocity)
//   ends the voices' call, so that none reads it early:
//   * whileRead: while a route reads the source, and until every voice has
//     finished crossfading off a route that did;
//   * whilePatched: only while the patch has such a route;
//   * always.
// - PatchAt: atSample, or blockStart (the host block's).
// - SyncedRate, what LFO Rate's modulation does to a synced LFO:
//   * scaled: the note's exact increment times the Rate law's ratio;
//   * listed: the sum moves along the note values.
// - FreeRate, a free LFO's voices after a Rate or Waveform change:
//   * recopied: copied from the global instance again at the voice's next
//     grid point, unless a route has modulated the LFO's Rate;
//   * own: the voice's copy takes the knob at its grid point (today).

#pragma once

#include "engine_candidates.hpp"
#include "midi_candidates.hpp"
#include "voice_internals.hpp"

#include <anoesis/dsp/control/host_tempo.hpp>
#include <anoesis/dsp/control/lfo.hpp>
#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/modulation/controller_ramp.hpp>
#include <anoesis/dsp/modulation/registry.hpp>
#include <anoesis/dsp/modulation/route_compiler.hpp>
#include <anoesis/dsp/modulation/routing.hpp>
#include <anoesis/dsp/modulation/source_context.hpp>
#include <anoesis/dsp/oscillators/min_blep.hpp>
#include <anoesis/dsp/voice/pitch_bend.hpp>
#include <anoesis/dsp/voice/voice.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>
#include <anoesis/dsp/voice/voice_knobs.hpp>

#include <anoesis/test/buffer.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace anoesis::test::state
{

namespace dsp = anoesis::dsp;
namespace lib = anoesis::dsp::engine;
namespace mod = anoesis::dsp::modulation;
namespace midi = anoesis::test::midi;

enum class Knob : std::uint8_t
{
    step,
    ramp,
};

enum class Controllers : std::uint8_t
{
    perChannel,
    global,
};

enum class Crossing : std::uint8_t
{
    glide,
    step,
};

enum class Splits : std::uint8_t
{
    whileRead,
    whilePatched,
    always,
};

enum class PatchAt : std::uint8_t
{
    atSample,
    blockStart,
};

enum class SyncedRate : std::uint8_t
{
    scaled,
    listed,
};

enum class FreeRate : std::uint8_t
{
    recopied,
    own,
};

struct Settings
{
    Knob envelopes = Knob::step;
    Knob rate = Knob::step;
    Knob gain = Knob::ramp;
    Knob offset = Knob::ramp;
    Controllers controllers = Controllers::perChannel;
    Crossing crossing = Crossing::glide;
    Splits splits = Splits::whileRead;
    PatchAt patchAt = PatchAt::atSample;
    SyncedRate syncedRate = SyncedRate::scaled;
    FreeRate freeRate = FreeRate::recopied;
};

/// The knobs of the mod envelopes and the LFOs, in library units; `index` is
/// the envelope or the LFO.
enum class StateKnob : std::uint8_t
{
    attack,    ///< seconds
    decay,     ///< seconds
    sustain,   ///< 0-1
    release,   ///< seconds
    rate,      ///< 0-10
    gain,      ///< 0-10
    offset,    ///< -10 to 10
    waveform,  ///< dsp::LfoWaveform as a number
    free,      ///< off (0) or on
    syncValue, ///< an index into dsp::syncNoteValues
    sync,      ///< the Sync button: off (0) or on, both LFOs
};

/// The knobs with a ramp: the first seven, for each of two.
inline constexpr std::size_t rampedKnobs = 7;

enum class StateKind : std::uint8_t
{
    input, ///< one of task 2's inputs
    slot,  ///< a modulation slot
    patch, ///< all 16 at once (a preset)
    knob,
};

struct StateIn
{
    std::size_t offset = 0;
    StateKind kind = StateKind::input;
    midi::In in{};
    StateKnob knob = StateKnob::rate;
    std::uint8_t index = 0; ///< the slot, the envelope or the LFO
    float value = 0.0f;
    mod::Slot slot{};
    const mod::Slots* all = nullptr;
};

inline constexpr std::size_t channelCount = 16;

/// The engine's state as StateVoice reads it; the voices' own SourceContexts
/// are made from it.
struct StateContext : mod::SourceContext
{
    Settings settings;
    std::array<mod::ControllerRamp, channelCount> wheels{};
    std::array<mod::ControllerRamp, channelCount> pressures{};
    std::array<const mod::ControllerRamp*, channelCount> stepVelocities{};
    /// Channel 0's bend: the allocator gives each voice its channel's, from
    /// an array, so the distance from this one is the voice's channel.
    const dsp::PitchBend* firstBend = nullptr;
    const dsp::PitchBend** probe = nullptr; ///< set: a note-on only records its bend
    std::array<dsp::LinearSmoother, 2 * rampedKnobs> ramps{};
    std::array<bool, 2> synced{}; ///< Sync on and Free off
    std::array<std::uint64_t, 2> increments{};
    std::array<std::size_t, 2> syncValues{};
    std::array<std::uint32_t, 2> freeVersion{}; ///< bumped at a Rate or Waveform change
    double bpm = 120.0;
    double sampleRate = 48000.0;

    [[nodiscard]] const dsp::LinearSmoother& ramp(StateKnob k, std::size_t which) const noexcept
    {
        return ramps[(which * rampedKnobs) + static_cast<std::size_t>(k)];
    }
};

// The classes below wrap the library's by name, as the engine calls them
// (templates, so nothing is called through a base).
// NOLINTBEGIN(bugprone-derived-method-shadowing-base-method)

/// The library's voice with its own view of the state.
class StateVoice : public dsp::Voice<>
{
public:
    using Base = dsp::Voice<>;
    using Base::Base;
    static constexpr std::size_t segment = gridSamples;

    void noteOn(float note, const dsp::VoiceKnobs& knobs, const dsp::NoteStart& start = {}) noexcept
    {
        const auto* state = stateOf(knobs);
        if (state == nullptr)
        {
            Base::noteOn(note, knobs, start);
            return;
        }
        if (state->probe != nullptr)
        {
            *state->probe = knobs.bend;
            return;
        }
        const bool sounding = isActive();
        Base::noteOn(note, view(*state, knobs, 0), start);
        const auto inside = internalsOf(*this);
        for (std::size_t k = 0; k < 2; ++k)
        {
            if (!sounding)
            {
                inStep[k] = state->lfos[k].free;
                keepInStep(*state, inside, k);
            }
            else if (isLive(inside, k) && !state->lfos[k].free)
            {
                inStep[k] = false; // retriggered
            }
        }
        if (!sounding)
        {
            freeSeen = state->freeVersion;
            syncLfos(*state);
        }
    }

    void legatoNoteOn(float note, const dsp::VoiceKnobs& knobs, const dsp::NoteStart& start) noexcept
    {
        const auto* state = stateOf(knobs);
        if (state == nullptr)
        {
            Base::legatoNoteOn(note, knobs, start);
            return;
        }
        if (!isActive())
        {
            noteOn(note, knobs, start);
            return;
        }
        Base::legatoNoteOn(note, view(*state, knobs, 0), start);
    }

    void process(const dsp::AudioBlock& out, const dsp::VoiceKnobs& knobs) noexcept
    {
        const auto* state = stateOf(knobs);
        if (state == nullptr)
        {
            Base::process(out, knobs);
            return;
        }
        auto inside = internalsOf(*this);
        for (std::size_t done = 0; done < out.numSamples();)
        {
            const auto position = inside.gridPosition;
            auto length = std::min(out.numSamples() - done, segment - position);
            if (position == 0 && knobs.time + done >= bridgedAt + bridges[0].rampSamples())
            {
                bridging = {};
            }
            const auto here = view(*state, knobs, done);
            if (position == 0)
            {
                takeOffsets(*state, knobs, done);
                recopyFree(*state, knobs, done, inside);
                if (!inside.segmentBegun && (state->synced[0] || state->synced[1]))
                {
                    length = 1; // the segment begins: its first sample doesn't depend on the rate
                }
            }
            if (offsetMoves())
            {
                length = 1;
                setOffsets(inside, position);
            }
            const bool begins = position == 0 && !inside.segmentBegun;
            const std::array wasLive{isLive(inside, 0), isLive(inside, 1)};
            Base::process(out.subBlock(done, length), here);
            if (begins)
            {
                for (std::size_t k = 0; k < 2; ++k)
                {
                    inStep[k] = wasLive[k] || !isLive(inside, k) ? inStep[k] : state->lfos[k].free; // a late start
                    keepInStep(*state, inside, k);
                }
                syncLfos(*state);
            }
            done += length;
        }
    }

    /// LFO k's phase, 2^64 per cycle, where the segment's end stands.
    [[nodiscard]] std::uint64_t lfoPhase(std::size_t k) noexcept
    {
        return internalsOf(*this).lfos[k].phase();
    }

private:
    /// The engine's contexts are StateContexts (or null).
    [[nodiscard]] static const StateContext* stateOf(const dsp::VoiceKnobs& knobs) noexcept
    {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
        return static_cast<const StateContext*>(knobs.sources);
    }

    /// The voice's knobs with its own context, at `done` samples into the
    /// call: its channel's controllers, and the knobs at its grid point.
    [[nodiscard]] dsp::VoiceKnobs view(const StateContext& s, const dsp::VoiceKnobs& knobs, std::size_t done) noexcept
    {
        auto k = knobs.advanced(done);
        const mod::SourceContext& shared = s;
        own = shared;
        const auto channel = knobs.bend != nullptr && s.firstBend != nullptr
                                 ? static_cast<std::size_t>(knobs.bend - s.firstBend) % channelCount
                                 : std::size_t{0};
        const auto c = s.settings.controllers == Controllers::perChannel ? channel : std::size_t{0};
        own.modWheel = &s.wheels[c];
        own.aftertouch = &s.pressures[c];
        own.stepVelocity = s.stepVelocities[channel];
        cross(s, c, channel, k.time);
        const auto at = [&](StateKnob knob, std::size_t which, std::size_t ahead)
        {
            return s.ramp(knob, which).valueAfter(k.offset + ahead);
        };
        for (std::size_t w = 0; w < 2; ++w)
        {
            if (s.settings.envelopes == Knob::ramp)
            {
                own.modEnvelopes[w] = {
                    .attack = at(StateKnob::attack, w, 0),
                    .decay = at(StateKnob::decay, w, 0),
                    .sustain = at(StateKnob::sustain, w, 0),
                    .release = at(StateKnob::release, w, 0),
                };
            }
            auto& l = own.lfos[w];
            if (s.settings.rate == Knob::ramp)
            {
                l.rate = at(StateKnob::rate, w, 0);
            }
            if (s.settings.gain == Knob::ramp)
            {
                l.gain = at(StateKnob::gain, w, segment);
            }
            if (s.settings.offset == Knob::ramp)
            {
                l.offset = at(StateKnob::offset, w, 0);
            }
            if (s.synced[w])
            {
                // Close to the synced rate, so what the voice takes from the
                // wave it renders first (its bound) is close too.
                const auto hz = std::ldexp(static_cast<double>(s.increments[w]), -64) * s.sampleRate;
                l.rate = static_cast<float>(10.0 * std::log2(std::max(hz, 0.1) / 0.1) / std::log2(1000.0));
            }
        }
        k.sources = &own;
        return k;
    }

    /// A sounding voice's controllers when its channel changes: from where
    /// the old channel's stand to the new one's, until the first grid point
    /// after the ramp (in process()).
    void cross(const StateContext& s, std::size_t c, std::size_t channel, std::uint64_t time) noexcept
    {
        const std::array now{own.modWheel, own.aftertouch, own.stepVelocity};
        const bool moves = isActive() && channel != lastChannel && time >= bridges[0].rampSamples();
        if (moves && s.settings.crossing == Crossing::glide)
        {
            const std::array before{
                &s.wheels[lastController],
                &s.pressures[lastController],
                s.stepVelocities[lastChannel],
            };
            const auto inside = internalsOf(*this);
            for (std::size_t i = 0; i < bridges.size(); ++i)
            {
                const auto source =
                    std::array{mod::Source::modWheel, mod::Source::aftertouch, mod::Source::stepVelocity}[i];
                const bool read = inside.compiler.routes().uses(source) ||
                                  (inside.fading && inside.fadeFrom.uses(source)); // only what the voice reads glides
                const float from = bridging[i] ? bridges[i].valueAt(time) : before[i]->valueAt(time);
                bridging[i] = read;
                bridges[i].prepare(s.sampleRate);
                bridges[i].set(0, from);
                bridges[i].set(time, now[i]->valueAt(time));
            }
            bridgedAt = time;
        }
        else if (!isActive())
        {
            bridging = {};
        }
        lastChannel = channel;
        lastController = c;
        own.modWheel = bridging[0] ? bridges.data() : own.modWheel;
        own.aftertouch = bridging[1] ? &bridges[1] : own.aftertouch;
        own.stepVelocity = bridging[2] ? &bridges[2] : own.stepVelocity;
    }

    /// Offset's ends over the segment that starts here.
    void takeOffsets(const StateContext& s, const dsp::VoiceKnobs& knobs, std::size_t done) noexcept
    {
        for (std::size_t w = 0; w < 2; ++w)
        {
            const auto& r = s.ramp(StateKnob::offset, w);
            const bool ramped = s.settings.offset == Knob::ramp;
            const auto at = knobs.offset + done;
            offsetBefore[w] = std::clamp(r.valueAfter(at), -10.0f, 10.0f) / 10.0f;
            const float end = std::clamp(r.valueAfter(at + segment), -10.0f, 10.0f) / 10.0f;
            offsetEnd[w] = ramped ? end : offsetBefore[w];
        }
    }
    [[nodiscard]] bool offsetMoves() const noexcept
    {
        const auto moves = [&](std::size_t w)
        {
            return std::bit_cast<std::uint32_t>(offsetBefore[w]) != std::bit_cast<std::uint32_t>(offsetEnd[w]);
        };
        return moves(0) || moves(1);
    }
    void setOffsets(VoiceInternals& inside, std::size_t position) const noexcept
    {
        const float t = static_cast<float>(position) / static_cast<float>(segment);
        for (std::size_t w = 0; w < 2 && position > 0; ++w)
        {
            inside.lfoOffsetNow[w] = offsetBefore[w] + ((offsetEnd[w] - offsetBefore[w]) * t);
            inside.lfoOffsetBefore[w] = inside.lfoOffsetNow[w];
        }
    }

    [[nodiscard]] static bool isLive(const VoiceInternals& inside, std::size_t k) noexcept
    {
        return inside.live[static_cast<std::size_t>(k == 0 ? mod::Source::lfo1 : mod::Source::lfo2)];
    }

    /// The segment just begun, rendered again at the synced rate.
    void syncLfos(const StateContext& s) noexcept
    {
        auto inside = internalsOf(*this);
        for (std::size_t k = 0; k < 2; ++k)
        {
            if (!s.synced[k] || !isLive(inside, k))
            {
                continue;
            }
            const float sum = inside.gridSums.at(mod::Target::lfoRate, k);
            auto increment = s.increments[k];
            if (sum > 0.0f || sum < 0.0f)
            {
                increment = s.settings.syncedRate == SyncedRate::scaled ? scaledIncrement(increment, sum)
                                                                        : listedIncrement(s, k, sum);
            }
            auto& lfo = inside.lfos[k];
            lfo = inside.lfoAtSegmentStart[k];
            lfo.setPhaseIncrement(increment);
            inside.lfoAtSegmentStart[k] = lfo;
            lfo.process(inside.lfoWave[k]);
        }
    }

public:
    /// The note's increment times the Rate law's ratio for `sum` knob units,
    /// held to +-10; at most half a cycle a sample.
    [[nodiscard]] static std::uint64_t scaledIncrement(std::uint64_t increment, float sum) noexcept
    {
        const double ratio = std::exp2(static_cast<double>(std::clamp(sum, -10.0f, 10.0f)) * 0.9965784285);
        const double scaled = std::min(static_cast<double>(increment) * ratio, std::ldexp(1.0, 63));
        return static_cast<std::uint64_t>(std::round(scaled));
    }
    /// The note value the sum moves to: the list's 30 over the knob's 10.
    [[nodiscard]] static std::uint64_t listedIncrement(const StateContext& s, std::size_t k, float sum) noexcept
    {
        const auto last = static_cast<double>(dsp::syncNoteValues.size() - 1);
        const double moved = static_cast<double>(s.syncValues[k]) + (static_cast<double>(sum) * last / 10.0);
        const auto index = static_cast<std::size_t>(std::round(std::clamp(moved, 0.0, last)));
        return dsp::notePhaseIncrement(dsp::syncNoteValues[index], s.bpm, s.sampleRate);
    }

private:
    /// A rate of its own (modulated), or no longer Free: the phase is the
    /// voice's own from then on (M1.5).
    void keepInStep(const StateContext& s, const VoiceInternals& inside, std::size_t k) noexcept
    {
        const float sum = inside.gridSums.at(mod::Target::lfoRate, k);
        inStep[k] = inStep[k] && s.lfos[k].free && !mod::movesTarget(sum);
    }

    /// recopied: a free LFO whose global instance's knobs changed is copied
    /// from it again at the grid point.
    void recopyFree(const StateContext& s, const dsp::VoiceKnobs& knobs, std::size_t done,
                    VoiceInternals& inside) noexcept
    {
        for (std::size_t k = 0; k < 2; ++k)
        {
            if (freeSeen[k] == s.freeVersion[k])
            {
                continue;
            }
            freeSeen[k] = s.freeVersion[k];
            if (s.settings.freeRate == FreeRate::own || !s.lfos[k].free || !isLive(inside, k) || !inStep[k] ||
                inside.segmentBegun)
            {
                continue;
            }
            inside.lfos[k] = (*s.freeLfos)[k];
            std::array<float, segment> scratch{};
            for (auto ahead = knobs.offset + done; ahead > 0;)
            {
                const auto m = std::min(ahead, scratch.size());
                inside.lfos[k].process(std::span{scratch}.first(m));
                ahead -= m;
            }
        }
    }

    mod::SourceContext own;
    std::array<float, 2> offsetBefore{};
    std::array<float, 2> offsetEnd{};
    std::array<std::uint32_t, 2> freeSeen{};
    std::array<mod::ControllerRamp, 3> bridges{};
    std::uint64_t bridgedAt = 0;
    std::size_t lastChannel = 0;
    std::size_t lastController = 0;
    std::array<bool, 3> bridging{};
    std::array<bool, 2> inStep{}; ///< a copy of the global instance, in phase with it
};

inline const engine::Settings frameSettings{};
inline const midi::Settings midiSettings{};

/// Task 1's frame with the Synth's interface, over StateVoice.
class StateFrame : public engine::BasicEngineCandidate<StateVoice>
{
public:
    using Base = engine::BasicEngineCandidate<StateVoice>;

    StateFrame(const dsp::MinBlepTable& table, std::uint64_t seed) : Base(table, frameSettings, seed) {}

    void prepare(const dsp::ProcessSpec& spec)
    {
        Base::prepare(spec);
        converted.reserve((8 * std::max<std::size_t>(spec.maxBlockSize, 64)) + 65536);
    }
    void setImmediately(lib::Param p, float value, std::uint8_t index = 0) noexcept
    {
        Base::setImmediately(static_cast<engine::Param>(p), value, index);
    }
    void process(const dsp::AudioBlock& out, std::span<const lib::EngineEvent> events)
    {
        converted.clear();
        for (const auto& e : events)
        {
            converted.push_back({
                .offset = e.offset,
                .kind = e.kind == lib::EventKind::note ? engine::EventKind::note : engine::EventKind::parameter,
                .note = e.note,
                .param = static_cast<engine::Param>(e.param),
                .index = e.index,
                .value = e.value,
            });
        }
        Base::process(out, converted);
    }

private:
    std::vector<engine::EngineEvent> converted;
};

// NOLINTEND(bugprone-derived-method-shadowing-base-method)

inline const Settings defaultSettings{};

/// The prototype: the modulation state around task 2's engine. Each host
/// block is split at the events that change what the voices read; the rest go
/// to the engine as they are, whose output doesn't depend on its blocks.
class StateEngine
{
public:
    using Voice = StateVoice;
    using Inner = midi::BasicMidiEngine<StateFrame>;

    explicit StateEngine(const dsp::MinBlepTable& table) : StateEngine(table, defaultSettings) {}
    StateEngine(const dsp::MinBlepTable& table, const Settings& s, std::uint64_t seed = 1, std::uint64_t routerSeed = 1)
        : inner(std::make_unique<Inner>(table, midiSettings, seed, routerSeed))
    {
        context.settings = s;
        context.patch = &patch;
        context.freeLfos = &freeLfos;
        for (std::size_t c = 0; c < channelCount; ++c)
        {
            context.stepVelocities[c] = &inner->stepVelocityRamp(c);
        }
        for (std::size_t k = 0; k < 2; ++k)
        {
            freeLfos[k].setSeed(seed ^ (0xBB67AE8584CAA73BU * (k + 1)));
            knobImmediately(StateKnob::sustain, k, 1.0f);
            knobImmediately(StateKnob::rate, k, 5.0f);
            knobImmediately(StateKnob::gain, k, 10.0f);
            context.syncValues[k] = 12; // set by every test that syncs
        }
        inner->engine().setSources(&context, &freeLfos, context.ramps);
    }

    [[nodiscard]] Inner& engine() noexcept
    {
        return *inner;
    }
    [[nodiscard]] auto& voices() noexcept
    {
        return inner->voices();
    }
    [[nodiscard]] const StateContext& state() const noexcept
    {
        return context;
    }
    [[nodiscard]] std::uint64_t time() noexcept
    {
        return inner->engine().time();
    }
    /// The engine's calls so far: one a host block plus one a split.
    [[nodiscard]] std::size_t calls() const noexcept
    {
        return callCount;
    }
    [[nodiscard]] const std::array<dsp::Lfo, 2>& globalLfos() const noexcept
    {
        return freeLfos;
    }
    /// Outside process() (a restored session, a preset).
    void knobImmediately(StateKnob k, std::size_t which, float value) noexcept
    {
        set(k, which, value);
        if (static_cast<std::size_t>(k) < rampedKnobs)
        {
            rampOf(k, which).setCurrentAndTarget(value);
        }
    }
    void setPatch(const mod::Slots& slots) noexcept
    {
        patch.set(slots);
    }

    void prepare(const dsp::ProcessSpec& spec)
    {
        inner->prepare(spec);
        context.sampleRate = static_cast<double>(spec.sampleRate);
        for (auto& r : context.ramps)
        {
            r.prepare(spec);
            r.setRampTime(0.01f);
        }
        for (std::size_t c = 0; c < channelCount; ++c)
        {
            context.wheels[c].prepare(context.sampleRate);
            context.pressures[c].prepare(context.sampleRate);
        }
        for (auto& l : freeLfos)
        {
            l.prepare(spec);
        }
        // Where a voice's channel 0 bend is: one note that only records it.
        const dsp::PitchBend* first = nullptr;
        context.probe = &first;
        const auto limit = voices().polyphony();
        voices().setPolyphony(16);
        Buffer nothing{2, 1};
        dsp::VoiceKnobs k;
        k.sources = &context;
        const std::array probe{dsp::VoiceEvent{}};
        voices().process(nothing.block().subBlock(0, 0), probe, k);
        voices().reset();
        voices().setPolyphony(limit);
        context.probe = nullptr;
        context.firstBend = first;
        fadeSamples = 32 * ((2 * mod::routeCrossfadeSegments(spec.sampleRate)) + 2);
        pieceInputs.reserve(65536);
        clear();
    }

    void reset() noexcept
    {
        auto& engineNow = *inner;
        engineNow.reset();
        for (std::size_t c = 0; c < channelCount; ++c)
        {
            context.wheels[c].reset();
            context.pressures[c].reset();
        }
        for (auto& r : context.ramps)
        {
            r.reset();
        }
        for (auto& l : freeLfos)
        {
            l.reset();
        }
        clear();
    }

    void process(const dsp::AudioBlock& out, std::span<const StateIn> events)
    {
        const auto n = out.numSamples();
        if (context.settings.patchAt == PatchAt::blockStart)
        {
            for (const auto& e : events)
            {
                patchEvent(e);
            }
        }
        std::size_t from = 0;
        std::size_t e = 0;
        while (true)
        {
            // At `from`: the state's events, in their order, then the piece's
            // inputs, up to the next sample with an event that splits. The
            // events at that sample wait for the next piece, all of them.
            pieceInputs.clear();
            const auto now = time();
            for (auto i = e; i < events.size() && events[i].offset <= from; ++i)
            {
                apply(events[i], now);
            }
            const auto splits = [&](const StateIn& ev)
            {
                return ev.offset > from && ev.offset < n && splitsAt(ev, now);
            };
            // Compared with the end of the span searched, not of `events`:
            // MSVC's debug library refuses iterators of two spans.
            const auto rest = events.subspan(e);
            const auto next = std::ranges::find_if(rest, splits);
            const auto to = next != rest.end() ? next->offset : n;
            for (; e < events.size() && (events[e].offset < to || to == n); ++e)
            {
                const auto& ev = events[e];
                if (ev.offset > from)
                {
                    apply(ev, now + (ev.offset - from)); // nothing reads it in this piece
                }
                if (ev.kind == StateKind::input)
                {
                    auto in = ev.in;
                    in.offset = ev.offset - std::min(ev.offset, from);
                    pieceInputs.push_back(in);
                }
            }
            inner->setStepVelocitySplits(reads(mod::Source::stepVelocity, now));
            inner->process(out.subBlock(from, to - from), pieceInputs);
            ++callCount;
            from = to;
            if (from >= n)
            {
                break;
            }
        }
    }

private:
    void clear() noexcept
    {
        tempo.reset();
        takeTempo();
        heldUntil = {};
        callCount = 0;
        compiler.reset();
        compiler.update(patch);
    }

    [[nodiscard]] dsp::LinearSmoother& rampOf(StateKnob k, std::size_t which) noexcept
    {
        return context.ramps[(which * rampedKnobs) + static_cast<std::size_t>(k)];
    }

    /// A knob's plain value, in what every voice copies.
    void set(StateKnob k, std::size_t which, float value) noexcept
    {
        auto& e = context.modEnvelopes[which];
        auto& l = context.lfos[which];
        switch (k)
        {
        case StateKnob::attack:
            e.attack = value;
            break;
        case StateKnob::decay:
            e.decay = value;
            break;
        case StateKnob::sustain:
            e.sustain = value;
            break;
        case StateKnob::release:
            e.release = value;
            break;
        case StateKnob::rate:
            l.rate = value;
            freeLfos[which].setFrequency(mod::lfoRateHz(value));
            ++context.freeVersion[which];
            break;
        case StateKnob::gain:
            l.gain = value;
            break;
        case StateKnob::offset:
            l.offset = value;
            break;
        case StateKnob::waveform:
            l.waveform = static_cast<dsp::LfoWaveform>(static_cast<int>(value));
            freeLfos[which].setWaveform(l.waveform);
            ++context.freeVersion[which];
            break;
        case StateKnob::free:
            l.free = value > 0.5f;
            takeTempo();
            break;
        case StateKnob::syncValue:
            context.syncValues[which] =
                std::min<std::size_t>(static_cast<std::size_t>(std::max(value, 0.0f)), dsp::syncNoteValues.size() - 1);
            takeTempo();
            break;
        case StateKnob::sync:
            syncOn = value > 0.5f;
            takeTempo();
            break;
        }
    }

    void takeTempo() noexcept
    {
        context.bpm = tempo.bpm();
        for (std::size_t k = 0; k < 2; ++k)
        {
            context.synced[k] = syncOn && !context.lfos[k].free;
            context.increments[k] =
                dsp::notePhaseIncrement(dsp::syncNoteValues[context.syncValues[k]], context.bpm, context.sampleRate);
        }
    }

    void patchEvent(const StateIn& e) noexcept
    {
        if (e.kind != StateKind::slot && e.kind != StateKind::patch)
        {
            return;
        }
        const auto before = compiler.routes();
        if (e.kind == StateKind::slot)
        {
            patch.set(e.index, e.slot);
        }
        else if (e.all != nullptr)
        {
            patch.set(*e.all);
        }
        compiler.update(patch);
        for (const auto s : {mod::Source::modWheel, mod::Source::aftertouch, mod::Source::stepVelocity})
        {
            if (before.uses(s) && !compiler.routes().uses(s))
            {
                heldUntil[static_cast<std::size_t>(s)] = time() + fadeSamples;
            }
        }
    }

    /// Whether a voice may read `s` in a call that starts at `now`.
    [[nodiscard]] bool reads(mod::Source s, std::uint64_t now) const noexcept
    {
        switch (context.settings.splits)
        {
        case Splits::always:
            return true;
        case Splits::whilePatched:
            return compiler.routes().uses(s);
        case Splits::whileRead:
            break;
        }
        return compiler.routes().uses(s) || now < heldUntil[static_cast<std::size_t>(s)];
    }

    [[nodiscard]] static bool isMidi(const StateIn& e, midi::MidiKind kind) noexcept
    {
        return e.kind == StateKind::input && e.in.kind == midi::InKind::midi && e.in.midi.kind == kind;
    }
    [[nodiscard]] static bool isCc(const StateIn& e, int number) noexcept
    {
        return isMidi(e, midi::MidiKind::controller) && e.in.midi.number == number;
    }

    [[nodiscard]] bool splitsAt(const StateIn& e, std::uint64_t now) const noexcept
    {
        switch (e.kind)
        {
        case StateKind::knob:
            return true;
        case StateKind::slot:
        case StateKind::patch:
            return context.settings.patchAt == PatchAt::atSample;
        case StateKind::input:
            break;
        }
        if (isCc(e, 1))
        {
            return reads(mod::Source::modWheel, now);
        }
        if (isMidi(e, midi::MidiKind::channelPressure))
        {
            return reads(mod::Source::aftertouch, now);
        }
        if (isCc(e, 121))
        {
            return reads(mod::Source::modWheel, now) || reads(mod::Source::aftertouch, now);
        }
        return e.in.kind == midi::InKind::tempo && (context.synced[0] || context.synced[1]);
    }

    /// The event's effect on the state, at the absolute sample `at`.
    void apply(const StateIn& e, std::uint64_t at) noexcept
    {
        switch (e.kind)
        {
        case StateKind::knob:
            set(e.knob, e.index, e.value);
            if (static_cast<std::size_t>(e.knob) < rampedKnobs)
            {
                rampOf(e.knob, e.index).setTarget(e.value);
            }
            return;
        case StateKind::slot:
        case StateKind::patch:
            if (context.settings.patchAt == PatchAt::atSample)
            {
                patchEvent(e);
            }
            return;
        case StateKind::input:
            break;
        }
        const auto c = context.settings.controllers == Controllers::perChannel
                           ? static_cast<std::size_t>(e.in.midi.channel % channelCount)
                           : std::size_t{0};
        if (isCc(e, 1))
        {
            context.wheels[c].setMidi(at, e.in.midi.value);
        }
        else if (isMidi(e, midi::MidiKind::channelPressure))
        {
            context.pressures[c].setMidi(at, e.in.midi.value);
        }
        else if (isCc(e, 121))
        {
            context.wheels[c].setMidi(at, 0);
            context.pressures[c].setMidi(at, 0);
        }
        else if (e.in.kind == midi::InKind::tempo)
        {
            tempo.report(e.in.bpm);
            takeTempo();
        }
    }

    mod::Patch patch;
    std::array<dsp::Lfo, 2> freeLfos{dsp::Lfo{}, dsp::Lfo{}};
    StateContext context;
    std::unique_ptr<Inner> inner;
    mod::RouteCompiler compiler{mod::Scope::voice};
    std::array<std::uint64_t, mod::sourceCount> heldUntil{};
    std::uint64_t fadeSamples = 1024;
    dsp::HostTempo tempo;
    bool syncOn = false;
    std::size_t callCount = 0;
    std::vector<midi::In> pieceInputs;
};

} // namespace anoesis::test::state
