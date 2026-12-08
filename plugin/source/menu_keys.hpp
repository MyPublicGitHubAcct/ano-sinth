// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The menus stored by key (M1.9 task 2; docs/interop/parameter-table.md):
// each modulation destination's and source's persisted key, label and popup
// group (M1.5 task 2's hand-off) and the arpeggiator's velocity modes' keys,
// each tied to its enum by static_asserts: one row per enum value, in the
// enum's order; keys unique and in a-z 0-9 . _; a lookup by key, never by
// label. The arpeggiator's modes and the distortion's types take their keys
// from libs/dsp's registries. The other menu rows' keys (M1.10 task 1;
// docs/interop/preset-format.md#as-built) are tied to their labels, one per
// entry in the menu's order. Every key is in the tracked list
// tests/golden/parameters/menu_keys.txt: permanent once released.

#pragma once

#include "parameter_laws.hpp"

#include <anoesis/dsp/effects/distortion.hpp>
#include <anoesis/dsp/modulation/registry.hpp>
#include <anoesis/dsp/sequencing/arp_modes.hpp>
#include <anoesis/dsp/sequencing/arp_steps.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace brutalis::menus
{

namespace mod = anoesis::dsp::modulation;

/// The destination popup's three columns (M1, the demo).
enum class MenuGroup : std::uint8_t
{
    none,
    oscillators,
    filters,
    misc,
};

template <typename E>
struct KeyRow
{
    E id{};
    std::string_view key;
    std::string_view label;
    MenuGroup group = MenuGroup::none;
};

template <typename E>
[[nodiscard]] constexpr KeyRow<E> row(E id, std::string_view key, std::string_view label,
                                      MenuGroup group = MenuGroup::none) noexcept
{
    return KeyRow<E>{.id = id, .key = key, .label = label, .group = group};
}

using D = mod::Destination;
using S = mod::Source;
using G = MenuGroup;

/// The destinations, in the menu's order (the template's k/32), M1.5's keys.
inline constexpr std::array<KeyRow<D>, mod::destinationCount> destinationKeys{
    row(D::none, "none", "None"),
    row(D::volumeA, "osc.volume.a", "Volume A", G::oscillators),
    row(D::volumeB, "osc.volume.b", "Volume B", G::oscillators),
    row(D::volumeAB, "osc.volume.ab", "Volume AB", G::oscillators),
    row(D::pitchA, "osc.pitch.a", "Pitch A", G::oscillators),
    row(D::pitchB, "osc.pitch.b", "Pitch B", G::oscillators),
    row(D::pitchAB, "osc.pitch.ab", "Pitch AB", G::oscillators),
    row(D::phaseA, "osc.phase.a", "Phase A", G::oscillators),
    row(D::phaseB, "osc.phase.b", "Phase B", G::oscillators),
    row(D::phaseAB, "osc.phase.ab", "Phase AB", G::oscillators),
    row(D::panA, "osc.pan.a", "Pan A", G::oscillators),
    row(D::panB, "osc.pan.b", "Pan B", G::oscillators),
    row(D::panAB, "osc.pan.ab", "Pan AB", G::oscillators),
    row(D::cutoffA, "filter.cutoff.a", "Cutoff A", G::filters),
    row(D::cutoffB, "filter.cutoff.b", "Cutoff B", G::filters),
    row(D::cutoffAB, "filter.cutoff.ab", "Cutoff AB", G::filters),
    row(D::resonanceA, "filter.resonance.a", "Reso A", G::filters),
    row(D::resonanceB, "filter.resonance.b", "Reso B", G::filters),
    row(D::resonanceAB, "filter.resonance.ab", "Reso AB", G::filters),
    row(D::phaserFrequency, "fx.phaser.frequency", "Phaser Freq", G::misc),
    row(D::mixA, "mix.a", "Mix A", G::misc),
    row(D::mixB, "mix.b", "Mix B", G::misc),
    row(D::mixAB, "mix.ab", "Mix AB", G::misc),
    row(D::lfo1Rate, "lfo.1.rate", "LFO 1 Rate", G::misc),
    row(D::lfo1Gain, "lfo.1.gain", "LFO 1 Gain", G::misc),
    row(D::lfo2Rate, "lfo.2.rate", "LFO 2 Rate", G::misc),
    row(D::lfo2Gain, "lfo.2.gain", "LFO 2 Gain", G::misc),
    row(D::distortionAmount, "fx.distortion.amount", "Dist Amount", G::misc),
};

/// The misc sources, in the menu's order (the template's k/11).
inline constexpr std::array<KeyRow<S>, mod::sourceCount> sourceKeys{
    row(S::none, "none", "None"),
    row(S::velocity, "velocity", "Velocity"),
    row(S::modWheel, "mod_wheel", "Mod Wheel"),
    row(S::keytrack, "keytrack", "Key Track"),
    row(S::ampEnvA, "amp_env.a", "AmpEnv A"),
    row(S::ampEnvB, "amp_env.b", "AmpEnv B"),
    row(S::modEnv1, "mod_env.1", "ModEnv 1"),
    row(S::modEnv2, "mod_env.2", "ModEnv 2"),
    row(S::lfo1, "lfo.1", "LFO 1"),
    row(S::lfo2, "lfo.2", "LFO 2"),
    row(S::aftertouch, "aftertouch", "Aftertouch"),
    row(S::stepVelocity, "step_velocity", "Step Velocity"),
};

using V = anoesis::dsp::sequencing::VelocityMode;
inline constexpr std::array<KeyRow<V>, anoesis::dsp::sequencing::velocityModeCount> velocityModeKeys{
    row(V::key, "key", "Key"),
    row(V::hold, "hold", "Hold"),
    row(V::step, "step", "Step"),
    row(V::stepKey, "step_key", "Step+Key"),
    row(V::stepHold, "step_hold", "Step+Hold"),
};

[[nodiscard]] constexpr bool keyCharactersValid(std::string_view key) noexcept
{
    if (key.empty() || key.front() < 'a' || key.front() > 'z' || key.back() == '.')
    {
        return false;
    }
    char previous = '.';
    for (const char c : key)
    {
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.';
        const bool emptySection = c == '.' && previous == '.';
        if (!allowed || emptySection)
        {
            return false;
        }
        previous = c;
    }
    return true;
}

/// One row per enum value, at its value's index; keys valid and unique;
/// labels non-empty.
template <typename E, std::size_t N>
[[nodiscard]] constexpr bool keyTableValid(const std::array<KeyRow<E>, N>& rows) noexcept
{
    for (std::size_t i = 0; i < N; ++i)
    {
        if (static_cast<std::size_t>(rows[i].id) != i || !keyCharactersValid(rows[i].key) || rows[i].label.empty())
        {
            return false;
        }
        for (std::size_t j = 0; j < i; ++j)
        {
            if (rows[i].key == rows[j].key)
            {
                return false;
            }
        }
    }
    return true;
}

static_assert(keyTableValid(destinationKeys), "one destination row per enum value, keys valid and unique");
static_assert(keyTableValid(sourceKeys), "one source row per enum value, keys valid and unique");
static_assert(keyTableValid(velocityModeKeys), "one velocity mode row per enum value, keys valid and unique");

/// A stored key's value, or nothing for a key this build doesn't know (a
/// newer preset's: M1.10 loads it as None).
template <typename E, std::size_t N>
[[nodiscard]] constexpr std::optional<E> byKey(const std::array<KeyRow<E>, N>& rows, std::string_view key) noexcept
{
    for (const auto& r : rows)
    {
        if (r.key == key)
        {
            return r.id;
        }
    }
    return std::nullopt;
}

/// The arpeggiator's modes' and the distortion's types' keys are libs/dsp's
/// (called, not copied); the table adds only labels.
[[nodiscard]] constexpr std::string_view arpModeKey(anoesis::dsp::sequencing::ArpMode m) noexcept
{
    return anoesis::dsp::sequencing::modeRow(m).key;
}
[[nodiscard]] constexpr std::string_view distortionTypeKey(anoesis::dsp::effects::DistortionType t) noexcept
{
    return anoesis::dsp::effects::distortionTypeRow(t).key;
}

// ---------------------------------------------------------------------------
// The menu rows a preset stores by key (M1.10 task 1): one key per label, in
// the menu's order. The phaser's LFO rate isn't one: it is a position in the
// note list, stored as its host value.

inline constexpr std::array<std::string_view, 8> oscWaveKeys{
    "sine", "saw", "triangle", "pulse", "hpulse", "qpulse", "trisaw", "noise",
};
inline constexpr std::array<std::string_view, 11> lfoWaveKeys{
    "sine", "saw", "ramp", "triangle", "pulse", "hpulse", "qpulse", "trisaw", "lorenz", "sample_hold", "smooth",
};
/// Filter A's input (A, A+B, -) and filter B's (B, B+A, -): its own part,
/// both, none.
inline constexpr std::array<std::string_view, 3> filterInputKeys{"own", "both", "none"};
inline constexpr std::array<std::string_view, 4> filterTypeKeys{"bypass", "lowpass", "bandpass", "highpass"};
inline constexpr std::array<std::string_view, 2> filterSlopeKeys{"db12", "db24"};
inline constexpr std::array<std::string_view, 2> portamentoModeKeys{"slide", "normal"};
inline constexpr std::array<std::string_view, 2> chorusModeKeys{"single", "dual"};
inline constexpr std::array<std::string_view, 2> eqModeKeys{"one_pole", "two_pole"};

inline constexpr auto arpModeKeys = []
{
    std::array<std::string_view, anoesis::dsp::sequencing::modeCount> keys{};
    for (std::size_t m = 0; m < keys.size(); ++m)
    {
        keys[m] = arpModeKey(static_cast<anoesis::dsp::sequencing::ArpMode>(m));
    }
    return keys;
}();
inline constexpr auto arpVelocityKeys = []
{
    std::array<std::string_view, velocityModeKeys.size()> keys{};
    for (std::size_t v = 0; v < keys.size(); ++v)
    {
        keys[v] = velocityModeKeys[v].key;
    }
    return keys;
}();
inline constexpr auto distortionTypeKeys = []
{
    std::array<std::string_view, anoesis::dsp::effects::distortionTypeCount> keys{};
    for (std::size_t t = 0; t < keys.size(); ++t)
    {
        keys[t] = distortionTypeKey(static_cast<anoesis::dsp::effects::DistortionType>(t));
    }
    return keys;
}();

/// Keys valid and unique.
template <std::size_t N>
[[nodiscard]] constexpr bool keyListValid(const std::array<std::string_view, N>& keys) noexcept
{
    for (std::size_t i = 0; i < N; ++i)
    {
        if (!keyCharactersValid(keys[i]))
        {
            return false;
        }
        for (std::size_t j = 0; j < i; ++j)
        {
            if (keys[i] == keys[j])
            {
                return false;
            }
        }
    }
    return true;
}

static_assert(oscWaveKeys.size() == oscWaveLabels.size() && keyListValid(oscWaveKeys));
static_assert(lfoWaveKeys.size() == lfoWaveLabels.size() && keyListValid(lfoWaveKeys));
static_assert(filterInputKeys.size() == filterAInputLabels.size() && keyListValid(filterInputKeys));
static_assert(filterInputKeys.size() == filterBInputLabels.size());
static_assert(filterTypeKeys.size() == filterTypeLabels.size() && keyListValid(filterTypeKeys));
static_assert(filterSlopeKeys.size() == filterSlopeLabels.size() && keyListValid(filterSlopeKeys));
static_assert(portamentoModeKeys.size() == portamentoModeLabels.size() && keyListValid(portamentoModeKeys));
static_assert(chorusModeKeys.size() == chorusModeLabels.size() && keyListValid(chorusModeKeys));
static_assert(eqModeKeys.size() == eqModeLabels.size() && keyListValid(eqModeKeys));
static_assert(arpModeKeys.size() == arpModeLabels.size() && keyListValid(arpModeKeys));
static_assert(arpVelocityKeys.size() == arpVelocityLabels.size() && keyListValid(arpVelocityKeys));
static_assert(distortionTypeKeys.size() == distortionTypeLabels.size() && keyListValid(distortionTypeKeys));

/// A menu row's keys, by the labels the table gives it: empty for a row that
/// isn't a menu of names.
[[nodiscard]] constexpr std::span<const std::string_view> menuRowKeys(std::span<const std::string_view> labels) noexcept
{
    const auto* l = labels.data();
    if (l == nullptr)
    {
        return {};
    }
    if (l == oscWaveLabels.data())
    {
        return oscWaveKeys;
    }
    if (l == lfoWaveLabels.data())
    {
        return lfoWaveKeys;
    }
    if (l == filterAInputLabels.data() || l == filterBInputLabels.data())
    {
        return filterInputKeys;
    }
    if (l == filterTypeLabels.data())
    {
        return filterTypeKeys;
    }
    if (l == filterSlopeLabels.data())
    {
        return filterSlopeKeys;
    }
    if (l == portamentoModeLabels.data())
    {
        return portamentoModeKeys;
    }
    if (l == chorusModeLabels.data())
    {
        return chorusModeKeys;
    }
    if (l == eqModeLabels.data())
    {
        return eqModeKeys;
    }
    if (l == arpModeLabels.data())
    {
        return arpModeKeys;
    }
    if (l == arpVelocityLabels.data())
    {
        return arpVelocityKeys;
    }
    if (l == distortionTypeLabels.data())
    {
        return distortionTypeKeys;
    }
    return {};
}

} // namespace brutalis::menus
