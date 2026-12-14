// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "parameter_text.hpp"

#include <anoesis/dsp/filters/filter_control.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>

namespace brutalis
{

namespace
{

[[nodiscard]] int entryOf(float a, int count) noexcept
{
    const float held = std::clamp(a, 0.0f, static_cast<float>(count - 1));
    return static_cast<int>(std::floor(held + 0.5f));
}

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

/// The number the text starts with ("-12.5 dB", "4.000:1"), whatever the
/// locale: a host may set a decimal comma. Only the number's own characters
/// reach the stream, so a unit can't be read as part of it.
[[nodiscard]] std::optional<float> leadingNumber(std::string_view text)
{
    const auto t = trimmed(text);
    std::size_t n = 0;
    const auto digits = [&]
    {
        while (n < t.size() && std::isdigit(static_cast<unsigned char>(t[n])) != 0)
        {
            ++n;
        }
    };
    if (n < t.size() && (t[n] == '-' || t[n] == '+'))
    {
        ++n;
    }
    digits();
    if (n < t.size() && t[n] == '.')
    {
        ++n;
        digits();
    }
    std::istringstream in{std::string{t.substr(0, n)}};
    in.imbue(std::locale::classic());
    float v = 0.0f;
    in >> v;
    if (in.fail() || !std::isfinite(v))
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

bool showsNote(const Table& table, const Row& row, const anoesis::interop::RowValues& rows) noexcept
{
    if (row.text != Text::lfoRate && row.text != Text::delayTime && row.text != Text::arpTime)
    {
        return false;
    }
    const bool sync = table.sync >= 0 && rows.rowValue(static_cast<std::size_t>(table.sync)) > 0.5f;
    const bool free = row.free >= 0 && rows.rowValue(static_cast<std::size_t>(row.free)) > 0.5f;
    return sync && !free;
}

std::string toText(const Row& row, float value, bool note)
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
        if (note)
        {
            const auto n = static_cast<float>(noteCount(row.notes) - 1);
            return noteLabel(noteOf(row.notes, static_cast<std::size_t>(std::floor((value * n) + 0.5f))));
        }
        return significant(row.shown(value, 0.0f), row.text == Text::lfoRate ? " Hz" : " ms");
    }
    return {};
}

std::optional<float> fromText(const Row& row, std::string_view text, bool note)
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
        if (note)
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

std::string cutoffHzText(float knob)
{
    const auto& law = anoesis::dsp::filterControlLaw;
    const float hz = law.anchorHz * std::exp2(knob * law.octavesPerUnit);
    // Below what a tenth rounds to 1000.0: Hz.
    if (hz < 999.95f)
    {
        return fixedText(hz, 1, " Hz");
    }
    return fixedText(hz / 1000.0f, 2, " kHz");
}

} // namespace brutalis
