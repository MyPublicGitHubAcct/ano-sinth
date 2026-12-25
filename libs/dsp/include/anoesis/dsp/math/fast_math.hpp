// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/core/simd.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <numbers>

/// Fast approximations of exp2, tanh, and sin and cos for per-sample use
/// (pitch and level modulation, saturating filter stages, the chorus's LFO).
/// Branch-free apart from selects, no tables, float only. Measured accuracy
/// (tests/dsp/math/fast_math_test.cpp):
///
///   fastExp2    relative error < 5e-7 over [-126, 127]; exact at integers
///   fastTanh    absolute error < 2e-7, relative error < 1e-6 everywhere
///   fastSinCos  absolute error < 1.2e-7 (9.6e-8 measured); exact at the quarter cycles
///
/// fastTanh also comes over four lanes (simd.hpp), each lane the scalar
/// function to the bit.
///
/// Design and derivation: docs/dsp/fast-math.md
namespace anoesis::dsp
{

namespace detail
{

/// q(f) ~= 2^f - 1 for f in [0, 1], with q(0) = 0 and q(1) = 1 built in.
/// Degree-5 minimax for relative error (5.6e-7), designed by
/// tools/design/exp2_polynomial.py.
[[nodiscard]] inline float exp2MinusOneUnit(float f) noexcept
{
    // c1 is close to ln 2 but deliberately not equal: it is the minimax value.
    constexpr float c1 = 6.931475673e-01f; // NOLINT(modernize-use-std-numbers)
    constexpr float c2 = 2.402067909e-01f;
    constexpr float c3 = 5.566123860e-02f;
    constexpr float c4 = 9.189177681e-03f;
    constexpr float c5 = 1.795225531e-03f;
    return f * (c1 + (f * (c2 + (f * (c3 + (f * (c4 + (f * c5))))))));
}

/// 2^n as a float, built directly from its exponent bits. n in [-126, 127].
[[nodiscard]] inline float powerOfTwo(std::int32_t n) noexcept
{
    return std::bit_cast<float>(static_cast<std::uint32_t>(n + 127) << 23U);
}

/// floor(x) as an integer, for x well inside the int32 range. Avoids
/// std::floor, which is a library call on x86-64 without SSE4.1.
[[nodiscard]] inline std::int32_t floorToInt(float x) noexcept
{
    const auto truncated = static_cast<std::int32_t>(x);
    return truncated - (x < static_cast<float>(truncated) ? 1 : 0);
}

} // namespace detail

/// 2^x. Inputs are clamped to [-126, 127], so the result is always a normal,
/// finite float (never a denormal or inf). NaN gives 2^-126.
[[nodiscard]] inline float fastExp2(float x) noexcept
{
    // std::max(lo, x) returns lo for NaN, so the integer conversion below never
    // sees NaN (converting NaN to int is undefined behaviour).
    x = std::min(127.0f, std::max(-126.0f, x));
    const auto i = detail::floorToInt(x);
    const auto scale = detail::powerOfTwo(i);
    return scale + (scale * detail::exp2MinusOneUnit(x - static_cast<float>(i)));
}

/// tanh(x), with the exact symmetry tanh(-x) = -tanh(x). Saturates to exactly
/// +-1 for |x| >= 8.6 (tanh(8.6) is within 7e-8 of 1). NaN gives +-1.
[[nodiscard]] inline float fastTanh(float x) noexcept
{
    // tanh|x| = (e^2|x| - 1) / (e^2|x| + 1) = m / (m + 2), with m = e^2|x| - 1
    // computed as (2^i - 1) + 2^i * q(f). For small x, i = 0 and m = q(f),
    // which keeps full relative precision (a naive 1 - 2 / (e + 1) cancels).
    //
    // Saturation point: below 8.6, m < 2^25, so m + 2 is exact in float and
    // the quotient is monotonic. Above about 8.66, m + 2 would round
    // alternately up and down, and the result would wobble by one ulp.
    constexpr float saturationPoint = 8.6f;
    constexpr float twoLog2e = 2.0f * std::numbers::log2e_v<float>;

    const auto magnitude = std::min(saturationPoint, std::fabs(x)); // NaN -> saturationPoint
    const auto y = twoLog2e * magnitude;
    const auto i = static_cast<std::int32_t>(y); // y >= 0, so truncation is floor
    const auto scale = detail::powerOfTwo(i);
    const auto m = (scale - 1.0f) + (scale * detail::exp2MinusOneUnit(y - static_cast<float>(i)));
    const auto t = magnitude < saturationPoint ? m / (m + 2.0f) : 1.0f;
    return std::copysign(t, x);
}

/// fastTanh over four lanes, each lane fastTanh(float) to the bit: the same
/// operations in the same order, a * b + c written as mulAdd() wherever the
/// scalar code has it (simd.hpp), the branches as selects. Keep the two in
/// step: tests/dsp/math/fast_math_test.cpp compares them.
template <simd::Lanes V>
[[nodiscard]] inline V fastTanh(V x) noexcept
{
    constexpr float saturationPoint = 8.6f;
    constexpr float twoLog2e = 2.0f * std::numbers::log2e_v<float>;
    const V saturation = V::splat(saturationPoint);
    const V magnitudeIn = abs(x);
    // std::min(saturationPoint, |x|): the second unless it is less, so NaN -> saturationPoint.
    const V magnitude = select(magnitudeIn < saturation, magnitudeIn, saturation);
    const V y = V::splat(twoLog2e) * magnitude;
    V truncated{};
    V scale{};
    truncatedAndPower(y, truncated, scale);
    const V f = y - truncated;
    // detail::exp2MinusOneUnit(f): each c + f * (...) fused, the outer product not.
    V q = mulAdd(f, V::splat(1.795225531e-03f), V::splat(9.189177681e-03f));
    q = mulAdd(f, q, V::splat(5.566123860e-02f));
    q = mulAdd(f, q, V::splat(2.402067909e-01f));
    q = mulAdd(f, q, V::splat(6.931475673e-01f)); // NOLINT(modernize-use-std-numbers): the minimax value
    q = f * q;
    const V m = mulAdd(scale, q, scale - V::splat(1.0f));
    const V t = select(magnitude < saturation, m / (m + V::splat(2.0f)), V::splat(1.0f));
    return copySign(t, x);
}

/// sin and cos of a phase in fixed point, 2^64 a cycle (the LFOs' 32.32
/// phase): one reduction for both. The quadrant comes from the top two bits
/// and the eighth within it from the next, exactly, in integers; then sin
/// and cos of y in [0, pi/4] by their Taylor series (the first omitted
/// terms, y^11/11! and y^12/12!, are below 2e-9 there). Exact at the quarter
/// cycles. Float only, so it suits a Cortex-M4F as well (docs/dsp/chorus.md).
struct SinCos
{
    float sine = 0.0f;
    float cosine = 1.0f;
};

[[nodiscard]] inline SinCos fastSinCos(std::uint64_t phase) noexcept
{
    constexpr std::uint64_t quarterMask = (std::uint64_t{1} << 62U) - 1U;
    constexpr std::uint64_t eighth = std::uint64_t{1} << 61U;
    // y = (the distance into the quadrant, folded at its middle) x pi/2, from
    // the top 30 of its 62 bits.
    constexpr float toRadians = std::numbers::pi_v<float> * 0.5f * 0x1p-30f;
    const auto quadrant = static_cast<unsigned>(phase >> 62U);
    const std::uint64_t into = phase & quarterMask;
    const bool upper = into > eighth;
    const std::uint64_t folded = upper ? (quarterMask + 1U) - into : into;
    const float y = static_cast<float>(folded >> 32U) * toRadians;
    const float y2 = y * y;
    // sin y = y (1 - y^2/3! + y^4/5! - y^6/7! + y^8/9!), Horner in y^2.
    constexpr float s3 = -1.0f / 6.0f;
    constexpr float s5 = 1.0f / 120.0f;
    constexpr float s7 = -1.0f / 5040.0f;
    constexpr float s9 = 1.0f / 362880.0f;
    float s = s7 + (y2 * s9);
    s = s5 + (y2 * s);
    s = s3 + (y2 * s);
    s = y + (y * y2 * s);
    // cos y = 1 - y^2/2! + y^4/4! - y^6/6! + y^8/8! - y^10/10!.
    constexpr float c2 = -0.5f;
    constexpr float c4 = 1.0f / 24.0f;
    constexpr float c6 = -1.0f / 720.0f;
    constexpr float c8 = 1.0f / 40320.0f;
    constexpr float c10 = -1.0f / 3628800.0f;
    float c = c8 + (y2 * c10);
    c = c6 + (y2 * c);
    c = c4 + (y2 * c);
    c = c2 + (y2 * c);
    c = 1.0f + (y2 * c);
    // Within the quadrant: sin and cos of the angle, swapped past its middle.
    const float a = upper ? c : s;
    const float b = upper ? s : c;
    switch (quadrant)
    {
    case 0:
        return {.sine = a, .cosine = b};
    case 1:
        return {.sine = b, .cosine = -a};
    case 2:
        return {.sine = -a, .cosine = -b};
    default:
        return {.sine = -b, .cosine = a};
    }
}

} // namespace anoesis::dsp
