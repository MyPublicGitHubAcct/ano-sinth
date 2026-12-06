// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The menus stored by key (M1.9 task 2; docs/interop/parameter-table.md):
// each modulation destination's and source's persisted key, label and popup
// group (M1.5 task 2's hand-off) and the arpeggiator's velocity modes' keys,
// each tied to its enum by static_asserts: one row per enum value, in the
// enum's order; keys unique and in a-z 0-9 . _; a lookup by key, never by
// label. The arpeggiator's modes and the distortion's types take their keys
// from libs/dsp's registries. Every key is in the tracked list
// tests/golden/parameters/menu_keys.txt: permanent once released.

#pragma once

#include <anoesis/dsp/effects/distortion.hpp>
#include <anoesis/dsp/modulation/registry.hpp>
#include <anoesis/dsp/sequencing/arp_modes.hpp>
#include <anoesis/dsp/sequencing/arp_steps.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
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

} // namespace brutalis::menus
