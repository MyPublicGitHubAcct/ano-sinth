// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The plugin's contract with its host (M1.12 task 1, decided 2026-12-14;
// docs/plugin/host-contract.md#as-built): the tail the plugin reports, the
// current patch's own, computed when the host asks.

#pragma once

#include <anoesis/dsp/engine/engine_event.hpp>

#include <array>
#include <cstddef>

namespace brutalis
{

/// How far above full scale the engine's output is taken to reach, dB. A
/// tail lasts until it is 120 dB under full scale, so each effect's is the
/// time it takes to fall this far less its wet level.
inline constexpr double tailHeadroomDb = 132.0;
/// What the rest adds (the other effects, the oversampling filters, an
/// envelope's last steps), s.
inline constexpr double tailMarginSeconds = 0.05;

/// The settings a tail depends on, in the engine's terms (the values its
/// parameter events carry), at the engine's fresh state until set.
struct TailPatch
{
    std::array<float, 2> ampReleaseSeconds{0.0f, 0.0f};
    bool reverbOn = false;
    float reverbSize = 0.5f; ///< 0-1
    float reverbPredelayMs = 0.0f;
    float reverbMix = 0.0f; ///< 0-1
    bool delayOn = false;
    bool delaySync = true;
    std::array<std::size_t, 2> delaySyncTimes{8, 8}; ///< indices into effects::delaySyncNoteValues
    std::array<float, 2> delaySeconds{0.25f, 0.25f}; ///< with Sync off
    float delayFeedback = 0.5f;                      ///< 0-1
    float delayMix = 0.0f;                           ///< 0-1

    /// Whether the tail reads parameter `p`.
    [[nodiscard]] static bool reads(anoesis::dsp::engine::Param p) noexcept;
    /// Takes a parameter's value as the engine does; one the tail doesn't
    /// read is ignored.
    void set(anoesis::dsp::engine::Param p, std::size_t index, float value) noexcept;
};

/// How long the engine may sound after its last note ends, s: the longer
/// amp release, then the longest of the effects' tails (each if on and wet),
/// then tailMarginSeconds. Each tail falls tailHeadroomDb less its wet
/// levels: the reverb's after its PreDelay at its Size's T60; the delay's
/// echoes at k = 0.9 x Feedback, at its longer time (under Sync, at `bpm`);
/// and the reverb's through the delay's echoes, at the slower of the two,
/// the echoes that overlap allowed for.
[[nodiscard]] double tailSeconds(const TailPatch& patch, double bpm) noexcept;

} // namespace brutalis
