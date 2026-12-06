// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/control/note_value.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace brutalis
{

/// An output's law: an engine input from the values of at most two rows, `a`
/// and `b`, each in its row's own range (docs/interop/parameter-table.md).
using Law = float (*)(float a, float b) noexcept;

// ---------------------------------------------------------------------------
// The menus, in Sylenth1's menu order (the preset template's k/(n-1) values),
// each entry tied to the engine's enum by its law (parameter_laws.cpp).

inline constexpr std::array<std::string_view, 8> oscWaveLabels{
    "Sine", "Saw", "Triangle", "Pulse", "HPulse", "QPulse", "TriSaw", "Noise",
};
inline constexpr std::array<std::string_view, 11> lfoWaveLabels{
    "Sine", "Saw", "Ramp", "Triangle", "Pulse", "HPulse", "QPulse", "TriSaw", "Lorenz", "S&H", "Smooth",
};
inline constexpr std::array<std::string_view, 3> filterAInputLabels{"A", "A+B", "-"};
inline constexpr std::array<std::string_view, 3> filterBInputLabels{"B", "B+A", "-"};
inline constexpr std::array<std::string_view, 4> filterTypeLabels{"Bypass", "Lowpass", "Bandpass", "Highpass"};
inline constexpr std::array<std::string_view, 2> filterSlopeLabels{"12 dB", "24 dB"};
inline constexpr std::array<std::string_view, 2> portamentoModeLabels{"Slide", "Normal"};
inline constexpr std::array<std::string_view, 10> arpModeLabels{
    "Up", "Down", "Up/Down", "Up/Down2", "Down/Up", "Down/Up2", "Random", "Ordered", "Step", "Chord",
};
inline constexpr std::array<std::string_view, 5> arpVelocityLabels{"Key", "Hold", "Step", "Step+Key", "Step+Hold"};
inline constexpr std::array<std::string_view, 5> distortionTypeLabels{
    "Overdrive", "Foldback", "Clip", "Decimate", "Bitcrush",
};
inline constexpr std::array<std::string_view, 2> chorusModeLabels{"Single", "Dual"};
inline constexpr std::array<std::string_view, 2> eqModeLabels{"1-Pole", "2-Pole"};

/// The host steps of a menu Phase 2 extends (the oscillator's and the LFO's
/// waveforms, the filter's type, the arpeggiator's mode, the distortion's
/// type): appending an entry moves no stored or automated host value. The
/// spare entries play and show the last real one.
inline constexpr int extensibleMenuSteps = 16;

// ---------------------------------------------------------------------------
// The note lists a synced control steps through.

enum class NoteList : std::uint8_t
{
    none,
    lfo,   ///< dsp::syncNoteValues, 8/1D to 1/64T (30; the template's reach 1/256T: S1)
    delay, ///< effects::delaySyncNoteValues, 1/64 to 1/2 (16)
    arp,   ///< dsp::syncNoteValues from 1/1 to 1/64 (19, the converter's count)
};

/// dsp::syncNoteValues' index of the arpeggiator's longest value, 1/1, and
/// the arpeggiator list's length.
inline constexpr std::size_t arpFirstNote = 10;
inline constexpr std::size_t arpNoteCount = 19;

/// A note list's length and its entries (an entry past the end is the last).
[[nodiscard]] std::size_t noteCount(NoteList list) noexcept;
[[nodiscard]] anoesis::dsp::NoteValue noteOf(NoteList list, std::size_t entry) noexcept;
/// "1/4", "1/8D", "4/1T".
[[nodiscard]] std::string noteLabel(anoesis::dsp::NoteValue v);

// ---------------------------------------------------------------------------
// The laws. `a` is the first row's value, `b` the second's.

namespace law
{
float same(float a, float b) noexcept;            ///< a
float tenth(float a, float b) noexcept;           ///< a / 10: Volume, Pan, Stereo, Sustain, Size, Damp, Smear
float hundredth(float a, float b) noexcept;       ///< a / 100: the percentages
float tenTimes(float a, float b) noexcept;        ///< 10 a: a 0-1 row to the knob's 0-10 (the LFO's Rate)
float mixInternal(float a, float b) noexcept;     ///< a x 1.5, Mix's internal units (X1)
float stageSeconds(float a, float b) noexcept;    ///< 25 s (a / 10)^4.64 (E1, K9)
float detune(float a, float b) noexcept;          ///< 3.3219 (a / 10)^2 g(b) semitones (O13)
float driveGain(float a, float b) noexcept;       ///< 0 to +24 dB, linear in dB (F8)
float oscWave(float a, float b) noexcept;         ///< menu entry -> dsp::Waveform
float lfoWave(float a, float b) noexcept;         ///< menu entry -> dsp::LfoWaveform
float filterInput(float a, float b) noexcept;     ///< menu entry -> dsp::FilterInput
float filterBypass(float a, float b) noexcept;    ///< Type is Bypass
float filterResponse(float a, float b) noexcept;  ///< Type and 12/24 -> dsp::FilterResponse
float portamentoMode(float a, float b) noexcept;  ///< Slide (0), Normal (1) -> 1, 0
float arpMode(float a, float b) noexcept;         ///< entry, held to the 10
float arpVelocity(float a, float b) noexcept;     ///< entry, held to the 5
float distortionType(float a, float b) noexcept;  ///< entry, held to the 5
float lfoSyncIndex(float a, float b) noexcept;    ///< a 0-1 knob -> syncNoteValues index
float delaySyncIndex(float a, float b) noexcept;  ///< a 0-1 knob -> delaySyncNoteValues index
float arpSyncIndex(float a, float b) noexcept;    ///< a 0-1 knob -> syncNoteValues index, 1/1-1/64
float lfoListEntry(float a, float b) noexcept;    ///< a choice entry of the LFO list -> its index
float delaySeconds(float a, float b) noexcept;    ///< 1-1000 ms, exponential (DL2), as seconds
float arpMilliseconds(float a, float b) noexcept; ///< 2000 ms x 64^-a: the list's 1/1 to 1/64 at 120 BPM (S4)
float chorusHz(float a, float b) noexcept;        ///< 0.01 Hz x 2750^a (CH4)
float eqBoostDb(float a, float b) noexcept;       ///< eqBoostDbFor(a / 15)
float eqBassHz(float a, float b) noexcept;        ///< eqBassHzFor(a)
float eqTrebleHz(float a, float b) noexcept;      ///< eqTrebleHzFor(a)
float thresholdDb(float a, float b) noexcept;     ///< compressorThresholdDbFor((a + 30) / 30)
float ratio(float a, float b) noexcept;           ///< compressorRatioFor(a)
float attackSeconds(float a, float b) noexcept;   ///< compressorAttackSecondsFor(a)
float releaseSeconds(float a, float b) noexcept;  ///< compressorReleaseSecondsFor(a)
// Shown only:
float lfoHz(float a, float b) noexcept;     ///< lfoRateHz(10 a)
float delayMs(float a, float b) noexcept;   ///< delaySeconds() in ms
float attackMs(float a, float b) noexcept;  ///< attackSeconds() in ms
float releaseMs(float a, float b) noexcept; ///< releaseSeconds() in ms
float lowCutHz(float a, float b) noexcept;  ///< delayLowCutHzFor(a)
float highCutHz(float a, float b) noexcept; ///< delayHighCutHzFor(a)
} // namespace law

} // namespace brutalis
