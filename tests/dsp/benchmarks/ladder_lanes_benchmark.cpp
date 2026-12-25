// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// CPU of the lane-solve candidates (ladder_lanes_candidates.hpp,
// docs/performance/filter-simd.md) against LadderFilter today: a voice's
// two stereo filters on the pad's input for a host block of 512 at the 2x
// real-time default (1,024 samples at 96 kHz), in each layout, backend and
// convergence, Warm on and off; a mono voice (two lanes filled); one mono
// filter (one lane), with and without the scalar solve for a lone channel;
// and 16 voices, the engine's pad. Each also as built: dsp::processFilters()
// (stage 2, the voice layout, native, masked). Tagged
// [!benchmark][ladder-lanes]: run with tools/bench.sh "[ladder-lanes]" in
// relwithdebinfo.

#include "../filters/ladder_lanes_candidates.hpp"

#include <anoesis/dsp/filters/ladder_filter.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace
{

namespace dsp = anoesis::dsp;
namespace test = anoesis::test;
namespace ll = anoesis::test::ladder_lanes;

constexpr double rate = 96000.0;
constexpr std::size_t blockSize = 1024; // 512 at 48 kHz, 2x

/// The pad's four filter inputs: A L, A R, B L, B R.
std::array<std::vector<float>, 4> padInputs()
{
    return {
        ll::unisonSaws(blockSize, rate, 130.81, 8, 0.3, 1.0f, 1),
        ll::unisonSaws(blockSize, rate, 130.81, 8, 0.3, 1.0f, 2),
        ll::unisonSaws(blockSize, rate, 196.0, 8, 0.25, 1.0f, 3),
        ll::unisonSaws(blockSize, rate, 196.0, 8, 0.25, 1.0f, 4),
    };
}

template <typename F>
void configure(std::size_t f, F& filter, bool warm)
{
    filter.setCutoff(f == 0 ? 9354.0f : 13228.0f);
    filter.setResonance(f == 0 ? 1.8f : 1.2f);
    filter.setWarm(warm);
}

/// Copies the inputs into a filter's buffer (channels of filter f).
void fill(test::Buffer& buffer, const std::array<std::vector<float>, 4>& in, std::size_t f)
{
    for (std::size_t ch = 0; ch < buffer.numChannels(); ++ch)
    {
        std::ranges::copy(in[(2 * f) + ch], buffer.channel(ch).begin());
    }
}

std::array<dsp::LadderFilter, 2> today(std::size_t channels, bool warm)
{
    std::array<dsp::LadderFilter, 2> filters{};
    for (std::size_t f = 0; f < 2; ++f)
    {
        configure(f, filters[f], warm);
        filters[f].prepare(
            {.sampleRate = static_cast<float>(rate), .maxBlockSize = blockSize, .numChannels = channels});
    }
    return filters;
}

ll::LadderPair candidate(ll::Settings settings, std::size_t channels, bool warm)
{
    ll::LadderPair pair{settings};
    for (std::size_t f = 0; f < 2; ++f)
    {
        configure(f, pair.filter(f), warm);
    }
    pair.prepare({.sampleRate = static_cast<float>(rate), .maxBlockSize = blockSize, .numChannels = channels});
    return pair;
}

struct Candidate
{
    std::string_view name;
    ll::Settings settings;
};

} // namespace

TEST_CASE("Ladder lanes: CPU", "[!benchmark][ladder-lanes]")
{
    const auto in = padInputs();

    for (const bool warm : {true, false})
    {
        const std::string tag = warm ? ", Warm on" : ", Warm off";
        std::array<test::Buffer, 2> buffers{test::Buffer{2, blockSize}, test::Buffer{2, blockSize}};

        auto filters = today(2, warm);
        BENCHMARK("lanes: a voice's 2 stereo filters, LadderFilter today" + tag + ", x1024")
        {
            for (std::size_t f = 0; f < 2; ++f)
            {
                fill(buffers[f], in, f);
                filters[f].process(buffers[f].block());
            }
            return buffers[1].channel(1)[blockSize - 1];
        };

        auto built = today(2, warm);
        BENCHMARK("lanes: a voice's 2 stereo filters, processFilters() as built" + tag + ", x1024")
        {
            fill(buffers[0], in, 0);
            fill(buffers[1], in, 1);
            const auto a = buffers[0].block();
            const auto b = buffers[1].block();
            dsp::processFilters(built[0], &a, built[1], &b);
            return buffers[1].channel(1)[blockSize - 1];
        };

        const std::array candidates{
            Candidate{.name = "voice, native, masked", .settings = {}},
            Candidate{.name = "voice, native, unmasked", .settings = {.convergence = ll::Convergence::unmasked}},
            Candidate{.name = "voice, portable, masked", .settings = {.backend = ll::Backend::portable}},
            Candidate{.name = "stereo, native, masked", .settings = {.layout = ll::Layout::stereo}},
            Candidate{.name = "scalar (the prototype's own)", .settings = {.layout = ll::Layout::scalar}},
        };
        for (const auto& c : candidates)
        {
            if (!warm && c.settings.convergence == ll::Convergence::unmasked)
            {
                continue;
            }
            auto pair = candidate(c.settings, 2, warm);
            BENCHMARK("lanes: a voice's 2 stereo filters, " + std::string{c.name} + tag + ", x1024")
            {
                fill(buffers[0], in, 0);
                fill(buffers[1], in, 1);
                const auto a = buffers[0].block();
                const auto b = buffers[1].block();
                pair.process(&a, &b);
                return buffers[1].channel(1)[blockSize - 1];
            };
        }
    }

    // A mono voice: both filters, one channel each (two lanes of four).
    {
        std::array<test::Buffer, 2> buffers{test::Buffer{1, blockSize}, test::Buffer{1, blockSize}};
        auto filters = today(1, true);
        BENCHMARK("lanes: a mono voice's 2 filters, LadderFilter today, x1024")
        {
            for (std::size_t f = 0; f < 2; ++f)
            {
                fill(buffers[f], in, f);
                filters[f].process(buffers[f].block());
            }
            return buffers[1].channel(0)[blockSize - 1];
        };
        auto built = today(1, true);
        BENCHMARK("lanes: a mono voice's 2 filters, processFilters() as built, x1024")
        {
            fill(buffers[0], in, 0);
            fill(buffers[1], in, 1);
            const auto a = buffers[0].block();
            const auto b = buffers[1].block();
            dsp::processFilters(built[0], &a, built[1], &b);
            return buffers[1].channel(0)[blockSize - 1];
        };
        auto pair = candidate({}, 1, true);
        BENCHMARK("lanes: a mono voice's 2 filters, voice, native, masked, x1024")
        {
            fill(buffers[0], in, 0);
            fill(buffers[1], in, 1);
            const auto a = buffers[0].block();
            const auto b = buffers[1].block();
            pair.process(&a, &b);
            return buffers[1].channel(0)[blockSize - 1];
        };
    }

    // One mono filter (one lane): the lanes anyway, or the scalar solve.
    {
        test::Buffer buffer{1, blockSize};
        auto filters = today(1, true);
        BENCHMARK("lanes: one mono filter, LadderFilter today, x1024")
        {
            fill(buffer, in, 0);
            filters[0].process(buffer.block());
            return buffer.channel(0)[blockSize - 1];
        };
        auto built = today(1, true);
        BENCHMARK("lanes: one mono filter, processFilters() as built, x1024")
        {
            fill(buffer, in, 0);
            const auto a = buffer.block();
            dsp::processFilters(built[0], &a, built[1], nullptr);
            return buffer.channel(0)[blockSize - 1];
        };
        // One stereo filter: two lanes.
        test::Buffer stereo{2, blockSize};
        auto oneStereo = today(2, true);
        BENCHMARK("lanes: one stereo filter, LadderFilter today, x1024")
        {
            fill(stereo, in, 0);
            oneStereo[0].process(stereo.block());
            return stereo.channel(1)[blockSize - 1];
        };
        auto builtStereo = today(2, true);
        BENCHMARK("lanes: one stereo filter, processFilters() as built, x1024")
        {
            fill(stereo, in, 0);
            const auto a = stereo.block();
            dsp::processFilters(builtStereo[0], &a, builtStereo[1], nullptr);
            return stereo.channel(1)[blockSize - 1];
        };
        for (const std::size_t minLanes : {std::size_t{1}, std::size_t{2}})
        {
            auto pair = candidate({.minLanes = minLanes}, 1, true);
            BENCHMARK("lanes: one mono filter, voice, native, masked, minLanes " + std::to_string(minLanes) + ", x1024")
            {
                fill(buffer, in, 0);
                const auto a = buffer.block();
                pair.process(&a, nullptr);
                return buffer.channel(0)[blockSize - 1];
            };
        }
    }

    // 16 voices: the engine's pad filters for one host block.
    {
        constexpr std::size_t voiceCount = 16;
        std::array<test::Buffer, 2> buffers{test::Buffer{2, blockSize}, test::Buffer{2, blockSize}};
        std::vector<std::array<dsp::LadderFilter, 2>> voices;
        voices.reserve(voiceCount);
        for (std::size_t v = 0; v < voiceCount; ++v)
        {
            voices.push_back(today(2, true));
        }
        BENCHMARK("lanes: 16 voices x 2 stereo filters, LadderFilter today, x1024")
        {
            for (auto& v : voices)
            {
                for (std::size_t f = 0; f < 2; ++f)
                {
                    fill(buffers[f], in, f);
                    v[f].process(buffers[f].block());
                }
            }
            return buffers[1].channel(1)[blockSize - 1];
        };
        std::vector<std::array<dsp::LadderFilter, 2>> built;
        built.reserve(voiceCount);
        for (std::size_t v = 0; v < voiceCount; ++v)
        {
            built.push_back(today(2, true));
        }
        BENCHMARK("lanes: 16 voices x 2 stereo filters, processFilters() as built, x1024")
        {
            for (auto& v : built)
            {
                fill(buffers[0], in, 0);
                fill(buffers[1], in, 1);
                const auto a = buffers[0].block();
                const auto b = buffers[1].block();
                dsp::processFilters(v[0], &a, v[1], &b);
            }
            return buffers[1].channel(1)[blockSize - 1];
        };
        std::vector<ll::LadderPair> pairs;
        pairs.reserve(voiceCount);
        for (std::size_t v = 0; v < voiceCount; ++v)
        {
            pairs.push_back(candidate({}, 2, true));
        }
        BENCHMARK("lanes: 16 voices x 2 stereo filters, voice, native, masked, x1024")
        {
            for (auto& p : pairs)
            {
                fill(buffers[0], in, 0);
                fill(buffers[1], in, 1);
                const auto a = buffers[0].block();
                const auto b = buffers[1].block();
                p.process(&a, &b);
            }
            return buffers[1].channel(1)[blockSize - 1];
        };
    }
}
