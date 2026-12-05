// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// A render's fingerprint: each channel's level in eight bands over windows of
// 2048 samples, in dB (M1.8 task 6, stage 1; docs/dsp/golden-renders.md). A
// few kilobytes of text that a tolerance in dB can compare across compilers,
// where the samples' last bits differ.

#pragma once

#include <anoesis/test/buffer.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace anoesis::test::render
{

struct Fingerprint
{
    static constexpr std::size_t window = 2048;
    static constexpr std::size_t bands = 8;
    /// Levels are held at or above this (dBFS, a full-scale sine at 0): above
    /// float's rounding noise, which a last-bit change redraws (stage 1 found
    /// bands at -130 dBFS moving by 0.1 dB under a gain of 1.01).
    static constexpr double floorDb = -120.0;
    /// The bands' upper edges in Hz; the last band is the rest up to Nyquist.
    static constexpr std::array<double, bands - 1> upperEdgesHz{150.0, 300.0, 600.0, 1200.0, 2400.0, 4800.0, 9600.0};

    double sampleRate = 48000.0;
    std::size_t channels = 0;
    std::size_t windows = 0;
    std::vector<double> levels; ///< [window][channel][band], dB
};

[[nodiscard]] Fingerprint fingerprintOf(const Buffer& audio, double sampleRate);

/// The largest |a - b| over every level; infinity if the shapes differ.
[[nodiscard]] double maxDeviationDb(const Fingerprint& a, const Fingerprint& b);

/// Where two fingerprints differ most, for a failure's message.
struct Deviation
{
    double db = 0.0; ///< |a - b|; infinity if the shapes differ (and the place is 0)
    std::size_t window = 0;
    std::size_t channel = 0;
    std::size_t band = 0;
};

[[nodiscard]] Deviation largestDeviation(const Fingerprint& a, const Fingerprint& b);

/// One line per window, levels with `decimals` decimals.
[[nodiscard]] std::string toText(const Fingerprint& f, int decimals = 3);
[[nodiscard]] std::optional<Fingerprint> fromText(std::string_view text);

} // namespace anoesis::test::render
