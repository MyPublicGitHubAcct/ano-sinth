// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The engine in the plugin's processor, as decided (M1.9 task 1, stage 2;
// docs/interop/parameters.md#as-built): the stage-1 prototype in its decided
// settings (own parameters, dirty bits, split, the shared table) to the bit,
// at host blocks 1/37/4096; no allocation on the audio thread; a seed per
// instance; and every host value reaching the engine.

#include "plugin_processor.hpp"
#include "processor_candidates.hpp"

#include "allocation_counter.hpp"
#include "render_script.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <random>
#include <thread>
#include <vector>

namespace pc = anoesis::test::processor;
namespace sc = anoesis::test::script;
namespace io = anoesis::interop;

namespace
{

/// Both run with denormals flushed, as the plugin's processBlock() does.
template <typename P>
std::vector<float> renderFlushed(P& p, const sc::Script& s, int block, int announced)
{
    const juce::ScopedNoDenormals noDenormals;
    return sc::render(p, s, block, announced);
}

brutalis::PluginProcessor::Options seededOne(std::size_t capacity = brutalis::PluginProcessor::defaultEventCapacity)
{
    return {.seed = 1, .eventCapacity = capacity};
}

std::vector<float> defaultsNormalised()
{
    std::vector<float> v;
    for (const auto& row : brutalis::parameterTable())
    {
        v.push_back(io::normalise(row.spec, row.spec.defaultValue));
    }
    return v;
}

} // namespace

TEST_CASE("the plugin's table is the prototype's", "[plugin][engine]")
{
    const auto table = brutalis::parameterTable();
    const auto prototype = pc::smallTable();
    REQUIRE(table.size() == prototype.size());
    for (std::size_t r = 0; r < table.size(); ++r)
    {
        CHECK(table[r].spec.id == prototype[r].row.id);
        CHECK(table[r].param == prototype[r].param);
        CHECK(table[r].index == prototype[r].index);
        for (int i = 0; i <= 100; ++i)
        {
            const float n = static_cast<float>(i) / 100.0f;
            const float expected = anoesis::test::binding::denormalise(prototype[r].row, n) * prototype[r].scale;
            CHECK(anoesis::test::binding::same(table[r].toEngine(io::denormalise(table[r].spec, n)), expected));
        }
    }
}

TEST_CASE("the plugin renders as the prototype, to the bit, at any host block", "[plugin][engine]")
{
    const int block = GENERATE(1, 37, 4096);
    CAPTURE(block);
    const auto script = sc::busyScript(brutalis::parameterTable().size());
    brutalis::PluginProcessor plugin{seededOne()};
    pc::CandidateProcessor prototype;
    const auto out = renderFlushed(plugin, script, block, block);
    CHECK(sc::peak(out) > 0.01f);
    CHECK(sc::differing(out, renderFlushed(prototype, script, block, block)) == 0);
}

TEST_CASE("every row over its range reaches the engine as the prototype's did", "[plugin][engine]")
{
    const int block = GENERATE(1, 37, 4096);
    CAPTURE(block);
    const auto script = sc::sweepScript(defaultsNormalised());
    brutalis::PluginProcessor plugin{seededOne()};
    pc::CandidateProcessor prototype;
    const auto out = renderFlushed(plugin, script, block, block);
    CHECK(sc::differing(out, renderFlushed(prototype, script, block, block)) == 0);
    for (std::size_t r = 0; r < brutalis::parameterTable().size(); ++r)
    {
        CHECK(anoesis::test::binding::same(plugin.sentValue(r), plugin.parameter(r).value()));
    }
}

TEST_CASE("a block whose events don't fit is split as the prototype splits it", "[plugin][engine]")
{
    const int block = GENERATE(37, 512, 4096);
    CAPTURE(block);
    const auto script = sc::busyScript(brutalis::parameterTable().size(), 300);
    brutalis::PluginProcessor roomy{seededOne()};
    brutalis::PluginProcessor tight{seededOne(16)};
    pc::CandidateProcessor prototype{pc::Settings{.eventCapacity = 16}};
    const auto a = renderFlushed(roomy, script, block, block);
    const auto b = renderFlushed(tight, script, block, block);
    CHECK(sc::differing(a, b) == 0);
    CHECK(sc::differing(b, renderFlushed(prototype, script, block, block)) == 0);
}

TEST_CASE("the split puts a piece's end before the events at its sample", "[plugin][engine]")
{
    // 40 notes at sample 10 in a buffer of 16: the first piece ends at 10.
    brutalis::PluginProcessor plugin{seededOne(16)};
    plugin.setRateAndBufferSizeDetails(sc::rate, 64);
    plugin.prepareToPlay(sc::rate, 64);
    juce::AudioBuffer<float> buffer(2, 64);
    juce::MidiBuffer midi;
    for (int i = 0; i < 40; ++i)
    {
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 1, i), 10);
    }
    plugin.processBlock(buffer, midi);
    // [0, 10) alone; then the events at 10 in empty pieces of 16; then the rest.
    CHECK(plugin.pieces() == 4);
}

TEST_CASE("a block longer than announced renders as the prototype", "[plugin][engine]")
{
    const auto script = sc::busyScript(brutalis::parameterTable().size());
    brutalis::PluginProcessor plugin{seededOne()};
    pc::CandidateProcessor prototype;
    CHECK(sc::differing(renderFlushed(plugin, script, 4096, 64), renderFlushed(prototype, script, 4096, 64)) == 0);
}

TEST_CASE("the plugin's processBlock allocates nothing", "[plugin][engine]")
{
    brutalis::PluginProcessor plugin;
    plugin.setRateAndBufferSizeDetails(sc::rate, 512);
    plugin.prepareToPlay(sc::rate, 512);
    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    midi.ensureSize(16384);
    for (int i = 0; i < 1500; ++i)
    {
        midi.addEvent(juce::MidiMessage::noteOn(1, 40 + (i % 30), static_cast<juce::uint8>(100)), i / 3);
    }
    plugin.processBlock(buffer, midi);
    for (std::size_t r = 0; r < brutalis::parameterTable().size(); ++r)
    {
        plugin.parameter(r).setValueNotifyingHost(0.9f);
    }
    std::size_t allocations = 0;
    {
        const anoesis::test::AllocationCounter counter;
        plugin.processBlock(buffer, midi);
        allocations = counter.count();
    }
    CHECK(plugin.pieces() > 1);
    CHECK(allocations == 0);
}

TEST_CASE("each instance draws its own seed", "[plugin][engine]")
{
    const brutalis::PluginProcessor a;
    const brutalis::PluginProcessor b;
    const brutalis::PluginProcessor c{seededOne()};
    CHECK(a.seed() != b.seed());
    CHECK(c.seed() == 1);
}

TEST_CASE("instances share one minBLEP table, built once", "[plugin][engine]")
{
    const auto* table = &brutalis::sharedMinBlepTable();
    const brutalis::PluginProcessor a;
    const brutalis::PluginProcessor b;
    CHECK(&brutalis::sharedMinBlepTable() == table);
    // A new instance no longer pays for a table (32 ms of the 32.1, Table 2).
    const auto t0 = std::chrono::steady_clock::now();
    const anoesis::dsp::MinBlepTable own{anoesis::dsp::minBlepTaps};
    const auto t1 = std::chrono::steady_clock::now();
    const brutalis::PluginProcessor c;
    const auto t2 = std::chrono::steady_clock::now();
    CHECK((t2 - t1) < (t1 - t0) / 2);
}

TEST_CASE("under host and message-thread writers the engine ends with every row's last value",
          "[plugin][engine][threads]")
{
    brutalis::PluginProcessor plugin;
    plugin.setRateAndBufferSizeDetails(sc::rate, 64);
    plugin.prepareToPlay(sc::rate, 64);
    const auto rows = brutalis::parameterTable().size();

    std::atomic<bool> writing{true};
    std::thread audio{[&]
                      {
                          juce::AudioBuffer<float> buffer(2, 64);
                          juce::MidiBuffer midi;
                          midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 0);
                          while (writing.load(std::memory_order_acquire))
                          {
                              plugin.processBlock(buffer, midi);
                          }
                      }};
    const auto writer = [&](std::uint32_t seed)
    {
        std::mt19937 rng{seed};
        std::uniform_real_distribution<float> value{0.0f, 1.0f};
        for (int i = 0; i < 5000; ++i)
        {
            plugin.parameter(static_cast<std::size_t>(rng()) % rows).setValueNotifyingHost(value(rng));
        }
    };
    std::thread host{writer, 1U};
    std::thread message{writer, 2U};
    host.join();
    message.join();
    writing.store(false, std::memory_order_release);
    audio.join();

    juce::AudioBuffer<float> buffer(2, 64);
    juce::MidiBuffer none;
    plugin.processBlock(buffer, none);
    for (std::size_t r = 0; r < rows; ++r)
    {
        CHECK(anoesis::test::binding::same(plugin.sentValue(r), plugin.parameter(r).value()));
    }
}
