// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The engine's frame as built (M1.8 task 1, stage 2; docs/dsp/engine-events.md,
// As built): dsp::engine::Synth is bit for bit the prototype's decided setting
// (engine_candidates.hpp, Settings{}) at host blocks 1/37/4096 and three
// rates, renders as the solo assembly, and tells the undecided candidates
// apart.

#include "engine_support.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/engine/synth.hpp>

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/stack.hpp>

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
namespace lib = anoesis::dsp::engine;

namespace
{

// The prototype's parameters are the library's first ones (task 2's follow).
static_assert(static_cast<int>(lib::Param::mainVolume) == static_cast<int>(Param::mainVolume));
static_assert(static_cast<int>(Param::count) == static_cast<int>(Param::mainVolume) + 1);

const Settings defaults;

Settings with(Split split, SameSample order = SameSample::parametersFirst)
{
    Settings s;
    s.split = split;
    s.order = order;
    return s;
}

lib::EngineEvent toLibrary(const EngineEvent& e)
{
    return {
        .offset = e.offset,
        .kind = e.kind == EventKind::note ? lib::EventKind::note : lib::EventKind::parameter,
        .note = e.note,
        .param = static_cast<lib::Param>(e.param),
        .index = e.index,
        .value = e.value,
    };
}

std::unique_ptr<lib::Synth> makeSynth(const Setup& s)
{
    auto engine = std::make_unique<lib::Synth>(table());
    engine->voices().forEachVoice([&](lib::Synth::Voice& v) { apply(v, s.patch); });
    engine->voices().setPolyphony(s.polyphony);
    for (std::uint8_t k = 0; k < 2; ++k)
    {
        engine->setImmediately(lib::Param::cutoff, s.patch.cutoff, k);
        engine->setImmediately(lib::Param::resonance, s.patch.resonance, k);
    }
    engine->prepare({.sampleRate = s.sampleRate, .maxBlockSize = s.maxBlock, .numChannels = 2});
    return engine;
}

/// Renders `events` through `engine`, split into host blocks.
Render renderThrough(lib::Synth& engine, const Setup& s, std::span<const EngineEvent> events)
{
    std::vector<lib::EngineEvent> converted;
    converted.reserve(events.size());
    for (const auto& e : events)
    {
        converted.push_back(toLibrary(e));
    }
    const auto blocks = intoBlocks(std::span<const lib::EngineEvent>{converted}, s.length, s.hostBlock);
    Render r;
    r.out = Buffer{2, s.length};
    const auto out = r.out.block();
    const AllocationCounter counter;
    for (std::size_t b = 0; b < blocks.size(); ++b)
    {
        const auto start = b * s.hostBlock;
        engine.process(out.subBlock(start, std::min(s.hostBlock, s.length - start)), blocks[b]);
    }
    r.allocations = counter.count();
    r.guard = engine.guardCount();
    return r;
}

Render renderSynth(const Setup& s, std::span<const EngineEvent> events)
{
    const auto engine = makeSynth(s);
    return renderThrough(*engine, s, events);
}

/// Every parameter the frame takes, each at its own sample among notes, a
/// few at a note's sample (listed after it), and Main Volume moving.
std::vector<EngineEvent> everyParameterScript()
{
    const std::array<EngineEvent, 34> changes{
        param(0, Param::cutoff, 7.5f, 1),
        param(0, Param::resonance, 4.0f, 0),
        param(0, Param::controlCutoff, 3.0f),
        param(0, Param::controlResonance, 2.0f),
        param(0, Param::mix, 12.0f, 1),
        param(0, Param::keytrack, 6.0f),
        param(0, Param::solo, 1.0f),
        param(0, Param::partSelect, 0.0f, 1),
        param(0, Param::slotVolume, 0.6f, 2),
        param(0, Param::slotPan, 0.4f, 1),
        param(0, Param::slotDetune, 0.5f, 0),
        param(0, Param::slotVoices, 3.0f, 1),
        param(0, Param::slotWaveform, 3.0f, 0),
        param(0, Param::slotOctave, 1.0f, 2),
        param(0, Param::slotNote, 5.0f, 1),
        param(0, Param::slotFine, 0.2f, 0),
        param(0, Param::slotPhase, 90.0f, 0),
        param(0, Param::slotRetrigger, 0.0f, 0),
        param(0, Param::slotInvert, 1.0f, 2),
        param(0, Param::slotStereo, 0.8f, 0),
        param(0, Param::ampAttack, 0.01f, 1),
        param(0, Param::ampDecay, 0.2f, 0),
        param(0, Param::ampSustain, 0.5f, 0),
        param(0, Param::ampRelease, 0.1f, 1),
        param(0, Param::filterInput, 2.0f, 1),
        param(0, Param::filterBypass, 1.0f, 1),
        param(0, Param::filterResponse, 3.0f, 0),
        param(0, Param::filterDrive, 2.5f, 0),
        param(0, Param::warmDrive, 1.0f),
        param(0, Param::masterTune, 445.0f),
        param(0, Param::portamento, 0.05f),
        param(0, Param::portamentoMode, 1.0f),
        param(0, Param::bendRange, 12.0f),
        param(0, Param::mainVolume, 0.5f),
    };
    std::vector<EngineEvent> e{noteOn(0, 48), noteOn(0, 55)};
    std::size_t at = 211;
    int key = 50;
    for (auto c : changes)
    {
        c.offset = at;
        if (key % 3 == 0)
        {
            e.push_back(noteOn(at, key)); // listed before the parameter at its sample
        }
        e.push_back(c);
        e.push_back(noteOff(at + 900, key - 1));
        e.push_back(voiceEvent(at + 50, dsp::VoiceEventKind::pitchBend, (key * 97) % 16384));
        at += 293;
        ++key;
    }
    e.push_back(noteOff(at, 48));
    e.push_back(noteOff(at, 55));
    return sorted(std::move(e));
}

} // namespace

TEST_CASE("Synth: bit for bit the prototype's decision at host blocks 1, 37 and 4096 and three rates",
          "[engine][synth]")
{
    for (const float rate : {44100.0f, 48000.0f, 96000.0f})
    {
        for (const auto* patch : {&initPatch, &twoParts, &pad})
        {
            Setup s;
            s.patch = *patch;
            s.sampleRate = rate;
            s.length = 30000;
            s.hostBlock = 4096;
            // Every parameter moving among notes, then a long silence, then a
            // last note.
            const auto events = busyScript(5, s.length, 12000);
            const auto reference = renderCandidate(defaults, s, events);
            CHECK(energy(reference.out) > 1.0);
            for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
            {
                s.hostBlock = block;
                const auto r = renderSynth(s, events);
                CHECK(sameBits(r.out, reference.out));
                CHECK(r.allocations == 0);
                CHECK(r.guard == 0);
            }
        }
    }
}

TEST_CASE("Synth: every parameter takes effect as the prototype's", "[engine][synth]")
{
    Setup s;
    s.patch = twoParts;
    const auto events = everyParameterScript();
    s.length = events.back().offset + 4800;
    s.hostBlock = 4096;
    const auto reference = renderCandidate(defaults, s, events);
    CHECK(energy(reference.out) > 1.0);
    for (const std::size_t block : {std::size_t{37}, std::size_t{4096}})
    {
        s.hostBlock = block;
        CHECK(sameBits(renderSynth(s, events).out, reference.out));
    }
}

TEST_CASE("Synth: renders as the solo assembly, to the bit", "[engine][synth]")
{
    const auto script = assemblyScript();
    for (const auto* patch : {&initPatch, &twoParts, &pad})
    {
        for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
        {
            Setup s;
            s.patch = *patch;
            s.hostBlock = block;
            const auto reference = renderAssembly(s, script);
            CHECK(energy(reference.out) > 1.0);
            CHECK(sameBits(renderSynth(s, script).out, reference.out));
        }
    }
}

TEST_CASE("Synth: at one sample the parameters come before the notes, whatever the list's order", "[engine][synth]")
{
    Setup s;
    s.patch = pad;
    s.length = 12000;
    // Filter A's response and drive (the knobs a note-on's order shows, report
    // table 4) and the attack, at the note's sample, listed before and after
    // it; the reference sets them a sample before, with nothing sounding.
    const std::vector<EngineEvent> together{
        param(1000, Param::ampAttack, 0.2f, 0),
        param(1000, Param::filterResponse, 5.0f, 0),
        param(1000, Param::filterDrive, 4.0f, 0),
        noteOn(1000, 60),
        noteOff(9000, 60),
    };
    auto before = together;
    for (std::size_t i = 0; i < 3; ++i)
    {
        before[i].offset = 999;
    }
    auto noteListedFirst = together;
    std::rotate(noteListedFirst.begin(), noteListedFirst.begin() + 3, noteListedFirst.begin() + 4);
    s.hostBlock = 4096;
    const auto reference = renderSynth(s, before);
    CHECK(energy(reference.out) > 1.0);
    for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
    {
        s.hostBlock = block;
        CHECK(sameBits(renderSynth(s, together).out, reference.out));
        CHECK(sameBits(renderSynth(s, noteListedFirst).out, reference.out));
    }
    // The undecided orders differ.
    s.hostBlock = 37;
    CHECK_FALSE(
        sameBits(renderCandidate(with(Split::perStage, SameSample::notesFirst), s, together).out, reference.out));
    CHECK_FALSE(
        sameBits(renderCandidate(with(Split::perStage, SameSample::listOrder), s, noteListedFirst).out, reference.out));
}

TEST_CASE("Synth: a full note buffer ends the allocator's call there; no note is lost", "[engine][synth]")
{
    Setup s;
    s.length = 8192;
    s.hostBlock = 4096;
    // 3003 note events in one block: an on and an off every 2 samples, and
    // three at one sample.
    std::vector<EngineEvent> events;
    for (std::size_t i = 0; i < 1500; ++i)
    {
        const int key = 36 + static_cast<int>(i % 48);
        events.push_back(noteOn(i * 2, key));
        events.push_back(noteOff((i * 2) + 1, key));
    }
    for (int key = 40; key < 43; ++key)
    {
        events.push_back(noteOn(3000, key));
    }
    events = sorted(std::move(events));
    Settings roomy;
    roomy.noteCapacity = 8192;
    const auto reference = renderCandidate(roomy, s, events);
    CHECK(energy(reference.out) > 1.0);
    const auto r = renderSynth(s, events);
    CHECK(sameBits(r.out, reference.out));
    CHECK(r.allocations == 0);
    // Dropping what doesn't fit (the undecided rule) loses notes.
    Settings dropping;
    dropping.room = NoteRoom::dropWhenFull;
    CHECK_FALSE(sameBits(renderCandidate(dropping, s, events).out, reference.out));
}

TEST_CASE("Synth: a block longer than prepared is processed in chunks", "[engine][synth]")
{
    Setup s;
    s.patch = pad;
    s.length = 30000;
    s.hostBlock = 4096;
    const auto events = busyScript(11, s.length, 6000);
    const auto reference = renderSynth(s, events);
    CHECK(energy(reference.out) > 1.0);
    s.maxBlock = 1000; // every host block is longer than prepare() said
    const auto chunked = renderSynth(s, events);
    CHECK(sameBits(chunked.out, reference.out));
    CHECK(chunked.allocations == 0);
}

TEST_CASE("Synth: an empty block applies its events", "[engine][synth]")
{
    Setup s;
    s.patch = pad;
    s.length = 4800;
    s.hostBlock = 4800;
    const std::vector<EngineEvent> atZero{
        param(0, Param::mainVolume, 0.3f),
        param(0, Param::cutoff, 8.0f, 0),
        noteOn(0, 60),
    };
    const auto engine = makeSynth(s);
    std::vector<lib::EngineEvent> converted;
    converted.reserve(atZero.size());
    for (const auto& e : atZero)
    {
        converted.push_back(toLibrary(e));
    }
    Buffer none{2, 1};
    engine->process(none.block().subBlock(0, 0), converted);
    CHECK(engine->time() == 0);
    const auto r = renderThrough(*engine, s, {});
    CHECK(energy(r.out) > 1.0);
    CHECK(sameBits(r.out, renderSynth(s, atZero).out));
}

TEST_CASE("Synth: made and played on a host's thread, whose stack may be 512 KB", "[engine][synth][stack]")
{
    // A host creates and plays the plugin on threads of its own, with the
    // stack it chose. MSVC's debug build once needed over 1 MB to construct
    // the voices (M1.12 task 3, the eighth version run).
    Setup s;
    s.patch = pad;
    s.length = 4800;
    s.hostBlock = 512;
    const std::vector<EngineEvent> chord{noteOn(0, 48), noteOn(0, 55), noteOn(0, 60), noteOn(0, 64)};
    double played = 0.0;
    const bool ran = runWithStack(hostThreadStack,
                                  [&]
                                  {
                                      const auto engine = makeSynth(s);
                                      played = energy(renderThrough(*engine, s, chord).out);
                                  });
    REQUIRE(ran);
    CHECK(played > 1.0);
}

TEST_CASE("Synth: reset() gives a fresh engine's output and keeps the knobs", "[engine][synth]")
{
    Setup s;
    s.patch = pad;
    s.length = 24000;
    s.hostBlock = 512;
    std::vector<EngineEvent> notes;
    for (const auto& e : assemblyScript())
    {
        if (e.kind == EventKind::note)
        {
            notes.push_back(e);
        }
    }
    // Knobs moved by events, then reset(): the next run hears them at once,
    // as a fresh engine with them set immediately does.
    const std::vector<EngineEvent> knobs{
        param(0, Param::cutoff, 8.0f, 0),
        param(0, Param::mix, 4.0f, 0),
        param(0, Param::mainVolume, 0.4f),
        param(0, Param::slotVolume, 0.5f, 0),
    };
    const auto engine = makeSynth(s);
    static_cast<void>(renderThrough(*engine, s, knobs));
    static_cast<void>(renderThrough(*engine, s, notes));
    CHECK(engine->time() == 2 * std::uint64_t{s.length}); // two runs
    (*engine).reset();
    CHECK(engine->time() == 0);
    CHECK(engine->guardCount() == 0);
    const auto afterReset = renderThrough(*engine, s, notes);
    CHECK(energy(afterReset.out) > 1.0);

    const auto fresh = makeSynth(s);
    for (const auto& k : knobs)
    {
        fresh->setImmediately(static_cast<lib::Param>(k.param), k.value, k.index);
    }
    CHECK(sameBits(afterReset.out, renderThrough(*fresh, s, notes).out));
}

TEST_CASE("Synth: the undecided candidates are told apart", "[engine][synth]")
{
    Setup s;
    s.patch = pad;
    s.length = 30000;
    s.hostBlock = 37;
    const auto events = busyScript(3, s.length, 4800);
    const auto r = renderSynth(s, events);
    CHECK(energy(r.out) > 1.0);
    CHECK(sameBits(r.out, renderCandidate(defaults, s, events).out));
    // A split at every event gives the same output by design (report table 1):
    // only its cost differs.
    CHECK(sameBits(r.out, renderCandidate(with(Split::everyEvent), s, events).out));
    CHECK_FALSE(sameBits(r.out, renderCandidate(with(Split::grid32), s, events).out));
    CHECK_FALSE(sameBits(r.out, renderCandidate(with(Split::blockStart), s, events).out));
}
