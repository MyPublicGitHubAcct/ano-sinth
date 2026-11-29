// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Tests of the library's reverb (M1.7 task 5, stage 2;
// docs/dsp/reverb.md#as-built): the laws and the loop filter, the FDN tank
// behind its interface, and dsp::effects::Reverb bit for bit the stage-1
// prototype in its decided settings (reverb_candidates.hpp, Settings{}) at
// host blocks 1, 37 and 4096 at three rates, with the deliberate breaks each
// told apart; off, Dry/Wet 0, silence, at rest, the knobs' clamps, mono,
// allocation and the lifecycle contract.

#include "reverb_candidates.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/effects/reverb.hpp>
#include <anoesis/dsp/math/random.hpp>

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/lifecycle.hpp>
#include <anoesis/test/signals.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace fx = anoesis::dsp::effects;
namespace proto = anoesis::test::reverb;
using anoesis::dsp::ProcessSpec;
using anoesis::test::bitIdentical;
using anoesis::test::Buffer;
using Catch::Matchers::WithinULP;

namespace
{

constexpr float rate = 48000.0f;

/// A stereo test signal: a swelling mix of two tones and noise on the left,
/// a sine on the right.
Buffer probe(std::size_t n, float sampleRate = rate)
{
    Buffer b{2, n};
    const auto a = anoesis::test::sine(173.0, sampleRate, n, 0.5);
    const auto c = anoesis::test::sine(6100.0, sampleRate, n, 0.2);
    const auto right = anoesis::test::sine(517.0, sampleRate, n, 0.6);
    anoesis::dsp::Random random{17};
    for (std::size_t i = 0; i < n; ++i)
    {
        const float swell = 0.3f + (0.7f * static_cast<float>(i) / static_cast<float>(n));
        b.channel(0)[i] = ((a[i] + c[i]) * swell) + (0.05f * random.nextBipolar());
        b.channel(1)[i] = right[i] * (1.3f - swell);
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

struct Knobs
{
    float size = 0.5f;
    float damp = 0.3f;
    float predelayMs = 20.0f;
    float width = 1.0f;
    float dryWet = 0.4f;
};

/// A script of events at host samples, applied to either processor.
struct Event
{
    std::size_t at = 0;
    enum class What : std::uint8_t
    {
        size,
        damp,
        predelay,
        width,
        dryWet,
        enabled,
    } what = What::size;
    float value = 0.0f;
};

/// Every knob moved, PreDelay changed during its own fade, the switch off
/// with knobs moved during its fade and on again, out-of-range values, and
/// Size back to 0 at the end so the tail reaches the flush threshold.
const std::vector<Event>& script()
{
    using enum Event::What;
    static const std::vector<Event> events{
        {.at = 400, .what = size, .value = 0.9f},       {.at = 800, .what = predelay, .value = 150.0f},
        {.at = 1000, .what = predelay, .value = 3.0f},  {.at = 1300, .what = damp, .value = 1.0f},
        {.at = 1700, .what = width, .value = 0.0f},     {.at = 2100, .what = dryWet, .value = 1.0f},
        {.at = 2500, .what = enabled, .value = 0.0f},   {.at = 2600, .what = size, .value = 0.2f},
        {.at = 2650, .what = predelay, .value = 80.0f}, {.at = 3200, .what = enabled, .value = 1.0f},
        {.at = 3600, .what = damp, .value = -2.0f},     {.at = 4000, .what = size, .value = 7.0f},
        {.at = 4400, .what = width, .value = 0.6f},     {.at = 4800, .what = predelay, .value = 900.0f},
        {.at = 5200, .what = dryWet, .value = 0.25f},   {.at = 5600, .what = damp, .value = 0.55f},
        {.at = 6000, .what = predelay, .value = -5.0f}, {.at = 6400, .what = size, .value = 0.35f},
        {.at = 7300, .what = width, .value = 1.4f},     {.at = 8400, .what = size, .value = 0.0f},
    };
    return events;
}

template <typename P>
void apply(P& p, const Event& e)
{
    switch (e.what)
    {
    case Event::What::size:
        p.setSize(e.value);
        break;
    case Event::What::damp:
        p.setDamp(e.value);
        break;
    case Event::What::predelay:
        p.setPredelay(e.value);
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
    p.setSizeImmediately(k.size);
    p.setDampImmediately(k.damp);
    p.setPredelayImmediately(k.predelayMs);
    p.setWidthImmediately(k.width);
    p.setDryWetImmediately(k.dryWet);
}

fx::Reverb library(const Knobs& k, std::size_t maxBlock = 4096, float sampleRate = rate)
{
    fx::Reverb p;
    setKnobs(p, k);
    p.prepare({.sampleRate = sampleRate, .maxBlockSize = maxBlock, .numChannels = 2});
    return p;
}

proto::Reverb prototype(const proto::Settings& s, const Knobs& k, float sampleRate = rate)
{
    proto::Reverb p{s};
    setKnobs(p, k);
    p.prepare({.sampleRate = sampleRate, .maxBlockSize = 4096, .numChannels = 2});
    return p;
}

} // namespace

TEST_CASE("Reverb: the decided settings are the prototype's defaults", "[reverb]")
{
    // The bit-for-bit tests compare against Settings{}: these pin it to the
    // decision (docs/dsp/reverb.md#the-decision).
    const proto::Settings s;
    CHECK(s.topology == proto::Topology::fdn);
    CHECK(s.sizeLaw == proto::SizeLaw::decayTime);
    CHECK(s.dampLaw == proto::DampLaw::decayShelf);
    CHECK(s.input == proto::Input::stereo);
    CHECK(s.level == proto::Level::half);
    CHECK(s.modulated);
    CHECK(s.scaleToRate);
    CHECK(s.mixLaw == proto::MixLaw::equalPower);
    CHECK(s.predelayChange == proto::PredelayChange::crossfade);
    CHECK(s.loopUpdate == proto::LoopUpdate::grid);
    CHECK(s.switching == proto::Switching::crossfade);
    CHECK(s.fadeWrites);
    CHECK_THAT(s.rampSeconds, WithinULP(fx::reverbRampSeconds, 0));
    CHECK_THAT(s.minDecaySeconds, WithinULP(fx::reverbMinDecaySeconds, 0));
    CHECK_THAT(s.maxDecaySeconds, WithinULP(fx::reverbMaxDecaySeconds, 0));
    CHECK_THAT(s.maxDampRatio, WithinULP(fx::reverbMaxDampRatio, 0));
    CHECK_THAT(s.crossoverHz, WithinULP(fx::reverbCrossoverHz, 0));
    // The decided flush is 2^-30; the prototype's default is FLT_MIN, so the
    // comparisons below set it.
    CHECK_THAT(fx::reverbFlushThreshold, WithinULP(0x1p-30f, 0));
}

TEST_CASE("Reverb: the laws are the prototype's to the bit", "[reverb]")
{
    const proto::Settings s;
    for (int i = 0; i <= 100; ++i)
    {
        const float v = static_cast<float>(i) / 100.0f;
        REQUIRE_THAT(fx::reverbDecaySecondsFor(v), WithinULP(proto::decaySecondsFor(s, v), 0));
        for (const float length : {1307.0f, 2963.0f, 6451.0f})
        {
            const float t60 = proto::decaySecondsFor(s, v);
            REQUIRE_THAT(fx::reverbPassGain(length, rate, t60), WithinULP(proto::gainForDecay(length, rate, t60), 0));
        }
        for (const float fs : {44100.0f, 48000.0f, 96000.0f})
        {
            const float g0 = proto::gainForDecay(2113.0f, fs, proto::decaySecondsFor(s, 0.6f));
            const auto a = fx::reverbLoopFilterFor(g0, fx::reverbDampRatioFor(v), fx::reverbShelfPole(fs));
            const auto b = proto::loopFilterFor(s, g0, v, fs);
            REQUIRE_THAT(a.a, WithinULP(b.a, 0));
            REQUIRE_THAT(a.b, WithinULP(b.b, 0));
            REQUIRE_THAT(a.b1, WithinULP(b.b1, 0));
        }
    }
    SECTION("Damp 0 is the gain alone")
    {
        const auto f = fx::reverbLoopFilterFor(0.93f, fx::reverbDampRatioFor(0.0f), fx::reverbShelfPole(rate));
        CHECK_THAT(f.a, WithinULP(0.0f, 0));
        CHECK_THAT(f.b1, WithinULP(0.0f, 0));
        CHECK_THAT(f.b, WithinULP(0.93f, 0));
    }
    SECTION("The Hadamard transform")
    {
        std::array<float, 8> a{0.3f, -1.2f, 0.7f, 2.0f, -0.4f, 0.05f, 1.1f, -0.9f};
        auto b = a;
        fx::hadamard8(a);
        proto::hadamard8(b);
        for (std::size_t k = 0; k < 8; ++k)
        {
            CHECK_THAT(a[k], WithinULP(b[k], 0));
        }
    }
}

TEST_CASE("Reverb: the FDN tank meets the tank interface", "[reverb]")
{
    STATIC_REQUIRE(fx::ReverbTank<fx::Fdn8>);
    fx::Fdn8 tank;
    tank.prepare(rate / fx::Fdn8::referenceRate, rate, fx::reverbFlushThreshold);
    const auto loops = tank.loops();
    REQUIRE(loops.size() == 8);
    // The lengths in seconds: 1307-2963 samples at 44.1 kHz, scaled.
    CHECK(loops[0].length == static_cast<std::size_t>(std::lround(1307.0f * rate / 44100.0f)));
    CHECK(loops[7].length == static_cast<std::size_t>(std::lround(2963.0f * rate / 44100.0f)));
    CHECK(tank.isSilent());
}

TEST_CASE("Reverb: bit for bit the prototype's decided settings at any host block", "[reverb]")
{
    const auto input = withTail(probe(10000), 4000);
    const Knobs defaults;
    const Knobs top{.size = 1.0f, .damp = 1.0f, .predelayMs = 200.0f, .width = 1.0f, .dryWet = 1.0f};
    const Knobs bottom{.size = 0.0f, .damp = 0.0f, .predelayMs = 0.0f, .width = 0.0f, .dryWet = 0.1f};
    const proto::Settings decided{.flushBelow = fx::reverbFlushThreshold};
    for (const float fs : {44100.0f, 48000.0f, 96000.0f})
    {
        for (const auto& k : {defaults, top, bottom})
        {
            auto reference = prototype(decided, k, fs);
            const auto expected = render(reference, input, 4096, script());
            for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
            {
                auto p = library(k, 4096, fs);
                INFO(fs << " Hz, Size " << k.size << ", block " << block);
                CHECK(bitIdentical(render(p, input, block, script()), expected));
            }
        }
    }
}

TEST_CASE("Reverb: the deliberate breaks are each told apart", "[reverb]")
{
    // The bit-for-bit test above would catch each undecided setting: the
    // library differs from the prototype under every one. The input ends in
    // 2.5 s of silence at Size 0, where the tail falls past 2^-30.
    const auto input = withTail(probe(10000), 120000);
    struct Break
    {
        const char* name = "";
        proto::Settings settings;
    };
    std::vector<Break> breaks;
    // Each with the decided flush unless the break is the flush.
    const auto add = [&breaks](const char* name, proto::Settings settings, float flush = fx::reverbFlushThreshold)
    {
        settings.flushBelow = flush;
        breaks.push_back({.name = name, .settings = settings});
    };
    add("parallel combs", {.topology = proto::Topology::combs});
    add("the plate", {.topology = proto::Topology::plate});
    add("the feedback law", {.sizeLaw = proto::SizeLaw::feedback});
    add("lengths in samples", {.scaleToRate = false});
    add("the one-pole ratio law", {.dampLaw = proto::DampLaw::decayRatio});
    add("the coefficient law", {.dampLaw = proto::DampLaw::coefficient});
    add("the cutoff law", {.dampLaw = proto::DampLaw::cutoff});
    add("a mono input", {.input = proto::Input::mono});
    add("the steady power held", {.level = proto::Level::power});
    add("the onset held", {.level = proto::Level::none});
    add("unmodulated", {.modulated = false});
    add("a PreDelay ramp", {.predelayChange = proto::PredelayChange::ramp});
    add("the loops every host sample", {.loopUpdate = proto::LoopUpdate::hostSample});
    add("linear Dry/Wet", {.mixLaw = proto::MixLaw::linear});
    add("a skip switch", {.switching = proto::Switching::skip});
    add("an unfaded input", {.fadeWrites = false});
    add("skipped ramps", {.rampSeconds = 0.0f});
    const proto::Settings decided;
    add("flushed at FLT_MIN", decided, std::numeric_limits<float>::min());
    add("never flushed", decided, 0.0f);
    REQUIRE(breaks.size() == 19);
    const Knobs k{.size = 0.0f};
    // A break told apart means something only if the decided settings are
    // not: on this input the library is the decided prototype, to the bit.
    // (Without this, a pass-through would tell every break apart.)
    const proto::Settings decidedFlush{.flushBelow = fx::reverbFlushThreshold};
    {
        auto reference = prototype(decidedFlush, k);
        auto p = library(k);
        REQUIRE(bitIdentical(render(p, input, 512, script()), render(reference, input, 512, script())));
    }
    for (const auto& b : breaks)
    {
        auto reference = prototype(b.settings, k);
        auto p = library(k);
        INFO(b.name);
        CHECK_FALSE(bitIdentical(render(p, input, 512, script()), render(reference, input, 512, script())));
    }
}

TEST_CASE("Reverb: off is the input to the bit, and Dry/Wet 0 is too", "[reverb]")
{
    const auto input = probe(6000);
    SECTION("Switched off")
    {
        auto p = library({});
        p.setEnabledImmediately(false);
        CHECK_FALSE(p.enabled());
        CHECK(p.isAtRest());
        CHECK(bitIdentical(render(p, input, 512, {}), input));
    }
    SECTION("Dry/Wet 0, at Size 10 and PreDelay 200 ms")
    {
        auto p = library({.size = 1.0f, .predelayMs = 200.0f, .dryWet = 0.0f});
        CHECK(bitIdentical(render(p, input, 512, {}), input));
    }
}

TEST_CASE("Reverb: silence gives silence, and the reverb comes to rest", "[reverb]")
{
    SECTION("Silence from the start")
    {
        auto p = library({.size = 1.0f}, 512);
        const Buffer silence{2, 4096};
        CHECK(bitIdentical(render(p, silence, 512, {}), silence));
        CHECK(p.isAtRest());
    }
    SECTION("After a tone, at rest within 2.5 s at Size 0 (table 10: 1.76 s), the output exactly 0")
    {
        auto p = library({.size = 0.0f, .damp = 0.5f, .dryWet = 0.5f}, 512);
        static_cast<void>(render(p, probe(4800), 512, {}));
        CHECK_FALSE(p.isAtRest());
        const Buffer silence{2, std::size_t{120000}};
        const auto out = render(p, silence, 512, {});
        CHECK(p.isAtRest());
        for (std::size_t c = 0; c < 2; ++c)
        {
            CHECK_THAT(out.channel(c)[out.numSamples() - 1], WithinULP(0.0f, 0));
        }
    }
}

TEST_CASE("Reverb: the knobs clamp to their ranges, and there is no latency", "[reverb]")
{
    const auto input = probe(4096);
    auto over = library({.size = 3.0f, .damp = 9.0f, .predelayMs = 1000.0f, .width = 5.0f, .dryWet = 2.0f});
    auto top = library({.size = 1.0f, .damp = 1.0f, .predelayMs = 200.0f, .width = 1.0f, .dryWet = 1.0f});
    CHECK(bitIdentical(render(over, input, 512, {}), render(top, input, 512, {})));
    CHECK_FALSE(bitIdentical(render(top, input, 512, {}), input));
    auto under = library({.size = -1.0f, .damp = -3.0f, .predelayMs = -50.0f, .width = -1.0f, .dryWet = -0.5f});
    auto bottom = library({.size = 0.0f, .damp = 0.0f, .predelayMs = 0.0f, .width = 0.0f, .dryWet = 0.0f});
    CHECK(bitIdentical(render(under, input, 512, {}), render(bottom, input, 512, {})));
    CHECK_THAT(fx::Reverb::latencySamples(), WithinULP(0.0f, 0));
}

TEST_CASE("Reverb: a mono input stays mono at Width 0", "[reverb]")
{
    Buffer mono{2, 6000};
    const auto x = anoesis::test::sine(220.0, rate, 6000, 0.8);
    std::ranges::copy(x, mono.channel(0).begin());
    std::ranges::copy(x, mono.channel(1).begin());
    auto p = library({.width = 0.0f, .dryWet = 0.7f});
    const auto out = render(p, mono, 512, {});
    CHECK(std::ranges::equal(out.channel(0), out.channel(1)));
    CHECK_FALSE(bitIdentical(out, mono)); // the wet is there
}

TEST_CASE("Reverb: process doesn't allocate", "[reverb]")
{
    const Knobs defaults;
    auto p = library(defaults, 512);
    Buffer buffer = probe(512);
    std::size_t count = 0;
    {
        const anoesis::test::AllocationCounter counter;
        p.process(buffer.block());
        p.setSize(1.0f);
        p.setPredelay(200.0f);
        p.setDamp(1.0f);
        p.process(buffer.block());
        p.setEnabled(false);
        p.process(buffer.block());
        p.setEnabled(true);
        p.process(buffer.block());
        count = counter.count();
    }
    CHECK(count == 0);
}

TEST_CASE("Reverb: the lifecycle contract", "[reverb]")
{
    const ProcessSpec spec{.sampleRate = rate, .maxBlockSize = 256, .numChannels = 2};
    const auto make = []
    {
        fx::Reverb p;
        setKnobs(p, {.size = 0.7f, .damp = 0.4f, .predelayMs = 25.0f, .width = 0.8f, .dryWet = 0.5f});
        return p;
    };
    CHECK(anoesis::test::checkLifecycleContract(make, spec, 3000).passed());
}

TEST_CASE("Reverb: a knob moved during the switch-off's fade doesn't make the output depend on the blocks", "[reverb]")
{
    // The chorus's stage-2 finding, kept: the ramps stop where the fade does.
    const auto input = probe(9000);
    const std::vector<Event> events{
        {.at = 1000, .what = Event::What::enabled, .value = 0.0f},
        {.at = 1200, .what = Event::What::size, .value = 0.9f},
        {.at = 1300, .what = Event::What::predelay, .value = 150.0f},
        {.at = 3000, .what = Event::What::enabled, .value = 1.0f},
    };
    const proto::Settings decided{.flushBelow = fx::reverbFlushThreshold};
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
