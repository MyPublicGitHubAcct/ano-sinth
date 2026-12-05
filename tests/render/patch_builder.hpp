// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Builds a render case's patch in the engine's own parameters (M1.8 tasks 6
// and 7): the reference cases (cases.cpp) and the benchmark patches
// (bench_patches.cpp) share it.

#pragma once

#include "render_case.hpp"

#include <anoesis/dsp/control/lfo.hpp>
#include <anoesis/dsp/filters/ladder_filter.hpp>
#include <anoesis/dsp/modulation/registry.hpp>
#include <anoesis/dsp/oscillators/waveform.hpp>

#include <cstdint>

namespace anoesis::test::render
{

/// An enum's value as the float a Param carries.
template <typename E>
[[nodiscard]] float as(E e)
{
    return static_cast<float>(static_cast<int>(e));
}

/// Appends settings to a case's patch.
class PatchBuilder
{
public:
    using Param = lib::Param;
    using Src = dsp::modulation::Source;
    using Dst = dsp::modulation::Destination;

    explicit PatchBuilder(RenderCase& target) : c(&target) {}

    PatchBuilder& set(Param p, float value, std::uint8_t index = 0)
    {
        c->patch.push_back({.param = p, .index = index, .value = value});
        return *this;
    }
    /// Slot `s` (A1, A2, B1, B2): its waveform and unison voices (0: off).
    PatchBuilder& osc(std::uint8_t s, dsp::Waveform w, int voices, float volume = 1.0f)
    {
        return set(Param::slotWaveform, as(w), s)
            .set(Param::slotVoices, static_cast<float>(voices), s)
            .set(Param::slotVolume, volume, s);
    }
    PatchBuilder& amp(std::uint8_t part, float a, float d, float s, float r)
    {
        return set(Param::ampAttack, a, part)
            .set(Param::ampDecay, d, part)
            .set(Param::ampSustain, s, part)
            .set(Param::ampRelease, r, part);
    }
    PatchBuilder& modEnv(std::uint8_t e, float a, float d, float s, float r)
    {
        return set(Param::modAttack, a, e)
            .set(Param::modDecay, d, e)
            .set(Param::modSustain, s, e)
            .set(Param::modRelease, r, e);
    }
    PatchBuilder& filter(std::uint8_t part, dsp::FilterResponse response, float cutoff, float resonance,
                         float drive = 1.0f)
    {
        return set(Param::filterResponse, as(response), part)
            .set(Param::cutoff, cutoff, part)
            .set(Param::resonance, resonance, part)
            .set(Param::filterDrive, drive, part);
    }
    /// Modulation slot `slot`: source to destination by `amount` (-10 to 10).
    PatchBuilder& route(std::uint8_t slot, Src s, Dst d, float amount)
    {
        return set(Param::routeSource, as(s), slot)
            .set(Param::routeDestination, as(d), slot)
            .set(Param::routeAmount, amount, slot);
    }
    PatchBuilder& lfo(std::uint8_t k, dsp::LfoWaveform w, float rate, float gain = 10.0f)
    {
        return set(Param::lfoWaveform, as(w), k).set(Param::lfoRate, rate, k).set(Param::lfoGain, gain, k);
    }

private:
    RenderCase* c; ///< never null
};

} // namespace anoesis::test::render
