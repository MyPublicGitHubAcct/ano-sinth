// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// CPU cost of the chorus/flanger's stage-1 candidates (M1.7 task 3;
// docs/dsp/chorus.md): a stereo 512-sample block at 48 kHz, a 110 Hz saw at
// full scale, Delay 10 ms, Depth 50%, Rate 1 Hz, Feedback 50%, Dry/Wet 50%.
// "The defaults" are Settings{} (2x, Hermite, the LFO every host sample) in
// one stage and in Dual; then linear and sinc interpolation, the LFO's grid
// and its exact form, the tap crossfade mid-fade, 1x; and switched off
// (skip, and a finished crossfade). The Oversampler's 2x round trip alone is
// the floor. Tagged [!benchmark][chorus]: run with tools/bench.sh "[chorus]"
// in relwithdebinfo. Stage 2 adds the library's Chorus (the same knobs, in
// one stage and in Dual; a Delay ramp every block; off) beside them.
// Results: docs/dsp/chorus.md, docs/performance/baselines.md

#include "../effects/chorus_candidates.hpp"

#include <anoesis/dsp/effects/chorus.hpp>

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

namespace ch = anoesis::test::chorus;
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

ch::Chorus prepared(const ch::Settings& s, bool dual)
{
    ch::Chorus p{s};
    p.setDelayImmediately(10.0f);
    p.setDepthImmediately(0.5f);
    p.setRateHz(1.0f);
    p.setFeedbackImmediately(0.5f);
    p.setDualImmediately(dual);
    p.setDryWetImmediately(0.5f);
    p.prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
    return p;
}

anoesis::dsp::effects::Chorus library(bool dual)
{
    anoesis::dsp::effects::Chorus p;
    p.setDelayImmediately(10.0f);
    p.setDepthImmediately(0.5f);
    p.setRateHz(1.0f);
    p.setFeedbackImmediately(0.5f);
    p.setDualImmediately(dual);
    p.setDryWetImmediately(0.5f);
    p.prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
    return p;
}

} // namespace

TEST_CASE("Chorus candidates: CPU", "[!benchmark][chorus]")
{
    const auto input = sawInput();
    Buffer buffer{2, blockSize};
    {
        Oversampler o{OversamplingFactor::two};
        o.prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
        BENCHMARK("chorus: the Oversampler's 2x round trip alone, stereo, x512")
        {
            fill(buffer, input);
            static_cast<void>(o.upsample(buffer.block()));
            o.downsample(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }

    const std::vector<std::pair<std::string, ch::Settings>> rows{
        {"the defaults", {}},
        {"linear", {.interpolation = ch::Interpolation::linear}},
        {"sinc (32 taps)", {.interpolation = ch::Interpolation::sinc}},
        {"the LFO's 32-sample grid", {.lfoUpdate = ch::LfoUpdate::grid}},
        {"the LFO exact at every 2x sample", {.lfoUpdate = ch::LfoUpdate::innerExact}},
        {"1x", {.factor = OversamplingFactor::none}},
        {"1x, linear", {.factor = OversamplingFactor::none, .interpolation = ch::Interpolation::linear}},
    };
    for (const auto& [name, settings] : rows)
    {
        for (const bool dual : {false, true})
        {
            auto p = prepared(settings, dual);
            BENCHMARK("chorus: " + name + (dual ? ", Dual" : ", one stage") + ", stereo, x512")
            {
                fill(buffer, input);
                p.process(buffer.block());
                return buffer.channel(1)[blockSize - 1];
            };
        }
    }
    {
        // A new Delay every block: the crossfade's two taps read throughout.
        auto p = prepared({.delayChange = ch::DelayChange::crossfade}, true);
        bool high = false;
        BENCHMARK("chorus: the tap crossfade, always fading, Dual, stereo, x512")
        {
            high = !high;
            p.setDelay(high ? 12.0f : 8.0f);
            fill(buffer, input);
            p.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    for (const bool dual : {false, true})
    {
        auto p = library(dual);
        BENCHMARK(std::string{"chorus: the library, "} + (dual ? "Dual" : "one stage") + ", stereo, x512")
        {
            fill(buffer, input);
            p.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto p = library(true);
        bool high = false;
        BENCHMARK("chorus: the library, a Delay ramp every block, Dual, stereo, x512")
        {
            high = !high;
            p.setDelay(high ? 12.0f : 8.0f);
            fill(buffer, input);
            p.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto p = library(true);
        p.setEnabledImmediately(false);
        BENCHMARK("chorus: the library, off, stereo, x512")
        {
            fill(buffer, input);
            p.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    for (const auto sw : {ch::Switching::skip, ch::Switching::crossfade})
    {
        auto p = prepared({.switching = sw}, true);
        p.setEnabledImmediately(false);
        BENCHMARK(std::string{"chorus: off ("} + (sw == ch::Switching::skip ? "skip" : "crossfade done") +
                  "), stereo, x512")
        {
            fill(buffer, input);
            p.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
}
