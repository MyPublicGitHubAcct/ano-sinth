// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/oscillators/pitch_drift.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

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

/// The per-user file: `Anoesis Audio/Brutalis.settings` in the user's
/// application data, read when the store is made and on reload(), written at
/// once on a change. It holds the defaults for new instances (written by
/// saveDefaults(), the settings page's "save as default"; missing or broken:
/// InstanceSettings{}) and MIDI control (docs/interop/midi-control.md#as-built):
/// the CC map, "respond to CCs" and pickup; and the default locks
/// (docs/interop/locking.md#as-built); and program change's two switches
/// (docs/interop/program-change.md#as-built); and the editor's default scale
/// (docs/gui/resizing.md#as-built). One store per process (the
/// processors share the user's), so its map is live in every instance.
/// Thread-safe; the audio thread only reads the map and the switches and
/// completes a learn.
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

    /// The CC map (one per process): the default map for a new user, the
    /// file's otherwise. Its targets are rows (their index) and
    /// midi::Target. The message thread arms learns; a learn completes on the
    /// audio thread and a processor's messageTick() saves it.
    [[nodiscard]] anoesis::interop::CcMap& midiMap() noexcept
    {
        return map;
    }
    [[nodiscard]] const anoesis::interop::CcMap& midiMap() const noexcept
    {
        return map;
    }
    /// Writes the map now. False if the file couldn't be written.
    bool saveMidiMap();
    /// `target` driven by no CC, written at once.
    bool forget(std::int32_t target);
    /// The default map, written at once.
    bool resetMidiMap();

    /// Whether CCs move knobs and learn (Sylenth1's `controlchanges`); on
    /// for a new user. Off, every CC is MIDI only: the engine still reads its
    /// own.
    [[nodiscard]] bool respondsToCcs() const noexcept
    {
        return respond.load(std::memory_order_relaxed);
    }
    /// Whether a knob somewhere else waits for the controller to cross it
    /// (anoesis::interop::CcPickup); off for a new user: knobs jump.
    [[nodiscard]] bool picksUp() const noexcept
    {
        return pickup.load(std::memory_order_relaxed);
    }
    /// Each writes the file at once if the value changed. False if it
    /// couldn't.
    bool setRespondToCcs(bool on);
    bool setPickup(bool on);

    /// Whether a MIDI program change selects a program (Sylenth1's
    /// `programchanges`); on for a new user. Off, program changes, bank
    /// selects and the CCs learned to the program, the bank and the two
    /// steps are ignored, and CC 0 and CC 32 are ordinary CCs. A host's own
    /// selection is never affected.
    [[nodiscard]] bool respondsToProgramChanges() const noexcept
    {
        return programChanges.load(std::memory_order_relaxed);
    }
    /// Whether CC 0 and CC 32 are bank select (v3.077's option); on for a
    /// new user. While on (and program changes too), they are taken before
    /// the CC map: not learnable, not mapped, not the engine's.
    [[nodiscard]] bool readsBankSelect() const noexcept
    {
        return bankSelect.load(std::memory_order_relaxed);
    }
    /// Each writes the file at once if the value changed. False if it
    /// couldn't.
    bool setProgramChanges(bool on);
    bool setBankSelect(bool on);

    /// The locks a new instance starts from, as LockSet::text()
    /// (docs/interop/locking.md#as-built); none for a new user.
    [[nodiscard]] std::string defaultLocks() const;
    /// Writes them now. False if the file couldn't be written.
    bool saveDefaultLocks(std::string_view text);

    /// The user's folder for banks and presets (docs/interop/banks.md#as-built),
    /// an absolute path; empty for the default, in the user's documents.
    [[nodiscard]] std::string contentFolder() const;
    /// The bank file a new instance opens, an absolute path; empty for none
    /// (the factory bank).
    [[nodiscard]] std::string defaultBank() const;
    /// Each writes the file now. False if it couldn't be written.
    bool setContentFolder(std::string_view path);
    bool setDefaultBank(std::string_view path);

    /// The scale a new instance's editor opens at (M1.11 task 3), as "Set as
    /// default" wrote it; 1 (100 %) if none, or if it isn't a number. The
    /// processor keeps it in the editor's range.
    [[nodiscard]] float defaultScale() const;
    /// Writes it now. False if the file couldn't be written.
    bool saveDefaultScale(float scale);

    /// Whether the cutoff knobs show their term in Hz (M1.11 task 4,
    /// docs/gui/layout.md#as-built); off for a new user.
    [[nodiscard]] bool cutoffInHz() const;
    /// Writes it now. False if the file couldn't be written.
    bool setCutoffInHz(bool on);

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
    static constexpr std::string_view midiMapKey = "midi_map";
    static constexpr std::string_view respondKey = "midi_respond";
    static constexpr std::string_view pickupKey = "midi_pickup";
    static constexpr std::string_view programChangesKey = "midi_program_changes";
    static constexpr std::string_view bankSelectKey = "midi_bank_select";
    static constexpr std::string_view locksKey = "default_locks";
    static constexpr std::string_view contentFolderKey = "content_folder";
    static constexpr std::string_view defaultBankKey = "default_bank";
    static constexpr std::string_view defaultScaleKey = "default_scale";
    static constexpr std::string_view cutoffInHzKey = "cutoff_in_hz";

private:
    void readMidi();
    bool saveMidi();

    anoesis::interop::UserSettingsFile settings;
    anoesis::interop::CcMap map;
    std::atomic<bool> respond{true};
    std::atomic<bool> pickup{false};
    std::atomic<bool> programChanges{true};
    std::atomic<bool> bankSelect{true};
};

} // namespace brutalis
