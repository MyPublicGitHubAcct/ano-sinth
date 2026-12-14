// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "instance_settings.hpp"

#include "midi_control.hpp"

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

SettingsStore::SettingsStore(const juce::File& file) : settings(file, lockName), map(midi::engineCcs)
{
    readMidi();
}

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

std::string SettingsStore::defaultLocks() const
{
    return settings.text(locksKey).value_or(std::string{});
}

bool SettingsStore::saveDefaultLocks(std::string_view text)
{
    settings.setNumber(versionKey, 1.0);
    settings.setText(locksKey, text);
    return settings.save();
}

std::string SettingsStore::contentFolder() const
{
    return settings.text(contentFolderKey).value_or(std::string{});
}

std::string SettingsStore::defaultBank() const
{
    return settings.text(defaultBankKey).value_or(std::string{});
}

bool SettingsStore::setContentFolder(std::string_view path)
{
    settings.setNumber(versionKey, 1.0);
    settings.setText(contentFolderKey, path);
    return settings.save();
}

bool SettingsStore::setDefaultBank(std::string_view path)
{
    settings.setNumber(versionKey, 1.0);
    settings.setText(defaultBankKey, path);
    return settings.save();
}

float SettingsStore::defaultScale() const
{
    const auto v = settings.number(defaultScaleKey);
    if (!v.has_value() || !std::isfinite(*v))
    {
        return 1.0f;
    }
    return static_cast<float>(*v);
}

bool SettingsStore::saveDefaultScale(float scale)
{
    settings.setNumber(versionKey, 1.0);
    settings.setNumber(defaultScaleKey, static_cast<double>(scale));
    return settings.save();
}

bool SettingsStore::cutoffInHz() const
{
    return settings.number(cutoffInHzKey).value_or(0.0) >= 0.5;
}

bool SettingsStore::setCutoffInHz(bool on)
{
    if (cutoffInHz() == on)
    {
        return true;
    }
    settings.setNumber(versionKey, 1.0);
    settings.setNumber(cutoffInHzKey, on ? 1.0 : 0.0);
    return settings.save();
}

void SettingsStore::reload()
{
    settings.reload();
    readMidi();
}

void SettingsStore::readMidi()
{
    // No map in the file: a new user's, the default map. An empty one is a
    // map with every CC forgotten.
    if (const auto text = settings.text(midiMapKey))
    {
        midi::loadMapText(map, *text);
    }
    else
    {
        midi::assignDefaults(map);
    }
    respond.store(settings.number(respondKey).value_or(1.0) >= 0.5, std::memory_order_relaxed);
    pickup.store(settings.number(pickupKey).value_or(0.0) >= 0.5, std::memory_order_relaxed);
    programChanges.store(settings.number(programChangesKey).value_or(1.0) >= 0.5, std::memory_order_relaxed);
    bankSelect.store(settings.number(bankSelectKey).value_or(1.0) >= 0.5, std::memory_order_relaxed);
}

bool SettingsStore::saveMidi()
{
    settings.setNumber(versionKey, 1.0);
    settings.setText(midiMapKey, midi::mapText(map));
    settings.setNumber(respondKey, respondsToCcs() ? 1.0 : 0.0);
    settings.setNumber(pickupKey, picksUp() ? 1.0 : 0.0);
    settings.setNumber(programChangesKey, respondsToProgramChanges() ? 1.0 : 0.0);
    settings.setNumber(bankSelectKey, readsBankSelect() ? 1.0 : 0.0);
    return settings.save();
}

bool SettingsStore::saveMidiMap()
{
    return saveMidi();
}

bool SettingsStore::forget(std::int32_t target)
{
    map.forget(target);
    return saveMidi();
}

bool SettingsStore::resetMidiMap()
{
    midi::assignDefaults(map);
    return saveMidi();
}

bool SettingsStore::setRespondToCcs(bool on)
{
    if (respond.exchange(on, std::memory_order_relaxed) == on)
    {
        return true;
    }
    return saveMidi();
}

bool SettingsStore::setPickup(bool on)
{
    if (pickup.exchange(on, std::memory_order_relaxed) == on)
    {
        return true;
    }
    return saveMidi();
}

bool SettingsStore::setProgramChanges(bool on)
{
    if (programChanges.exchange(on, std::memory_order_relaxed) == on)
    {
        return true;
    }
    return saveMidi();
}

bool SettingsStore::setBankSelect(bool on)
{
    if (bankSelect.exchange(on, std::memory_order_relaxed) == on)
    {
        return true;
    }
    return saveMidi();
}

} // namespace brutalis
