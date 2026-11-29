// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// CPU cost of the phaser's stage-1 candidates (M1.7 task 2;
// docs/dsp/phaser.md): a stereo 512-sample block at 48 kHz, a 110 Hz saw at
// full scale, CenterFreq 5, Spread 3, LR Offset 4, Feedback 50%, Dry/Wet
// 50%, the LFO at Gain 6 and 2 Hz. "The defaults" are Settings{} (2x, first-order,
// prewarped at the centre, every host sample, the delay-free loop with a
// 30 Hz highpass); each other update rate, each stage prewarped, the linear
// warp, second-order stages, the unit-delay loop, no loop highpass,
// 1x; a CenterFreq ramp in progress; and switched off (skip, and a finished
// crossfade). The Oversampler's 2x round trip alone is the floor. Tagged
// [!benchmark][phaser]: run with tools/bench.sh "[phaser]" in relwithdebinfo.
// Stage 2 adds the library's Phaser (the same knobs; a Spread ramp; off)
// beside them.
// Results: docs/dsp/phaser.md, docs/performance/baselines.md

#include "../effects/phaser_candidates.hpp"

#include <anoesis/dsp/effects/phaser.hpp>

#include <anoesis/dsp/resampling/oversampler.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace ph = anoesis::test::phaser;
using anoesis::dsp::Oversampler;
using anoesis::dsp::OversamplingFactor;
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

ph::Phaser prepared(const ph::Settings& s)
{
    ph::Phaser p{s};
    p.setCenterImmediately(5.0f);
    p.setSpreadImmediately(3.0f);
    p.setOffsetImmediately(4.0f);
    p.setFeedbackImmediately(0.5f);
    p.setDryWetImmediately(0.5f);
    p.setLfoGain(6.0f);
    p.setLfoRateHz(2.0f);
    p.prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
    return p;
}

anoesis::dsp::effects::Phaser library()
{
    anoesis::dsp::effects::Phaser p;
    p.setCenterImmediately(5.0f);
    p.setSpreadImmediately(3.0f);
    p.setOffsetImmediately(4.0f);
    p.setFeedbackImmediately(0.5f);
    p.setDryWetImmediately(0.5f);
    p.setLfoGain(6.0f);
    p.setLfoRateHz(2.0f);
    p.prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
    return p;
}

} // namespace

TEST_CASE("Phaser candidates: CPU", "[!benchmark][phaser]")
{
    const auto input = sawInput();
    Buffer buffer{2, blockSize};
    {
        Oversampler o{OversamplingFactor::two};
        o.prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
        BENCHMARK("phaser: the Oversampler's 2x round trip alone, stereo, x512")
        {
            fill(buffer, input);
            static_cast<void>(o.upsample(buffer.block()));
            o.downsample(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }

    const std::vector<std::pair<std::string, ph::Settings>> rows{
        {"the defaults", {}},
        {"prewarped at each stage", {.warp = ph::Warp::tan}},
        {"prewarped at each stage, the 32-sample grid", {.warp = ph::Warp::tan, .update = ph::Update::grid}},
        {"every 2x sample", {.update = ph::Update::innerSample}},
        {"the 32-sample grid", {.update = ph::Update::grid}},
        {"linear warp", {.warp = ph::Warp::linear}},
        {"linear warp, every 2x sample", {.warp = ph::Warp::linear, .update = ph::Update::innerSample}},
        {"second-order stages", {.order = ph::StageOrder::second}},
        {"unit-delay loop", {.loop = ph::Loop::unitDelay}},
        {"no loop highpass", {.loopHighpassHz = 0.0f}},
        {"1x", {.factor = OversamplingFactor::none}},
    };
    for (const auto& [name, settings] : rows)
    {
        auto p = prepared(settings);
        BENCHMARK("phaser: " + name + ", stereo, x512")
        {
            fill(buffer, input);
            p.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto p = prepared({});
        bool high = false;
        BENCHMARK("phaser: a CenterFreq ramp every block, stereo, x512")
        {
            high = !high;
            p.setCenter(high ? 8.0f : 2.0f);
            fill(buffer, input);
            p.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto p = prepared({});
        bool high = false;
        BENCHMARK("phaser: a Spread ramp every block, stereo, x512")
        {
            high = !high;
            p.setSpread(high ? 8.0f : 2.0f);
            fill(buffer, input);
            p.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto p = library();
        BENCHMARK("phaser: the library, stereo, x512")
        {
            fill(buffer, input);
            p.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto p = library();
        bool high = false;
        BENCHMARK("phaser: the library, a Spread ramp every block, stereo, x512")
        {
            high = !high;
            p.setSpread(high ? 8.0f : 2.0f);
            fill(buffer, input);
            p.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto p = library();
        p.setEnabledImmediately(false);
        BENCHMARK("phaser: the library, off, stereo, x512")
        {
            fill(buffer, input);
            p.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    for (const auto sw : {ph::Switching::skip, ph::Switching::crossfade})
    {
        auto p = prepared({.switching = sw});
        p.setEnabledImmediately(false);
        BENCHMARK(std::string{"phaser: off ("} + (sw == ph::Switching::skip ? "skip" : "crossfade done") +
                  "), stereo, x512")
        {
            fill(buffer, input);
            p.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
}
