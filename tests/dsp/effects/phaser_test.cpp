// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Tests of the library's phaser (M1.7 task 2, stage 2;
// docs/dsp/phaser.md#as-built): the laws and the stage interface, and
// dsp::effects::Phaser bit for bit the stage-1 prototype in its decided
// settings (phaser_candidates.hpp, Settings{}) at host blocks 1, 37 and
// 4096, Hz and synced, with the deliberate breaks each told apart; off,
// silence, at rest, the knobs' clamps, mono, allocation and the lifecycle
// contract.

#include "phaser_candidates.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/core/denormals.hpp>
#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/effects/phaser.hpp>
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
namespace proto = anoesis::test::phaser;
using anoesis::dsp::ProcessSpec;
using anoesis::test::bitIdentical;
using anoesis::test::Buffer;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using Catch::Matchers::WithinULP;

namespace
{

constexpr float rate = 48000.0f;

/// A stereo test signal: a swelling saw-like mix on the left, a sine on the
/// right, so the notches and the feedback's peaks are crossed.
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
    float center = 4.0f;
    float spread = 2.0f;
    float offset = 3.0f;
    float width = 0.8f;
    float feedback = 0.6f;
    float dryWet = 0.5f;
    float lfoGain = 5.0f;
    float lfoHz = 1.5f;
};

/// A script of events at host samples, applied to either processor.
struct Event
{
    std::size_t at = 0;
    enum class What : std::uint8_t
    {
        center,
        spread,
        offset,
        width,
        feedback,
        dryWet,
        lfoGain,
        lfoHz,
        enabled,
    } what = What::center;
    float value = 0.0f;
};

const std::vector<Event>& script()
{
    using enum Event::What;
    static const std::vector<Event> events{
        {.at = 600, .what = center, .value = 7.5f},    {.at = 1100, .what = spread, .value = 8.0f},
        {.at = 1700, .what = offset, .value = -6.0f},  {.at = 2300, .what = feedback, .value = 1.0f},
        {.at = 2600, .what = enabled, .value = 0.0f},  {.at = 3100, .what = width, .value = 0.0f},
        {.at = 3900, .what = enabled, .value = 1.0f},  {.at = 4400, .what = center, .value = 14.0f},
        {.at = 4700, .what = lfoGain, .value = 10.0f}, {.at = 5000, .what = lfoHz, .value = 6.0f},
        {.at = 5300, .what = dryWet, .value = 1.0f},   {.at = 5900, .what = spread, .value = -2.0f},
        {.at = 6100, .what = center, .value = -3.0f},  {.at = 6600, .what = offset, .value = 25.0f},
        {.at = 7000, .what = center, .value = 4.2f},   {.at = 7300, .what = feedback, .value = -1.0f},
        {.at = 7600, .what = lfoGain, .value = 0.0f},  {.at = 7900, .what = width, .value = 3.0f},
    };
    return events;
}

template <typename P>
void apply(P& p, const Event& e)
{
    switch (e.what)
    {
    case Event::What::center:
        p.setCenter(e.value);
        break;
    case Event::What::spread:
        p.setSpread(e.value);
        break;
    case Event::What::offset:
        p.setOffset(e.value);
        break;
    case Event::What::width:
        p.setWidth(e.value);
        break;
    case Event::What::feedback:
        p.setFeedback(e.value);
        break;
    case Event::What::dryWet:
        p.setDryWet(e.value);
        break;
    case Event::What::lfoGain:
        p.setLfoGain(e.value);
        break;
    case Event::What::lfoHz:
        p.setLfoRateHz(e.value);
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
    p.setCenterImmediately(k.center);
    p.setSpreadImmediately(k.spread);
    p.setOffsetImmediately(k.offset);
    p.setWidthImmediately(k.width);
    p.setFeedbackImmediately(k.feedback);
    p.setDryWetImmediately(k.dryWet);
    p.setLfoGain(k.lfoGain);
    p.setLfoRateHz(k.lfoHz);
}

fx::Phaser library(const Knobs& k, std::size_t maxBlock = 4096)
{
    fx::Phaser p;
    setKnobs(p, k);
    p.prepare({.sampleRate = rate, .maxBlockSize = maxBlock, .numChannels = 2});
    return p;
}

proto::Phaser prototype(const proto::Settings& settings, const Knobs& k)
{
    proto::Phaser p{settings};
    setKnobs(p, k);
    p.prepare({.sampleRate = rate, .maxBlockSize = 4096, .numChannels = 2});
    return p;
}

} // namespace

TEST_CASE("Phaser: the laws are the prototype's to the bit", "[phaser]")
{
    for (int i = -300; i <= 1300; ++i)
    {
        const float u = 0.01f * static_cast<float>(i);
        REQUIRE_THAT(fx::phaserCenterLog2(u), WithinULP(proto::centerLog2(u), 0));
        for (std::size_t k = 0; k < fx::phaserStageCount; ++k)
        {
            REQUIRE_THAT(fx::phaserStageOctaves(k, u), WithinULP(proto::stageOctaves(k, u), 0));
        }
        for (std::size_t c = 0; c < 2; ++c)
        {
            REQUIRE_THAT(fx::phaserChannelOctaves(c, u),
                         WithinULP(proto::channelOctaves(proto::OffsetSplit::symmetric, c, u), 0));
        }
    }
    STATIC_REQUIRE(fx::phaserStageCount == 6);
    CHECK_THAT(std::exp2(fx::phaserCenterLog2(0.0f)), WithinRel(20.0f, 1e-6f));
    CHECK_THAT(std::exp2(fx::phaserCenterLog2(10.0f)), WithinRel(20000.0f, 1e-5f));
}

TEST_CASE("Phaser: a first-order stage is an allpass whose linear form predicts it", "[phaser]")
{
    STATIC_REQUIRE(fx::PhaserStage<fx::FirstOrderAllpass>);
    anoesis::dsp::Random random{3};
    for (int i = 0; i < 1000; ++i)
    {
        const float g = 0.001f + (10.0f * random.nextUnipolar());
        const auto c = fx::FirstOrderAllpass::coefficients(g);
        CHECK_THAT(c.g, WithinULP(g / (1.0f + g), 0));
        fx::FirstOrderAllpass stage;
        for (int j = 0; j < 8; ++j)
        {
            static_cast<void>(stage.process(c, random.nextBipolar()));
        }
        const float u = random.nextBipolar();
        const float predicted = (fx::FirstOrderAllpass::gain(c) * u) + stage.offset(c);
        CHECK_THAT(stage.process(c, u), WithinAbs(predicted, 1e-5));
    }
    fx::FirstOrderAllpass stage;
    CHECK(stage.atRest());
    static_cast<void>(stage.process(fx::FirstOrderAllpass::coefficients(0.5f), 1e-39f));
    stage.flush();
    CHECK(stage.atRest());
}

TEST_CASE("Phaser: bit for bit the prototype's decided settings at any host block", "[phaser]")
{
    const auto input = probe(9000);
    const proto::Settings decided;
    const Knobs defaults;
    const Knobs bottom{.center = 0.5f, .spread = 0.0f, .feedback = 0.0f, .lfoGain = 0.0f};
    const Knobs top{
        .center = 9.8f,
        .spread = 10.0f,
        .offset = -10.0f,
        .feedback = 1.0f,
        .dryWet = 1.0f,
        .lfoGain = 10.0f,
        .lfoHz = 12.0f,
    };
    for (const auto& k : {defaults, bottom, top})
    {
        auto reference = prototype(decided, k);
        const auto expected = render(reference, input, 4096, script());
        for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
        {
            auto p = library(k);
            INFO("CenterFreq " << k.center << ", block " << block);
            CHECK(bitIdentical(render(p, input, block, script()), expected));
        }
    }
}

TEST_CASE("Phaser: a synced LFO rate is the prototype's to the bit", "[phaser]")
{
    using anoesis::dsp::NoteValue;
    const auto input = probe(9000);
    const auto increment = anoesis::dsp::notePhaseIncrement(NoteValue::dotted(1, 8), 128.0, rate);
    const proto::Settings decided;
    const Knobs defaults;
    auto reference = prototype(decided, defaults);
    reference.setLfoPhaseIncrement(increment);
    const auto expected = render(reference, input, 4096, {});
    for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
    {
        auto p = library({});
        p.setLfoPhaseIncrement(increment);
        CHECK(bitIdentical(render(p, input, block, {}), expected));
    }
}

TEST_CASE("Phaser: the deliberate breaks are each told apart", "[phaser]")
{
    // The bit-for-bit test above would catch each undecided setting: the
    // library differs from the prototype under every one.
    const auto input = probe(9000);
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
    add("second-order stages", {.order = proto::StageOrder::second});
    add("a per-stage prewarp", {.warp = proto::Warp::tan});
    add("no prewarp", {.warp = proto::Warp::linear});
    add("every 2x sample", {.update = proto::Update::innerSample});
    add("the 32-sample grid", {.update = proto::Update::grid});
    add("a unit-delay loop", {.loop = proto::Loop::unitDelay});
    add("peak compensation", {.compensation = proto::Compensation::peak});
    add("power compensation", {.compensation = proto::Compensation::power});
    add("no loop highpass", {.loopHighpassHz = 0.0f});
    add("a 100 Hz loop highpass", {.loopHighpassHz = 100.0f});
    add("k 0.98", {.kMax = 0.98f});
    add("the depth law", {.mixLaw = proto::MixLaw::depth});
    add("Width on the output", {.widthPlace = proto::WidthPlace::output});
    add("LR Offset all on the right", {.offsetSplit = proto::OffsetSplit::right});
    add("a triangle LFO", {.lfoWaveform = anoesis::dsp::LfoWaveform::triangle});
    add("1x", {.factor = OversamplingFactor::none});
    add("skipped ramps", {.rampSeconds = 0.0f});
    add("a skip switch", {.switching = proto::Switching::skip});
    REQUIRE(breaks.size() == 18);
    for (const auto& b : breaks)
    {
        auto reference = prototype(b.settings, {});
        auto p = library({});
        INFO(b.name);
        CHECK_FALSE(bitIdentical(render(p, input, 512, script()), render(reference, input, 512, script())));
    }
}

TEST_CASE("Phaser: a knob moved during the switch-off's fade doesn't make the output depend on the blocks", "[phaser]")
{
    // Found by the chorus's stage 2 (2026-11-29): the ramps ran on to the end
    // of the host's block in which the fade ended, and then stood still
    // while off, so after switching on again the ramp resumed from a point
    // that depended on the blocks. Fixed in the library and the prototype.
    const auto input = probe(9000);
    const std::vector<Event> events{
        {.at = 1000, .what = Event::What::enabled, .value = 0.0f},
        {.at = 1200, .what = Event::What::center, .value = 8.0f},
        {.at = 1300, .what = Event::What::feedback, .value = 1.0f},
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

TEST_CASE("Phaser: off is the input to the bit, and costs no state", "[phaser]")
{
    const auto input = probe(4096);
    auto p = library({});
    p.setEnabledImmediately(false);
    CHECK_FALSE(p.enabled());
    CHECK(p.isAtRest());
    CHECK(bitIdentical(render(p, input, 512, {}), input));
}

TEST_CASE("Phaser: silence gives silence, and the phaser comes to rest", "[phaser]")
{
    SECTION("Silence from the start")
    {
        auto p = library({.feedback = 1.0f, .lfoGain = 10.0f}, 512);
        const Buffer silence{2, 4096};
        CHECK(bitIdentical(render(p, silence, 512, {}), silence));
        CHECK(p.isAtRest());
    }
    SECTION("After a tone, at rest with its states flushed (table 10: 1.2 s at Feedback 50%)")
    {
        auto p = library({.feedback = 0.5f}, 512);
        static_cast<void>(render(p, probe(4800), 512, {}));
        CHECK_FALSE(p.isAtRest());
        const Buffer silence{2, std::size_t{2} * 48000};
        const auto out = render(p, silence, 512, {});
        CHECK(p.isAtRest());
        for (std::size_t c = 0; c < 2; ++c)
        {
            CHECK_THAT(out.channel(c)[out.numSamples() - 1], WithinULP(0.0f, 0));
        }
    }
}

TEST_CASE("Phaser: at rest with denormals flushed, as on the audio thread", "[phaser]")
{
    // The slowest states it has: CenterFreq, Spread and LR Offset at their
    // ends and a high rate. They stop decaying above FLT_MIN, where their
    // next step is a denormal.
    const anoesis::dsp::ScopedFlushDenormals noDenormals;
    fx::Phaser p;
    p.setCenterImmediately(0.0f);
    p.setSpreadImmediately(10.0f);
    p.setOffsetImmediately(-10.0f);
    p.setFeedbackImmediately(0.5f);
    p.setDryWetImmediately(0.5f);
    p.prepare({.sampleRate = 192000.0f, .maxBlockSize = 4096, .numChannels = 2});
    auto block = probe(4096);
    p.process(block.block());
    Buffer silence{2, 4096};
    std::size_t blocks = 0;
    for (; blocks < 2000 && !p.isAtRest(); ++blocks)
    {
        silence = Buffer{2, 4096};
        p.process(silence.block());
    }
    CAPTURE(blocks);
    CHECK(p.isAtRest());
}

TEST_CASE("Phaser: a ramp of its own length is the 10 ms ramp's, in its samples", "[phaser]")
{
    const auto play = [](const auto& move, float sampleRate)
    {
        fx::Phaser p;
        p.setCenterImmediately(2.0f);
        p.setDryWetImmediately(0.5f);
        p.prepare({.sampleRate = sampleRate, .maxBlockSize = 512, .numChannels = 2});
        move(p);
        auto b = probe(512);
        p.process(b.block());
        return b;
    };
    const auto own = play([](fx::Phaser& p) { p.rampCenter(14.0f, 480); }, rate); // held to 10
    CHECK(bitIdentical(own, play([](fx::Phaser& p) { p.setCenter(10.0f); }, rate)));
    CHECK_FALSE(bitIdentical(own, play([](fx::Phaser& p) { p.rampCenter(10.0f, 32); }, rate)));
}

TEST_CASE("Phaser: the knobs clamp to their ranges, and the latency is the oversampler's", "[phaser]")
{
    const auto input = probe(4096);
    auto over = library({
        .center = 25.0f,
        .spread = 11.0f,
        .offset = 40.0f,
        .width = 2.0f,
        .feedback = 3.0f,
        .dryWet = 1.5f,
        .lfoGain = 30.0f,
    });
    auto top = library({
        .center = 10.0f,
        .spread = 10.0f,
        .offset = 10.0f,
        .width = 1.0f,
        .feedback = 1.0f,
        .dryWet = 1.0f,
        .lfoGain = 10.0f,
    });
    CHECK(bitIdentical(render(over, input, 512, {}), render(top, input, 512, {})));

    auto under = library({
        .center = -5.0f,
        .spread = -1.0f,
        .offset = -40.0f,
        .width = -1.0f,
        .feedback = -1.0f,
        .dryWet = -1.0f,
        .lfoGain = -3.0f,
    });
    auto bottom = library({
        .center = 0.0f,
        .spread = 0.0f,
        .offset = -10.0f,
        .width = 0.0f,
        .feedback = 0.0f,
        .dryWet = 0.0f,
        .lfoGain = 0.0f,
    });
    CHECK(bitIdentical(render(under, input, 512, {}), render(bottom, input, 512, {})));

    CHECK_THAT(top.latencySamples(), WithinAbs(3.18, 0.01));
}

TEST_CASE("Phaser: a mono input stays mono at LR Offset 0, and at any offset at Width 0", "[phaser]")
{
    Buffer mono{2, 4096};
    const auto x = anoesis::test::sine(220.0, rate, 4096, 0.8);
    std::ranges::copy(x, mono.channel(0).begin());
    std::ranges::copy(x, mono.channel(1).begin());
    for (const auto& k : {Knobs{.offset = 0.0f, .width = 1.0f}, Knobs{.offset = 7.0f, .width = 0.0f}})
    {
        auto p = library(k);
        const auto out = render(p, mono, 512, {});
        CHECK(std::ranges::equal(out.channel(0), out.channel(1)));
    }
}

TEST_CASE("Phaser: process doesn't allocate", "[phaser]")
{
    const Knobs defaults;
    auto p = library(defaults, 512);
    Buffer buffer = probe(512);
    std::size_t count = 0;
    {
        const anoesis::test::AllocationCounter counter;
        p.process(buffer.block());
        p.setCenter(9.0f);
        p.setSpread(7.0f);
        p.setFeedback(1.0f);
        p.setLfoPhaseIncrement(std::uint64_t{1} << 40U);
        p.process(buffer.block());
        p.setEnabled(false);
        p.process(buffer.block());
        p.setEnabled(true);
        p.process(buffer.block());
        count = counter.count();
    }
    CHECK(count == 0);
}

TEST_CASE("Phaser: the lifecycle contract", "[phaser]")
{
    const ProcessSpec spec{.sampleRate = rate, .maxBlockSize = 256, .numChannels = 2};
    const auto make = []
    {
        fx::Phaser p;
        setKnobs(p, {});
        return p;
    };
    CHECK(anoesis::test::checkLifecycleContract(make, spec, 3000).passed());
}
