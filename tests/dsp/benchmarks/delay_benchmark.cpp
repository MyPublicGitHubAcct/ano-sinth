// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// CPU cost of the delay's stage-1 candidates (M1.7 task 6; docs/dsp/delay.md):
// a stereo 512-sample block at 48 kHz, a 110 Hz saw at full scale, Delay L
// 250 ms and R 375 ms, Feedback 50%, Low Cut 2, High Cut 3, Smear 3, Dry/Wet
// 30%. "The defaults" are Settings{} (normal mode, whole samples, the matched
// first-order cuts and the diffusers in the loop, the coefficients at every
// host sample where a knob moved); then each other candidate; a time change
// every block (a crossfade or a glide always in progress); the cuts and Smear
// moving every block with their coefficients every host sample or on the
// 32-sample grid; and switched off (skip, and a finished crossfade).
// Stage 2 adds the library's Delay (the decided settings; the cuts and
// Smear moving; off) beside the prototype's decided settings (Settings{}).
// Tagged [!benchmark][delay]: run with tools/bench.sh "[delay]" in
// relwithdebinfo.
// Results: docs/dsp/delay.md, docs/performance/baselines.md

#include "../effects/delay_candidates.hpp"

#include <anoesis/dsp/effects/delay.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace dl = anoesis::test::delay;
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

dl::Delay prepared(const dl::Settings& s, bool pingPong = false)
{
    dl::Delay d{s};
    d.setTimesImmediately(0.25f, 0.375f);
    d.setFeedbackImmediately(0.5f);
    d.setPingPongImmediately(pingPong);
    d.setLowCutImmediately(0.2f);
    d.setHighCutImmediately(0.3f);
    d.setSmearImmediately(0.3f);
    d.setDryWetImmediately(0.3f);
    d.prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
    return d;
}

anoesis::dsp::effects::Delay library()
{
    anoesis::dsp::effects::Delay d;
    d.setTimesImmediately(0.25f, 0.375f);
    d.setFeedbackImmediately(0.5f);
    d.setLowCutImmediately(0.2f);
    d.setHighCutImmediately(0.3f);
    d.setSmearImmediately(0.3f);
    d.setDryWetImmediately(0.3f);
    d.prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
    return d;
}

} // namespace

TEST_CASE("Delay candidates: CPU", "[!benchmark][delay]")
{
    const auto input = sawInput();
    Buffer buffer{2, blockSize};

    struct Row
    {
        std::string name;
        dl::Settings settings;
        bool pingPong = false;
    };
    const dl::Settings defaults;
    const std::vector<Row> rows{
        {.name = "the defaults", .settings = defaults},
        {.name = "ping-pong", .settings = defaults, .pingPong = true},
        {
            .name = "ping-pong, output panning",
            .settings = {.pingPongInput = dl::PingPongInput::panOutput},
            .pingPong = true,
        },
        {.name = "the fractional read (Hermite)", .settings = {.timeRead = dl::TimeRead::fractional}},
        {.name = "the cuts first-order TPT", .settings = {.filterSlope = dl::FilterSlope::onePole}},
        {.name = "the cuts second-order TPT", .settings = {.filterSlope = dl::FilterSlope::twoPole}},
        {.name = "the cuts and smear on the wet", .settings = {.place = dl::Place::onWet}},
        {.name = "dispersion", .settings = {.smearKind = dl::SmearKind::dispersion}},
    };
    for (const auto& row : rows)
    {
        auto d = prepared(row.settings, row.pingPong);
        BENCHMARK("delay: " + row.name + ", stereo, x512")
        {
            fill(buffer, input);
            d.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    struct Change
    {
        std::string name;
        dl::Settings settings;
    };
    for (const auto& change : {
             Change{.name = "a 50 ms crossfade", .settings = defaults},
             Change{.name = "a 100 ms glide", .settings = {.timeChange = dl::TimeChange::ramp}},
         })
    {
        auto d = prepared(change.settings);
        bool high = false;
        BENCHMARK("delay: a time change every block, " + change.name + ", stereo, x512")
        {
            high = !high;
            d.setTimes(high ? 0.26f : 0.25f, high ? 0.385f : 0.375f);
            fill(buffer, input);
            d.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    for (const auto update : {dl::CoefficientUpdate::hostSample, dl::CoefficientUpdate::grid})
    {
        auto d = prepared({.coefficientUpdate = update, .smearRampSeconds = 0.01f});
        bool high = false;
        BENCHMARK(std::string("delay: the cuts and Smear moving every block, coefficients ") +
                  (update == dl::CoefficientUpdate::grid ? "on the 32-sample grid" : "every host sample") +
                  ", stereo, x512")
        {
            high = !high;
            d.setLowCut(high ? 0.25f : 0.2f);
            d.setHighCut(high ? 0.35f : 0.3f);
            d.setSmear(high ? 0.35f : 0.3f);
            fill(buffer, input);
            d.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto d = prepared({.switching = dl::Switching::skip});
        d.setEnabledImmediately(false);
        BENCHMARK("delay: off (skip), stereo, x512")
        {
            fill(buffer, input);
            d.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto d = prepared(defaults);
        d.setEnabled(false);
        fill(buffer, input);
        d.process(buffer.block());
        BENCHMARK("delay: off (crossfade finished), stereo, x512")
        {
            fill(buffer, input);
            d.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
}

TEST_CASE("Delay: CPU, the library beside the prototype's decided settings", "[!benchmark][delay]")
{
    const auto input = sawInput();
    Buffer buffer{2, blockSize};
    const dl::Settings decided;
    {
        auto d = prepared(decided);
        BENCHMARK("delay: the prototype, decided, stereo, x512")
        {
            fill(buffer, input);
            d.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto d = library();
        BENCHMARK("delay: the library, stereo, x512")
        {
            fill(buffer, input);
            d.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto d = prepared(decided);
        bool high = false;
        BENCHMARK("delay: the prototype, decided, the cuts and Smear moving every block, stereo, x512")
        {
            high = !high;
            d.setLowCut(high ? 0.25f : 0.2f);
            d.setHighCut(high ? 0.35f : 0.3f);
            d.setSmear(high ? 0.35f : 0.3f);
            fill(buffer, input);
            d.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto d = library();
        bool high = false;
        BENCHMARK("delay: the library, the cuts and Smear moving every block, stereo, x512")
        {
            high = !high;
            d.setLowCut(high ? 0.25f : 0.2f);
            d.setHighCut(high ? 0.35f : 0.3f);
            d.setSmear(high ? 0.35f : 0.3f);
            fill(buffer, input);
            d.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto d = library();
        d.setEnabledImmediately(false);
        BENCHMARK("delay: the library, off, stereo, x512")
        {
            fill(buffer, input);
            d.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
}
