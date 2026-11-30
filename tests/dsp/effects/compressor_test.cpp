// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Tests of the library's compressor (M1.7 task 7, stage 2;
// docs/dsp/compressor.md#as-built): the laws, the peak detector behind its
// interface, and dsp::effects::Compressor bit for bit the stage-1 prototype
// in its decided settings (compressor_candidates.hpp, Settings{}) at host
// blocks 1, 37 and 4096 at three rates, with the deliberate breaks each told
// apart; off, 1:1 and a level under the threshold, the static curve, the
// times, the link, silence, at rest, the knobs' clamps, mono, allocation and
// the lifecycle contract.

#include "compressor_candidates.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/effects/compressor.hpp>
#include <anoesis/dsp/math/random.hpp>

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/lifecycle.hpp>
#include <anoesis/test/signals.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fx = anoesis::dsp::effects;
namespace proto = anoesis::test::compressor;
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

/// A stereo test signal: a swelling mix of two tones and noise on the left,
/// a sine on the right, both crossing the thresholds the tests use, with a
/// burst near full scale in the middle.
Buffer probe(std::size_t n, float sampleRate = rate)
{
    Buffer b{2, n};
    const auto a = anoesis::test::sine(173.0, sampleRate, n, 0.5);
    const auto c = anoesis::test::sine(6100.0, sampleRate, n, 0.2);
    const auto right = anoesis::test::sine(517.0, sampleRate, n, 0.6);
    anoesis::dsp::Random random{17};
    for (std::size_t i = 0; i < n; ++i)
    {
        const float swell = 0.05f + (0.95f * static_cast<float>(i) / static_cast<float>(n));
        const float burst = i > n / 2 && i < (n / 2) + 600 ? 1.6f : 1.0f;
        b.channel(0)[i] = burst * (((a[i] + c[i]) * swell) + (0.05f * random.nextBipolar()));
        b.channel(1)[i] = right[i] * (1.05f - swell);
    }
    return b;
}

/// `x` followed by `silence` samples of silence.
Buffer withTail(const Buffer& x, std::size_t silence)
{
    Buffer b{2, x.numSamples() + silence};
    for (std::size_t c = 0; c < 2; ++c)
    {
        std::ranges::copy(x.channel(c), b.channel(c).begin());
    }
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
    float thresholdDb = -18.0f;
    float ratio = 6.0f;
    float attackSeconds = 0.003f;
    float releaseSeconds = 0.06f;
};

/// A script of events at host samples, applied to either processor.
struct Event
{
    std::size_t at = 0;
    enum class What : std::uint8_t
    {
        threshold,
        ratio,
        attack,
        release,
        enabled,
    } what = What::threshold;
    float value = 0.0f;
};

/// Every knob moved; Threshold and Ratio during their own ramps; values past
/// both ends of every range; the switch off with knobs moved during its fade
/// and on again; a fast attack and release, then a slow one.
const std::vector<Event>& script()
{
    using enum Event::What;
    static const std::vector<Event> events{
        {.at = 400, .what = threshold, .value = -27.0f},
        {.at = 900, .what = threshold, .value = -9.0f}, // during the first's 50 ms ramp
        {.at = 1500, .what = ratio, .value = 40.0f},
        {.at = 2000, .what = ratio, .value = 2.5f}, // during its own ramp
        {.at = 2600, .what = attack, .value = 0.0001f},
        {.at = 3100, .what = release, .value = 0.002f},
        {.at = 3800, .what = threshold, .value = -45.0f}, // past the bottom
        {.at = 4400, .what = ratio, .value = 500.0f},     // past the top
        {.at = 5000, .what = enabled, .value = 0.0f},
        {.at = 5100, .what = threshold, .value = -24.0f}, // during the fade
        {.at = 5200, .what = attack, .value = 0.02f},
        {.at = 5300, .what = ratio, .value = 12.0f},
        {.at = 5800, .what = enabled, .value = 1.0f},
        {.at = 6400, .what = attack, .value = 0.0f},    // past the bottom
        {.at = 6900, .what = release, .value = 9.0f},   // past the top
        {.at = 7500, .what = threshold, .value = 3.0f}, // past the top
        {.at = 8100, .what = ratio, .value = 0.2f},     // past the bottom
        {.at = 8700, .what = attack, .value = 2.0f},    // past the top
        {.at = 9300, .what = release, .value = -1.0f},  // past the bottom
        {.at = 9600, .what = threshold, .value = -20.0f},
        {.at = 9900, .what = ratio, .value = 8.0f},
        {.at = 10200, .what = release, .value = 0.05f},
    };
    return events;
}

template <typename P>
void apply(P& p, const Event& e)
{
    switch (e.what)
    {
    case Event::What::threshold:
        p.setThresholdDb(e.value);
        break;
    case Event::What::ratio:
        p.setRatio(e.value);
        break;
    case Event::What::attack:
        p.setAttackSeconds(e.value);
        break;
    case Event::What::release:
        p.setReleaseSeconds(e.value);
        break;
    case Event::What::enabled:
        p.setEnabled(e.value > 0.5f);
        break;
    }
}

/// Renders `input` through `p` in host blocks of `block` samples, the
/// script's events at their samples.
template <typename P>
Buffer render(P& p, const Buffer& input, std::size_t block, const std::vector<Event>& events)
{
    Buffer out = input;
    auto const all = out.block();
    std::size_t at = 0;
    std::size_t next = 0;
    const auto n = out.numSamples();
    while (at < n)
    {
        while (next < events.size() && events[next].at == at)
        {
            apply(p, events[next]);
            ++next;
        }
        auto end = std::min(n, at + block);
        if (next < events.size() && events[next].at < end)
        {
            end = events[next].at;
        }
        p.process(all.subBlock(at, end - at));
        at = end;
    }
    return out;
}

template <typename P>
void setKnobs(P& p, const Knobs& k)
{
    p.setThresholdDbImmediately(k.thresholdDb);
    p.setRatioImmediately(k.ratio);
    p.setAttackSeconds(k.attackSeconds);
    p.setReleaseSeconds(k.releaseSeconds);
}

fx::Compressor library(const Knobs& k, std::size_t maxBlock = 4096, float sampleRate = rate)
{
    fx::Compressor p;
    setKnobs(p, k);
    p.prepare({.sampleRate = sampleRate, .maxBlockSize = maxBlock, .numChannels = 2});
    return p;
}

proto::Compressor prototype(const proto::Settings& s, const Knobs& k, float sampleRate = rate)
{
    proto::Compressor p{s};
    setKnobs(p, k);
    p.prepare({.sampleRate = sampleRate, .maxBlockSize = 4096, .numChannels = 2});
    return p;
}

double db(double amplitude)
{
    return 20.0 * std::log10(amplitude);
}

} // namespace

TEST_CASE("Compressor: the decided settings are the prototype's defaults", "[compressor]")
{
    // The bit-for-bit tests compare against Settings{}: these pin it to the
    // decision (docs/dsp/compressor.md#the-decision).
    const proto::Settings s;
    CHECK(s.detector == proto::Detector::peak);
    CHECK(s.ballistics == proto::Ballistics::logBranching);
    CHECK(s.knee == proto::Knee::hard);
    CHECK(s.link == proto::StereoLink::maxLinked);
    CHECK(s.timeMeaning == proto::TimeMeaning::timeConstant);
    CHECK(s.makeUp == proto::MakeUp::none);
    CHECK_THAT(s.lookaheadSeconds, WithinULP(0.0f, 0));
    CHECK(s.oversampling == OversamplingFactor::none);
    CHECK(s.switching == proto::Switching::crossfade);
    CHECK(s.flush == proto::Flush::gainUlp);
    CHECK_THAT(s.rampSeconds, WithinULP(fx::compressorRampSeconds, 0));
    CHECK_THAT(fx::compressorRampSeconds, WithinULP(0.05f, 0));
    CHECK_THAT(proto::fadeSeconds, WithinULP(fx::compressorFadeSeconds, 0));
    CHECK_THAT(proto::flushLevelsFor(s.flush).gainReduction, WithinULP(fx::compressorReductionFlushDb, 0));
    CHECK_THAT(fx::compressorReductionFlushDb, WithinULP(0x1p-22f, 0));
    CHECK_THAT(proto::minThresholdDb, WithinULP(fx::compressorMinThresholdDb, 0));
    CHECK_THAT(proto::maxThresholdDb, WithinULP(fx::compressorMaxThresholdDb, 0));
    CHECK_THAT(proto::minRatio, WithinULP(fx::compressorMinRatio, 0));
    CHECK_THAT(proto::maxRatio, WithinULP(fx::compressorMaxRatio, 0));
    CHECK_THAT(proto::minAttackSeconds, WithinULP(fx::compressorMinAttackSeconds, 0));
    CHECK_THAT(proto::maxAttackSeconds, WithinULP(fx::compressorMaxAttackSeconds, 0));
    CHECK_THAT(proto::minReleaseSeconds, WithinULP(fx::compressorMinReleaseSeconds, 0));
    CHECK_THAT(proto::maxReleaseSeconds, WithinULP(fx::compressorMaxReleaseSeconds, 0));
    CHECK_THAT(proto::ratioSlopeAtTop, WithinULP(fx::compressorRatioSlopeAtTop, 0));
}

TEST_CASE("Compressor: the laws are the prototype's to the bit", "[compressor]")
{
    for (int i = 0; i <= 200; ++i)
    {
        const float v = static_cast<float>(i) / 200.0f;
        REQUIRE_THAT(fx::compressorThresholdDbFor(v), WithinULP(proto::thresholdDbFor(v), 0));
        REQUIRE_THAT(fx::compressorRatioFor(v), WithinULP(proto::ratioFor(v), 0));
        REQUIRE_THAT(fx::compressorAttackSecondsFor(v), WithinULP(proto::attackSecondsFor(v), 0));
        REQUIRE_THAT(fx::compressorReleaseSecondsFor(v), WithinULP(proto::releaseSecondsFor(v), 0));
        const float ratio = 0.5f + (v * 120.0f); // past both ends
        REQUIRE_THAT(fx::compressorSlopeFor(ratio), WithinULP(proto::slopeFor(ratio), 0));
        const float threshold = -32.0f + (v * 33.0f);
        REQUIRE_THAT(fx::compressorQuietBelow(threshold),
                     WithinULP(proto::quietBelow(threshold, proto::Knee::hard, 6.0f), 0));
        for (const float level : {-60.0f, -25.3f, -10.0f, -0.7f, 0.0f, 4.2f})
        {
            for (const float slope : {0.0f, 0.5f, 0.75f, 0.99f})
            {
                REQUIRE_THAT(fx::compressorGainReductionDb(level, threshold, slope),
                             WithinULP(proto::gainReductionDb(level, threshold, slope, proto::Knee::hard, 6.0f), 0));
            }
        }
        const float seconds = 0.00005f + (v * 0.6f);
        for (const float fs : {44100.0f, 48000.0f, 96000.0f})
        {
            REQUIRE_THAT(fx::compressorPoleFor(seconds, fs),
                         WithinULP(proto::poleFor(seconds, fs, proto::TimeMeaning::timeConstant), 0));
        }
        const float reduction = v * 40.0f;
        REQUIRE_THAT(fx::compressorGainFor(reduction), WithinULP(proto::gainFor(reduction, 0.0f), 0));
    }
    // Below the flush threshold the gain is already 1, so the flush changes
    // no output sample.
    CHECK_THAT(fx::compressorGainFor(0.0f), WithinULP(1.0f, 0));
    CHECK_THAT(fx::compressorGainFor(fx::compressorReductionFlushDb), WithinULP(1.0f, 0));
}

TEST_CASE("Compressor: the peak detector meets the detector interface, the prototype's to the bit", "[compressor]")
{
    STATIC_REQUIRE(fx::CompressorDetector<fx::PeakLogDetector>);
    const proto::Settings decided;
    const proto::FlushLevels flush = proto::flushLevelsFor(decided.flush);
    const proto::Poles poles{
        .attack = proto::poleFor(0.002f, rate, proto::TimeMeaning::timeConstant),
        .release = proto::poleFor(0.04f, rate, proto::TimeMeaning::timeConstant),
    };
    fx::PeakLogDetector d;
    d.setPoles(poles.attack, poles.release);
    CHECK(d.isClear());
    proto::DetectorState reference;
    anoesis::dsp::Random random{5};
    const float threshold = -15.0f;
    const float slope = proto::slopeFor(9.0f);
    const float quiet = fx::PeakLogDetector::quietBelow(threshold);
    // 20,000 samples loud, then 60,000 silent: from about 15 dB to the flush
    // is 18 release time constants (0.72 s at 40 ms).
    for (int i = 0; i < 80000; ++i)
    {
        // Loud, then silent: the reduction rises, then decays through the flush.
        const float x = i < 20000 ? std::fabs(random.nextBipolar()) : 0.0f;
        const float a = d.step(x, threshold, slope, quiet);
        const float b = reference.step(x, threshold, slope, quiet, decided, poles, flush);
        REQUIRE_THAT(a, WithinULP(b, 0));
        REQUIRE_THAT(d.reductionDb(), WithinULP(b, 0));
    }
    CHECK(d.isClear());
    CHECK(reference.isClear());
}

TEST_CASE("Compressor: bit for bit the prototype's decided settings at any host block", "[compressor]")
{
    const auto input = withTail(probe(11000), 3000);
    const Knobs defaults;
    const Knobs top{.thresholdDb = 0.0f, .ratio = 100.0f, .attackSeconds = 0.3f, .releaseSeconds = 0.5f};
    const Knobs bottom{.thresholdDb = -30.0f, .ratio = 1.0f, .attackSeconds = 0.0001f, .releaseSeconds = 0.001f};
    const proto::Settings decided;
    for (const float fs : {44100.0f, 48000.0f, 96000.0f})
    {
        for (const auto& k : {defaults, top, bottom})
        {
            auto reference = prototype(decided, k, fs);
            const auto expected = render(reference, input, 4096, script());
            for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
            {
                auto p = library(k, 4096, fs);
                INFO(fs << " Hz, Threshold " << k.thresholdDb << ", block " << block);
                CHECK(bitIdentical(render(p, input, block, script()), expected));
            }
        }
    }
}

TEST_CASE("Compressor: the deliberate breaks are each told apart", "[compressor]")
{
    // The bit-for-bit test above would catch each undecided setting: the
    // library differs from the prototype under every one, in its output or
    // (the flushes, which change no output sample by design) in when it
    // comes to rest.
    const auto input = withTail(probe(11000), 3000);
    struct Break
    {
        const char* name = "";
        proto::Settings settings;
    };
    const std::vector<Break> breaks{
        {.name = "the RMS detector", .settings = {.detector = proto::Detector::rms}},
        {.name = "log decoupled", .settings = {.ballistics = proto::Ballistics::logDecoupled}},
        {.name = "linear level", .settings = {.ballistics = proto::Ballistics::linearLevel}},
        {.name = "a soft knee", .settings = {.knee = proto::Knee::soft}},
        {.name = "power-linked", .settings = {.link = proto::StereoLink::powerLinked}},
        {.name = "unlinked", .settings = {.link = proto::StereoLink::unlinked}},
        {.name = "the time to 90%", .settings = {.timeMeaning = proto::TimeMeaning::ninetyPercent}},
        {.name = "automatic make-up", .settings = {.makeUp = proto::MakeUp::automatic}},
        {.name = "a 1 ms lookahead", .settings = {.lookaheadSeconds = 0.001f}},
        {.name = "2x", .settings = {.oversampling = OversamplingFactor::two}},
        {.name = "10 ms ramps", .settings = {.rampSeconds = 0.01f}},
        {.name = "stepped knobs", .settings = {.rampSeconds = 0.0f}},
        {.name = "a skip switch", .settings = {.switching = proto::Switching::skip}},
    };
    REQUIRE(breaks.size() == 13);
    const Knobs k;
    // A break told apart means something only if the decided settings are
    // not: on this input the library is the decided prototype, to the bit,
    // and it compresses (the output isn't the input).
    const proto::Settings decided;
    {
        auto reference = prototype(decided, k);
        auto p = library(k);
        const auto out = render(p, input, 512, script());
        REQUIRE(bitIdentical(out, render(reference, input, 512, script())));
        REQUIRE_FALSE(bitIdentical(out, input));
    }
    for (const auto& b : breaks)
    {
        auto reference = prototype(b.settings, k);
        auto p = library(k);
        INFO(b.name);
        CHECK_FALSE(bitIdentical(render(p, input, 512, script()), render(reference, input, 512, script())));
    }
    SECTION("The flushes: the same output, at rest at different times")
    {
        // 30 dB of reduction, then silence at Release 500 ms: the library is
        // at rest by 9.4 s (the reduction under 2^-22 dB), the prototype
        // flushed at FLT_MIN or never is not, and the decided one is.
        const Knobs slow{.thresholdDb = -30.0f, .ratio = 100.0f, .attackSeconds = 0.001f, .releaseSeconds = 0.5f};
        const auto tone = anoesis::test::sine(200.0, rate, 48000, 1.0);
        Buffer loud{2, tone.size()};
        std::ranges::copy(tone, loud.channel(0).begin());
        std::ranges::copy(tone, loud.channel(1).begin());
        const Buffer silence{2, std::size_t{48000} * 19 / 2};
        auto p = library(slow, 4096);
        static_cast<void>(render(p, loud, 4096, {}));
        CHECK_FALSE(p.isAtRest());
        const auto out = render(p, silence, 4096, {});
        CHECK(p.isAtRest());
        for (const auto f : {proto::Flush::gainUlp, proto::Flush::fltMin, proto::Flush::never})
        {
            auto q = prototype({.flush = f}, slow);
            static_cast<void>(render(q, loud, 4096, {}));
            CHECK(bitIdentical(render(q, silence, 4096, {}), out));
            INFO("flush " << static_cast<int>(f));
            CHECK(q.isAtRest() == (f == proto::Flush::gainUlp));
        }
    }
}

TEST_CASE("Compressor: off is the input to the bit, and so are 1:1 and a level under the threshold", "[compressor]")
{
    const auto input = probe(6000);
    SECTION("Switched off")
    {
        auto p = library({.thresholdDb = -30.0f, .ratio = 100.0f});
        p.setEnabledImmediately(false);
        CHECK_FALSE(p.enabled());
        CHECK(p.isAtRest());
        CHECK(bitIdentical(render(p, input, 512, {}), input));
    }
    SECTION("1:1 at the lowest threshold")
    {
        auto p = library({.thresholdDb = -30.0f, .ratio = 1.0f});
        CHECK(bitIdentical(render(p, input, 512, {}), input));
    }
    SECTION("100:1 with everything under the threshold")
    {
        auto p = library({.thresholdDb = 0.0f, .ratio = 100.0f});
        const auto quiet = constant(0.9f, -0.95f, 4000);
        CHECK(bitIdentical(render(p, quiet, 512, {}), quiet));
        auto q = library({.thresholdDb = -30.0f, .ratio = 100.0f});
        CHECK_FALSE(bitIdentical(render(q, quiet, 512, {}), quiet)); // and over it, it compresses
    }
}

TEST_CASE("Compressor: the static curve, the times and the link", "[compressor]")
{
    SECTION("A steady level settles on T + (L - T) / R")
    {
        for (const float ratio : {2.0f, 4.0f, 100.0f})
        {
            auto p = library({.thresholdDb = -20.0f, .ratio = ratio, .attackSeconds = 0.001f});
            const auto out = render(p, constant(0.5f, 0.5f, 48000), 512, {});
            const double expected = -20.0 + ((db(0.5) + 20.0) / ratio);
            INFO("ratio " << ratio);
            CHECK_THAT(db(out.channel(0)[47999]), WithinAbs(expected, 1e-3));
            CHECK_THAT(db(out.channel(1)[47999]), WithinAbs(expected, 1e-3));
        }
    }
    SECTION("63% of a rise in the attack's time constant, and of the fall in the release's")
    {
        constexpr std::size_t step = 24000;
        auto p = library({.thresholdDb = -20.0f, .ratio = 100.0f, .attackSeconds = 0.01f, .releaseSeconds = 0.1f});
        Buffer b{2, 1};
        std::vector<float> trace(3 * step);
        for (std::size_t i = 0; i < trace.size(); ++i)
        {
            const float v = i >= step && i < 2 * step ? 1.0f : 0.01f;
            b.channel(0)[0] = v;
            b.channel(1)[0] = v;
            p.process(b.block());
            trace[i] = p.gainReductionDb();
        }
        const float full = trace[(2 * step) - 1];
        CHECK_THAT(full, WithinAbs(19.8f, 1e-3f));
        const auto timeTo = [&](std::size_t from, bool rising)
        {
            for (std::size_t i = from; i < trace.size(); ++i)
            {
                const double reached = rising ? trace[i] / full : 1.0 - (trace[i] / full);
                if (reached >= 1.0 - std::exp(-1.0))
                {
                    return static_cast<double>(i + 1 - from) / rate;
                }
            }
            return -1.0;
        };
        CHECK_THAT(timeTo(step, true), WithinRel(0.01, 0.01));
        CHECK_THAT(timeTo(2 * step, false), WithinRel(0.1, 0.01));
    }
    SECTION("Linked: a loud left turns the right down by the same gain")
    {
        auto p = library({.thresholdDb = -20.0f, .ratio = 4.0f, .attackSeconds = 0.001f});
        const auto out = render(p, constant(1.0f, 0.01f, 24000), 512, {});
        CHECK_THAT(out.channel(1)[23999] / out.channel(0)[23999], WithinRel(0.01f, 1e-5f));
        CHECK_THAT(db(out.channel(0)[23999]), WithinAbs(-15.0, 1e-3));
    }
}

TEST_CASE("Compressor: silence gives silence, and the compressor comes to rest", "[compressor]")
{
    SECTION("Silence from the start")
    {
        auto p = library({.thresholdDb = -30.0f, .ratio = 100.0f}, 512);
        const Buffer silence{2, 4096};
        CHECK(bitIdentical(render(p, silence, 512, {}), silence));
        CHECK(p.isAtRest());
    }
    SECTION("After 30 dB of reduction, at rest within 9.4 s at Release 500 ms, the output exactly 0")
    {
        auto p = library({.thresholdDb = -30.0f, .ratio = 100.0f, .releaseSeconds = 0.5f}, 512);
        static_cast<void>(render(p, probe(48000), 512, {}));
        CHECK_FALSE(p.isAtRest());
        CHECK(p.gainReductionDb() > 10.0f);
        const Buffer silence{2, std::size_t{48000} * 47 / 5};
        const auto out = render(p, silence, 512, {});
        CHECK(p.isAtRest());
        CHECK_THAT(p.gainReductionDb(), WithinULP(0.0f, 0));
        CHECK(bitIdentical(out, silence));
    }
}

TEST_CASE("Compressor: the knobs clamp to their ranges, and there is no latency", "[compressor]")
{
    const auto input = probe(6000);
    const auto same = [&](const Knobs& a, const Knobs& b)
    {
        auto p = library(a);
        auto q = library(b);
        return bitIdentical(render(p, input, 512, {}), render(q, input, 512, {}));
    };
    CHECK(same({.thresholdDb = -45.0f, .ratio = 500.0f, .attackSeconds = 0.0f, .releaseSeconds = 0.0f},
               {.thresholdDb = -30.0f, .ratio = 100.0f, .attackSeconds = 0.0001f, .releaseSeconds = 0.001f}));
    CHECK(same({.thresholdDb = 6.0f, .ratio = 0.1f, .attackSeconds = 5.0f, .releaseSeconds = 9.0f},
               {.thresholdDb = 0.0f, .ratio = 1.0f, .attackSeconds = 0.3f, .releaseSeconds = 0.5f}));
    CHECK(same({.thresholdDb = -24.0f, .ratio = 10.0f, .attackSeconds = 5.0f, .releaseSeconds = 9.0f},
               {.thresholdDb = -24.0f, .ratio = 10.0f, .attackSeconds = 0.3f, .releaseSeconds = 0.5f}));
    // And the top setting compresses: the clamps compare something.
    CHECK_FALSE(same({.thresholdDb = -30.0f, .ratio = 100.0f}, {.thresholdDb = -30.0f, .ratio = 1.0f}));
    CHECK_THAT(fx::Compressor::latencySamples(), WithinULP(0.0f, 0));
}

TEST_CASE("Compressor: a mono input stays mono", "[compressor]")
{
    Buffer mono{2, 6000};
    const auto x = anoesis::test::sine(150.0, rate, 6000, 0.9);
    std::ranges::copy(x, mono.channel(0).begin());
    std::ranges::copy(x, mono.channel(1).begin());
    auto p = library({.thresholdDb = -25.0f, .ratio = 10.0f});
    const auto out = render(p, mono, 512, {});
    CHECK(std::ranges::equal(out.channel(0), out.channel(1)));
    CHECK_FALSE(bitIdentical(out, mono)); // it compressed
}

TEST_CASE("Compressor: process doesn't allocate", "[compressor]")
{
    const Knobs defaults;
    auto p = library(defaults, 512);
    Buffer buffer = probe(512);
    std::size_t count = 0;
    {
        const anoesis::test::AllocationCounter counter;
        p.process(buffer.block());
        p.setThresholdDb(-29.0f);
        p.setRatio(80.0f);
        p.setAttackSeconds(0.0002f);
        p.setReleaseSeconds(0.4f);
        p.process(buffer.block());
        p.setEnabled(false);
        p.process(buffer.block());
        p.setEnabled(true);
        p.process(buffer.block());
        count = counter.count();
    }
    CHECK(count == 0);
}

TEST_CASE("Compressor: the lifecycle contract", "[compressor]")
{
    const ProcessSpec spec{.sampleRate = rate, .maxBlockSize = 256, .numChannels = 2};
    const auto make = []
    {
        fx::Compressor p;
        setKnobs(p, {.thresholdDb = -24.0f, .ratio = 8.0f, .attackSeconds = 0.002f, .releaseSeconds = 0.05f});
        return p;
    };
    CHECK(anoesis::test::checkLifecycleContract(make, spec, 3000).passed());
}

TEST_CASE("Compressor: a knob moved during the switch-off's fade doesn't make the output depend on the blocks",
          "[compressor]")
{
    // The chorus's stage-2 finding, kept: the ramps stop where the fade does.
    const auto input = probe(9000);
    const std::vector<Event> events{
        {.at = 1000, .what = Event::What::enabled, .value = 0.0f},
        {.at = 1200, .what = Event::What::threshold, .value = -29.0f},
        {.at = 1300, .what = Event::What::ratio, .value = 50.0f},
        {.at = 3000, .what = Event::What::enabled, .value = 1.0f},
    };
    const proto::Settings decided;
    const Knobs defaults;
    auto reference = prototype(decided, defaults);
    const auto expected = render(reference, input, 4096, events);
    for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
    {
        auto p = library(defaults);
        INFO("block " << block);
        CHECK(bitIdentical(render(p, input, block, events), expected));
    }
}
