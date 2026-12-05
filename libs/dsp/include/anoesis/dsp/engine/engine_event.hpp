// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/voice/voice_allocator.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

/// What the engine is told (M1.8; docs/dsp/engine.md): its parameters, parsed
/// MIDI and the tempo, each at a sample.
namespace anoesis::dsp::engine
{

/// The engine's parameters, in library units (M1.9 maps host IDs and values
/// to them). `index` selects the part (0, 1) or the oscillator slot (0-3)
/// where a parameter has one; out of range, the last.
enum class Param : std::uint8_t
{
    // Global ramps every voice reads (VoiceKnobs), 10 ms.
    cutoff,           ///< part: Cutoff A/B, knob units 0-10
    resonance,        ///< part: Resonance A/B, knob units 0-10
    controlCutoff,    ///< the Filter Control's Cutoff, 0-10
    controlResonance, ///< the Filter Control's Resonance, 0-10
    mix,              ///< part: Mix A/B, internal units 0-15
    keytrack,         ///< the Keytrack knob, 0-10 (a value, no ramp)
    solo,             ///< Solo off (0) or on
    partSelect,       ///< Part select: the part in `index`
    // Setters on every voice, each behaving as its milestone decided.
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
    mainVolume, ///< linear gain, ramped over 10 ms
    // Task 2. The allocator's settings: events among the notes at their
    // samples, after the voice knobs and before the arpeggiator's notes.
    polyphony,  ///< 0-16 notes
    monoLegato, ///< off (0) or on
    // The arpeggiator's. The switch is the router's input, before every key
    // at its sample; the settings end the router's pieces and nothing else.
    arpSwitch,           ///< off (0) or on
    arpMode,             ///< sequencing::ArpMode as a number
    arpOctave,           ///< 1-4
    arpWrap,             ///< 0-16
    arpGate,             ///< 0-1
    arpSwing,            ///< 0-200
    arpTime,             ///< Time with Sync on: an index into syncNoteValues
    arpTimeMilliseconds, ///< Time with Sync off, ms
    arpSync,             ///< Sync off (0) or on
    arpVelocity,         ///< sequencing::VelocityMode as a number
    stepVelocity,        ///< step `index`: 0-127
    stepTranspose,       ///< step `index`: semitones
    stepHold,            ///< step `index`: off (0) or on
    // Task 3: the modulation state. What the voices read, at their samples.
    modAttack,   ///< mod envelope `index` (0, 1): seconds
    modDecay,    ///< mod envelope: seconds
    modSustain,  ///< mod envelope: 0-1
    modRelease,  ///< mod envelope: seconds
    lfoWaveform, ///< LFO `index` (0, 1): dsp::LfoWaveform as a number
    lfoRate,     ///< LFO: knob units 0-10 (modulation::lfoRateHz())
    lfoGain,     ///< LFO: 0-10, ramped over 10 ms
    lfoOffset,   ///< LFO: -10 to 10, ramped over 10 ms
    lfoFree,     ///< LFO: off (0) or on
    lfoSyncTime, ///< LFO: its Rate with Sync on, an index into syncNoteValues
    lfoSync,     ///< Sync, for both LFOs: off (0) or on
    // Modulation slot `index` (0-15).
    routeSource,      ///< modulation::Source as a number
    routeDestination, ///< modulation::Destination as a number
    routeAmount,      ///< -10 to 10 knob units
    // Task 4: the master effects, effect by effect in the chain's order. Each
    // splits only its own effect's block.
    distortionOn,     ///< off (0) or on
    distortionType,   ///< effects::DistortionType as a number
    distortionAmount, ///< 0-10
    distortionMix,    ///< Dry/Wet, 0-1 (and the other effects')
    phaserOn,
    phaserCenter,   ///< CenterFreq, 0-10
    phaserSpread,   ///< 0-10
    phaserOffset,   ///< LR Offset, -10 to 10
    phaserWidth,    ///< 0-1
    phaserFeedback, ///< 0-1
    phaserLfoGain,  ///< 0-10
    phaserLfoTime,  ///< an index into syncNoteValues (always synced)
    phaserMix,
    chorusOn,
    chorusDelay,    ///< ms
    chorusDepth,    ///< 0-1
    chorusRate,     ///< Hz
    chorusFeedback, ///< 0-1
    chorusDual,     ///< off (0) or on
    chorusWidth,    ///< 0-1
    chorusMix,
    eqOn,
    eqBass,            ///< dB
    eqBassFrequency,   ///< Hz
    eqTreble,          ///< dB
    eqTrebleFrequency, ///< Hz
    eqTwoPole,         ///< off (0) or on
    reverbOn,
    reverbSize,     ///< knob units
    reverbDamp,     ///< knob units
    reverbPredelay, ///< ms
    reverbWidth,    ///< 0-1
    reverbMix,
    delayOn,
    delaySync,     ///< off (0) or on
    delaySyncTime, ///< side `index` (0, 1): an index into effects::delaySyncNoteValues
    delayTime,     ///< side: seconds, with Sync off
    delayFeedback, ///< 0-1
    delayPingPong, ///< off (0) or on
    delaySpread,
    delayWidth, ///< 0-1
    delayLowCut,
    delayHighCut,
    delaySmear,
    delayMix,
    compressorOn,
    compressorThreshold, ///< dB
    compressorRatio,
    compressorAttack,  ///< seconds
    compressorRelease, ///< seconds
    count,
};

/// Where each master effect's parameters start, in the chain's order.
inline constexpr std::array firstEffectParams{
    Param::distortionOn, Param::phaserOn, Param::chorusOn,     Param::eqOn,
    Param::reverbOn,     Param::delayOn,  Param::compressorOn, Param::count,
};

/// A master effect's parameter.
[[nodiscard]] constexpr bool isEffectParam(Param p) noexcept
{
    return p >= firstEffectParams.front() && p < firstEffectParams.back();
}

/// Its effect's index in effects::MasterEffects.
[[nodiscard]] constexpr std::size_t effectOf(Param p) noexcept
{
    std::size_t e = 0;
    while (e + 2 < firstEffectParams.size() && p >= firstEffectParams[e + 1])
    {
        ++e;
    }
    return e;
}

/// Whether a parameter is read by the voices, and so splits their call at
/// its sample. Main Volume splits only the output stage, a master effect's
/// only that effect; task 2's split nothing (the arpeggiator's settings end
/// the router's pieces).
[[nodiscard]] constexpr bool splitsVoices(Param p) noexcept
{
    return p < Param::mainVolume || (p >= Param::modAttack && p <= Param::routeAmount);
}

/// The arpeggiator's settings (not its switch).
[[nodiscard]] constexpr bool isArpSetting(Param p) noexcept
{
    return p >= Param::arpMode && p <= Param::stepHold;
}

enum class EventKind : std::uint8_t
{
    note,      ///< a VoiceEvent straight to the allocator, as a direct event (task 1's)
    parameter, ///< a Param at its sample
    midi,      ///< a parsed MIDI message (task 2)
    tempo,     ///< the host's tempo from its sample, `bpm` (task 2)
};

/// A parsed MIDI message's kind (the plugin parses the bytes).
enum class MidiKind : std::uint8_t
{
    noteOn,          ///< number: the key; value: the velocity (0: a note-off)
    noteOff,         ///< number: the key
    controller,      ///< number: the CC; value: 0-127
    pitchBend,       ///< value: 0-16383
    channelPressure, ///< value: 0-127
    polyPressure,    ///< number: the key; value: 0-127 (ignored)
    programChange,   ///< number: the program (M1.10's)
};

/// A parsed MIDI message. The engine reads the notes, CC 64 (the pedal),
/// CC 1 (the mod wheel), channel pressure, CC 120 and 123 (All Sound Off and
/// All Notes Off: every note released, the pedal's state kept), CC 121 (Reset
/// All Controllers: the bend centred, the pedal up, the wheel and pressure at
/// 0) and the bend. Every other CC is the parameter layer's (M1.9). Every
/// channel is played; a note is its channel and key, and everything above is
/// its channel's.
struct MidiMessage
{
    MidiKind kind = MidiKind::noteOn;
    std::uint8_t channel = 0; ///< 0-15
    int number = 60;
    int value = 100;
};

/// An event at a sample offset within the block it is passed with. A list
/// is sorted by offset. An offset at or past the block's end takes effect
/// after its last sample; notes, the pedal, the bend, the arpeggiator's tempo
/// and task 2's parameters at its last sample. `note.offset` is ignored:
/// `offset` is the event's.
struct EngineEvent
{
    std::size_t offset = 0;
    EventKind kind = EventKind::note;
    VoiceEvent note{};
    Param param = Param::cutoff;
    std::uint8_t index = 0;
    float value = 0.0f;
    MidiMessage midi{};
    double bpm = 120.0;
};

/// An event's sample in the chunk that starts at `base` and is `n` long: one
/// before the chunk at its start, one past it at its end. `ratio` is the
/// chunk's samples per host sample (`n` counts them; offsets and `base` are the
/// host's).
[[nodiscard]] constexpr std::size_t eventSample(const EngineEvent& e, std::size_t base, std::size_t n,
                                                std::size_t ratio = 1) noexcept
{
    return std::min(std::min(e.offset - std::min(e.offset, base), n) * ratio, n);
}

} // namespace anoesis::dsp::engine
