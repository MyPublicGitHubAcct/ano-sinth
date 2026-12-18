// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Brutalis's full parameter table, a prototype (M1.9 task 2, stage 1;
// docs/interop/parameter-table.md). Every host parameter (a row) and every
// engine input it reaches (an output), with each law, text and default.
//
// The table's shape, which every candidate shares:
// - A **row** is a host parameter: ID, name, kind, range, steps, default,
//   text, group. Its range is the display's when the display is linear in
//   the host value (a 0-10 knob, 0-100 %, -30-0 dB), and the host value 0-1
//   otherwise (Hz, ms or a note value on an exponential or stepped law), so
//   the binding's value is always linear in the host's.
// - An **output** is one engine input, a (Param, index), and the law that
//   computes it from at most two rows. Most read one row. Three read two:
//   Detune (with the slot's Voices, for g(N)), the filter's response and
//   bypass (Type with 12/24 dB), and, with one knob per synced control, its
//   free and synced values (each reads the knob alone; Sync picks in the
//   engine). The global Sync row feeds three outputs.
// - An output is sent only when its value changes, as one event.
// - Every (Param, index) is an output of exactly one row's law, or stated not
//   to be a host parameter (exclusions), checked by a static_assert.
//
// Axes (the expected recommendation first in each, and the default):
// - SyncedKnobs: oneKnob (a synced control is one host parameter, read through
//   the note list with Sync on and its free law with Sync off: Sylenth1's one
//   field per knob, S14) | twoRows (a free row and a synced row per control).
// - ChoiceMapping: rounded (entry k at k/(n-1), the nearest wins: JUCE's
//   NormalisableRange, as task 1 built) | bands (entry floor(v n): the VST3
//   SDK's discrete reading).
// - Capacity, for a menu a Phase 2 registry extends (the oscillator and LFO
//   waveforms, the filter type, the arpeggiator's mode, the distortion's
//   type): sixteen (16 host steps, the entries past the real ones playing
//   and showing the last) | exact (n steps) | thirtyTwo.
//
// Placeholders (named in each row): every law the inventory hasn't settled,
// with the question that settles it.

#pragma once

#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/effects/delay.hpp>
#include <anoesis/dsp/engine/engine_event.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace anoesis::test::table
{

namespace lib = anoesis::dsp::engine;
using lib::Param;

enum class SyncedKnobs : std::uint8_t
{
    oneKnob,
    twoRows,
};

enum class ChoiceMapping : std::uint8_t
{
    rounded,
    bands,
};

enum class Capacity : std::uint8_t
{
    sixteen,
    exact,
    thirtyTwo,
};

struct Settings
{
    SyncedKnobs synced = SyncedKnobs::oneKnob;
    ChoiceMapping choices = ChoiceMapping::rounded;
    Capacity capacity = Capacity::sixteen;
};

[[nodiscard]] constexpr int capacityOf(Capacity c, int entries) noexcept
{
    if (c == Capacity::sixteen)
    {
        return entries > 16 ? entries : 16;
    }
    if (c == Capacity::thirtyTwo)
    {
        return entries > 32 ? entries : 32;
    }
    return entries;
}

enum class Kind : std::uint8_t
{
    continuous,
    stepped,
    toggle,
    choice,
};

enum class Group : std::uint8_t
{
    oscillators,
    filters,
    envelopes,
    mixer,
    modulation,
    voicing,
    arpeggiator,
    effects,
};
inline constexpr std::size_t groupCount = 8;

/// How a row's value is shown (and parsed back).
enum class Text : std::uint8_t
{
    number,    ///< two decimals: the LCD's 0.00-10.00
    integer,   ///< a whole number
    signedInt, ///< a whole number with its sign
    percent,   ///< "50.00 %"
    ms,        ///< the row's value, "12.00 ms"
    db,        ///< the row's value, "-6.00 dB"
    degrees,   ///< "90.00 deg"
    dashZero,  ///< a whole number, "-" at 0 (Wrap, a step's Velocity)
    label,     ///< a choice's entry
    onOff,     ///< a toggle
    hzLaw,     ///< the law's Hz (a 0-1 row)
    msLaw,     ///< the law's ms (a 0-1 row)
    ratioLaw,  ///< the law's R, "4.00:1"
    note,      ///< a note value from the row's list (a synced row)
    lfoRate,   ///< one knob: a note value with Sync on, Hz with it off
    delayTime, ///< one knob: a note value with Sync on, ms with it off
    arpTime,   ///< one knob: a note value with Sync on, ms with it off
};

/// The note lists a synced control steps through.
enum class NoteList : std::uint8_t
{
    none,
    lfo,   ///< syncNoteValues, 8/1D to 1/64T (30; the template's reach 1/256T: S1)
    delay, ///< effects::delaySyncNoteValues, 1/64 to 1/2 (16)
    arp,   ///< syncNoteValues from 1/1 to 1/64 (19, the converter's count)
};

using Law = float (*)(float a, float b) noexcept;

/// One host parameter.
struct Row
{
    std::string_view id;
    std::string_view name;
    Kind kind = Kind::continuous;
    float minimum = 0.0f;
    float maximum = 10.0f;
    float defaultValue = 0.0f;
    int steps = 0; ///< stepped and choice rows: host steps (a choice's capacity)
    Group group = Group::oscillators;
    Text text = Text::number;
    std::span<const std::string_view> labels; ///< a choice's real entries, menu order
    NoteList notes = NoteList::none;
    /// What hzLaw, msLaw and ratioLaw rows show (and the free side of a
    /// one-knob synced row): Hz, ms or R from the row's value.
    Law shown = nullptr;
    /// The inventory question a placeholder law or default waits on; empty
    /// when the law is decided and the default has a source.
    std::string_view placeholder;
};

/// One engine input and its law.
struct Output
{
    Param param = Param::cutoff;
    std::uint8_t index = 0;
    Law law = nullptr;
    int a = -1; ///< the row the law reads first
    int b = -1; ///< the second, or -1
};

/// Why an engine input is no host parameter.
enum class Reason : std::uint8_t
{
    interfaceState, ///< kept with the session, outside the preset (task 4)
    globalSetting,  ///< kept per user (task 4)
    presetState,    ///< a menu stored by key, or fixed (M1.5 task 5)
};

struct Exclusion
{
    Param param = Param::cutoff;
    Reason reason = Reason::presetState;
    std::string_view why;
};

inline constexpr std::array exclusions{
    Exclusion{
        .param = Param::solo,
        .reason = Reason::interfaceState,
        .why = "Solo: interface state (M1.4 task 5)",
    },
    Exclusion{
        .param = Param::partSelect,
        .reason = Reason::interfaceState,
        .why = "Part select: interface state (M1.4 task 5)",
    },
    Exclusion{
        .param = Param::masterTune,
        .reason = Reason::globalSetting,
        .why = "Master tuning: global (v3's Settings.xml)",
    },
    Exclusion{
        .param = Param::routeSource,
        .reason = Reason::presetState,
        .why = "the misc sources: menus stored by key; the others fixed (slotOwners)",
    },
    Exclusion{
        .param = Param::routeDestination,
        .reason = Reason::presetState,
        .why = "the 16 destinations: menus stored by key",
    },
};

/// The indices a Param takes: 2 parts, 4 slots, 16 steps or slots, 2
/// envelopes, LFOs or delay sides; else 1.
[[nodiscard]] constexpr std::size_t indexCount(Param p) noexcept
{
    using enum Param;
    if (p == cutoff || p == resonance || p == mix || p == ampAttack || p == ampDecay || p == ampSustain ||
        p == ampRelease || p == filterInput || p == filterBypass || p == filterResponse || p == filterDrive ||
        p == modAttack || p == modDecay || p == modSustain || p == modRelease || p == lfoWaveform || p == lfoRate ||
        p == lfoGain || p == lfoOffset || p == lfoFree || p == lfoSyncTime || p == delaySyncTime || p == delayTime)
    {
        return 2;
    }
    if (p >= slotVolume && p <= slotStereo)
    {
        return 4;
    }
    if (p == stepVelocity || p == stepTranspose || p == stepHold || p == routeSource || p == routeDestination ||
        p == routeAmount)
    {
        return 16;
    }
    return 1;
}

inline constexpr std::size_t paramCount = static_cast<std::size_t>(Param::count);

// ---------------------------------------------------------------------------
// Menus, in Sylenth1's menu order (the template's k/(n-1) values), each entry
// tied to the engine's enum by the law (table_candidates.cpp, static_asserts).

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

// ---------------------------------------------------------------------------
// The laws (table_candidates.cpp). `a` is the first row's value, `b` the
// second's.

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
float delayListEntry(float a, float b) noexcept;  ///< a choice entry of the delay list
float arpListEntry(float a, float b) noexcept;    ///< a choice entry of the arp list -> syncNoteValues index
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

/// syncNoteValues' index of the arpeggiator's longest value, 1/1.
inline constexpr std::size_t arpFirstNote = 10;
inline constexpr std::size_t arpNoteCount = 19;

// ---------------------------------------------------------------------------
// The table.

struct Table
{
    std::vector<Row> rows;
    std::vector<Output> outputs;
};

namespace detail
{

inline constexpr std::array<std::string_view, 4> slotIds{"osc.a1", "osc.a2", "osc.b1", "osc.b2"};
inline constexpr std::array<std::string_view, 4> slotNames{"Osc A1", "Osc A2", "Osc B1", "Osc B2"};

/// "<prefix>.<suffix>" for IDs and "<prefix> <suffix>" for names, built at
/// compile time into fixed storage: rows hold string_views into it.
struct Names
{
    std::array<std::array<char, 48>, 400> text{};
    std::size_t used = 0;

    constexpr std::string_view join(std::string_view a, char sep, std::string_view b)
    {
        auto& t = text[used++];
        std::size_t n = 0;
        for (const char c : a)
        {
            t[n++] = c;
        }
        t[n++] = sep;
        for (const char c : b)
        {
            t[n++] = c;
        }
        return {t.data(), n};
    }
};

} // namespace detail

/// Builds the table, its composed IDs and names in `n`, which must outlive
/// it. constexpr, so a static_assert can check its coverage.
[[nodiscard]] constexpr Table makeTable(Settings s, detail::Names& n)
{
    Table t;
    auto& rows = t.rows;
    auto& outs = t.outputs;
    const auto add = [&](Row r) -> int
    {
        rows.push_back(r);
        return static_cast<int>(rows.size()) - 1;
    };
    const auto out = [&](Param p, std::size_t index, Law l, int a, int b = -1)
    {
        outs.push_back(Output{.param = p, .index = static_cast<std::uint8_t>(index), .law = l, .a = a, .b = b});
    };
    const auto knob = [](std::string_view id, std::string_view name, Group g, float def, float lo = 0.0f,
                         float hi = 10.0f, std::string_view ph = {})
    {
        return Row{
            .id = id,
            .name = name,
            .minimum = lo,
            .maximum = hi,
            .defaultValue = def,
            .group = g,
            .placeholder = ph,
        };
    };
    const auto percent = [](std::string_view id, std::string_view name, Group g, float def)
    {
        return Row{
            .id = id,
            .name = name,
            .maximum = 100.0f,
            .defaultValue = def,
            .group = g,
            .text = Text::percent,
        };
    };
    const auto toggle = [](std::string_view id, std::string_view name, Group g, bool def)
    {
        return Row{
            .id = id,
            .name = name,
            .kind = Kind::toggle,
            .maximum = 1.0f,
            .defaultValue = def ? 1.0f : 0.0f,
            .group = g,
            .text = Text::onOff,
        };
    };
    const auto stepped = [](std::string_view id, std::string_view name, Group g, float lo, float hi, float def,
                            Text text = Text::integer)
    {
        return Row{
            .id = id,
            .name = name,
            .kind = Kind::stepped,
            .minimum = lo,
            .maximum = hi,
            .defaultValue = def,
            .steps = static_cast<int>(hi - lo) + 1,
            .group = g,
            .text = text,
        };
    };
    // A menu: `extensible` ones take the capacity setting.
    const auto menu = [&](std::string_view id, std::string_view name, Group g, std::span<const std::string_view> labels,
                          float def, bool extensible)
    {
        const int count = static_cast<int>(labels.size());
        const int cap = extensible ? capacityOf(s.capacity, count) : count;
        return Row{
            .id = id,
            .name = name,
            .kind = Kind::choice,
            .maximum = static_cast<float>(cap - 1),
            .defaultValue = def,
            .steps = cap,
            .group = g,
            .text = Text::label,
            .labels = labels,
        };
    };
    const auto unit = [](std::string_view id, std::string_view name, Group g, float def, Text text, Law shown,
                         std::string_view ph = {})
    {
        return Row{
            .id = id,
            .name = name,
            .maximum = 1.0f,
            .defaultValue = def,
            .group = g,
            .text = text,
            .shown = shown,
            .placeholder = ph,
        };
    };
    using enum Param;
    using G = Group;

    // The oscillators. Init: A1 a Saw, one voice, Volume 10; the others at 0
    // voices (V9). Retrig on at Phase 0 (oscillator-phase.md).
    for (std::size_t k = 0; k < 4; ++k)
    {
        const auto id = detail::slotIds[k];
        const auto nm = detail::slotNames[k];
        const bool first = k == 0;
        out(slotWaveform, k, law::oscWave,
            add(menu(n.join(id, '.', "wave"), n.join(nm, ' ', "Wave"), G::oscillators, oscWaveLabels, 1.0f, true)));
        const int voices = add(stepped(n.join(id, '.', "voices"), n.join(nm, ' ', "Voices"), G::oscillators, 0.0f, 8.0f,
                                       first ? 1.0f : 0.0f));
        out(slotVoices, k, law::same, voices);
        out(slotOctave, k, law::same,
            add(stepped(n.join(id, '.', "octave"), n.join(nm, ' ', "Octave"), G::oscillators, -3.0f, 3.0f, 0.0f,
                        Text::signedInt)));
        out(slotNote, k, law::same,
            add(stepped(n.join(id, '.', "note"), n.join(nm, ' ', "Note"), G::oscillators, -7.0f, 7.0f, 0.0f,
                        Text::signedInt)));
        out(slotFine, k, law::same,
            add(knob(n.join(id, '.', "fine"), n.join(nm, ' ', "Fine"), G::oscillators, 0.0f, -1.0f, 1.0f, "O3")));
        out(slotVolume, k, law::tenth,
            add(knob(n.join(id, '.', "volume"), n.join(nm, ' ', "Volume"), G::oscillators, 10.0f, 0.0f, 10.0f,
                     "O4, O5")));
        out(slotPan, k, law::tenth,
            add(knob(n.join(id, '.', "pan"), n.join(nm, ' ', "Pan"), G::oscillators, 0.0f, -10.0f, 10.0f, "O6")));
        out(slotDetune, k, law::detune,
            add(knob(n.join(id, '.', "detune"), n.join(nm, ' ', "Detune"), G::oscillators, 0.0f, 0.0f, 10.0f, "O13")),
            voices);
        out(slotStereo, k, law::tenth,
            add(knob(n.join(id, '.', "stereo"), n.join(nm, ' ', "Stereo"), G::oscillators, 0.0f, 0.0f, 10.0f, "O14")));
        auto phase = knob(n.join(id, '.', "phase"), n.join(nm, ' ', "Phase"), G::oscillators, 0.0f, 0.0f, 360.0f);
        phase.text = Text::degrees;
        out(slotPhase, k, law::same, add(phase));
        out(slotRetrigger, k, law::same,
            add(toggle(n.join(id, '.', "retrig"), n.join(nm, ' ', "Retrig"), G::oscillators, true)));
        out(slotInvert, k, law::same,
            add(toggle(n.join(id, '.', "invert"), n.join(nm, ' ', "Invert"), G::oscillators, false)));
    }

    // The filters. Init: each on its own part, Lowpass 24 dB (V9), Cutoff 5
    // (F26), Resonance and Drive 0.
    for (std::size_t k = 0; k < 2; ++k)
    {
        const std::string_view id = k == 0 ? "filter.a" : "filter.b";
        const std::string_view nm = k == 0 ? "Filter A" : "Filter B";
        out(filterInput, k, law::filterInput,
            add(menu(n.join(id, '.', "input"), n.join(nm, ' ', "Input"), G::filters,
                     k == 0 ? std::span<const std::string_view>{filterAInputLabels}
                            : std::span<const std::string_view>{filterBInputLabels},
                     0.0f, false)));
        const int type =
            add(menu(n.join(id, '.', "type"), n.join(nm, ' ', "Type"), G::filters, filterTypeLabels, 1.0f, true));
        const int slope =
            add(menu(n.join(id, '.', "slope"), n.join(nm, ' ', "Slope"), G::filters, filterSlopeLabels, 1.0f, false));
        out(filterBypass, k, law::filterBypass, type, slope);
        out(filterResponse, k, law::filterResponse, type, slope);
        out(cutoff, k, law::same, add(knob(n.join(id, '.', "cutoff"), n.join(nm, ' ', "Cutoff"), G::filters, 5.0f)));
        out(resonance, k, law::same,
            add(knob(n.join(id, '.', "resonance"), n.join(nm, ' ', "Resonance"), G::filters, 0.0f)));
        out(filterDrive, k, law::driveGain,
            add(knob(n.join(id, '.', "drive"), n.join(nm, ' ', "Drive"), G::filters, 0.0f, 0.0f, 10.0f, "F8")));
    }
    out(controlCutoff, 0, law::same, add(knob("filter_control.cutoff", "Filter Control Cutoff", G::filters, 5.0f)));
    out(controlResonance, 0, law::same,
        add(knob("filter_control.resonance", "Filter Control Resonance", G::filters, 0.0f)));
    out(keytrack, 0, law::same, add(knob("filter_control.keytrack", "Filter Control Keytrack", G::filters, 0.0f)));
    {
        auto warm = toggle("filter_control.warm_drive", "Warm Drive", G::filters, true);
        warm.placeholder = "V9";
        out(warmDrive, 0, law::same, add(warm));
    }

    // The amp envelopes: the engine's fresh state (A, D and R 0, S 10) until
    // the Clear patch is read (V9).
    for (std::size_t k = 0; k < 2; ++k)
    {
        const std::string_view id = k == 0 ? "amp_env.a" : "amp_env.b";
        const std::string_view nm = k == 0 ? "AmpEnv A" : "AmpEnv B";
        out(ampAttack, k, law::stageSeconds,
            add(knob(n.join(id, '.', "attack"), n.join(nm, ' ', "Attack"), G::envelopes, 0.0f, 0.0f, 10.0f, "E1")));
        out(ampDecay, k, law::stageSeconds,
            add(knob(n.join(id, '.', "decay"), n.join(nm, ' ', "Decay"), G::envelopes, 0.0f, 0.0f, 10.0f, "E1")));
        out(ampSustain, k, law::tenth,
            add(knob(n.join(id, '.', "sustain"), n.join(nm, ' ', "Sustain"), G::envelopes, 10.0f, 0.0f, 10.0f, "E4")));
        out(ampRelease, k, law::stageSeconds,
            add(knob(n.join(id, '.', "release"), n.join(nm, ' ', "Release"), G::envelopes, 0.0f, 0.0f, 10.0f, "E1")));
    }

    // The mixer: internal 10 (unity) until read (X2), so shown 10 / 1.5.
    out(mix, 0, law::mixInternal, add(knob("mix.a", "Mix A", G::mixer, 10.0f / 1.5f, 0.0f, 10.0f, "X1, X2")));
    out(mix, 1, law::mixInternal, add(knob("mix.b", "Mix B", G::mixer, 10.0f / 1.5f, 0.0f, 10.0f, "X1, X2")));
    out(mainVolume, 0, law::tenth, add(knob("main.volume", "Main Volume", G::mixer, 10.0f, 0.0f, 10.0f, "X6")));

    // The mod envelopes: as the amp envelopes' (E1-E4).
    for (std::size_t k = 0; k < 2; ++k)
    {
        const std::string_view id = k == 0 ? "mod_env.1" : "mod_env.2";
        const std::string_view nm = k == 0 ? "ModEnv 1" : "ModEnv 2";
        out(modAttack, k, law::stageSeconds,
            add(knob(n.join(id, '.', "attack"), n.join(nm, ' ', "Attack"), G::modulation, 0.0f, 0.0f, 10.0f, "E1")));
        out(modDecay, k, law::stageSeconds,
            add(knob(n.join(id, '.', "decay"), n.join(nm, ' ', "Decay"), G::modulation, 0.0f, 0.0f, 10.0f, "E1")));
        out(modSustain, k, law::tenth,
            add(knob(n.join(id, '.', "sustain"), n.join(nm, ' ', "Sustain"), G::modulation, 10.0f, 0.0f, 10.0f, "E4")));
        out(modRelease, k, law::stageSeconds,
            add(knob(n.join(id, '.', "release"), n.join(nm, ' ', "Release"), G::modulation, 0.0f, 0.0f, 10.0f, "E1")));
    }

    // Sync, for the LFOs, the delay and the arpeggiator (manual p. 12).
    const int sync = add(toggle("tempo.sync", "Sync", G::modulation, false));
    out(lfoSync, 0, law::same, sync);
    out(delaySync, 0, law::same, sync);
    out(arpSync, 0, law::same, sync);

    // The LFOs. Rate: one knob 0-1, the knob's 0-10 to the engine (L6's law
    // there) and the synced list's entry; Free off, Gain 10, Offset 0.
    for (std::size_t k = 0; k < 2; ++k)
    {
        const std::string_view id = k == 0 ? "lfo.1" : "lfo.2";
        const std::string_view nm = k == 0 ? "LFO 1" : "LFO 2";
        out(lfoWaveform, k, law::lfoWave,
            add(menu(n.join(id, '.', "wave"), n.join(nm, ' ', "Wave"), G::modulation, lfoWaveLabels, 0.0f, true)));
        if (s.synced == SyncedKnobs::oneKnob)
        {
            auto rate = unit(n.join(id, '.', "rate"), n.join(nm, ' ', "Rate"), G::modulation, 0.5f, Text::lfoRate,
                             law::lfoHz, "L6, S1");
            rate.notes = NoteList::lfo;
            const int r = add(rate);
            out(lfoRate, k, law::tenTimes, r);
            out(lfoSyncTime, k, law::lfoSyncIndex, r);
        }
        else
        {
            out(lfoRate, k, law::tenTimes,
                add(unit(n.join(id, '.', "rate"), n.join(nm, ' ', "Rate"), G::modulation, 0.5f, Text::hzLaw, law::lfoHz,
                         "L6")));
            auto synced =
                menu(n.join(id, '.', "rate_sync"), n.join(nm, ' ', "Rate Sync"), G::modulation, {}, 15.0f, false);
            synced.notes = NoteList::lfo;
            synced.text = Text::note;
            synced.steps = static_cast<int>(dsp::syncNoteValues.size());
            synced.maximum = static_cast<float>(synced.steps - 1);
            out(lfoSyncTime, k, law::lfoListEntry, add(synced));
        }
        out(lfoGain, k, law::same, add(knob(n.join(id, '.', "gain"), n.join(nm, ' ', "Gain"), G::modulation, 10.0f)));
        out(lfoOffset, k, law::same,
            add(knob(n.join(id, '.', "offset"), n.join(nm, ' ', "Offset"), G::modulation, 0.0f, -10.0f, 10.0f)));
        out(lfoFree, k, law::same, add(toggle(n.join(id, '.', "free"), n.join(nm, ' ', "Free"), G::modulation, false)));
    }

    // The 16 amounts, -10 to +10, linear (M5), default 0.
    constexpr std::array<std::string_view, 8> owners{
        "mod.mod_env_1", "mod.mod_env_2", "mod.lfo_1",   "mod.lfo_2",
        "mod.misc_1a",   "mod.misc_1b",   "mod.misc_2a", "mod.misc_2b",
    };
    constexpr std::array<std::string_view, 8> ownerNames{
        "ModEnv 1", "ModEnv 2", "LFO 1", "LFO 2", "Misc 1A", "Misc 1B", "Misc 2A", "Misc 2B",
    };
    for (std::size_t slot = 0; slot < 16; ++slot)
    {
        const bool second = slot % 2 == 1;
        out(routeAmount, slot, law::same,
            add(knob(n.join(owners[slot / 2], '.', second ? "amount_2" : "amount_1"),
                     n.join(ownerNames[slot / 2], ' ', second ? "Amount 2" : "Amount 1"), G::modulation, 0.0f, -10.0f,
                     10.0f)));
    }

    // Voicing: 3 voices (IP1: the init patch plays three notes of a chord;
    // docs/interop/init-patch.md), poly, no glide, Normal, a bend of 2 (K13's
    // default is unknown).
    out(polyphony, 0, law::same, add(stepped("voice.polyphony", "Polyphony", G::voicing, 0.0f, 16.0f, 3.0f)));
    out(monoLegato, 0, law::same, add(toggle("voice.mono_legato", "Mono Legato", G::voicing, false)));
    out(portamento, 0, law::stageSeconds,
        add(knob("voice.portamento", "Portamento", G::voicing, 0.0f, 0.0f, 10.0f, "K9")));
    out(portamentoMode, 0, law::portamentoMode,
        add(menu("voice.portamento_mode", "Portamento Mode", G::voicing, portamentoModeLabels, 1.0f, false)));
    auto bend = stepped("voice.bend_range", "Bend Range", G::voicing, 0.0f, 24.0f, 2.0f);
    bend.placeholder = "K13";
    out(bendRange, 0, law::same, add(bend));

    // The arpeggiator (M1.6 task 5): off; Up; Key; 1/16; Gate 50 %; Swing 0;
    // Octave 1; Wrap 0; the steps at Transpose 0, Velocity 127, Hold off.
    out(arpSwitch, 0, law::same, add(toggle("arp.on", "Arp On", G::arpeggiator, false)));
    out(arpMode, 0, law::arpMode, add(menu("arp.mode", "Arp Mode", G::arpeggiator, arpModeLabels, 0.0f, true)));
    out(arpVelocity, 0, law::arpVelocity,
        add(menu("arp.velocity", "Arp Velocity", G::arpeggiator, arpVelocityLabels, 0.0f, false)));
    if (s.synced == SyncedKnobs::oneKnob)
    {
        // 1/16 is the arp list's entry 12 of 18; with Sync off, 125 ms (the
        // clock's default, and 1/16 at 120 BPM).
        auto time =
            unit("arp.time", "Arp Time", G::arpeggiator, 12.0f / 18.0f, Text::arpTime, law::arpMilliseconds, "S1, S4");
        time.notes = NoteList::arp;
        const int r = add(time);
        out(arpTime, 0, law::arpSyncIndex, r);
        out(arpTimeMilliseconds, 0, law::arpMilliseconds, r);
    }
    else
    {
        auto synced = menu("arp.time_sync", "Arp Time Sync", G::arpeggiator, {}, 12.0f, false);
        synced.notes = NoteList::arp;
        synced.text = Text::note;
        synced.steps = static_cast<int>(arpNoteCount);
        synced.maximum = static_cast<float>(arpNoteCount - 1);
        out(arpTime, 0, law::arpListEntry, add(synced));
        // 125 ms, the clock's default.
        out(arpTimeMilliseconds, 0, law::arpMilliseconds,
            add(unit("arp.time", "Arp Time", G::arpeggiator, 12.0f / 18.0f, Text::msLaw, law::arpMilliseconds, "S4")));
    }
    out(arpGate, 0, law::hundredth, add(percent("arp.gate", "Arp Gate", G::arpeggiator, 50.0f)));
    const auto swing = knob("arp.swing", "Arp Swing", G::arpeggiator, 0.0f, 0.0f, 200.0f, "AR15");
    out(arpSwing, 0, law::same, add(swing));
    out(arpOctave, 0, law::same, add(stepped("arp.octave", "Arp Octave", G::arpeggiator, 1.0f, 4.0f, 1.0f)));
    out(arpWrap, 0, law::same, add(stepped("arp.wrap", "Arp Wrap", G::arpeggiator, 0.0f, 16.0f, 0.0f, Text::dashZero)));
    constexpr std::array<std::string_view, 16> stepIds{
        "arp.step_01", "arp.step_02", "arp.step_03", "arp.step_04", "arp.step_05", "arp.step_06",
        "arp.step_07", "arp.step_08", "arp.step_09", "arp.step_10", "arp.step_11", "arp.step_12",
        "arp.step_13", "arp.step_14", "arp.step_15", "arp.step_16",
    };
    constexpr std::array<std::string_view, 16> stepNames{
        "Arp Step 1",  "Arp Step 2",  "Arp Step 3",  "Arp Step 4",  "Arp Step 5",  "Arp Step 6",
        "Arp Step 7",  "Arp Step 8",  "Arp Step 9",  "Arp Step 10", "Arp Step 11", "Arp Step 12",
        "Arp Step 13", "Arp Step 14", "Arp Step 15", "Arp Step 16",
    };
    for (std::size_t step = 0; step < 16; ++step)
    {
        out(stepTranspose, step, law::same,
            add(stepped(n.join(stepIds[step], '.', "transpose"), n.join(stepNames[step], ' ', "Transpose"),
                        G::arpeggiator, -24.0f, 24.0f, 0.0f, Text::signedInt)));
        out(stepVelocity, step, law::same,
            add(stepped(n.join(stepIds[step], '.', "velocity"), n.join(stepNames[step], ' ', "Velocity"),
                        G::arpeggiator, 0.0f, 127.0f, 127.0f, Text::dashZero)));
        out(stepHold, step, law::same,
            add(toggle(n.join(stepIds[step], '.', "hold"), n.join(stepNames[step], ' ', "Hold"), G::arpeggiator,
                       false)));
    }

    // The effects, each off (CN6), with the init values the write-ups used.
    out(distortionOn, 0, law::same, add(toggle("fx.distortion.on", "Distortion On", G::effects, false)));
    out(distortionType, 0, law::distortionType,
        add(menu("fx.distortion.type", "Distortion Type", G::effects, distortionTypeLabels, 0.0f, true)));
    out(distortionAmount, 0, law::same,
        add(knob("fx.distortion.amount", "Distortion Amount", G::effects, 5.0f, 0.0f, 10.0f, "DS2")));
    out(distortionMix, 0, law::hundredth, add(percent("fx.distortion.mix", "Distortion Dry/Wet", G::effects, 100.0f)));

    out(phaserOn, 0, law::same, add(toggle("fx.phaser.on", "Phaser On", G::effects, false)));
    out(phaserCenter, 0, law::same, add(knob("fx.phaser.center", "Phaser CenterFreq", G::effects, 5.0f)));
    out(phaserSpread, 0, law::same, add(knob("fx.phaser.spread", "Phaser Spread", G::effects, 5.0f)));
    out(phaserOffset, 0, law::same, add(knob("fx.phaser.offset", "Phaser LR Offset", G::effects, 0.0f, -10.0f, 10.0f)));
    out(phaserWidth, 0, law::hundredth, add(percent("fx.phaser.width", "Phaser Width", G::effects, 100.0f)));
    {
        auto rate = menu("fx.phaser.lfo_rate", "Phaser LFO Rate", G::effects, {}, 16.0f, false);
        rate.notes = NoteList::lfo;
        rate.text = Text::note;
        rate.steps = static_cast<int>(dsp::syncNoteValues.size());
        rate.maximum = static_cast<float>(rate.steps - 1);
        rate.placeholder = "S1, PH6";
        out(phaserLfoTime, 0, law::lfoListEntry, add(rate));
    }
    out(phaserLfoGain, 0, law::same, add(knob("fx.phaser.lfo_gain", "Phaser LFO Gain", G::effects, 5.0f)));
    out(phaserFeedback, 0, law::hundredth, add(percent("fx.phaser.feedback", "Phaser Feedback", G::effects, 50.0f)));
    out(phaserMix, 0, law::hundredth, add(percent("fx.phaser.mix", "Phaser Dry/Wet", G::effects, 50.0f)));

    out(chorusOn, 0, law::same, add(toggle("fx.chorus.on", "Chorus On", G::effects, false)));
    {
        auto delay = knob("fx.chorus.delay", "Chorus Delay", G::effects, 16.0f, 1.0f, 40.0f, "CH2");
        delay.text = Text::ms;
        out(chorusDelay, 0, law::same, add(delay));
    }
    out(chorusDepth, 0, law::hundredth, add(percent("fx.chorus.depth", "Chorus Depth", G::effects, 50.0f)));
    // 0.22 Hz (Attack Magazine's setting) is 0.01 x 2750^0.3904.
    out(chorusRate, 0, law::chorusHz,
        add(unit("fx.chorus.rate", "Chorus Rate", G::effects, 0.3904f, Text::hzLaw, law::chorusHz, "CH4")));
    out(chorusFeedback, 0, law::hundredth, add(percent("fx.chorus.feedback", "Chorus Feedback", G::effects, 12.0f)));
    out(chorusDual, 0, law::same,
        add(menu("fx.chorus.mode", "Chorus Mode", G::effects, chorusModeLabels, 1.0f, false)));
    out(chorusWidth, 0, law::hundredth, add(percent("fx.chorus.width", "Chorus Width", G::effects, 50.0f)));
    out(chorusMix, 0, law::hundredth, add(percent("fx.chorus.mix", "Chorus Dry/Wet", G::effects, 60.0f)));

    out(eqOn, 0, law::same, add(toggle("fx.eq.on", "EQ On", G::effects, false)));
    {
        auto bass = knob("fx.eq.bass", "EQ Bass", G::effects, 0.0f, 0.0f, 15.0f);
        bass.text = Text::db;
        out(eqBass, 0, law::eqBoostDb, add(bass));
        out(eqBassFrequency, 0, law::eqBassHz,
            add(unit("fx.eq.bass_freq", "EQ BassFreq", G::effects, 0.5f, Text::hzLaw, law::eqBassHz)));
        auto treble = knob("fx.eq.treble", "EQ Treble", G::effects, 0.0f, 0.0f, 15.0f);
        treble.text = Text::db;
        out(eqTreble, 0, law::eqBoostDb, add(treble));
        out(eqTrebleFrequency, 0, law::eqTrebleHz,
            add(unit("fx.eq.treble_freq", "EQ TrebleFreq", G::effects, 0.5f, Text::hzLaw, law::eqTrebleHz)));
    }
    out(eqTwoPole, 0, law::same, add(menu("fx.eq.mode", "EQ Mode", G::effects, eqModeLabels, 0.0f, false)));

    out(reverbOn, 0, law::same, add(toggle("fx.reverb.on", "Reverb On", G::effects, false)));
    out(reverbSize, 0, law::tenth, add(knob("fx.reverb.size", "Reverb Size", G::effects, 5.0f, 0.0f, 10.0f, "RV2")));
    out(reverbDamp, 0, law::tenth, add(knob("fx.reverb.damp", "Reverb Damp", G::effects, 5.0f, 0.0f, 10.0f, "RV6")));
    {
        auto pre = knob("fx.reverb.predelay", "Reverb PreDelay", G::effects, 0.0f, 0.0f, 200.0f);
        pre.text = Text::ms;
        out(reverbPredelay, 0, law::same, add(pre));
    }
    out(reverbWidth, 0, law::hundredth, add(percent("fx.reverb.width", "Reverb Width", G::effects, 100.0f)));
    out(reverbMix, 0, law::hundredth, add(percent("fx.reverb.mix", "Reverb Dry/Wet", G::effects, 25.0f)));

    out(delayOn, 0, law::same, add(toggle("fx.delay.on", "Delay On", G::effects, false)));
    for (std::size_t side = 0; side < 2; ++side)
    {
        const std::string_view id = side == 0 ? "fx.delay.time_l" : "fx.delay.time_r";
        const std::string_view nm = side == 0 ? "Delay L" : "Delay R";
        if (s.synced == SyncedKnobs::oneKnob)
        {
            // 1/8 is entry 9 of 15; 1/8 at 120 BPM is 250 ms.
            auto time = unit(id, nm, G::effects, 9.0f / 15.0f, Text::delayTime, law::delayMs, "DL1, DL2");
            time.notes = NoteList::delay;
            const int r = add(time);
            out(delaySyncTime, side, law::delaySyncIndex, r);
            out(delayTime, side, law::delaySeconds, r);
        }
        else
        {
            auto synced = menu(n.join(id, '_', "sync"), n.join(nm, ' ', "Sync"), G::effects, {}, 9.0f, false);
            synced.notes = NoteList::delay;
            synced.text = Text::note;
            synced.steps = static_cast<int>(dsp::effects::delaySyncNoteValues.size());
            synced.maximum = static_cast<float>(synced.steps - 1);
            out(delaySyncTime, side, law::delayListEntry, add(synced));
            // 250 ms.
            out(delayTime, side, law::delaySeconds,
                add(unit(id, nm, G::effects, 0.7993f, Text::msLaw, law::delayMs, "DL2")));
        }
    }
    out(delayFeedback, 0, law::hundredth, add(percent("fx.delay.feedback", "Delay Feedback", G::effects, 30.0f)));
    out(delayPingPong, 0, law::same, add(toggle("fx.delay.ping_pong", "Delay PingPong", G::effects, false)));
    out(delaySpread, 0, law::hundredth, add(percent("fx.delay.spread", "Delay Spread", G::effects, 0.0f)));
    out(delayWidth, 0, law::hundredth, add(percent("fx.delay.width", "Delay Width", G::effects, 100.0f)));
    out(delayLowCut, 0, law::same,
        add(unit("fx.delay.low_cut", "Delay Low Cut", G::effects, 0.0f, Text::hzLaw, law::lowCutHz)));
    out(delayHighCut, 0, law::same,
        add(unit("fx.delay.high_cut", "Delay High Cut", G::effects, 0.0f, Text::hzLaw, law::highCutHz)));
    out(delaySmear, 0, law::tenth, add(knob("fx.delay.smear", "Delay Smear", G::effects, 0.0f)));
    out(delayMix, 0, law::hundredth, add(percent("fx.delay.mix", "Delay Dry/Wet", G::effects, 25.0f)));

    out(compressorOn, 0, law::same, add(toggle("fx.comp.on", "Compressor On", G::effects, false)));
    {
        auto threshold = knob("fx.comp.threshold", "Compressor Threshold", G::effects, -12.0f, -30.0f, 0.0f);
        threshold.text = Text::db;
        out(compressorThreshold, 0, law::thresholdDb, add(threshold));
    }
    // 4:1 is 1 / (1 - 0.99 v) at v = 0.7576.
    out(compressorRatio, 0, law::ratio,
        add(unit("fx.comp.ratio", "Compressor Ratio", G::effects, 0.7576f, Text::ratioLaw, law::ratio)));
    // 10 ms and 100 ms.
    out(compressorAttack, 0, law::attackSeconds,
        add(unit("fx.comp.attack", "Compressor Attack", G::effects, 0.5752f, Text::msLaw, law::attackMs)));
    out(compressorRelease, 0, law::releaseSeconds,
        add(unit("fx.comp.release", "Compressor Release", G::effects, 0.7410f, Text::msLaw, law::releaseMs)));
    return t;
}

/// Every engine input covered exactly once, by a row's output or an
/// exclusion; every output's rows in the table; every row read. 0 is good.
[[nodiscard]] constexpr int coverageErrors(const Table& t)
{
    std::array<std::array<int, 16>, paramCount> hits{};
    int errors = 0;
    for (const auto& o : t.outputs)
    {
        // A law's null check runs only at run time (the tests): GCC can't
        // compare a function's address with null in a constant expression
        // under -fsanitize=undefined, and the static_assert below would fail.
        const auto p = static_cast<std::size_t>(o.param);
        if (p >= paramCount || o.index >= indexCount(o.param) || (!std::is_constant_evaluated() && o.law == nullptr) ||
            o.a < 0 || std::cmp_greater_equal(o.a, t.rows.size()) || std::cmp_greater_equal(o.b, t.rows.size()))
        {
            ++errors;
            continue;
        }
        ++hits[p][o.index];
    }
    for (const auto& x : exclusions)
    {
        for (std::size_t i = 0; i < indexCount(x.param); ++i)
        {
            ++hits[static_cast<std::size_t>(x.param)][i];
        }
    }
    for (std::size_t p = 0; p < paramCount; ++p)
    {
        for (std::size_t i = 0; i < indexCount(static_cast<Param>(p)); ++i)
        {
            errors += hits[p][i] == 1 ? 0 : 1;
        }
    }
    // Every row read by some output (rows past an output's range are
    // counted above).
    std::vector<bool> read(t.rows.size(), false);
    for (const auto& o : t.outputs)
    {
        for (const int r : {o.a, o.b})
        {
            if (r >= 0 && std::cmp_less(r, read.size()))
            {
                read[static_cast<std::size_t>(r)] = true;
            }
        }
    }
    for (const bool r : read)
    {
        errors += r ? 0 : 1;
    }
    return errors;
}

/// The default table's coverage, checked at compile time.
[[nodiscard]] constexpr int defaultCoverageErrors()
{
    detail::Names n{};
    const Settings defaults;
    return coverageErrors(makeTable(defaults, n));
}
static_assert(defaultCoverageErrors() == 0, "every engine input is a row's output or excluded, exactly once");

/// A table and the storage its IDs and names live in.
struct BuiltTable
{
    detail::Names names{};
    Table table;
};

/// The table for `s`, built once per process.
[[nodiscard]] const Table& tableFor(Settings s);

/// A choice's entry at host value `v` with `steps` host steps.
[[nodiscard]] int choiceEntry(float v, int steps, ChoiceMapping m) noexcept;
/// The host value of entry `k` (both mappings: k / (steps - 1)).
[[nodiscard]] float choiceValue(int k, int steps) noexcept;

/// A note list's length and its entries.
[[nodiscard]] std::size_t noteCount(NoteList list) noexcept;
[[nodiscard]] dsp::NoteValue noteOf(NoteList list, std::size_t entry) noexcept;
/// "1/4", "1/8D", "4/1T".
[[nodiscard]] std::string noteLabel(dsp::NoteValue v);

/// A row's value from a host value, snapped as the binding snaps it.
[[nodiscard]] float rowValueOf(const Row& row, float normalised) noexcept;
[[nodiscard]] float normalisedOf(const Row& row, float value) noexcept;

/// The row's value as a host shows it; `sync` is the Sync row's state, which
/// a one-knob synced row reads.
[[nodiscard]] std::string toText(const Row& row, float value, bool sync);
/// A host's text back to the row's value (case ignored, unit optional).
[[nodiscard]] std::optional<float> fromText(const Row& row, std::string_view text, bool sync);

} // namespace anoesis::test::table
