// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// CPU cost of the compressor's stage-1 candidates (M1.7 task 7;
// docs/dsp/compressor.md): a stereo 512-sample block at 48 kHz, a 110 Hz saw
// at full scale, Threshold -20 dB, 4:1, Attack 5 ms, Release 100 ms. "The
// defaults" are Settings{} (the peak detector, log branching, a hard knee,
// max-linked, no make-up, no lookahead, 1x); then each other candidate;
// Threshold and Ratio moving every block; a quiet input (under the
// threshold: no logarithm, no gain); and switched off (skip, and a finished
// crossfade). Stage 2 adds the library's Compressor (the decided settings;
// Threshold and Ratio moving; a quiet input; off) beside the prototype's
// decided settings (Settings{}). Tagged [!benchmark][compressor]: run with
// tools/bench.sh "[compressor]" in relwithdebinfo.
// Results: docs/dsp/compressor.md, docs/performance/baselines.md

#include "../effects/compressor_candidates.hpp"

#include <anoesis/dsp/effects/compressor.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace cp = anoesis::test::compressor;
using anoesis::test::Buffer;

namespace
{

constexpr std::size_t blockSize = 512;
constexpr float rate = 48000.0f;

std::vector<float> sawInput(float amplitude)
{
    std::vector<float> x(blockSize);
    double phase = 0.0;
    for (auto& v : x)
    {
        v = amplitude * static_cast<float>((2.0 * phase) - 1.0);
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

cp::Compressor prepared(const cp::Settings& s)
{
    cp::Compressor c{s};
    c.setThresholdDbImmediately(-20.0f);
    c.setRatioImmediately(4.0f);
    c.setAttackSeconds(0.005f);
    c.setReleaseSeconds(0.1f);
    c.prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
    return c;
}

anoesis::dsp::effects::Compressor library()
{
    anoesis::dsp::effects::Compressor c;
    c.setThresholdDbImmediately(-20.0f);
    c.setRatioImmediately(4.0f);
    c.setAttackSeconds(0.005f);
    c.setReleaseSeconds(0.1f);
    c.prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
    return c;
}

} // namespace

TEST_CASE("Compressor candidates: CPU", "[!benchmark][compressor]")
{
    const auto input = sawInput(1.0f);
    Buffer buffer{2, blockSize};

    struct Row
    {
        std::string name;
        cp::Settings settings;
    };
    const cp::Settings defaults;
    const std::vector<Row> rows{
        {.name = "the defaults", .settings = defaults},
        {.name = "the RMS detector", .settings = {.detector = cp::Detector::rms}},
        {.name = "log decoupled", .settings = {.ballistics = cp::Ballistics::logDecoupled}},
        {.name = "linear level", .settings = {.ballistics = cp::Ballistics::linearLevel}},
        {.name = "a soft knee", .settings = {.knee = cp::Knee::soft}},
        {.name = "power-linked", .settings = {.link = cp::StereoLink::powerLinked}},
        {.name = "unlinked", .settings = {.link = cp::StereoLink::unlinked}},
        {.name = "automatic make-up", .settings = {.makeUp = cp::MakeUp::automatic}},
        {.name = "a 1 ms lookahead", .settings = {.lookaheadSeconds = 0.001f}},
        {.name = "2x", .settings = {.oversampling = anoesis::dsp::OversamplingFactor::two}},
    };
    for (const auto& row : rows)
    {
        auto c = prepared(row.settings);
        BENCHMARK("compressor: " + row.name + ", stereo, x512")
        {
            fill(buffer, input);
            c.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto c = prepared({.rampSeconds = 0.01f});
        bool high = false;
        BENCHMARK("compressor: Threshold and Ratio moving every block, stereo, x512")
        {
            high = !high;
            c.setThresholdDb(high ? -21.0f : -20.0f);
            c.setRatio(high ? 4.5f : 4.0f);
            fill(buffer, input);
            c.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        const auto quiet = sawInput(0.05f); // -26 dBFS, under the threshold
        auto c = prepared(defaults);
        BENCHMARK("compressor: a quiet input (under the threshold), stereo, x512")
        {
            fill(buffer, quiet);
            c.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto c = prepared({.switching = cp::Switching::skip});
        c.setEnabledImmediately(false);
        BENCHMARK("compressor: off (skip), stereo, x512")
        {
            fill(buffer, input);
            c.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto c = prepared(defaults);
        c.setEnabled(false);
        fill(buffer, input);
        c.process(buffer.block());
        BENCHMARK("compressor: off (crossfade finished), stereo, x512")
        {
            fill(buffer, input);
            c.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
}

TEST_CASE("Compressor: CPU, the library beside the prototype's decided settings", "[!benchmark][compressor]")
{
    const auto input = sawInput(1.0f);
    const auto quiet = sawInput(0.05f);
    Buffer buffer{2, blockSize};
    const cp::Settings decided;
    {
        auto c = prepared(decided);
        BENCHMARK("compressor: the prototype, decided, stereo, x512")
        {
            fill(buffer, input);
            c.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto c = library();
        BENCHMARK("compressor: the library, stereo, x512")
        {
            fill(buffer, input);
            c.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto c = prepared(decided);
        bool high = false;
        BENCHMARK("compressor: the prototype, decided, Threshold and Ratio moving every block, stereo, x512")
        {
            high = !high;
            c.setThresholdDb(high ? -21.0f : -20.0f);
            c.setRatio(high ? 4.5f : 4.0f);
            fill(buffer, input);
            c.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto c = library();
        bool high = false;
        BENCHMARK("compressor: the library, Threshold and Ratio moving every block, stereo, x512")
        {
            high = !high;
            c.setThresholdDb(high ? -21.0f : -20.0f);
            c.setRatio(high ? 4.5f : 4.0f);
            fill(buffer, input);
            c.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto c = prepared(decided);
        BENCHMARK("compressor: the prototype, decided, a quiet input, stereo, x512")
        {
            fill(buffer, quiet);
            c.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto c = library();
        BENCHMARK("compressor: the library, a quiet input, stereo, x512")
        {
            fill(buffer, quiet);
            c.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto c = library();
        c.setEnabledImmediately(false);
        BENCHMARK("compressor: the library, off, stereo, x512")
        {
            fill(buffer, input);
            c.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
}
