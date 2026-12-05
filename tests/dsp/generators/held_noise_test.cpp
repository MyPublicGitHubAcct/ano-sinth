// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Noise whose level doesn't depend on the sample rate (M1.8 task 5).
// Doc: docs/dsp/engine-oversampling.md

#include <anoesis/dsp/generators/held_noise.hpp>
#include <anoesis/dsp/generators/white_noise.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstddef>
#include <vector>

using anoesis::dsp::HeldNoise;
using anoesis::dsp::WhiteNoise;
using Catch::Matchers::WithinULP;

TEST_CASE("HeldNoise: new values come at 44.1 to 88.2 kHz", "[dsp][noise]")
{
    STATIC_CHECK(HeldNoise::holdSamples(8000.0f) == 1);
    STATIC_CHECK(HeldNoise::holdSamples(44100.0f) == 1);
    STATIC_CHECK(HeldNoise::holdSamples(48000.0f) == 1);
    STATIC_CHECK(HeldNoise::holdSamples(88200.0f) == 2);
    STATIC_CHECK(HeldNoise::holdSamples(96000.0f) == 2);
    STATIC_CHECK(HeldNoise::holdSamples(192000.0f) == 4);
    STATIC_CHECK(HeldNoise::holdSamples(16.0f * 44100.0f) == 16);
    STATIC_CHECK(HeldNoise::holdSamples(16.0f * 48000.0f) == 16);
}

TEST_CASE("HeldNoise: each pair of WhiteNoise's values, held", "[dsp][noise]")
{
    for (const float rate : {48000.0f, 96000.0f, 768000.0f})
    {
        CAPTURE(rate);
        HeldNoise held;
        held.setSeed(9);
        held.prepare({.sampleRate = rate, .maxBlockSize = 64, .numChannels = 2});
        WhiteNoise white{9};
        const auto hold = HeldNoise::holdSamples(rate);
        for (std::size_t i = 0; i < 50; ++i)
        {
            const float first = white.next();
            const float second = white.next();
            for (std::size_t k = 0; k < hold; ++k)
            {
                const auto pair = held.next();
                CHECK_THAT(pair.first, WithinULP(first, 0));
                CHECK_THAT(pair.second, WithinULP(second, 0));
            }
        }
    }
}

TEST_CASE("HeldNoise: a skip is as many samples, and reset() restarts", "[dsp][noise]")
{
    for (const float rate : {48000.0f, 192000.0f})
    {
        CAPTURE(rate);
        HeldNoise stepped;
        HeldNoise skipped;
        for (auto* n : {&stepped, &skipped})
        {
            n->prepare({.sampleRate = rate, .maxBlockSize = 64, .numChannels = 2});
        }
        const float firstValue = stepped.next().first;
        static_cast<void>(skipped.next());
        for (const std::size_t count : {0U, 1U, 2U, 3U, 5U, 37U, 64U})
        {
            CAPTURE(count);
            for (std::size_t i = 0; i < count; ++i)
            {
                static_cast<void>(stepped.next());
            }
            skipped.skip(count);
            CHECK_THAT(skipped.next().first, WithinULP(stepped.next().first, 0));
        }
        skipped.reset();
        CHECK_THAT(skipped.next().first, WithinULP(firstValue, 0));
    }
}

TEST_CASE("HeldNoise: reset() and setSeed() in the middle of a hold start a whole one", "[dsp][noise]")
{
    HeldNoise fresh;
    HeldNoise restarted;
    for (auto* n : {&fresh, &restarted})
    {
        n->prepare({.sampleRate = 192000.0f, .maxBlockSize = 64, .numChannels = 2});
        n->setSeed(5);
    }
    const auto seeded = GENERATE(false, true);
    static_cast<void>(restarted.next()); // three samples left of the first pair
    if (seeded)
    {
        restarted.setSeed(5);
    }
    else
    {
        restarted.reset();
    }
    for (std::size_t i = 0; i < 12; ++i)
    {
        CHECK_THAT(restarted.next().first, WithinULP(fresh.next().first, 0));
    }
}
