// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Tests of the compressor's stage-1 candidates (M1.7 task 7;
// docs/dsp/compressor.md): each law as defined, 1:1 the input to the bit, the
// static curve, the ballistics' times, the stereo link, the lookahead's
// delay, the make-up, stability at the extremes and every rate, silence, at
// rest, mono, the switch, the output against the host's block size,
// allocation and the lifecycle contract. The measurements that compare the
// candidates are in compressor_report.cpp.

#include "compressor_candidates.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/math/random.hpp>

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/lifecycle.hpp>
#include <anoesis/test/signals.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

namespace cp = anoesis::test::compressor;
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

Buffer constant(float left, float right, std::size_t n)
{
    Buffer b{2, n};
    std::ranges::fill(b.channel(0), left);
    std::ranges::fill(b.channel(1), right);
    return b;
}

struct Knobs
{
    float thresholdDb = -20.0f;
    float ratio = 4.0f;
    float attackSeconds = 0.005f;
    float releaseSeconds = 0.08f;
};

cp::Compressor prepared(const cp::Settings& settings, const Knobs& k, float sampleRate = rate,
                        std::size_t maxBlock = 4096)
{
    cp::Compressor p{settings};
    p.setThresholdDbImmediately(k.thresholdDb);
    p.setRatioImmediately(k.ratio);
    p.setAttackSeconds(k.attackSeconds);
    p.setReleaseSeconds(k.releaseSeconds);
    p.prepare({.sampleRate = sampleRate, .maxBlockSize = maxBlock, .numChannels = 2});
    return p;
}

void moveEveryKnob(cp::Compressor& p)
{
    p.setThresholdDb(-27.0f);
    p.setRatio(30.0f);
    p.setAttackSeconds(0.0004f);
    p.setReleaseSeconds(0.02f);
}

/// Renders `input` through `p` in host blocks of `block` samples, the switch
/// toggled at `toggleAt` (if non-zero) and every knob moved at `moveAt`.
Buffer render(cp::Compressor& p, const Buffer& input, std::size_t block, std::size_t toggleAt = 0,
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
            p.setEnabled(!p.enabled());
        }
        if (moveAt != 0 && at == moveAt)
        {
            moveEveryKnob(p);
        }
        p.process(all.subBlock(at, end - at));
        at = end;
    }
    return out;
}

double peakIn(std::span<const float> x, std::size_t from, std::size_t to)
{
    double p = 0.0;
    for (std::size_t i = from; i < to; ++i)
    {
        p = std::max(p, static_cast<double>(std::fabs(x[i])));
    }
    return p;
}

/// Two channels the same to the bit.
bool sameBits(std::span<const float> a, std::span<const float> b)
{
    return a.size() == b.size() &&
           std::ranges::equal(a, b, [](float x, float y)
                              { return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y); });
}

double db(double ratio)
{
    return 20.0 * std::log10(ratio);
}

/// A spread of settings: every value of every candidate axis appears at least
/// once.
std::vector<cp::Settings> settingsSpread()
{
    std::vector<cp::Settings> all;
    all.push_back({});
    all.push_back({
        .detector = cp::Detector::rms,
        .ballistics = cp::Ballistics::logDecoupled,
        .knee = cp::Knee::soft,
        .link = cp::StereoLink::powerLinked,
        .timeMeaning = cp::TimeMeaning::ninetyPercent,
        .makeUp = cp::MakeUp::automatic,
    });
    all.push_back({
        .ballistics = cp::Ballistics::linearLevel,
        .link = cp::StereoLink::unlinked,
        .lookaheadSeconds = 0.001f,
        .rampSeconds = 0.0f,
        .flush = cp::Flush::fltMin,
    });
    all.push_back({
        .detector = cp::Detector::rms,
        .oversampling = OversamplingFactor::two,
        .switching = cp::Switching::skip,
        .flush = cp::Flush::never,
    });
    all.push_back({
        .ballistics = cp::Ballistics::logDecoupled,
        .lookaheadSeconds = 0.001f,
        .oversampling = OversamplingFactor::two,
    });
    return all;
}

} // namespace

TEST_CASE("Compressor candidates: the laws", "[compressor]")
{
    SECTION("Threshold: -30 to 0 dB, linear")
    {
        CHECK_THAT(cp::thresholdDbFor(0.0f), WithinULP(-30.0f, 0));
        CHECK_THAT(cp::thresholdDbFor(0.5f), WithinULP(-15.0f, 0));
        CHECK_THAT(cp::thresholdDbFor(1.0f), WithinULP(0.0f, 0));
    }
    SECTION("Ratio: 1:1 at 0, 100:1 at 1, 1.98:1 at 0.5; the slope linear in the knob")
    {
        CHECK_THAT(cp::ratioFor(0.0f), WithinULP(1.0f, 0));
        CHECK_THAT(cp::ratioFor(1.0f), WithinRel(100.0f, 1e-5f));
        // The converter's entries (lower bin edges): 0.5 reads 1.98, 0.9 9.17.
        CHECK_THAT(cp::ratioFor(0.5f), WithinAbs(1.98f, 0.005f));
        CHECK_THAT(cp::ratioFor(0.9f), WithinAbs(9.17f, 0.01f));
        for (const float v : {0.1f, 0.37f, 0.62f, 0.95f})
        {
            CHECK_THAT(cp::slopeFor(cp::ratioFor(v)), WithinAbs(0.99f * v, 1e-6f));
        }
        CHECK_THAT(cp::exponentialRatioFor(0.5f), WithinRel(10.0f, 1e-6f));
    }
    SECTION("Attack 0.1-300 ms and Release 1-500 ms, exponential")
    {
        CHECK_THAT(cp::attackSecondsFor(0.0f), WithinRel(0.0001f, 1e-6f));
        CHECK_THAT(cp::attackSecondsFor(1.0f), WithinRel(0.3f, 1e-6f));
        CHECK_THAT(cp::attackSecondsFor(0.5f), WithinRel(std::sqrt(0.0001f * 0.3f), 1e-5f));
        CHECK_THAT(cp::releaseSecondsFor(0.0f), WithinRel(0.001f, 1e-6f));
        CHECK_THAT(cp::releaseSecondsFor(1.0f), WithinRel(0.5f, 1e-6f));
    }
    SECTION("The gain computer: none below, the slope above, the soft knee meeting both")
    {
        CHECK_THAT(cp::gainReductionDb(-25.0f, -20.0f, 0.75f, cp::Knee::hard, 6.0f), WithinULP(0.0f, 0));
        CHECK_THAT(cp::gainReductionDb(-10.0f, -20.0f, 0.75f, cp::Knee::hard, 6.0f), WithinRel(7.5f, 1e-6f));
        CHECK_THAT(cp::gainReductionDb(-23.0f, -20.0f, 0.75f, cp::Knee::soft, 6.0f), WithinAbs(0.0f, 1e-6f));
        CHECK_THAT(cp::gainReductionDb(-17.0f, -20.0f, 0.75f, cp::Knee::soft, 6.0f), WithinAbs(2.25f, 1e-5f));
        // At the threshold the soft knee is a quarter of the knee's half-width under the line.
        CHECK_THAT(cp::gainReductionDb(-20.0f, -20.0f, 0.75f, cp::Knee::soft, 6.0f), WithinAbs(0.75f * 0.75f, 1e-6f));
    }
    SECTION("A gain of 0 dB is exactly 1; the pole for tau and for the time to 90%")
    {
        CHECK_THAT(cp::gainFor(0.0f, 0.0f), WithinULP(1.0f, 0));
        CHECK_THAT(cp::gainFor(20.0f, 0.0f), WithinRel(0.1f, 1e-6f));
        // The flush threshold: below 2^-22 dB of reduction the gain already
        // rounds to 1, so flushing it to 0 changes nothing; at 2^-21 it doesn't.
        CHECK_THAT(cp::gainFor(0x1p-22f, 0.0f), WithinULP(1.0f, 0));
        CHECK(cp::gainFor(0x1p-21f, 0.0f) < 1.0f);
        const float a = cp::poleFor(0.01f, rate, cp::TimeMeaning::timeConstant);
        CHECK_THAT(std::pow(static_cast<double>(a), 480.0), WithinRel(std::exp(-1.0), 1e-4));
        const float b = cp::poleFor(0.01f, rate, cp::TimeMeaning::ninetyPercent);
        CHECK_THAT(std::pow(static_cast<double>(b), 480.0), WithinRel(0.1, 1e-3));
    }
}

TEST_CASE("Compressor candidates: 1:1 is the input to the bit, and so is a level under the threshold", "[compressor]")
{
    const auto input = stereoSine(330.0, 0.9, 6000);
    for (const auto& settings : settingsSpread())
    {
        if (settings.lookaheadSeconds > 0.0f || settings.oversampling != OversamplingFactor::none)
        {
            continue; // a latency: not the input itself
        }
        auto oneToOne = prepared(settings, {.thresholdDb = -30.0f, .ratio = 1.0f});
        CHECK(bitIdentical(render(oneToOne, input, 512), input));
        if (settings.knee == cp::Knee::hard && settings.makeUp == cp::MakeUp::none)
        {
            const auto quiet = stereoSine(330.0, 0.05, 6000); // -26 dBFS
            auto under = prepared(settings, {.thresholdDb = -20.0f, .ratio = 100.0f});
            CHECK(bitIdentical(render(under, quiet, 512), quiet));
        }
    }
}

TEST_CASE("Compressor candidates: the static curve", "[compressor]")
{
    // A steady level: a constant (DC) input settles on the curve exactly.
    for (const auto ballistics :
         {cp::Ballistics::logBranching, cp::Ballistics::logDecoupled, cp::Ballistics::linearLevel})
    {
        for (const float ratio : {2.0f, 4.0f, 100.0f})
        {
            const cp::Settings s{.ballistics = ballistics};
            auto p = prepared(s, {.thresholdDb = -20.0f, .ratio = ratio, .attackSeconds = 0.001f});
            const auto out = render(p, constant(0.5f, 0.5f, 48000), 512); // -6.02 dBFS
            const double inDb = db(0.5);
            const double expected = -20.0 + ((inDb + 20.0) / ratio);
            INFO("ratio " << ratio);
            CHECK_THAT(db(out.channel(0)[47999]), WithinAbs(expected, 1e-3));
            CHECK_THAT(db(out.channel(1)[47999]), WithinAbs(expected, 1e-3));
        }
    }
    SECTION("Automatic make-up keeps 0 dBFS at 0 dBFS")
    {
        auto p = prepared({.makeUp = cp::MakeUp::automatic}, {.thresholdDb = -30.0f, .ratio = 100.0f});
        const auto out = render(p, constant(1.0f, 1.0f, 48000), 512);
        CHECK_THAT(db(out.channel(0)[47999]), WithinAbs(0.0, 1e-3));
    }
    SECTION("The RMS detector reads a sine 3 dB under its peak")
    {
        auto p = prepared({.detector = cp::Detector::rms},
                          {.thresholdDb = -20.0f, .ratio = 100.0f, .attackSeconds = 0.001f, .releaseSeconds = 0.5f});
        const auto x = anoesis::test::sine(1000.0, rate, 48000, 1.0);
        Buffer mono{2, x.size()};
        std::ranges::copy(x, mono.channel(0).begin());
        std::ranges::copy(x, mono.channel(1).begin());
        const auto out = render(p, mono, 512);
        // The peak over the last 100 ms: about -20 + 3 dB.
        CHECK_THAT(db(peakIn(out.channel(0), 43200, 48000)), WithinAbs(-17.0, 0.3));
    }
}

TEST_CASE("Compressor candidates: the ballistics' times", "[compressor]")
{
    // A constant level stepping from under the threshold to 20 dB over it, and back.
    const std::size_t step = 24000;
    Buffer input = constant(0.01f, 0.01f, 96000);
    for (std::size_t i = step; i < 2 * step; ++i)
    {
        input.channel(0)[i] = 1.0f;
        input.channel(1)[i] = 1.0f;
    }
    constexpr double attack = 0.01;
    constexpr double release = 0.1;
    const auto timeToFraction = [&](const cp::Settings& s, std::size_t from, double fraction, bool rising)
    {
        auto p = prepared(s, {
                                 .thresholdDb = -20.0f,
                                 .ratio = 100.0f,
                                 .attackSeconds = static_cast<float>(attack),
                                 .releaseSeconds = static_cast<float>(release),
                             });
        Buffer b = input;
        double full = 0.0;
        std::vector<float> trace(b.numSamples());
        for (std::size_t i = 0; i < b.numSamples(); ++i)
        {
            p.process(b.block().subBlock(i, 1));
            trace[i] = p.gainReductionDbNow(0);
        }
        full = trace[(2 * step) - 1];
        for (std::size_t i = from; i < trace.size(); ++i)
        {
            const double reached = rising ? trace[i] / full : 1.0 - (trace[i] / full);
            if (reached >= fraction)
            {
                return static_cast<double>(i + 1 - from) / rate;
            }
        }
        return -1.0;
    };
    SECTION("logBranching: 63% of the reduction in the attack's tau, and back in the release's")
    {
        const cp::Settings s;
        CHECK_THAT(timeToFraction(s, step, 1.0 - std::exp(-1.0), true), WithinRel(attack, 0.01));
        CHECK_THAT(timeToFraction(s, 2 * step, 1.0 - std::exp(-1.0), false), WithinRel(release, 0.01));
    }
    SECTION("The time to 90% reading: 90% in the knob's time")
    {
        const cp::Settings s{.timeMeaning = cp::TimeMeaning::ninetyPercent};
        CHECK_THAT(timeToFraction(s, step, 0.9, true), WithinRel(attack, 0.01));
    }
    SECTION("logDecoupled: the attack's tau on the way up, slower than the release's on the way down")
    {
        const cp::Settings s{.ballistics = cp::Ballistics::logDecoupled};
        CHECK_THAT(timeToFraction(s, step, 1.0 - std::exp(-1.0), true), WithinRel(attack, 0.02));
        CHECK(timeToFraction(s, 2 * step, 1.0 - std::exp(-1.0), false) > release);
    }
}

TEST_CASE("Compressor candidates: the stereo link", "[compressor]")
{
    // A loud left, a quiet right.
    const auto input = constant(1.0f, 0.01f, 24000);
    SECTION("Linked: the right turned down by the left's reduction")
    {
        for (const auto link : {cp::StereoLink::maxLinked, cp::StereoLink::powerLinked})
        {
            auto p = prepared({.link = link}, {.thresholdDb = -20.0f, .ratio = 4.0f, .attackSeconds = 0.001f});
            const auto out = render(p, input, 512);
            CHECK_THAT(out.channel(1)[23999] / out.channel(0)[23999], WithinRel(0.01f, 1e-5f));
        }
    }
    SECTION("Unlinked: the right untouched")
    {
        auto p = prepared({.link = cp::StereoLink::unlinked}, {.thresholdDb = -20.0f, .ratio = 4.0f});
        const auto out = render(p, input, 512);
        CHECK_THAT(out.channel(1)[23999], WithinULP(0.01f, 0));
    }
}

TEST_CASE("Compressor candidates: the lookahead delays the audio, not the detector", "[compressor]")
{
    const cp::Settings s{.lookaheadSeconds = 0.001f};
    auto p = prepared(s, {.thresholdDb = -30.0f, .ratio = 1.0f});
    CHECK_THAT(p.latencySamples(), WithinULP(48.0f, 0));
    const auto input = stereoSine(330.0, 0.9, 4000);
    const auto out = render(p, input, 512);
    for (std::size_t i = 0; i < 48; ++i)
    {
        CHECK_THAT(out.channel(0)[i], WithinULP(0.0f, 0));
    }
    for (std::size_t i = 48; i < 4000; i += 97)
    {
        CHECK_THAT(out.channel(0)[i], WithinULP(input.channel(0)[i - 48], 0));
    }
}

TEST_CASE("Compressor candidates: stable at the extremes, at every rate", "[compressor]")
{
    for (const auto& settings : settingsSpread())
    {
        for (const float sampleRate : {44100.0f, 96000.0f, 192000.0f})
        {
            for (const Knobs& k : {
                     Knobs{.thresholdDb = -30.0f, .ratio = 100.0f, .attackSeconds = 0.0001f, .releaseSeconds = 0.001f},
                     Knobs{.thresholdDb = 0.0f, .ratio = 100.0f, .attackSeconds = 0.3f, .releaseSeconds = 0.5f},
                 })
            {
                auto p = prepared(settings, k, sampleRate);
                Buffer b{2, 20000};
                anoesis::dsp::Random random{7};
                for (std::size_t c = 0; c < 2; ++c)
                {
                    for (auto& v : b.channel(c))
                    {
                        v = 4.0f * random.nextBipolar(); // +12 dBFS
                    }
                }
                const auto out = render(p, b, 512);
                const double gainLimit = settings.makeUp == cp::MakeUp::automatic ? 31.7 : 1.0;
                const auto rms = [](std::span<const float> x)
                {
                    double e = 0.0;
                    for (const float v : x)
                    {
                        e += static_cast<double>(v) * static_cast<double>(v);
                    }
                    return std::sqrt(e / static_cast<double>(x.size()));
                };
                INFO("rate " << sampleRate << " oversampling " << static_cast<int>(settings.oversampling));
                CHECK(std::ranges::all_of(out.channel(0), [](float v) { return std::isfinite(v); }));
                // The gain never passes 1 (or the make-up): the level never
                // rises. The 2x round trip band-limits the noise, so its peaks
                // grow; at 1x the peak is bounded too.
                CHECK(rms(out.channel(0)) <= 1.0001 * gainLimit * rms(b.channel(0)));
                if (settings.oversampling == OversamplingFactor::none)
                {
                    CHECK(peakIn(out.channel(0), 0, 20000) <= 4.0 * gainLimit);
                }
            }
        }
    }
}

TEST_CASE("Compressor candidates: silence, at rest and mono", "[compressor]")
{
    SECTION("Silence in gives exact silence out, and the compressor is at rest")
    {
        for (const auto& settings : settingsSpread())
        {
            auto p = prepared(settings, {});
            const Buffer zero{2, 4000};
            CHECK(bitIdentical(render(p, zero, 512), zero));
            CHECK(p.isAtRest());
        }
    }
    SECTION("After a signal, at rest within the release's flush (500 ms release)")
    {
        for (const auto& settings : settingsSpread())
        {
            if (settings.flush == cp::Flush::never)
            {
                continue;
            }
            auto p = prepared(settings, {.thresholdDb = -30.0f, .ratio = 100.0f, .releaseSeconds = 0.5f});
            static_cast<void>(render(p, stereoSine(200.0, 1.0, 4800), 512));
            CHECK_FALSE(p.isAtRest());
            Buffer zero{2, 512};
            bool rested = false;
            for (std::size_t k = 0; k < (60 * 48000) / 512 && !rested; ++k)
            {
                p.process(zero.block());
                rested = p.isAtRest();
            }
            CHECK(rested);
        }
    }
    SECTION("A mono input stays mono")
    {
        const auto x = anoesis::test::sine(150.0, rate, 8000, 0.9);
        Buffer b{2, x.size()};
        std::ranges::copy(x, b.channel(0).begin());
        std::ranges::copy(x, b.channel(1).begin());
        for (const auto& settings : settingsSpread())
        {
            auto p = prepared(settings, {.thresholdDb = -25.0f, .ratio = 10.0f});
            const auto out = render(p, b, 512);
            CHECK(sameBits(std::span<const float>{out.channel(0)}, std::span<const float>{out.channel(1)}));
        }
    }
}

TEST_CASE("Compressor candidates: the switch", "[compressor]")
{
    const auto input = stereoSine(330.0, 0.9, 9000);
    SECTION("Off, it is the input to the bit")
    {
        for (const auto& settings : settingsSpread())
        {
            auto p = prepared(settings, {.thresholdDb = -30.0f, .ratio = 50.0f});
            p.setEnabledImmediately(false);
            CHECK(bitIdentical(render(p, input, 512), input));
        }
    }
    SECTION("Skip: switching on renders as a fresh processor from that sample")
    {
        const cp::Settings s{.switching = cp::Switching::skip};
        const Knobs k{.thresholdDb = -30.0f, .ratio = 50.0f};
        auto p = prepared(s, k);
        p.setEnabledImmediately(false);
        const auto out = render(p, input, 512, 3000);
        auto fresh = prepared(s, k);
        Buffer tail{2, 6000};
        for (std::size_t c = 0; c < 2; ++c)
        {
            std::copy(input.channel(c).begin() + 3000, input.channel(c).end(), tail.channel(c).begin());
        }
        const auto expected = render(fresh, tail, 512);
        for (std::size_t c = 0; c < 2; ++c)
        {
            CHECK(sameBits(std::span<const float>{out.channel(c)}.subspan(3000),
                           std::span<const float>{expected.channel(c)}));
        }
    }
    SECTION("Crossfade: switched off, the input to the bit once the fade is done")
    {
        for (const auto& settings : settingsSpread())
        {
            if (settings.switching != cp::Switching::crossfade)
            {
                continue;
            }
            auto p = prepared(settings, {.thresholdDb = -30.0f, .ratio = 50.0f});
            const auto out = render(p, input, 512, 2000);
            for (std::size_t c = 0; c < 2; ++c)
            {
                CHECK(sameBits(std::span<const float>{out.channel(c)}.subspan(2480),
                               std::span<const float>{input.channel(c)}.subspan(2480)));
            }
        }
    }
}

TEST_CASE("Compressor candidates: the output doesn't depend on the host's blocks", "[compressor]")
{
    const auto input = stereoSine(330.0, 0.8, 9000);
    for (const auto& settings : settingsSpread())
    {
        const Knobs k{.thresholdDb = -12.0f, .ratio = 6.0f};
        auto reference = prepared(settings, k);
        const auto expected = render(reference, input, 4096, 5000, 1234);
        for (const std::size_t block : {std::size_t{1}, std::size_t{37}})
        {
            auto p = prepared(settings, k, rate, 512);
            INFO("block " << block);
            CHECK(bitIdentical(render(p, input, block, 5000, 1234), expected));
        }
    }
}

TEST_CASE("Compressor candidates: a ramp across the switch off and on doesn't depend on the blocks", "[compressor]")
{
    const auto input = stereoSine(330.0, 0.8, 9000);
    for (const auto& settings : settingsSpread())
    {
        const auto run = [&](std::size_t block)
        {
            auto p = prepared(settings, {});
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
                    moveEveryKnob(p);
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

TEST_CASE("Compressor candidates: process doesn't allocate", "[compressor]")
{
    for (const auto& settings : settingsSpread())
    {
        const Knobs knobs;
        auto p = prepared(settings, knobs, rate, 512);
        Buffer buffer = stereoSine(110.0, 0.9, 512);
        std::size_t count = 0;
        {
            const anoesis::test::AllocationCounter counter;
            p.process(buffer.block());
            moveEveryKnob(p);
            p.setEnabled(false);
            p.process(buffer.block());
            p.setEnabled(true);
            p.process(buffer.block());
            count = counter.count();
        }
        CHECK(count == 0);
    }
}

TEST_CASE("Compressor candidates: the lifecycle contract", "[compressor]")
{
    const ProcessSpec spec{.sampleRate = rate, .maxBlockSize = 256, .numChannels = 2};
    for (const auto& settings : settingsSpread())
    {
        const auto make = [&]
        {
            cp::Compressor p{settings};
            p.setThresholdDbImmediately(-24.0f);
            p.setRatioImmediately(8.0f);
            p.setAttackSeconds(0.002f);
            p.setReleaseSeconds(0.05f);
            return p;
        };
        CHECK(anoesis::test::checkLifecycleContract(make, spec, 3000).passed());
    }
}
