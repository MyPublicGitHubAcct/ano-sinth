// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Tests of the library's fractional delay line (M1.7 task 3, stage 2;
// docs/dsp/chorus.md#as-built): the interpolators to their definitions and
// the interface, the line's delays, its flush, its silence and its size,
// and no allocation after prepare(). From M1.7 task 5 (the reverb, stage 2;
// docs/dsp/reverb.md#as-built): tap(), a whole-sample read to the bit, and
// a flush threshold that can be set below or above FLT_MIN.

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/effects/delay_line.hpp>
#include <anoesis/dsp/math/random.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <vector>

namespace fx = anoesis::dsp::effects;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinULP;

TEST_CASE("Delay line: the interpolators are their definitions", "[delay-line]")
{
    STATIC_REQUIRE(fx::DelayInterpolator<fx::LinearInterpolator>);
    STATIC_REQUIRE(fx::DelayInterpolator<fx::HermiteInterpolator>);
    STATIC_REQUIRE(fx::LinearInterpolator::tapsBefore == 0);
    STATIC_REQUIRE(fx::LinearInterpolator::tapsAfter == 1);
    STATIC_REQUIRE(fx::HermiteInterpolator::tapsBefore == 1);
    STATIC_REQUIRE(fx::HermiteInterpolator::tapsAfter == 2);

    anoesis::dsp::Random random{9};
    for (int i = 0; i < 1000; ++i)
    {
        const float f = random.nextUnipolar();
        const std::array<float, 2> two{random.nextBipolar(), random.nextBipolar()};
        CHECK_THAT(fx::LinearInterpolator::interpolate(two, f), WithinULP(two[0] + (f * (two[1] - two[0])), 0));

        const std::array<float, 4> four{
            random.nextBipolar(),
            random.nextBipolar(),
            random.nextBipolar(),
            random.nextBipolar(),
        };
        const float c1 = 0.5f * (four[2] - four[0]);
        const float c2 = four[0] - (2.5f * four[1]) + (2.0f * four[2]) - (0.5f * four[3]);
        const float c3 = (0.5f * (four[3] - four[0])) + (1.5f * (four[1] - four[2]));
        CHECK_THAT(fx::HermiteInterpolator::interpolate(four, f),
                   WithinULP((((((c3 * f) + c2) * f) + c1) * f) + four[1], 0));
    }

    SECTION("Hermite passes through its middle taps and is exact on a straight line")
    {
        const std::array<float, 4> line{-1.0f, 0.5f, 2.0f, 3.5f};
        CHECK_THAT(fx::HermiteInterpolator::interpolate(line, 0.0f), WithinULP(0.5f, 0));
        CHECK_THAT(fx::HermiteInterpolator::interpolate(line, 1.0f), WithinAbs(2.0, 1e-6));
        CHECK_THAT(fx::HermiteInterpolator::interpolate(line, 0.25f), WithinAbs(0.875, 1e-6));
    }
    SECTION("At half a sample, a sine's gain is the interpolator's response (chorus.md, table 1)")
    {
        // Linear: cos(w / 2). Hermite: (9 cos(w / 2) - cos(3w / 2)) / 8.
        for (const double w : {0.3, 1.0, 2.0})
        {
            const auto at = [w](int k)
            {
                return static_cast<float>(std::cos(w * (static_cast<double>(k) - 0.5)));
            };
            const std::array<float, 2> two{at(0), at(1)};
            const std::array<float, 4> four{at(-1), at(0), at(1), at(2)};
            CHECK_THAT(fx::LinearInterpolator::interpolate(two, 0.5f), WithinAbs(std::cos(w / 2.0), 1e-6));
            CHECK_THAT(fx::HermiteInterpolator::interpolate(four, 0.5f),
                       WithinAbs(((9.0 * std::cos(w / 2.0)) - std::cos(1.5 * w)) / 8.0, 1e-6));
        }
    }
}

TEST_CASE("Delay line: a read is the input that many samples ago", "[delay-line]")
{
    fx::DelayLine line;
    line.prepare(100);
    CHECK(line.maxDelaySamples() == 100);
    std::vector<float> written;
    for (int i = 0; i < 300; ++i)
    {
        const float x = 0.01f * static_cast<float>(i);
        line.write(x);
        written.push_back(x);
        if (i < 120)
        {
            continue;
        }
        // A whole delay of n reads the sample written n writes ago (1 is the
        // last one), through either interpolator.
        for (const std::size_t n : {std::size_t{2}, std::size_t{17}, std::size_t{100}})
        {
            const float expected = written[written.size() - n];
            REQUIRE_THAT(line.read<fx::LinearInterpolator>(static_cast<float>(n)), WithinAbs(expected, 1e-6));
            REQUIRE_THAT(line.read<fx::HermiteInterpolator>(static_cast<float>(n)), WithinAbs(expected, 1e-6));
        }
        // On a ramp, a fractional delay reads between, for both.
        const float between = written[written.size() - 10] - (0.01f * 0.25f);
        REQUIRE_THAT(line.read<fx::LinearInterpolator>(10.25f), WithinAbs(between, 1e-6));
        REQUIRE_THAT(line.read<fx::HermiteInterpolator>(10.25f), WithinAbs(between, 1e-6));
    }
}

TEST_CASE("Delay line: writes are flushed, silence is counted, reset clears", "[delay-line]")
{
    fx::DelayLine line;
    line.prepare(64);
    CHECK(line.isSilent());

    line.write(1e-39f); // subnormal: flushed to 0
    line.write(0.0f);
    CHECK_THAT(line.read<fx::LinearInterpolator>(2.0f), WithinULP(0.0f, 0));
    CHECK(line.isSilent());

    line.write(0.5f);
    CHECK_FALSE(line.isSilent());
    // Silent once no read can reach the last non-zero write: the line's
    // longest delay and the interpolators' taps.
    for (std::size_t i = 0; i < 64 + fx::DelayLine::guardSamples; ++i)
    {
        line.write(0.0f);
        CHECK_FALSE(line.isSilent());
    }
    line.write(0.0f);
    CHECK(line.isSilent());

    line.write(0.25f);
    line.write(0.75f);
    line.reset();
    CHECK(line.isSilent());
    CHECK_THAT(line.read<fx::HermiteInterpolator>(3.5f), WithinULP(0.0f, 0));
}

TEST_CASE("Delay line: sized once, nothing allocated after prepare()", "[delay-line]")
{
    fx::DelayLine line;
    line.prepare(4824);
    CHECK(line.capacity() == 8192); // a power of two past the delay and its guard
    std::size_t count = 0;
    {
        const anoesis::test::AllocationCounter counter;
        for (int i = 0; i < 20000; ++i)
        {
            line.write(std::sin(0.01f * static_cast<float>(i)));
            static_cast<void>(line.read<fx::HermiteInterpolator>(3000.3f));
        }
        line.reset();
        count = counter.count();
    }
    CHECK(count == 0);
}

TEST_CASE("Delay line: tap() is the sample that many writes ago, to the bit", "[delay-line]")
{
    // A whole-sample read through an interpolator is only near the sample:
    // Hermite at fraction 1 sums its four terms (the reverb's finding).
    fx::DelayLine line;
    line.prepare(1000);
    anoesis::dsp::Random random{21};
    std::vector<float> written;
    std::size_t inexact = 0;
    for (int i = 0; i < 3000; ++i)
    {
        const float x = random.nextBipolar();
        line.write(x);
        written.push_back(x);
        if (i < 1000)
        {
            continue;
        }
        for (const std::size_t n : {std::size_t{1}, std::size_t{2}, std::size_t{557}, std::size_t{1000}})
        {
            REQUIRE_THAT(line.tap(n), WithinULP(written[written.size() - n], 0));
            if (n >= 2)
            {
                const float h = line.read<fx::HermiteInterpolator>(static_cast<float>(n));
                inexact += h < written[written.size() - n] || h > written[written.size() - n] ? 1U : 0U;
            }
        }
    }
    CHECK(inexact > 0);
}

TEST_CASE("Delay line: the flush threshold", "[delay-line]")
{
    SECTION("By default FLT_MIN, as before: a subnormal is 0, the smallest normal kept")
    {
        fx::DelayLine line;
        line.prepare(16);
        CHECK_THAT(line.flushThreshold(), WithinULP(std::numeric_limits<float>::min(), 0));
        line.write(std::numeric_limits<float>::min());
        line.write(1e-39f);
        CHECK_THAT(line.tap(2), WithinULP(std::numeric_limits<float>::min(), 0));
        CHECK_THAT(line.tap(1), WithinULP(0.0f, 0));
    }
    SECTION("Raised to 2^-30 (the reverb's): anything smaller in magnitude is 0, and counts as silence")
    {
        fx::DelayLine line;
        line.prepare(16);
        line.setFlushThreshold(0x1p-30f);
        line.write(0x1p-31f);
        line.write(-0x1p-31f);
        line.write(0x1p-30f);
        CHECK_THAT(line.tap(3), WithinULP(0.0f, 0));
        CHECK_THAT(line.tap(2), WithinULP(0.0f, 0));
        CHECK_THAT(line.tap(1), WithinULP(0x1p-30f, 0));
        for (std::size_t i = 0; i < 16 + fx::DelayLine::guardSamples + 1; ++i)
        {
            line.write(1e-12f);
        }
        CHECK(line.isSilent());
    }
    SECTION("0: nothing is flushed, subnormals included")
    {
        fx::DelayLine line;
        line.prepare(16);
        line.setFlushThreshold(0.0f);
        line.write(1e-39f);
        CHECK_THAT(line.tap(1), WithinULP(1e-39f, 0));
        CHECK_FALSE(line.isSilent());
    }
    SECTION("reset() keeps the threshold")
    {
        fx::DelayLine line;
        line.setFlushThreshold(0x1p-30f);
        line.prepare(16);
        line.reset();
        CHECK_THAT(line.flushThreshold(), WithinULP(0x1p-30f, 0));
    }
}
