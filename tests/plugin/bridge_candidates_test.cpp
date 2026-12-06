// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The host bridge prototype's own tests (M1.9 task 3, stage 1;
// docs/interop/host-bridge.md): the host model sends what the VST3 spec
// defines; JUCE's delivery is the plugin as built; every candidate is the
// reference where the host's blocks are one sample long, and the patched ones
// at any block where the automation jumps; the tempo and the transport do
// what each candidate says; nothing allocates.

#include "bridge_candidates.hpp"

#include "allocation_counter.hpp"
#include "plugin_processor.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

namespace br = anoesis::test::bridge;
using Catch::Matchers::WithinAbs;

namespace
{

br::Settings with(br::Delivery d, int grid = 32)
{
    br::Settings s;
    s.delivery = d;
    s.rampGrid = grid;
    return s;
}

std::vector<br::Settings> deliveries()
{
    return {
        with(br::Delivery::blockStart),
        with(br::Delivery::points),
        with(br::Delivery::ramps),
        with(br::Delivery::ramps, 1),
    };
}

std::vector<float> renderWith(const br::Settings& s, const br::Session& session, int block)
{
    br::BridgeProcessor p{s};
    return br::render(p, session, block);
}

/// The largest absolute value over samples [from, to) of an interleaved render.
float peakBetween(const std::vector<float>& out, int from, int to)
{
    float peak = 0.0f;
    const auto end = std::min(out.size(), 2 * static_cast<std::size_t>(to));
    for (auto i = 2 * static_cast<std::size_t>(from); i < end; ++i)
    {
        peak = std::max(peak, std::abs(out[i]));
    }
    return peak;
}

/// The held chord with the arpeggiator synced (Sync on), so its steps follow
/// the tempo.
br::Session syncedArp(double bpm)
{
    auto s = br::heldChord();
    s.setup = {{br::row("tempo.sync"), 1.0f}, {br::row("arp.on"), 1.0f}};
    s.tempo.nodes = {{.sample = 0, .bpm = bpm}};
    return s;
}

/// Notes held with no note-off, the transport playing from 0 and stopped at
/// `stopAt`.
br::Session hungNotes(int stopAt)
{
    br::Session s;
    s.length = 96000;
    s.midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 100);
    s.midi.addEvent(juce::MidiMessage::noteOn(1, 67, static_cast<juce::uint8>(100)), 100);
    s.transport = {{.sample = 0, .playing = true, .position = 0}, {.sample = stopAt, .playing = false, .position = 0}};
    return s;
}

} // namespace

TEST_CASE("the host sends a lane as the VST3 spec defines its queues", "[bridge]")
{
    br::Lane lane{.row = 3, .start = 0.2f};
    lane.points = {{.sample = 100, .value = 0.2f}, {.sample = 1100, .value = 0.8f}};
    br::addJump(lane, 1500, 0.4f);
    std::vector<br::Point> q;

    SECTION("nothing while the curve is flat")
    {
        br::queuePoints(lane, 0, 64, q);
        CHECK(q.empty());
        q.clear();
        br::queuePoints(lane, 1600, 512, q);
        CHECK(q.empty());
    }
    SECTION("the breakpoint where a slope starts, then the block's last sample")
    {
        br::queuePoints(lane, 64, 64, q);
        REQUIRE(q.size() == 2);
        CHECK(q[0].offset == 36);
        CHECK(q[0].ramp == 37);
        CHECK(q[1].offset == 63);
        CHECK(q[1].ramp == 27);
        CHECK_THAT(q[1].value, WithinAbs(0.2 + (0.6 * 27.0 / 1000.0), 1e-6));
    }
    SECTION("only the last sample inside a slope, as a line from -1")
    {
        br::queuePoints(lane, 512, 64, q);
        REQUIRE(q.size() == 1);
        CHECK(q[0].offset == 63);
        CHECK(q[0].ramp == 64);
    }
    SECTION("a jump as two points: the old value, then the new at the next sample")
    {
        br::queuePoints(lane, 1490, 32, q);
        REQUIRE(q.size() == 2);
        CHECK(q[0].offset == 9);
        CHECK_THAT(q[0].value, WithinAbs(0.8, 1e-7));
        CHECK(q[1].offset == 10);
        CHECK(q[1].ramp == 1);
        CHECK_THAT(q[1].value, WithinAbs(0.4, 1e-7));
    }
    SECTION("the lines between the points are the curve")
    {
        for (const int block : {1, 37, 512})
        {
            double previousValue = br::laneValue(lane, -1);
            int previousAt = -1;
            for (int start = 0; start < 2000; start += block)
            {
                q.clear();
                br::queuePoints(lane, start, block, q);
                for (const auto& p : q)
                {
                    const int at = start + p.offset;
                    REQUIRE(at - p.ramp == previousAt);
                    for (int t = previousAt + 1; t <= at; ++t)
                    {
                        const double v = previousValue +
                                         ((p.value - previousValue) * (t - previousAt) / static_cast<double>(p.ramp));
                        REQUIRE_THAT(v, WithinAbs(br::laneValue(lane, t), 1e-6));
                    }
                    previousValue = p.value;
                    previousAt = at;
                }
                // A block with no point is flat: the next line starts at its end.
                if (q.empty() || q.back().offset != block - 1)
                {
                    const bool flat = std::abs(br::laneValue(lane, start + block - 1) - previousValue) < 1e-7;
                    REQUIRE(flat);
                    previousAt = start + block - 1;
                }
            }
        }
    }
}

TEST_CASE("JUCE's delivery is the plugin as built, to the bit", "[bridge]")
{
    auto session = br::denseSession();
    session.setup = {{br::row("fx.chorus.on"), 1.0f}};
    br::Settings asBuilt = with(br::Delivery::blockStart);
    asBuilt.tempo = br::Tempo::none;
    asBuilt.hostReset = br::HostReset::ignore;
    for (const int block : {1, 37, 4096})
    {
        br::BridgeProcessor candidate{asBuilt};
        brutalis::PluginProcessor plugin{brutalis::PluginProcessor::Options{.seed = 1}};
        const auto a = br::render(candidate, session, block);
        const auto b = br::render(plugin, session, block);
        CHECK(std::isinf(br::differenceDb(a, b)));
    }
}

TEST_CASE("at host blocks of one sample every delivery is the reference", "[bridge]")
{
    for (const auto& session : {br::sparseSession(), br::denseSession()})
    {
        const auto exact = br::renderExact(session);
        for (const auto& s : deliveries())
        {
            const double db = br::differenceDb(renderWith(s, session, 1), exact);
            CAPTURE(session.lanes.size(), static_cast<int>(s.delivery), s.rampGrid, db);
            CHECK(std::isinf(db));
        }
    }
}

TEST_CASE("jumps reach the engine at their samples through the patched deliveries", "[bridge]")
{
    const auto session = br::sparseSession();
    const auto exact = br::renderExact(session);
    for (const int block : {37, 512, 4096})
    {
        CHECK(std::isinf(br::differenceDb(renderWith(with(br::Delivery::points), session, block), exact)));
        CHECK(std::isinf(br::differenceDb(renderWith(with(br::Delivery::ramps), session, block), exact)));
        // JUCE's moves each jump to its block's start.
        CHECK(br::differenceDb(renderWith(with(br::Delivery::blockStart), session, block), exact) > -60.0);
    }
}

TEST_CASE("ramps on every sample follow the host's lines", "[bridge]")
{
    const auto session = br::denseSession();
    const auto exact = br::renderExact(session);
    for (const int block : {37, 512, 4096})
    {
        const double db = br::differenceDb(renderWith(with(br::Delivery::ramps, 1), session, block), exact);
        // The host's points and the reference interpolate the same lines from
        // different ends, which moves a value by a rounding now and then.
        CHECK(db < -100.0);
    }
}

TEST_CASE("a row without points still reaches the engine at the block's start", "[bridge]")
{
    // The chorus switched on before the first block, by a host value with no
    // lane: the dirty bits carry it, whatever the delivery.
    auto session = br::denseSession();
    session.setup = {{br::row("fx.chorus.on"), 1.0f}};
    const auto exact = br::renderExact(session);
    for (const auto& s : deliveries())
    {
        CHECK(std::isinf(br::differenceDb(renderWith(s, session, 1), exact)));
    }
}

TEST_CASE("the bridge allocates nothing on the audio thread", "[bridge]")
{
    const auto session = br::denseSession();
    for (const auto& s : deliveries())
    {
        br::BridgeProcessor p{s};
        p.setRateAndBufferSizeDetails(br::rate, 512);
        p.prepareToPlay(br::rate, 512);
        juce::AudioBuffer<float> buffer(2, 512);
        juce::MidiBuffer midi;
        midi.ensureSize(1024);
        std::vector<br::Point> queue;
        queue.reserve(4096);
        std::size_t allocations = 0;
        for (int start = 0; start + 512 <= session.length; start += 512)
        {
            queue.clear();
            for (const auto& lane : session.lanes)
            {
                br::queuePoints(lane, start, 512, queue);
            }
            midi.clear();
            midi.addEvents(session.midi, start, 512, -start);
            const anoesis::test::AllocationCounter counter;
            for (const auto& q : queue)
            {
                p.automationPoint(static_cast<int>(q.row), q.offset, q.value, q.ramp);
                p.parameter(q.row).setValue(q.value);
            }
            p.processBlock(buffer, midi);
            allocations += counter.count();
        }
        CHECK(allocations == 0);
        CHECK(p.droppedPoints() == 0);
    }
}

TEST_CASE("the tempo reaches the engine once a block", "[bridge]")
{
    const br::Settings onChange;
    br::Settings everyBlock;
    everyBlock.tempo = br::Tempo::everyBlock;
    br::Settings none;
    none.tempo = br::Tempo::none;

    SECTION("on a change and every block render the same, at a steady tempo and through a ramp")
    {
        auto ramp = syncedArp(120.0);
        ramp.tempo.nodes = {{.sample = 0, .bpm = 120.0}, {.sample = 48000, .bpm = 160.0}};
        for (const auto& session : {syncedArp(90.0), ramp})
        {
            const auto a = renderWith(onChange, session, 512);
            const auto b = renderWith(everyBlock, session, 512);
            CHECK(std::isinf(br::differenceDb(a, b)));
        }
        br::BridgeProcessor p{onChange};
        (void)br::render(p, syncedArp(90.0), 512);
        CHECK(p.tempoEvents() == 0); // sent once, in the first block
    }
    SECTION("not reading it leaves the engine at 120 BPM")
    {
        const auto at90 = syncedArp(90.0);
        const auto at120 = syncedArp(120.0);
        CHECK(std::isinf(br::differenceDb(renderWith(none, at90, 512), renderWith(onChange, at120, 512))));
        CHECK(br::differenceDb(renderWith(onChange, at90, 512), renderWith(onChange, at120, 512)) > -20.0);
    }
    SECTION("a host that reports none leaves 120 BPM")
    {
        auto silent = syncedArp(90.0);
        silent.tempo.reported = false;
        CHECK(std::isinf(br::differenceDb(renderWith(onChange, silent, 512), renderWith(none, silent, 512))));
    }
    SECTION("a report that is no tempo keeps the last one")
    {
        auto broken = syncedArp(90.0);
        broken.tempo.invalidFrom = 20000;
        CHECK(std::isinf(
            br::differenceDb(renderWith(onChange, broken, 512), renderWith(onChange, syncedArp(90.0), 512))));
    }
    SECTION("after a host reset the tempo is sent again")
    {
        auto reset = syncedArp(90.0);
        reset.hostResets = {20000};
        CHECK(std::isinf(br::differenceDb(renderWith(onChange, reset, 512), renderWith(everyBlock, reset, 512))));
    }
}

TEST_CASE("the transport does what each candidate says", "[bridge]")
{
    const br::Settings ignore;
    br::Settings notesOff;
    notesOff.transport = br::Transport::notesOffAtStop;
    br::Settings resetAtJump;
    resetAtJump.transport = br::Transport::resetAtJump;

    SECTION("a start, a locate and a loop are jumps; a block that follows on is not")
    {
        auto s = br::heldChord();
        s.transport = {
            {.sample = 0, .playing = true, .position = 1000},
            {.sample = 20000, .playing = true, .position = 5000},
            {.sample = 30000, .playing = false, .position = 0},
            {.sample = 40000, .playing = true, .position = 0},
        };
        br::BridgeProcessor reset{resetAtJump};
        (void)br::render(reset, s, 37);
        CHECK(reset.resets() == 3);
        br::BridgeProcessor ignored{ignore};
        (void)br::render(ignored, s, 37);
        CHECK(ignored.resets() == 0);
    }
    SECTION("a stop releases notes the host leaves held only with notesOffAtStop")
    {
        const auto s = hungNotes(24000);
        const auto held = renderWith(ignore, s, 512);
        const auto released = renderWith(notesOff, s, 512);
        CHECK(peakBetween(held, 84000, 96000) > 0.01f);
        CHECK(peakBetween(released, 84000, 96000) < 1e-6f);
        // Before the stop they are the same.
        CHECK(std::ranges::equal(std::span{held}.first(48000), std::span{released}.first(48000)));
    }
    SECTION("a deferred host reset silences the engine at the next block")
    {
        auto s = hungNotes(96000);
        s.hostResets = {30000};
        const br::Settings deferred;
        br::Settings ignored;
        ignored.hostReset = br::HostReset::ignore;
        CHECK(peakBetween(renderWith(deferred, s, 512), 30000, 96000) < 1e-6f);
        CHECK(peakBetween(renderWith(ignored, s, 512), 30000, 96000) > 0.01f);
    }
}
