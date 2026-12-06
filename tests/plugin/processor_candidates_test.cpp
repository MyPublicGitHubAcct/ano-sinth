// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The processor prototype's own tests (M1.9 task 1, stage 1;
// docs/interop/parameters.md): the Synth in a JUCE processor renders as the
// Synth given the same events, at any host block, splitting a block whose
// events don't fit without changing a sample, and allocating nothing.

#include "processor_candidates.hpp"

#include "allocation_counter.hpp"

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace pc = anoesis::test::processor;
namespace lib = anoesis::dsp::engine;

namespace
{

constexpr double rate = 48000.0;
constexpr int length = 24000;

/// A host change: row, normalised value, at a sample (applied by the host
/// before the block that contains it).
struct HostChange
{
    int sample = 0;
    std::size_t row = 0;
    float normalised = 0.0f;
};

struct Script
{
    juce::MidiBuffer midi;
    std::vector<HostChange> changes;
};

/// Notes, a chord, CCs and the bend, and changes to every row, with a long
/// silence at the end.
Script busyScript(int ccPerBurst = 0)
{
    Script s;
    const std::array keys{48, 55, 60, 64, 67};
    for (std::size_t i = 0; i < keys.size(); ++i)
    {
        const int at = 100 + (static_cast<int>(i) * 977);
        s.midi.addEvent(juce::MidiMessage::noteOn(1, keys[i], static_cast<juce::uint8>(90)), at);
        s.midi.addEvent(juce::MidiMessage::noteOff(1, keys[i]), at + 6000);
    }
    s.midi.addEvent(juce::MidiMessage::pitchWheel(1, 12000), 3001);
    s.midi.addEvent(juce::MidiMessage::controllerEvent(1, 1, 90), 4001);
    // A dense burst: the wheel and, every fourth event, a short note, so an
    // event that is lost is heard.
    for (int c = 0; c < ccPerBurst; ++c)
    {
        const int at = 5000 + (c % 3);
        if (c % 4 == 3)
        {
            const int key = 36 + (c % 48);
            s.midi.addEvent(juce::MidiMessage::noteOn(1, key, static_cast<juce::uint8>(80)), at);
            s.midi.addEvent(juce::MidiMessage::noteOff(1, key), at + 2000);
        }
        else
        {
            s.midi.addEvent(juce::MidiMessage::controllerEvent(1, 1, c % 128), at);
        }
    }
    const auto rows = pc::smallTable().size();
    for (std::size_t r = 0; r < rows; ++r)
    {
        s.changes.push_back({.sample = 1500 + (static_cast<int>(r) * 1100), .row = r, .normalised = 0.3f});
    }
    return s;
}

/// The processor's output for a script at a host block.
std::vector<float> renderProcessor(pc::CandidateProcessor& p, const Script& s, int block, int announced)
{
    p.setRateAndBufferSizeDetails(rate, announced);
    p.prepareToPlay(rate, announced);
    std::vector<float> out;
    out.reserve(static_cast<std::size_t>(length) * 2);
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer midi;
    for (int start = 0; start < length; start += block)
    {
        const int n = std::min(block, length - start);
        buffer.setSize(2, n, false, false, true);
        for (const auto& c : s.changes)
        {
            if (c.sample >= start && c.sample < start + n)
            {
                p.parameter(c.row).setValueNotifyingHost(c.normalised);
            }
        }
        midi.clear();
        midi.addEvents(s.midi, start, n, -start);
        p.processBlock(buffer, midi);
        for (int i = 0; i < n; ++i)
        {
            out.push_back(buffer.getSample(0, i));
            out.push_back(buffer.getSample(1, i));
        }
    }
    return out;
}

/// The same through the Synth alone: each change at the start of the block
/// that contains it, the MIDI at its sample.
std::vector<float> renderReference(const Script& s, int block)
{
    auto synth = std::make_unique<lib::Synth>(pc::sharedTable(), 1);
    for (const auto& r : pc::smallTable())
    {
        synth->setImmediately(r.param, r.row.defaultValue * r.scale, r.index);
    }
    synth->prepare(
        {.sampleRate = static_cast<float>(rate), .maxBlockSize = static_cast<std::size_t>(block), .numChannels = 2});
    anoesis::test::Buffer audio{2, static_cast<std::size_t>(length)};
    std::vector<lib::EngineEvent> events;
    for (int start = 0; start < length; start += block)
    {
        const int n = std::min(block, length - start);
        events.clear();
        for (const auto& c : s.changes)
        {
            if (c.sample >= start && c.sample < start + n)
            {
                const auto& r = pc::smallTable()[c.row];
                lib::EngineEvent e;
                e.kind = lib::EventKind::parameter;
                e.param = r.param;
                e.index = r.index;
                e.value = anoesis::test::binding::denormalise(r.row, c.normalised) * r.scale;
                events.push_back(e);
            }
        }
        for (const auto meta : s.midi)
        {
            if (meta.samplePosition >= start && meta.samplePosition < start + n)
            {
                if (const auto m = pc::toEngine(meta.getMessage()))
                {
                    lib::EngineEvent e;
                    e.offset = static_cast<std::size_t>(meta.samplePosition - start);
                    e.kind = lib::EventKind::midi;
                    e.midi = *m;
                    events.push_back(e);
                }
            }
        }
        std::ranges::stable_sort(events, {}, &lib::EngineEvent::offset);
        synth->process(audio.block().subBlock(static_cast<std::size_t>(start), static_cast<std::size_t>(n)), events);
    }
    std::vector<float> out;
    for (std::size_t i = 0; i < audio.numSamples(); ++i)
    {
        out.push_back(audio.channel(0)[i]);
        out.push_back(audio.channel(1)[i]);
    }
    return out;
}

std::size_t differing(std::span<const float> a, std::span<const float> b)
{
    std::size_t d = 0;
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i)
    {
        d += std::bit_cast<std::uint32_t>(a[i]) == std::bit_cast<std::uint32_t>(b[i]) ? 0 : 1;
    }
    return d + std::max(a.size(), b.size()) - std::min(a.size(), b.size());
}

float peak(std::span<const float> a)
{
    float p = 0.0f;
    for (const float v : a)
    {
        p = std::max(p, std::abs(v));
    }
    return p;
}

} // namespace

TEST_CASE("the processor renders as the Synth given the same events, at any host block", "[processor]")
{
    const int block = GENERATE(1, 37, 4096);
    CAPTURE(block);
    const auto script = busyScript();
    pc::CandidateProcessor processor;
    const auto out = renderProcessor(processor, script, block, block);
    const auto reference = renderReference(script, block);
    CHECK(peak(out) > 0.01f);
    CHECK(differing(out, reference) == 0);
}

TEST_CASE("a block whose events don't fit is split, and no sample changes", "[processor]")
{
    const int block = GENERATE(37, 512, 4096);
    CAPTURE(block);
    const auto script = busyScript(300);
    pc::CandidateProcessor roomy{pc::Settings{.eventCapacity = 1024}};
    pc::CandidateProcessor tight{pc::Settings{.eventCapacity = 16}};
    const auto a = renderProcessor(roomy, script, block, block);
    const auto b = renderProcessor(tight, script, block, block);
    CHECK(differing(a, b) == 0);
    CHECK(tight.dropped() == 0);
}

TEST_CASE("dropping what doesn't fit loses events and changes the output", "[processor]")
{
    const auto script = busyScript(300);
    pc::CandidateProcessor roomy{pc::Settings{.eventCapacity = 1024}};
    pc::CandidateProcessor dropping{pc::Settings{.overflow = pc::Overflow::drop, .eventCapacity = 16}};
    const auto a = renderProcessor(roomy, script, 512, 512);
    const auto b = renderProcessor(dropping, script, 512, 512);
    CHECK(dropping.dropped() > 0);
    CHECK(differing(a, b) > 0);
}

TEST_CASE("a block longer than announced renders as announced blocks", "[processor]")
{
    const auto script = busyScript();
    pc::CandidateProcessor processor;
    const auto out = renderProcessor(processor, script, 4096, 64);
    CHECK(differing(out, renderReference(script, 4096)) == 0);
}

TEST_CASE("processBlock allocates nothing", "[processor]")
{
    pc::CandidateProcessor processor;
    processor.setRateAndBufferSizeDetails(rate, 512);
    processor.prepareToPlay(rate, 512);
    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    midi.ensureSize(4096);
    for (int i = 0; i < 64; ++i)
    {
        midi.addEvent(juce::MidiMessage::noteOn(1, 40 + (i % 30), static_cast<juce::uint8>(100)), i * 7);
    }
    processor.processBlock(buffer, midi); // the first block warms nothing up: the engine is prepared
    processor.parameter(0).setValueNotifyingHost(0.9f);
    std::size_t allocations = 0;
    {
        const anoesis::test::AllocationCounter counter;
        processor.processBlock(buffer, midi);
        allocations = counter.count();
    }
    CHECK(allocations == 0);
}

TEST_CASE("seeds: fixed instances sound the same, counted ones differ", "[processor]")
{
    const auto script = busyScript();
    pc::CandidateProcessor a;
    pc::CandidateProcessor b;
    a.engine().voices().forEachVoice([](lib::Synth::Voice& v) { v.drift().setDepthCents(1.5f); });
    b.engine().voices().forEachVoice([](lib::Synth::Voice& v) { v.drift().setDepthCents(1.5f); });
    CHECK(differing(renderProcessor(a, script, 512, 512), renderProcessor(b, script, 512, 512)) == 0);

    pc::CandidateProcessor c{pc::Settings{.seed = pc::Seed::count}};
    pc::CandidateProcessor d{pc::Settings{.seed = pc::Seed::count}};
    CHECK(c.seed() != d.seed());
    c.engine().voices().forEachVoice([](lib::Synth::Voice& v) { v.drift().setDepthCents(1.5f); });
    d.engine().voices().forEachVoice([](lib::Synth::Voice& v) { v.drift().setDepthCents(1.5f); });
    CHECK(differing(renderProcessor(c, script, 512, 512), renderProcessor(d, script, 512, 512)) > 0);
}

TEST_CASE("the shared table is one per process", "[processor]")
{
    const pc::CandidateProcessor a;
    const pc::CandidateProcessor b{pc::Settings{.table = pc::TableOwner::own}};
    CHECK(&pc::sharedTable() == &pc::sharedTable());
    CHECK(a.seed() == 1);
    CHECK(b.seed() == 1);
}
