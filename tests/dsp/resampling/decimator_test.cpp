// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The engine's way back to the host's rate (M1.8 task 5, stage 2; docs/dsp/
// engine-oversampling.md).

#include "../engine/oversampling_candidates.hpp"

#include <anoesis/dsp/generators/white_noise.hpp>
#include <anoesis/dsp/resampling/decimator.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <vector>

using anoesis::dsp::Decimator;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinULP;

namespace
{

Decimator decimatorAt(std::size_t ratio)
{
    Decimator d;
    d.setRatio(ratio);
    d.reset();
    return d;
}

/// A sine's level after it, dB re the sine's.
double levelOf(std::size_t ratio, double hz, double rate)
{
    constexpr std::size_t settle = 4096;
    constexpr std::size_t total = settle + 16384;
    std::vector<float> in(total * ratio);
    const double w = 2.0 * std::numbers::pi * hz / (rate * static_cast<double>(ratio));
    for (std::size_t i = 0; i < in.size(); ++i)
    {
        in[i] = static_cast<float>(std::sin(w * static_cast<double>(i)));
    }
    std::vector<float> out(total);
    decimatorAt(ratio).process(in, out);
    double power = 0.0;
    for (const float y : std::span{out}.subspan(settle))
    {
        power += static_cast<double>(y) * static_cast<double>(y);
    }
    return 10.0 * std::log10((2.0 * power / static_cast<double>(total - settle)) + 1e-30);
}

} // namespace

TEST_CASE("Decimator: passes 0 to 20 kHz and rejects what folds onto it", "[dsp][resampling]")
{
    const auto ratio = GENERATE(std::size_t{2}, std::size_t{4}, std::size_t{8}, std::size_t{16});
    CAPTURE(ratio);
    constexpr double rate = 44100.0;
    for (const double hz : {1000.0, 10000.0, 19900.0})
    {
        CAPTURE(hz);
        CHECK_THAT(levelOf(ratio, hz, rate), WithinAbs(0.0, 0.01));
    }
    // An image on each side of every multiple of the host's rate.
    for (std::size_t k = 1; k <= ratio / 2; ++k)
    {
        for (const double offset : {-19900.0, -7000.0, 7000.0, 19900.0})
        {
            const double hz = (static_cast<double>(k) * rate) + offset;
            if (hz < 0.5 * rate * static_cast<double>(ratio))
            {
                CAPTURE(hz);
                CHECK(levelOf(ratio, hz, rate) < -100.0);
            }
        }
    }
}

TEST_CASE("Decimator: bit for bit the prototype, in any blocks", "[dsp][resampling]")
{
    const auto ratio = GENERATE(std::size_t{1}, std::size_t{2}, std::size_t{4}, std::size_t{8}, std::size_t{16});
    CAPTURE(ratio);
    constexpr std::size_t length = 3000;
    std::vector<float> noise(length * ratio);
    anoesis::dsp::WhiteNoise{4}.fill(noise);
    auto in = noise;
    std::vector<float> reference(length);
    anoesis::test::os::DecimatorChannel prototype;
    prototype.process(in, reference, ratio);
    for (const std::size_t block : {1U, 37U, 64U, 4096U})
    {
        CAPTURE(block);
        in = noise;
        std::vector<float> out(length);
        auto d = decimatorAt(ratio);
        for (std::size_t from = 0; from < length; from += block)
        {
            const auto n = std::min(block, length - from);
            d.process(std::span{in}.subspan(from * ratio, n * ratio), std::span{out}.subspan(from, n));
        }
        for (std::size_t i = 0; i < length; ++i)
        {
            REQUIRE_THAT(out[i], WithinULP(reference[i], 0));
        }
    }
}

TEST_CASE("Decimator: reset() restarts the flush grid", "[dsp][resampling]")
{
    // How long it takes to come to rest shows where the grid is.
    const auto samplesToRest = [](Decimator& d)
    {
        std::array<float, 2> in{1.0f, 1.0f};
        std::array<float, 1> out{};
        std::size_t n = 0;
        do
        {
            d.process(in, out);
            in.fill(0.0f);
            ++n;
        } while (!d.isAtRest() && n < 100000);
        return n;
    };
    auto fresh = decimatorAt(2);
    auto used = decimatorAt(2);
    std::vector<float> in(74, 1.0f);
    std::vector<float> out(37);
    used.process(in, out);
    used.reset();
    CHECK(samplesToRest(used) == samplesToRest(fresh));
}

TEST_CASE("Decimator: comes to exact rest, and reset() silences it", "[dsp][resampling]")
{
    const auto ratio = GENERATE(std::size_t{2}, std::size_t{16});
    CAPTURE(ratio);
    auto d = decimatorAt(ratio);
    CHECK(d.isAtRest());
    std::vector<float> out(64);
    const auto play = [&](float value)
    {
        std::vector<float> in(out.size() * ratio, value);
        d.process(in, out);
    };
    play(1.0f);
    CHECK_FALSE(d.isAtRest());
    d.reset();
    CHECK(d.isAtRest());
    play(0.0f);
    CHECK(std::ranges::all_of(out, [](float y) { return std::abs(y) <= 0.0f; }));
    play(1.0f);
    std::size_t blocks = 0;
    for (; blocks < 100 && !d.isAtRest(); ++blocks)
    {
        play(0.0f);
    }
    CHECK(d.isAtRest());
    play(0.0f);
    CHECK(std::ranges::all_of(out, [](float y) { return std::abs(y) <= 0.0f; }));
}
