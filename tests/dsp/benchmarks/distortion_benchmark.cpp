// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// CPU cost of the distortion's stage-1 candidates (M1.7 task 1;
// docs/dsp/distortion.md): a stereo 512-sample block at 48 kHz, a 110 Hz saw
// at full scale, Amount 5, wet. Each type at 4x (the default settings); the
// other shapes; 2x and 1x; the crushers at the host rate; the mix at the host
// rate; an Amount ramp in progress; and switched off (skip, and a finished
// crossfade). The Oversampler's round trip alone is the floor. Tagged
// [!benchmark][distortion]: run with tools/bench.sh "[distortion]" in
// relwithdebinfo. Stage 2 adds the library's Distortion (each type at 4x, and
// off) beside them. Results: docs/dsp/distortion.md, docs/performance/baselines.md

#include "../effects/distortion_candidates.hpp"

#include <anoesis/dsp/effects/distortion.hpp>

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

namespace dist = anoesis::test::distortion;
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

dist::Distortion prepared(dist::Type type, const dist::Settings& s)
{
    dist::Distortion d{s};
    d.setType(type);
    d.prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
    d.setAmountImmediately(5.0f);
    d.setDryWetImmediately(1.0f);
    return d;
}

} // namespace

TEST_CASE("Distortion candidates: CPU", "[!benchmark][distortion]")
{
    const auto input = sawInput();
    Buffer buffer{2, blockSize};

    {
        Oversampler o{OversamplingFactor::four};
        o.prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
        BENCHMARK("distortion: the Oversampler's 4x round trip alone, stereo, x512")
        {
            fill(buffer, input);
            static_cast<void>(o.upsample(buffer.block()));
            o.downsample(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }

    std::vector<std::pair<std::string, std::pair<dist::Type, dist::Settings>>> rows;
    rows.reserve(dist::allTypes.size());
    for (const auto type : dist::allTypes)
    {
        rows.push_back({std::string{dist::typeNames[static_cast<std::size_t>(type)]} + ", 4x", {type, {}}});
    }
    rows.push_back({"Overdrive cubic, 4x", {dist::Type::overdrive, {.overdrive = dist::OverdriveShape::cubic}}});
    rows.push_back(
        {"Overdrive asymmetric, 4x", {dist::Type::overdrive, {.overdrive = dist::OverdriveShape::asymmetric}}});
    rows.push_back({"Foldback sine, 4x", {dist::Type::foldback, {.fold = dist::FoldShape::sine}}});
    rows.push_back({"Overdrive, 2x", {dist::Type::overdrive, {.factor = OversamplingFactor::two}}});
    rows.push_back({"Overdrive, 1x", {dist::Type::overdrive, {.factor = OversamplingFactor::none}}});
    rows.push_back({"Decimate at the host rate", {dist::Type::decimate, {.crushRate = dist::CrushRate::host}}});
    rows.push_back({"Bitcrush at the host rate", {dist::Type::bitcrush, {.crushRate = dist::CrushRate::host}}});
    rows.push_back({"Overdrive, mixed at the host rate (delayed)",
                    {dist::Type::overdrive, {.mixPlace = dist::MixPlace::hostDelayed}}});
    rows.push_back({"Overdrive, equal-power mix", {dist::Type::overdrive, {.mixLaw = dist::MixLaw::equalPower}}});

    for (const auto& [name, setup] : rows)
    {
        auto d = prepared(setup.first, setup.second);
        BENCHMARK("distortion: " + name + ", stereo, x512")
        {
            fill(buffer, input);
            d.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }

    {
        auto d = prepared(dist::Type::overdrive, {});
        bool high = false;
        BENCHMARK("distortion: Overdrive, 4x, an Amount ramp every block, stereo, x512")
        {
            high = !high;
            d.setAmount(high ? 8.0f : 2.0f);
            fill(buffer, input);
            d.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    for (const auto sw : {dist::Switching::skip, dist::Switching::crossfade})
    {
        auto d = prepared(dist::Type::overdrive, {.switching = sw});
        d.setEnabledImmediately(false);
        BENCHMARK(std::string{"distortion: off ("} + (sw == dist::Switching::skip ? "skip" : "crossfade done") +
                  "), stereo, x512")
        {
            fill(buffer, input);
            d.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }

    for (const auto& entry : anoesis::dsp::effects::distortionTypeEntries)
    {
        anoesis::dsp::effects::Distortion d;
        d.setType(entry.id);
        d.prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
        d.setAmountImmediately(5.0f);
        d.setDryWetImmediately(1.0f);
        BENCHMARK(std::string{"distortion: the library's "} + entry.row.key + ", 4x, stereo, x512")
        {
            fill(buffer, input);
            d.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
    {
        anoesis::dsp::effects::Distortion d;
        d.prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
        d.setEnabledImmediately(false);
        BENCHMARK("distortion: the library's, off, stereo, x512")
        {
            fill(buffer, input);
            d.process(buffer.block());
            return buffer.channel(1)[blockSize - 1];
        };
    }
}
