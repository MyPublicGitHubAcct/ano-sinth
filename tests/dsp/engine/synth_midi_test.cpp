// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// MIDI in as built (M1.8 task 2, stage 2; docs/dsp/engine-midi.md, "As
// built"): dsp::engine::Synth's MIDI, tempo and arpeggiator path. Bit for bit
// the stage-1 prototype (midi_candidates.hpp) in its decided settings at host
// blocks 1/37/4096 and 44.1/48/96 kHz, the audio and Step Velocity's ramp,
// with no allocation; then each decided rule on its own case.

#include "midi_support.hpp"

#include <anoesis/dsp/engine/synth.hpp>
#include <anoesis/dsp/sequencing/arp_router.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <span>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::midi;
using Catch::Matchers::WithinULP;

namespace
{

const Settings defaults;

constexpr std::array<std::size_t, 3> hostBlocks{1, 37, 4096};

/// The prototype's router seed for the library's: one past the last voice.
const std::uint64_t routerSeed = dsp::voiceSeed(1, lib::Synth::Allocator::maxVoices);

Setup setupFor(std::size_t length, const Patch& patch = engine::initPatch)
{
    Setup s;
    s.patch = patch;
    s.length = length;
    return s;
}

lib::Param paramOf(Ctl c)
{
    switch (c)
    {
    case Ctl::polyphony:
        return lib::Param::polyphony;
    case Ctl::monoLegato:
        return lib::Param::monoLegato;
    case Ctl::arpSwitch:
        return lib::Param::arpSwitch;
    case Ctl::arpMode:
        return lib::Param::arpMode;
    case Ctl::arpOctave:
        return lib::Param::arpOctave;
    case Ctl::arpWrap:
        return lib::Param::arpWrap;
    case Ctl::arpGate:
        return lib::Param::arpGate;
    case Ctl::arpSwing:
        return lib::Param::arpSwing;
    case Ctl::arpTime:
        return lib::Param::arpTime;
    case Ctl::arpTimeMilliseconds:
        return lib::Param::arpTimeMilliseconds;
    case Ctl::arpSync:
        return lib::Param::arpSync;
    case Ctl::arpVelocity:
        return lib::Param::arpVelocity;
    case Ctl::stepVelocity:
        return lib::Param::stepVelocity;
    case Ctl::stepTranspose:
        return lib::Param::stepTranspose;
    case Ctl::stepHold:
    case Ctl::count:
        break;
    }
    return lib::Param::stepHold;
}

lib::MidiKind midiKindOf(MidiKind k)
{
    switch (k)
    {
    case MidiKind::noteOn:
        return lib::MidiKind::noteOn;
    case MidiKind::noteOff:
        return lib::MidiKind::noteOff;
    case MidiKind::controller:
        return lib::MidiKind::controller;
    case MidiKind::pitchBend:
        return lib::MidiKind::pitchBend;
    case MidiKind::channelPressure:
        return lib::MidiKind::channelPressure;
    case MidiKind::polyPressure:
        return lib::MidiKind::polyPressure;
    case MidiKind::programChange:
        break;
    }
    return lib::MidiKind::programChange;
}

/// The prototype's input as the library's event.
lib::EngineEvent toLibrary(const In& in)
{
    switch (in.kind)
    {
    case InKind::midi:
        return {
            .offset = in.offset,
            .kind = lib::EventKind::midi,
            .midi =
                {
                    .kind = midiKindOf(in.midi.kind),
                    .channel = in.midi.channel,
                    .number = in.midi.number,
                    .value = in.midi.value,
                },
        };
    case InKind::param:
        return {
            .offset = in.offset,
            .kind = lib::EventKind::parameter,
            .param = in.param,
            .index = in.index,
            .value = in.value,
        };
    case InKind::control:
        return {
            .offset = in.offset,
            .kind = lib::EventKind::parameter,
            .param = paramOf(in.ctl),
            .index = in.index,
            .value = in.value,
        };
    case InKind::tempo:
        break;
    }
    return {.offset = in.offset, .kind = lib::EventKind::tempo, .bpm = in.bpm};
}

std::vector<lib::EngineEvent> toLibrary(std::span<const In> script)
{
    std::vector<lib::EngineEvent> events;
    events.reserve(script.size());
    for (const auto& in : script)
    {
        events.push_back(toLibrary(in));
    }
    return events;
}

struct LibraryRender
{
    Buffer out{2, 1};
    std::size_t allocations = 0;
    std::size_t dropped = 0;
    std::size_t guard = 0;
    std::vector<Level> rampAtEnds; ///< Step Velocity's ramp at each block's end
};

void setUp(lib::Synth& e, const Setup& s, const Arp& arp)
{
    e.voices().forEachVoice([&](lib::Synth::Voice& v) { engine::apply(v, s.patch); });
    e.voices().setPolyphony(s.polyphony);
    for (std::uint8_t k = 0; k < 2; ++k)
    {
        e.setImmediately(lib::Param::cutoff, s.patch.cutoff, k);
        e.setImmediately(lib::Param::resonance, s.patch.resonance, k);
    }
    e.configureArp(arp.pattern, arp.steps, arp.clock);
}

/// The library, as renderMidi() sets the prototype up (the tempo at sample 0
/// first), then `configure`.
template <typename F>
LibraryRender renderLibrary(const Setup& s, const Arp& arp, std::span<const In> script, const F& configure)
{
    auto e = std::make_unique<lib::Synth>(engine::table(), 1);
    setUp(*e, s, arp);
    configure(*e);
    e->prepare({.sampleRate = s.sampleRate, .maxBlockSize = s.maxBlock, .numChannels = 2});
    std::vector<In> withTempo(script.begin(), script.end());
    withTempo.insert(withTempo.begin(), tempo(0, arp.bpm));
    const auto events = toLibrary(withTempo);
    const auto blocks = engine::intoBlocks(std::span<const lib::EngineEvent>{events}, s.length, s.hostBlock);
    LibraryRender r;
    r.out = Buffer{2, s.length};
    r.rampAtEnds.reserve(blocks.size());
    const auto out = r.out.block();
    {
        const AllocationCounter counter;
        for (std::size_t b = 0; b < blocks.size(); ++b)
        {
            const auto start = b * s.hostBlock;
            e->process(out.subBlock(start, std::min(s.hostBlock, s.length - start)), blocks[b]);
            if (r.rampAtEnds.size() < r.rampAtEnds.capacity())
            {
                const auto now = e->time();
                r.rampAtEnds.push_back({.at = now, .value = e->stepVelocity().valueAt(now)});
            }
        }
        r.allocations = counter.count();
    }
    r.dropped = e->dropped();
    r.guard = e->guardCount();
    return r;
}

LibraryRender renderLibrary(const Setup& s, const Arp& arp, std::span<const In> script)
{
    return renderLibrary(s, arp, script, [](lib::Synth&) {});
}

MidiRender renderPrototype(const Settings& settings, const Setup& s, const Arp& arp, std::span<const In> script)
{
    return renderMidi(settings, s, arp, script, [](MidiEngine&) {}, 1, routerSeed);
}

Arp arpOn()
{
    Arp a;
    a.steps.enabled = true;
    return a;
}

/// A host block: its length (0 for an empty one) and its inputs at offsets
/// within it.
struct Block
{
    std::size_t length = 0;
    std::vector<In> in;
};

/// The library over explicit host blocks.
Buffer renderBlocks(const Setup& s, const Arp& arp, const std::vector<Block>& blocks)
{
    auto e = std::make_unique<lib::Synth>(engine::table(), 1);
    setUp(*e, s, arp);
    e->prepare({.sampleRate = s.sampleRate, .maxBlockSize = s.maxBlock, .numChannels = 2});
    std::size_t total = 0;
    for (const auto& b : blocks)
    {
        total += b.length;
    }
    Buffer out{2, total};
    std::size_t start = 0;
    for (const auto& b : blocks)
    {
        const auto events = toLibrary(b.in);
        e->process(out.block().subBlock(start, b.length), events);
        start += b.length;
    }
    return out;
}

} // namespace

TEST_CASE("Synth MIDI: bit for bit the prototype at host blocks 1/37/4096 and three rates", "[engine][synth][midi]")
{
    // The busy script (keys, velocity-0 releases, the pedal, the bend,
    // Polyphony, Mono Legato, the switch and the arpeggiator's settings, the
    // tempo, CC 121 and 123, task 1's knobs, a long silence) and its full
    // variant (two channels, CC 120, Wrap, Step Transpose and Hold, Sync off
    // and Time in ms).
    for (const float rate : {44100.0f, 48000.0f, 96000.0f})
    {
        for (const auto* patch : {&engine::initPatch, &engine::pad})
        {
            for (const bool full : {false, true})
            {
                auto s = setupFor(24000, *patch);
                s.sampleRate = rate;
                const auto script = busyScript(5, s.length, 6000, full);
                for (const auto block : hostBlocks)
                {
                    s.hostBlock = block;
                    const auto reference = renderPrototype(defaults, s, arpOff(), script);
                    REQUIRE(reference.dropped == 0);
                    CHECK(engine::energy(reference.out) > 1.0);
                    const auto r = renderLibrary(s, arpOff(), script);
                    CAPTURE(rate, patch == &engine::pad, full, block);
                    CHECK(engine::sameBits(r.out, reference.out));
                    CHECK(sameLevels(r.rampAtEnds, reference.rampAtEnds));
                    CHECK(r.allocations == 0);
                    CHECK(r.dropped == 0);
                    CHECK(r.guard == 0);
                }
            }
        }
    }
}

TEST_CASE("Synth MIDI: with the arpeggiator off, the keys reach the voices as notes, to the bit",
          "[engine][synth][midi]")
{
    // Keys, a velocity-0 release, the pedal and the bend; the reference is
    // the library given the same as task 1's VoiceEvents.
    const std::vector<In> script{
        key(0, 48, 90),    key(0, 55, 64),    bend(700, 12000),  key(1201, 60, 110), cc(2000, 64, 127),
        release(2500, 48), key(3001, 64, 0),  key(3500, 67, 20), bend(4100, 8192),   cc(6000, 64, 0),
        release(9000, 55), release(9100, 60), release(9400, 67), key(15000, 50),     release(18000, 50),
    };
    const std::vector<lib::EngineEvent> notes{
        noteEvent(0, dsp::VoiceEventKind::noteOn, 48, 90),      noteEvent(0, dsp::VoiceEventKind::noteOn, 55, 64),
        noteEvent(700, dsp::VoiceEventKind::pitchBend, 12000),  noteEvent(1201, dsp::VoiceEventKind::noteOn, 60, 110),
        noteEvent(2000, dsp::VoiceEventKind::pedal, 127),       noteEvent(2500, dsp::VoiceEventKind::noteOff, 48),
        noteEvent(3500, dsp::VoiceEventKind::noteOn, 67, 20),   noteEvent(4100, dsp::VoiceEventKind::pitchBend, 8192),
        noteEvent(6000, dsp::VoiceEventKind::pedal, 0),         noteEvent(9000, dsp::VoiceEventKind::noteOff, 55),
        noteEvent(9100, dsp::VoiceEventKind::noteOff, 60),      noteEvent(9400, dsp::VoiceEventKind::noteOff, 67),
        noteEvent(15000, dsp::VoiceEventKind::noteOn, 50, 100), noteEvent(18000, dsp::VoiceEventKind::noteOff, 50),
    };
    for (const auto* patch : {&engine::initPatch, &engine::pad})
    {
        auto s = setupFor(24000, *patch);
        s.hostBlock = 4096;
        const auto reference = renderSynthNotes(s, notes);
        CHECK(engine::energy(reference) > 1.0);
        for (const auto block : hostBlocks)
        {
            s.hostBlock = block;
            CHECK(engine::sameBits(renderLibrary(s, arpOff(), script).out, reference));
        }
    }
}

TEST_CASE("Synth MIDI: a note is its channel and key; its channel's pedal and bend act on it", "[engine][synth][midi]")
{
    const std::vector<In> script{
        key(0, 60, 100, 0),    key(0, 60, 90, 1), release(9600, 60, 1), cc(12000, 64, 127, 0),
        release(14000, 60, 0), bend(15000, 4000), cc(19200, 64, 0, 0),
    };
    const auto note = [](std::size_t at, dsp::VoiceEventKind kind, int value, int velocity, int channel)
    {
        auto e = noteEvent(at, kind, value, velocity);
        e.note.channel = channel;
        return e;
    };
    const std::vector<lib::EngineEvent> notes{
        note(0, dsp::VoiceEventKind::noteOn, 60, 100, 0),
        note(0, dsp::VoiceEventKind::noteOn, 60, 90, 1),
        note(9600, dsp::VoiceEventKind::noteOff, 60, 127, 1),
        note(12000, dsp::VoiceEventKind::pedal, 127, 127, 0),
        note(14000, dsp::VoiceEventKind::noteOff, 60, 127, 0),
        note(15000, dsp::VoiceEventKind::pitchBend, 4000, 127, 0),
        note(19200, dsp::VoiceEventKind::pedal, 0, 127, 0),
    };
    auto s = setupFor(24000, engine::pad);
    const auto reference = renderSynthNotes(s, notes);
    const auto r = renderLibrary(s, arpOff(), script);
    CHECK(engine::sameBits(r.out, reference));
    // Channel 0's note sounds past channel 1's note-off, to the pedal's lift.
    CHECK(energyOver(r.out, 9700, 19000) > 1.0);
}

TEST_CASE("Synth MIDI: at one sample the knobs, then the direct events, then the router's, whatever the list's order",
          "[engine][synth][midi]")
{
    auto s = setupFor(18000, engine::pad);
    SECTION("Polyphony before the keys it shares a sample with")
    {
        const std::vector<In> keysFirst{
            key(1000, 48), key(1000, 52), control(1000, Ctl::polyphony, 1.0f), release(9000, 48), release(9000, 52),
        };
        const std::vector<In> polyphonyFirst{
            control(1000, Ctl::polyphony, 1.0f), key(1000, 48), key(1000, 52), release(9000, 48), release(9000, 52),
        };
        const auto a = renderLibrary(s, arpOff(), keysFirst);
        CHECK(engine::sameBits(a.out, renderLibrary(s, arpOff(), polyphonyFirst).out));
        CHECK(engine::sameBits(a.out, renderPrototype(defaults, s, arpOff(), keysFirst).out));
        // One voice: not the two notes at 16 voices.
        const std::vector<In> sixteen{key(1000, 48), key(1000, 52), release(9000, 48), release(9000, 52)};
        CHECK_FALSE(engine::sameBits(a.out, renderLibrary(s, arpOff(), sixteen).out));
    }
    SECTION("The switch before the keys; two switches in the list's order")
    {
        const std::vector<In> keyFirst{key(1000, 60), control(1000, Ctl::arpSwitch, 1.0f), release(9000, 60)};
        const std::vector<In> switchFirst{control(1000, Ctl::arpSwitch, 1.0f), key(1000, 60), release(9000, 60)};
        const auto a = renderLibrary(s, arpOff(), keyFirst);
        CHECK(engine::sameBits(a.out, renderLibrary(s, arpOff(), switchFirst).out));
        auto listed = defaults;
        listed.switchAt = SwitchAt::listed;
        CHECK_FALSE(engine::sameBits(a.out, renderPrototype(listed, s, arpOff(), keyFirst).out));

        const std::vector<In> onThenOff{
            key(1000, 60),
            control(1000, Ctl::arpSwitch, 1.0f),
            control(1000, Ctl::arpSwitch, 0.0f),
            release(9000, 60),
        };
        const std::vector<In> offThenOn{
            key(1000, 60),
            control(1000, Ctl::arpSwitch, 0.0f),
            control(1000, Ctl::arpSwitch, 1.0f),
            release(9000, 60),
        };
        const std::vector<In> dry{key(1000, 60), release(9000, 60)};
        CHECK(engine::sameBits(renderLibrary(s, arpOff(), onThenOff).out, renderLibrary(s, arpOff(), dry).out));
        CHECK(engine::sameBits(renderLibrary(s, arpOff(), offThenOn).out, a.out));
    }
    SECTION("The bend before the keys")
    {
        const std::vector<In> keyFirst{key(1000, 60), bend(1000, 2000), release(9000, 60)};
        const std::vector<In> bendFirst{bend(1000, 2000), key(1000, 60), release(9000, 60)};
        const auto a = renderLibrary(s, arpOff(), keyFirst);
        CHECK(engine::sameBits(a.out, renderLibrary(s, arpOff(), bendFirst).out));
        const std::vector<In> bentLater{key(1000, 60), bend(1001, 2000), release(9000, 60)};
        CHECK_FALSE(engine::sameBits(a.out, renderLibrary(s, arpOff(), bentLater).out));
    }
}

TEST_CASE("Synth MIDI: velocity 0 is a note-off, CC 120 is CC 123, CC 121 centres the bend and lifts the pedal",
          "[engine][synth][midi]")
{
    auto s = setupFor(24000, engine::pad);
    const auto render = [&](const std::vector<In>& script)
    {
        return renderLibrary(s, arpOn(), script).out;
    };
    const std::vector<In> held{key(0, 48), key(0, 55), cc(100, 64, 127), release(2000, 55)};
    const auto with = [&](std::vector<In> tail)
    {
        auto all = held;
        all.insert(all.end(), tail.begin(), tail.end());
        return sorted(std::move(all));
    };
    CHECK(engine::sameBits(render(with({release(9000, 48)})), render(with({key(9000, 48, 0)}))));
    const auto allNotesOff = render(with({cc(9000, 123, 0), key(15000, 52)}));
    CHECK(engine::sameBits(allNotesOff, render(with({cc(9000, 120, 0), key(15000, 52)}))));
    CHECK_FALSE(engine::sameBits(allNotesOff, render(with({key(15000, 52)}))));
    CHECK(engine::sameBits(render(with({bend(3000, 15000), cc(9000, 121, 0)})),
                           render(with({bend(3000, 15000), bend(9000, 8192), cc(9000, 64, 0)}))));
}

TEST_CASE("Synth MIDI: an empty block's MIDI, switch, settings and tempo take effect at the next block's first sample",
          "[engine][synth][midi]")
{
    auto s = setupFor(1, engine::pad);
    const std::vector<In> held{
        control(0, Ctl::arpSwitch, 1.0f),
        key(0, 60, 80, 1),
        control(0, Ctl::arpMode, 3.0f),
        tempo(0, 157.0),
        control(0, Ctl::stepTranspose, 7.0f, 1),
        key(0, 64),
        bend(0, 9000),
    };
    const std::vector<In> later{release(5000, 60, 1), release(5000, 64)};
    const std::vector<Block> withEmpty{
        {.length = 4800},
        {.length = 0, .in = held},
        {.length = 14400, .in = later},
    };
    auto both = held;
    both.insert(both.end(), later.begin(), later.end());
    const std::vector<Block> withoutEmpty{
        {.length = 4800},
        {.length = 14400, .in = sorted(both)},
    };
    const auto empty = renderBlocks(s, arpOff(), withEmpty);
    const auto atStart = renderBlocks(s, arpOff(), withoutEmpty);
    CHECK(engine::sameBits(empty, atStart));
    CHECK(energyOver(empty, 4800, 19200) > 1.0);
    // The tempo too: at another tempo the steps fall elsewhere.
    auto other = held;
    other[3] = tempo(0, 120.0);
    const std::vector<Block> otherBlocks{
        {.length = 4800},
        {.length = 0, .in = other},
        {.length = 14400, .in = later},
    };
    const auto otherTempo = renderBlocks(s, arpOff(), otherBlocks);
    CHECK_FALSE(engine::sameBits(empty, otherTempo));
}

TEST_CASE("Synth MIDI: configureArp() and setImmediately() set the arpeggiator and the allocator outside process()",
          "[engine][synth][midi]")
{
    auto s = setupFor(24000, engine::pad);
    const std::vector<In> script{
        key(0, 48), key(0, 55), key(4000, 60, 70), release(12000, 48), release(12000, 55), release(12000, 60),
    };
    const auto on = renderLibrary(s, arpOn(), script);
    CHECK(engine::sameBits(on.out, renderPrototype(defaults, s, arpOn(), script).out));
    // The switch at reset, set with setImmediately().
    const auto switched =
        renderLibrary(s, arpOff(), script, [](lib::Synth& e) { e.setImmediately(lib::Param::arpSwitch, 1.0f); });
    CHECK(engine::sameBits(on.out, switched.out));
    // Every channel's arpeggiator takes it: the same keys on channel 3.
    std::vector<In> onChannel3;
    onChannel3.reserve(script.size());
    for (auto e : script)
    {
        e.midi.channel = 3;
        onChannel3.push_back(e);
    }
    const auto on3 = renderLibrary(s, arpOn(), onChannel3);
    const auto switched3 =
        renderLibrary(s, arpOff(), onChannel3, [](lib::Synth& e) { e.setImmediately(lib::Param::arpSwitch, 1.0f); });
    CHECK(engine::sameBits(on3.out, switched3.out));
    CHECK_FALSE(engine::sameBits(on3.out, renderLibrary(s, arpOff(), onChannel3).out));
    // A setting, as an event at 0 does.
    std::vector<In> modeAtZero = script;
    modeAtZero.insert(modeAtZero.begin(), control(0, Ctl::arpMode, 4.0f));
    const auto mode =
        renderLibrary(s, arpOn(), script, [](lib::Synth& e) { e.setImmediately(lib::Param::arpMode, 4.0f); });
    CHECK(engine::sameBits(mode.out, renderLibrary(s, arpOn(), modeAtZero).out));
    CHECK_FALSE(engine::sameBits(mode.out, on.out));
    // A random mode: the arpeggiator seeded one past the last voice.
    std::vector<In> random = script;
    random.insert(random.begin(), control(0, Ctl::arpMode, static_cast<float>(seq::ArpMode::random)));
    const auto randomLibrary = renderLibrary(s, arpOn(), random);
    CHECK(engine::sameBits(randomLibrary.out, renderPrototype(defaults, s, arpOn(), random).out));
    CHECK_FALSE(engine::sameBits(randomLibrary.out, renderMidi(defaults, s, arpOn(), random).out)); // seed 1
    // Sync off: Time in ms, as the prototype; not the synced Time.
    std::vector<In> unsynced = script;
    unsynced.insert(unsynced.begin(), {control(0, Ctl::arpSync, 0.0f), control(0, Ctl::arpTimeMilliseconds, 40.0f)});
    const auto ms = renderLibrary(s, arpOn(), unsynced);
    CHECK(engine::sameBits(ms.out, renderPrototype(defaults, s, arpOn(), unsynced).out));
    CHECK_FALSE(engine::sameBits(ms.out, on.out));
    // Polyphony and Mono Legato on the allocator.
    const auto mono =
        renderLibrary(s, arpOff(), script, [](lib::Synth& e) { e.setImmediately(lib::Param::polyphony, 1.0f); });
    const auto monoDirect = renderLibrary(s, arpOff(), script, [](lib::Synth& e) { e.voices().setPolyphony(1); });
    CHECK(engine::sameBits(mono.out, monoDirect.out));
}

TEST_CASE("Synth MIDI: a router piece ends where an input group wouldn't fit; past one sample's room, inputs are "
          "dropped and counted",
          "[engine][synth][midi]")
{
    auto s = setupFor(4800, engine::initPatch);
    // 400 keys (each key and channel once) at each of samples 10-15: 2400
    // inputs in one 64-sample span, more than a piece's 2048, each sample's
    // within the router's own room. The piece ends at 15.
    std::vector<In> spread;
    spread.reserve(2400);
    for (std::size_t i = 0; i < 2400; ++i)
    {
        spread.push_back(key(10 + (i / 400), static_cast<int>(i % 128), 100, static_cast<std::uint8_t>(i / 128)));
    }
    s.hostBlock = 4096;
    const auto whole = renderLibrary(s, arpOff(), spread);
    CHECK(whole.dropped == 0);
    CHECK(whole.allocations == 0);
    CHECK(engine::energy(whole.out) > 1.0);
    s.hostBlock = 13; // samples 10-12 in one block, 13-15 in the next
    const auto split = renderLibrary(s, arpOff(), spread);
    CHECK(split.dropped == 0);
    CHECK(engine::sameBits(whole.out, split.out));

    // 2100 inputs at one sample (the pedal down, again and again: nothing
    // for the router to keep): 2048 taken, 52 dropped and counted.
    std::vector<In> oneSample;
    oneSample.reserve(2100);
    for (std::size_t i = 0; i < 2100; ++i)
    {
        oneSample.push_back(cc(10, 64, 127));
    }
    s.hostBlock = 4096;
    const auto r = renderLibrary(s, arpOff(), oneSample);
    CHECK(r.dropped == 2100 - lib::Synth::routerInputRoom);
    CHECK(r.allocations == 0);
}

TEST_CASE("Synth MIDI: reset() clears the router, the carried inputs, the tempo and Step Velocity's ramp",
          "[engine][synth][midi]")
{
    auto s = setupFor(24000, engine::pad);
    // The busy script's state (the keys, the pedal, the bend, the mode
    // messages, the switch, the tempo), not its settings: reset() keeps
    // settings.
    std::vector<In> script;
    std::ranges::copy_if(busyScript(9, s.length, 6000, true), std::back_inserter(script),
                         [](const In& in)
                         {
                             return in.kind == InKind::midi || in.kind == InKind::tempo ||
                                    (in.kind == InKind::control && in.ctl == Ctl::arpSwitch);
                         });
    const auto events = toLibrary(script);
    auto e = std::make_unique<lib::Synth>(engine::table(), 1);
    setUp(*e, s, arpOff());
    e->prepare({.sampleRate = s.sampleRate, .maxBlockSize = s.maxBlock, .numChannels = 2});
    const auto render = [&]
    {
        Buffer out{2, s.length};
        const auto blocks = engine::intoBlocks(std::span<const lib::EngineEvent>{events}, s.length, 512);
        for (std::size_t b = 0; b < blocks.size(); ++b)
        {
            const auto start = b * 512;
            e->process(out.block().subBlock(start, std::min<std::size_t>(512, s.length - start)), blocks[b]);
        }
        return out;
    };
    const auto first = render();
    CHECK(engine::energy(first) > 1.0);
    // Leave inputs carried, a tempo pending and a value on the ramp.
    const std::vector<lib::EngineEvent> left{
        toLibrary(control(0, Ctl::arpSwitch, 1.0f)),
        toLibrary(key(0, 70)),
        toLibrary(tempo(0, 61.0)),
    };
    Buffer none{2, 1};
    e->process(none.block().subBlock(0, 0), left);
    (*e).reset();
    CHECK_THAT(e->stepVelocity().valueAt(1000000), WithinULP(e->stepVelocity().valueAt(0), 0));
    CHECK(engine::sameBits(render(), first));
}

TEST_CASE("Synth MIDI: MIDI, the tempo and task 2's parameters past a block's end take effect at its last sample",
          "[engine][synth][midi]")
{
    auto s = setupFor(1, engine::pad);
    const std::vector<In> next{release(3000, 60), release(3000, 64)};
    const auto render = [&](std::size_t at)
    {
        const std::vector<In> first{
            control(at, Ctl::arpSwitch, 1.0f),
            control(at, Ctl::arpMode, 2.0f),
            tempo(at, 140.0),
            key(at, 60),
            key(at, 64),
            bend(at, 3000),
        };
        const std::vector<Block> blocks{
            {.length = 4800, .in = first},
            {.length = 9600, .in = next},
        };
        return renderBlocks(s, arpOff(), blocks);
    };
    const auto past = render(7000);
    CHECK(engine::sameBits(past, render(4799)));
    CHECK_FALSE(engine::sameBits(past, render(4798)));
    CHECK(energyOver(past, 4799, 8000) > 1.0);
}

// --- Everything per channel (revised 2026-12-03; docs/dsp/engine-midi.md) ------------------

namespace
{

lib::EngineEvent noteOn(std::size_t at, int key, int velocity, int channel)
{
    auto e = noteEvent(at, dsp::VoiceEventKind::noteOn, key, velocity);
    e.note.channel = channel;
    return e;
}

lib::EngineEvent voiceEvent(std::size_t at, dsp::VoiceEventKind kind, int value, int channel)
{
    auto e = noteEvent(at, kind, value);
    e.note.channel = channel;
    return e;
}

/// Each channel's keys through its own library router (the engine's seeds:
/// one past the last voice, plus the channel), in pieces of 64, their events
/// on that channel; merged by sample, channel by channel at one sample.
std::vector<lib::EngineEvent> routedAlone(const Arp& arp, const std::vector<std::vector<seq::RouterEvent>>& perChannel,
                                          std::size_t length)
{
    constexpr std::size_t piece = 64;
    std::vector<std::unique_ptr<seq::ArpRouter>> routers;
    for (std::size_t c = 0; c < perChannel.size(); ++c)
    {
        auto r = std::make_unique<seq::ArpRouter>(dsp::voiceSeed(1, lib::Synth::Allocator::maxVoices + c));
        r->setPattern(arp.pattern);
        r->setSteps(arp.steps);
        r->setClock(arp.clock);
        r->setSwitchAtReset(arp.steps.enabled);
        r->prepare(48000.0);
        routers.push_back(std::move(r));
    }
    std::vector<lib::EngineEvent> all;
    std::vector<dsp::VoiceEvent> out(seq::ArpRouter::pieceEvents);
    for (std::size_t from = 0; from < length; from += piece)
    {
        const auto n = std::min(piece, length - from);
        std::vector<lib::EngineEvent> here;
        for (std::size_t c = 0; c < perChannel.size(); ++c)
        {
            std::vector<seq::RouterEvent> in;
            for (const auto& e : perChannel[c])
            {
                if (e.offset >= from && e.offset < from + n)
                {
                    auto local = e;
                    local.offset -= from;
                    in.push_back(local);
                }
            }
            const seq::ArpInput host;
            const std::span<seq::StepVelocityEvent> noValues;
            const auto w = routers[c]->process(n, in, host, out, noValues);
            REQUIRE(w.dropped == 0);
            for (std::size_t j = 0; j < w.count; ++j)
            {
                auto v = out[j];
                v.channel = static_cast<int>(c);
                here.push_back({.offset = from + v.offset, .kind = lib::EventKind::note, .note = v});
            }
        }
        std::ranges::stable_sort(here, {}, &lib::EngineEvent::offset);
        all.insert(all.end(), here.begin(), here.end());
    }
    return all;
}

} // namespace

TEST_CASE("Synth MIDI: a channel's pedal, bend, CC 120, 121 and 123 act only on its own notes",
          "[engine][synth][midi][channels]")
{
    const std::vector<In> script{
        key(0, 48, 100, 0),   key(0, 60, 90, 1),     cc(100, 64, 127, 1),   bend(200, 12000, 1),   release(1000, 48, 0),
        release(1000, 60, 1), key(2000, 50, 100, 0), cc(2500, 123, 0, 0),   key(3000, 62, 100, 1), cc(4000, 121, 0, 1),
        cc(5000, 120, 0, 1),  bend(5500, 3000, 0),   key(6000, 52, 100, 0), release(9000, 52, 0),
    };
    using K = dsp::VoiceEventKind;
    const std::vector<lib::EngineEvent> notes{
        noteOn(0, 48, 100, 0),
        noteOn(0, 60, 90, 1),
        voiceEvent(100, K::pedal, 127, 1),
        voiceEvent(200, K::pitchBend, 12000, 1),
        voiceEvent(1000, K::noteOff, 48, 0),
        voiceEvent(1000, K::noteOff, 60, 1), // sustained by channel 1's pedal
        noteOn(2000, 50, 100, 0),
        voiceEvent(2500, K::noteOff, 50, 0), // CC 123 on channel 0: its note only
        noteOn(3000, 62, 100, 1),
        voiceEvent(4000, K::pitchBend, 8192, 1), // CC 121 on channel 1: its bend, then its pedal
        voiceEvent(4000, K::pedal, 0, 1),
        voiceEvent(5000, K::noteOff, 62, 1), // CC 120 on channel 1
        voiceEvent(5500, K::pitchBend, 3000, 0),
        noteOn(6000, 52, 100, 0),
        voiceEvent(9000, K::noteOff, 52, 0),
    };
    auto s = setupFor(12000, engine::pad);
    const auto reference = renderSynthNotes(s, notes);
    CHECK(energyOver(reference, 1100, 2400) > 1.0); // channel 1's sustained note
    for (const auto block : hostBlocks)
    {
        s.hostBlock = block;
        const auto r = renderLibrary(s, arpOff(), script);
        CHECK(engine::sameBits(r.out, reference));
        CHECK(engine::sameBits(r.out, renderPrototype(defaults, s, arpOff(), script).out));
    }
}

TEST_CASE("Synth MIDI: each channel's keys are arpeggiated on their own, latched by their own pedal",
          "[engine][synth][midi][channels]")
{
    const auto arp = []
    {
        Arp a;
        a.steps.enabled = true;
        a.pattern.mode = seq::ArpMode::upDown;
        return a;
    }();
    const std::vector<In> script{
        key(0, 48, 100, 0),    key(0, 55, 100, 0),    key(3000, 60, 80, 1),  key(3000, 64, 80, 1),
        cc(10000, 64, 127, 1), release(15000, 60, 1), release(15000, 64, 1), release(20000, 48, 0),
        release(20000, 55, 0), cc(26000, 64, 0, 1),
    };
    const auto keyIn = [](std::size_t at, int k, bool on, int velocity)
    {
        return seq::RouterEvent{.offset = at, .kind = seq::RouterInput::key, .on = on, .key = k, .velocity = velocity};
    };
    const auto pedalIn = [](std::size_t at, bool down)
    {
        return seq::RouterEvent{.offset = at, .kind = seq::RouterInput::pedal, .on = down};
    };
    const std::vector<seq::RouterEvent> channel0{
        keyIn(0, 48, true, 100),
        keyIn(0, 55, true, 100),
        keyIn(20000, 48, false, 100),
        keyIn(20000, 55, false, 100),
    };
    const std::vector<seq::RouterEvent> channel1{
        keyIn(3000, 60, true, 80),    keyIn(3000, 64, true, 80),    pedalIn(10000, true),
        keyIn(15000, 60, false, 100), keyIn(15000, 64, false, 100), pedalIn(26000, false),
    };
    const std::vector<std::vector<seq::RouterEvent>> perChannel{channel0, channel1};
    auto s = setupFor(30000, engine::pad);
    const auto reference = renderSynthNotes(s, routedAlone(arp, perChannel, s.length));
    CHECK(energyOver(reference, 21000, 25000) > 1.0); // channel 1's latched keys still play
    for (const auto block : hostBlocks)
    {
        s.hostBlock = block;
        const auto r = renderLibrary(s, arp, script);
        CHECK(engine::sameBits(r.out, reference));
        CHECK(engine::sameBits(r.out, renderPrototype(defaults, s, arp, script).out));
    }
}

TEST_CASE("Synth MIDI: each channel's arpeggiator draws its own random sequence, seeded by its channel",
          "[engine][synth][midi][channels]")
{
    const auto arp = []
    {
        Arp a;
        a.steps.enabled = true;
        a.pattern.mode = seq::ArpMode::random;
        a.clock.source = seq::ArpTimeSource::milliseconds;
        a.clock.milliseconds = 20.0;
        return a;
    }();
    // The same four keys on channels 0 and 5, held 24,000 samples: about 50
    // draws each, from routers seeded one past the last voice plus 0 and 5.
    std::vector<In> script;
    std::vector<std::vector<seq::RouterEvent>> perChannel(6);
    for (const std::uint8_t channel : {std::uint8_t{0}, std::uint8_t{5}})
    {
        for (const int k : {48, 52, 55, 59})
        {
            script.push_back(key(0, k, 100, channel));
            perChannel[channel].push_back(
                {.offset = 0, .kind = seq::RouterInput::key, .on = true, .key = k, .velocity = 100});
        }
    }
    for (const std::uint8_t channel : {std::uint8_t{0}, std::uint8_t{5}})
    {
        for (const int k : {48, 52, 55, 59})
        {
            script.push_back(release(24000, k, channel));
            perChannel[channel].push_back(
                {.offset = 24000, .kind = seq::RouterInput::key, .on = false, .key = k, .velocity = 100});
        }
    }
    auto s = setupFor(30000, engine::pad);
    const auto reference = renderSynthNotes(s, routedAlone(arp, perChannel, s.length));
    CHECK(energyOver(reference, 1000, 23000) > 1.0);
    for (const auto block : hostBlocks)
    {
        s.hostBlock = block;
        const auto r = renderLibrary(s, arp, script);
        CHECK(engine::sameBits(r.out, reference));
        CHECK(engine::sameBits(r.out, renderPrototype(defaults, s, arp, script).out));
    }
}

TEST_CASE("Synth MIDI: Step Velocity is each channel's own", "[engine][synth][midi][channels]")
{
    Arp arp;
    arp.steps.enabled = true;
    arp.steps.velocity = seq::VelocityMode::step;
    for (std::size_t i = 0; i < seq::stepCount; ++i)
    {
        arp.steps.steps[i].velocity = 20 + static_cast<int>(i * 7);
    }
    auto s = setupFor(24000, engine::initPatch);
    auto e = std::make_unique<lib::Synth>(engine::table(), 1);
    setUp(*e, s, arp);
    e->prepare({.sampleRate = s.sampleRate, .maxBlockSize = s.maxBlock, .numChannels = 2});
    const auto events = toLibrary(std::vector<In>{key(0, 60, 100, 3), release(20000, 60, 3)});
    Buffer out{2, s.length};
    const auto blocks = engine::intoBlocks(std::span<const lib::EngineEvent>{events}, s.length, 512);
    for (std::size_t b = 0; b < blocks.size(); ++b)
    {
        e->process(out.block().subBlock(b * 512, std::min<std::size_t>(512, s.length - (b * 512))), blocks[b]);
    }
    const auto still = e->stepVelocity(0).valueAt(0);
    bool moved = false;
    bool othersStill = true;
    for (std::uint64_t t = 0; t < s.length; t += 100)
    {
        moved = moved || e->stepVelocity(3).valueAt(t) > e->stepVelocity(3).valueAt(0) + 0.01f ||
                e->stepVelocity(3).valueAt(t) < e->stepVelocity(3).valueAt(0) - 0.01f;
        for (const int c : {0, 1, 2, 15})
        {
            const auto v = e->stepVelocity(c).valueAt(t);
            othersStill = othersStill && v <= still && v >= still;
        }
    }
    CHECK(moved);
    CHECK(othersStill);
}

TEST_CASE("Synth MIDI: every channel is the same instrument: the busy script on channel 7 renders as on channel 0",
          "[engine][synth][midi][channels]")
{
    auto s = setupFor(24000, engine::pad);
    // The busy script without the random mode (each channel's arpeggiator
    // has its own seed); and without the switch, so every key plays dry.
    for (const bool arpeggiated : {true, false})
    {
        std::vector<In> zero;
        for (const auto& in : busyScript(5, s.length, 6000))
        {
            const bool random = in.kind == InKind::control && in.ctl == Ctl::arpMode && static_cast<int>(in.value) == 6;
            const bool switched = in.kind == InKind::control && in.ctl == Ctl::arpSwitch;
            if (random || (switched && !arpeggiated))
            {
                continue;
            }
            zero.push_back(in);
        }
        auto seven = zero;
        for (auto& in : seven)
        {
            in.midi.channel = 7;
        }
        CAPTURE(arpeggiated);
        const auto onZero = renderLibrary(s, arpOff(), zero);
        CHECK(engine::energy(onZero.out) > 1.0);
        CHECK(engine::sameBits(onZero.out, renderLibrary(s, arpOff(), seven).out));
    }
}
