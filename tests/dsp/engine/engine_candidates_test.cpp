// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The engine's frame, stage 1 (M1.8 task 1; docs/dsp/engine-events.md): the
// prototype's own tests. Every sample-accurate candidate reproduces the test
// assembly it replaces (LibrarySoloEngine) to the bit, its output doesn't
// depend on the host's blocks across a long silence, and nothing allocates;
// each other axis does what it claims.

#include "engine_support.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::engine;

namespace
{

constexpr std::array<std::size_t, 3> hostBlocks{1, 37, 4096};

const Settings defaults;

Settings with(Split split, SameSample order = SameSample::parametersFirst)
{
    Settings s;
    s.split = split;
    s.order = order;
    return s;
}

} // namespace

TEST_CASE("Engine candidates: the frame is LibrarySoloEngine to the bit at host blocks 1/37/4096", "[engine]")
{
    const auto events = assemblyScript();
    for (const auto* patch : {&initPatch, &twoParts, &pad})
    {
        for (const auto block : hostBlocks)
        {
            Setup s;
            s.patch = *patch;
            s.hostBlock = block;
            const auto reference = renderAssembly(s, events);
            REQUIRE(energy(reference.out) > 1.0);
            for (const auto split : {Split::everyEvent, Split::perStage})
            {
                const auto r = renderCandidate(with(split), s, events);
                CAPTURE(block, static_cast<int>(split));
                CHECK(sameBits(r.out, reference.out));
                CHECK(r.allocations == 0);
                CHECK(r.guard == 0);
            }
        }
    }
}

TEST_CASE("Engine candidates: the output doesn't depend on the host's blocks, across a long silence", "[engine]")
{
    Setup s;
    s.patch = pad;
    s.length = 72000;
    const auto events = busyScript(7, s.length, 36000);
    for (const auto split : {Split::everyEvent, Split::perStage, Split::grid32})
    {
        for (const auto order : {SameSample::parametersFirst, SameSample::notesFirst, SameSample::listOrder})
        {
            CAPTURE(static_cast<int>(split), static_cast<int>(order));
            s.hostBlock = 4096;
            const auto reference = renderCandidate(with(split, order), s, events);
            REQUIRE(energy(reference.out) > 1.0);
            CHECK(reference.allocations == 0);
            CHECK(reference.dropped == 0);
            CHECK(reference.guard == 0);
            for (const auto block : {std::size_t{1}, std::size_t{37}})
            {
                s.hostBlock = block;
                const auto r = renderCandidate(with(split, order), s, events);
                CHECK(sameBits(r.out, reference.out));
                CHECK(r.allocations == 0);
            }
        }
    }
    // blockStart, JUCE's delivery, does.
    s.hostBlock = 4096;
    const auto large = renderCandidate(with(Split::blockStart), s, events);
    s.hostBlock = 37;
    const auto small = renderCandidate(with(Split::blockStart), s, events);
    CHECK_FALSE(sameBits(large.out, small.out));
}

TEST_CASE("Engine candidates: a host block longer than prepared is processed in chunks, unchanged", "[engine]")
{
    Setup s;
    s.patch = pad;
    s.length = 30000;
    const auto events = busyScript(11, s.length, 6000);
    s.hostBlock = 4096;
    const auto reference = renderCandidate(defaults, s, events);
    s.maxBlock = 1000; // every host block is longer than prepare() said
    const auto chunked = renderCandidate(defaults, s, events);
    CHECK(sameBits(chunked.out, reference.out));
    CHECK(chunked.allocations == 0);
}

TEST_CASE("Engine candidates: perStage and the caller-split form are everyEvent to the bit", "[engine]")
{
    Setup s;
    s.patch = pad;
    s.length = 30000;
    s.hostBlock = 37;
    const auto events = busyScript(3, s.length, 4800);
    const auto reference = renderCandidate(with(Split::everyEvent), s, events);
    CHECK(sameBits(renderCandidate(defaults, s, events).out, reference.out));
    CHECK(sameBits(renderCallerSplit(s, events).out, reference.out));
}

TEST_CASE("Engine candidates: grid32 is everyEvent with each change moved to the next multiple of 32", "[engine]")
{
    Setup s;
    s.patch = pad;
    s.length = 30000;
    s.hostBlock = 37;
    const auto events = busyScript(5, s.length, 4800);
    auto quantised = events;
    for (auto& e : quantised)
    {
        if (e.kind == EventKind::parameter)
        {
            e.offset = ((e.offset + 31) / 32) * 32;
        }
    }
    quantised = sorted(std::move(quantised));
    const auto reference = renderCandidate(defaults, s, quantised);
    const auto grid = renderCandidate(with(Split::grid32), s, events);
    CHECK(sameBits(grid.out, reference.out));
    CHECK_FALSE(sameBits(renderCandidate(defaults, s, events).out, reference.out));
}

TEST_CASE("Engine candidates: with parametersFirst a note starts with the parameters at its sample", "[engine]")
{
    Setup s;
    s.patch = pad;
    s.length = 12000;
    s.hostBlock = 37;
    // The attack, filter A's response and its drive change at the note-on's
    // sample; the reference sets them a sample before, with nothing sounding.
    // Only the filter's two depend on the order (report table 4): a note-on
    // from silence takes every other knob as if it had been set before it.
    const std::vector<EngineEvent> together{
        param(1000, Param::ampAttack, 0.2f, 0),
        param(1000, Param::filterResponse, 5.0f, 0),
        param(1000, Param::filterDrive, 4.0f, 0),
        noteOn(1000, 60),
        noteOff(9000, 60),
    };
    std::vector<EngineEvent> before = together;
    for (std::size_t i = 0; i < 3; ++i)
    {
        before[i].offset = 999;
    }
    auto noteListedFirst = together;
    std::rotate(noteListedFirst.begin(), noteListedFirst.begin() + 3, noteListedFirst.begin() + 4);

    const auto reference = renderCandidate(defaults, s, before);
    const auto first = renderCandidate(defaults, s, together);
    CHECK(sameBits(first.out, reference.out));
    const auto notes = renderCandidate(with(Split::everyEvent, SameSample::notesFirst), s, together);
    CHECK(differenceDb(notes.out, reference.out, 1000, 5800) > -40.0);
    const auto listed = renderCandidate(with(Split::everyEvent, SameSample::listOrder), s, noteListedFirst);
    CHECK(sameBits(listed.out, notes.out));
    CHECK(sameBits(renderCandidate(with(Split::everyEvent, SameSample::listOrder), s, together).out, first.out));
    // parametersFirst whatever the list's order, at a sample inside a piece
    // (1000 is inside a host block of 37) and at a block's start.
    for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
    {
        s.hostBlock = block;
        CHECK(sameBits(renderCandidate(defaults, s, noteListedFirst).out, reference.out));
        CHECK(sameBits(renderCandidate(with(Split::everyEvent), s, noteListedFirst).out, reference.out));
    }
}

TEST_CASE("Engine candidates: a full note buffer splits the call (nothing lost) or drops and counts", "[engine]")
{
    Setup s;
    s.patch = initPatch;
    s.length = 8192;
    s.hostBlock = 4096;
    std::vector<EngineEvent> events;
    for (std::size_t i = 0; i < 1500; ++i)
    {
        const int key = 36 + static_cast<int>(i % 48);
        events.push_back(noteOn(i * 2, key));
        events.push_back(noteOff((i * 2) + 1, key));
    }
    events.push_back(noteOn(3000, 40)); // several at one sample, past a small room
    events.push_back(noteOn(3000, 41));
    events.push_back(noteOn(3000, 42));
    events = sorted(std::move(events));
    Settings roomy;
    roomy.noteCapacity = 8192;
    const auto reference = renderCandidate(roomy, s, events);
    Settings small;
    small.noteCapacity = 2;
    const auto split = renderCandidate(small, s, events);
    CHECK(sameBits(split.out, reference.out));
    CHECK(split.dropped == 0);
    CHECK(split.allocations == 0);
    small.room = NoteRoom::dropWhenFull;
    const auto dropped = renderCandidate(small, s, events);
    CHECK(dropped.dropped > 0);
    CHECK_FALSE(sameBits(dropped.out, reference.out));
}

TEST_CASE("Engine candidates: reset() gives a fresh engine's output; the knobs are kept", "[engine]")
{
    Setup s;
    s.patch = pad;
    s.length = 24000;
    s.hostBlock = 512;
    // Notes only: after reset() the knobs are where they were, so with no
    // parameter events a second run is the first, to the bit.
    std::vector<EngineEvent> events;
    for (const auto& e : assemblyScript())
    {
        if (e.kind == EventKind::note)
        {
            events.push_back(e);
        }
    }
    auto engine = std::make_unique<EngineCandidate>(table());
    engine->voices().forEachVoice([&](EngineCandidate::Voice& v) { apply(v, s.patch); });
    for (std::uint8_t k = 0; k < 2; ++k)
    {
        engine->setImmediately(Param::cutoff, s.patch.cutoff, k);
        engine->setImmediately(Param::resonance, s.patch.resonance, k);
    }
    engine->prepare({.sampleRate = s.sampleRate, .maxBlockSize = s.maxBlock, .numChannels = 2});
    const auto blocks = intoBlocks(std::span<const EngineEvent>{events}, s.length, s.hostBlock);
    const auto once = [&]
    {
        Buffer out{2, s.length};
        for (std::size_t b = 0; b < blocks.size(); ++b)
        {
            const auto start = b * s.hostBlock;
            engine->process(out.block().subBlock(start, std::min(s.hostBlock, s.length - start)), blocks[b]);
        }
        return out;
    };
    const auto first = once();
    CHECK(engine->time() == s.length);
    (*engine).reset();
    CHECK(engine->time() == 0);
    const auto second = once();
    CHECK(energy(first) > 1.0);
    CHECK(sameBits(second, first));
    CHECK(sameBits(first, renderCandidate(defaults, s, events).out));
}
