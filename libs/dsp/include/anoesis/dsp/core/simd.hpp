// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>

#if defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#elif defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

/// Four floats in one register (docs/performance/filter-simd.md): the
/// "abstraction with a scalar fallback" CLAUDE.md asks of platform SIMD.
///
/// - simd::Floats and simd::Mask are the target's native backend: NEON on
///   AArch64, SSE2 on x86-64 (both in every such target's baseline), and
///   otherwise the portable one.
/// - simd::portable::Floats and Mask are std::array<float, 4> with a loop
///   per operation, which the compiler may auto-vectorise: the fallback on
///   a target with neither (a Cortex-M, until it gets its own backend), and
///   the tests' second witness on every target.
///
/// Code written once over a type V (a simd::Lanes) runs on either. The
/// operations are each one correctly rounded IEEE operation per lane, so a
/// lane does what scalar code does, operation for operation, with one
/// exception that the type makes explicit: the compiler may fuse a * b + c
/// into one fused multiply-add (Clang does within an expression,
/// -ffp-contract=on; GCC in ISO mode and MSVC don't; x86-64's baseline has
/// no FMA). mulAdd() and negMulAdd() fuse exactly when the scalar build
/// fuses the same expression: the native backend by `native::fused`, the
/// portable one by writing the scalar expression itself. Lane code that
/// writes mulAdd() wherever the scalar code it restates has a * b + c gives
/// the scalar code's results to the bit (docs/dsp/golden-renders.md). Where
/// Clang sees products on both sides of a sum, it fuses the left one.
///
/// Header-only, no allocation, no state; the native types are trivially
/// copyable values.
namespace anoesis::dsp::simd
{

inline constexpr std::size_t laneCount = 4;

// --- The portable backend ------------------------------------------------------

namespace portable
{

struct Mask
{
    std::array<bool, laneCount> v{};

    [[nodiscard]] static Mask all() noexcept
    {
        return {.v = {true, true, true, true}};
    }
    [[nodiscard]] static Mask none() noexcept
    {
        return {};
    }
};

struct Floats
{
    std::array<float, laneCount> v{};

    [[nodiscard]] static Floats splat(float x) noexcept
    {
        return {.v = {x, x, x, x}};
    }
    /// Four floats from p, which need not be aligned.
    [[nodiscard]] static Floats load(const float* p) noexcept
    {
        return {.v = {p[0], p[1], p[2], p[3]}}; // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    }
    void store(float* p) const noexcept
    {
        std::ranges::copy(v, p);
    }
};

namespace detail
{

template <typename F>
[[nodiscard]] inline Floats each(const F& f) noexcept
{
    Floats r;
    for (std::size_t i = 0; i < laneCount; ++i)
    {
        r.v[i] = f(i);
    }
    return r;
}

template <typename F>
[[nodiscard]] inline Mask eachMask(const F& f) noexcept
{
    Mask r;
    for (std::size_t i = 0; i < laneCount; ++i)
    {
        r.v[i] = f(i);
    }
    return r;
}

} // namespace detail

[[nodiscard]] inline Floats operator+(Floats a, Floats b) noexcept
{
    return detail::each([&](std::size_t i) { return a.v[i] + b.v[i]; });
}
[[nodiscard]] inline Floats operator-(Floats a, Floats b) noexcept
{
    return detail::each([&](std::size_t i) { return a.v[i] - b.v[i]; });
}
[[nodiscard]] inline Floats operator*(Floats a, Floats b) noexcept
{
    return detail::each([&](std::size_t i) { return a.v[i] * b.v[i]; });
}
[[nodiscard]] inline Floats operator/(Floats a, Floats b) noexcept
{
    return detail::each([&](std::size_t i) { return a.v[i] / b.v[i]; });
}
[[nodiscard]] inline Floats operator-(Floats a) noexcept
{
    return detail::each([&](std::size_t i) { return -a.v[i]; });
}
/// (a * b) + c, written as scalar code writes it: fused exactly when the
/// compiler fuses scalar code.
[[nodiscard]] inline Floats mulAdd(Floats a, Floats b, Floats c) noexcept
{
    return detail::each([&](std::size_t i) { return (a.v[i] * b.v[i]) + c.v[i]; });
}
/// c - (a * b), likewise.
[[nodiscard]] inline Floats negMulAdd(Floats a, Floats b, Floats c) noexcept
{
    return detail::each([&](std::size_t i) { return c.v[i] - (a.v[i] * b.v[i]); });
}
[[nodiscard]] inline Floats abs(Floats a) noexcept
{
    return detail::each([&](std::size_t i) { return std::fabs(a.v[i]); });
}
/// The magnitude of the first with the sign of the second (std::copysign).
[[nodiscard]] inline Floats copySign(Floats magnitude, Floats sign) noexcept
{
    return detail::each([&](std::size_t i) { return std::copysign(magnitude.v[i], sign.v[i]); });
}
/// False in a lane holding NaN, as scalar <.
[[nodiscard]] inline Mask operator<(Floats a, Floats b) noexcept
{
    return detail::eachMask([&](std::size_t i) { return a.v[i] < b.v[i]; });
}
[[nodiscard]] inline Mask operator<=(Floats a, Floats b) noexcept
{
    return detail::eachMask([&](std::size_t i) { return a.v[i] <= b.v[i]; });
}
[[nodiscard]] inline Mask operator&(Mask a, Mask b) noexcept
{
    return detail::eachMask([&](std::size_t i) { return a.v[i] && b.v[i]; });
}
[[nodiscard]] inline Mask operator|(Mask a, Mask b) noexcept
{
    return detail::eachMask([&](std::size_t i) { return a.v[i] || b.v[i]; });
}
/// a and not b.
[[nodiscard]] inline Mask andNot(Mask a, Mask b) noexcept
{
    return detail::eachMask([&](std::size_t i) { return a.v[i] && !b.v[i]; });
}
/// a where m is set, else b.
[[nodiscard]] inline Floats select(Mask m, Floats a, Floats b) noexcept
{
    return detail::each([&](std::size_t i) { return m.v[i] ? a.v[i] : b.v[i]; });
}
[[nodiscard]] inline bool any(Mask m) noexcept
{
    return std::ranges::any_of(m.v, [](bool b) { return b; });
}
/// Lane i's flag as bit i.
[[nodiscard]] inline std::uint32_t bits(Mask m) noexcept
{
    std::uint32_t b = 0;
    for (std::size_t i = 0; i < laneCount; ++i)
    {
        b |= (m.v[i] ? 1U : 0U) << i;
    }
    return b;
}
/// For y in [0, 2^23): trunc(y) as a float, and 2^trunc(y) built from its
/// exponent bits (trunc(y) <= 127 for a normal result), as fastTanh's
/// static_cast<std::int32_t> and detail::powerOfTwo().
inline void truncatedAndPower(Floats y, Floats& truncated, Floats& power) noexcept
{
    for (std::size_t i = 0; i < laneCount; ++i)
    {
        const auto n = static_cast<std::int32_t>(y.v[i]);
        truncated.v[i] = static_cast<float>(n);
        power.v[i] = std::bit_cast<float>(static_cast<std::uint32_t>(n + 127) << 23U);
    }
}

} // namespace portable

// --- The native backend --------------------------------------------------------

namespace native
{

#if defined(__aarch64__) || defined(_M_ARM64)

/// Whether the scalar build fuses a * b + c: Clang does (-ffp-contract=on,
/// its default); GCC in ISO mode and MSVC don't.
#ifdef __clang__
inline constexpr bool fused = true;
#else
inline constexpr bool fused = false;
#endif

struct Mask
{
    uint32x4_t v;

    [[nodiscard]] static Mask all() noexcept
    {
        return {.v = vdupq_n_u32(0xFFFFFFFFU)};
    }
    [[nodiscard]] static Mask none() noexcept
    {
        return {.v = vdupq_n_u32(0U)};
    }
};

struct Floats
{
    float32x4_t v;

    [[nodiscard]] static Floats splat(float x) noexcept
    {
        return {.v = vdupq_n_f32(x)};
    }
    [[nodiscard]] static Floats load(const float* p) noexcept
    {
        return {.v = vld1q_f32(p)};
    }
    void store(float* p) const noexcept
    {
        vst1q_f32(p, v);
    }
};

[[nodiscard]] inline Floats operator+(Floats a, Floats b) noexcept
{
    return {.v = vaddq_f32(a.v, b.v)};
}
[[nodiscard]] inline Floats operator-(Floats a, Floats b) noexcept
{
    return {.v = vsubq_f32(a.v, b.v)};
}
[[nodiscard]] inline Floats operator*(Floats a, Floats b) noexcept
{
    return {.v = vmulq_f32(a.v, b.v)};
}
[[nodiscard]] inline Floats operator/(Floats a, Floats b) noexcept
{
    return {.v = vdivq_f32(a.v, b.v)};
}
[[nodiscard]] inline Floats operator-(Floats a) noexcept
{
    return {.v = vnegq_f32(a.v)};
}
[[nodiscard]] inline Floats mulAdd(Floats a, Floats b, Floats c) noexcept
{
    if constexpr (fused)
    {
        return {.v = vfmaq_f32(c.v, a.v, b.v)};
    }
    else
    {
        return {.v = vaddq_f32(vmulq_f32(a.v, b.v), c.v)};
    }
}
[[nodiscard]] inline Floats negMulAdd(Floats a, Floats b, Floats c) noexcept
{
    if constexpr (fused)
    {
        return {.v = vfmsq_f32(c.v, a.v, b.v)};
    }
    else
    {
        return {.v = vsubq_f32(c.v, vmulq_f32(a.v, b.v))};
    }
}
[[nodiscard]] inline Floats abs(Floats a) noexcept
{
    return {.v = vabsq_f32(a.v)};
}
[[nodiscard]] inline Floats copySign(Floats magnitude, Floats sign) noexcept
{
    return {.v = vbslq_f32(vdupq_n_u32(0x80000000U), sign.v, magnitude.v)};
}
[[nodiscard]] inline Mask operator<(Floats a, Floats b) noexcept
{
    return {.v = vcltq_f32(a.v, b.v)};
}
[[nodiscard]] inline Mask operator<=(Floats a, Floats b) noexcept
{
    return {.v = vcleq_f32(a.v, b.v)};
}
[[nodiscard]] inline Mask operator&(Mask a, Mask b) noexcept
{
    return {.v = vandq_u32(a.v, b.v)};
}
[[nodiscard]] inline Mask operator|(Mask a, Mask b) noexcept
{
    return {.v = vorrq_u32(a.v, b.v)};
}
[[nodiscard]] inline Mask andNot(Mask a, Mask b) noexcept
{
    return {.v = vbicq_u32(a.v, b.v)};
}
[[nodiscard]] inline Floats select(Mask m, Floats a, Floats b) noexcept
{
    return {.v = vbslq_f32(m.v, a.v, b.v)};
}
[[nodiscard]] inline bool any(Mask m) noexcept
{
    return vmaxvq_u32(m.v) != 0U;
}
[[nodiscard]] inline std::uint32_t bits(Mask m) noexcept
{
    constexpr std::array<std::uint32_t, laneCount> weights{1U, 2U, 4U, 8U};
    return vaddvq_u32(vandq_u32(m.v, vld1q_u32(weights.data())));
}
inline void truncatedAndPower(Floats y, Floats& truncated, Floats& power) noexcept
{
    const int32x4_t n = vcvtq_s32_f32(y.v); // truncates, as static_cast<std::int32_t>
    truncated = {.v = vcvtq_f32_s32(n)};
    power = {.v = vreinterpretq_f32_s32(vshlq_n_s32(vaddq_s32(n, vdupq_n_s32(127)), 23))};
}

#elif defined(__SSE2__) || defined(_M_X64)

/// x86-64's baseline has no FMA, so no build fuses.
inline constexpr bool fused = false;

struct Mask
{
    __m128 v;

    [[nodiscard]] static Mask all() noexcept
    {
        return {.v = _mm_castsi128_ps(_mm_set1_epi32(-1))};
    }
    [[nodiscard]] static Mask none() noexcept
    {
        return {.v = _mm_setzero_ps()};
    }
};

struct Floats
{
    __m128 v;

    [[nodiscard]] static Floats splat(float x) noexcept
    {
        return {.v = _mm_set1_ps(x)};
    }
    [[nodiscard]] static Floats load(const float* p) noexcept
    {
        return {.v = _mm_loadu_ps(p)};
    }
    void store(float* p) const noexcept
    {
        _mm_storeu_ps(p, v);
    }
};

[[nodiscard]] inline Floats operator+(Floats a, Floats b) noexcept
{
    return {.v = _mm_add_ps(a.v, b.v)};
}
[[nodiscard]] inline Floats operator-(Floats a, Floats b) noexcept
{
    return {.v = _mm_sub_ps(a.v, b.v)};
}
[[nodiscard]] inline Floats operator*(Floats a, Floats b) noexcept
{
    return {.v = _mm_mul_ps(a.v, b.v)};
}
[[nodiscard]] inline Floats operator/(Floats a, Floats b) noexcept
{
    return {.v = _mm_div_ps(a.v, b.v)};
}
[[nodiscard]] inline Floats operator-(Floats a) noexcept
{
    return {.v = _mm_xor_ps(a.v, _mm_set1_ps(-0.0f))};
}
[[nodiscard]] inline Floats mulAdd(Floats a, Floats b, Floats c) noexcept
{
    return {.v = _mm_add_ps(_mm_mul_ps(a.v, b.v), c.v)};
}
[[nodiscard]] inline Floats negMulAdd(Floats a, Floats b, Floats c) noexcept
{
    return {.v = _mm_sub_ps(c.v, _mm_mul_ps(a.v, b.v))};
}
[[nodiscard]] inline Floats abs(Floats a) noexcept
{
    return {.v = _mm_andnot_ps(_mm_set1_ps(-0.0f), a.v)};
}
[[nodiscard]] inline Floats copySign(Floats magnitude, Floats sign) noexcept
{
    const __m128 signBit = _mm_set1_ps(-0.0f);
    return {.v = _mm_or_ps(_mm_andnot_ps(signBit, magnitude.v), _mm_and_ps(signBit, sign.v))};
}
[[nodiscard]] inline Mask operator<(Floats a, Floats b) noexcept
{
    return {.v = _mm_cmplt_ps(a.v, b.v)};
}
[[nodiscard]] inline Mask operator<=(Floats a, Floats b) noexcept
{
    return {.v = _mm_cmple_ps(a.v, b.v)};
}
[[nodiscard]] inline Mask operator&(Mask a, Mask b) noexcept
{
    return {.v = _mm_and_ps(a.v, b.v)};
}
[[nodiscard]] inline Mask operator|(Mask a, Mask b) noexcept
{
    return {.v = _mm_or_ps(a.v, b.v)};
}
[[nodiscard]] inline Mask andNot(Mask a, Mask b) noexcept
{
    return {.v = _mm_andnot_ps(b.v, a.v)};
}
[[nodiscard]] inline Floats select(Mask m, Floats a, Floats b) noexcept
{
    return {.v = _mm_or_ps(_mm_and_ps(m.v, a.v), _mm_andnot_ps(m.v, b.v))};
}
[[nodiscard]] inline bool any(Mask m) noexcept
{
    return _mm_movemask_ps(m.v) != 0;
}
[[nodiscard]] inline std::uint32_t bits(Mask m) noexcept
{
    return static_cast<std::uint32_t>(_mm_movemask_ps(m.v));
}
inline void truncatedAndPower(Floats y, Floats& truncated, Floats& power) noexcept
{
    const __m128i n = _mm_cvttps_epi32(y.v); // truncates, as static_cast<std::int32_t>
    truncated = {.v = _mm_cvtepi32_ps(n)};
    power = {.v = _mm_castsi128_ps(_mm_slli_epi32(_mm_add_epi32(n, _mm_set1_epi32(127)), 23))};
}

#else

using portable::Floats;
using portable::Mask;
/// Unknown here: the portable code fuses as scalar code does, whatever this is.
inline constexpr bool fused = false;

#endif

} // namespace native

/// The target's native lanes.
using native::Floats;
using native::Mask;

/// Whether the native backend is SIMD (false: it is the portable one).
inline constexpr bool hasNative = !std::same_as<native::Floats, portable::Floats>;

/// A lane type: simd::Floats or simd::portable::Floats.
template <typename V>
concept Lanes = std::same_as<V, native::Floats> || std::same_as<V, portable::Floats>;

/// The mask type that V's comparisons give.
template <Lanes V>
using MaskOf = decltype(V::splat(0.0f) < V::splat(0.0f));

/// Lane `index` of v (for the scalar fallbacks and the tests, not per sample).
template <Lanes V>
[[nodiscard]] inline float lane(V v, std::size_t index) noexcept
{
    std::array<float, laneCount> a{};
    v.store(a.data());
    return a[index];
}

/// v with lane `index` set to x.
template <Lanes V>
[[nodiscard]] inline V withLane(V v, std::size_t index, float x) noexcept
{
    std::array<float, laneCount> a{};
    v.store(a.data());
    a[index] = x;
    return V::load(a.data());
}

} // namespace anoesis::dsp::simd
