// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// MIDI in, stage 1 (M1.8 task 2; docs/dsp/engine-midi.md): the prototype
// (midi_candidates.hpp) wires the library's router into task 1's engine as
// the assemblies did, is the same at any host block, and each candidate does
// what its description says.

#include "midi_support.hpp"

#include "../sequencing/arp_voice_candidates.hpp"

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::midi;

namespace
{

const Settings defaults;

constexpr std::array<std::size_t, 3> hostBlocks{1, 37, 4096};

Setup setupFor(std::size_t length, const Patch& patch = engine::initPatch)
{
    Setup s;
    s.patch = patch;
    s.length = length;
    return s;
}

Arp arpOn()
{
    Arp a;
    a.steps.enabled = true;
    return a;
}

/// The harness's script as the engine's inputs, in its order.
std::vector<In> fromScript(const std::vector<arp_voice::ScriptIn>& script)
{
    std::vector<In> in;
    in.reserve(script.size());
    for (const auto& s : script)
    {
        const auto at = static_cast<std::size_t>(s.at);
        switch (s.kind)
        {
        case seq::RouterInput::key:
            in.push_back(s.on ? key(at, s.key, s.velocity) : release(at, s.key));
            break;
        case seq::RouterInput::pedal:
            in.push_back(cc(at, 64, s.on ? 127 : 0));
            break;
        case seq::RouterInput::arpSwitch:
            in.push_back(control(at, Ctl::arpSwitch, s.on ? 1.0f : 0.0f));
            break;
        case seq::RouterInput::allNotesOff:
            in.push_back(cc(at, 123, 0));
            break;
        }
    }
    return sorted(std::move(in));
}

bool sameAsHarness(const std::vector<Sent>& sent, const std::vector<arp_step::Timed>& events)
{
    if (sent.size() != events.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < sent.size(); ++i)
    {
        const auto& a = sent[i];
        const auto& b = events[i];
        if (a.at != b.at || a.event.kind != b.event.kind || a.event.value != b.event.value ||
            (a.event.kind == dsp::VoiceEventKind::noteOn && a.event.velocity != b.event.velocity))
        {
            return false;
        }
    }
    return true;
}

bool sameAsHarness(const std::vector<Level>& levels, const std::vector<arp_step::TimedLevel>& harness)
{
    if (levels.size() != harness.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < levels.size(); ++i)
    {
        if (levels[i].at != harness[i].at ||
            std::bit_cast<std::uint32_t>(levels[i].value) != std::bit_cast<std::uint32_t>(harness[i].level))
        {
            return false;
        }
    }
    return true;
}

} // namespace

TEST_CASE("MIDI: with the arpeggiator off, the keys reach the Synth as notes, to the bit", "[engine][engine-midi]")
{
    // Keys, a velocity-0 release, the pedal and the bend, none at a shared
    // sample; the reference is task 1's Synth given the same as notes.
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
            const auto r = renderMidi(defaults, s, arpOff(), script);
            CHECK(engine::sameBits(r.out, reference));
            CHECK(r.allocations == 0);
            CHECK(r.dropped == 0);
            CHECK(r.guard == 0);
        }
    }
}

TEST_CASE("MIDI: the arpeggiator through the engine renders as M1.6's router-and-allocator harness",
          "[engine][engine-midi]")
{
    using arp_voice::lift;
    using arp_voice::pedalAt;
    using arp_voice::press;
    using arp_voice::switchAt;
    struct Case
    {
        arp_voice::Spec spec;
        std::vector<arp_voice::ScriptIn> script;
    };
    std::vector<Case> cases;
    {
        arp_voice::Spec spec;
        spec.length = 36000;
        spec.steps.enabled = true;
        cases.push_back({
            .spec = spec,
            .script =
                {
                    press(0, 60),
                    press(10, 64),
                    press(3000, 67),
                    lift(9000, 64),
                    pedalAt(12000, true),
                    lift(14000, 60),
                    lift(15000, 67),
                    pedalAt(24000, false),
                },
        });
    }
    {
        arp_voice::Spec spec;
        spec.length = 36000;
        spec.steps.enabled = false;
        spec.pattern.mode = seq::ArpMode::chord;
        spec.clock.gate = 1.0;
        cases.push_back({
            .spec = spec,
            .script =
                {
                    press(0, 48),
                    press(0, 55),
                    switchAt(4096, true),
                    press(5000, 60),
                    switchAt(12000, false),
                    press(13000, 62),
                    lift(20000, 48),
                    lift(20000, 55),
                    lift(20000, 60),
                    lift(20000, 62),
                },
        });
    }
    {
        arp_voice::Spec spec;
        spec.length = 30000;
        spec.steps.enabled = true;
        spec.pattern.mode = seq::ArpMode::random;
        spec.steps.velocity = seq::VelocityMode::stepKey;
        spec.steps.steps[2].velocity = 0;
        spec.steps.steps[5].hold = true;
        spec.monoLegato = true;
        spec.portamentoSeconds = 0.02f;
        cases.push_back({
            .spec = spec,
            .script =
                {
                    press(100, 50),
                    press(200, 57),
                    press(300, 62),
                    lift(20000, 50),
                    lift(20000, 57),
                    lift(20000, 62),
                },
        });
    }
    for (const auto& c : cases)
    {
        for (const auto block : hostBlocks)
        {
            auto spec = c.spec;
            spec.hostBlock = block;
            const auto harness = arp_voice::render<seq::ArpRouter>(spec, c.script);
            CHECK(engine::energy(harness.out) > 1.0);
            auto s = setupFor(spec.length);
            s.hostBlock = block;
            s.sampleRate = static_cast<float>(spec.sampleRate);
            Arp arp;
            arp.pattern = spec.pattern;
            arp.steps = spec.steps;
            arp.clock = spec.clock;
            arp.bpm = spec.bpm;
            Settings listed;
            listed.switchAt = SwitchAt::listed; // the harness's list order
            const auto r = renderMidi(
                listed, s, arp, fromScript(c.script),
                [&](MidiEngine& e)
                {
                    e.voices().forEachVoice([&](MidiEngine::Voice& v) { arp_step::padPatch(v, spec.pad); });
                    e.voices().setPolyphony(spec.polyphony);
                    e.voices().setMonoLegato(spec.monoLegato);
                    e.voices().setPortamento(spec.portamentoSeconds);
                    e.voices().setPortamentoMode(spec.portamentoMode);
                },
                spec.seed, spec.seed);
            CHECK(sameAsHarness(r.sent, harness.events));
            CHECK(sameAsHarness(r.levels, harness.levels));
            CHECK(engine::sameBits(r.out, harness.out));
            CHECK(r.allocations == 0);
            CHECK(r.dropped == 0);
        }
    }
}

TEST_CASE("MIDI: every sample-accurate candidate is the same at host blocks 1, 37 and 4096 across a long silence",
          "[engine][engine-midi]")
{
    std::vector<Settings> candidates;
    candidates.push_back(defaults);
    for (const auto p : {Pieces::splitVoices, Pieces::wholeBlock})
    {
        Settings s;
        s.pieces = p;
        candidates.push_back(s);
    }
    {
        Settings s;
        s.direct = DirectAt::last;
        s.switchAt = SwitchAt::listed;
        candidates.push_back(s);
    }
    {
        Settings s;
        s.channels = Channels::omniCounted;
        s.velocityZero = VelocityZero::velocityOne;
        s.allNotesOff = AllNotesOff::pedalHonoured;
        s.resetControllers = ResetControllers::ignored;
        s.stepVelocitySplits = true;
        candidates.push_back(s);
    }
    for (const auto* patch : {&engine::initPatch, &engine::pad})
    {
        auto s = setupFor(96000, *patch);
        const auto script = busyScript(5, s.length, 24000);
        for (const auto& c : candidates)
        {
            s.hostBlock = 4096;
            const auto reference = renderMidi(c, s, arpOff(), script);
            CHECK(engine::energy(reference.out) > 1.0);
            CHECK(reference.dropped == 0);
            for (const auto block : {std::size_t{1}, std::size_t{37}})
            {
                s.hostBlock = block;
                const auto r = renderMidi(c, s, arpOff(), script);
                CHECK(engine::sameBits(r.out, reference.out));
                CHECK(sameSent(r.sent, reference.sent));
                CHECK(r.allocations == 0);
                CHECK(r.dropped == 0);
                CHECK(r.guard == 0);
            }
        }
    }
}

TEST_CASE("MIDI: the router's pieces change nothing: stream, splitVoices and wholeBlock render alike",
          "[engine][engine-midi]")
{
    auto s = setupFor(48000, engine::pad);
    s.hostBlock = 512;
    const auto script = busyScript(9, s.length, 9600);
    const auto reference = renderMidi(defaults, s, arpOff(), script);
    CHECK(engine::energy(reference.out) > 1.0);
    for (const auto p : {Pieces::splitVoices, Pieces::wholeBlock})
    {
        Settings c;
        c.pieces = p;
        const auto r = renderMidi(c, s, arpOff(), script);
        CHECK(engine::sameBits(r.out, reference.out));
        CHECK(sameLevels(r.levels, reference.levels));
    }
}

TEST_CASE("MIDI: a dense block overflows one router buffer for the whole block, never 64-sample pieces",
          "[engine][engine-midi]")
{
    // Every key in Chord at a 22-sample step under Swing 200 (the router's
    // bound), in host blocks of 4096.
    auto s = setupFor(16384);
    s.hostBlock = 4096;
    Arp arp = arpOn();
    arp.pattern.mode = seq::ArpMode::chord;
    arp.clock.source = seq::ArpTimeSource::milliseconds;
    arp.clock.milliseconds = 22.0 / 48.0;
    arp.clock.swing = 200.0;
    std::vector<In> script;
    script.reserve(128);
    for (int k = 0; k < 128; ++k)
    {
        script.push_back(key(0, k));
    }
    const auto stream = renderMidi(defaults, s, arp, script);
    CHECK(stream.dropped == 0);
    CHECK(stream.allocations == 0);
    Settings whole;
    whole.pieces = Pieces::wholeBlock;
    const auto r = renderMidi(whole, s, arp, script);
    CHECK(r.dropped > 0);
}

TEST_CASE("MIDI: at one sample, Polyphony and Mono Legato before the notes differ from after; the bend doesn't",
          "[engine][engine-midi]")
{
    auto s = setupFor(12000, engine::pad);
    s.hostBlock = 37;
    Settings last;
    last.direct = DirectAt::last;
    // Mono Legato switched on at a chord's sample: first, the chord is mono;
    // last, it is released by the switch.
    const std::vector<In> legato{
        key(1000, 48),     key(1000, 52),     key(1000, 55),     control(1000, Ctl::monoLegato, 1.0f),
        release(9000, 48), release(9000, 52), release(9000, 55),
    };
    const auto a = renderMidi(defaults, s, arpOff(), legato);
    const auto b = renderMidi(last, s, arpOff(), legato);
    CHECK(engine::energy(a.out, 2000, 8000) > 1.0);
    CHECK(engine::energy(b.out, 2000, 8000) < engine::energy(a.out, 2000, 8000) * 0.01);
    // Polyphony lowered to 1 at a chord's sample.
    const std::vector<In> poly{
        key(1000, 48), key(1000, 52), control(1000, Ctl::polyphony, 1.0f), release(9000, 48), release(9000, 52),
    };
    CHECK_FALSE(engine::sameBits(renderMidi(defaults, s, arpOff(), poly).out, renderMidi(last, s, arpOff(), poly).out));
    // The bend at a note's sample: the same either way.
    const std::vector<In> bent{bend(1000, 14000), key(1000, 60), release(9000, 60)};
    const auto bentFirst = renderMidi(defaults, s, arpOff(), bent);
    CHECK(engine::energy(bentFirst.out) > 1.0);
    CHECK(engine::sameBits(bentFirst.out, renderMidi(last, s, arpOff(), bent).out));
}

TEST_CASE("MIDI: the switch at a key's sample: first plays no dry note, listed plays one that ends at once",
          "[engine][engine-midi]")
{
    auto s = setupFor(12000);
    s.hostBlock = 37;
    const std::vector<In> script{key(1000, 60), control(1000, Ctl::arpSwitch, 1.0f), release(9000, 60)};
    const auto first = renderMidi(defaults, s, arpOff(), script);
    Settings listed;
    listed.switchAt = SwitchAt::listed;
    const auto asListed = renderMidi(listed, s, arpOff(), script);
    const auto dryOns = [](const MidiRender& r)
    {
        std::size_t n = 0;
        for (const auto& e : r.sent)
        {
            n += (e.at == 1000 && e.event.kind == dsp::VoiceEventKind::noteOn) ? 1U : 0U;
        }
        return n;
    };
    CHECK(dryOns(first) == 1);    // the arpeggiator's first step
    CHECK(dryOns(asListed) == 2); // the dry note too, released at the switch
}

TEST_CASE("MIDI: channels: perChannel ends each channel's note on its own note-off; omni merges a key, single "
          "ignores the others, omniCounted holds it",
          "[engine][engine-midi]")
{
    auto s = setupFor(24000);
    s.hostBlock = 512;
    // Key 60 on channel 1, then on channel 2, which lets go first.
    const std::vector<In> script{
        key(0, 60, 100, 0),
        key(4800, 60, 100, 1),
        release(9600, 60, 1),
        release(19200, 60, 0),
    };
    const auto heard = [&](const Settings& c)
    {
        return engine::energy(renderMidi(c, s, arpOff(), script).out, 12000, 19000);
    };
    Settings omni;
    omni.channels = Channels::omni;
    Settings single;
    single.channels = Channels::single;
    Settings counted;
    counted.channels = Channels::omniCounted;
    // Per channel: each note ends at its own channel's note-off.
    const auto r = renderMidi(defaults, s, arpOff(), script);
    std::vector<Sent> offs;
    std::ranges::copy_if(r.sent, std::back_inserter(offs),
                         [](const Sent& e) { return e.event.kind == dsp::VoiceEventKind::noteOff; });
    REQUIRE(offs.size() == 2);
    CHECK((offs[0].at == 9600 && offs[0].event.channel == 1));
    CHECK((offs[1].at == 19200 && offs[1].event.channel == 0));
    CHECK(heard(defaults) > 1.0);
    CHECK(heard(omni) < 1e-6);             // channel 2's release ended both
    CHECK(heard(single) > 1.0);            // channel 2 never reached it
    CHECK(heard(counted) > heard(single)); // both notes until channel 1's release
}

TEST_CASE("MIDI: a note-on at velocity 0 ends the note; taken as velocity 1, it hangs", "[engine][engine-midi]")
{
    auto s = setupFor(24000);
    s.hostBlock = 512;
    const std::vector<In> script{key(0, 60), key(4800, 64), key(9600, 60, 0), key(9600, 64, 0)};
    const auto asOff = renderMidi(defaults, s, arpOff(), script);
    CHECK(engine::energy(asOff.out, 0, 9600) > 1.0);
    CHECK(engine::energy(asOff.out, 12000, 24000) < 1e-6);
    CHECK(openNotes(asOff.sent) == 0);
    Settings one;
    one.velocityZero = VelocityZero::velocityOne;
    const auto asOne = renderMidi(one, s, arpOff(), script);
    CHECK(engine::energy(asOne.out, 12000, 24000) > 1.0);
    CHECK(openNotes(asOne.sent) == 4);
}

TEST_CASE("MIDI: All Notes Off releases the keys, the latch, the pedal's notes and the arpeggiator's",
          "[engine][engine-midi]")
{
    auto s = setupFor(30000);
    s.hostBlock = 512;
    // The arpeggiator off: one key held, one sustained by the pedal.
    const std::vector<In> dry{key(0, 48), cc(100, 64, 127), key(200, 55), release(2000, 55), cc(9600, 123, 0)};
    // The arpeggiator on: a chord held under the pedal.
    const std::vector<In> arped{
        control(0, Ctl::arpSwitch, 1.0f), key(0, 48), key(0, 55), cc(100, 64, 127), release(3000, 55), cc(9600, 123, 0),
    };
    const auto after = [&](const Settings& c, const std::vector<In>& script)
    {
        return engine::energy(renderMidi(c, s, arpOff(), script).out, 12000, 30000);
    };
    Settings honoured;
    honoured.allNotesOff = AllNotesOff::pedalHonoured;
    Settings ignored;
    ignored.allNotesOff = AllNotesOff::ignored;
    for (const auto* script : {&dry, &arped})
    {
        CHECK(after(defaults, *script) < 1e-6);
        CHECK(after(honoured, *script) > 1.0); // the pedal holds them
        CHECK(after(ignored, *script) > 1.0);
    }
    // The pedal stays down after it: a key released next is sustained.
    const std::vector<In> next{key(0, 48), cc(100, 64, 127), cc(9600, 123, 0), key(12000, 60), release(14000, 60)};
    CHECK(engine::energy(renderMidi(defaults, s, arpOff(), next).out, 16000, 30000) > 1.0);
}

TEST_CASE("MIDI: All Sound Off as All Notes Off releases; cut stops every voice at its sample", "[engine][engine-midi]")
{
    auto s = setupFor(24000, engine::pad); // a 0.3 s release
    s.hostBlock = 512;
    const std::vector<In> script{key(0, 48), key(0, 55), cc(9600, 120, 0)};
    const auto released = renderMidi(defaults, s, arpOff(), script);
    CHECK(engine::energy(released.out, 9600, 12000) > 1.0);
    Settings cut;
    cut.allSoundOff = AllSoundOff::cut;
    const auto r = renderMidi(cut, s, arpOff(), script);
    CHECK(engine::energy(r.out, 0, 9600) > 1.0);
    CHECK(engine::energy(r.out, 9600, 24000) < 1e-12);
    Settings ignored;
    ignored.allSoundOff = AllSoundOff::ignored;
    CHECK(engine::energy(renderMidi(ignored, s, arpOff(), script).out, 20000, 24000) > 1.0);
}

TEST_CASE("MIDI: Reset All Controllers centres the bend and lifts the pedal", "[engine][engine-midi]")
{
    auto s = setupFor(24000);
    s.hostBlock = 512;
    const std::vector<In> script{bend(0, 16383), cc(100, 64, 127), cc(4800, 121, 0), key(9600, 60), release(14400, 60)};
    const std::vector<In> plain{key(9600, 60), release(14400, 60)};
    const auto reference = renderMidi(defaults, s, arpOff(), plain);
    CHECK(engine::energy(reference.out) > 1.0);
    CHECK(engine::sameBits(renderMidi(defaults, s, arpOff(), script).out, reference.out));
    Settings ignored;
    ignored.resetControllers = ResetControllers::ignored;
    const auto stuck = renderMidi(ignored, s, arpOff(), script);
    CHECK_FALSE(engine::sameBits(stuck.out, reference.out));
    CHECK(engine::energy(stuck.out, 16000, 24000) > 1.0); // still sustained
}

TEST_CASE("MIDI: a tempo change at its sample is block-independent; at the next block's start it isn't",
          "[engine][engine-midi]")
{
    auto s = setupFor(48000);
    const std::vector<In> script{
        key(0, 60), key(0, 64), tempo(3001, 150.0), tempo(20000, 97.5), release(40000, 60), release(40000, 64),
    };
    s.hostBlock = 4096;
    const auto reference = renderMidi(defaults, s, arpOn(), script);
    CHECK(engine::energy(reference.out) > 1.0);
    for (const auto block : {std::size_t{1}, std::size_t{37}})
    {
        s.hostBlock = block;
        CHECK(sameSent(renderMidi(defaults, s, arpOn(), script).sent, reference.sent));
    }
    Settings blockStart;
    blockStart.tempo = Tempo::blockStart;
    s.hostBlock = 1;
    const auto fine = renderMidi(blockStart, s, arpOn(), script);
    CHECK(sameSent(fine.sent, reference.sent)); // a block of 1 is every sample
    s.hostBlock = 4096;
    CHECK_FALSE(sameSent(renderMidi(blockStart, s, arpOn(), script).sent, reference.sent));
}

TEST_CASE("MIDI: an empty block's keys take effect at the next block's first sample", "[engine][engine-midi]")
{
    auto s = setupFor(4800);
    s.hostBlock = 4800;
    auto e = std::make_unique<MidiEngine>(engine::table());
    e->voices().forEachVoice([&](MidiEngine::Voice& v) { engine::apply(v, s.patch); });
    e->prepare({.sampleRate = s.sampleRate, .maxBlockSize = s.maxBlock, .numChannels = 2});
    const std::vector<In> atZero{key(0, 60)};
    Buffer none{2, 1};
    e->process(none.block().subBlock(0, 0), atZero);
    Buffer out{2, s.length};
    e->process(out.block(), {});
    const auto reference = renderMidi(defaults, s, arpOff(), atZero);
    CHECK(engine::energy(out) > 1.0);
    CHECK(engine::sameBits(out, reference.out));
}

TEST_CASE("MIDI: Step Velocity set at its own sample stands as the split mode's at every block's end",
          "[engine][engine-midi]")
{
    // Nothing reads the ramp inside a call until task 3, so the decided mode
    // sets each value at its sample without splitting the voices; the ramp's
    // state after each block must be the hand-off's (split) exactly.
    auto s = setupFor(48000, engine::pad);
    const auto script = busyScript(5, s.length, 12000);
    Settings split;
    split.stepVelocitySplits = true;
    float last = -1.0f;
    for (const std::size_t block : hostBlocks)
    {
        s.hostBlock = block;
        const auto decided = renderMidi(defaults, s, arpOff(), script);
        const auto reference = renderMidi(split, s, arpOff(), script);
        REQUIRE(decided.rampAtEnds.size() == reference.rampAtEnds.size());
        bool same = true;
        for (std::size_t i = 0; i < decided.rampAtEnds.size(); ++i)
        {
            same = same && decided.rampAtEnds[i].at == reference.rampAtEnds[i].at &&
                   std::bit_cast<std::uint32_t>(decided.rampAtEnds[i].value) ==
                       std::bit_cast<std::uint32_t>(reference.rampAtEnds[i].value);
        }
        CHECK(same);
        CHECK(sameLevels(decided.levels, reference.levels));
        CHECK(decided.levels.size() > 20);
        if (last >= 0.0f)
        {
            CHECK(std::bit_cast<std::uint32_t>(decided.rampAtEnds.back().value) == std::bit_cast<std::uint32_t>(last));
        }
        last = decided.rampAtEnds.back().value;
    }
}
