// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The modulation state's prototype events (state_candidates.hpp) as the
// library's engine::EngineEvents, for the tests and the benchmark of the built
// Synth (M1.8 task 3, stage 2).

#pragma once

#include "state_support.hpp"

#include <anoesis/dsp/engine/synth.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace anoesis::test::state
{

inline lib::Param paramOf(StateKnob k)
{
    switch (k)
    {
    case StateKnob::attack:
        return lib::Param::modAttack;
    case StateKnob::decay:
        return lib::Param::modDecay;
    case StateKnob::sustain:
        return lib::Param::modSustain;
    case StateKnob::release:
        return lib::Param::modRelease;
    case StateKnob::rate:
        return lib::Param::lfoRate;
    case StateKnob::gain:
        return lib::Param::lfoGain;
    case StateKnob::offset:
        return lib::Param::lfoOffset;
    case StateKnob::waveform:
        return lib::Param::lfoWaveform;
    case StateKnob::free:
        return lib::Param::lfoFree;
    case StateKnob::syncValue:
        return lib::Param::lfoSyncTime;
    case StateKnob::sync:
        break;
    }
    return lib::Param::lfoSync;
}

inline lib::EngineEvent parameter(std::size_t at, lib::Param p, float value, std::uint8_t index = 0)
{
    return {.offset = at, .kind = lib::EventKind::parameter, .param = p, .index = index, .value = value};
}

inline void addSlot(std::vector<lib::EngineEvent>& out, std::size_t at, std::uint8_t index, const mod::Slot& slot)
{
    out.push_back(parameter(at, lib::Param::routeSource, static_cast<float>(slot.source), index));
    out.push_back(parameter(at, lib::Param::routeDestination, static_cast<float>(slot.destination), index));
    out.push_back(parameter(at, lib::Param::routeAmount, slot.amount, index));
}

inline void addInput(std::vector<lib::EngineEvent>& out, const midi::In& in);

/// The library's events, in the list's order.
inline std::vector<lib::EngineEvent> toLibrary(const std::vector<StateIn>& script)
{
    std::vector<lib::EngineEvent> out;
    for (const auto& e : sorted(script))
    {
        switch (e.kind)
        {
        case StateKind::input:
            addInput(out, e.in);
            break;
        case StateKind::slot:
            addSlot(out, e.offset, e.index, e.slot);
            break;
        case StateKind::patch:
            for (std::size_t i = 0; e.all != nullptr && i < e.all->size(); ++i)
            {
                addSlot(out, e.offset, static_cast<std::uint8_t>(i), (*e.all)[i]);
            }
            break;
        case StateKind::knob:
            out.push_back(parameter(e.offset, paramOf(e.knob), e.value, e.index));
            break;
        }
    }
    return out;
}

inline lib::MidiKind midiKindOf(midi::MidiKind k)
{
    return static_cast<lib::MidiKind>(k); // the same order (synth_midi_test.cpp)
}

inline constexpr std::array controlParams{
    lib::Param::polyphony,    lib::Param::monoLegato,
    lib::Param::arpSwitch,    lib::Param::arpMode,
    lib::Param::arpOctave,    lib::Param::arpWrap,
    lib::Param::arpGate,      lib::Param::arpSwing,
    lib::Param::arpTime,      lib::Param::arpTimeMilliseconds,
    lib::Param::arpSync,      lib::Param::arpVelocity,
    lib::Param::stepVelocity, lib::Param::stepTranspose,
    lib::Param::stepHold,
};

inline void addInput(std::vector<lib::EngineEvent>& out, const midi::In& in)
{
    switch (in.kind)
    {
    case midi::InKind::midi:
        out.push_back({
            .offset = in.offset,
            .kind = lib::EventKind::midi,
            .midi =
                {
                    .kind = midiKindOf(in.midi.kind),
                    .channel = in.midi.channel,
                    .number = in.midi.number,
                    .value = in.midi.value,
                },
        });
        break;
    case midi::InKind::param:
        out.push_back(parameter(in.offset, in.param, in.value, in.index));
        break;
    case midi::InKind::control:
        out.push_back(parameter(in.offset, controlParams.at(static_cast<std::size_t>(in.ctl)), in.value, in.index));
        break;
    case midi::InKind::tempo:
        out.push_back({.offset = in.offset, .kind = lib::EventKind::tempo, .bpm = in.bpm});
        break;
    }
}

} // namespace anoesis::test::state
