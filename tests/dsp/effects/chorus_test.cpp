// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Tests of the library's chorus/flanger (M1.7 task 3, stage 2;
// docs/dsp/chorus.md#as-built): the laws, and dsp::effects::Chorus bit for
// bit the stage-1 prototype in its decided settings (chorus_candidates.hpp,
// Settings{}) at host blocks 1, 37 and 4096, with the deliberate breaks
// each told apart; off, silence, at rest, the knobs' clamps, mono,
// allocation and the lifecycle contract.

#include "chorus_candidates.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/effects/chorus.hpp>

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/lifecycle.hpp>
#include <anoesis/test/signals.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <vector>

namespace fx = anoesis::dsp::effects;
namespace proto = anoesis::test::chorus;
using anoesis::dsp::ProcessSpec;
using anoesis::test::bitIdentical;
using anoesis::test::Buffer;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinULP;

namespace
{

constexpr float rate = 48000.0f;

/// A stereo test signal: a swelling mix of two tones on the left, a sine on
/// the right.
Buffer probe(std::size_t n)
{
    Buffer b{2, n};
    const auto a = anoesis::test::sine(110.0, rate, n, 0.5);
    const auto c = anoesis::test::sine(1730.0, rate, n, 0.2);
    const auto right = anoesis::test::sine(517.0, rate, n, 0.6);
    for (std::size_t i = 0; i < n; ++i)
    {
        const float swell = 0.3f + (0.7f * static_cast<float>(i) / static_cast<float>(n));
        b.channel(0)[i] = (a[i] + c[i]) * swell;
        b.channel(1)[i] = right[i] * (1.3f - swell);
    }
    return b;
}

struct Knobs
{
    float delay = 12.0f;
    float depth = 0.6f;
    float rateHz = 1.3f;
    float feedback = 0.5f;
    bool dual = false;
    float width = 0.8f;
    float dryWet = 0.5f;
};

/// A script of events at host samples, applied to either processor.
struct Event
{
    std::size_t at = 0;
    enum class What : std::uint8_t
    {
        delay,
        depth,
        rateHz,
        feedback,
        dual,
        width,
        dryWet,
        enabled,
    } what = What::delay;
    float value = 0.0f;
};

const std::vector<Event>& script()
{
    using enum Event::What;
    static const std::vector<Event> events{
        {.at = 600, .what = delay, .value = 25.0f},    {.at = 1100, .what = depth, .value = 0.9f},
        {.at = 1500, .what = dual, .value = 1.0f},     {.at = 1900, .what = feedback, .value = 1.0f},
        {.at = 2300, .what = rateHz, .value = 7.0f},   {.at = 2600, .what = enabled, .value = 0.0f},
        {.at = 3100, .what = width, .value = 0.0f},    {.at = 3900, .what = enabled, .value = 1.0f},
        {.at = 4400, .what = delay, .value = 60.0f},   {.at = 4700, .what = depth, .value = 1.5f},
        {.at = 5000, .what = rateHz, .value = 40.0f},  {.at = 5300, .what = dryWet, .value = 1.0f},
        {.at = 5600, .what = dual, .value = 0.0f},     {.at = 5900, .what = delay, .value = -3.0f},
        {.at = 6100, .what = depth, .value = -1.0f},   {.at = 6600, .what = feedback, .value = -1.0f},
        {.at = 7000, .what = delay, .value = 7.0f},    {.at = 7300, .what = width, .value = 3.0f},
        {.at = 7600, .what = rateHz, .value = 0.001f}, {.at = 7900, .what = dryWet, .value = 0.4f},
        {.at = 8300, .what = depth, .value = 0.7f},    {.at = 8800, .what = rateHz, .value = 3.0f},
    };
    return events;
}

template <typename P>
void apply(P& p, const Event& e)
{
    switch (e.what)
    {
    case Event::What::delay:
        p.setDelay(e.value);
        break;
    case Event::What::depth:
        p.setDepth(e.value);
        break;
    case Event::What::rateHz:
        p.setRateHz(e.value);
        break;
    case Event::What::feedback:
        p.setFeedback(e.value);
        break;
    case Event::What::dual:
        p.setDual(e.value > 0.5f);
        break;
    case Event::What::width:
        p.setWidth(e.value);
        break;
    case Event::What::dryWet:
        p.setDryWet(e.value);
        break;
    case Event::What::enabled:
        p.setEnabled(e.value > 0.5f);
        break;
    }
}

/// Renders `input` in host blocks of `block` samples, split at each event.
template <typename P>
Buffer render(P& p, const Buffer& input, std::size_t block, const std::vector<Event>& events)
{
    Buffer out = input;
    const auto all = out.block();
    const auto n = out.numSamples();
    std::size_t next = 0;
    std::size_t at = 0;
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
    p.setDelayImmediately(k.delay);
    p.setDepthImmediately(k.depth);
    p.setRateHz(k.rateHz);
    p.setFeedbackImmediately(k.feedback);
    p.setDualImmediately(k.dual);
    p.setWidthImmediately(k.width);
    p.setDryWetImmediately(k.dryWet);
}

fx::Chorus library(const Knobs& k, std::size_t maxBlock = 4096)
{
    fx::Chorus p;
    setKnobs(p, k);
    p.prepare({.sampleRate = rate, .maxBlockSize = maxBlock, .numChannels = 2});
    return p;
}

proto::Chorus prototype(const proto::Settings& settings, const Knobs& k)
{
    proto::Chorus p{settings};
    setKnobs(p, k);
    p.prepare({.sampleRate = rate, .maxBlockSize = 4096, .numChannels = 2});
    return p;
}

} // namespace

TEST_CASE("Chorus: the laws are the prototype's to the bit", "[chorus]")
{
    for (int d = 0; d <= 40; ++d)
    {
        for (int i = 0; i <= 100; i += 5)
        {
            for (int j = -100; j <= 100; j += 5)
            {
                const auto delay = static_cast<float>(d) + 0.37f;
                const float depth = 0.01f * static_cast<float>(i);
                const float m = 0.01f * static_cast<float>(j);
                REQUIRE_THAT(fx::chorusDelayMs(delay, depth, m),
                             WithinULP(proto::delayAt(proto::DepthLaw::offset, 10.0f, delay, depth, m), 0));
            }
        }
    }
    for (std::size_t c = 0; c < 2; ++c)
    {
        for (std::size_t s = 0; s < fx::chorusStageCount; ++s)
        {
            CHECK(fx::chorusQuarter(c, s) == proto::quarterOf(proto::Phases::opposite, c, s));
        }
    }
    STATIC_REQUIRE(fx::chorusStageCount == proto::numStages);
    STATIC_REQUIRE(fx::chorusSweepMs > 0.0f);
    CHECK_THAT(fx::chorusMinDelayMs, WithinULP(proto::minDelayMs, 0));
    CHECK_THAT(fx::chorusMaxDelayMs, WithinULP(proto::maxDelayMs, 0));
    CHECK_THAT(fx::chorusMinRateHz, WithinULP(proto::minRateHz, 0));
    CHECK_THAT(fx::chorusMaxRateHz, WithinULP(proto::maxRateHz, 0));
    // The sweep keeps the read moving forwards at the top rate: pi A f < 1.
    CHECK(std::numbers::pi * 0.001 * fx::chorusSweepMs * fx::chorusMaxRateHz < 1.0);
}

TEST_CASE("Chorus: bit for bit the prototype's decided settings at any host block", "[chorus]")
{
    const auto input = probe(12000);
    const proto::Settings decided;
    const Knobs defaults;
    const Knobs bottom{.delay = 1.0f, .depth = 0.0f, .feedback = 0.0f, .dryWet = 0.3f};
    const Knobs top{
        .delay = 40.0f,
        .depth = 1.0f,
        .rateHz = 27.5f,
        .feedback = 1.0f,
        .dual = true,
        .width = 1.0f,
        .dryWet = 1.0f,
    };
    for (const auto& k : {defaults, bottom, top})
    {
        auto reference = prototype(decided, k);
        const auto expected = render(reference, input, 4096, script());
        for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
        {
            auto p = library(k);
            INFO("Delay " << k.delay << ", block " << block);
            CHECK(bitIdentical(render(p, input, block, script()), expected));
        }
    }
}

TEST_CASE("Chorus: the deliberate breaks are each told apart", "[chorus]")
{
    // The bit-for-bit test above would catch each undecided setting: the
    // library differs from the prototype under every one.
    const auto input = probe(12000);
    struct Break
    {
        const char* name = "";
        proto::Settings settings;
    };
    using anoesis::dsp::OversamplingFactor;
    std::vector<Break> breaks;
    const auto add = [&breaks](const char* name, const proto::Settings& settings)
    {
        breaks.push_back({.name = name, .settings = settings});
    };
    add("linear interpolation", {.interpolation = proto::Interpolation::linear});
    add("sinc interpolation", {.interpolation = proto::Interpolation::sinc});
    add("the sweep about Delay", {.depthLaw = proto::DepthLaw::centre});
    add("the sweep in proportion", {.depthLaw = proto::DepthLaw::proportional});
    add("a 5 ms sweep", {.depthMs = 5.0f});
    add("L/R in quadrature", {.phases = proto::Phases::quadrature});
    add("a triangle LFO", {.lfoShape = proto::LfoShape::triangle});
    add("the LFO's 32-sample grid", {.lfoUpdate = proto::LfoUpdate::grid});
    add("the LFO exact at every 2x sample", {.lfoUpdate = proto::LfoUpdate::innerExact});
    add("Dual's half sum", {.dualSum = proto::DualSum::half});
    add("negative feedback", {.feedbackSign = proto::FeedbackSign::negative});
    add("k 0.95", {.kMax = 0.95f});
    add("peak compensation", {.compensation = proto::Compensation::peak});
    add("power compensation", {.compensation = proto::Compensation::power});
    add("Width on the output", {.widthPlace = proto::WidthPlace::output});
    add("a tap crossfade for Delay", {.delayChange = proto::DelayChange::crossfade});
    add("10 ms line ramps", {.lineRampSeconds = 0.01f});
    add("skipped ramps", {.rampSeconds = 0.0f});
    add("a skip switch", {.switching = proto::Switching::skip});
    add("no write fade", {.fadeWrites = false});
    add("1x", {.factor = OversamplingFactor::none});
    REQUIRE(breaks.size() == 21);
    for (const auto& b : breaks)
    {
        auto reference = prototype(b.settings, {});
        auto p = library({});
        INFO(b.name);
        CHECK_FALSE(bitIdentical(render(p, input, 512, script()), render(reference, input, 512, script())));
    }
}

TEST_CASE("Chorus: off is the input to the bit, and costs no state", "[chorus]")
{
    const auto input = probe(4096);
    auto p = library({});
    p.setEnabledImmediately(false);
    CHECK_FALSE(p.enabled());
    CHECK(p.isAtRest());
    CHECK(bitIdentical(render(p, input, 512, {}), input));
}

TEST_CASE("Chorus: silence gives silence, and the chorus comes to rest", "[chorus]")
{
    SECTION("Silence from the start")
    {
        auto p = library({.feedback = 1.0f, .dual = true}, 512);
        const Buffer silence{2, 4096};
        CHECK(bitIdentical(render(p, silence, 512, {}), silence));
        CHECK(p.isAtRest());
    }
    SECTION("After a tone, at rest with its writes flushed (table 10: 4.6 s at Delay 40 ms, Feedback 50%)")
    {
        auto p = library({.delay = 40.0f, .depth = 0.5f, .feedback = 0.5f, .dual = true}, 512);
        static_cast<void>(render(p, probe(4800), 512, {}));
        CHECK_FALSE(p.isAtRest());
        const Buffer silence{2, std::size_t{6} * 48000};
        const auto out = render(p, silence, 512, {});
        CHECK(p.isAtRest());
        for (std::size_t c = 0; c < 2; ++c)
        {
            CHECK_THAT(out.channel(c)[out.numSamples() - 1], WithinULP(0.0f, 0));
        }
    }
}

TEST_CASE("Chorus: the knobs clamp to their ranges, and the latency is the oversampler's", "[chorus]")
{
    const auto input = probe(4096);
    auto over = library({
        .delay = 90.0f,
        .depth = 2.0f,
        .rateHz = 100.0f,
        .feedback = 3.0f,
        .width = 2.0f,
        .dryWet = 1.5f,
    });
    auto top = library({
        .delay = 40.0f,
        .depth = 1.0f,
        .rateHz = 27.5f,
        .feedback = 1.0f,
        .width = 1.0f,
        .dryWet = 1.0f,
    });
    CHECK(bitIdentical(render(over, input, 512, {}), render(top, input, 512, {})));

    auto under = library({
        .delay = -5.0f,
        .depth = -1.0f,
        .rateHz = -2.0f,
        .feedback = -1.0f,
        .width = -1.0f,
        .dryWet = -1.0f,
    });
    auto bottom = library({
        .delay = 1.0f,
        .depth = 0.0f,
        .rateHz = 0.01f,
        .feedback = 0.0f,
        .width = 0.0f,
        .dryWet = 0.0f,
    });
    CHECK(bitIdentical(render(under, input, 512, {}), render(bottom, input, 512, {})));

    CHECK_THAT(top.latencySamples(), WithinAbs(3.18, 0.01));
}

TEST_CASE("Chorus: a mono input stays mono at Width 0, in one stage and in Dual", "[chorus]")
{
    Buffer mono{2, 4096};
    const auto x = anoesis::test::sine(220.0, rate, 4096, 0.8);
    std::ranges::copy(x, mono.channel(0).begin());
    std::ranges::copy(x, mono.channel(1).begin());
    for (const bool dual : {false, true})
    {
        auto p = library({.depth = 1.0f, .rateHz = 3.0f, .dual = dual, .width = 0.0f});
        const auto out = render(p, mono, 512, {});
        CHECK(std::ranges::equal(out.channel(0), out.channel(1)));
    }
}

TEST_CASE("Chorus: process doesn't allocate", "[chorus]")
{
    const Knobs defaults;
    auto p = library(defaults, 512);
    Buffer buffer = probe(512);
    std::size_t count = 0;
    {
        const anoesis::test::AllocationCounter counter;
        p.process(buffer.block());
        p.setDelay(30.0f);
        p.setDepth(1.0f);
        p.setDual(true);
        p.setRateHz(9.0f);
        p.process(buffer.block());
        p.setEnabled(false);
        p.process(buffer.block());
        p.setEnabled(true);
        p.process(buffer.block());
        count = counter.count();
    }
    CHECK(count == 0);
}

TEST_CASE("Chorus: the lifecycle contract", "[chorus]")
{
    const ProcessSpec spec{.sampleRate = rate, .maxBlockSize = 256, .numChannels = 2};
    const auto make = []
    {
        fx::Chorus p;
        setKnobs(p, {.dual = true});
        return p;
    };
    CHECK(anoesis::test::checkLifecycleContract(make, spec, 3000).passed());
}

TEST_CASE("Chorus: a knob moved during the switch-off's fade doesn't make the output depend on the blocks", "[chorus]")
{
    // Found in stage 2 (both the prototype and the library had it): the
    // ramps ran on to the end of the host's block in which the fade ended,
    // and then stood still while off, so after switching on again a ramp in
    // progress resumed from a point that depended on the blocks.
    const auto input = probe(9000);
    const std::vector<Event> events{
        {.at = 1000, .what = Event::What::enabled, .value = 0.0f},
        {.at = 1200, .what = Event::What::delay, .value = 30.0f},
        {.at = 1300, .what = Event::What::depth, .value = 1.0f},
        {.at = 3000, .what = Event::What::enabled, .value = 1.0f},
    };
    const proto::Settings decided;
    auto reference = prototype(decided, {});
    const auto expected = render(reference, input, 4096, events);
    for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
    {
        auto p = library({});
        INFO("block " << block);
        CHECK(bitIdentical(render(p, input, block, events), expected));
    }
}
