// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The tail a plugin reports to its host (M1.12 task 1, stage 1;
// docs/plugin/host-contract.md): how long the engine keeps sounding after its
// last note ends, measured on the representative patches (M1.8 task 7) and
// on variants with each knob that lengthens a tail at its end: the amp
// envelopes' Release at 25 s, the reverb at Size 10, the delay's Feedback at
// 100 %, and all three.

#pragma once

#include "bench_patches.hpp"

#include <cstddef>
#include <vector>

namespace anoesis::test::render
{

struct TailSettings
{
    std::size_t factor = 2; ///< the plugin's real-time default
    double sampleRate = 48000.0;
    std::size_t block = 512;
    double holdSeconds = 2.0;  ///< the keys held before they are released
    double capSeconds = 400.0; ///< given up after, from the release
};

struct Tail
{
    /// From the release to the last sample at or above each level (dBFS, the
    /// louder channel), and to the engine's isAtRest(), in seconds. 0 if the
    /// output never reached the level after the release.
    double above96 = 0.0;
    double above120 = 0.0;
    double atRest = 0.0;
    bool reachedRest = false; ///< false: still not at rest at the cap
};

/// Holds every key of `patch` (no automation) for holdSeconds, releases them
/// all at once, and renders until the engine is at rest or the cap.
[[nodiscard]] Tail measureTail(const BenchPatch& patch, const TailSettings& settings = {});

/// The variants: the patch with each tail at its longest, named
/// "<patch> + release 25 s", "+ reverb Size 10", "+ delay Feedback 100 %",
/// "+ all three".
[[nodiscard]] std::vector<BenchPatch> longestTails(const BenchPatch& patch);

} // namespace anoesis::test::render
