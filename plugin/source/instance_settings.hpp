// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/oscillators/pitch_drift.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <juce_audio_processors/juce_audio_processors.h>

#include <cstddef>
#include <cstdint>

namespace brutalis
{

/// The settings outside a preset (docs/interop/session-state.md#as-built):
/// each instance owns them and saves them with its session; the per-user
/// file (SettingsStore) holds the defaults a new instance starts from.
struct InstanceSettings
{
    float masterTuneHz = 440.0f; ///< A4
    float driftCents = anoesis::dsp::PitchDrift::defaultDepthCents;
    std::uint32_t realtime = 2; ///< the oversampling factor in real time
    std::uint32_t render = 4;   ///< and for rendering (the host's offline mode)
};

/// Bitwise.
[[nodiscard]] bool sameSettings(const InstanceSettings& a, const InstanceSettings& b) noexcept;

/// Settings the engine takes as they are: a tuning that isn't finite and
/// positive is 440; drift is 0 to PitchDrift::maxDepthCents, 0 for one that
/// isn't a number; a factor is 1, 2, 4, 8 or 16, the one below anything
/// else (as Synth::setOversampling()).
[[nodiscard]] InstanceSettings sanitised(const InstanceSettings& s) noexcept;

/// The per-user file of defaults for new instances: `Anoesis Audio/Brutalis.settings`
/// in the user's application data, read when the store is made and on
/// reload(), written at once by saveDefaults() (the settings page's "save as
/// default"). Missing or broken: InstanceSettings{}. Thread-safe; never the
/// audio thread. Task 5 adds the MIDI learn map as keys of its own.
class SettingsStore
{
public:
    /// The user's file.
    SettingsStore();
    explicit SettingsStore(const juce::File& file);

    [[nodiscard]] InstanceSettings defaults() const;
    /// Writes the file now. False if it couldn't.
    bool saveDefaults(const InstanceSettings& s);
    /// Reads the file again.
    void reload();

    [[nodiscard]] const juce::File& file() const noexcept
    {
        return settings.file();
    }

    /// The file's keys (permanent once released).
    static constexpr std::string_view versionKey = "version";
    static constexpr std::string_view tuneKey = "master_tune";
    static constexpr std::string_view driftKey = "drift";
    static constexpr std::string_view realtimeKey = "oversampling_realtime";
    static constexpr std::string_view renderKey = "oversampling_render";

private:
    anoesis::interop::UserSettingsFile settings;
};

} // namespace brutalis
