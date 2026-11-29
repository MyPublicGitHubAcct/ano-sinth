// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/math/fast_math.hpp>

#include <algorithm>
#include <cmath>

/// The distortion's shapes and laws (M1.7 task 1, decided 2026-11-28;
/// docs/dsp/distortion.md), as pure float functions, so Phase 2's effects
/// and the Rack module (R1) can use them on their own.
///
/// - The shapes act on a driven sample v = drive x: Overdrive tanh, Foldback
///   a triangle fold (linear below +-1, reflected beyond), Clip hard at +-1.
///   Each is odd and passes 0 at 0, so silence stays silence.
/// - Bitcrush's quantiser is mid-tread: a level at 0, no DC on a symmetric
///   signal (the truncation it replaces adds half a step of DC; Sylenth1's
///   v1.20 fixed that).
/// - The laws take Amount, 0-10 (clamped by the caller): the shapers' drive
///   linear in dB from 0 to maxDriveDb, Bitcrush's 16 - 1.5 A bits
///   (continuous), Decimate's hold of (2^(0.8 A) - 1) / 48 kHz in seconds.
///   The three ranges are placeholders for the demo to measure (DS5, DS8,
///   DS9); a measurement changes a constant here, not the processor.
namespace anoesis::dsp::effects
{

/// The shapers' drive at Amount 10, in dB.
inline constexpr double maxDriveDb = 36.0;

/// Overdrive: tanh, soft from 0 (2% THD at drive 1 on a -6 dBFS sine).
[[nodiscard]] inline float overdrive(float v) noexcept
{
    return fastTanh(v);
}

/// Foldback: a triangle fold, v for |v| <= 1, reflected at +-1 beyond.
[[nodiscard]] inline float foldback(float v) noexcept
{
    float t = (v + 1.0f) * 0.25f;
    t -= std::floor(t);
    return 1.0f - std::fabs((4.0f * t) - 2.0f);
}

/// Clip: hard at +-1.
[[nodiscard]] inline float hardClip(float v) noexcept
{
    return std::clamp(v, -1.0f, 1.0f);
}

/// Bitcrush: round(x L) / L, `levels` (L) per unit.
[[nodiscard]] inline float quantise(float x, float levels) noexcept
{
    return std::round(x * levels) / levels;
}

/// The shapers' drive at Amount `a`: 1 at 0, 10^(maxDriveDb/20) at 10,
/// linear in dB.
[[nodiscard]] inline float distortionDrive(float a) noexcept
{
    constexpr auto octavesPerUnit = static_cast<float>(maxDriveDb / (10.0 * 20.0 * 0.30102999566398120));
    return fastExp2(a * octavesPerUnit);
}

/// Bitcrush's levels per unit at Amount `a`: 2^(bits - 1) for
/// bits = 16 - 1.5 a (at least 1), so 32768 at 0 and 1 at 10.
[[nodiscard]] inline float bitcrushLevels(float a) noexcept
{
    const float bits = std::max(1.0f, 16.0f - (1.5f * a));
    return fastExp2(bits - 1.0f);
}

/// Decimate's hold at Amount `a`, in seconds: 0 at 0 (every sample passes),
/// 255 / 48 kHz at 10 (188 Hz), the same at every host rate.
[[nodiscard]] inline float decimateHoldSeconds(float a) noexcept
{
    return (fastExp2(0.8f * a) - 1.0f) / 48000.0f;
}

} // namespace anoesis::dsp::effects
