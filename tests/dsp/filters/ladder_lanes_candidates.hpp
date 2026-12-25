// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The ladder's Newton solve over SIMD lanes (Phase 3's first item, brought
// forward on 2026-12-24; docs/performance/filter-simd.md): the prototype.
// Test-only; no library code changes until the project owner decides.
//
// LadderSolver solves one channel's sample at a time. The work in a sample
// is a chain of four stages (each needs the one before), so it doesn't
// vectorise within a channel; it does across channels, each lane of a SIMD
// register one channel doing the same arithmetic. The candidates, one axis
// each, the expected recommendation first:
//
// - Layout, where the four lanes come from:
//     voice:  a voice's two filters x two channels (A L, A R, B L, B R), one
//             solve for both filters. Full on a stereo voice with both parts.
//     stereo: one filter's two channels, two lanes of four.
//     scalar: one channel at a time: LadderFilter today, the reference.
//   Across voices (four voices' same filter and channel) isn't prototyped:
//   it needs the voice allocator to render every voice's filter input
//   before any filter runs; the write-up estimates it from the same kernel.
// - Backend:
//     native:   NEON on AArch64, SSE2 on x86-64 (both in every target's
//               baseline), else portable.
//     portable: std::array<float, 4> with a loop per operation, the
//               compiler's auto-vectorisation (also the fallback on a target
//               with neither, such as a Cortex-M).
// - Convergence:
//     masked:   a lane that has converged is frozen while the others step,
//               so each lane is the scalar solve to the bit.
//     unmasked: every lane steps until all have converged (no blend).
// - Lanes needed before the lane solve is used (minLanes): 2 (a lone
//   channel takes the scalar solve) or 1 (always the lanes).
// - First guess, for the iteration counts (scalar, report only):
//     linearised:   the loop linearised at the state (today);
//     previous:     the previous sample's solution;
//     extrapolated: 2 y[n-1] - y[n-2].
//
// Exactness. Clang fuses a * b + c into one FMA within an expression
// (-ffp-contract=on, docs/dsp/golden-renders.md), preferring the left
// operand's product when both sides are products. The lane code writes
// every such place as mulAdd() or negMulAdd(): the native backend fuses
// there exactly when the scalar build does (Clang on AArch64; not SSE2,
// GCC or MSVC), and the portable backend writes the same expression the
// scalar code does. Everything else is one rounding per operation in the
// same order. So the masked lane solve is LadderSolver to the bit, and the
// voice pair is two LadderFilters to the bit; the tests check both.
//
// The pair restates LadderFilter's controls (its smoothers, grid and taps)
// operation for operation, as ladder_reference.hpp restates the solver.

#pragma once

#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/denormals.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/filters/ladder_filter.hpp>
#include <anoesis/dsp/filters/ladder_solver.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>
#include <string_view>
#include <vector>

#if defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#elif defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

namespace anoesis::test::ladder_lanes
{

namespace dsp = anoesis::dsp;

inline constexpr std::size_t laneCount = 4;

// --- The portable backend --------------------------------------------------------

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
    using MaskType = Mask;
    std::array<float, laneCount> v{};

    [[nodiscard]] static Floats splat(float x) noexcept
    {
        return {.v = {x, x, x, x}};
    }
    [[nodiscard]] static Floats load(const float* p) noexcept
    {
        return {.v = {p[0], p[1], p[2], p[3]}}; // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    }
    void store(float* p) const noexcept
    {
        std::ranges::copy(v, p);
    }
};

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

[[nodiscard]] inline Floats operator+(Floats a, Floats b) noexcept
{
    return each([&](std::size_t i) { return a.v[i] + b.v[i]; });
}
[[nodiscard]] inline Floats operator-(Floats a, Floats b) noexcept
{
    return each([&](std::size_t i) { return a.v[i] - b.v[i]; });
}
[[nodiscard]] inline Floats operator*(Floats a, Floats b) noexcept
{
    return each([&](std::size_t i) { return a.v[i] * b.v[i]; });
}
[[nodiscard]] inline Floats operator/(Floats a, Floats b) noexcept
{
    return each([&](std::size_t i) { return a.v[i] / b.v[i]; });
}
[[nodiscard]] inline Floats operator-(Floats a) noexcept
{
    return each([&](std::size_t i) { return -a.v[i]; });
}
/// a * b + c, written as the scalar code writes it: the compiler fuses it
/// exactly when it fuses the scalar code.
[[nodiscard]] inline Floats mulAdd(Floats a, Floats b, Floats c) noexcept
{
    return each([&](std::size_t i) { return (a.v[i] * b.v[i]) + c.v[i]; });
}
/// c - a * b, likewise.
[[nodiscard]] inline Floats negMulAdd(Floats a, Floats b, Floats c) noexcept
{
    return each([&](std::size_t i) { return c.v[i] - (a.v[i] * b.v[i]); });
}
[[nodiscard]] inline Floats abs(Floats a) noexcept
{
    return each([&](std::size_t i) { return std::fabs(a.v[i]); });
}
[[nodiscard]] inline Floats copySign(Floats magnitude, Floats sign) noexcept
{
    return each([&](std::size_t i) { return std::copysign(magnitude.v[i], sign.v[i]); });
}
[[nodiscard]] inline Mask operator<(Floats a, Floats b) noexcept
{
    return eachMask([&](std::size_t i) { return a.v[i] < b.v[i]; });
}
[[nodiscard]] inline Mask operator<=(Floats a, Floats b) noexcept
{
    return eachMask([&](std::size_t i) { return a.v[i] <= b.v[i]; });
}
[[nodiscard]] inline Mask operator&(Mask a, Mask b) noexcept
{
    return eachMask([&](std::size_t i) { return a.v[i] && b.v[i]; });
}
[[nodiscard]] inline Mask operator|(Mask a, Mask b) noexcept
{
    return eachMask([&](std::size_t i) { return a.v[i] || b.v[i]; });
}
/// a and not b.
[[nodiscard]] inline Mask andNot(Mask a, Mask b) noexcept
{
    return eachMask([&](std::size_t i) { return a.v[i] && !b.v[i]; });
}
[[nodiscard]] inline Floats select(Mask m, Floats a, Floats b) noexcept
{
    return each([&](std::size_t i) { return m.v[i] ? a.v[i] : b.v[i]; });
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
/// trunc(y) as a float, and 2^trunc(y) built from its exponent bits
/// (fastTanh's i and detail::powerOfTwo(i)).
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

// --- The native backend ----------------------------------------------------------

namespace native
{

#if defined(__aarch64__) || defined(_M_ARM64)

/// Whether the scalar build fuses a * b + c: Clang does (-ffp-contract=on);
/// GCC in ISO mode and MSVC don't.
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
    using MaskType = Mask;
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
    const uint32x4_t weights{1U, 2U, 4U, 8U};
    return vaddvq_u32(vandq_u32(m.v, weights));
}
inline void truncatedAndPower(Floats y, Floats& truncated, Floats& power) noexcept
{
    const int32x4_t n = vcvtq_s32_f32(y.v); // truncates, as static_cast<int32_t>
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
    using MaskType = Mask;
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
    const __m128i n = _mm_cvttps_epi32(y.v); // truncates, as static_cast<int32_t>
    truncated = {.v = _mm_cvtepi32_ps(n)};
    power = {.v = _mm_castsi128_ps(_mm_slli_epi32(_mm_add_epi32(n, _mm_set1_epi32(127)), 23))};
}

#else

using portable::Floats;
using portable::Mask;
inline constexpr bool fused = false; // unknown: the portable code fuses as the scalar code does

#endif

} // namespace native

// --- The saturators over lanes ---------------------------------------------------

/// dsp::fastTanh over lanes, operation for operation.
template <typename V>
[[nodiscard]] inline V fastTanh(V x) noexcept
{
    constexpr float saturationPoint = 8.6f;
    constexpr float twoLog2e = 2.0f * std::numbers::log2e_v<float>;
    const V saturation = V::splat(saturationPoint);
    const V magnitudeIn = abs(x);
    const V magnitude = select(magnitudeIn < saturation, magnitudeIn, saturation); // std::min(8.6, |x|); NaN -> 8.6
    const V y = V::splat(twoLog2e) * magnitude;
    V truncated{};
    V scale{};
    truncatedAndPower(y, truncated, scale);
    const V f = y - truncated;
    // detail::exp2MinusOneUnit(f): each c + f * (...) fused, the last product not.
    V q = mulAdd(f, V::splat(1.795225531e-03f), V::splat(9.189177681e-03f));
    q = mulAdd(f, q, V::splat(5.566123860e-02f));
    q = mulAdd(f, q, V::splat(2.402067909e-01f));
    q = mulAdd(f, q, V::splat(6.931475673e-01f)); // NOLINT(modernize-use-std-numbers): the minimax value
    q = f * q;
    const V m = mulAdd(scale, q, scale - V::splat(1.0f));
    const V t = select(magnitude < saturation, m / (m + V::splat(2.0f)), V::splat(1.0f));
    return copySign(t, x);
}

/// A scalar saturator's lane form.
template <typename V, typename Sat>
struct LaneSaturator;

template <typename V>
struct LaneSaturator<V, dsp::TanhSaturator>
{
    [[nodiscard]] static V value(V x) noexcept
    {
        return fastTanh(x);
    }
    [[nodiscard]] static V slope(V /*x*/, V value) noexcept
    {
        return negMulAdd(value, value, V::splat(1.0f));
    }
    [[nodiscard]] static V secant(V x) noexcept
    {
        return select(abs(x) < V::splat(1e-4f), V::splat(1.0f), fastTanh(x) / x);
    }
};

template <typename V>
struct LaneSaturator<V, dsp::CubicSaturator>
{
    static constexpr float knee = dsp::CubicSaturator::knee;
    static constexpr float cubic = dsp::CubicSaturator::cubic;

    /// std::clamp(x, -knee, knee): x < lo ? lo : (hi < x ? hi : x).
    [[nodiscard]] static V clamped(V x) noexcept
    {
        const V lo = V::splat(-knee);
        const V hi = V::splat(knee);
        return select(x < lo, lo, select(hi < x, hi, x));
    }
    [[nodiscard]] static V value(V x) noexcept
    {
        const V c = clamped(x);
        return negMulAdd(V::splat(cubic) * c * c, c, c);
    }
    [[nodiscard]] static V slope(V x, V /*value*/) noexcept
    {
        const V c = clamped(x);
        return negMulAdd(V::splat(3.0f * cubic) * c, c, V::splat(1.0f));
    }
    [[nodiscard]] static V secant(V x) noexcept
    {
        const V magnitude = abs(x);
        return select(magnitude <= V::splat(knee), negMulAdd(V::splat(cubic) * x, x, V::splat(1.0f)),
                      V::splat(1.0f) / magnitude);
    }
};

// --- The lane solve --------------------------------------------------------------

enum class Layout : std::uint8_t
{
    voice,
    stereo,
    scalar,
};

enum class Backend : std::uint8_t
{
    native,
    portable,
};

enum class Convergence : std::uint8_t
{
    masked,
    unmasked,
};

enum class FirstGuess : std::uint8_t
{
    linearised,
    previous,
    extrapolated,
};

struct Settings
{
    Layout layout = Layout::voice;
    Backend backend = Backend::native;
    Convergence convergence = Convergence::masked;
    /// Fewer filled lanes than this take the scalar solve.
    std::size_t minLanes = 2;
};

/// Four channels' LadderStates, one lane each.
template <typename V>
struct LaneState
{
    std::array<V, 4> s{};
    V previousU{};
};

/// Four channels' solutions.
template <typename V>
struct LaneSolution
{
    V u{};
    std::array<V, 4> y{};
};

/// LadderSolver's Newton half over four lanes (its private newton(), op for
/// op). Returns the lanes that converged as bits; those lanes' solutions are
/// in `out` and their states updated. The others' states are untouched, for
/// the scalar fallback. `iterations`, when given, gets each converged lane's
/// count.
template <typename V, typename Sat, Convergence C>
[[nodiscard]] inline std::uint32_t newtonLanes(LaneState<V>& state, V x, V g, V k, LaneSolution<V>& out,
                                               std::array<std::uint32_t, laneCount>* iterations = nullptr) noexcept
{
    using S = LaneSaturator<V, Sat>;
    using M = decltype(V::splat(0.0f) < V::splat(0.0f));
    auto& s = state.s;
    auto& y = out.y;
    const V one = V::splat(1.0f);

    // The first guess: the loop linearised at the state.
    {
        V a = one;
        V b = V::splat(0.0f);
        std::array<V, 4> ai{};
        std::array<V, 4> bi{};
        V inSecant = S::secant(state.previousU);
        for (std::size_t i = 0; i < 4; ++i)
        {
            const V stageSecant = S::secant(s[i]);
            const V scale = one / mulAdd(g, stageSecant, one);
            ai[i] = g * inSecant * scale;
            bi[i] = s[i] * scale;
            a = a * ai[i];
            b = mulAdd(ai[i], b, bi[i]);
            inSecant = stageSecant;
        }
        V in = negMulAdd(k, b, x) / mulAdd(k, a, one);
        for (std::size_t i = 0; i < 4; ++i)
        {
            y[i] = mulAdd(ai[i], in, bi[i]);
            in = y[i];
        }
    }

    M active = M::all();
    M converged = M::none();
    const V tolerance = V::splat(dsp::LadderSolver::newtonTolerance);
    for (std::uint32_t iteration = 0; iteration < dsp::LadderSolver::maxNewtonIterations; ++iteration)
    {
        const V u = negMulAdd(k, y[3], x);
        const V tu = S::value(u);
        const V du = S::slope(u, tu);
        std::array<V, 4> p{};
        std::array<V, 4> q{};
        V previousT = tu;
        V previousSlope = du;
        for (std::size_t i = 0; i < 4; ++i)
        {
            const V t = S::value(y[i]);
            const V d = S::slope(y[i], t);
            const V residual = negMulAdd(g, previousT - t, y[i] - s[i]);
            const V diagonal = one / mulAdd(g, d, one);
            if (i == 0)
            {
                p[0] = (-residual) * diagonal;
                q[0] = (-(g * k * du)) * diagonal;
            }
            else
            {
                p[i] = mulAdd(g * previousSlope, p[i - 1], -residual) * diagonal;
                q[i] = g * previousSlope * q[i - 1] * diagonal;
            }
            previousT = t;
            previousSlope = d;
        }
        const V delta4 = p[3] / (one - q[3]);
        V largest = V::splat(0.0f);
        for (std::size_t i = 0; i < 4; ++i)
        {
            const V delta = i == 3 ? delta4 : mulAdd(q[i], delta4, p[i]);
            if constexpr (C == Convergence::masked)
            {
                y[i] = select(active, y[i] + delta, y[i]);
            }
            else
            {
                y[i] = y[i] + delta;
            }
            const V magnitude = abs(delta);
            largest = select(largest < magnitude, magnitude, largest); // std::max(largest, |delta|)
        }
        const M now = active & (largest < tolerance);
        if (iterations != nullptr)
        {
            const auto b = bits(now);
            for (std::size_t lane = 0; lane < laneCount; ++lane)
            {
                if (((b >> lane) & 1U) != 0U)
                {
                    (*iterations)[lane] = iteration + 1;
                }
            }
        }
        converged = converged | now;
        active = andNot(active, now);
        if (!any(active))
        {
            break;
        }
    }

    // The converged lanes' finish: the loop input's saturator, the states.
    const V u = negMulAdd(k, y[3], x);
    out.u = S::value(u);
    const V smallest = V::splat(std::numeric_limits<float>::min());
    const V zero = V::splat(0.0f);
    for (std::size_t i = 0; i < 4; ++i)
    {
        const V next = mulAdd(V::splat(2.0f), y[i], -s[i]); // (2 y) - s; 2 y is exact
        s[i] = select(converged, select(abs(next) < smallest, zero, next), s[i]);
    }
    state.previousU = select(converged, select(abs(u) < smallest, zero, u), state.previousU);
    return bits(converged);
}

/// Lane `index` of v.
template <typename V>
[[nodiscard]] inline float lane(V v, std::size_t index) noexcept
{
    std::array<float, laneCount> a{};
    v.store(a.data());
    return a[index];
}

/// v with lane `index` set to x.
template <typename V>
[[nodiscard]] inline V withLane(V v, std::size_t index, float x) noexcept
{
    std::array<float, laneCount> a{};
    v.store(a.data());
    a[index] = x;
    return V::load(a.data());
}

/// Lane `index`'s scalar state.
template <typename V>
[[nodiscard]] inline dsp::LadderState stateOf(const LaneState<V>& st, std::size_t index) noexcept
{
    dsp::LadderState s;
    for (std::size_t i = 0; i < 4; ++i)
    {
        s.s[i] = lane(st.s[i], index);
    }
    s.previousU = lane(st.previousU, index);
    return s;
}

template <typename V>
inline void setState(LaneState<V>& st, std::size_t index, const dsp::LadderState& s) noexcept
{
    for (std::size_t i = 0; i < 4; ++i)
    {
        st.s[i] = withLane(st.s[i], index, s.s[i]);
    }
    st.previousU = withLane(st.previousU, index, s.previousU);
}

/// LadderSolver::solve() over four lanes: Newton in lanes, then the nested
/// solve, scalar, for each lane that didn't converge. Returns the lanes
/// that fell back, as bits.
template <typename V, typename Sat, Convergence C>
inline std::uint32_t solveLanes(LaneState<V>& state, V x, V g, V k, LaneSolution<V>& out,
                                std::array<std::uint32_t, laneCount>* iterations = nullptr) noexcept
{
    // A non-finite input counts as 0, as LadderSolver's does.
    x = select(abs(x) < V::splat(std::numeric_limits<float>::infinity()), x, V::splat(0.0f));
    const auto converged = newtonLanes<V, Sat, C>(state, x, g, k, out, iterations);
    const auto fellBack = ~converged & 0xFU;
    if (fellBack == 0U)
    {
        return 0U;
    }
    for (std::size_t l = 0; l < laneCount; ++l)
    {
        if (((fellBack >> l) & 1U) == 0U)
        {
            continue;
        }
        auto scalar = stateOf(state, l);
        const auto solution = dsp::LadderSolver::solveNested<Sat>(scalar, lane(x, l), lane(g, l), lane(k, l));
        setState(state, l, scalar);
        out.u = withLane(out.u, l, solution.u);
        for (std::size_t i = 0; i < 4; ++i)
        {
            out.y[i] = withLane(out.y[i], l, solution.y[i]);
        }
        if (iterations != nullptr)
        {
            (*iterations)[l] = dsp::LadderSolver::maxNewtonIterations;
        }
    }
    return fellBack;
}

// --- One filter's controls, restated from LadderFilter ---------------------------

/// LadderFilter's controls, smoothers and grid, operation for operation:
/// what each sample's g, k, drive and tap mix are. The solve is the pair's.
class FilterControls
{
public:
    static constexpr std::size_t gridSamples = dsp::LadderFilter::gridSamples;

    FilterControls() noexcept
    {
        tapFade.setCurrentAndTarget(1.0f);
        drive.setCurrentAndTarget(1.0f);
        cutoffLog2.setCurrentAndTarget(std::log2(1000.0f));
    }

    void prepare(const dsp::ProcessSpec& spec) noexcept
    {
        sampleRate = spec.sampleRate;
        for (auto* smoother : {&cutoffLog2, &resonance, &drive, &tapFade})
        {
            smoother->prepare(spec);
            smoother->setRampTime(dsp::LadderFilter::rampSeconds);
        }
        resetControls();
    }

    /// LadderFilter::reset() but the state, which the pair holds.
    void resetControls() noexcept
    {
        cutoffLog2.reset();
        resonance.reset();
        drive.reset();
        tapFade.reset();
        previousTaps = taps;
        gridPosition = 0;
        segmentEndGain = gainAt(cutoffLog2.currentValue());
        segmentStartGain = segmentEndGain;
        segmentEndResonance = resonanceModulation;
        segmentStartResonance = segmentEndResonance;
        restarted = true;
    }

    void setCutoff(float hz) noexcept
    {
        cutoffLog2.setTarget(std::log2(std::max(dsp::LadderFilter::minCutoffHz, std::min(1e6f, hz))));
    }
    void setCutoffModulation(float octaves) noexcept
    {
        modulationOctaves = std::isnan(octaves) ? 0.0f : std::clamp(octaves, -40.0f, 40.0f);
    }
    void setResonance(float k) noexcept
    {
        resonance.setTarget(std::min(64.0f, std::max(0.0f, k)));
    }
    void setResonanceModulation(float k) noexcept
    {
        resonanceModulation = std::isnan(k) ? 0.0f : std::clamp(k, 0.0f, 64.0f);
    }
    void setDrive(float gain) noexcept
    {
        drive.setTarget(std::min(1000.0f, std::max(0.0f, gain)));
    }
    void setResponse(dsp::FilterResponse r) noexcept
    {
        const auto& next = dsp::filterTapMixes[static_cast<std::size_t>(r)];
        if (next == taps)
        {
            return;
        }
        previousTaps = blendedTaps(tapFade.currentValue());
        taps = next;
        tapFade.setCurrentAndTarget(0.0f);
        tapFade.setTarget(1.0f);
    }
    void setWarm(bool on) noexcept
    {
        warm = on;
    }
    void setBypassed(bool on) noexcept
    {
        if (bypassed && !on)
        {
            resetControls();
        }
        bypassed = on;
    }
    [[nodiscard]] bool isBypassed() const noexcept
    {
        return bypassed;
    }
    [[nodiscard]] bool isWarm() const noexcept
    {
        return warm;
    }

    /// Whether the state must be cleared (a reset, or leaving bypass) before
    /// the next solve; clears the flag.
    [[nodiscard]] bool takeRestart() noexcept
    {
        const bool r = restarted;
        restarted = false;
        return r;
    }

    /// The samples to the next grid point (32 at one).
    [[nodiscard]] std::size_t toGridPoint() const noexcept
    {
        return gridSamples - gridPosition;
    }

    /// A run's per-sample controls.
    struct Run
    {
        std::array<float, gridSamples> g{};
        std::array<float, gridSamples> k{};
        std::array<float, gridSamples> gain{};
        std::array<dsp::FilterTapMix, gridSamples> mix{};
    };

    /// The next `length` samples' controls (length <= toGridPoint() after
    /// the grid point is taken): LadderFilter::process()'s segment start and
    /// processRun()'s first loop.
    void fill(Run& run, std::size_t length) noexcept
    {
        if (gridPosition == 0)
        {
            beginSegment();
        }
        const float gainStep = (segmentEndGain - segmentStartGain) * (1.0f / static_cast<float>(gridSamples));
        const float resonanceStep =
            (segmentEndResonance - segmentStartResonance) * (1.0f / static_cast<float>(gridSamples));
        for (std::size_t i = 0; i < length; ++i)
        {
            run.g[i] = segmentStartGain + (gainStep * static_cast<float>(gridPosition + i));
            run.k[i] = std::min(64.0f, resonance.next() + (segmentStartResonance +
                                                           (resonanceStep * static_cast<float>(gridPosition + i))));
            run.gain[i] = drive.next();
            run.mix[i] = blendedTaps(tapFade.next());
        }
        gridPosition = (gridPosition + length) % gridSamples;
    }

    /// LadderFilter::skip(): the grid and the ramps advance, nothing is solved.
    void skip(std::size_t numSamples) noexcept
    {
        if (bypassed)
        {
            return;
        }
        std::size_t done = 0;
        while (done < numSamples)
        {
            if (gridPosition == 0)
            {
                beginSegment();
            }
            const auto length = std::min(numSamples - done, gridSamples - gridPosition);
            resonance.skip(length);
            drive.skip(length);
            tapFade.skip(length);
            gridPosition = (gridPosition + length) % gridSamples;
            done += length;
        }
    }

private:
    [[nodiscard]] float cutoffAt(float log2Hz) const noexcept
    {
        const float hz = std::exp2(std::clamp(log2Hz + modulationOctaves, -40.0f, 40.0f));
        return std::clamp(hz, dsp::LadderFilter::minCutoffHz, dsp::LadderFilter::maxCutoffRatio * sampleRate);
    }
    [[nodiscard]] float gainAt(float log2Hz) const noexcept
    {
        return std::tan(std::numbers::pi_v<float> * cutoffAt(log2Hz) / sampleRate);
    }
    void beginSegment() noexcept
    {
        segmentStartGain = segmentEndGain;
        cutoffLog2.skip(gridSamples);
        segmentEndGain = gainAt(cutoffLog2.currentValue());
        segmentStartResonance = segmentEndResonance;
        segmentEndResonance = resonanceModulation;
    }
    [[nodiscard]] dsp::FilterTapMix blendedTaps(float b) const noexcept
    {
        dsp::FilterTapMix mix{};
        for (std::size_t i = 0; i < mix.size(); ++i)
        {
            mix[i] = previousTaps[i] + (b * (taps[i] - previousTaps[i]));
        }
        return mix;
    }

    float sampleRate = 48000.0f;
    dsp::LinearSmoother cutoffLog2;
    dsp::LinearSmoother resonance;
    dsp::LinearSmoother drive;
    dsp::LinearSmoother tapFade;
    float modulationOctaves = 0.0f;
    dsp::FilterTapMix taps = dsp::filterTapMixes[0];
    dsp::FilterTapMix previousTaps = dsp::filterTapMixes[0];
    bool warm = true;
    bool bypassed = false;
    bool restarted = true;
    std::size_t gridPosition = 0;
    float segmentStartGain = 0.0f;
    float segmentEndGain = 0.0f;
    float resonanceModulation = 0.0f;
    float segmentStartResonance = 0.0f;
    float segmentEndResonance = 0.0f;
};

/// The tap mix and the output flush, LadderFilter's expression:
/// ((((m0 u) + m1 y1) + m2 y2) + m3 y3) + m4 y4, the first product fused
/// into the second (the left operand's product is preferred), then each
/// later product into its sum.
template <typename V>
[[nodiscard]] inline V mixed(const std::array<V, 5>& m, const LaneSolution<V>& s) noexcept
{
    V out = mulAdd(m[0], s.u, m[1] * s.y[0]);
    out = mulAdd(m[2], s.y[1], out);
    out = mulAdd(m[3], s.y[2], out);
    out = mulAdd(m[4], s.y[3], out);
    return select(abs(out) < V::splat(std::numeric_limits<float>::min()), V::splat(0.0f), out);
}

/// The same for one channel, scalar.
[[nodiscard]] inline float mixedScalar(const dsp::FilterTapMix& mix, const dsp::LadderSolution& solution) noexcept
{
    const float out = (mix[0] * solution.u) + (mix[1] * solution.y[0]) + (mix[2] * solution.y[1]) +
                      (mix[3] * solution.y[2]) + (mix[4] * solution.y[3]);
    return dsp::flushDenormal(out);
}

// --- The pair: a voice's two filters ---------------------------------------------

/// Two filters, each with up to two channels, solved together in four lanes
/// (Layout::voice), each in two (stereo), or a channel at a time (scalar).
/// process() takes each filter's block, or nullptr for a filter not
/// processed this time (its controls untouched, as a LadderFilter not
/// called); skip() is LadderFilter::skip(). Allocates nothing after
/// construction. Lane order: A L, A R, B L, B R.
class LadderPair
{
public:
    static constexpr std::size_t gridSamples = FilterControls::gridSamples;

    explicit LadderPair(Settings s) noexcept : settings(s) {}

    void prepare(const dsp::ProcessSpec& spec) noexcept
    {
        channelCount = std::min<std::size_t>(spec.numChannels, 2);
        for (auto& c : controls)
        {
            c.prepare(spec);
        }
        states = {};
    }

    void reset() noexcept
    {
        for (auto& c : controls)
        {
            c.resetControls();
        }
        states = {};
    }

    [[nodiscard]] FilterControls& filter(std::size_t f) noexcept
    {
        return controls[f];
    }

    /// The state of filter f's channel ch.
    [[nodiscard]] const dsp::LadderState& state(std::size_t f, std::size_t ch) const noexcept
    {
        return states[(2 * f) + ch];
    }

    void skip(std::size_t f, std::size_t numSamples) noexcept
    {
        controls[f].skip(numSamples);
    }

    /// What the solves did (the report and the tests).
    struct Counts
    {
        std::uint64_t solves = 0;      ///< lane solves (or scalar solves)
        std::uint64_t lanesFilled = 0; ///< channels solved
        std::uint64_t fellBack = 0;    ///< channels that took the nested solve
    };
    [[nodiscard]] const Counts& counts() const noexcept
    {
        return tally;
    }

    void process(const dsp::AudioBlock* a, const dsp::AudioBlock* b) noexcept
    {
        const std::array<const dsp::AudioBlock*, 2> blocks{a, b};
        std::array<bool, 2> on{};
        std::size_t n = 0;
        for (std::size_t f = 0; f < 2; ++f)
        {
            on[f] = blocks[f] != nullptr && !controls[f].isBypassed();
            if (on[f])
            {
                n = blocks[f]->numSamples();
                if (controls[f].takeRestart())
                {
                    states[2 * f] = {};
                    states[(2 * f) + 1] = {};
                }
            }
        }
        if (!on[0] && !on[1])
        {
            return;
        }
        // The two must agree on the saturator to share lanes.
        const bool together =
            settings.layout == Layout::voice && on[0] && on[1] && controls[0].isWarm() == controls[1].isWarm();
        std::size_t done = 0;
        while (done < n)
        {
            std::size_t length = n - done;
            for (std::size_t f = 0; f < 2; ++f)
            {
                if (on[f])
                {
                    length = std::min(length, controls[f].toGridPoint());
                }
            }
            for (std::size_t f = 0; f < 2; ++f)
            {
                if (on[f])
                {
                    controls[f].fill(runs[f], length);
                }
            }
            if (together)
            {
                solveRun({true, true}, blocks, done, length);
            }
            else
            {
                for (std::size_t f = 0; f < 2; ++f)
                {
                    if (on[f])
                    {
                        std::array<bool, 2> only{};
                        only[f] = true;
                        solveRun(only, blocks, done, length);
                    }
                }
            }
            done += length;
        }
    }

private:
    void solveRun(std::array<bool, 2> which, const std::array<const dsp::AudioBlock*, 2>& blocks, std::size_t offset,
                  std::size_t length) noexcept
    {
        // The lanes: filter f's channel ch is lane 2 f + ch.
        std::array<bool, laneCount> filled{};
        std::array<std::span<float>, laneCount> io{};
        std::size_t count = 0;
        bool warm = true;
        for (std::size_t f = 0; f < 2; ++f)
        {
            if (!which[f])
            {
                continue;
            }
            warm = controls[f].isWarm();
            const auto channels = std::min(blocks[f]->numChannels(), channelCount);
            for (std::size_t ch = 0; ch < channels; ++ch)
            {
                filled[(2 * f) + ch] = true;
                io[(2 * f) + ch] = blocks[f]->channel(ch).subspan(offset, length);
                ++count;
            }
        }
        if (settings.layout == Layout::scalar || count < settings.minLanes)
        {
            if (warm)
            {
                scalarRun<dsp::TanhSaturator>(filled, io, length);
            }
            else
            {
                scalarRun<dsp::CubicSaturator>(filled, io, length);
            }
            return;
        }
        if (settings.backend == Backend::native)
        {
            dispatch<native::Floats>(warm, filled, io, length);
        }
        else
        {
            dispatch<portable::Floats>(warm, filled, io, length);
        }
    }

    template <typename V>
    void dispatch(bool warm, const std::array<bool, laneCount>& filled,
                  const std::array<std::span<float>, laneCount>& io, std::size_t length) noexcept
    {
        if (settings.convergence == Convergence::masked)
        {
            if (warm)
            {
                laneRun<V, dsp::TanhSaturator, Convergence::masked>(filled, io, length);
            }
            else
            {
                laneRun<V, dsp::CubicSaturator, Convergence::masked>(filled, io, length);
            }
        }
        else if (warm)
        {
            laneRun<V, dsp::TanhSaturator, Convergence::unmasked>(filled, io, length);
        }
        else
        {
            laneRun<V, dsp::CubicSaturator, Convergence::unmasked>(filled, io, length);
        }
    }

    template <typename Sat>
    void scalarRun(const std::array<bool, laneCount>& filled, const std::array<std::span<float>, laneCount>& io,
                   std::size_t length) noexcept
    {
        for (std::size_t l = 0; l < laneCount; ++l)
        {
            if (!filled[l])
            {
                continue;
            }
            const auto& r = runs[l / 2];
            auto& st = states[l];
            for (std::size_t i = 0; i < length; ++i)
            {
                const float x = io[l][i] * r.gain[i];
                auto [solution, iterations] = dsp::LadderSolver::solveByNewton<Sat>(st, x, r.g[i], r.k[i]);
                if (iterations == 0)
                {
                    solution = dsp::LadderSolver::solveNested<Sat>(st, x, r.g[i], r.k[i]);
                    ++tally.fellBack;
                }
                io[l][i] = mixedScalar(r.mix[i], solution);
                ++tally.solves;
                ++tally.lanesFilled;
            }
        }
    }

    template <typename V, typename Sat, Convergence C>
    void laneRun(const std::array<bool, laneCount>& filled, const std::array<std::span<float>, laneCount>& io,
                 std::size_t length) noexcept
    {
        // The states in, an empty lane at rest (x = 0, k = 0: it converges at
        // once and costs no iteration).
        std::array<std::array<float, laneCount>, 4> s{};
        std::array<float, laneCount> pu{};
        for (std::size_t l = 0; l < laneCount; ++l)
        {
            const auto& st = filled[l] ? states[l] : rest;
            for (std::size_t i = 0; i < 4; ++i)
            {
                s[i][l] = st.s[i];
            }
            pu[l] = st.previousU;
        }
        LaneState<V> state;
        for (std::size_t i = 0; i < 4; ++i)
        {
            state.s[i] = V::load(s[i].data());
        }
        state.previousU = V::load(pu.data());

        std::array<float, laneCount> x{};
        std::array<float, laneCount> g{};
        std::array<float, laneCount> k{};
        std::array<std::array<float, laneCount>, 5> m{};
        std::array<float, laneCount> y{};
        for (std::size_t i = 0; i < length; ++i)
        {
            for (std::size_t l = 0; l < laneCount; ++l)
            {
                const auto& r = runs[l / 2];
                x[l] = filled[l] ? io[l][i] * r.gain[i] : 0.0f;
                g[l] = r.g[i];
                k[l] = filled[l] ? r.k[i] : 0.0f;
                for (std::size_t t = 0; t < 5; ++t)
                {
                    m[t][l] = r.mix[i][t];
                }
            }
            LaneSolution<V> solution;
            tally.fellBack += static_cast<std::uint64_t>(std::popcount(
                solveLanes<V, Sat, C>(state, V::load(x.data()), V::load(g.data()), V::load(k.data()), solution)));
            const std::array<V, 5> mix{
                V::load(m[0].data()), V::load(m[1].data()), V::load(m[2].data()),
                V::load(m[3].data()), V::load(m[4].data()),
            };
            mixed(mix, solution).store(y.data());
            for (std::size_t l = 0; l < laneCount; ++l)
            {
                if (filled[l])
                {
                    io[l][i] = y[l];
                    ++tally.lanesFilled;
                }
            }
            ++tally.solves;
        }
        // The states out.
        for (std::size_t l = 0; l < laneCount; ++l)
        {
            if (filled[l])
            {
                states[l] = stateOf(state, l);
            }
        }
    }

    Settings settings;
    Counts tally;
    std::size_t channelCount = 2;
    std::array<FilterControls, 2> controls{};
    std::array<FilterControls::Run, 2> runs{};
    std::array<dsp::LadderState, laneCount> states{};
    dsp::LadderState rest{};
};

// --- The first guess, scalar, for the iteration counts ---------------------------

/// Newton from a given start (LadderSolver's iteration, unchanged), updating
/// the state when it converges. Returns the iterations, 0 when it didn't
/// converge (the state untouched).
template <typename Sat>
[[nodiscard]] inline std::uint32_t newtonFrom(dsp::LadderState& state, float x, float g, float k,
                                              std::array<float, 4>& y) noexcept
{
    auto& s = state.s;
    for (std::uint32_t iteration = 0; iteration < dsp::LadderSolver::maxNewtonIterations; ++iteration)
    {
        const float u = x - (k * y[3]);
        const float tu = Sat::value(u);
        const float du = Sat::slope(u, tu);
        std::array<float, 4> p{};
        std::array<float, 4> q{};
        float previousT = tu;
        float previousSlope = du;
        for (std::size_t i = 0; i < 4; ++i)
        {
            const float t = Sat::value(y[i]);
            const float d = Sat::slope(y[i], t);
            const float residual = y[i] - s[i] - (g * (previousT - t));
            const float diagonal = 1.0f / (1.0f + (g * d));
            if (i == 0)
            {
                p[0] = -residual * diagonal;
                q[0] = -(g * k * du) * diagonal;
            }
            else
            {
                p[i] = (-residual + (g * previousSlope * p[i - 1])) * diagonal;
                q[i] = g * previousSlope * q[i - 1] * diagonal;
            }
            previousT = t;
            previousSlope = d;
        }
        const float delta4 = p[3] / (1.0f - q[3]);
        float largest = 0.0f;
        for (std::size_t i = 0; i < 4; ++i)
        {
            const float delta = i == 3 ? delta4 : p[i] + (q[i] * delta4);
            y[i] += delta;
            largest = std::max(largest, std::fabs(delta));
        }
        if (largest < dsp::LadderSolver::newtonTolerance)
        {
            for (std::size_t i = 0; i < 4; ++i)
            {
                s[i] = dsp::flushDenormal((2.0f * y[i]) - s[i]);
            }
            state.previousU = dsp::flushDenormal(x - (k * y[3]));
            return iteration + 1;
        }
    }
    return 0;
}

/// One channel solved from a chosen first guess, counting Newton's
/// iterations (8 where it fell back to the nested solve).
class GuessCounter
{
public:
    explicit GuessCounter(FirstGuess g) noexcept : guess(g) {}

    template <typename Sat>
    std::array<float, 4> solve(float x, float g, float k, std::uint32_t& iterations) noexcept
    {
        std::array<float, 4> y{};
        if (guess == FirstGuess::linearised)
        {
            const auto outcome = dsp::LadderSolver::solveByNewton<Sat>(state, x, g, k);
            iterations = outcome.iterations;
            y = outcome.solution.y;
        }
        else
        {
            for (std::size_t i = 0; i < 4; ++i)
            {
                y[i] = guess == FirstGuess::previous ? previous[i] : (2.0f * previous[i]) - beforePrevious[i];
            }
            iterations = newtonFrom<Sat>(state, x, g, k, y);
        }
        if (iterations == 0)
        {
            y = dsp::LadderSolver::solveNested<Sat>(state, x, g, k).y;
            iterations = dsp::LadderSolver::maxNewtonIterations;
            ++fellBack;
        }
        beforePrevious = previous;
        previous = y;
        return y;
    }

    [[nodiscard]] std::uint64_t fallbacks() const noexcept
    {
        return fellBack;
    }

private:
    std::uint64_t fellBack = 0;
    FirstGuess guess;
    dsp::LadderState state{};
    std::array<float, 4> previous{};
    std::array<float, 4> beforePrevious{};
};

// --- Workloads -------------------------------------------------------------------

/// A stack of `voices` saws at `hz`, detuned evenly over +-`detuneSemitones`,
/// summed and scaled by `level` / sqrt(voices); phases from `seed` (two
/// seeds make a stereo pair). Double-precision phases.
[[nodiscard]] inline std::vector<float> unisonSaws(std::size_t n, double rate, double hz, std::size_t voices,
                                                   double detuneSemitones, float level, std::uint32_t seed)
{
    std::vector<double> phase(voices);
    std::vector<double> increment(voices);
    for (std::size_t v = 0; v < voices; ++v)
    {
        const double spread = voices > 1 ? (static_cast<double>(v) / static_cast<double>(voices - 1)) - 0.5 : 0.0;
        increment[v] = hz * std::exp2(2.0 * spread * detuneSemitones / 12.0) / rate;
        phase[v] = std::fmod((static_cast<double>(seed) * 0.6180339887) + (static_cast<double>(v) * 0.137), 1.0);
    }
    std::vector<float> x(n);
    const double scale = static_cast<double>(level) / std::sqrt(static_cast<double>(voices));
    for (auto& sample : x)
    {
        double sum = 0.0;
        for (std::size_t v = 0; v < voices; ++v)
        {
            sum += phase[v] - 0.5;
            phase[v] += increment[v];
            phase[v] -= std::floor(phase[v]);
        }
        sample = static_cast<float>(sum * scale);
    }
    return x;
}

/// A filter's settings over a workload: a cutoff swept between two values
/// (log-sine at sweepHz; 0 holds the first), the loop gain, the drive.
struct Workload
{
    std::string_view name;
    float cutoffLow = 1000.0f;
    float cutoffHigh = 1000.0f;
    float sweepHz = 0.0f;
    float k = 0.0f;
    float drive = 1.0f;
};

/// The workloads, shaped on the engine's patches (tests/render/
/// bench_patches.cpp) through the Filter Control law (S = 5 + Cutoff knob,
/// 4.5675 Hz x 2^S; k = 0.6 x Resonance knob): the pad's two filters, a
/// sweep of the kind the modulation patch's envelopes and LFOs make, the
/// arp bass, and the filter benchmark's heavy setting.
inline constexpr std::array<Workload, 5> workloads{
    Workload{.name = "pad, filter A: LP24 9.35 kHz, k 1.8", .cutoffLow = 9354.0f, .cutoffHigh = 9354.0f, .k = 1.8f},
    Workload{.name = "pad, filter B: LP24 13.2 kHz, k 1.2", .cutoffLow = 13228.0f, .cutoffHigh = 13228.0f, .k = 1.2f},
    Workload{
        .name = "swept 200 Hz to 8 kHz at 4 Hz, k 3",
        .cutoffLow = 200.0f,
        .cutoffHigh = 8000.0f,
        .sweepHz = 4.0f,
        .k = 3.0f,
    },
    Workload{
        .name = "arp bass: 300 Hz to 3 kHz at 8 Hz, k 2.4, drive 2",
        .cutoffLow = 300.0f,
        .cutoffHigh = 3000.0f,
        .sweepHz = 8.0f,
        .k = 2.4f,
        .drive = 2.0f,
    },
    Workload{
        .name = "heavy: 1 kHz, k 6, drive 16",
        .cutoffLow = 1000.0f,
        .cutoffHigh = 1000.0f,
        .k = 6.0f,
        .drive = 16.0f,
    },
};

/// The workload's cutoff at time t.
[[nodiscard]] inline float cutoffAt(const Workload& w, double t) noexcept
{
    if (w.sweepHz <= 0.0f)
    {
        return w.cutoffLow;
    }
    const double position = 0.5 + (0.5 * std::sin(2.0 * std::numbers::pi * static_cast<double>(w.sweepHz) * t));
    return static_cast<float>(static_cast<double>(w.cutoffLow) *
                              std::pow(static_cast<double>(w.cutoffHigh / w.cutoffLow), position));
}

} // namespace anoesis::test::ladder_lanes
