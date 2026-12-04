// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Rendering helpers for the modulation state (M1.8 task 3, stage 1; docs/dsp/
// engine-modulation.md): events in absolute samples, renders through the
// prototype (StateEngine) and through what it must reproduce (the library's
// Synth with no modulation; LibraryEngine, voice_sources_support.hpp, with
// it), and the scripts the tests and the report share.

#pragma once

#include "midi_support.hpp"
#include "state_candidates.hpp"

#include "../modulation/voice_sources_support.hpp"
#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/math/random.hpp>
#include <anoesis/dsp/modulation/registry.hpp>
#include <anoesis/dsp/modulation/routing.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>

#include <anoesis/test/buffer.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace anoesis::test::state
{

using Dest = mod::Destination;
using mod::Source;

[[nodiscard]] inline StateIn input(const midi::In& in)
{
    return {.offset = in.offset, .in = in};
}
[[nodiscard]] inline StateIn press(std::size_t at, int key, int velocity = 100, std::uint8_t channel = 0)
{
    return input(midi::key(at, key, velocity, channel));
}
[[nodiscard]] inline StateIn lift(std::size_t at, int key, std::uint8_t channel = 0)
{
    return input(midi::release(at, key, channel));
}
[[nodiscard]] inline StateIn wheel(std::size_t at, int value, std::uint8_t channel = 0)
{
    return input(midi::cc(at, 1, value, channel));
}
[[nodiscard]] inline StateIn pressure(std::size_t at, int value, std::uint8_t channel = 0)
{
    return input({
        .offset = at,
        .midi = {.kind = midi::MidiKind::channelPressure, .channel = channel, .value = value},
    });
}
[[nodiscard]] inline StateIn bend(std::size_t at, int value, std::uint8_t channel = 0)
{
    return input(midi::bend(at, value, channel));
}
[[nodiscard]] inline StateIn route(std::size_t at, std::uint8_t slot, Source s, Dest d, float amount)
{
    return {
        .offset = at,
        .kind = StateKind::slot,
        .index = slot,
        .slot = {.source = s, .destination = d, .amount = amount},
    };
}
[[nodiscard]] inline StateIn knob(std::size_t at, StateKnob k, float value, std::uint8_t which = 0)
{
    return {.offset = at, .kind = StateKind::knob, .knob = k, .index = which, .value = value};
}

[[nodiscard]] inline std::vector<StateIn> sorted(std::vector<StateIn> in)
{
    std::ranges::stable_sort(in, {}, &StateIn::offset);
    return in;
}

using engine::Setup;

struct StateRender
{
    Buffer out{2, 1};
    std::size_t allocations = 0;
    std::size_t dropped = 0;
    std::size_t guard = 0;
    std::size_t calls = 0;
};

/// The prototype, configured by `s`, `arp` and then `configure`; `atEnd` sees
/// it when the render is done.
template <typename F, typename G>
StateRender renderState(const Settings& settings, const Setup& s, const midi::Arp& arp,
                        const std::vector<StateIn>& script, const F& configure, const G& atEnd)
{
    auto e = std::make_unique<StateEngine>(engine::table(), settings, 1, dsp::voiceSeed(1, 16));
    e->voices().forEachVoice([&](StateVoice& v) { engine::apply(v, s.patch); });
    e->voices().setPolyphony(s.polyphony);
    for (std::uint8_t k = 0; k < 2; ++k)
    {
        e->engine().setImmediately(lib::Param::cutoff, s.patch.cutoff, k);
        e->engine().setImmediately(lib::Param::resonance, s.patch.resonance, k);
    }
    e->engine().configureArp(arp.pattern, arp.steps, arp.clock);
    configure(*e);
    e->prepare({.sampleRate = s.sampleRate, .maxBlockSize = s.maxBlock, .numChannels = 2});
    auto withTempo = sorted(script);
    withTempo.insert(withTempo.begin(), input(midi::tempo(0, arp.bpm)));
    const auto blocks = engine::intoBlocks(std::span<const StateIn>{withTempo}, s.length, s.hostBlock);
    StateRender r;
    r.out = Buffer{2, s.length};
    const auto out = r.out.block();
    {
        const AllocationCounter counter;
        for (std::size_t b = 0; b < blocks.size(); ++b)
        {
            const auto start = b * s.hostBlock;
            e->process(out.subBlock(start, std::min(s.hostBlock, s.length - start)), blocks[b]);
        }
        r.allocations = counter.count();
    }
    r.dropped = e->engine().dropped();
    r.guard = e->engine().guardCount();
    r.calls = e->calls();
    atEnd(*e);
    return r;
}

inline StateRender renderState(const Settings& settings, const Setup& s, const std::vector<StateIn>& script,
                               const midi::Arp& arp = midi::arpOff())
{
    return renderState(settings, s, arp, script, [](StateEngine&) {}, [](StateEngine&) {});
}

// --- LibraryEngine: M1.5's assembly --------------------------------------------------------

namespace assembly = anoesis::test::voice_sources;
namespace proto = anoesis::test::sources;

/// How far the engine's `voice` LFO `k` stands from where a render's end puts
/// the engine's clock, in cycles: the voice renders its LFOs a segment ahead.
[[nodiscard]] inline double phaseNow(const StateEngine& e, StateVoice& v, std::size_t k)
{
    const auto inside = internalsOf(v);
    const auto remaining = (32 - (inside.gridPosition % 32)) % 32;
    const auto step = std::ldexp(static_cast<double>(e.state().increments[k]), -64);
    return std::ldexp(static_cast<double>(inside.lfos[k].phase()), -64) - (step * static_cast<double>(remaining));
}

/// LibraryEngine's events as the prototype's inputs (its notes as keys, with
/// the arpeggiator off). Step Velocity's stand-in has no equivalent here: the
/// arpeggiator's values are the only ones, so leave those events out.
[[nodiscard]] inline std::vector<StateIn> fromLibraryEngine(const std::vector<proto::SourceEvent>& events)
{
    std::vector<StateIn> in;
    in.reserve(events.size());
    for (const auto& e : events)
    {
        using K = proto::SourceEvent::Kind;
        switch (e.kind)
        {
        case K::modWheel:
            in.push_back(wheel(e.offset, e.value));
            break;
        case K::aftertouch:
            in.push_back(pressure(e.offset, e.value));
            break;
        case K::slot:
            in.push_back({
                .offset = e.offset,
                .kind = StateKind::slot,
                .index = static_cast<std::uint8_t>(e.slot),
                .slot = e.route,
            });
            break;
        case K::stepVelocity:
            break;
        case K::voice:
            switch (e.voice.kind)
            {
            case dsp::VoiceEventKind::noteOn:
                in.push_back(press(e.offset, e.voice.value, e.voice.velocity));
                break;
            case dsp::VoiceEventKind::noteOff:
                in.push_back(lift(e.offset, e.voice.value));
                break;
            case dsp::VoiceEventKind::pitchBend:
                in.push_back(bend(e.offset, e.voice.value));
                break;
            case dsp::VoiceEventKind::polyphony:
            case dsp::VoiceEventKind::pedal:
            case dsp::VoiceEventKind::monoLegato:
                break;
            }
            break;
        }
    }
    return sorted(std::move(in));
}

/// The events without Step Velocity's, or the routes that read it.
[[nodiscard]] inline std::vector<proto::SourceEvent> withoutStepVelocity(std::vector<proto::SourceEvent> e)
{
    std::erase_if(e,
                  [](const proto::SourceEvent& ev)
                  {
                      return ev.kind == proto::SourceEvent::Kind::stepVelocity ||
                             (ev.kind == proto::SourceEvent::Kind::slot && ev.route.source == Source::stepVelocity);
                  });
    return e;
}

/// The prototype on LibraryEngine's terms: its voicing, settings and seed.
inline StateRender renderAsLibraryEngine(const Settings& settings, const proto::SourceSettings& from,
                                         const proto::Voicing& voicing, const std::vector<proto::SourceEvent>& events,
                                         std::size_t length, std::size_t hostBlock, float sampleRate = 48000.0f)
{
    auto e = std::make_unique<StateEngine>(engine::table(), settings, 3);
    e->voices().forEachVoice([&](StateVoice& v) { proto::configure(v, voicing); });
    proto::configureAllocator(e->voices(), voicing);
    for (std::uint8_t k = 0; k < 2; ++k)
    {
        e->engine().setImmediately(lib::Param::cutoff, voicing.cutoff, k);
        e->engine().setImmediately(lib::Param::resonance, voicing.resonance, k);
        const auto& env = from.modEnvelopes[k];
        e->knobImmediately(StateKnob::attack, k, env.attack);
        e->knobImmediately(StateKnob::decay, k, env.decay);
        e->knobImmediately(StateKnob::sustain, k, env.sustain);
        e->knobImmediately(StateKnob::release, k, env.release);
        const auto& l = from.lfos[k];
        e->knobImmediately(StateKnob::waveform, k, static_cast<float>(l.waveform));
        e->knobImmediately(StateKnob::rate, k, l.rate);
        e->knobImmediately(StateKnob::gain, k, l.gain);
        e->knobImmediately(StateKnob::offset, k, l.offset);
        e->knobImmediately(StateKnob::free, k, l.free ? 1.0f : 0.0f);
    }
    e->engine().setImmediately(lib::Param::controlCutoff, voicing.controlCutoff);
    e->prepare({.sampleRate = sampleRate, .maxBlockSize = 4096, .numChannels = 2});
    const auto in = fromLibraryEngine(events);
    const auto blocks = engine::intoBlocks(std::span<const StateIn>{in}, length, hostBlock);
    StateRender r;
    r.out = Buffer{2, length};
    for (std::size_t b = 0; b < blocks.size(); ++b)
    {
        const auto start = b * hostBlock;
        e->process(r.out.block().subBlock(start, std::min(hostBlock, length - start)), blocks[b]);
    }
    r.guard = e->engine().guardCount();
    r.calls = e->calls();
    return r;
}

// --- Scripts -------------------------------------------------------------------------------

/// Everything the modulation state takes, at random samples: task 2's busy
/// script (keys on channels 0-2, the arpeggiator, the pedal, the bend, the
/// tempo, a long silence, a last key), with routes from every source to every
/// kind of destination coming and going, the wheels and pressures of three
/// channels, CC 121, and every knob of the mod envelopes and the LFOs.
[[nodiscard]] inline std::vector<StateIn> busyState(std::uint64_t seed, std::size_t length, std::size_t silence)
{
    std::vector<StateIn> e;
    for (const auto& in : midi::busyScript(seed, length, silence, true))
    {
        e.push_back(input(in));
    }
    e.push_back(route(0, 0, Source::lfo1, Dest::pitchA, 0.05f));
    e.push_back(route(0, 8, Source::modWheel, Dest::mixA, 4.0f));
    e.push_back(route(0, 9, Source::aftertouch, Dest::cutoffAB, 3.0f));
    e.push_back(route(0, 10, Source::stepVelocity, Dest::volumeA, -3.0f));
    constexpr std::array sources{
        Source::velocity, Source::modWheel, Source::keytrack, Source::ampEnvA,    Source::modEnv1,      Source::modEnv2,
        Source::lfo1,     Source::lfo2,     Source::modWheel, Source::aftertouch, Source::stepVelocity,
    };
    constexpr std::array destinations{
        Dest::mixA,     Dest::pitchAB,  Dest::cutoffA,  Dest::volumeAB,   Dest::panA, Dest::phaseA,
        Dest::lfo1Rate, Dest::lfo1Gain, Dest::lfo2Rate, Dest::resonanceA, Dest::none,
    };
    dsp::Random random(seed + 77);
    const auto active = length - silence - 4800;
    for (std::size_t t = 1; t < active;)
    {
        const auto r = random.nextUint32();
        const auto u = random.nextUnipolar();
        const auto which = static_cast<std::uint8_t>((r >> 4U) & 1U);
        const auto channel = static_cast<std::uint8_t>((r >> 5U) % 3);
        const auto value = static_cast<int>(127.99f * u);
        switch (r % 16)
        {
        case 0:
        case 1:
        case 2:
            e.push_back(wheel(t, value, channel));
            break;
        case 3:
        case 4:
            e.push_back(pressure(t, value, channel));
            break;
        case 5:
        case 6:
        {
            const auto d = destinations[(r >> 16U) % destinations.size()];
            const float amount = d == Dest::pitchAB ? 0.3f * (u - 0.5f) : 8.0f * (u - 0.5f);
            e.push_back(route(t, static_cast<std::uint8_t>(8 + ((r >> 8U) & 7U)), sources[(r >> 12U) % sources.size()],
                              d, amount));
            break;
        }
        case 7:
            e.push_back(knob(t, StateKnob::attack, 0.1f * u, which));
            break;
        case 8:
            e.push_back(knob(t, (r & 0x40U) != 0 ? StateKnob::decay : StateKnob::release, 0.2f * u, which));
            break;
        case 9:
            e.push_back(knob(t, StateKnob::sustain, u, which));
            break;
        case 10:
            e.push_back(knob(t, StateKnob::rate, 8.0f * u, which));
            break;
        case 11:
            e.push_back(knob(t, StateKnob::gain, 10.0f * u, which));
            break;
        case 12:
            e.push_back(knob(t, StateKnob::offset, (20.0f * u) - 10.0f, which));
            break;
        case 13:
            e.push_back(knob(t, StateKnob::waveform, 10.99f * u, which));
            break;
        case 14:
            e.push_back(knob(t, StateKnob::free, u, which));
            break;
        default:
            e.push_back((r & 0x40U) != 0 ? knob(t, StateKnob::sync, u)
                                         : knob(t, StateKnob::syncValue, 29.99f * u, which));
            break;
        }
        t += 1 + ((r >> 20U) % 300);
    }
    return sorted(std::move(e));
}

} // namespace anoesis::test::state
