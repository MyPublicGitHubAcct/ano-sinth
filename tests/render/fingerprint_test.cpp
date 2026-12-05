// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The fingerprint (M1.8 task 6, stage 1): band levels that move with the
// signal's level and spectrum, a floor, and a text form that round-trips.

#include "fingerprint.hpp"

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <numbers>

using anoesis::test::Buffer;
using anoesis::test::render::Fingerprint;
using anoesis::test::render::fingerprintOf;
using anoesis::test::render::fromText;
using anoesis::test::render::largestDeviation;
using anoesis::test::render::maxDeviationDb;
using anoesis::test::render::toText;
using Catch::Matchers::WithinAbs;

namespace
{

constexpr double rate = 48000.0;

Buffer sine(double hz, double amplitude, std::size_t length)
{
    Buffer b{2, length};
    for (std::size_t c = 0; c < 2; ++c)
    {
        for (std::size_t i = 0; i < length; ++i)
        {
            b.channel(c)[i] =
                static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(i) / rate));
        }
    }
    return b;
}

double level(const Fingerprint& f, std::size_t window, std::size_t channel, std::size_t band)
{
    return f.levels[(((window * f.channels) + channel) * Fingerprint::bands) + band];
}

} // namespace

TEST_CASE("Fingerprint: a full-scale sine is 0 dB in its band and far below elsewhere", "[render][fingerprint]")
{
    // 937.5 Hz is an integer number of cycles in a window; band 3 is 600-1200 Hz.
    const auto f = fingerprintOf(sine(937.5, 1.0, std::size_t{4} * Fingerprint::window), rate);
    REQUIRE(f.windows == 4);
    REQUIRE(f.channels == 2);
    for (std::size_t w = 0; w < f.windows; ++w)
    {
        CHECK_THAT(level(f, w, 0, 3), WithinAbs(0.0, 0.01));
        for (const std::size_t b : {std::size_t{0}, std::size_t{1}, std::size_t{6}, std::size_t{7}})
        {
            CHECK(level(f, w, 1, b) < -60.0);
        }
    }
}

TEST_CASE("Fingerprint: a gain moves every level by the gain, and silence sits at the floor", "[render][fingerprint]")
{
    const auto loud = fingerprintOf(sine(3000.0, 0.5, std::size_t{3} * Fingerprint::window), rate);
    const auto quiet = fingerprintOf(sine(3000.0, 0.05, std::size_t{3} * Fingerprint::window), rate);
    REQUIRE(loud.levels.size() == std::size_t{3} * 2 * Fingerprint::bands);
    REQUIRE(quiet.levels.size() == loud.levels.size());
    std::size_t checked = 0;
    for (std::size_t i = 0; i < loud.levels.size(); ++i)
    {
        if (loud.levels[i] > Fingerprint::floorDb + 25.0)
        {
            CHECK_THAT(loud.levels[i] - quiet.levels[i], WithinAbs(20.0, 1e-6));
            ++checked;
        }
    }
    CHECK(checked >= 6); // the tone's band at least, in each window and channel
    const auto silent = fingerprintOf(Buffer{2, std::size_t{2} * Fingerprint::window}, rate);
    REQUIRE(silent.levels.size() == std::size_t{2} * 2 * Fingerprint::bands);
    for (const double l : silent.levels)
    {
        CHECK_THAT(l, WithinAbs(Fingerprint::floorDb, 0.0));
    }
}

TEST_CASE("Fingerprint: a partial last window counts", "[render][fingerprint]")
{
    CHECK(fingerprintOf(Buffer{2, (std::size_t{2} * Fingerprint::window) + 1}, rate).windows == 3);
}

TEST_CASE("Fingerprint: the text form round-trips to its decimals", "[render][fingerprint]")
{
    const auto f = fingerprintOf(sine(440.0, 0.3, std::size_t{5} * Fingerprint::window), rate);
    const auto parsed = fromText(toText(f, 3));
    REQUIRE(parsed.has_value());
    const auto back = parsed.value_or(Fingerprint{});
    CHECK(back.windows == f.windows);
    CHECK(back.channels == f.channels);
    CHECK(maxDeviationDb(back, f) <= 0.0005 + 1e-9);
    CHECK_FALSE(fromText("not a fingerprint").has_value());
}

TEST_CASE("Fingerprint: different shapes never compare", "[render][fingerprint]")
{
    const auto a = fingerprintOf(Buffer{2, std::size_t{2} * Fingerprint::window}, rate);
    const auto b = fingerprintOf(Buffer{2, std::size_t{3} * Fingerprint::window}, rate);
    const double d = maxDeviationDb(a, b);
    CHECK(std::isinf(d));
    CHECK(d > 0.0);
}

TEST_CASE("Fingerprint: the largest deviation says its window, channel and band", "[render][fingerprint]")
{
    const auto a = sine(937.5, 0.5, std::size_t{4} * Fingerprint::window);
    auto b = a;
    for (std::size_t i = Fingerprint::window; i < std::size_t{2} * Fingerprint::window; ++i)
    {
        b.channel(1)[i] *= 2.0f;
    }
    const auto fa = fingerprintOf(a, rate);
    const auto fb = fingerprintOf(b, rate);
    const auto d = largestDeviation(fb, fa);
    CHECK_THAT(d.db, WithinAbs(6.0206, 0.001));
    CHECK(d.window == 1);
    CHECK(d.channel == 1);
    CHECK(d.band == 3);
    CHECK_THAT(maxDeviationDb(fb, fa), WithinAbs(d.db, 1e-12));
    CHECK(Fingerprint::upperEdgesHz[d.band - 1] < 937.5);
    CHECK(937.5 < Fingerprint::upperEdgesHz[d.band]);

    // And on the other channel, later, louder: every index is read from the place.
    auto c = a;
    for (std::size_t i = std::size_t{3} * Fingerprint::window; i < std::size_t{4} * Fingerprint::window; ++i)
    {
        c.channel(0)[i] *= 4.0f;
    }
    const auto elsewhere = largestDeviation(fingerprintOf(c, rate), fa);
    CHECK_THAT(elsewhere.db, WithinAbs(12.0412, 0.001));
    CHECK(elsewhere.window == 3);
    CHECK(elsewhere.channel == 0);
    CHECK(elsewhere.band == 3);

    const auto same = largestDeviation(fa, fa);
    CHECK_THAT(same.db, WithinAbs(0.0, 0.0));

    const auto shorter = fingerprintOf(sine(937.5, 0.5, std::size_t{3} * Fingerprint::window), rate);
    CHECK(std::isinf(largestDeviation(shorter, fa).db));
}
