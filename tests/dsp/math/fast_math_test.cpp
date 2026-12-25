// Accuracy and behaviour of the fast exp2 and tanh approximations. The
// measured errors are captured, so `anoesis_dsp_tests "[approximation]" -s`
// prints them. Doc: docs/dsp/fast-math.md

#include <anoesis/dsp/math/fast_math.hpp>

#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <random>
#include <utility>
#include <vector>

using anoesis::dsp::fastExp2;
using anoesis::dsp::fastTanh;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinULP;

namespace
{

constexpr float qnan = std::numeric_limits<float>::quiet_NaN();
constexpr float inf = std::numeric_limits<float>::infinity();

} // namespace

TEST_CASE("fastExp2: exact at integers", "[dsp][math][approximation]")
{
    for (int n = -126; n <= 127; ++n)
    {
        CAPTURE(n);
        CHECK_THAT(fastExp2(static_cast<float>(n)), WithinULP(std::ldexp(1.0f, n), 0));
    }
}

TEST_CASE("fastExp2: relative error against exp2 over the full domain", "[dsp][math][approximation]")
{
    // Bound: the minimax polynomial's own error is at most 2.8e-7 relative
    // (tools/design/exp2_polynomial.py). Evaluating it in float adds a few
    // roundings of values below 2 (2^-24 = 6e-8 relative each), and whether
    // the compiler fuses them into FMAs changes the last bit. 5e-7 allows
    // about four such roundings on top of the design error.
    double maxRelError = 0.0;
    for (int i = -126 * 1024; i < 127 * 1024; ++i)
    {
        const auto x = (static_cast<float>(i) / 1024.0f) + 0.000377f; // off the integer grid
        const auto expected = std::exp2(static_cast<double>(x));
        const auto relError = std::abs(static_cast<double>(fastExp2(x)) - expected) / expected;
        maxRelError = std::max(maxRelError, relError);
    }
    CAPTURE(maxRelError);
    CHECK(maxRelError < 5e-7);
}

TEST_CASE("fastExp2: monotonic and continuous across integer boundaries", "[dsp][math][approximation]")
{
    // Monotonic on a dense grid in [-4, 4]: each step is ~1 float ulp of x.
    float previous = fastExp2(-4.0f);
    bool monotonic = true;
    for (int i = (-4 * 65536) + 1; i < 4 * 65536; ++i)
    {
        const auto y = fastExp2(static_cast<float>(i) / 65536.0f);
        monotonic = monotonic && y >= previous;
        previous = y;
    }
    CHECK(monotonic);

    // Just below an integer, the value approaches 2^n from below.
    for (int n = -10; n <= 10; ++n)
    {
        const auto at = static_cast<float>(n);
        const auto below = std::nextafter(at, -inf);
        CAPTURE(n);
        CHECK(fastExp2(below) <= fastExp2(at));
    }
}

TEST_CASE("fastExp2: clamps outside [-126, 127] and never returns inf, NaN, or denormals", "[dsp][math][approximation]")
{
    CHECK_THAT(fastExp2(-200.0f), WithinULP(std::ldexp(1.0f, -126), 0));
    CHECK_THAT(fastExp2(200.0f), WithinULP(std::ldexp(1.0f, 127), 0));
    CHECK_THAT(fastExp2(-inf), WithinULP(std::ldexp(1.0f, -126), 0));
    CHECK_THAT(fastExp2(inf), WithinULP(std::ldexp(1.0f, 127), 0));
    CHECK(std::isnormal(fastExp2(qnan))); // defined and finite: NaN maps to the lower clamp
}

TEST_CASE("fastTanh: error against tanh", "[dsp][math][approximation]")
{
    // Absolute error bound 2e-7, derived: t = m / (m + 2) with m = e^2|x| - 1
    // carrying the polynomial's relative error r = 5.6e-7. Then
    // dt = 2 * dm / (m + 2)^2 = r * 2m / (m + 2)^2, and 2m / (m + 2)^2 peaks
    // at 1/4 (m = 2), so the design contributes at most 1.4e-7. Final rounding
    // adds half an ulp of a value below 1 (3e-8): 1.7e-7, rounded up to 2e-7.
    // Above |x| = 8.6 the result is exactly 1, within 7e-8 of tanh.
    // Relative error bound 1e-6 holds everywhere, including near zero, where
    // a naive 1 - 2/(e^2x + 1) would lose all precision: there the result is
    // q(f) / (q(f) + 2) and q has a 5.6e-7 relative error by design.
    double maxAbsError = 0.0;
    double maxRelError = 0.0;
    for (int i = -12 * 8192; i <= 12 * 8192; ++i)
    {
        const auto x = (static_cast<float>(i) / 8192.0f) + 0.0000311f;
        const auto expected = std::tanh(static_cast<double>(x));
        const auto error = std::abs(static_cast<double>(fastTanh(x)) - expected);
        maxAbsError = std::max(maxAbsError, error);
        maxRelError = std::max(maxRelError, error / std::abs(expected));
    }
    for (int i = 0; i < 700; ++i) // tiny inputs, 1e-30 to 0.09: relative accuracy must hold
    {
        const auto x = 1e-30f * std::pow(1.1f, static_cast<float>(i));
        const auto expected = std::tanh(static_cast<double>(x));
        maxRelError = std::max(maxRelError, std::abs(static_cast<double>(fastTanh(x)) - expected) / expected);
    }
    CAPTURE(maxAbsError, maxRelError);
    CHECK(maxAbsError < 2e-7);
    CHECK(maxRelError < 1e-6);
}

TEST_CASE("fastTanh: odd, bounded, monotonic", "[dsp][math][approximation]")
{
    CHECK_THAT(fastTanh(0.0f), WithinULP(0.0f, 0));
    CHECK(std::signbit(fastTanh(-0.0f)));

    bool odd = true;
    bool bounded = true;
    bool monotonic = true;
    float previous = fastTanh(-12.0f);
    for (int i = -12 * 4096; i <= 12 * 4096; ++i)
    {
        const auto x = static_cast<float>(i) / 4096.0f;
        const auto y = fastTanh(x);
        odd = odd && std::bit_cast<std::uint32_t>(fastTanh(-x)) == std::bit_cast<std::uint32_t>(-y);
        bounded = bounded && std::abs(y) <= 1.0f;
        monotonic = monotonic && y >= previous;
        previous = y;
    }
    CHECK(odd);
    CHECK(bounded);
    CHECK(monotonic);
}

TEST_CASE("fastTanh: saturates to +-1 for large, infinite, and NaN inputs", "[dsp][math][approximation]")
{
    CHECK_THAT(fastTanh(50.0f), WithinULP(1.0f, 0));
    CHECK_THAT(fastTanh(-50.0f), WithinULP(-1.0f, 0));
    CHECK_THAT(fastTanh(inf), WithinULP(1.0f, 0));
    CHECK_THAT(fastTanh(-inf), WithinULP(-1.0f, 0));
    CHECK(std::abs(fastTanh(qnan)) <= 1.0f); // defined and bounded; never propagates NaN
}

TEMPLATE_TEST_CASE("fastTanh over lanes: every lane is fastTanh(float) to the bit", "[dsp][math][approximation][simd]",
                   anoesis::dsp::simd::Floats, anoesis::dsp::simd::portable::Floats)
{
    using V = TestType;
    using Quad = std::array<float, anoesis::dsp::simd::laneCount>;
    // The specials, the saturation point and its neighbours, the small-x
    // branch's edge, then random values over many magnitudes.
    std::vector<Quad> cases{
        {0.0f, -0.0f, inf, -inf},
        {qnan, -qnan, 8.6f, -8.6f},
        {std::nextafter(8.6f, 0.0f), std::nextafter(8.6f, 9.0f), 1e-30f, -std::numeric_limits<float>::denorm_min()},
        {0.5f / std::numbers::log2e_v<float>, 1.0f, -1.0f, 12.0f},
    };
    std::mt19937 rng{5}; // NOLINT(bugprone-random-generator-seed): a fixed seed makes the test repeatable
    std::uniform_real_distribution<float> wide{-12.0f, 12.0f};
    while (cases.size() < 50000)
    {
        cases.push_back({wide(rng), wide(rng) * 0.01f, wide(rng) * 1e-5f, wide(rng)});
    }
    std::size_t mismatches = 0;
    for (const auto& x : cases)
    {
        Quad got{};
        fastTanh(V::load(x.data())).store(got.data());
        for (std::size_t l = 0; l < x.size(); ++l)
        {
            const float expected = fastTanh(x[l]);
            mismatches += std::bit_cast<std::uint32_t>(got[l]) == std::bit_cast<std::uint32_t>(expected) ? 0 : 1;
        }
    }
    CHECK(mismatches == 0);
}

TEST_CASE("fastSinCos: error against sin and cos over the cycle", "[dsp][math][approximation]")
{
    // A 64-bit phase, 2^64 a cycle (the chorus's LFO). Both values from one
    // reduction to an eighth of a cycle; float throughout.
    std::uint64_t state = 0x9E3779B97F4A7C15ULL;
    double worst = 0.0;
    for (int i = 0; i < 1000000; ++i)
    {
        state = (state * 6364136223846793005ULL) + 1442695040888963407ULL;
        const double turns = static_cast<double>(state) * 0x1p-64;
        const auto sc = anoesis::dsp::fastSinCos(state);
        worst = std::max(worst, std::fabs(static_cast<double>(sc.sine) - std::sin(2.0 * std::numbers::pi * turns)));
        worst = std::max(worst, std::fabs(static_cast<double>(sc.cosine) - std::cos(2.0 * std::numbers::pi * turns)));
    }
    CHECK(worst < 1.2e-7); // measured 9.6e-8 over 10^7 phases; float-rounded sin is 3.0e-8
}

TEST_CASE("fastSinCos: exact at the quarter cycles, and on the unit circle", "[dsp][math][approximation]")
{
    using anoesis::dsp::fastSinCos;
    constexpr std::uint64_t quarter = std::uint64_t{1} << 62U;
    const std::array<std::pair<float, float>, 4> exact{{{0.0f, 1.0f}, {1.0f, 0.0f}, {0.0f, -1.0f}, {-1.0f, 0.0f}}};
    for (std::uint64_t q = 0; q < 4; ++q)
    {
        const auto sc = fastSinCos(q * quarter);
        // Exact: |a - b| <= 0 (a zero may come out as -0).
        CHECK_THAT(sc.sine, WithinAbs(exact.at(q).first, 0.0));
        CHECK_THAT(sc.cosine, WithinAbs(exact.at(q).second, 0.0));
    }
    for (std::uint64_t k = 0; k < 4096; ++k)
    {
        const auto sc = fastSinCos(k * 0x000FEDCBA9876543ULL);
        const double r = (static_cast<double>(sc.sine) * sc.sine) + (static_cast<double>(sc.cosine) * sc.cosine);
        REQUIRE(std::fabs(r - 1.0) < 6e-7);
        REQUIRE(std::fabs(sc.sine) <= 1.0f);
        REQUIRE(std::fabs(sc.cosine) <= 1.0f);
    }
}
