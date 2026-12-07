// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "table_candidates.hpp"

#include <anoesis/dsp/control/lfo.hpp>
#include <anoesis/dsp/effects/compressor.hpp>
#include <anoesis/dsp/effects/distortion.hpp>
#include <anoesis/dsp/effects/eq.hpp>
#include <anoesis/dsp/filters/ladder_filter.hpp>
#include <anoesis/dsp/modulation/source_context.hpp>
#include <anoesis/dsp/oscillators/waveform.hpp>
#include <anoesis/dsp/sequencing/arp_modes.hpp>
#include <anoesis/dsp/sequencing/arp_steps.hpp>
#include <anoesis/dsp/voice/mix_law.hpp>
#include <anoesis/dsp/voice/voice.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <locale>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>

namespace anoesis::test::table
{

namespace
{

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

/// A row's value as its law reads it, inverted by bisection (the laws are
/// monotonic) for parsing.
[[nodiscard]] float invert(Law f, float target)
{
    float lo = 0.0f;
    float hi = 1.0f;
    const bool rising = f(1.0f, 0.0f) > f(0.0f, 0.0f);
    for (int i = 0; i < 60; ++i)
    {
        const float mid = 0.5f * (lo + hi);
        const bool below = f(mid, 0.0f) < target;
        if (below == rising)
        {
            lo = mid;
        }
        else
        {
            hi = mid;
        }
    }
    return 0.5f * (lo + hi);
}

/// v with a fixed number of decimals, then the unit, whatever the locale.
[[nodiscard]] std::string fixedText(float v, int places, std::string_view unit = "")
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(places) << static_cast<double>(v) << unit;
    return out.str();
}

/// Four significant digits (at most five decimals): a law's Hz, ms or R,
/// which spans decades.
[[nodiscard]] std::string significant(float v, const char* unit)
{
    const float magnitude = std::abs(v) > 0.0f ? std::floor(std::log10(std::abs(v))) : 0.0f;
    const int decimals = std::clamp(3 - static_cast<int>(magnitude), 0, 5);
    return fixedText(v, decimals, unit);
}

[[nodiscard]] std::string lower(std::string_view s)
{
    std::string out;
    for (const char c : s)
    {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

[[nodiscard]] std::string_view trimmed(std::string_view s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())) != 0)
    {
        s.remove_prefix(1);
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())) != 0)
    {
        s.remove_suffix(1);
    }
    return s;
}

[[nodiscard]] std::optional<float> leadingNumber(std::string_view text)
{
    const std::string s{trimmed(text)};
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if (end == s.c_str() || !std::isfinite(v))
    {
        return std::nullopt;
    }
    return v;
}

/// The list entry whose label is `text`.
[[nodiscard]] std::optional<std::size_t> noteEntry(NoteList list, std::string_view text)
{
    const auto want = lower(trimmed(text));
    for (std::size_t k = 0; k < noteCount(list); ++k)
    {
        if (lower(noteLabel(noteOf(list, k))) == want)
        {
            return k;
        }
    }
    return std::nullopt;
}

[[nodiscard]] float listPosition(std::size_t k, NoteList list) noexcept
{
    return static_cast<float>(k) / static_cast<float>(noteCount(list) - 1);
}

} // namespace

// --- The laws ----------------------------------------------------------------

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
float delayListEntry(float a, float /*b*/) noexcept
{
    return a;
}
float arpListEntry(float a, float /*b*/) noexcept
{
    return static_cast<float>(arpFirstNote) + a;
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

// --- The table ---------------------------------------------------------------

const Table& tableFor(Settings s)
{
    static std::mutex lock;
    static std::array<std::unique_ptr<BuiltTable>, 18> built{};
    const auto key = (static_cast<std::size_t>(s.synced) * 9) + (static_cast<std::size_t>(s.choices) * 3) +
                     static_cast<std::size_t>(s.capacity);
    const std::scoped_lock guard{lock};
    auto& slot = built.at(key);
    if (slot == nullptr)
    {
        slot = std::make_unique<BuiltTable>();
        slot->table = makeTable(s, slot->names);
    }
    return slot->table;
}

int choiceEntry(float v, int steps, ChoiceMapping m) noexcept
{
    const float x = std::clamp(v, 0.0f, 1.0f);
    if (m == ChoiceMapping::bands)
    {
        return std::min(steps - 1, static_cast<int>(std::floor(x * static_cast<float>(steps))));
    }
    return static_cast<int>(std::floor((x * static_cast<float>(steps - 1)) + 0.5f));
}

float choiceValue(int k, int steps) noexcept
{
    return static_cast<float>(k) / static_cast<float>(steps - 1);
}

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

namespace
{

[[nodiscard]] interop::ParameterSpec specFor(const Row& row)
{
    interop::ParameterSpec spec;
    spec.kind = static_cast<interop::ParameterKind>(static_cast<int>(row.kind));
    spec.minimum = row.minimum;
    spec.maximum = row.maximum;
    spec.defaultValue = row.defaultValue;
    spec.steps = row.steps;
    return spec;
}

} // namespace

float rowValueOf(const Row& row, float normalised) noexcept
{
    // As the binding gives the engine a row since M1.9 task 4: the default
    // itself at the default's host value (docs/interop/session-state.md#as-built).
    return interop::valueAt(specFor(row), normalised);
}

float normalisedOf(const Row& row, float value) noexcept
{
    return interop::normalise(specFor(row), value);
}

std::string toText(const Row& row, float value, bool sync)
{
    switch (row.text)
    {
    case Text::number:
        return fixedText(value, 2);
    case Text::integer:
        return fixedText(value, 0);
    case Text::signedInt:
        return value > 0.5f ? "+" + fixedText(value, 0) : fixedText(value, 0);
    case Text::percent:
        return fixedText(value, 2, " %");
    case Text::ms:
        return fixedText(value, 2, " ms");
    case Text::db:
        return fixedText(value, 2, " dB");
    case Text::degrees:
        return fixedText(value, 2, " deg");
    case Text::dashZero:
        return value < 0.5f ? std::string{"-"} : fixedText(value, 0);
    case Text::label:
    {
        const auto k = static_cast<std::size_t>(entryOf(value, static_cast<int>(row.labels.size())));
        return std::string{row.labels[k]};
    }
    case Text::onOff:
        return value > 0.5f ? std::string{"On"} : std::string{"Off"};
    case Text::hzLaw:
        return significant(row.shown(value, 0.0f), " Hz");
    case Text::msLaw:
        return significant(row.shown(value, 0.0f), " ms");
    case Text::ratioLaw:
        return significant(row.shown(value, 0.0f), ":1");
    case Text::note:
        return noteLabel(noteOf(row.notes, static_cast<std::size_t>(entryOf(value, row.steps))));
    case Text::lfoRate:
    case Text::delayTime:
    case Text::arpTime:
        if (sync)
        {
            const auto n = static_cast<float>(noteCount(row.notes) - 1);
            return noteLabel(noteOf(row.notes, static_cast<std::size_t>(std::floor((value * n) + 0.5f))));
        }
        return significant(row.shown(value, 0.0f), row.text == Text::lfoRate ? " Hz" : " ms");
    }
    return {};
}

std::optional<float> fromText(const Row& row, std::string_view text, bool sync)
{
    const auto t = lower(trimmed(text));
    switch (row.text)
    {
    case Text::label:
        for (std::size_t k = 0; k < row.labels.size(); ++k)
        {
            if (lower(row.labels[k]) == t)
            {
                return static_cast<float>(k);
            }
        }
        return std::nullopt;
    case Text::onOff:
        if (t == "on" || t == "1")
        {
            return 1.0f;
        }
        if (t == "off" || t == "0")
        {
            return 0.0f;
        }
        return std::nullopt;
    case Text::dashZero:
        if (t == "-")
        {
            return 0.0f;
        }
        return leadingNumber(t);
    case Text::hzLaw:
    case Text::msLaw:
    case Text::ratioLaw:
        if (const auto v = leadingNumber(t))
        {
            return invert(row.shown, *v);
        }
        return std::nullopt;
    case Text::note:
        if (const auto k = noteEntry(row.notes, t))
        {
            return static_cast<float>(*k);
        }
        return std::nullopt;
    case Text::lfoRate:
    case Text::delayTime:
    case Text::arpTime:
        if (sync)
        {
            if (const auto k = noteEntry(row.notes, t))
            {
                return listPosition(*k, row.notes);
            }
            return std::nullopt;
        }
        if (const auto v = leadingNumber(t))
        {
            return invert(row.shown, *v);
        }
        return std::nullopt;
    case Text::number:
    case Text::integer:
    case Text::signedInt:
    case Text::percent:
    case Text::ms:
    case Text::db:
    case Text::degrees:
        break;
    }
    return leadingNumber(t);
}

} // namespace anoesis::test::table
