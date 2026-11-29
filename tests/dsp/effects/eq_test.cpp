// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Tests of the library's EQ (M1.7 task 4, stage 2; docs/dsp/eq.md#as-built):
// the laws and the two shelves' designs, and dsp::effects::Equalizer bit for
// bit the stage-1 prototype in its decided settings (eq_candidates.hpp,
// Settings{}) at host blocks 1, 37 and 4096, with the deliberate breaks
// each told apart; off, silence, at rest, 0 dB, the knobs' clamps, mono,
// allocation and the lifecycle contract.

#include "eq_candidates.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/effects/eq.hpp>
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
namespace proto = anoesis::test::eq;
using anoesis::dsp::ProcessSpec;
using anoesis::test::bitIdentical;
using anoesis::test::Buffer;
using Catch::Matchers::WithinULP;

namespace
{

constexpr float rate = 48000.0f;

/// A stereo test signal: a swelling mix of two tones and noise on the left,
/// a sine on the right.
Buffer probe(std::size_t n)
{
    Buffer b{2, n};
    const auto a = anoesis::test::sine(73.0, rate, n, 0.5);
    const auto c = anoesis::test::sine(6100.0, rate, n, 0.2);
    const auto right = anoesis::test::sine(517.0, rate, n, 0.6);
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
    float bass = 9.0f;
    float bassHz = 110.0f;
    float treble = 6.0f;
    float trebleHz = 5000.0f;
    bool twoPole = false;
};

/// A script of events at host samples, applied to either processor.
struct Event
{
    std::size_t at = 0;
    enum class What : std::uint8_t
    {
        bass,
        bassHz,
        treble,
        trebleHz,
        twoPole,
        enabled,
    } what = What::bass;
    float value = 0.0f;
};

const std::vector<Event>& script()
{
    using enum Event::What;
    static const std::vector<Event> events{
        {.at = 500, .what = bass, .value = 15.0f},         {.at = 900, .what = trebleHz, .value = 28160.0f},
        {.at = 1300, .what = twoPole, .value = 1.0f},      {.at = 1310, .what = bassHz, .value = 880.0f},
        {.at = 1700, .what = treble, .value = 15.0f},      {.at = 2100, .what = enabled, .value = 0.0f},
        {.at = 2400, .what = bass, .value = 3.0f},         {.at = 3000, .what = enabled, .value = 1.0f},
        {.at = 3300, .what = trebleHz, .value = 440.0f},   {.at = 3700, .what = twoPole, .value = 0.0f},
        {.at = 3705, .what = bass, .value = 20.0f},        {.at = 4100, .what = bassHz, .value = 5.0f},
        {.at = 4500, .what = treble, .value = -4.0f},      {.at = 4900, .what = trebleHz, .value = 90000.0f},
        {.at = 5300, .what = bassHz, .value = 2000.0f},    {.at = 5700, .what = twoPole, .value = 1.0f},
        {.at = 6100, .what = bass, .value = 0.0f},         {.at = 6400, .what = treble, .value = 12.0f},
        {.at = 6800, .what = trebleHz, .value = 1200.0f},  {.at = 7200, .what = bassHz, .value = 40.0f},
        {.at = 7600, .what = bass, .value = 11.0f},        {.at = 8000, .what = twoPole, .value = 0.0f},
        {.at = 8400, .what = trebleHz, .value = 16000.0f},
    };
    return events;
}

template <typename P>
void apply(P& p, const Event& e)
{
    switch (e.what)
    {
    case Event::What::bass:
        p.setBass(e.value);
        break;
    case Event::What::bassHz:
        p.setBassFrequency(e.value);
        break;
    case Event::What::treble:
        p.setTreble(e.value);
        break;
    case Event::What::trebleHz:
        p.setTrebleFrequency(e.value);
        break;
    case Event::What::twoPole:
        p.setTwoPole(e.value > 0.5f);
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
    p.setBassImmediately(k.bass);
    p.setBassFrequencyImmediately(k.bassHz);
    p.setTrebleImmediately(k.treble);
    p.setTrebleFrequencyImmediately(k.trebleHz);
    p.setTwoPoleImmediately(k.twoPole);
}

fx::Equalizer library(const Knobs& k, std::size_t maxBlock = 4096, float sampleRate = rate)
{
    fx::Equalizer p;
    setKnobs(p, k);
    p.prepare({.sampleRate = sampleRate, .maxBlockSize = maxBlock, .numChannels = 2});
    return p;
}

proto::Equalizer prototype(const proto::Settings& settings, const Knobs& k, float sampleRate = rate)
{
    proto::Equalizer p{settings};
    setKnobs(p, k);
    p.prepare({.sampleRate = sampleRate, .maxBlockSize = 4096, .numChannels = 2});
    return p;
}

} // namespace

TEST_CASE("EQ: the laws are the prototype's to the bit", "[eq]")
{
    for (int i = 0; i <= 100; ++i)
    {
        const float v = 0.01f * static_cast<float>(i);
        REQUIRE_THAT(fx::eqBoostDbFor(v), WithinULP(proto::boostDbFor(v), 0));
        REQUIRE_THAT(fx::eqBassHzFor(v), WithinULP(proto::bassHzFor(v), 0));
        REQUIRE_THAT(fx::eqTrebleHzFor(v), WithinULP(proto::trebleHzFor(v), 0));
        const float db = 15.0f * v;
        REQUIRE_THAT(fx::eqGainFor(db), WithinULP(proto::gainFor(db), 0));
    }
    CHECK_THAT(fx::eqGainFor(0.0f), WithinULP(1.0f, 0));
    CHECK_THAT(fx::eqMaxBoostDb, WithinULP(proto::maxBoostDb, 0));
    CHECK_THAT(fx::eqLowestBassHz, WithinULP(proto::lowestBassHz, 0));
    CHECK_THAT(fx::eqHighestBassHz, WithinULP(proto::highestBassHz, 0));
    CHECK_THAT(fx::eqLowestTrebleHz, WithinULP(proto::lowestTrebleHz, 0));
    CHECK_THAT(fx::eqHighestTrebleHz, WithinULP(proto::highestTrebleHz, 0));
    STATIC_REQUIRE(fx::eqGridPoints == proto::gridPoints);
    STATIC_REQUIRE(fx::EqShelf<fx::MatchedShelf>);
    STATIC_REQUIRE(fx::EqShelf<fx::SvfShelf>);
}

TEST_CASE("EQ: the shelves' designs and the grid are the prototype's to the bit", "[eq]")
{
    const proto::Settings decided;
    for (const float fs : {44100.0f, 48000.0f, 96000.0f, 192000.0f})
    {
        const auto grid = fx::eqPeakGrid(fs);
        const auto reference = proto::gridsFor(fs).peak;
        for (std::size_t i = 0; i < fx::eqGridPoints; ++i)
        {
            REQUIRE_THAT(grid[i].t, WithinULP(reference.points[i].t, 0));
            REQUIRE_THAT(grid[i].c1, WithinULP(reference.points[i].c1, 0));
            REQUIRE_THAT(grid[i].sin, WithinULP(reference.points[i].sin, 0));
            REQUIRE(grid[i].nyquist == reference.points[i].nyquist);
        }
        for (const auto side : {fx::ShelfSide::bass, fx::ShelfSide::treble})
        {
            const auto protoSide = side == fx::ShelfSide::bass ? proto::Side::bass : proto::Side::treble;
            for (const float db : {0.0f, 0.3f, 6.0f, 15.0f})
            {
                for (const float hz : {13.75f, 110.0f, 880.0f, 5000.0f, 20000.0f, 28160.0f})
                {
                    const float g = fx::eqGainFor(db);
                    const auto m = fx::MatchedShelf::design(side, g, hz, fs);
                    const auto pm = proto::bandFor(decided, false, protoSide, g, hz, fs).section;
                    INFO(fs << " Hz, " << db << " dB at " << hz << " Hz");
                    REQUIRE_THAT(m.b0, WithinULP(pm.b0, 0));
                    REQUIRE_THAT(m.b1, WithinULP(pm.b1, 0));
                    REQUIRE_THAT(m.a1, WithinULP(pm.a1, 0));
                    REQUIRE_THAT(m.sum, WithinULP(pm.sum, 0));
                    REQUIRE_THAT(m.onePlusA1, WithinULP(pm.onePlusA1, 0));
                    const auto s = fx::SvfShelf::design(side, g, hz, fs);
                    const auto ps = proto::bandFor(decided, true, protoSide, g, hz, fs);
                    REQUIRE_THAT(s.g, WithinULP(ps.g, 0));
                    REQUIRE_THAT(s.a1, WithinULP(ps.a1, 0));
                    REQUIRE_THAT(s.a2, WithinULP(ps.a2, 0));
                    REQUIRE_THAT(s.a3, WithinULP(ps.a3, 0));
                    REQUIRE_THAT(s.lpMix, WithinULP(ps.lpMix, 0));
                    REQUIRE_THAT(s.bpMix, WithinULP(ps.bpMix, 0));
                    REQUIRE_THAT(s.hpMix, WithinULP(ps.hpMix, 0));
                    const auto pmBand = proto::bandFor(decided, false, protoSide, g, hz, fs);
                    for (std::size_t i = 0; i < fx::eqGridPoints; ++i)
                    {
                        REQUIRE_THAT(fx::MatchedShelf::power(m, grid[i]),
                                     WithinULP(proto::bandPower(decided, pmBand, reference.points[i]), 0));
                        REQUIRE_THAT(fx::SvfShelf::power(s, grid[i]),
                                     WithinULP(proto::bandPower(decided, ps, reference.points[i]), 0));
                    }
                }
            }
        }
    }
}

TEST_CASE("EQ: bit for bit the prototype's decided settings at any host block", "[eq]")
{
    const auto input = probe(10000);
    const proto::Settings decided;
    const Knobs defaults;
    const Knobs flat{.bass = 0.0f, .treble = 0.0f};
    const Knobs top{.bass = 15.0f, .bassHz = 880.0f, .treble = 15.0f, .trebleHz = 28160.0f, .twoPole = true};
    for (const float fs : {44100.0f, 48000.0f, 96000.0f})
    {
        for (const auto& k : {defaults, flat, top})
        {
            auto reference = prototype(decided, k, fs);
            const auto expected = render(reference, input, 4096, script());
            for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
            {
                auto p = library(k, 4096, fs);
                INFO(fs << " Hz, Bass " << k.bass << ", block " << block);
                CHECK(bitIdentical(render(p, input, block, script()), expected));
            }
        }
    }
}

TEST_CASE("EQ: the deliberate breaks are each told apart", "[eq]")
{
    // The bit-for-bit test above would catch each undecided setting: the
    // library differs from the prototype under every one. The input ends in
    // a second of silence, where an unflushed state turns subnormal.
    const auto input = withTail(probe(10000), 48000);
    struct Break
    {
        const char* name = "";
        proto::Settings settings;
    };
    std::vector<Break> breaks;
    const auto add = [&breaks](const char* name, const proto::Settings& settings)
    {
        breaks.push_back({.name = name, .settings = settings});
    };
    add("the 2-pole band added", {.twoPoleShape = proto::Shape::added});
    add("the 2-pole cascade", {.twoPoleShape = proto::Shape::cascade});
    add("the midpoint", {.meaning = proto::Meaning::midpoint});
    add("the outer end", {.meaning = proto::Meaning::outerEnd});
    add("bilinear 1-pole", {.map = proto::Map::bilinear});
    add("unwarped", {.map = proto::Map::unwarped});
    add("exponential", {.map = proto::Map::exponential});
    add("no normalization", {.normalization = proto::Normalization::none});
    add("each", {.normalization = proto::Normalization::each});
    add("larger", {.normalization = proto::Normalization::larger});
    add("loudness", {.normalization = proto::Normalization::loudness});
    add("the normalization every host sample", {.normalizationInterval = 1});
    add("skipped ramps", {.rampSeconds = 0.0f});
    add("a hard mode change", {.modeChange = proto::ModeChange::hard});
    add("a skip switch", {.switching = proto::Switching::skip});
    add("no flush", {.flushStates = false});
    REQUIRE(breaks.size() == 16);
    const Knobs low{.bass = 9.0f, .bassHz = 13.75f, .treble = 6.0f};
    for (const auto& b : breaks)
    {
        auto reference = prototype(b.settings, low);
        auto p = library(low);
        INFO(b.name);
        CHECK_FALSE(bitIdentical(render(p, input, 512, script()), render(reference, input, 512, script())));
    }
}

TEST_CASE("EQ: off is the input to the bit, and 0 dB is too", "[eq]")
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
    SECTION("Bass and Treble at 0 (p. 25: \"the sound will be unchanged\"), in either mode")
    {
        for (const bool two : {false, true})
        {
            for (const auto& [b, t] : {std::pair{13.75f, 28160.0f}, std::pair{880.0f, 440.0f}})
            {
                auto p = library({.bass = 0.0f, .bassHz = b, .treble = 0.0f, .trebleHz = t, .twoPole = two});
                CHECK(bitIdentical(render(p, input, 512, {}), input));
            }
        }
    }
}

TEST_CASE("EQ: silence gives silence, and the EQ comes to rest", "[eq]")
{
    SECTION("Silence from the start")
    {
        auto p = library({.bass = 15.0f, .treble = 15.0f, .twoPole = true}, 512);
        const Buffer silence{2, 4096};
        CHECK(bitIdentical(render(p, silence, 512, {}), silence));
        CHECK(p.isAtRest());
    }
    SECTION("After a tone, at rest within 2 s at the lowest BassFreq (table 7: 1.0-1.4 s)")
    {
        for (const bool two : {false, true})
        {
            auto p =
                library({.bass = 15.0f, .bassHz = 13.75f, .treble = 15.0f, .trebleHz = 440.0f, .twoPole = two}, 512);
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
}

TEST_CASE("EQ: the knobs clamp to their ranges, and there is no latency", "[eq]")
{
    const auto input = probe(4096);
    for (const bool two : {false, true})
    {
        auto over = library({.bass = 40.0f, .bassHz = 9000.0f, .treble = 99.0f, .trebleHz = 1e6f, .twoPole = two});
        auto top = library({.bass = 15.0f, .bassHz = 880.0f, .treble = 15.0f, .trebleHz = 28160.0f, .twoPole = two});
        CHECK(bitIdentical(render(over, input, 512, {}), render(top, input, 512, {})));
        auto under = library({.bass = -6.0f, .bassHz = 1.0f, .treble = -1.0f, .trebleHz = 10.0f, .twoPole = two});
        auto bottom = library({.bass = 0.0f, .bassHz = 13.75f, .treble = 0.0f, .trebleHz = 440.0f, .twoPole = two});
        CHECK(bitIdentical(render(under, input, 512, {}), render(bottom, input, 512, {})));
    }
    const fx::Equalizer p;
    CHECK_THAT(p.latencySamples(), WithinULP(0.0f, 0));
}

TEST_CASE("EQ: a mono input stays mono", "[eq]")
{
    Buffer mono{2, 6000};
    const auto x = anoesis::test::sine(220.0, rate, 6000, 0.8);
    std::ranges::copy(x, mono.channel(0).begin());
    std::ranges::copy(x, mono.channel(1).begin());
    auto p = library({.bass = 12.0f, .treble = 9.0f});
    const auto out = render(p, mono, 512, script());
    CHECK(std::ranges::equal(out.channel(0), out.channel(1)));
}

TEST_CASE("EQ: process doesn't allocate", "[eq]")
{
    const Knobs defaults;
    auto p = library(defaults, 512);
    Buffer buffer = probe(512);
    std::size_t count = 0;
    {
        const anoesis::test::AllocationCounter counter;
        p.process(buffer.block());
        p.setBass(15.0f);
        p.setTrebleFrequency(20000.0f);
        p.setTwoPole(true);
        p.process(buffer.block());
        p.setEnabled(false);
        p.process(buffer.block());
        p.setEnabled(true);
        p.process(buffer.block());
        count = counter.count();
    }
    CHECK(count == 0);
}

TEST_CASE("EQ: the lifecycle contract", "[eq]")
{
    const ProcessSpec spec{.sampleRate = rate, .maxBlockSize = 256, .numChannels = 2};
    for (const bool two : {false, true})
    {
        const auto make = [two]
        {
            fx::Equalizer p;
            setKnobs(p, {.bass = 12.0f, .bassHz = 60.0f, .treble = 8.0f, .trebleHz = 9000.0f, .twoPole = two});
            return p;
        };
        CHECK(anoesis::test::checkLifecycleContract(make, spec, 3000).passed());
    }
}

TEST_CASE("EQ: a knob moved during the switch-off's fade doesn't make the output depend on the blocks", "[eq]")
{
    // The chorus's stage-2 finding, kept: the ramps stop where the fade does.
    const auto input = probe(9000);
    const std::vector<Event> events{
        {.at = 1000, .what = Event::What::enabled, .value = 0.0f},
        {.at = 1200, .what = Event::What::bass, .value = 15.0f},
        {.at = 1300, .what = Event::What::twoPole, .value = 1.0f},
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
