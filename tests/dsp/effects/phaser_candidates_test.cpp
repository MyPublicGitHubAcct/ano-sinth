// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Tests of the phaser's stage-1 candidates (M1.7 task 2;
// docs/dsp/phaser.md): each law as defined, the chain an allpass, Dry/Wet's
// ends, the middle notch, the feedback loop's two forms, stability at the
// extremes, silence, mono and width, the on/off switch, the output against
// the host's block size, allocation and the lifecycle contract. The
// measurements that compare the candidates are in phaser_report.cpp.

#include "phaser_candidates.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/math/random.hpp>
#include <anoesis/dsp/resampling/oversampler.hpp>

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/lifecycle.hpp>
#include <anoesis/test/measure.hpp>
#include <anoesis/test/signals.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <vector>

namespace ph = anoesis::test::phaser;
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

Buffer stereoNoise(std::size_t n, float amplitude, std::uint64_t seed)
{
    Buffer b{2, n};
    anoesis::dsp::Random random{seed};
    for (std::size_t c = 0; c < 2; ++c)
    {
        for (auto& v : b.channel(c))
        {
            v = amplitude * random.nextBipolar();
        }
    }
    return b;
}

struct Knobs
{
    float center = 5.0f;
    float spread = 0.0f;
    float offset = 0.0f;
    float width = 1.0f;
    float feedback = 0.0f;
    float dryWet = 0.5f;
    float lfoGain = 0.0f;
    float lfoHz = 0.5f;
};

ph::Phaser prepared(const ph::Settings& settings, const Knobs& k, std::size_t maxBlock = 4096)
{
    ph::Phaser p{settings};
    p.setCenterImmediately(k.center);
    p.setSpreadImmediately(k.spread);
    p.setOffsetImmediately(k.offset);
    p.setWidthImmediately(k.width);
    p.setFeedbackImmediately(k.feedback);
    p.setDryWetImmediately(k.dryWet);
    p.setLfoGain(k.lfoGain);
    p.setLfoRateHz(k.lfoHz);
    p.prepare({.sampleRate = rate, .maxBlockSize = maxBlock, .numChannels = 2});
    return p;
}

/// Renders `input` through `p` in host blocks of `block` samples, the switch
/// toggled at `toggleAt` (if non-zero) and every knob moved at `moveAt`.
Buffer render(ph::Phaser& p, const Buffer& input, std::size_t block, std::size_t toggleAt = 0, std::size_t moveAt = 0)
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
            p.setEnabled(!p.enabled());
        }
        if (moveAt != 0 && at == moveAt)
        {
            p.setCenter(8.0f);
            p.setSpread(6.0f);
            p.setOffset(-4.0f);
            p.setWidth(0.3f);
            p.setFeedback(0.8f);
            p.setDryWet(0.9f);
            p.setLfoGain(7.0f);
        }
        p.process(all.subBlock(at, end - at));
        at = end;
    }
    return out;
}

/// The mono process `p` is (the left channel, the input on both), for the
/// response measurements.
anoesis::test::MonoProcess monoProcess(const ph::Settings& settings, const Knobs& k)
{
    return [settings, k](std::span<const float> x)
    {
        auto p = prepared(settings, k);
        Buffer b{2, x.size()};
        std::ranges::copy(x, b.channel(0).begin());
        std::ranges::copy(x, b.channel(1).begin());
        anoesis::dsp::processInChunks(p, b.block(), 4096);
        return std::vector<float>(b.channel(0).begin(), b.channel(0).end());
    };
}

/// A spread of settings: every value of every candidate axis appears at least
/// once.
std::vector<ph::Settings> settingsSpread()
{
    std::vector<ph::Settings> all;
    all.push_back({});
    all.push_back({.factor = OversamplingFactor::none, .order = ph::StageOrder::second});
    all.push_back({.warp = ph::Warp::linear, .update = ph::Update::innerSample});
    all.push_back({.warp = ph::Warp::tan, .update = ph::Update::grid});
    all.push_back({.update = ph::Update::grid, .loop = ph::Loop::unitDelay});
    all.push_back({.compensation = ph::Compensation::peak, .loopHighpassHz = 0.0f});
    all.push_back({.compensation = ph::Compensation::power, .mixLaw = ph::MixLaw::depth});
    all.push_back({.widthPlace = ph::WidthPlace::output, .offsetSplit = ph::OffsetSplit::right});
    all.push_back({.lfoWaveform = anoesis::dsp::LfoWaveform::triangle, .switching = ph::Switching::skip});
    all.push_back({.rampSeconds = 0.0f, .flushStates = false});
    return all;
}

} // namespace

TEST_CASE("Phaser candidates: the laws", "[phaser]")
{
    SECTION("CenterFreq spans 20 Hz to 20 kHz, exponentially")
    {
        CHECK_THAT(std::exp2(ph::centerLog2(0.0f)), WithinRel(20.0f, 1e-6f));
        CHECK_THAT(std::exp2(ph::centerLog2(10.0f)), WithinRel(20000.0f, 1e-5f));
        CHECK_THAT(std::exp2(ph::centerLog2(ph::centerUnitsFor(1000.0))), WithinRel(1000.0f, 1e-5f));
    }
    SECTION("Spread spaces the stages evenly in octaves about the centre")
    {
        for (const float s : {0.0f, 2.5f, 10.0f})
        {
            for (std::size_t k = 0; k < ph::numStages; ++k)
            {
                CHECK_THAT(ph::stageOctaves(k, s) + ph::stageOctaves(ph::numStages - 1 - k, s), WithinAbs(0.0f, 1e-6f));
            }
            CHECK_THAT(ph::stageOctaves(1, s) - ph::stageOctaves(0, s), WithinAbs(s * ph::spreadOctavesPerUnit, 1e-6f));
        }
    }
    SECTION("LR Offset puts the channels' centres apart by 0.1 octaves per unit")
    {
        for (const auto split : {ph::OffsetSplit::symmetric, ph::OffsetSplit::right})
        {
            CHECK_THAT(ph::channelOctaves(split, 1, 6.0f) - ph::channelOctaves(split, 0, 6.0f), WithinAbs(0.6f, 1e-6f));
        }
        CHECK_THAT(ph::channelOctaves(ph::OffsetSplit::symmetric, 0, 6.0f), WithinAbs(-0.3f, 1e-6f));
        CHECK_THAT(ph::channelOctaves(ph::OffsetSplit::right, 0, 6.0f), WithinULP(0.0f, 0));
    }
    SECTION("The compensations")
    {
        CHECK_THAT(ph::compensationGain(ph::Compensation::none, 0.9f), WithinULP(1.0f, 0));
        CHECK_THAT(ph::compensationGain(ph::Compensation::peak, 0.9f), WithinRel(0.1f, 1e-5f));
        CHECK_THAT(ph::compensationGain(ph::Compensation::power, 0.9f), WithinRel(std::sqrt(0.19f), 1e-6f));
    }
    SECTION("The integrator's gain: prewarped or not, clamped below Nyquist")
    {
        CHECK_THAT(ph::integratorGain(ph::Warp::tan, 1000.0f, 96000.0f),
                   WithinRel(std::tan(std::numbers::pi_v<float> * 1000.0f / 96000.0f), 1e-6f));
        CHECK_THAT(ph::integratorGain(ph::Warp::linear, 1000.0f, 96000.0f),
                   WithinRel(std::numbers::pi_v<float> * 1000.0f / 96000.0f, 1e-6f));
        CHECK(std::isfinite(ph::integratorGain(ph::Warp::tan, 1e9f, 96000.0f)));
        CHECK_THAT(ph::integratorGain(ph::Warp::tan, 0.0f, 96000.0f),
                   WithinRel(ph::integratorGain(ph::Warp::tan, ph::lowestStageHz, 96000.0f), 1e-6f));
    }
}

TEST_CASE("Phaser candidates: the chain is an allpass, Dry/Wet 0 the round trip", "[phaser]")
{
    SECTION("Wet alone, no feedback: flat within 0.001 dB of the round trip below 18 kHz")
    {
        for (const auto order : {ph::StageOrder::first, ph::StageOrder::second})
        {
            for (const auto warp : {ph::Warp::atCenter, ph::Warp::tan, ph::Warp::linear})
            {
                for (const float spread : {0.0f, 7.0f})
                {
                    const ph::Settings s{.order = order, .warp = warp};
                    const auto wet = anoesis::test::impulseResponseSpectrum(
                        monoProcess(s, {.spread = spread, .dryWet = 1.0f}), 16384);
                    const auto dry = anoesis::test::impulseResponseSpectrum(monoProcess(s, {.dryWet = 0.0f}), 16384);
                    for (std::size_t bin = 1; bin * 48000 / 16384 < 18000; ++bin)
                    {
                        const double db = 20.0 * std::log10(std::abs(wet[bin]) / std::abs(dry[bin]));
                        REQUIRE_THAT(db, WithinAbs(0.0, 1e-3));
                    }
                }
            }
        }
    }
    SECTION("Dry/Wet 0 is the Oversampler's round trip to the bit")
    {
        const auto input = stereoSine(440.0, 0.5, 4096);
        for (const auto mix : {ph::MixLaw::linear, ph::MixLaw::depth})
        {
            auto p = prepared({.mixLaw = mix, .switching = ph::Switching::skip}, {.feedback = 0.7f, .dryWet = 0.0f});
            const auto out = render(p, input, 512);
            anoesis::dsp::Oversampler o{OversamplingFactor::two};
            o.prepare({.sampleRate = rate, .maxBlockSize = 512, .numChannels = 2});
            Buffer expected = input;
            for (std::size_t at = 0; at < 4096; at += 512)
            {
                const auto view = expected.block().subBlock(at, 512);
                static_cast<void>(o.upsample(view));
                o.downsample(view);
            }
            CHECK(bitIdentical(out, expected));
        }
    }
}

TEST_CASE("Phaser candidates: the middle notch sits at the centre", "[phaser]")
{
    // At Spread 0 the stages are equal, so the middle notch is where each
    // stage turns 90 degrees: exactly the centre when prewarped. Prewarped at
    // the centre, it stays there at any Spread (the stages' phases pair off
    // about the centre in warped frequency).
    const ph::Settings defaults;
    for (const double hz : {200.0, 1000.0, 5000.0, 15000.0})
    {
        for (const float spread : {0.0f, 5.0f})
        {
            const auto at = anoesis::test::measureResponseAt(
                monoProcess(defaults, {.center = ph::centerUnitsFor(hz), .spread = spread, .dryWet = 0.5f}), hz, rate);
            INFO(hz << " Hz, Spread " << spread);
            CHECK(at.magnitudeDb < -50.0);
        }
        if (hz < 10000.0)
        {
            // Between the notches the mix is near 0 dB.
            const auto above = anoesis::test::measureResponseAt(
                monoProcess(defaults, {.center = ph::centerUnitsFor(hz), .dryWet = 0.5f}), hz * std::numbers::sqrt3,
                rate);
            CHECK(above.magnitudeDb > -1.0);
        }
    }
}

TEST_CASE("Phaser candidates: the feedback loop", "[phaser]")
{
    const auto input = stereoSine(700.0, 0.5, 6000);
    SECTION("At Feedback 0 the two loops are the same to the bit")
    {
        for (const auto order : {ph::StageOrder::first, ph::StageOrder::second})
        {
            auto a = prepared({.order = order, .loop = ph::Loop::delayFree}, {.lfoGain = 6.0f});
            auto b = prepared({.order = order, .loop = ph::Loop::unitDelay}, {.lfoGain = 6.0f});
            CHECK(bitIdentical(render(a, input, 512), render(b, input, 512)));
        }
    }
    SECTION("At low frequencies the wet's gain is 1 / (1 - k); a loop highpass removes it")
    {
        for (const auto loop : {ph::Loop::delayFree, ph::Loop::unitDelay})
        {
            const ph::Settings s{.loop = loop, .loopHighpassHz = 0.0f};
            const auto at = anoesis::test::measureResponseAt(
                monoProcess(s, {.center = 9.0f, .feedback = 1.0f, .dryWet = 1.0f}), 2.0, rate, 0.05, 48000, 96000);
            CHECK_THAT(at.magnitude, WithinRel(1.0 / (1.0 - 0.9), 0.01));
            const ph::Settings h{.loop = loop, .loopHighpassHz = 30.0f};
            const auto cut = anoesis::test::measureResponseAt(
                monoProcess(h, {.center = 9.0f, .feedback = 1.0f, .dryWet = 1.0f}), 2.0, rate, 0.05, 48000, 96000);
            CHECK(cut.magnitude < 1.2);
        }
    }
    SECTION("Stable at the extremes: kMax 0.98, a full fast sweep, every form")
    {
        const auto noise = stereoNoise(96000, 0.5f, 7);
        for (const auto order : {ph::StageOrder::first, ph::StageOrder::second})
        {
            for (const auto loop : {ph::Loop::delayFree, ph::Loop::unitDelay})
            {
                for (const auto factor : {OversamplingFactor::two, OversamplingFactor::none})
                {
                    auto p =
                        prepared({.factor = factor, .order = order, .loop = loop, .kMax = 0.98f}, {
                                                                                                      .center = 9.5f,
                                                                                                      .spread = 10.0f,
                                                                                                      .offset = 10.0f,
                                                                                                      .feedback = 1.0f,
                                                                                                      .dryWet = 1.0f,
                                                                                                      .lfoGain = 10.0f,
                                                                                                      .lfoHz = 20.0f,
                                                                                                  });
                    const auto out = render(p, noise, 512);
                    float peak = 0.0f;
                    for (std::size_t c = 0; c < 2; ++c)
                    {
                        for (const auto v : out.channel(c))
                        {
                            REQUIRE(std::isfinite(v));
                            peak = std::max(peak, std::fabs(v));
                        }
                    }
                    CHECK(peak < 200.0f);
                }
            }
        }
    }
}

TEST_CASE("Phaser candidates: silence, mono and width", "[phaser]")
{
    SECTION("Silence in gives exact silence out, and the phaser is at rest")
    {
        for (const auto& settings : settingsSpread())
        {
            auto p = prepared(settings, {.feedback = 0.9f, .lfoGain = 10.0f});
            const Buffer zero{2, 4096};
            const auto out = render(p, zero, 512);
            CHECK(bitIdentical(out, zero));
            CHECK(p.isAtRest());
        }
    }
    SECTION("After a signal, at rest within 2 s (states flushed)")
    {
        const ph::Settings defaults;
        auto p = prepared(defaults, {.feedback = 0.5f, .lfoGain = 5.0f});
        Buffer x{2, (2 * 48000) + 4800};
        const auto tone = stereoSine(300.0, 0.9, 4800);
        for (std::size_t c = 0; c < 2; ++c)
        {
            std::copy(tone.channel(c).begin(), tone.channel(c).end(), x.channel(c).begin());
        }
        static_cast<void>(render(p, x, 512));
        CHECK(p.isAtRest());
    }
    SECTION("A mono input stays mono at LR Offset 0, and at any offset at Width 0")
    {
        Buffer mono{2, 8192};
        const auto s = anoesis::test::sine(523.0, rate, 8192, 0.6);
        std::ranges::copy(s, mono.channel(0).begin());
        std::ranges::copy(s, mono.channel(1).begin());
        for (const auto place : {ph::WidthPlace::wet, ph::WidthPlace::output})
        {
            for (const auto& [offset, width] : {std::pair{0.0f, 1.0f}, std::pair{6.0f, 0.0f}})
            {
                auto p = prepared({.widthPlace = place},
                                  {.offset = offset, .width = width, .feedback = 0.6f, .lfoGain = 4.0f});
                const auto out = render(p, mono, 512);
                for (std::size_t i = 0; i < out.numSamples(); ++i)
                {
                    REQUIRE_THAT(out.channel(0)[i], WithinULP(out.channel(1)[i], 0));
                }
            }
        }
    }
}

TEST_CASE("Phaser candidates: the switch", "[phaser]")
{
    const auto input = stereoSine(220.0, 0.5, 8192);
    SECTION("Off, it is the input to the bit")
    {
        for (const auto switching : {ph::Switching::skip, ph::Switching::crossfade})
        {
            auto p = prepared({.switching = switching}, {.feedback = 0.5f, .lfoGain = 5.0f});
            p.setEnabledImmediately(false);
            CHECK(bitIdentical(render(p, input, 512), input));
        }
    }
    SECTION("Skip: switching on renders as a fresh processor from that sample")
    {
        const Knobs k{.feedback = 0.5f, .lfoGain = 5.0f};
        auto p = prepared({.switching = ph::Switching::skip}, k);
        p.setEnabledImmediately(false);
        const auto out = render(p, input, 512, 3000);
        auto fresh = prepared({.switching = ph::Switching::skip}, k);
        Buffer tail{2, 8192 - 3000};
        for (std::size_t c = 0; c < 2; ++c)
        {
            std::copy(input.channel(c).begin() + 3000, input.channel(c).end(), tail.channel(c).begin());
        }
        const auto expected = render(fresh, tail, 512);
        for (std::size_t c = 0; c < 2; ++c)
        {
            for (std::size_t i = 3000; i < 8192; ++i)
            {
                REQUIRE_THAT(out.channel(c)[i], WithinULP(expected.channel(c)[i - 3000], 0));
            }
        }
    }
    SECTION("Crossfade: switched off, the input to the bit once the fade is done")
    {
        auto p = prepared({.switching = ph::Switching::crossfade}, {.feedback = 0.5f});
        const auto out = render(p, input, 512, 2000);
        const std::size_t fadeEnd = 2000 + static_cast<std::size_t>(0.01f * rate);
        for (std::size_t c = 0; c < 2; ++c)
        {
            CHECK(std::fabs(out.channel(c)[2000] - input.channel(c)[2000]) > 1e-3f);
            for (std::size_t i = fadeEnd; i < 8192; ++i)
            {
                REQUIRE_THAT(out.channel(c)[i], WithinULP(input.channel(c)[i], 0));
            }
        }
    }
}

TEST_CASE("Phaser candidates: the output doesn't depend on the host's blocks", "[phaser]")
{
    const auto input = stereoSine(330.0, 0.8, 9000);
    for (const auto& settings : settingsSpread())
    {
        const Knobs k{
            .center = 4.0f,
            .spread = 2.0f,
            .offset = 3.0f,
            .width = 0.8f,
            .feedback = 0.4f,
            .dryWet = 0.6f,
            .lfoGain = 5.0f,
            .lfoHz = 3.0f,
        };
        auto reference = prepared(settings, k);
        const auto expected = render(reference, input, 4096, 5000, 1234);
        for (const std::size_t block : {std::size_t{1}, std::size_t{37}})
        {
            auto p = prepared(settings, k);
            INFO("block " << block);
            CHECK(bitIdentical(render(p, input, block, 5000, 1234), expected));
        }
    }
}

TEST_CASE("Phaser candidates: process doesn't allocate", "[phaser]")
{
    for (const auto& settings : settingsSpread())
    {
        auto p = prepared(settings, {.feedback = 0.5f, .lfoGain = 5.0f}, 512);
        Buffer buffer = stereoSine(110.0, 0.9, 512);
        std::size_t count = 0;
        {
            const anoesis::test::AllocationCounter counter;
            p.process(buffer.block());
            p.setCenter(9.0f);
            p.setFeedback(1.0f);
            p.setEnabled(false);
            p.process(buffer.block());
            p.setEnabled(true);
            p.process(buffer.block());
            count = counter.count();
        }
        CHECK(count == 0);
    }
}

TEST_CASE("Phaser candidates: the lifecycle contract", "[phaser]")
{
    const ProcessSpec spec{.sampleRate = rate, .maxBlockSize = 256, .numChannels = 2};
    for (const auto& settings : settingsSpread())
    {
        const auto make = [&]
        {
            ph::Phaser p{settings};
            p.setCenterImmediately(6.0f);
            p.setSpreadImmediately(3.0f);
            p.setFeedbackImmediately(0.7f);
            p.setDryWetImmediately(0.5f);
            p.setLfoGain(6.0f);
            p.setLfoRateHz(2.0f);
            return p;
        };
        CHECK(anoesis::test::checkLifecycleContract(make, spec, 3000).passed());
    }
}
