// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Renders a reference case through the library's engine (M1.8 task 6, stage 1;
// docs/dsp/golden-renders.md), and compares two renders.

#pragma once

#include "render_case.hpp"

#include <anoesis/dsp/oscillators/min_blep.hpp>

#include <anoesis/test/buffer.hpp>

#include <cstddef>
#include <functional>
#include <optional>

namespace anoesis::test::render
{

/// The oscillators' residual table, built once and shared by every engine.
[[nodiscard]] const dsp::MinBlepTable& minBlepTable();

struct RenderOptions
{
    std::size_t hostBlock = 512;
    std::optional<double> sampleRate;        ///< the case's if not given
    std::optional<std::size_t> oversampling; ///< the case's if not given
    /// Called around each process() call (allocation counting in the tests).
    std::function<void()> beforeProcess;
    std::function<void()> afterProcess;
};

struct Rendered
{
    Buffer audio{2, 0};
    double sampleRate = 48000.0;
    std::size_t guard = 0;   ///< OutputGuard's count; 0 in every render
    std::size_t dropped = 0; ///< the engine's dropped events; 0 in every render
    bool atRest = false;     ///< Synth::isAtRest() after the last sample
};

/// The case rendered in host blocks of `options.hostBlock`, stereo.
[[nodiscard]] Rendered renderCase(const RenderCase& c, const RenderOptions& options = {});

/// How two renders of the same length differ.
struct Comparison
{
    bool identical = false;
    std::size_t differing = 0;      ///< samples, both channels
    std::size_t firstDiffering = 0; ///< frame, if any differ
    double maxAbs = 0.0;
    std::uint32_t maxUlps = 0;     ///< the largest distance in representable floats
    double differenceDb = -999.0;  ///< the difference's energy re the reference's
    double worstWindowDb = -999.0; ///< the same over 10 ms windows, the worst (floor: -120 dBFS)
    double fingerprintDb = 0.0;    ///< the largest band-level change (fingerprint.hpp)
};

[[nodiscard]] Comparison compare(const Buffer& candidate, const Buffer& reference, double sampleRate);

} // namespace anoesis::test::render
