// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The lane layer (simd.hpp, docs/performance/filter-simd.md): each
// operation of each backend is the scalar operation on every lane, to the
// bit, specials included; mulAdd() and negMulAdd() fuse exactly when this
// build fuses the same scalar expression; the masks, selects and lane
// access do what they say.

#include <anoesis/dsp/core/simd.hpp>

#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <vector>

namespace
{

namespace simd = anoesis::dsp::simd;

using Quad = std::array<float, simd::laneCount>;

[[nodiscard]] bool sameBits(float a, float b) noexcept
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

[[nodiscard]] bool sameQuad(const Quad& a, const Quad& b) noexcept
{
    for (std::size_t l = 0; l < a.size(); ++l)
    {
        if (!sameBits(a[l], b[l]))
        {
            return false;
        }
    }
    return true;
}

template <typename V>
[[nodiscard]] Quad stored(V v)
{
    Quad q{};
    v.store(q.data());
    return q;
}

constexpr float inf = std::numeric_limits<float>::infinity();
constexpr float qnan = std::numeric_limits<float>::quiet_NaN();

/// Quads of operands: specials first, then random values over many
/// magnitudes, whose products and sums round (so a fused and an unfused
/// a * b + c differ on many of them).
std::vector<Quad> operands(std::uint32_t seed, std::size_t count)
{
    std::vector<Quad> q{
        {0.0f, -0.0f, 1.0f, -1.0f},
        {inf, -inf, qnan, -qnan},
        {std::numeric_limits<float>::min(), -std::numeric_limits<float>::denorm_min(), 1e-30f, -3e38f},
    };
    std::mt19937 rng{seed};
    std::uniform_real_distribution<float> mantissa{-1.0f, 1.0f};
    std::uniform_int_distribution<int> exponent{-20, 20};
    while (q.size() < count)
    {
        Quad v{};
        for (auto& x : v)
        {
            x = std::ldexp(mantissa(rng), exponent(rng));
        }
        q.push_back(v);
    }
    return q;
}

} // namespace

TEMPLATE_TEST_CASE("SIMD lanes: arithmetic is the scalar operation in every lane, to the bit", "[dsp][simd]",
                   simd::Floats, simd::portable::Floats)
{
    using V = TestType;
    const auto a = operands(1, 3000);
    const auto b = operands(2, 3000);
    const auto c = operands(3, 3000);
    std::size_t mismatches = 0;
    for (std::size_t n = 0; n < a.size(); ++n)
    {
        const V va = V::load(a[n].data());
        const V vb = V::load(b[n].data());
        const V vc = V::load(c[n].data());
        const auto sum = stored(va + vb);
        const auto difference = stored(va - vb);
        const auto product = stored(va * vb);
        const auto quotient = stored(va / vb);
        const auto negated = stored(-va);
        const auto magnitude = stored(abs(va));
        const auto withSign = stored(copySign(va, vb));
        const auto fused = stored(mulAdd(va, vb, vc));
        const auto fusedNegative = stored(negMulAdd(va, vb, vc));
        for (std::size_t l = 0; l < simd::laneCount; ++l)
        {
            const float x = a[n][l];
            const float y = b[n][l];
            const float z = c[n][l];
            // NaN payloads aside: a NaN lane must be NaN.
            const auto same = [](float got, float expected)
            {
                return std::isnan(expected) ? std::isnan(got) : sameBits(got, expected);
            };
            bool ok = same(sum[l], x + y) && same(difference[l], x - y) && same(product[l], x * y) &&
                      same(quotient[l], x / y) && sameBits(negated[l], -x) && sameBits(magnitude[l], std::fabs(x)) &&
                      sameBits(withSign[l], std::copysign(x, y));
            // The scalar expressions as the scalar code writes them: this
            // build fuses them or not, and mulAdd() must do the same.
            ok = ok && same(fused[l], (x * y) + z) && same(fusedNegative[l], z - (x * y));
            mismatches += ok ? 0 : 1;
        }
    }
    CHECK(mismatches == 0);
}

TEMPLATE_TEST_CASE("SIMD lanes: comparisons, masks and selects", "[dsp][simd]", simd::Floats, simd::portable::Floats)
{
    using V = TestType;
    using M = simd::MaskOf<V>;
    const Quad a{1.0f, 2.0f, qnan, -0.0f};
    const Quad b{2.0f, 2.0f, 1.0f, 0.0f};
    const V va = V::load(a.data());
    const V vb = V::load(b.data());
    CHECK(bits(va < vb) == 0b0001U);  // NaN compares false; -0 == 0
    CHECK(bits(va <= vb) == 0b1011U); // 1 <= 2, 2 <= 2, -0 <= 0
    CHECK(bits(M::all()) == 0b1111U);
    CHECK(bits(M::none()) == 0U);
    CHECK_FALSE(any(M::none()));
    CHECK(any(va < vb));
    const M lt = va < vb;
    const M le = va <= vb;
    CHECK(bits(lt & le) == 0b0001U);
    CHECK(bits(lt | le) == 0b1011U);
    CHECK(bits(andNot(le, lt)) == 0b1010U);
    const auto chosen = stored(select(le, va, vb));
    CHECK(sameBits(chosen[0], 1.0f));
    CHECK(sameBits(chosen[1], 2.0f));
    CHECK(sameBits(chosen[2], 1.0f)); // not selected: b
    CHECK(sameBits(chosen[3], -0.0f));
}

TEMPLATE_TEST_CASE("SIMD lanes: truncation and the power of two are fastTanh's integer steps", "[dsp][simd]",
                   simd::Floats, simd::portable::Floats)
{
    using V = TestType;
    std::size_t mismatches = 0;
    // fastTanh's y is in [0, 2 log2(e) 8.6] = [0, 24.82].
    for (int step = 0; step < 674; ++step)
    {
        const float y = 0.0371f * static_cast<float>(step);
        const Quad in{y, std::nextafter(y, 0.0f), std::floor(y), y + 0.5f};
        V truncated{};
        V power{};
        truncatedAndPower(V::load(in.data()), truncated, power);
        const auto t = stored(truncated);
        const auto p = stored(power);
        for (std::size_t l = 0; l < simd::laneCount; ++l)
        {
            const auto n = static_cast<std::int32_t>(in[l]);
            mismatches += sameBits(t[l], static_cast<float>(n)) && sameBits(p[l], std::ldexp(1.0f, n)) ? 0 : 1;
        }
    }
    CHECK(mismatches == 0);
}

TEMPLATE_TEST_CASE("SIMD lanes: splat, load, store and lane access", "[dsp][simd]", simd::Floats,
                   simd::portable::Floats)
{
    using V = TestType;
    // Unaligned: one float into an array.
    const std::array<float, 6> raw{9.0f, 1.0f, 2.0f, 3.0f, 4.0f, 9.0f};
    const V v = V::load(&raw[1]);
    CHECK(sameQuad(stored(v), Quad{1.0f, 2.0f, 3.0f, 4.0f}));
    CHECK(sameQuad(stored(V::splat(0.25f)), Quad{0.25f, 0.25f, 0.25f, 0.25f}));
    CHECK(sameQuad(stored(V{}), Quad{}));
    for (std::size_t l = 0; l < simd::laneCount; ++l)
    {
        CHECK(sameBits(simd::lane(v, l), raw[l + 1]));
        auto changed = stored(simd::withLane(v, l, -7.0f));
        CHECK(sameBits(changed[l], -7.0f));
        changed[l] = raw[l + 1];
        CHECK(sameQuad(changed, stored(v)));
    }
}

TEST_CASE("SIMD lanes: AArch64 and x86-64 have a native backend", "[dsp][simd]")
{
#if defined(__aarch64__) || defined(_M_ARM64) || defined(__SSE2__) || defined(_M_X64)
    CHECK(simd::hasNative);
#else
    CHECK_FALSE(simd::hasNative);
#endif
#if (defined(__aarch64__) || defined(_M_ARM64)) && defined(__clang__)
    CHECK(simd::native::fused); // Clang contracts a * b + c
#else
    CHECK_FALSE(simd::native::fused);
#endif
}
