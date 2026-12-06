// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "engine_midi.hpp"

#include <algorithm>
#include <cstdint>

namespace brutalis
{

std::optional<anoesis::dsp::engine::MidiMessage> toEngineMidi(const juce::MidiMessage& m) noexcept
{
    using anoesis::dsp::engine::MidiKind;
    anoesis::dsp::engine::MidiMessage e;
    e.channel = static_cast<std::uint8_t>(std::clamp(m.getChannel() - 1, 0, 15));
    if (m.isNoteOn(true))
    {
        e.kind = MidiKind::noteOn;
        e.number = m.getNoteNumber();
        e.value = m.getVelocity();
    }
    else if (m.isNoteOff(true))
    {
        e.kind = MidiKind::noteOff;
        e.number = m.getNoteNumber();
    }
    else if (m.isController())
    {
        e.kind = MidiKind::controller;
        e.number = m.getControllerNumber();
        e.value = m.getControllerValue();
    }
    else if (m.isPitchWheel())
    {
        e.kind = MidiKind::pitchBend;
        e.value = m.getPitchWheelValue();
    }
    else if (m.isChannelPressure())
    {
        e.kind = MidiKind::channelPressure;
        e.value = m.getChannelPressureValue();
    }
    else if (m.isAftertouch())
    {
        e.kind = MidiKind::polyPressure;
        e.number = m.getNoteNumber();
        e.value = m.getAfterTouchValue();
    }
    else if (m.isProgramChange())
    {
        e.kind = MidiKind::programChange;
        e.number = m.getProgramChangeNumber();
    }
    else
    {
        return std::nullopt;
    }
    return e;
}

} // namespace brutalis
