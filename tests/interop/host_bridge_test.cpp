// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The host bridge's generic parts as decided (M1.9 task 3, stage 2;
// docs/interop/host-bridge.md#as-built): the automation timeline (the host's
// points at their samples, along their lines on an absolute 32-sample grid,
// only changes) and the transport reader (a start, a stop, a loop and a
// locate told apart; the tempo sent when it changes).

#include "allocation_counter.hpp"

#include <anoesis_interop/anoesis_interop.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace io = anoesis::interop;
using Catch::Matchers::WithinULP;

namespace
{

std::vector<io::TimedValue> copy(std::span<const io::TimedValue> s)
{
    return {s.begin(), s.end()};
}

/// The line through (x0, y0) and (x1, y1) at x, as the timeline computes it.
float line(double x0, double y0, double x1, double y1, double x)
{
    return static_cast<float>(y0 + ((y1 - y0) * (x - x0) / (x1 - x0)));
}

io::AutomationTimeline timeline(std::size_t rows = 4, std::size_t capacity = 64, std::size_t maxBlock = 512)
{
    const std::vector<float> zeros(rows, 0.0f);
    io::AutomationTimeline t{zeros, capacity, 32};
    t.prepare(maxBlock);
    return t;
}

juce::AudioPlayHead::PositionInfo playingAt(std::int64_t time, bool playing = true)
{
    juce::AudioPlayHead::PositionInfo p;
    p.setIsPlaying(playing);
    p.setTimeInSamples(time);
    p.setBpm(120.0);
    p.setPpqPosition(static_cast<double>(time) / 24000.0);
    return p;
}

} // namespace

TEST_CASE("the timeline puts each point at its sample, only where the value changes", "[host-bridge]")
{
    auto t = timeline();
    SECTION("a jump, as VST3 sends one: the old value at the sample before, the new at its sample")
    {
        t.add({.row = 1, .offset = 99, .value = 0.0f, .ramp = 100});
        t.add({.row = 1, .offset = 100, .value = 0.75f, .ramp = 1});
        CHECK(t.takesPoints(1));
        CHECK_FALSE(t.takesPoints(0));
        const auto c = copy(t.build(512));
        REQUIRE(c.size() == 1);
        CHECK(c[0].offset == 100);
        CHECK(c[0].row == 1);
        CHECK_THAT(c[0].value, WithinULP(0.75f, 0));
        CHECK_FALSE(t.takesPoints(1));
        CHECK_THAT(t.value(1), WithinULP(0.75f, 0));
    }
    SECTION("a value the row already has is no change")
    {
        t.set(2, 0.5f);
        t.add({.row = 2, .offset = 10, .value = 0.5f, .ramp = 0});
        CHECK(t.build(512).empty());
    }
    SECTION("rows meet in time order; a row's points at one sample keep their order")
    {
        t.add({.row = 3, .offset = 300, .value = 0.3f, .ramp = 0});
        t.add({.row = 0, .offset = 50, .value = 0.1f, .ramp = 0});
        t.add({.row = 0, .offset = 50, .value = 0.2f, .ramp = 0});
        t.add({.row = 2, .offset = 7, .value = 0.9f, .ramp = 0});
        const auto c = copy(t.build(512));
        REQUIRE(c.size() == 4);
        CHECK(c[0].row == 2);
        CHECK(c[1].row == 0);
        CHECK_THAT(c[1].value, WithinULP(0.1f, 0));
        CHECK(c[2].row == 0);
        CHECK_THAT(c[2].value, WithinULP(0.2f, 0));
        CHECK(c[3].row == 3);
        CHECK_THAT(t.value(0), WithinULP(0.2f, 0));
    }
    SECTION("an AU event out of order is put in time")
    {
        t.add({.row = 0, .offset = 400, .value = 0.4f, .ramp = 0});
        t.add({.row = 0, .offset = 200, .value = 0.2f, .ramp = 0});
        const auto c = copy(t.build(512));
        REQUIRE(c.size() == 2);
        CHECK(c[0].offset == 200);
        CHECK(c[1].offset == 400);
    }
    SECTION("an offset outside the block lands at its edge")
    {
        t.add({.row = 0, .offset = -3, .value = 0.2f, .ramp = 0});
        t.add({.row = 1, .offset = 900, .value = 0.4f, .ramp = 0});
        const auto c = copy(t.build(512));
        REQUIRE(c.size() == 2);
        CHECK(c[0].offset == 0);
        CHECK(c[1].offset == 511);
    }
}

TEST_CASE("the timeline follows a line on an absolute 32-sample grid", "[host-bridge]")
{
    SECTION("a slope through the block: every 32nd sample and its point")
    {
        auto t = timeline();
        t.add({.row = 0, .offset = 511, .value = 1.0f, .ramp = 512});
        const auto c = copy(t.build(512));
        REQUIRE(c.size() == 17);
        for (std::size_t i = 0; i < 16; ++i)
        {
            const auto at = static_cast<double>(32 * i);
            CHECK(c[i].offset == static_cast<std::int32_t>(32 * i));
            CHECK_THAT(c[i].value, WithinULP(line(-1.0, 0.0, 511.0, 1.0, at), 0));
        }
        CHECK(c[16].offset == 511);
        CHECK_THAT(c[16].value, WithinULP(1.0f, 0));
    }
    SECTION("the grid counts from prepare(), not from the block")
    {
        auto t = timeline();
        t.skip(100);
        t.add({.row = 0, .offset = 99, .value = 1.0f, .ramp = 100});
        const auto c = copy(t.build(100));
        REQUIRE(c.size() == 4);
        CHECK(c[0].offset == 28);
        CHECK(c[1].offset == 60);
        CHECK(c[2].offset == 92);
        CHECK(c[3].offset == 99);
        t.prepare(512);
        t.add({.row = 1, .offset = 99, .value = 1.0f, .ramp = 100});
        CHECK(t.build(100)[0].offset == 0);
    }
    SECTION("a line starts at the row's point before it, else at its value")
    {
        auto t = timeline();
        t.set(0, 0.5f);
        t.add({.row = 0, .offset = 63, .value = 0.0f, .ramp = 64});
        t.add({.row = 0, .offset = 127, .value = 1.0f, .ramp = 64});
        const auto c = copy(t.build(128));
        REQUIRE(c.size() == 6);
        CHECK_THAT(c[1].value, WithinULP(line(-1.0, 0.5, 63.0, 0.0, 32.0), 0));
        CHECK_THAT(c[3].value, WithinULP(line(63.0, 0.0, 127.0, 1.0, 64.0), 0));
        CHECK_THAT(c[4].value, WithinULP(line(63.0, 0.0, 127.0, 1.0, 96.0), 0));
    }
    SECTION("a line past the block stops at its last sample, on the line, and goes on from there")
    {
        // An AU ramp over 600 frames from offset 100, sent again with the
        // next block at its offset there (-412): the values are the whole
        // line's, in one block or two.
        auto whole = timeline(4, 64, 1024);
        whole.add({.row = 0, .offset = 100, .value = 0.2f, .ramp = 0});
        whole.add({.row = 0, .offset = 700, .value = 0.8f, .ramp = 600});
        const auto one = copy(whole.build(1024));

        auto split = timeline(4, 64, 1024);
        split.add({.row = 0, .offset = 100, .value = 0.2f, .ramp = 0});
        split.add({.row = 0, .offset = 700, .value = 0.8f, .ramp = 600});
        auto two = copy(split.build(512));
        CHECK(two.back().offset == 511);
        split.add({.row = 0, .offset = 188, .value = 0.8f, .ramp = 600});
        for (auto v : split.build(512))
        {
            v.offset += 512;
            two.push_back(v);
        }
        // The split adds the value at the first block's last sample.
        REQUIRE(two.size() == one.size() + 1);
        std::size_t j = 0;
        for (const auto& v : two)
        {
            if (v.offset == 511)
            {
                CHECK_THAT(v.value, WithinULP(line(100.0, 0.2, 700.0, 0.8, 511.0), 0));
                continue;
            }
            CHECK(v.offset == one[j].offset);
            CHECK_THAT(v.value, WithinULP(one[j].value, 1));
            ++j;
        }
    }
}

TEST_CASE("a row whose points don't fit takes the caller's value instead", "[host-bridge]")
{
    auto t = timeline(4, 3);
    t.add({.row = 0, .offset = 10, .value = 0.1f, .ramp = 0});
    t.add({.row = 1, .offset = 20, .value = 0.2f, .ramp = 0});
    t.add({.row = 1, .offset = 30, .value = 0.3f, .ramp = 0});
    t.add({.row = 1, .offset = 40, .value = 0.4f, .ramp = 0});
    t.add({.row = 2, .offset = 50, .value = 0.5f, .ramp = 0});
    CHECK(t.dropped() == 2);
    CHECK(t.takesPoints(0));
    CHECK_FALSE(t.takesPoints(1));
    CHECK_FALSE(t.takesPoints(2));
    const auto c = copy(t.build(512));
    REQUIRE(c.size() == 1);
    CHECK(c[0].row == 0);
    // The next block starts afresh.
    t.add({.row = 1, .offset = 5, .value = 0.6f, .ramp = 0});
    CHECK(t.takesPoints(1));
    CHECK(t.build(512).size() == 1);
}

TEST_CASE("the timeline allocates nothing once prepared", "[host-bridge]")
{
    auto t = timeline(220, 4096, 4096);
    std::size_t allocations = 0;
    for (int block = 0; block < 8; ++block)
    {
        const anoesis::test::AllocationCounter counter;
        for (std::uint32_t row = 0; row < 220; ++row)
        {
            t.add({.row = row, .offset = 4095, .value = static_cast<float>(block) / 8.0f, .ramp = 4096});
        }
        (void)t.build(4096);
        t.skip(64);
        allocations += counter.count();
    }
    CHECK(allocations == 0);
    CHECK(t.dropped() == 0);
}

TEST_CASE("the transport reader tells a start, a stop, a loop and a locate apart", "[host-bridge]")
{
    constexpr double rate = 48000.0;
    io::TransportReader r;
    SECTION("no play head is a host that never plays")
    {
        CHECK_FALSE(io::TransportReader::position(nullptr).has_value());
        const auto e = r.read(std::nullopt, rate, 512);
        CHECK_FALSE(e.start);
        CHECK_FALSE(r.playing());
    }
    SECTION("a start, blocks that follow on, a stop")
    {
        CHECK(r.read(playingAt(1000), rate, 512).start);
        for (std::int64_t at = 1512; at < 5000; at += 512)
        {
            const auto e = r.read(playingAt(at), rate, 512);
            CHECK_FALSE((e.start || e.stop || e.loop || e.locate));
        }
        CHECK(r.read(playingAt(5096, false), rate, 512).stop);
        // Moving while stopped is nothing; playing from there is a start.
        CHECK_FALSE(r.read(playingAt(90000, false), rate, 512).locate);
        const auto e = r.read(playingAt(100000), rate, 512);
        CHECK(e.start);
        CHECK_FALSE(e.locate);
    }
    SECTION("a jump to the loop's start while looping is a loop; any other a locate")
    {
        const auto looping = [](std::int64_t at)
        {
            auto p = playingAt(at);
            p.setIsLooping(true);
            p.setLoopPoints(juce::AudioPlayHead::LoopPoints{.ppqStart = 1.0, .ppqEnd = 5.0});
            return p;
        };
        (void)r.read(looping(24000), rate, 512);
        const auto toStart = r.read(looping(24000), rate, 512);
        CHECK(toStart.loop);
        CHECK_FALSE(toStart.locate);
        const auto elsewhere = r.read(looping(60000), rate, 512);
        CHECK(elsewhere.locate);
        CHECK_FALSE(elsewhere.loop);
        // A jump to the same place with the loop off is a locate.
        (void)r.read(playingAt(24000), rate, 512);
        CHECK(r.read(playingAt(24000), rate, 512).locate);
    }
    SECTION("restart() forgets the host played")
    {
        (void)r.read(playingAt(0), rate, 512);
        r.restart();
        CHECK(r.read(playingAt(512), rate, 512).start);
    }
}

TEST_CASE("the transport reader sends the tempo when it changes", "[host-bridge]")
{
    io::TransportReader r;
    const auto at = [](double bpm)
    {
        juce::AudioPlayHead::PositionInfo p;
        p.setBpm(bpm);
        return std::optional{p};
    };
    REQUIRE(r.tempo(at(90.0)).has_value());
    CHECK_FALSE(r.tempo(at(90.0)).has_value());
    CHECK_THAT(r.tempo(at(91.5)).value_or(0.0), WithinULP(91.5, 0));
    SECTION("again once the engine forgot it")
    {
        r.forgetTempo();
        CHECK(r.tempo(at(91.5)).has_value());
        r.restart();
        CHECK(r.tempo(at(91.5)).has_value());
    }
    SECTION("no report, nothing; a report that is no tempo goes once, for the engine to ignore")
    {
        CHECK_FALSE(r.tempo(std::nullopt).has_value());
        CHECK_FALSE(r.tempo(juce::AudioPlayHead::PositionInfo{}).has_value());
        const auto nan = std::numeric_limits<double>::quiet_NaN();
        CHECK(r.tempo(at(nan)).has_value());
        CHECK_FALSE(r.tempo(at(nan)).has_value());
        CHECK(r.tempo(at(0.0)).has_value());
    }
}
