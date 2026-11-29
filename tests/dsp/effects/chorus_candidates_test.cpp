// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Tests of the chorus/flanger's stage-1 candidates (M1.7 task 3;
// docs/dsp/chorus.md): each law as defined, the lines as delays, Dry/Wet's
// ends, a single stage as a vibrato and Dual as a chorus, the feedback's
// combs, stability at the extremes, silence, mono and width, Delay's
// changes, the on/off switch, the output against the host's block size,
// allocation and the lifecycle contract. The measurements that compare the
// candidates are in chorus_report.cpp.

#include "chorus_candidates.hpp"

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
#include <array>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <span>
#include <utility>
#include <vector>

namespace ch = anoesis::test::chorus;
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

Buffer monoBuffer(std::span<const float> x)
{
    Buffer b{2, x.size()};
    std::ranges::copy(x, b.channel(0).begin());
    std::ranges::copy(x, b.channel(1).begin());
    return b;
}

struct Knobs
{
    float delay = 10.0f;
    float depth = 0.5f;
    float rateHz = 1.0f;
    float feedback = 0.0f;
    bool dual = false;
    float width = 1.0f;
    float dryWet = 0.5f;
};

ch::Chorus prepared(const ch::Settings& settings, const Knobs& k, std::size_t maxBlock = 4096)
{
    ch::Chorus p{settings};
    p.setDelayImmediately(k.delay);
    p.setDepthImmediately(k.depth);
    p.setRateHz(k.rateHz);
    p.setFeedbackImmediately(k.feedback);
    p.setDualImmediately(k.dual);
    p.setWidthImmediately(k.width);
    p.setDryWetImmediately(k.dryWet);
    p.prepare({.sampleRate = rate, .maxBlockSize = maxBlock, .numChannels = 2});
    return p;
}

/// Renders `input` through `p` in host blocks of `block` samples, the switch
/// toggled at `toggleAt` (if non-zero) and every knob moved at `moveAt`.
Buffer render(ch::Chorus& p, const Buffer& input, std::size_t block, std::size_t toggleAt = 0, std::size_t moveAt = 0)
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
            p.setDelay(3.0f);
            p.setDepth(0.9f);
            p.setRateHz(6.0f);
            p.setFeedback(0.8f);
            p.setDual(true);
            p.setWidth(0.3f);
            p.setDryWet(0.9f);
        }
        p.process(all.subBlock(at, end - at));
        at = end;
    }
    return out;
}

anoesis::test::MonoProcess monoProcess(const ch::Settings& settings, const Knobs& k)
{
    return [settings, k](std::span<const float> x)
    {
        auto p = prepared(settings, k);
        auto b = monoBuffer(x);
        anoesis::dsp::processInChunks(p, b.block(), 4096);
        return std::vector<float>(b.channel(0).begin(), b.channel(0).end());
    };
}

/// A spread of settings: every value of every candidate axis appears at least
/// once.
std::vector<ch::Settings> settingsSpread()
{
    std::vector<ch::Settings> all;
    all.push_back({});
    all.push_back({.factor = OversamplingFactor::none, .interpolation = ch::Interpolation::linear});
    all.push_back({.interpolation = ch::Interpolation::sinc, .lfoUpdate = ch::LfoUpdate::innerExact});
    all.push_back({.depthLaw = ch::DepthLaw::centre, .lfoUpdate = ch::LfoUpdate::grid});
    all.push_back({.depthLaw = ch::DepthLaw::proportional, .phases = ch::Phases::quadrature});
    all.push_back({.lfoShape = ch::LfoShape::triangle, .dualSum = ch::DualSum::rootHalf});
    all.push_back({.feedbackSign = ch::FeedbackSign::negative, .compensation = ch::Compensation::peak});
    all.push_back({.widthPlace = ch::WidthPlace::output, .delayChange = ch::DelayChange::crossfade});
    all.push_back(
        {.compensation = ch::Compensation::power, .lineRampSeconds = 0.01f, .switching = ch::Switching::skip});
    all.push_back({.lineRampSeconds = 0.0f, .rampSeconds = 0.0f, .fadeWrites = false, .flushWrites = false});
    return all;
}

} // namespace

TEST_CASE("Chorus candidates: the laws", "[chorus]")
{
    SECTION("Depth's laws at their ends")
    {
        // Above Delay: Delay at m = -1 or Depth 0, Delay + A at m = +1.
        CHECK_THAT(ch::delayAt(ch::DepthLaw::offset, 10.0f, 5.0f, 1.0f, -1.0f), WithinULP(5.0f, 0));
        CHECK_THAT(ch::delayAt(ch::DepthLaw::offset, 10.0f, 5.0f, 1.0f, 1.0f), WithinULP(15.0f, 0));
        CHECK_THAT(ch::delayAt(ch::DepthLaw::offset, 10.0f, 5.0f, 0.0f, 1.0f), WithinULP(5.0f, 0));
        CHECK_THAT(ch::delayAt(ch::DepthLaw::offset, 10.0f, 5.0f, 0.5f, 0.0f), WithinULP(7.5f, 0));
        // About Delay, floored.
        CHECK_THAT(ch::delayAt(ch::DepthLaw::centre, 10.0f, 20.0f, 1.0f, 1.0f), WithinULP(25.0f, 0));
        CHECK_THAT(ch::delayAt(ch::DepthLaw::centre, 10.0f, 20.0f, 1.0f, -1.0f), WithinULP(15.0f, 0));
        CHECK_THAT(ch::delayAt(ch::DepthLaw::centre, 10.0f, 1.0f, 1.0f, -1.0f), WithinULP(ch::floorMs, 0));
        // In proportion: half Delay to one and a half at Depth 100%.
        CHECK_THAT(ch::delayAt(ch::DepthLaw::proportional, 10.0f, 4.0f, 1.0f, -1.0f), WithinULP(2.0f, 0));
        CHECK_THAT(ch::delayAt(ch::DepthLaw::proportional, 10.0f, 4.0f, 1.0f, 1.0f), WithinULP(6.0f, 0));
    }
    SECTION("The four lines sit at four different quarters, L and R a stage each")
    {
        for (const auto phases : {ch::Phases::opposite, ch::Phases::quadrature})
        {
            std::array<bool, 4> seen{};
            for (std::size_t c = 0; c < 2; ++c)
            {
                for (std::size_t s = 0; s < ch::numStages; ++s)
                {
                    seen.at(ch::quarterOf(phases, c, s)) = true;
                }
            }
            CHECK(std::ranges::all_of(seen, [](bool b) { return b; }));
            CHECK(ch::quarterOf(phases, 0, 0) == 0);
        }
        CHECK(ch::quarterOf(ch::Phases::opposite, 1, 0) == 2);
        CHECK(ch::quarterOf(ch::Phases::opposite, 0, 1) == 1);
        CHECK(ch::quarterOf(ch::Phases::quadrature, 1, 0) == 1);
        CHECK(ch::quarterOf(ch::Phases::quadrature, 0, 1) == 2);
    }
    SECTION("The waves: odd-symmetric, +-1 at the quarters")
    {
        for (const auto shape : {ch::LfoShape::sine, ch::LfoShape::triangle})
        {
            CHECK_THAT(ch::wave(shape, 0.0), WithinAbs(0.0, 1e-12));
            CHECK_THAT(ch::wave(shape, 0.25), WithinAbs(1.0, 1e-12));
            CHECK_THAT(ch::wave(shape, 0.75), WithinAbs(-1.0, 1e-12));
            for (const double p : {0.1, 0.3, 0.4})
            {
                CHECK_THAT(ch::wave(shape, p + 0.5), WithinAbs(-ch::wave(shape, p), 1e-12));
            }
        }
        CHECK_THAT(ch::wave(ch::LfoShape::triangle, 0.125), WithinAbs(0.5, 1e-12));
    }
    SECTION("The sinc table: unit gain at DC; at fraction 0, the sample itself")
    {
        const auto table = ch::sincTable();
        for (std::size_t q = 0; q <= ch::sincPhases; q += 64)
        {
            const auto row = std::span{table}.subspan(q * ch::sincTaps, ch::sincTaps);
            const double sum = std::accumulate(row.begin(), row.end(), 0.0);
            CHECK_THAT(sum, WithinAbs(1.0, 2e-4));
        }
        for (std::size_t t = 0; t < ch::sincTaps; ++t)
        {
            CHECK_THAT(table[t], WithinAbs(t == (ch::sincTaps / 2) - 1 ? 1.0 : 0.0, 1e-7));
        }
    }
}

TEST_CASE("Chorus candidates: the lines are delays; Dry/Wet 0 the round trip", "[chorus]")
{
    const auto noise = stereoNoise(8192, 0.5f, 3);
    SECTION("Dry/Wet 0 is the Oversampler's round trip to the bit (Width on the wet)")
    {
        for (const auto& settings : settingsSpread())
        {
            if (settings.widthPlace == ch::WidthPlace::output)
            {
                continue; // mid/side on the whole output rounds
            }
            auto p = prepared(settings, {.feedback = 0.5f, .dual = true, .dryWet = 0.0f});
            const auto out = render(p, noise, 512);
            anoesis::dsp::Oversampler o{settings.factor};
            o.prepare({.sampleRate = rate, .maxBlockSize = 512, .numChannels = 2});
            Buffer trip = noise;
            for (std::size_t at = 0; at < trip.numSamples(); at += 512)
            {
                const auto view = trip.block().subBlock(at, 512);
                static_cast<void>(o.upsample(view));
                o.downsample(view);
            }
            CHECK(bitIdentical(out, trip));
        }
    }
    SECTION("Depth 0, wet alone: the round trip delayed by Delay (a whole number of samples)")
    {
        for (const auto interpolation :
             {ch::Interpolation::linear, ch::Interpolation::hermite, ch::Interpolation::sinc})
        {
            for (const auto factor : {OversamplingFactor::two, OversamplingFactor::none})
            {
                const ch::Settings s{.factor = factor, .interpolation = interpolation};
                auto dry = prepared(s, {.dryWet = 0.0f});
                const auto trip = render(dry, noise, 512);
                // 5 ms is 240 host samples.
                auto p = prepared(s, {.delay = 5.0f, .depth = 0.0f, .dryWet = 1.0f});
                const auto out = render(p, noise, 512);
                const double tolerance = interpolation == ch::Interpolation::sinc ? 2e-4 : 1e-5;
                for (std::size_t c = 0; c < 2; ++c)
                {
                    for (std::size_t i = 240; i < 8192; ++i)
                    {
                        REQUIRE_THAT(out.channel(c)[i], WithinAbs(trip.channel(c)[i - 240], tolerance));
                    }
                }
            }
        }
    }
}

TEST_CASE("Chorus candidates: one stage is a vibrato, Dual a chorus", "[chorus]")
{
    // A 1 kHz sine, wet alone at Depth 100% and 2 Hz: one line per channel
    // only moves the pitch, so the level stays put (the manual's vibrato,
    // p. 30); two lines beat. The level is the peak over 2 ms windows (at
    // least 1.8 cycles at the lowest pitch).
    const auto x = anoesis::test::sine(1000.0, rate, 96000, 0.5);
    const auto levelRange = [](std::span<const float> y)
    {
        double lo = 1e9;
        double hi = 0.0;
        for (std::size_t from = 9600; from + 96 <= y.size(); from += 96)
        {
            double e = 0.0;
            for (std::size_t i = from; i < from + 96; ++i)
            {
                e = std::max(e, static_cast<double>(std::fabs(y[i])));
            }
            lo = std::min(lo, e);
            hi = std::max(hi, e);
        }
        return 20.0 * std::log10(hi / lo);
    };
    for (const auto shape : {ch::LfoShape::sine, ch::LfoShape::triangle})
    {
        const ch::Settings s{.lfoShape = shape};
        const auto single = monoProcess(s, {.delay = 1.0f, .depth = 1.0f, .rateHz = 2.0f, .dryWet = 1.0f})(x);
        CHECK(levelRange(single) < 0.1);
        const auto dual =
            monoProcess(s, {.delay = 1.0f, .depth = 1.0f, .rateHz = 2.0f, .dual = true, .dryWet = 1.0f})(x);
        CHECK(levelRange(dual) > 6.0);
    }
}

TEST_CASE("Chorus candidates: feedback makes a comb", "[chorus]")
{
    // Depth 0, Delay 2 ms, wet alone, Feedback 100% (k 0.9): positive
    // feedback peaks at multiples of 500 Hz, negative at odd multiples of
    // 250 Hz, each 1 / (1 - k) high; x (1 - k) makes them 0 dB.
    const Knobs k{.delay = 2.0f, .depth = 0.0f, .feedback = 1.0f, .dryWet = 1.0f};
    const auto peak = [&](const ch::Settings& s, double hz)
    {
        return anoesis::test::measureResponseAt(monoProcess(s, k), hz, rate, 0.05, 48000, 96000).magnitude;
    };
    CHECK_THAT(peak({}, 500.0), WithinRel(10.0, 0.01));
    CHECK_THAT(peak({}, 1000.0), WithinRel(10.0, 0.01));
    CHECK_THAT(peak({}, 250.0), WithinRel(1.0 / 1.9, 0.01));
    CHECK_THAT(peak({.feedbackSign = ch::FeedbackSign::negative}, 250.0), WithinRel(10.0, 0.01));
    CHECK_THAT(peak({.feedbackSign = ch::FeedbackSign::negative}, 500.0), WithinRel(1.0 / 1.9, 0.01));
    CHECK_THAT(peak({.compensation = ch::Compensation::peak}, 500.0), WithinRel(1.0, 0.01));
    CHECK_THAT(peak({.compensation = ch::Compensation::power}, 500.0), WithinRel(std::sqrt(1.0 - 0.81) * 10.0, 0.01));

    SECTION("Stable at the extremes: kMax 0.98, every interpolation, fast and deep")
    {
        const auto noise = stereoNoise(96000, 0.5f, 7);
        for (const auto interpolation :
             {ch::Interpolation::linear, ch::Interpolation::hermite, ch::Interpolation::sinc})
        {
            for (const auto factor : {OversamplingFactor::two, OversamplingFactor::none})
            {
                for (const float delay : {1.0f, 40.0f})
                {
                    auto p = prepared({.factor = factor, .interpolation = interpolation, .kMax = 0.98f},
                                      {
                                          .delay = delay,
                                          .depth = 1.0f,
                                          .rateHz = ch::maxRateHz,
                                          .feedback = 1.0f,
                                          .dual = true,
                                          .dryWet = 1.0f,
                                      });
                    const auto out = render(p, noise, 512);
                    float top = 0.0f;
                    for (std::size_t c = 0; c < 2; ++c)
                    {
                        for (const auto v : out.channel(c))
                        {
                            REQUIRE(std::isfinite(v));
                            top = std::max(top, std::fabs(v));
                        }
                    }
                    CHECK(top < 100.0f);
                }
            }
        }
    }
}

TEST_CASE("Chorus candidates: silence, mono and width", "[chorus]")
{
    SECTION("Silence in gives exact silence out, and the chorus is at rest")
    {
        for (const auto& settings : settingsSpread())
        {
            auto p = prepared(settings, {.feedback = 0.9f, .dual = true});
            const Buffer zero{2, 4096};
            const auto out = render(p, zero, 512);
            CHECK(bitIdentical(out, zero));
            CHECK(p.isAtRest());
        }
    }
    SECTION("After a signal, at rest within 3 s (writes flushed)")
    {
        const ch::Settings defaults;
        auto p = prepared(defaults, {.delay = 10.0f, .depth = 0.5f, .feedback = 0.5f, .dual = true});
        Buffer x{2, (3 * 48000) + 4800};
        const auto tone = stereoSine(300.0, 0.9, 4800);
        for (std::size_t c = 0; c < 2; ++c)
        {
            std::copy(tone.channel(c).begin(), tone.channel(c).end(), x.channel(c).begin());
        }
        static_cast<void>(render(p, x, 512));
        CHECK(p.isAtRest());
    }
    SECTION("A mono input stays mono at Width 0; at Width 100% the lines' phases differ")
    {
        const auto mono = monoBuffer(anoesis::test::sine(523.0, rate, 8192, 0.6));
        for (const auto place : {ch::WidthPlace::wet, ch::WidthPlace::output})
        {
            for (const bool dual : {false, true})
            {
                auto narrow = prepared({.widthPlace = place},
                                       {.depth = 1.0f, .rateHz = 3.0f, .feedback = 0.6f, .dual = dual, .width = 0.0f});
                const auto out = render(narrow, mono, 512);
                for (std::size_t i = 0; i < out.numSamples(); ++i)
                {
                    REQUIRE_THAT(out.channel(0)[i], WithinULP(out.channel(1)[i], 0));
                }
                auto wide = prepared({.widthPlace = place}, {.depth = 1.0f, .rateHz = 3.0f, .dual = dual});
                const auto spread = render(wide, mono, 512);
                CHECK(std::fabs(spread.channel(0)[6000] - spread.channel(1)[6000]) > 1e-4f);
            }
        }
    }
}

TEST_CASE("Chorus candidates: Delay's changes settle on the new delay", "[chorus]")
{
    // Depth 0, no feedback: once a ramp or a crossfade is done, the output
    // is a processor's set to the new delay from the start, to the bit.
    const auto noise = stereoNoise(16384, 0.5f, 5);
    for (const auto change : {ch::DelayChange::ramp, ch::DelayChange::crossfade})
    {
        const ch::Settings s{.delayChange = change};
        auto p = prepared(s, {.delay = 20.0f, .depth = 0.0f, .dryWet = 1.0f});
        Buffer out = noise;
        auto const all = out.block();
        p.process(all.subBlock(0, 4000));
        p.setDelay(5.0f);
        anoesis::dsp::processInChunks(p, all.subBlock(4000, out.numSamples() - 4000), 512);
        auto fresh = prepared(s, {.delay = 5.0f, .depth = 0.0f, .dryWet = 1.0f});
        const auto expected = render(fresh, noise, 512);
        for (std::size_t c = 0; c < 2; ++c)
        {
            CHECK(std::fabs(out.channel(c)[4100] - expected.channel(c)[4100]) > 1e-4f);
            // The ramp's 100 ms (4800 samples), then the downsampler's memory
            // of it (about 250 samples here).
            for (std::size_t i = 4000 + 4800 + 1000; i < out.numSamples(); ++i)
            {
                REQUIRE_THAT(out.channel(c)[i], WithinULP(expected.channel(c)[i], 0));
            }
        }
    }
}

TEST_CASE("Chorus candidates: the switch", "[chorus]")
{
    const auto input = stereoSine(220.0, 0.5, 8192);
    const Knobs k{.depth = 0.7f, .rateHz = 2.0f, .feedback = 0.5f, .dual = true};
    SECTION("Off, it is the input to the bit")
    {
        for (const auto switching : {ch::Switching::skip, ch::Switching::crossfade})
        {
            auto p = prepared({.switching = switching}, k);
            p.setEnabledImmediately(false);
            CHECK(bitIdentical(render(p, input, 512), input));
        }
    }
    SECTION("Skip: switching on renders as a fresh processor from that sample")
    {
        auto p = prepared({.switching = ch::Switching::skip}, k);
        p.setEnabledImmediately(false);
        const auto out = render(p, input, 512, 3000);
        auto fresh = prepared({.switching = ch::Switching::skip}, k);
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
        auto p = prepared({.switching = ch::Switching::crossfade}, k);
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
    SECTION("Crossfade: switched on again, the lines start empty and the LFO runs on")
    {
        auto p = prepared({.switching = ch::Switching::crossfade}, k);
        static_cast<void>(render(p, input, 512, 2000));
        const auto stopped = p.lfoPhase();
        static_cast<void>(render(p, input, 512));
        CHECK(p.lfoPhase() == stopped);
        p.setEnabled(true);
        static_cast<void>(render(p, Buffer{2, 512}, 512));
        CHECK(p.lfoPhase() != stopped);
    }
}

TEST_CASE("Chorus candidates: the output doesn't depend on the host's blocks", "[chorus]")
{
    const auto input = stereoSine(330.0, 0.8, 9000);
    for (const auto& settings : settingsSpread())
    {
        const Knobs k{.delay = 12.0f, .depth = 0.6f, .rateHz = 1.7f, .feedback = 0.4f, .width = 0.8f, .dryWet = 0.6f};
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

TEST_CASE("Chorus candidates: a ramp across the switch off and on doesn't depend on the blocks", "[chorus]")
{
    // Stage 2's finding: the knobs' ramps must stop where a fade-out stops
    // the effect, not at the end of the host's block.
    const auto input = stereoSine(330.0, 0.8, 9000);
    for (const auto& settings : settingsSpread())
    {
        const auto run = [&](std::size_t block)
        {
            auto p = prepared(settings, {.feedback = 0.4f});
            Buffer out = input;
            auto const all = out.block();
            std::size_t at = 0;
            for (const std::size_t stop : {std::size_t{1000}, std::size_t{1200}, std::size_t{3000}, std::size_t{9000}})
            {
                while (at < stop)
                {
                    const auto end = std::min(stop, at + block);
                    p.process(all.subBlock(at, end - at));
                    at = end;
                }
                if (stop == 1000)
                {
                    p.setEnabled(false);
                }
                else if (stop == 1200)
                {
                    p.setDelay(30.0f);
                    p.setDepth(1.0f);
                    p.setFeedback(0.9f);
                }
                else if (stop == 3000)
                {
                    p.setEnabled(true);
                }
            }
            return out;
        };
        const auto expected = run(4096);
        for (const std::size_t block : {std::size_t{1}, std::size_t{37}})
        {
            INFO("block " << block);
            CHECK(bitIdentical(run(block), expected));
        }
    }
}

TEST_CASE("Chorus candidates: process doesn't allocate", "[chorus]")
{
    for (const auto& settings : settingsSpread())
    {
        auto p = prepared(settings, {.feedback = 0.5f}, 512);
        Buffer buffer = stereoSine(110.0, 0.9, 512);
        std::size_t count = 0;
        {
            const anoesis::test::AllocationCounter counter;
            p.process(buffer.block());
            p.setDelay(30.0f);
            p.setDual(true);
            p.setRateHz(9.0f);
            p.setEnabled(false);
            p.process(buffer.block());
            p.setEnabled(true);
            p.process(buffer.block());
            count = counter.count();
        }
        CHECK(count == 0);
    }
}

TEST_CASE("Chorus candidates: the lifecycle contract", "[chorus]")
{
    const ProcessSpec spec{.sampleRate = rate, .maxBlockSize = 256, .numChannels = 2};
    for (const auto& settings : settingsSpread())
    {
        const auto make = [&]
        {
            ch::Chorus p{settings};
            p.setDelayImmediately(7.0f);
            p.setDepthImmediately(0.6f);
            p.setRateHz(2.0f);
            p.setFeedbackImmediately(0.7f);
            p.setDualImmediately(true);
            p.setDryWetImmediately(0.5f);
            return p;
        };
        CHECK(anoesis::test::checkLifecycleContract(make, spec, 3000).passed());
    }
}
