// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Golden renders (M1.8 task 6, stage 2; docs/dsp/golden-renders.md#the-decision).
// Each reference case keeps two files in tests/golden/render/:
//   <case>.sha256       the SHA-256 of its samples, checked on Apple Clang for
//                       arm64, where it was recorded: any change fails;
//   <case>.fingerprint  its band levels (fingerprint.hpp), checked within
//                       0.05 dB on every platform, where contraction and the C
//                       library move the samples' last bits.
// A hash-only case (RenderCase::hashOnly) has no fingerprint file.
// ANOESIS_UPDATE_GOLDEN=1 records them, on Apple Clang for arm64 only.

#pragma once

#include "render_case.hpp"

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/golden.hpp>

#include <filesystem>
#include <string>

namespace anoesis::test::render
{

/// True where the golden hashes are recorded and checked: Apple Clang for
/// arm64. Elsewhere contraction (x86-64 has no FMA without -mfma; GCC and MSVC
/// don't contract) or the C library give other last bits.
[[nodiscard]] constexpr bool hashesCheckedHere() noexcept
{
#if defined(__APPLE__) && defined(__clang__) && defined(__aarch64__)
    return true;
#else
    return false;
#endif
}

/// A fingerprint's tolerance: above every other build's noise measured in
/// stage 1 (0.023 dB with contraction off), below a 0.1 dB level change.
inline constexpr double fingerprintToleranceDb = 0.05;

struct GoldenRenderOptions
{
    std::filesystem::path goldenDirectory = defaultGoldenDirectory() / "render";
    /// Where a failed check writes the render (<case>.wav), its hash and its
    /// fingerprint, for listening and for diffing against the golden files.
    std::filesystem::path outputDirectory = defaultOutputDirectory() / "render";
    bool update = updateRequestedByEnvironment();
    bool checkHash = hashesCheckedHere();
    double toleranceDb = fingerprintToleranceDb;
};

struct GoldenRenderResult
{
    bool passed = false;
    bool hashCompared = false;
    bool fingerprintCompared = false;
    double fingerprintDb = 0.0; ///< the largest band-level change, if compared
    std::string message;
};

/// Checks `audio`, the render of `c`, against its golden files; in update
/// mode records them instead.
[[nodiscard]] GoldenRenderResult checkGoldenRender(const RenderCase& c, const Buffer& audio, double sampleRate,
                                                   const GoldenRenderOptions& options = {});

} // namespace anoesis::test::render
