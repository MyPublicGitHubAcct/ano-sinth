// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "instance_settings.hpp"

#include <algorithm>
#include <bit>
#include <cmath>

namespace brutalis
{

namespace
{

constexpr std::string_view company = "Anoesis Audio";
constexpr std::string_view product = "Brutalis";
constexpr std::string_view lockName = "anoesis.brutalis.settings";

bool sameFloat(float a, float b) noexcept
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

std::uint32_t factorOf(std::uint32_t f) noexcept
{
    if (f < 1)
    {
        return 1;
    }
    return std::min<std::uint32_t>(std::bit_floor(f), 16);
}

std::uint32_t factorOf(double v) noexcept
{
    if (!std::isfinite(v) || v < 1.0)
    {
        return 1;
    }
    return factorOf(static_cast<std::uint32_t>(std::min(v, 16.0)));
}

} // namespace

bool sameSettings(const InstanceSettings& a, const InstanceSettings& b) noexcept
{
    return sameFloat(a.masterTuneHz, b.masterTuneHz) && sameFloat(a.driftCents, b.driftCents) &&
           a.realtime == b.realtime && a.render == b.render;
}

InstanceSettings sanitised(const InstanceSettings& s) noexcept
{
    using anoesis::dsp::PitchDrift;
    const bool tuned = std::isfinite(s.masterTuneHz) && s.masterTuneHz > 0.0f;
    return InstanceSettings{
        .masterTuneHz = tuned ? s.masterTuneHz : InstanceSettings{}.masterTuneHz,
        .driftCents = std::isnan(s.driftCents) ? 0.0f : std::clamp(s.driftCents, 0.0f, PitchDrift::maxDepthCents),
        .realtime = factorOf(s.realtime),
        .render = factorOf(s.render),
    };
}

SettingsStore::SettingsStore() : SettingsStore(anoesis::interop::UserSettingsFile::defaultLocation(company, product)) {}

SettingsStore::SettingsStore(const juce::File& file) : settings(file, lockName) {}

InstanceSettings SettingsStore::defaults() const
{
    const InstanceSettings d;
    return sanitised(InstanceSettings{
        .masterTuneHz = static_cast<float>(settings.number(tuneKey).value_or(d.masterTuneHz)),
        .driftCents = static_cast<float>(settings.number(driftKey).value_or(d.driftCents)),
        .realtime = factorOf(settings.number(realtimeKey).value_or(d.realtime)),
        .render = factorOf(settings.number(renderKey).value_or(d.render)),
    });
}

bool SettingsStore::saveDefaults(const InstanceSettings& s)
{
    const auto v = sanitised(s);
    settings.setNumber(versionKey, 1.0);
    settings.setNumber(tuneKey, static_cast<double>(v.masterTuneHz));
    settings.setNumber(driftKey, static_cast<double>(v.driftCents));
    settings.setNumber(realtimeKey, static_cast<double>(v.realtime));
    settings.setNumber(renderKey, static_cast<double>(v.render));
    return settings.save();
}

void SettingsStore::reload()
{
    settings.reload();
}

} // namespace brutalis
