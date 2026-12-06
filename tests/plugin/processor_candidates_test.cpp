// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The processor prototype's own tests (M1.9 task 1, stage 1;
// docs/interop/parameters.md): the Synth in a JUCE processor renders as the
// Synth given the same events, at any host block, splitting a block whose
// events don't fit without changing a sample, and allocating nothing.

#include "processor_candidates.hpp"

#include "allocation_counter.hpp"
#include "render_script.hpp"

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <vector>

namespace pc = anoesis::test::processor;
namespace lib = anoesis::dsp::engine;
namespace sc = anoesis::test::script;

namespace
{

using anoesis::test::script::length;
using anoesis::test::script::rate;
using anoesis::test::script::Script;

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

} // namespace

TEST_CASE("the processor renders as the Synth given the same events, at any host block", "[processor]")
{
    const int block = GENERATE(1, 37, 4096);
    CAPTURE(block);
    const auto script = sc::busyScript(pc::smallTable().size());
    pc::CandidateProcessor processor;
    const auto out = sc::render(processor, script, block, block);
    const auto reference = renderReference(script, block);
    CHECK(sc::peak(out) > 0.01f);
    CHECK(sc::differing(out, reference) == 0);
}

TEST_CASE("a block whose events don't fit is split, and no sample changes", "[processor]")
{
    const int block = GENERATE(37, 512, 4096);
    CAPTURE(block);
    const auto script = sc::busyScript(pc::smallTable().size(), 300);
    pc::CandidateProcessor roomy{pc::Settings{.eventCapacity = 1024}};
    pc::CandidateProcessor tight{pc::Settings{.eventCapacity = 16}};
    const auto a = sc::render(roomy, script, block, block);
    const auto b = sc::render(tight, script, block, block);
    CHECK(sc::differing(a, b) == 0);
    CHECK(tight.dropped() == 0);
}

TEST_CASE("dropping what doesn't fit loses events and changes the output", "[processor]")
{
    const auto script = sc::busyScript(pc::smallTable().size(), 300);
    pc::CandidateProcessor roomy{pc::Settings{.eventCapacity = 1024}};
    pc::CandidateProcessor dropping{pc::Settings{.overflow = pc::Overflow::drop, .eventCapacity = 16}};
    const auto a = sc::render(roomy, script, 512, 512);
    const auto b = sc::render(dropping, script, 512, 512);
    CHECK(dropping.dropped() > 0);
    CHECK(sc::differing(a, b) > 0);
}

TEST_CASE("a block longer than announced renders as announced blocks", "[processor]")
{
    const auto script = sc::busyScript(pc::smallTable().size());
    pc::CandidateProcessor processor;
    const auto out = sc::render(processor, script, 4096, 64);
    CHECK(sc::differing(out, renderReference(script, 4096)) == 0);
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
    const auto script = sc::busyScript(pc::smallTable().size());
    pc::CandidateProcessor a;
    pc::CandidateProcessor b;
    a.engine().voices().forEachVoice([](lib::Synth::Voice& v) { v.drift().setDepthCents(1.5f); });
    b.engine().voices().forEachVoice([](lib::Synth::Voice& v) { v.drift().setDepthCents(1.5f); });
    CHECK(sc::differing(sc::render(a, script, 512, 512), sc::render(b, script, 512, 512)) == 0);

    pc::CandidateProcessor c{pc::Settings{.seed = pc::Seed::count}};
    pc::CandidateProcessor d{pc::Settings{.seed = pc::Seed::count}};
    CHECK(c.seed() != d.seed());
    c.engine().voices().forEachVoice([](lib::Synth::Voice& v) { v.drift().setDepthCents(1.5f); });
    d.engine().voices().forEachVoice([](lib::Synth::Voice& v) { v.drift().setDepthCents(1.5f); });
    CHECK(sc::differing(sc::render(c, script, 512, 512), sc::render(d, script, 512, 512)) > 0);
}

TEST_CASE("the shared table is one per process", "[processor]")
{
    const pc::CandidateProcessor a;
    const pc::CandidateProcessor b{pc::Settings{.table = pc::TableOwner::own}};
    CHECK(&pc::sharedTable() == &pc::sharedTable());
    CHECK(a.seed() == 1);
    CHECK(b.seed() == 1);
}
