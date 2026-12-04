// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The oversampling prototype (M1.8 task 5, stage 1; docs/dsp/
// engine-oversampling.md).

#include "oversampling_support.hpp"

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/signals.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <span>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::os;
using Catch::Matchers::WithinAbs;
using engine::energy;
using engine::sameBits;

namespace
{

/// A tone at the decimator's input rate, decimated: the output's amplitude
/// after it settles, and its phase delay in host samples.
struct Tone
{
    double amplitude = 0.0;
    double delay = 0.0;
};

Tone decimated(std::size_t ratio, double hz, double rate)
{
    constexpr std::size_t settle = 4096;
    constexpr std::size_t length = 16384;
    const auto total = settle + length;
    std::vector<float> in(total * ratio);
    const double w = 2.0 * std::numbers::pi * hz / (rate * static_cast<double>(ratio));
    for (std::size_t i = 0; i < in.size(); ++i)
    {
        in[i] = static_cast<float>(std::cos(w * static_cast<double>(i)));
    }
    std::vector<float> out(total);
    DecimatorChannel d;
    d.process(in, out, ratio);
    // Against the tone at each group's first input sample.
    double re = 0.0;
    double im = 0.0;
    double weight = 0.0;
    const double wOut = 2.0 * std::numbers::pi * hz / rate;
    for (std::size_t i = 0; i < length; ++i)
    {
        const double window = 0.5 - (0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(i) / length));
        const auto t = static_cast<double>(settle + i);
        re += window * static_cast<double>(out[settle + i]) * std::cos(wOut * t);
        im += window * static_cast<double>(out[settle + i]) * std::sin(wOut * t);
        weight += window;
    }
    return {.amplitude = 2.0 * std::hypot(re, im) / weight, .delay = std::atan2(im, re) / wOut};
}

double powerOf(std::size_t ratio, double hz, double rate)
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
    DecimatorChannel d;
    d.process(in, out, ratio);
    double p = 0.0;
    for (const float y : std::span{out}.subspan(settle))
    {
        p += static_cast<double>(y) * static_cast<double>(y);
    }
    return 10.0 * std::log10((2.0 * p / static_cast<double>(total - settle)) + 1e-30);
}

} // namespace

TEST_CASE("Oversampling prototype: the decimator passes the band and rejects the rest", "[engine][oversampling]")
{
    const auto ratio = GENERATE(std::size_t{2}, std::size_t{4}, std::size_t{8}, std::size_t{16});
    CAPTURE(ratio);
    constexpr double rate = 44100.0;
    for (const double hz : {30.0, 1000.0, 10000.0, 19900.0})
    {
        CAPTURE(hz);
        CHECK_THAT(decimated(ratio, hz, rate).amplitude, WithinAbs(1.0, 1e-4));
    }
    // Each stage's stopband, up to the input's Nyquist.
    for (int step = 0;; ++step)
    {
        const double hz = 24150.0 + (3571.0 * step);
        if (hz >= 0.5 * rate * static_cast<double>(ratio))
        {
            break;
        }
        // What folds onto 20 kHz and below is what each later stage passes.
        const double folded = std::abs(std::remainder(hz, rate));
        if (folded < 20000.0)
        {
            CAPTURE(hz);
            CHECK(powerOf(ratio, hz, rate) < -100.0);
        }
    }
    // A host sample's time is its group's first input sample.
    CHECK_THAT(decimated(ratio, 30.0, rate).delay, WithinAbs(static_cast<double>(decimatorDelay(ratio)), 0.01));
}

TEST_CASE("Oversampling prototype: at 1x it is the Synth, to the bit", "[engine][oversampling]")
{
    Setup s{.patch = engine::pad, .length = 48000, .sampleRate = 44100.0f};
    const auto script = fx::busyFx(31, s.length, 12000);
    const auto reference = fx::renderSynth(s, script);
    REQUIRE(energy(reference.out) > 1.0);
    const Settings settings;
    const auto r = renderOversampled(settings, s, script);
    CHECK(sameBits(r.out, reference.out));
}

TEST_CASE("Oversampling prototype: the output doesn't depend on the host's blocks", "[engine][oversampling]")
{
    const auto ratio = GENERATE(std::size_t{2}, std::size_t{4}, std::size_t{16});
    const auto inside = GENERATE(std::size_t{0}, std::size_t{3}, std::size_t{7});
    CAPTURE(ratio, inside);
    Setup s{.patch = engine::pad, .polyphony = 4, .length = 24000, .hostBlock = 4096};
    const auto script = fx::busyFx(32, s.length, 8000);
    const Settings settings{.ratio = ratio, .inside = inside};
    const auto reference = renderOversampled(settings, s, script);
    REQUIRE(energy(reference.out) > 1.0);
    CHECK(reference.guard == 0);
    CHECK(reference.dropped == 0);
    CHECK(reference.allocations == 0);
    for (const std::size_t block : {std::size_t{1}, std::size_t{37}})
    {
        CAPTURE(block);
        s.hostBlock = block;
        CHECK(sameBits(renderOversampled(settings, s, script).out, reference.out));
    }
}

TEST_CASE("Oversampling prototype: silence is exact, and it comes to rest", "[engine][oversampling]")
{
    const auto ratio = GENERATE(std::size_t{2}, std::size_t{16});
    CAPTURE(ratio);
    auto unit = std::make_unique<OversampledSynth>(engine::table(), Settings{.ratio = ratio});
    unit->prepare({.sampleRate = 48000.0f, .maxBlockSize = 512, .numChannels = 2});
    Buffer out{2, 512};
    unit->process(out.block(), fx::toLibrary({fx::press(0, 57)}));
    CHECK(energy(out) > 0.0);
    unit->process(out.block(), fx::toLibrary({fx::lift(0, 57)}));
    std::size_t blocks = 0;
    for (; blocks < 100 && !unit->isAtRest(); ++blocks)
    {
        unit->process(out.block(), {});
    }
    REQUIRE(unit->isAtRest());
    unit->process(out.block(), {});
    CHECK(energy(out) <= 0.0);
}
