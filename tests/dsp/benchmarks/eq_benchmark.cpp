// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// CPU cost of the EQ's stage-1 candidates (M1.7 task 4; docs/dsp/eq.md): a
// stereo 512-sample block at 48 kHz, a 110 Hz saw at full scale, Bass +9 dB
// at 110 Hz, Treble +6 dB at 5 kHz. "The defaults" are Settings{} (1-pole,
// the matched map, the corner, the peak law); each other map, each 2-pole
// shape; then a Bass ramp in progress every block under each normalization
// (the normalization is recomputed at every host sample where a knob moves);
// and switched off (skip, and a finished crossfade). Stage 2 adds the
// library's Equalizer (the same knobs, in each mode; a Bass ramp; off)
// beside them. Tagged [!benchmark][eq]: run with tools/bench.sh "[eq]" in
// relwithdebinfo.
// Results: docs/dsp/eq.md, docs/performance/baselines.md

#include "../effects/eq_candidates.hpp"

#include <anoesis/dsp/effects/eq.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace eq = anoesis::test::eq;
using anoesis::test::Buffer;

namespace
{

constexpr std::size_t blockSize = 512;
constexpr float rate = 48000.0f;

std::vector<float> sawInput()
{
    std::vector<float> x(blockSize);
    double phase = 0.0;
    for (auto& v : x)
    {
        v = static_cast<float>((2.0 * phase) - 1.0);
        phase += 110.0 / static_cast<double>(rate);
        phase -= std::floor(phase);
    }
    return x;
}

void fill(Buffer& buffer, const std::vector<float>& input)
{
    for (std::size_t ch = 0; ch < buffer.numChannels(); ++ch)
    {
        std::ranges::copy(input, buffer.channel(ch).begin());
    }
}

eq::Equalizer prepared(const eq::Settings& s, bool twoPole)
{
    eq::Equalizer e{s};
    e.setBassImmediately(9.0f);
    e.setBassFrequencyImmediately(110.0f);
    e.setTrebleImmediately(6.0f);
    e.setTrebleFrequencyImmediately(5000.0f);
    e.setTwoPoleImmediately(twoPole);
    e.prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
    return e;
}

anoesis::dsp::effects::Equalizer library(bool twoPole)
{
    anoesis::dsp::effects::Equalizer e;
    e.setBassImmediately(9.0f);
    e.setBassFrequencyImmediately(110.0f);
    e.setTrebleImmediately(6.0f);
    e.setTrebleFrequencyImmediately(5000.0f);
    e.setTwoPoleImmediately(twoPole);
    e.prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
    return e;
}

} // namespace

TEST_CASE("EQ candidates: CPU", "[!benchmark][eq]")
{
    const auto input = sawInput();
    Buffer buffer{2, blockSize};

    struct Row
    {
        std::string name;
        eq::Settings settings;
        bool twoPole = false;
    };
    const eq::Settings defaults;
    const std::vector<Row> rows{
        {.name = "the defaults (1-pole, matched, peak)", .settings = defaults},
        {.name = "1-pole bilinear", .settings = {.map = eq::Map::bilinear}},
        {.name = "1-pole exponential", .settings = {.map = eq::Map::exponential}},
        {.name = "2-pole shelf (SVF)", .settings = defaults, .twoPole = true},
        {.name = "2-pole band added (SVF)", .settings = {.twoPoleShape = eq::Shape::added}, .twoPole = true},
        {.name = "2-pole cascade, matched", .settings = {.twoPoleShape = eq::Shape::cascade}, .twoPole = true},
    };
    for (const auto& row : rows)
    {
        auto e = prepared(row.settings, row.twoPole);
        BENCHMARK("eq: " + row.name + ", stereo, x512")
        {
            fill(buffer, input);
            e.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    for (const auto& [name, law] : {
             std::pair{"none", eq::Normalization::none},
             std::pair{"larger", eq::Normalization::larger},
             std::pair{"peak", eq::Normalization::peak},
             std::pair{"loudness", eq::Normalization::loudness},
         })
    {
        for (const bool two : {false, true})
        {
            auto e = prepared({.normalization = law, .normalizationInterval = 1}, two);
            bool high = false;
            BENCHMARK(std::string{"eq: a Bass ramp every block, "} + (two ? "2-pole" : "1-pole") + ", the " + name +
                      " law, stereo, x512")
            {
                high = !high;
                e.setBass(high ? 12.0f : 6.0f);
                fill(buffer, input);
                e.process(buffer.block());
                return buffer.channel(1)[blockSize - 1];
            };
        }
    }
    for (const auto& [name, law] :
         {std::pair{"peak", eq::Normalization::peak}, std::pair{"loudness", eq::Normalization::loudness}})
    {
        for (const bool two : {false, true})
        {
            auto e = prepared({.normalization = law, .normalizationInterval = 32}, two);
            bool high = false;
            BENCHMARK(std::string{"eq: a Bass ramp every block, "} + (two ? "2-pole" : "1-pole") + ", the " + name +
                      " law on the 32-sample grid, stereo, x512")
            {
                high = !high;
                e.setBass(high ? 12.0f : 6.0f);
                fill(buffer, input);
                e.process(buffer.block());
                return buffer.channel(1)[blockSize - 1];
            };
        }
    }
    for (const bool two : {false, true})
    {
        auto e = library(two);
        BENCHMARK(std::string{"eq: the library, "} + (two ? "2-pole" : "1-pole") + ", stereo, x512")
        {
            fill(buffer, input);
            e.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    for (const bool two : {false, true})
    {
        auto e = library(two);
        bool high = false;
        BENCHMARK(std::string{"eq: the library, a Bass ramp every block, "} + (two ? "2-pole" : "1-pole") +
                  ", stereo, x512")
        {
            high = !high;
            e.setBass(high ? 12.0f : 6.0f);
            fill(buffer, input);
            e.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto e = library(false);
        e.setEnabledImmediately(false);
        BENCHMARK("eq: the library, off, stereo, x512")
        {
            fill(buffer, input);
            e.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    for (const auto sw : {eq::Switching::skip, eq::Switching::crossfade})
    {
        auto e = prepared({.switching = sw}, false);
        e.setEnabledImmediately(false);
        BENCHMARK(std::string{"eq: off ("} + (sw == eq::Switching::skip ? "skip" : "crossfade done") +
                  "), stereo, x512")
        {
            fill(buffer, input);
            e.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
}
