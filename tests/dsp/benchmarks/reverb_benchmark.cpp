// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// CPU cost of the reverb's stage-1 candidates (M1.7 task 5;
// docs/dsp/reverb.md): a stereo 512-sample block at 48 kHz, a 110 Hz saw at
// full scale, Size 5, Damp 3, PreDelay 20 ms, Dry/Wet 30%. "The defaults" are
// Settings{} (the FDN, modulated, the decay-time and shelf laws, the loops on
// the 32-sample grid); each topology modulated or not; the other damp laws;
// then a Size ramp in progress every block with the loops on the grid or at
// every host sample; and switched off (skip, and a finished crossfade).
// Stage 2 adds the library's Reverb (the decided settings; a Size ramp; off)
// beside the prototype's decided settings (Settings{}, flushed below 2^-30).
// Tagged [!benchmark][reverb]: run with tools/bench.sh "[reverb]" in
// relwithdebinfo.
// Results: docs/dsp/reverb.md, docs/performance/baselines.md

#include "../effects/reverb_candidates.hpp"

#include <anoesis/dsp/effects/reverb.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace rv = anoesis::test::reverb;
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

const char* topologyName(rv::Topology t)
{
    switch (t)
    {
    case rv::Topology::combs:
        return "parallel combs";
    case rv::Topology::fdn:
        return "FDN";
    case rv::Topology::plate:
        return "plate";
    }
    return "";
}

rv::Reverb prepared(const rv::Settings& s)
{
    rv::Reverb r{s};
    r.setSizeImmediately(0.5f);
    r.setDampImmediately(0.3f);
    r.setPredelayImmediately(20.0f);
    r.setDryWetImmediately(0.3f);
    r.prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
    return r;
}

anoesis::dsp::effects::Reverb library()
{
    anoesis::dsp::effects::Reverb r;
    r.setSizeImmediately(0.5f);
    r.setDampImmediately(0.3f);
    r.setPredelayImmediately(20.0f);
    r.setDryWetImmediately(0.3f);
    r.prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
    return r;
}

} // namespace

TEST_CASE("Reverb candidates: CPU", "[!benchmark][reverb]")
{
    const auto input = sawInput();
    Buffer buffer{2, blockSize};

    struct Row
    {
        std::string name;
        rv::Settings settings;
    };
    const std::vector<Row> rows{
        {.name = "the defaults (FDN, modulated)", .settings = {}},
        {.name = "FDN, unmodulated", .settings = {.modulated = false}},
        {.name = "FDN, mono input", .settings = {.input = rv::Input::mono}},
        {.name = "parallel combs", .settings = {.topology = rv::Topology::combs}},
        {.name = "plate, modulated", .settings = {.topology = rv::Topology::plate}},
        {.name = "plate, unmodulated", .settings = {.topology = rv::Topology::plate, .modulated = false}},
        {.name = "FDN, the one-pole ratio law", .settings = {.dampLaw = rv::DampLaw::decayRatio}},
        {.name = "FDN, the coefficient law", .settings = {.dampLaw = rv::DampLaw::coefficient}},
        {.name = "FDN, a 100 ms PreDelay ramp", .settings = {.predelayChange = rv::PredelayChange::ramp}},
    };
    for (const auto& row : rows)
    {
        auto r = prepared(row.settings);
        BENCHMARK("reverb: " + row.name + ", stereo, x512")
        {
            fill(buffer, input);
            r.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    for (const auto topology : {rv::Topology::fdn, rv::Topology::combs, rv::Topology::plate})
    {
        for (const auto update : {rv::LoopUpdate::grid, rv::LoopUpdate::hostSample})
        {
            auto r = prepared({.topology = topology, .loopUpdate = update});
            bool high = false;
            const std::string name = topologyName(topology);
            BENCHMARK("reverb: a Size ramp every block, " + name + ", the loops " +
                      (update == rv::LoopUpdate::grid ? "on the 32-sample grid" : "every host sample") +
                      ", stereo, x512")
            {
                high = !high;
                r.setSize(high ? 0.6f : 0.4f);
                fill(buffer, input);
                r.process(buffer.block());
                return buffer.channel(1)[blockSize - 1];
            };
        }
    }
    {
        auto r = prepared({.switching = rv::Switching::skip});
        r.setEnabledImmediately(false);
        BENCHMARK("reverb: off (skip), stereo, x512")
        {
            fill(buffer, input);
            r.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        const rv::Settings defaults;
        auto r = prepared(defaults);
        r.setEnabled(false);
        fill(buffer, input);
        r.process(buffer.block());
        BENCHMARK("reverb: off (crossfade finished), stereo, x512")
        {
            fill(buffer, input);
            r.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
}

TEST_CASE("Reverb: CPU, the library beside the prototype's decided settings", "[!benchmark][reverb]")
{
    const auto input = sawInput();
    Buffer buffer{2, blockSize};
    const rv::Settings decided{.flushBelow = anoesis::dsp::effects::reverbFlushThreshold};
    {
        auto r = prepared(decided);
        BENCHMARK("reverb: the prototype, decided, stereo, x512")
        {
            fill(buffer, input);
            r.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto r = library();
        BENCHMARK("reverb: the library, stereo, x512")
        {
            fill(buffer, input);
            r.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto r = prepared(decided);
        bool high = false;
        BENCHMARK("reverb: the prototype, decided, a Size ramp every block, stereo, x512")
        {
            high = !high;
            r.setSize(high ? 0.6f : 0.4f);
            fill(buffer, input);
            r.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto r = library();
        bool high = false;
        BENCHMARK("reverb: the library, a Size ramp every block, stereo, x512")
        {
            high = !high;
            r.setSize(high ? 0.6f : 0.4f);
            fill(buffer, input);
            r.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        auto r = library();
        r.setEnabled(false);
        fill(buffer, input);
        r.process(buffer.block());
        BENCHMARK("reverb: the library, off, stereo, x512")
        {
            fill(buffer, input);
            r.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
}
