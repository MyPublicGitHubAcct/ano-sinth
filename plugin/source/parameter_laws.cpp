// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "parameter_laws.hpp"

#include <anoesis/dsp/control/lfo.hpp>
#include <anoesis/dsp/effects/compressor.hpp>
#include <anoesis/dsp/effects/delay.hpp>
#include <anoesis/dsp/effects/distortion.hpp>
#include <anoesis/dsp/effects/eq.hpp>
#include <anoesis/dsp/filters/ladder_filter.hpp>
#include <anoesis/dsp/modulation/source_context.hpp>
#include <anoesis/dsp/oscillators/waveform.hpp>
#include <anoesis/dsp/sequencing/arp_modes.hpp>
#include <anoesis/dsp/sequencing/arp_steps.hpp>
#include <anoesis/dsp/voice/mix_law.hpp>
#include <anoesis/dsp/voice/voice.hpp>

#include <algorithm>
#include <cmath>

namespace brutalis
{

namespace
{

namespace dsp = anoesis::dsp;
namespace fx = anoesis::dsp::effects;

[[nodiscard]] int entryOf(float a, int count) noexcept
{
    const float held = std::clamp(a, 0.0f, static_cast<float>(count - 1));
    return static_cast<int>(std::floor(held + 0.5f));
}

// The menus' entries, in Sylenth1's order, as the engine's enums.
constexpr std::array<dsp::Waveform, 8> oscWaves{
    dsp::Waveform::sine,   dsp::Waveform::saw,    dsp::Waveform::triangle, dsp::Waveform::pulse,
    dsp::Waveform::hpulse, dsp::Waveform::qpulse, dsp::Waveform::trisaw,   dsp::Waveform::noise,
};
static_assert(oscWaves.size() == dsp::waveformCount && oscWaves.size() == oscWaveLabels.size());
static_assert(lfoWaveLabels.size() == dsp::lfoWaveformCount);
static_assert(static_cast<int>(dsp::LfoWaveform::sine) == 0 && static_cast<int>(dsp::LfoWaveform::ramp) == 2 &&
              static_cast<int>(dsp::LfoWaveform::lorenz) == 8 && static_cast<int>(dsp::LfoWaveform::smooth) == 10);
constexpr std::array<dsp::FilterInput, 3> filterInputs{
    dsp::FilterInput::own,
    dsp::FilterInput::both,
    dsp::FilterInput::none,
};
static_assert(arpModeLabels.size() == dsp::sequencing::modeCount);
static_assert(static_cast<int>(dsp::sequencing::ArpMode::chord) == 9);
static_assert(arpVelocityLabels.size() == dsp::sequencing::velocityModeCount);
static_assert(static_cast<int>(dsp::sequencing::VelocityMode::stepHold) == 4);
static_assert(distortionTypeLabels.size() == fx::distortionTypeCount);
static_assert(static_cast<int>(fx::DistortionType::bitcrush) == 4);

} // namespace

std::size_t noteCount(NoteList list) noexcept
{
    if (list == NoteList::lfo)
    {
        return dsp::syncNoteValues.size();
    }
    if (list == NoteList::delay)
    {
        return fx::delaySyncNoteValues.size();
    }
    return list == NoteList::arp ? arpNoteCount : 0;
}

dsp::NoteValue noteOf(NoteList list, std::size_t entry) noexcept
{
    const auto k = std::min(entry, noteCount(list) - 1);
    if (list == NoteList::delay)
    {
        return fx::delaySyncNoteValues[k];
    }
    return dsp::syncNoteValues[list == NoteList::arp ? arpFirstNote + k : k];
}

std::string noteLabel(dsp::NoteValue v)
{
    std::string s = std::to_string(v.base.numerator()) + "/" + std::to_string(v.base.denominator());
    if (v.kind == dsp::NoteKind::triplet)
    {
        s += 'T';
    }
    else if (v.kind == dsp::NoteKind::dotted)
    {
        s += 'D';
    }
    return s;
}

namespace law
{

float same(float a, float /*b*/) noexcept
{
    return a;
}
float tenth(float a, float /*b*/) noexcept
{
    return a / 10.0f;
}
float hundredth(float a, float /*b*/) noexcept
{
    return a / 100.0f;
}
float tenTimes(float a, float /*b*/) noexcept
{
    return a * 10.0f;
}
float mixInternal(float a, float /*b*/) noexcept
{
    return a * dsp::mixInternalPerShown;
}
float stageSeconds(float a, float /*b*/) noexcept
{
    return 25.0f * std::pow(std::clamp(a, 0.0f, 10.0f) / 10.0f, 4.64f);
}
float detune(float a, float b) noexcept
{
    // g(N): 1 at 2 voices to 2.2 / 3.3219 at 8, linear in N (O13).
    const float voices = std::clamp(b, 2.0f, 8.0f);
    const float g = 1.0f + ((voices - 2.0f) * ((2.2f / 3.3219f) - 1.0f) / 6.0f);
    const float x = std::clamp(a, 0.0f, 10.0f) / 10.0f;
    return 3.3219f * x * x * g;
}
float driveGain(float a, float /*b*/) noexcept
{
    return std::pow(10.0f, 1.2f * std::clamp(a, 0.0f, 10.0f) / 10.0f);
}
float oscWave(float a, float /*b*/) noexcept
{
    return static_cast<float>(oscWaves[static_cast<std::size_t>(entryOf(a, static_cast<int>(oscWaves.size())))]);
}
float lfoWave(float a, float /*b*/) noexcept
{
    return static_cast<float>(entryOf(a, static_cast<int>(dsp::lfoWaveformCount)));
}
float filterInput(float a, float /*b*/) noexcept
{
    return static_cast<float>(filterInputs[static_cast<std::size_t>(entryOf(a, 3))]);
}
float filterBypass(float a, float /*b*/) noexcept
{
    return entryOf(a, 4) == 0 ? 1.0f : 0.0f;
}
float filterResponse(float a, float b) noexcept
{
    const bool steep = entryOf(b, 2) == 1;
    dsp::FilterResponse r = steep ? dsp::FilterResponse::lp24 : dsp::FilterResponse::lp12;
    const int type = entryOf(a, 4);
    if (type == 2)
    {
        r = steep ? dsp::FilterResponse::bp24 : dsp::FilterResponse::bp12;
    }
    else if (type == 3)
    {
        r = steep ? dsp::FilterResponse::hp24 : dsp::FilterResponse::hp12;
    }
    return static_cast<float>(r);
}
float portamentoMode(float a, float /*b*/) noexcept
{
    return entryOf(a, 2) == 0 ? 1.0f : 0.0f; // Slide is the engine's 1
}
float arpMode(float a, float /*b*/) noexcept
{
    return static_cast<float>(entryOf(a, static_cast<int>(dsp::sequencing::modeCount)));
}
float arpVelocity(float a, float /*b*/) noexcept
{
    return static_cast<float>(entryOf(a, static_cast<int>(dsp::sequencing::velocityModeCount)));
}
float distortionType(float a, float /*b*/) noexcept
{
    return static_cast<float>(entryOf(a, static_cast<int>(fx::distortionTypeCount)));
}
float lfoSyncIndex(float a, float /*b*/) noexcept
{
    return std::floor((std::clamp(a, 0.0f, 1.0f) * static_cast<float>(dsp::syncNoteValues.size() - 1)) + 0.5f);
}
float delaySyncIndex(float a, float /*b*/) noexcept
{
    return std::floor((std::clamp(a, 0.0f, 1.0f) * static_cast<float>(fx::delaySyncNoteValues.size() - 1)) + 0.5f);
}
float arpSyncIndex(float a, float /*b*/) noexcept
{
    return static_cast<float>(arpFirstNote) +
           std::floor((std::clamp(a, 0.0f, 1.0f) * static_cast<float>(arpNoteCount - 1)) + 0.5f);
}
float lfoListEntry(float a, float /*b*/) noexcept
{
    return a;
}
float delaySeconds(float a, float /*b*/) noexcept
{
    return 0.001f * std::pow(1000.0f, std::clamp(a, 0.0f, 1.0f));
}
float arpMilliseconds(float a, float /*b*/) noexcept
{
    return 2000.0f * std::pow(64.0f, -std::clamp(a, 0.0f, 1.0f));
}
float chorusHz(float a, float /*b*/) noexcept
{
    return 0.01f * std::pow(2750.0f, std::clamp(a, 0.0f, 1.0f));
}
float eqBoostDb(float a, float /*b*/) noexcept
{
    return fx::eqBoostDbFor(a / 15.0f);
}
float eqBassHz(float a, float /*b*/) noexcept
{
    return fx::eqBassHzFor(a);
}
float eqTrebleHz(float a, float /*b*/) noexcept
{
    return fx::eqTrebleHzFor(a);
}
float thresholdDb(float a, float /*b*/) noexcept
{
    return fx::compressorThresholdDbFor((a + 30.0f) / 30.0f);
}
float ratio(float a, float /*b*/) noexcept
{
    return fx::compressorRatioFor(a);
}
float attackSeconds(float a, float /*b*/) noexcept
{
    return fx::compressorAttackSecondsFor(a);
}
float releaseSeconds(float a, float /*b*/) noexcept
{
    return fx::compressorReleaseSecondsFor(a);
}
float lfoHz(float a, float /*b*/) noexcept
{
    return dsp::modulation::lfoRateHz(10.0f * a);
}
float delayMs(float a, float b) noexcept
{
    return 1000.0f * delaySeconds(a, b);
}
float attackMs(float a, float b) noexcept
{
    return 1000.0f * attackSeconds(a, b);
}
float releaseMs(float a, float b) noexcept
{
    return 1000.0f * releaseSeconds(a, b);
}
float lowCutHz(float a, float /*b*/) noexcept
{
    return fx::delayLowCutHzFor(a);
}
float highCutHz(float a, float /*b*/) noexcept
{
    return fx::delayHighCutHzFor(a);
}

} // namespace law

} // namespace brutalis
