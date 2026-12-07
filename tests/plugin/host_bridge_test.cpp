// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The host bridge as decided (M1.9 task 3, stage 2;
// docs/interop/host-bridge.md#as-built): the plugin is the stage-1 prototype
// at the decided settings (the host's points as ramps on a 32-sample grid,
// the tempo on change, a start, a loop and a locate a crossfaded reset, a stop
// releasing the notes, the host's reset on the next block), to the bit, at
// host blocks 1, 37, 512 and 4096; nothing allocates; the shims map the
// formats' parameter IDs to the plugin's rows.

#include "bridge_candidates.hpp"

#include "allocation_counter.hpp"
#include "earlier_settings.hpp"
#include "plugin_processor.hpp"
#include "shims/host_points.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>
#include <span>
#include <thread>
#include <vector>

namespace br = anoesis::test::bridge;
using Catch::Matchers::WithinULP;

namespace
{

/// The prototype's settings the project owner chose.
br::Settings decided()
{
    br::Settings s;
    s.delivery = br::Delivery::ramps;
    s.rampGrid = 32;
    s.tempo = br::Tempo::onChange;
    s.transport = {
        .start = br::Action::crossfade,
        .stop = br::Action::releaseNotes,
        .loop = br::Action::crossfade,
        .locate = br::Action::crossfade,
    };
    s.hostReset = br::HostReset::deferred;
    return s;
}

brutalis::PluginProcessor::Options seededOne()
{
    return brutalis::PluginProcessor::Options{.seed = 1, .settings = anoesis::test::earlierSettings()};
}

/// The chorus and the delay on, Feedback 60%.
std::vector<std::pair<std::size_t, float>> ringingEffects()
{
    return {
        {br::row("fx.chorus.on"), 1.0f},
        {br::row("fx.delay.on"), 1.0f},
        {br::row("fx.delay.feedback"), 0.6f},
    };
}

/// Every transport event over notes and ringing effects, a host reset, and
/// the tempo moving under a synced arpeggiator.
br::Session transportSession()
{
    auto s = br::heldChord(96000);
    s.setup = ringingEffects();
    s.setup.emplace_back(br::row("arp.on"), 1.0f);
    s.setup.emplace_back(br::row("tempo.sync"), 1.0f);
    for (const int at : {30000, 45000, 62000, 80000})
    {
        s.midi.addEvent(juce::MidiMessage::noteOn(1, 67, static_cast<juce::uint8>(90)), at);
        s.midi.addEvent(juce::MidiMessage::noteOff(1, 67), at + 4000);
    }
    s.loop = br::LoopRange{.start = 0, .end = 36000};
    s.transport = {
        {.sample = 0, .playing = true, .position = 0},
        {.sample = 36000, .playing = true, .position = 0},      // the loop's start
        {.sample = 50000, .playing = true, .position = 100000}, // a locate
        {.sample = 60000, .playing = false, .position = 110000},
        {.sample = 70000, .playing = true, .position = 0},
        {.sample = 70100, .playing = true, .position = 5000}, // a locate inside the start's fade
    };
    s.tempo.nodes = {{.sample = 0, .bpm = 120.0}, {.sample = 96000, .bpm = 150.0}};
    s.hostResets = {66000};
    return s;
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

/// A play head for a hand-run host.
class PlayHead final : public juce::AudioPlayHead
{
public:
    [[nodiscard]] juce::Optional<PositionInfo> getPosition() const override
    {
        return info;
    }
    PositionInfo info;
};

/// A shim for one format, to check its IDs against the plugin's rows.
template <std::uint32_t (*FormatIdOf)(const juce::String&)>
class TestShim final : public brutalis::shim::Shim
{
protected:
    [[nodiscard]] std::uint32_t formatId(const juce::String& id) const override
    {
        return FormatIdOf(id);
    }
};

/// Takes the points a shim sends, and counts them.
class Spy final : public brutalis::shim::PointSink
{
public:
    void hostPoint(int /*index*/, int /*offset*/, float /*value*/, int /*ramp*/) noexcept override
    {
        ++count;
    }
    int count = 0;
};

} // namespace

TEST_CASE("the plugin is the prototype at the decided settings, to the bit", "[host-bridge]")
{
    auto dense = br::denseSession();
    dense.setup = {{br::row("fx.chorus.on"), 1.0f}};
    SECTION("automation, at blocks of 1, 37, 512 and 4096")
    {
        for (const auto& session : {br::sparseSession(), dense})
        {
            for (const int block : {1, 37, 512, 4096})
            {
                CAPTURE(session.lanes.size(), block);
                br::BridgeProcessor prototype{decided()};
                brutalis::PluginProcessor plugin{seededOne()};
                const auto a = br::render(prototype, session, block);
                const auto b = br::render(plugin, session, block);
                CHECK(std::ranges::equal(a, b));
                CHECK(plugin.droppedPoints() == 0);
            }
        }
    }
    SECTION("the transport, the tempo and the host's reset, at blocks of 37, 512 and 4096")
    {
        auto session = transportSession();
        session.lanes = dense.lanes;
        for (const int block : {37, 512, 4096})
        {
            CAPTURE(block);
            br::BridgeProcessor prototype{decided()};
            brutalis::PluginProcessor plugin{seededOne()};
            const auto a = br::render(prototype, session, block);
            const auto b = br::render(plugin, session, block);
            // The prototype drops a fade that a second event starts inside it
            // (the locate 100 samples after the start); the plugin carries it
            // on. Up to there, and after both fades, they are the same.
            const auto split = 2 * std::size_t{70100};
            const auto after = 2 * std::size_t{70100 + 144};
            CHECK(std::ranges::equal(std::span{a}.first(split), std::span{b}.first(split)));
            CHECK(std::ranges::equal(std::span{a}.subspan(after), std::span{b}.subspan(after)));
            CHECK(plugin.transportCounts().starts == prototype.seen().starts);
            CHECK(plugin.transportCounts().stops == prototype.seen().stops);
            CHECK(plugin.transportCounts().loops == prototype.seen().loops);
            CHECK(plugin.transportCounts().locates == prototype.seen().locates);
            CHECK(plugin.resets() == prototype.resets());
        }
    }
}

TEST_CASE("the plugin answers the transport itself", "[host-bridge]")
{
    SECTION("a start, a stop, a loop and a locate, each told apart")
    {
        brutalis::PluginProcessor plugin{seededOne()};
        (void)br::render(plugin, transportSession(), 512);
        CHECK(plugin.transportCounts().starts == 2);
        CHECK(plugin.transportCounts().stops == 1);
        CHECK(plugin.transportCounts().loops == 1);
        CHECK(plugin.transportCounts().locates == 2);
        // Every start, loop and locate resets, and the host's reset.
        CHECK(plugin.resets() == 6);
    }
    SECTION("a stop releases notes the host leaves held, and leaves the tails ringing")
    {
        // A note with no note-off, stopped at 0.5 s.
        br::Session s;
        s.length = 96000;
        s.midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 100);
        s.transport = {
            {.sample = 0, .playing = true, .position = 0},
            {.sample = 24000, .playing = false, .position = 0},
        };
        brutalis::PluginProcessor plugin{seededOne()};
        CHECK(peakBetween(br::render(plugin, s, 512), 84000, 96000) < 1e-6f); // nothing hangs
        // With the delay on, the tail rings on after the stop.
        s.setup = ringingEffects();
        brutalis::PluginProcessor ringing{seededOne()};
        CHECK(peakBetween(br::render(ringing, s, 512), 30000, 48000) > 0.01f);
    }
    SECTION("a crossfaded reset at a loop: the old sound fades out over 3 ms")
    {
        const auto s = transportSession();
        brutalis::PluginProcessor plugin{seededOne()};
        const auto out = br::render(plugin, s, 512);
        // Ringing before the loop point, and no step at it.
        const float before = peakBetween(out, 35000, 36000);
        REQUIRE(before > 0.01f);
        const auto step = std::abs(out[std::size_t{2} * 36000] - out[(std::size_t{2} * 36000) - 2]);
        CHECK(step < 0.5f * before);
    }
    SECTION("the host's reset silences the engine from the next block, from another thread")
    {
        brutalis::PluginProcessor plugin{seededOne()};
        plugin.setRateAndBufferSizeDetails(br::rate, 512);
        plugin.prepareToPlay(br::rate, 512);
        juce::AudioBuffer<float> buffer(2, 512);
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 0);
        plugin.processBlock(buffer, midi);
        midi.clear();
        std::thread host{[&] { plugin.reset(); }};
        host.join();
        plugin.processBlock(buffer, midi);
        CHECK(buffer.getMagnitude(0, 512) < 1e-6f);
        CHECK(plugin.resets() == 1);
    }
}

TEST_CASE("the host's reset is safe from any thread while the plugin renders", "[host-bridge]")
{
    brutalis::PluginProcessor plugin{seededOne()};
    plugin.setRateAndBufferSizeDetails(br::rate, 64);
    plugin.prepareToPlay(br::rate, 64);
    juce::AudioBuffer<float> buffer(2, 64);
    juce::MidiBuffer midi;
    std::atomic<bool> done{false};
    std::thread host{[&]
                     {
                         while (!done.load())
                         {
                             plugin.reset();
                             std::this_thread::yield();
                         }
                     }};
    for (int b = 0; b < 2000; ++b)
    {
        midi.clear();
        if (b % 50 == 0)
        {
            midi.addEvent(juce::MidiMessage::noteOn(1, 60 + (b % 12), static_cast<juce::uint8>(100)), 3);
        }
        plugin.processBlock(buffer, midi);
    }
    done.store(true);
    host.join();
    CHECK(plugin.resets() > 0);
}

TEST_CASE("the host bridge allocates nothing on the audio thread", "[host-bridge]")
{
    const auto session = br::denseSession();
    brutalis::PluginProcessor plugin{seededOne()};
    plugin.setRateAndBufferSizeDetails(br::rate, 512);
    plugin.prepareToPlay(br::rate, 512);
    PlayHead head;
    plugin.setPlayHead(&head);
    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    midi.ensureSize(1024);
    std::vector<br::Point> queue;
    queue.reserve(4096);
    std::size_t allocations = 0;
    std::int64_t position = 0;
    for (int start = 0, b = 0; start + 512 <= session.length; start += 512, ++b)
    {
        queue.clear();
        for (const auto& lane : session.lanes)
        {
            br::queuePoints(lane, start, 512, queue);
        }
        midi.clear();
        midi.addEvents(session.midi, start, 512, -start);
        if (b % 10 == 0)
        {
            position = 0; // a loop every 10 blocks; a stop and a start between
        }
        head.info = {};
        head.info.setIsPlaying(b % 25 != 24);
        head.info.setBpm(120.0 + static_cast<double>(b));
        head.info.setTimeInSamples(position);
        head.info.setPpqPosition(static_cast<double>(position) / 24000.0);
        head.info.setIsLooping(true);
        head.info.setLoopPoints(juce::AudioPlayHead::LoopPoints{.ppqStart = 0.0, .ppqEnd = 10.0 * 512 / 24000.0});
        const anoesis::test::AllocationCounter counter;
        for (const auto& q : queue)
        {
            plugin.hostPoint(static_cast<int>(q.row), q.offset, q.value, q.ramp);
            plugin.parameter(q.row).setValue(q.value);
        }
        plugin.processBlock(buffer, midi);
        allocations += counter.count();
        position += 512;
    }
    plugin.setPlayHead(nullptr);
    CHECK(allocations == 0);
    CHECK(plugin.droppedPoints() == 0);
    CHECK(plugin.resets() > 0);
}

TEST_CASE("a row whose points don't fit takes the host's value at the block's start", "[host-bridge]")
{
    brutalis::PluginProcessor plugin{brutalis::PluginProcessor::Options{
        .seed = 1,
        .pointCapacity = 2,
        .settings = anoesis::test::earlierSettings(),
    }};
    plugin.setRateAndBufferSizeDetails(br::rate, 512);
    plugin.prepareToPlay(br::rate, 512);
    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    const auto cutoff = br::row("filter.a.cutoff");
    for (const int at : {100, 200, 300})
    {
        plugin.hostPoint(static_cast<int>(cutoff), at, static_cast<float>(at) / 1000.0f, 0);
    }
    plugin.parameter(cutoff).setValue(0.3f);
    plugin.processBlock(buffer, midi);
    CHECK(plugin.droppedPoints() == 1);
    CHECK_THAT(plugin.receivedValue(cutoff), WithinULP(plugin.parameter(cutoff).value(), 0));
}

TEST_CASE("the shims know the plugin's parameters by each format's IDs", "[host-bridge]")
{
    brutalis::PluginProcessor plugin{seededOne()};
    const auto& parameters = plugin.getParameters();
    // The rows are the processor's parameters, in order: a parameter's index
    // is its row.
    REQUIRE(static_cast<std::size_t>(parameters.size()) == brutalis::parameterTable().rows.size());
    for (std::size_t r = 0; r < brutalis::parameterTable().rows.size(); ++r)
    {
        CHECK(parameters[static_cast<int>(r)] == &plugin.parameter(r));
    }
    const auto check = [&](brutalis::shim::Shim& shim, std::uint32_t (*idOf)(const juce::String&))
    {
        Spy spy;
        shim.attach(plugin, spy);
        std::set<std::uint32_t> ids;
        for (int i = 0; i < parameters.size(); ++i)
        {
            const auto& id = plugin.parameter(static_cast<std::size_t>(i)).getParameterID();
            CHECK(ids.insert(idOf(id)).second); // no two rows share an ID
            CHECK(shim.indexOf(idOf(id)) == i);
        }
        CHECK(shim.indexOf(idOf("no.such.parameter")) == -1);
    };
    TestShim<&brutalis::shim::vst3ParameterId> vst3;
    check(vst3, &brutalis::shim::vst3ParameterId);
    TestShim<&brutalis::shim::auParameterId> au;
    check(au, &brutalis::shim::auParameterId);
    // JUCE's formulas: VST3's public function (Studio One's bit cleared); AU
    // the same hash in 9.0.5's wrapper (generateAUParameterID).
    CHECK(brutalis::shim::vst3ParameterId("main.volume") ==
          juce::VST3ClientExtensions::convertJuceParameterId("main.volume", true));
    CHECK(brutalis::shim::auParameterId("main.volume") ==
          (static_cast<std::uint32_t>(juce::String{"main.volume"}.hashCode()) & 0x7fffffffU));
}

TEST_CASE("a processor attaches to the shim that creates it, on its thread only", "[host-bridge]")
{
    TestShim<&brutalis::shim::vst3ParameterId> shim;
    {
        const brutalis::shim::Creating creating{shim};
        const brutalis::PluginProcessor plugin{seededOne()};
        CHECK(shim.attached());
        bool elsewhere = true;
        std::thread other{[&] { elsewhere = brutalis::shim::creatingShim() != nullptr; }};
        other.join();
        CHECK_FALSE(elsewhere);
    }
    CHECK(brutalis::shim::creatingShim() == nullptr);
    const TestShim<&brutalis::shim::vst3ParameterId> later;
    const brutalis::PluginProcessor plugin{seededOne()};
    CHECK_FALSE(later.attached());
}
