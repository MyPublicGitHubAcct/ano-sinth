// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Tests of the distortion's stage-1 candidates (M1.7 task 1;
// docs/dsp/distortion.md): each shape and law as defined, Dry/Wet's ends,
// silence, the on/off switch, the output against the host's block size,
// allocation and the lifecycle contract. The measurements that compare the
// candidates are in distortion_report.cpp.

#include "distortion_candidates.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/resampling/oversampler.hpp>

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/lifecycle.hpp>
#include <anoesis/test/signals.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

namespace dist = anoesis::test::distortion;
using anoesis::dsp::OversamplingFactor;
using anoesis::dsp::ProcessSpec;
using anoesis::test::bitIdentical;
using anoesis::test::Buffer;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using Catch::Matchers::WithinULP;

namespace
{

constexpr float rate = 48000.0f;

Buffer stereoSine(double hz, double amplitude, std::size_t n)
{
    Buffer b{2, n};
    const auto left = anoesis::test::sine(hz, rate, n, amplitude);
    const auto right = anoesis::test::sine(hz * 1.01, rate, n, amplitude * 0.9);
    std::ranges::copy(left, b.channel(0).begin());
    std::ranges::copy(right, b.channel(1).begin());
    return b;
}

/// Renders `input` through `d` in host blocks of `block` samples, the
/// switch toggled at `toggleAt` (if non-zero; the block split there) and the
/// Amount and Dry/Wet moved at `moveAt`.
Buffer render(dist::Distortion& d, const Buffer& input, std::size_t block, std::size_t toggleAt = 0,
              std::size_t moveAt = 0)
{
    Buffer out = input;
    auto const all = out.block();
    std::size_t at = 0;
    const auto n = out.numSamples();
    while (at < n)
    {
        auto end = std::min(n, at + block);
        for (const auto event : {toggleAt, moveAt})
        {
            if (event > at && event < end)
            {
                end = event;
            }
        }
        if (toggleAt != 0 && at == toggleAt)
        {
            d.setEnabled(!d.enabled());
        }
        if (moveAt != 0 && at == moveAt)
        {
            d.setAmount(7.5f);
            d.setDryWet(0.4f);
        }
        d.process(all.subBlock(at, end - at));
        at = end;
    }
    return out;
}

dist::Distortion prepared(dist::Type type, const dist::Settings& settings, float amount, float dryWet,
                          std::size_t maxBlock = 4096)
{
    dist::Distortion d{settings};
    d.setType(type);
    d.prepare({.sampleRate = rate, .maxBlockSize = maxBlock, .numChannels = 2});
    d.setAmountImmediately(amount);
    d.setDryWetImmediately(dryWet);
    return d;
}

/// The library's Oversampler's round trip of `input` at `factor`.
Buffer roundTrip(const Buffer& input, OversamplingFactor factor)
{
    anoesis::dsp::Oversampler o{factor};
    o.prepare({.sampleRate = rate, .maxBlockSize = 4096, .numChannels = 2});
    Buffer out = input;
    const auto inner = o.upsample(out.block());
    static_cast<void>(inner);
    o.downsample(out.block());
    return out;
}

/// A spread of settings: every value of every candidate axis appears at least
/// once.
std::vector<dist::Settings> settingsSpread()
{
    std::vector<dist::Settings> all;
    all.push_back({});
    for (const auto f : {OversamplingFactor::none, OversamplingFactor::two})
    {
        all.push_back({.factor = f});
    }
    all.push_back({.overdrive = dist::OverdriveShape::cubic, .driveLaw = dist::DriveLaw::linear});
    all.push_back({.overdrive = dist::OverdriveShape::asymmetric, .makeUp = dist::MakeUp::inverse});
    all.push_back({.fold = dist::FoldShape::sine, .makeUp = dist::MakeUp::squareRoot});
    all.push_back({.quantiser = dist::Quantiser::floor, .bitsLaw = dist::BitsLaw::integer});
    all.push_back({.quantiser = dist::Quantiser::midRise, .crushRate = dist::CrushRate::host});
    all.push_back({.holdClock = dist::HoldClock::hostSamples});
    all.push_back({.holdClock = dist::HoldClock::hostSamples, .crushRate = dist::CrushRate::host});
    all.push_back({.mixPlace = dist::MixPlace::hostUnaligned, .mixLaw = dist::MixLaw::equalPower});
    all.push_back({.mixPlace = dist::MixPlace::hostDelayed, .switching = dist::Switching::skip});
    all.push_back({.rampSeconds = 0.0f});
    return all;
}

} // namespace

TEST_CASE("Distortion candidates: the shapes", "[distortion]")
{
    SECTION("Overdrive: tanh is odd, the cubic reaches 1 at 1.5 and stays")
    {
        CHECK_THAT(dist::shapeOverdrive(dist::OverdriveShape::tanh, -0.7f),
                   WithinULP(-dist::shapeOverdrive(dist::OverdriveShape::tanh, 0.7f), 0));
        CHECK_THAT(dist::shapeOverdrive(dist::OverdriveShape::cubic, 1.5f), WithinULP(1.0f, 0));
        CHECK_THAT(dist::shapeOverdrive(dist::OverdriveShape::cubic, 30.0f), WithinULP(1.0f, 0));
        CHECK_THAT(dist::shapeOverdrive(dist::OverdriveShape::cubic, -30.0f), WithinULP(-1.0f, 0));
        // The asymmetric shape passes 0 at 0 and is steeper one way.
        CHECK_THAT(dist::shapeOverdrive(dist::OverdriveShape::asymmetric, 0.0f), WithinAbs(0.0, 1e-7));
        CHECK(std::fabs(dist::shapeOverdrive(dist::OverdriveShape::asymmetric, -2.0f)) >
              std::fabs(dist::shapeOverdrive(dist::OverdriveShape::asymmetric, 2.0f)));
    }
    SECTION("Foldback: the triangle reflects at +-1, the sine is its fundamental")
    {
        using enum dist::FoldShape;
        CHECK_THAT(dist::shapeFold(triangle, 0.0f), WithinAbs(0.0, 1e-7));
        CHECK_THAT(dist::shapeFold(triangle, 0.5f), WithinAbs(0.5, 1e-6));
        CHECK_THAT(dist::shapeFold(triangle, 1.0f), WithinAbs(1.0, 1e-6));
        CHECK_THAT(dist::shapeFold(triangle, 1.5f), WithinAbs(0.5, 1e-6));
        CHECK_THAT(dist::shapeFold(triangle, 2.0f), WithinAbs(0.0, 1e-6));
        CHECK_THAT(dist::shapeFold(triangle, 3.0f), WithinAbs(-1.0, 1e-6));
        CHECK_THAT(dist::shapeFold(triangle, -1.5f), WithinAbs(-0.5, 1e-6));
        CHECK_THAT(dist::shapeFold(triangle, 41.0f), WithinAbs(1.0, 1e-5));
        CHECK_THAT(dist::shapeFold(sine, 1.0f), WithinAbs(1.0, 1e-6));
        CHECK_THAT(dist::shapeFold(sine, 2.0f), WithinAbs(0.0, 1e-6));
    }
    SECTION("Clip: hard at +-1")
    {
        CHECK_THAT(dist::shapeClip(0.3f), WithinULP(0.3f, 0));
        CHECK_THAT(dist::shapeClip(1.7f), WithinULP(1.0f, 0));
        CHECK_THAT(dist::shapeClip(-9.0f), WithinULP(-1.0f, 0));
    }
    SECTION("Bitcrush: the three quantisers")
    {
        using enum dist::Quantiser;
        constexpr float levels = 4.0f; // 3 bits: steps of 1/4
        CHECK_THAT(dist::quantise(midTread, 0.0f, levels), WithinULP(0.0f, 0));
        CHECK_THAT(dist::quantise(midTread, 0.13f, levels), WithinULP(0.25f, 0));
        CHECK_THAT(dist::quantise(midTread, -0.13f, levels), WithinULP(-0.25f, 0));
        CHECK_THAT(dist::quantise(floor, -0.01f, levels), WithinULP(-0.25f, 0));
        CHECK_THAT(dist::quantise(floor, 0.24f, levels), WithinULP(0.0f, 0));
        CHECK_THAT(dist::quantise(midRise, 0.0f, levels), WithinULP(0.125f, 0));
        CHECK_THAT(dist::quantise(midRise, -0.01f, levels), WithinULP(-0.125f, 0));
    }
}

TEST_CASE("Distortion candidates: the Amount laws", "[distortion]")
{
    for (const auto law : {dist::DriveLaw::decibels, dist::DriveLaw::linear})
    {
        CHECK_THAT(dist::driveGain(law, 0.0f), WithinULP(1.0f, 0));
        CHECK_THAT(dist::driveGain(law, 10.0f), WithinRel(std::pow(10.0, dist::maxDriveDb / 20.0), 1e-5));
    }
    // The decibel law is half-way in dB at Amount 5, the linear law half-way in gain.
    CHECK_THAT(dist::driveGain(dist::DriveLaw::decibels, 5.0f),
               WithinRel(std::pow(10.0, dist::maxDriveDb / 40.0), 1e-5));
    CHECK_THAT(dist::driveGain(dist::DriveLaw::linear, 5.0f),
               WithinRel(0.5 * (1.0 + std::pow(10.0, dist::maxDriveDb / 20.0)), 1e-5));

    CHECK_THAT(dist::crushBits(dist::BitsLaw::continuous, 0.0f), WithinULP(16.0f, 0));
    CHECK_THAT(dist::crushBits(dist::BitsLaw::continuous, 10.0f), WithinULP(1.0f, 0));
    CHECK_THAT(dist::crushBits(dist::BitsLaw::continuous, 8.6f), WithinRel(3.1f, 1e-5f));
    CHECK_THAT(dist::crushBits(dist::BitsLaw::integer, 8.6f), WithinULP(3.0f, 0));

    CHECK_THAT(dist::holdSeconds(0.0f), WithinULP(0.0f, 0));
    CHECK_THAT(dist::holdSeconds(10.0f), WithinRel(255.0 / 48000.0, 1e-5));
    CHECK(dist::holdHostSamples(0.0f) == 1);
    CHECK(dist::holdHostSamples(10.0f) == 256);
}

TEST_CASE("Distortion candidates: Dry/Wet's ends", "[distortion]")
{
    const auto input = stereoSine(440.0, 0.5, 2048);
    const dist::Settings defaults;

    SECTION("Dry/Wet 0 mixed at the host rate is the input to the bit")
    {
        for (const auto place : {dist::MixPlace::hostUnaligned, dist::MixPlace::hostDelayed})
        {
            if (place == dist::MixPlace::hostDelayed)
            {
                continue; // delayed: the dry is the input 4 samples late (next section)
            }
            auto d = prepared(dist::Type::clip, {.mixPlace = place}, 10.0f, 0.0f);
            CHECK(bitIdentical(render(d, input, 512), input));
        }
    }
    SECTION("Dry/Wet 0 delayed is the input delayed by the rounded latency")
    {
        auto d = prepared(dist::Type::clip, {.mixPlace = dist::MixPlace::hostDelayed}, 10.0f, 0.0f);
        const auto out = render(d, input, 512);
        REQUIRE(d.dryDelaySamples() == 4);
        for (std::size_t c = 0; c < 2; ++c)
        {
            for (std::size_t i = 0; i < 4; ++i)
            {
                CHECK_THAT(out.channel(c)[i], WithinULP(0.0f, 0));
            }
            for (std::size_t i = 4; i < 2048; ++i)
            {
                REQUIRE_THAT(out.channel(c)[i], WithinULP(input.channel(c)[i - 4], 0));
            }
        }
    }
    SECTION("Dry/Wet 0 mixed inside is the oversampler's round trip to the bit")
    {
        for (const auto f : {OversamplingFactor::none, OversamplingFactor::two, OversamplingFactor::four})
        {
            auto d = prepared(dist::Type::foldback, {.factor = f}, 10.0f, 0.0f);
            CHECK(bitIdentical(render(d, input, 512), roundTrip(input, f)));
        }
    }
    SECTION("Clip at Amount 0 under full scale is the round trip to the bit")
    {
        auto d = prepared(dist::Type::clip, defaults, 0.0f, 1.0f);
        CHECK(bitIdentical(render(d, input, 512), roundTrip(input, OversamplingFactor::four)));
    }
    SECTION("Decimate and Bitcrush at Amount 0 inside: the round trip, Bitcrush to 16 bits")
    {
        auto dec = prepared(dist::Type::decimate, defaults, 0.0f, 1.0f);
        CHECK(bitIdentical(render(dec, input, 512), roundTrip(input, OversamplingFactor::four)));

        auto crush = prepared(dist::Type::bitcrush, defaults, 0.0f, 1.0f);
        const auto out = render(crush, input, 512);
        const auto expected = roundTrip(input, OversamplingFactor::four);
        double worst = 0.0;
        for (std::size_t c = 0; c < 2; ++c)
        {
            for (std::size_t i = 0; i < 2048; ++i)
            {
                worst = std::max(worst, std::fabs(static_cast<double>(out.channel(c)[i]) - expected.channel(c)[i]));
            }
        }
        // Quantised to steps of 2^-15 inside, then the decimation filter: within a step.
        CHECK(worst < 1.0 / 32768.0);
        CHECK(worst > 0.0);
    }
}

TEST_CASE("Distortion candidates: silence in, silence out", "[distortion]")
{
    const Buffer silence{2, 4096};
    for (const auto& settings : settingsSpread())
    {
        for (const auto type : dist::allTypes)
        {
            auto d = prepared(type, settings, 6.0f, 1.0f);
            const auto out = render(d, silence, 512);
            const bool expectBuzz = type == dist::Type::bitcrush && settings.quantiser == dist::Quantiser::midRise;
            float peak = 0.0f;
            for (std::size_t c = 0; c < 2; ++c)
            {
                for (const auto x : out.channel(c))
                {
                    peak = std::max(peak, std::fabs(x));
                }
            }
            INFO("type " << static_cast<int>(type));
            if (expectBuzz)
            {
                CHECK(peak > 0.0f); // mid-rise has no zero level: silence becomes DC
            }
            else
            {
                CHECK_THAT(peak, WithinULP(0.0f, 0));
            }
        }
    }
}

TEST_CASE("Distortion candidates: Bitcrush's DC on a sine", "[distortion]")
{
    // The v1.20 fix ("Fixed DC offset in bitcrush distortion"): truncation
    // (floor) puts half a step of DC under any signal; mid-tread doesn't.
    const auto input = stereoSine(441.0, 0.5, 48000);
    const auto dcOf = [&](dist::Quantiser q)
    {
        auto d = prepared(dist::Type::bitcrush, {.quantiser = q, .crushRate = dist::CrushRate::host}, 8.0f, 1.0f, 512);
        const auto out = render(d, input, 512);
        double sum = 0.0;
        for (const auto x : out.channel(0))
        {
            sum += x;
        }
        return sum / static_cast<double>(out.numSamples());
    };
    const double step =
        1.0 / std::pow(2.0, static_cast<double>(dist::crushBits(dist::BitsLaw::continuous, 8.0f)) - 1.0);
    CHECK(std::fabs(dcOf(dist::Quantiser::midTread)) < 0.01 * step);
    CHECK_THAT(dcOf(dist::Quantiser::floor), WithinRel(-0.5 * step, 0.05));
}

TEST_CASE("Distortion candidates: the switch", "[distortion]")
{
    const auto input = stereoSine(220.0, 0.5, 8192);
    SECTION("Off, it is the input to the bit and its state is reset")
    {
        for (const auto switching : {dist::Switching::skip, dist::Switching::crossfade})
        {
            auto d = prepared(dist::Type::overdrive, {.switching = switching}, 5.0f, 1.0f);
            d.setEnabledImmediately(false);
            CHECK(bitIdentical(render(d, input, 512), input));
        }
    }
    SECTION("Skip: switching on renders as a fresh processor from that sample")
    {
        auto d = prepared(dist::Type::overdrive, {.switching = dist::Switching::skip}, 5.0f, 1.0f);
        d.setEnabledImmediately(false);
        const auto out = render(d, input, 512, 3000);

        auto fresh = prepared(dist::Type::overdrive, {.switching = dist::Switching::skip}, 5.0f, 1.0f);
        Buffer tail{2, 8192 - 3000};
        for (std::size_t c = 0; c < 2; ++c)
        {
            std::copy(input.channel(c).begin() + 3000, input.channel(c).end(), tail.channel(c).begin());
        }
        const auto expected = render(fresh, tail, 512);
        for (std::size_t c = 0; c < 2; ++c)
        {
            for (std::size_t i = 0; i < 3000; ++i)
            {
                REQUIRE_THAT(out.channel(c)[i], WithinULP(input.channel(c)[i], 0));
            }
            for (std::size_t i = 3000; i < 8192; ++i)
            {
                REQUIRE_THAT(out.channel(c)[i], WithinULP(expected.channel(c)[i - 3000], 0));
            }
        }
    }
    SECTION("Crossfade: switched off, the input to the bit once the fade is done")
    {
        auto d = prepared(dist::Type::overdrive, {.switching = dist::Switching::crossfade}, 5.0f, 1.0f);
        const auto out = render(d, input, 512, 2000);
        const std::size_t fadeEnd = 2000 + static_cast<std::size_t>(0.01f * rate);
        for (std::size_t c = 0; c < 2; ++c)
        {
            CHECK(std::fabs(out.channel(c)[2000] - input.channel(c)[2000]) > 1e-3f); // still mostly wet
            for (std::size_t i = fadeEnd; i < 8192; ++i)
            {
                REQUIRE_THAT(out.channel(c)[i], WithinULP(input.channel(c)[i], 0));
            }
        }
    }
}

TEST_CASE("Distortion candidates: the output doesn't depend on the host's blocks", "[distortion]")
{
    const auto input = stereoSine(330.0, 0.8, 9000);
    for (const auto& settings : settingsSpread())
    {
        for (const auto type : dist::allTypes)
        {
            auto reference = prepared(type, settings, 2.0f, 0.7f);
            const auto expected = render(reference, input, 4096, 5000, 1234);
            for (const std::size_t block : {std::size_t{1}, std::size_t{37}})
            {
                auto d = prepared(type, settings, 2.0f, 0.7f);
                INFO("type " << static_cast<int>(type) << ", block " << block);
                CHECK(bitIdentical(render(d, input, block, 5000, 1234), expected));
            }
        }
    }
}

TEST_CASE("Distortion candidates: process doesn't allocate", "[distortion]")
{
    for (const auto& settings : settingsSpread())
    {
        for (const auto type : dist::allTypes)
        {
            auto d = prepared(type, settings, 4.0f, 0.5f, 512);
            Buffer buffer = stereoSine(110.0, 0.9, 512);
            std::size_t count = 0;
            {
                const anoesis::test::AllocationCounter counter;
                d.process(buffer.block());
                d.setAmount(9.0f);
                d.setDryWet(1.0f);
                d.setEnabled(false);
                d.process(buffer.block());
                d.setEnabled(true);
                d.process(buffer.block());
                count = counter.count();
            }
            CHECK(count == 0);
        }
    }
}

TEST_CASE("Distortion candidates: the lifecycle contract", "[distortion]")
{
    const ProcessSpec spec{.sampleRate = rate, .maxBlockSize = 256, .numChannels = 2};
    for (const auto& settings : settingsSpread())
    {
        for (const auto type : dist::allTypes)
        {
            const auto make = [&]
            {
                dist::Distortion d{settings};
                d.setType(type);
                d.setAmountImmediately(5.0f);
                d.setDryWetImmediately(0.8f);
                return d;
            };
            CHECK(anoesis::test::checkLifecycleContract(make, spec, 3000).passed());
        }
    }
}
