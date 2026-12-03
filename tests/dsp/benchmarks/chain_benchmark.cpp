// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// CPU cost of the chain's stage-1 candidates (M1.7 task 8;
// docs/dsp/effects-chain.md): a stereo 512-sample block at 48 kHz, a 110 Hz
// saw at -3.4 dBFS, the knobs of chain_support.hpp's configureKnobs(). The
// floor (refilling the buffer, which every row does); the chain with every
// effect off and on, typed, in slots and with constant latency; each effect
// alone in it; every effect on over silence at rest, processed or skipped;
// the first three in each arrangement of their oversampling; and one round
// trip of the library's Oversampler at 2x and 4x. Tagged
// [!benchmark][chain]: run with tools/bench.sh "[chain]" in relwithdebinfo.
// Results: docs/dsp/effects-chain.md, docs/performance/baselines.md

#include "../effects/chain_candidates.hpp"
#include "../effects/chain_support.hpp"

#include <anoesis/dsp/effects/effects_chain.hpp>
#include <anoesis/dsp/resampling/oversampler.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace ch = anoesis::test::chain;
using anoesis::test::Buffer;

namespace
{

constexpr std::size_t blockSize = 512;
constexpr float rate = 48000.0f;
const anoesis::dsp::ProcessSpec spec{.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2};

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

const std::array<std::string, ch::numEffects> names{
    "the distortion", "the phaser", "the chorus", "the EQ", "the reverb", "the delay", "the compressor",
};

} // namespace

TEST_CASE("Chain candidates: CPU", "[!benchmark][chain]")
{
    const auto input = sawInput(0.676f);
    const std::vector<float> silence(blockSize, 0.0f);
    Buffer buffer{2, blockSize};

    BENCHMARK("chain: the floor (refilling the buffer), stereo, x512")
    {
        fill(buffer, input);
        return buffer.channel(1)[blockSize - 1];
    };

    struct Row
    {
        std::string name;
        ch::Settings settings;
    };
    const ch::Settings defaults;
    const std::vector<Row> rows{
        {.name = "typed", .settings = defaults},
        {.name = "slots", .settings = {.structure = ch::Structure::slots}},
        {.name = "typed, constant latency", .settings = {.latency = ch::Latency::constant}},
    };
    for (const auto& row : rows)
    {
        ch::Chain chain{row.settings};
        ch::configureKnobs(chain);
        chain.prepare(spec);
        BENCHMARK("chain: every effect off, " + row.name + ", stereo, x512")
        {
            fill(buffer, input);
            chain.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    for (const auto& row : rows)
    {
        ch::Chain chain{row.settings};
        ch::allOn(chain);
        chain.prepare(spec);
        BENCHMARK("chain: every effect on, " + row.name + ", stereo, x512")
        {
            fill(buffer, input);
            chain.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    for (std::size_t e = 0; e < ch::numEffects; ++e)
    {
        ch::Chain chain;
        ch::configureKnobs(chain);
        chain.setEnabledImmediately(static_cast<ch::Effect>(e), true);
        chain.prepare(spec);
        BENCHMARK("chain: " + names[e] + " alone, stereo, x512")
        {
            fill(buffer, input);
            chain.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    for (const auto silenceRule : {ch::Silence::process, ch::Silence::skipAtRest})
    {
        ch::Chain chain{{.silence = silenceRule}};
        ch::allOn(chain);
        chain.reverb().setSizeImmediately(0.0f);
        chain.delay().setFeedbackImmediately(0.0f);
        chain.prepare(spec);
        // Silence until every effect is at rest.
        for (std::size_t b = 0; b < 1000 && !chain.isAtRest(); ++b)
        {
            fill(buffer, silence);
            chain.process(buffer.block());
        }
        BENCHMARK(std::string{"chain: every effect on, silence at rest, "} +
                  (silenceRule == ch::Silence::process ? "processed" : "skipped") + ", stereo, x512")
        {
            fill(buffer, silence);
            chain.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
}

TEST_CASE("Chain candidates: CPU of the oversampled domains", "[!benchmark][chain]")
{
    const auto input = sawInput(0.676f);
    Buffer buffer{2, blockSize};
    const std::vector<std::pair<std::string, ch::Domains>> rows{
        {"separate (4x, 2x, 2x)", ch::Domains::separate},
        {"the phaser and the chorus sharing 2x", ch::Domains::sharedPhaserChorus},
        {"all three sharing 4x", ch::Domains::sharedThree},
    };
    for (const auto& [name, d] : rows)
    {
        ch::Front front{d};
        ch::configureFrontKnobs(front);
        for (std::size_t i = 0; i < ch::numOversampled; ++i)
        {
            front.setEnabledImmediately(static_cast<ch::Effect>(i), true);
        }
        front.prepare(spec);
        BENCHMARK("chain: the first three, " + name + ", stereo, x512")
        {
            fill(buffer, input);
            front.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    for (const auto factor : {anoesis::dsp::OversamplingFactor::two, anoesis::dsp::OversamplingFactor::four})
    {
        anoesis::dsp::Oversampler oversampler{factor};
        oversampler.prepare(spec);
        BENCHMARK(std::string{"chain: one round trip at "} +
                  (factor == anoesis::dsp::OversamplingFactor::two ? "2x" : "4x") + ", stereo, x512")
        {
            fill(buffer, input);
            static_cast<void>(oversampler.upsample(buffer.block()));
            oversampler.downsample(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
}

TEST_CASE("Effects chain: CPU, the library beside the prototype's decided settings", "[!benchmark][chain]")
{
    namespace fx = anoesis::dsp::effects;
    const auto input = sawInput(0.676f);
    Buffer buffer{2, blockSize};
    {
        ch::Chain chain;
        ch::allOn(chain);
        chain.prepare(spec);
        BENCHMARK("chain: the prototype, decided, every effect on, stereo, x512")
        {
            fill(buffer, input);
            chain.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        // The library's MasterEffects with the same seven settings: the
        // prototype's Chain is the library's effects, so its knobs are set
        // on a Chain and copied effect by effect.
        ch::Chain knobs;
        ch::allOn(knobs);
        fx::MasterEffects m;
        m.get<fx::Distortion>() = knobs.distortion();
        m.get<fx::Phaser>() = knobs.phaser();
        m.get<fx::Chorus>() = knobs.chorus();
        m.get<fx::Equalizer>() = knobs.eq();
        m.get<fx::Reverb>() = knobs.reverb();
        m.get<fx::Delay>() = knobs.delay();
        m.get<fx::Compressor>() = knobs.compressor();
        m.prepare(spec);
        BENCHMARK("chain: the library, every effect on, stereo, x512")
        {
            fill(buffer, input);
            m.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        ch::Chain chain;
        chain.prepare(spec);
        BENCHMARK("chain: the prototype, decided, every effect off, stereo, x512")
        {
            fill(buffer, input);
            chain.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        fx::MasterEffects m;
        m.prepare(spec);
        BENCHMARK("chain: the library, every effect off, stereo, x512")
        {
            fill(buffer, input);
            m.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
}
