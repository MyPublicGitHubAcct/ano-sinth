// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The router and the overrun rule as built (M1.6 task 5, stage 2; docs/dsp/
// arpeggiator-voices.md, "As built"): dsp::sequencing's ArpRouter and the
// Arpeggiator's overruns. Bit for bit the stage-1 prototype in its decided
// settings (join, released and the keys when pressed, the pedal a latch also
// while off, overruns ended at the onset) wherever the prototype's overrun
// check ran (no step can tie): the voice events, Step Velocity's values and
// the audio, at host blocks 1/37/4096 with no allocation. Then each decided
// rule on its own case, the overrun check with ties possible, and any block
// length and input count.

#include "arp_voice_candidates.hpp"

#include <anoesis/dsp/sequencing/arp_clock.hpp>
#include <anoesis/dsp/sequencing/arp_modes.hpp>
#include <anoesis/dsp/sequencing/arp_router.hpp>
#include <anoesis/dsp/sequencing/arp_steps.hpp>
#include <anoesis/dsp/sequencing/arpeggiator.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace
{

using namespace anoesis::test::arp_voice;
using Library = seq::ArpRouter;
using Kind = dsp::VoiceEventKind;

const seq::ArpInput noHost;                       // no tempo (120 BPM), no external clock
const std::span<seq::StepVelocityEvent> noValues; // Step Velocity's values unread

Spec specFor(std::size_t length, bool arpOn = true)
{
    Spec s;
    s.length = length;
    s.steps.enabled = arpOn;
    s.audio = false;
    s.router = {.overrun = Overrun::nextOnset}; // the prototype's decided settings
    return s;
}

std::vector<ScriptIn> chordAt(std::uint64_t at, std::uint64_t until)
{
    return {
        press(at, 48, 90), press(at, 52, 70), press(at, 55, 110), lift(until, 48), lift(until, 52), lift(until, 55),
    };
}

/// A chord, a re-press, the pedal and two switches.
std::vector<ScriptIn> busyScript()
{
    auto s = chordAt(1000, 70000);
    s.push_back(pedalAt(9000, true));
    s.push_back(lift(20000, 52));
    s.push_back(press(26500, 52, 60));
    s.push_back(switchAt(31400, false));
    s.push_back(lift(33000, 55));
    s.push_back(press(34000, 55, 100));
    s.push_back(switchAt(44700, true));
    s.push_back(pedalAt(52000, false));
    s.push_back(press(80000, 60));
    s.push_back(lift(83000, 60));
    return s;
}

struct Named
{
    std::string name;
    Spec spec;
    std::vector<ScriptIn> script;
};

/// The prototype's scripts, and the cases stage 2 adds (inputs at a switch's
/// sample in both orders, the switch at a step and at a block's edge).
std::vector<Named> corpus()
{
    std::vector<Named> c;
    c.push_back({.name = "busy", .spec = specFor(96000), .script = busyScript()});
    c.push_back({.name = "busy, off at the start", .spec = specFor(96000, false), .script = busyScript()});
    {
        auto spec = specFor(60000);
        spec.pattern.mode = seq::ArpMode::chord;
        spec.clock.gate = 1.0;
        auto s = chordAt(500, 50000);
        s.push_back(switchAt(12000, false)); // at a step
        s.push_back(switchAt(20480, true));  // at a 4096 block's edge
        s.push_back(pedalAt(21000, true));
        s.push_back(lift(22000, 52));
        s.push_back(switchAt(30000, false));
        s.push_back(pedalAt(36000, false));
        s.push_back(switchAt(40000, true));
        c.push_back({.name = "Chord at Gate 100%, switches and the pedal", .spec = spec, .script = s});
    }
    {
        // An input at a switch's sample, before it and after it.
        const auto spec = specFor(40000, false);
        const std::vector<ScriptIn> s{
            press(1000, 48),      switchAt(1000, true),   lift(9000, 48),   switchAt(9000, false),
            press(9000, 50),      switchAt(15000, true),  press(15000, 52), lift(25000, 50),
            pedalAt(25000, true), switchAt(25000, false), lift(30000, 52),  pedalAt(30000, false),
        };
        c.push_back({.name = "inputs at a switch's sample", .spec = spec, .script = s});
    }
    {
        // A key after silence while the last note rings; the same key.
        auto spec = specFor(24000);
        const std::vector<ScriptIn> s{
            press(0, 48),    lift(100, 48),   press(1000, 52),  lift(2000, 52),
            press(4000, 52), lift(12500, 52), press(13000, 52), lift(13100, 52),
        };
        c.push_back({.name = "keys after silence", .spec = spec, .script = s});
        spec.monoLegato = true;
        spec.portamentoSeconds = 0.02f;
        c.push_back({.name = "keys after silence, Mono Legato and Normal", .spec = spec, .script = s});
    }
    {
        // An external clock that speeds up.
        auto spec = specFor(40000);
        spec.clock.source = seq::ArpTimeSource::external;
        spec.clock.gate = 0.9;
        spec.ticks = {1000, 7000, 13000, 16000, 19000, 21000, 23000, 25000};
        c.push_back({.name = "external clock, one key", .spec = spec, .script = {press(500, 48), lift(30000, 48)}});
        c.push_back({.name = "external clock, three keys", .spec = spec, .script = chordAt(500, 30000)});
    }
    {
        // Random and Step Velocity's velocity mode, with rests.
        auto spec = specFor(60000);
        spec.pattern.mode = seq::ArpMode::random;
        spec.steps.velocity = seq::VelocityMode::stepKey;
        for (std::size_t i = 0; i < seq::stepCount; ++i)
        {
            spec.steps.steps[i].velocity = (i % 3) == 2 ? 0 : static_cast<int>(40 + (5 * i));
        }
        spec.gater = true;
        auto s = busyScript();
        s.push_back(press(50000, 62));
        s.push_back(lift(52000, 62));
        c.push_back({.name = "Random, Step+Key, rests", .spec = spec, .script = s});
    }
    {
        auto spec = specFor(std::size_t{130} * 48);
        spec.clock.source = seq::ArpTimeSource::milliseconds;
        spec.clock.milliseconds = 1.0;
        std::vector<ScriptIn> s;
        s.reserve(130);
        for (int k = 0; k < 128; ++k)
        {
            s.push_back(press(0, k, 1 + (k % 127)));
        }
        s.push_back(switchAt(3000, false));
        s.push_back(switchAt(4000, true));
        c.push_back({.name = "every key held", .spec = spec, .script = s});
    }
    return c;
}

/// No step can tie: the prototype checked overruns only there.
bool noTies(const Spec& spec)
{
    return !seq::stepsApply(spec.pattern.mode, spec.steps.velocity) ||
           std::ranges::none_of(spec.steps.steps, [](const seq::ArpStep& st) { return st.hold; });
}

std::vector<Timed> run(seq::Arpeggiator& arp, std::size_t n, const std::vector<seq::ArpKey>& keys,
                       const std::vector<std::size_t>& ticks = {})
{
    std::vector<dsp::VoiceEvent> out(4096);
    const std::array tempo{seq::ArpTempo{.offset = 0, .bpm = 120.0}};
    const auto w = arp.process(n, keys, {.tempo = tempo, .ticks = ticks}, out);
    std::vector<Timed> r;
    r.reserve(w.count);
    for (std::size_t i = 0; i < w.count; ++i)
    {
        r.push_back({.at = out[i].offset, .event = out[i]});
    }
    return r;
}

std::size_t count(const std::vector<Timed>& events, Kind kind)
{
    return static_cast<std::size_t>(
        std::ranges::count_if(events, [&](const Timed& e) { return e.event.kind == kind; }));
}

/// Each note-on finds no other note open on its key.
bool oneOpenPerKey(const std::vector<Timed>& events)
{
    std::array<int, 128> open{};
    for (const auto& e : events)
    {
        auto& o = open.at(static_cast<std::size_t>(e.event.value));
        if (e.event.kind == Kind::noteOn)
        {
            if (o > 0)
            {
                return false;
            }
            ++o;
        }
        else if (e.event.kind == Kind::noteOff)
        {
            o = 0;
        }
    }
    return true;
}

} // namespace

TEST_CASE("Arp router: bit for bit the prototype's decided settings at host blocks 1/37/4096, no allocation",
          "[dsp][sequencing][arp-router]")
{
    for (auto& [name, base, script] : corpus())
    {
        INFO(name);
        REQUIRE(noTies(base));
        auto spec = base;
        spec.audio = true;
        spec.hostBlock = 4096;
        const auto prototype = render(spec, script);
        REQUIRE(prototype.dropped == 0);
        for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
        {
            INFO("host block " << block);
            spec.hostBlock = block;
            spec.audio = block == 37; // the audio at one block size: the events carry it
            const auto r = render<Library>(spec, script);
            CHECK(sameEvents(r.events, prototype.events));
            CHECK(sameLevels(r.levels, prototype.levels));
            if (spec.audio)
            {
                CHECK(sameAudio(r.out, prototype.out));
                CHECK(r.busyAtEnd == prototype.busyAtEnd);
            }
            CHECK(r.allocations == 0);
            CHECK(r.dropped == 0);
        }
    }
}

TEST_CASE("Arp router: with the arpeggiator off it is the keys straight to the allocator, to the bit",
          "[dsp][sequencing][arp-router]")
{
    auto s = chordAt(1000, 30000);
    s.push_back(pedalAt(5000, true));
    s.push_back(lift(6000, 52));
    s.push_back(press(8000, 52, 30));
    s.push_back(pedalAt(20000, false));
    s.push_back(press(35000, 60, 127));
    s.push_back(lift(36000, 60));
    for (const bool mono : {false, true})
    {
        auto spec = specFor(48000, false);
        spec.audio = true;
        spec.monoLegato = mono;
        spec.hostBlock = 37;
        const auto r = render<Library>(spec, s);
        CHECK(sameAudio(r.out, renderDirect(spec, s)));
        CHECK(r.allocations == 0);
    }
}

TEST_CASE("Arp router: with it on and no pedal or switch, the arpeggiator's own events",
          "[dsp][sequencing][arp-router]")
{
    for (const auto mode : {seq::ArpMode::up, seq::ArpMode::chord, seq::ArpMode::random})
    {
        auto spec = specFor(60000);
        spec.pattern.mode = mode;
        auto s = chordAt(1000, 30000);
        s.push_back(press(12000, 60));
        s.push_back(lift(40000, 60));
        for (const std::size_t block : {std::size_t{1}, std::size_t{512}})
        {
            spec.hostBlock = block;
            CHECK(sameEvents(render<Library>(spec, s).events, libraryEvents(spec, s)));
        }
    }
}

TEST_CASE("Arp router: switched on, the dry notes end, then the arpeggiator joins its running clock",
          "[dsp][sequencing][arp-router]")
{
    // The chord held with the switch off; Step Velocity's clock runs from
    // 1000, so its steps are at 1000 + 6000k. On at 15400: the dry notes end
    // there, the pedal's sustain first; the first note is at 19000.
    auto s = chordAt(1000, 40000);
    s.push_back(pedalAt(2000, true));
    s.push_back(switchAt(15400, true));
    const auto r = render<Library>(specFor(48000, false), s);
    std::vector<Timed> at;
    std::ranges::copy_if(r.events, std::back_inserter(at), [](const Timed& e) { return e.at == 15400; });
    REQUIRE(at.size() == 4);
    CHECK((at[0].event.kind == Kind::pedal && at[0].event.value == 0));
    for (std::size_t i = 1; i < 4; ++i)
    {
        CHECK(at[i].event.kind == Kind::noteOff);
        CHECK(at[i].event.value == std::array{48, 52, 55}.at(i - 1)); // in key order
    }
    CHECK(firstAtOrAfter(r.events, 15401, Kind::noteOn) == 19000);
}

TEST_CASE("Arp router: switched off, its notes end at the switch in key order; the keys sound when next pressed",
          "[dsp][sequencing][arp-router]")
{
    auto spec = specFor(40000);
    spec.pattern.mode = seq::ArpMode::chord;
    auto s = chordAt(0, 30000);
    s.push_back(pedalAt(500, true));
    s.push_back(switchAt(1000, false)); // the chord sounds until its gate at 3000
    s.push_back(lift(8000, 55));
    s.push_back(press(9000, 55, 64));
    const auto r = render<Library>(spec, s);
    std::vector<Timed> at;
    std::ranges::copy_if(r.events, std::back_inserter(at), [](const Timed& e) { return e.at == 1000; });
    REQUIRE(at.size() == 4);
    for (std::size_t i = 0; i < 3; ++i)
    {
        CHECK(at[i].event.kind == Kind::noteOff);
        CHECK(at[i].event.value == std::array{48, 52, 55}.at(i));
    }
    CHECK((at[3].event.kind == Kind::pedal && at[3].event.value == 127)); // the pedal now the allocator's
    // Nothing more until 55 is pressed again, dry, at its velocity.
    const auto ons = noteOns(r.events);
    REQUIRE(ons.size() == 4);
    CHECK(ons[3].at == 9000);
    CHECK(ons[3].event.value == 55);
    CHECK(ons[3].event.velocity == 64);
    CHECK(firstAtOrAfter(r.events, 1001, Kind::noteOff) == 30000);
}

TEST_CASE("Arp router: an input at a switch's sample takes effect in its order", "[dsp][sequencing][arp-router]")
{
    SECTION("pressed, then switched on: a dry note on, then off, and the arpeggiator has the key")
    {
        const auto r = render<Library>(specFor(12000, false), {press(1000, 48), switchAt(1000, true), lift(9000, 48)});
        REQUIRE(r.events.size() >= 3);
        CHECK((r.events[0].at == 1000 && r.events[0].event.kind == Kind::noteOn)); // dry
        CHECK((r.events[1].at == 1000 && r.events[1].event.kind == Kind::noteOff));
        CHECK((r.events[2].at == 1000 && r.events[2].event.kind == Kind::noteOn)); // the arpeggiator's step 0
        CHECK(oneOpenPerKey(r.events));
        CHECK(openNotes(r.events) == 0);
    }
    SECTION("switched on, then pressed: no dry note")
    {
        const auto r = render<Library>(specFor(12000, false), {switchAt(1000, true), press(1000, 48), lift(9000, 48)});
        REQUIRE(!r.events.empty());
        CHECK((r.events[0].at == 1000 && r.events[0].event.kind == Kind::noteOn));
        CHECK(count(r.events, Kind::noteOn) == 2); // steps at 1000 and 7000
    }
}

TEST_CASE("Arp router: the pedal latches the keys, and switching on under it arpeggiates the sustained ones",
          "[dsp][sequencing][arp-router]")
{
    SECTION("on: one voice at a time plays on after the keys, until pedal-up; the allocator's pedal stays up")
    {
        auto s = chordAt(0, 2000);
        s.insert(s.begin(), pedalAt(0, true));
        s.push_back(pedalAt(30000, false));
        const auto r = render<Library>(specFor(40000), s);
        CHECK(count(r.events, Kind::pedal) == 0);
        CHECK(noteOns(r.events).size() == 5); // 0, 6000, ..., 24000
        CHECK(oneOpenPerKey(r.events));
        CHECK(openNotes(r.events) == 0);
    }
    SECTION("off, then on: the dry chord sustains, then the latched keys play")
    {
        auto s = chordAt(0, 2000);
        s.insert(s.begin(), pedalAt(0, true));
        s.push_back(switchAt(10000, true));
        s.push_back(pedalAt(30000, false));
        const auto r = render<Library>(specFor(40000, false), s);
        CHECK(count(r.events, Kind::pedal) == 2); // down at 0, up at the switch
        CHECK(firstAtOrAfter(r.events, 10001, Kind::noteOn) == 12000);
        CHECK(noteOns(r.events).size() == 3 + 3); // the chord, then 12000, 18000, 24000
    }
}

TEST_CASE("Arpeggiator: an overrun ends at the onset, before the step's note-ons", "[dsp][sequencing][arp-router]")
{
    SECTION("a key after silence while the last note rings")
    {
        seq::Arpeggiator arp(1);
        arp.prepare(48000.0);
        const auto e =
            run(arp, 12000,
                {{.offset = 0, .key = 48}, {.offset = 100, .on = false, .key = 48}, {.offset = 1000, .key = 52}});
        REQUIRE(e.size() >= 3);
        CHECK((e[1].at == 1000 && e[1].event.kind == Kind::noteOff && e[1].event.value == 48));
        CHECK((e[2].at == 1000 && e[2].event.kind == Kind::noteOn && e[2].event.value == 52));
    }
    SECTION("the same key keeps its new note")
    {
        seq::Arpeggiator arp(1);
        arp.prepare(48000.0);
        const auto e = run(arp, 12000,
                           {
                               {.offset = 0, .key = 48},
                               {.offset = 100, .on = false, .key = 48},
                               {.offset = 1000, .key = 48},
                               {.offset = 5000, .on = false, .key = 48},
                           });
        CHECK(oneOpenPerKey(e));
        CHECK(count(e, Kind::noteOff) == count(e, Kind::noteOn));
        CHECK(firstAtOrAfter(e, 1001, Kind::noteOff) == 4000); // the new note's own gate
    }
    SECTION("with ties possible: a tie from the last sequence, and an untied note, end; a tie within one continues")
    {
        seq::Arpeggiator arp(1);
        seq::PatternSettings p;
        p.mode = seq::ArpMode::step;
        arp.setPattern(p);
        seq::ArpSteps st;
        st.steps[0].hold = true; // step 0 ties into step 1
        arp.setSteps(st);
        arp.prepare(48000.0);
        // 48's tied note would end at 6000; 52 at 1000 starts a sequence.
        // Its step 0 ties into step 1 (one note, 1000 to 7000 + its gate).
        const auto e = run(arp, 24000,
                           {
                               {.offset = 0, .key = 48},
                               {.offset = 100, .on = false, .key = 48},
                               {.offset = 1000, .key = 52},
                               {.offset = 8000, .on = false, .key = 52},
                               {.offset = 11000, .key = 55},
                               {.offset = 11100, .on = false, .key = 55},
                               {.offset = 11500, .key = 57},
                               {.offset = 11600, .on = false, .key = 57},
                           });
        CHECK(oneOpenPerKey(e));
        CHECK(count(e, Kind::noteOff) == count(e, Kind::noteOn));
        REQUIRE(e.size() >= 3);
        CHECK((e[1].at == 1000 && e[1].event.kind == Kind::noteOff && e[1].event.value == 48));
        CHECK((e[2].at == 1000 && e[2].event.kind == Kind::noteOn && e[2].event.value == 52));
        CHECK(firstAtOrAfter(e, 1001, Kind::noteOn) == 11000);        // 52 continued through 7000
        CHECK(firstAtOrAfter(e, 1001, Kind::noteOff) == 7000 + 3000); // ... to its own gate
        // 55's step 0 ties (to 17000); 57 at 11500 starts again: the tie ends.
        std::vector<Timed> at;
        std::ranges::copy_if(e, std::back_inserter(at), [](const Timed& t) { return t.at == 11500; });
        REQUIRE(at.size() == 2);
        CHECK((at[0].event.kind == Kind::noteOff && at[0].event.value == 55));
        CHECK((at[1].event.kind == Kind::noteOn && at[1].event.value == 57));
    }
    SECTION("two overruns end in key order, whatever order they sound in")
    {
        // Chord, step 0 tied: {48, 55}; then 48 up, 52 down: step 1 plays
        // {52, 55}, 55 continuing (it keeps its place), 52 after it. Both
        // ring to 9000 after the keys go up at 6100; 60 at 7000 ends them.
        seq::Arpeggiator arp(1);
        seq::PatternSettings p;
        p.mode = seq::ArpMode::chord;
        arp.setPattern(p);
        seq::ArpSteps st;
        st.steps[0].hold = true;
        arp.setSteps(st);
        arp.prepare(48000.0);
        const auto e = run(arp, 12000,
                           {
                               {.offset = 0, .key = 48},
                               {.offset = 0, .key = 55},
                               {.offset = 3000, .on = false, .key = 48},
                               {.offset = 3000, .key = 52},
                               {.offset = 6100, .on = false, .key = 52},
                               {.offset = 6100, .on = false, .key = 55},
                               {.offset = 7000, .key = 60},
                               {.offset = 7100, .on = false, .key = 60},
                           });
        std::vector<Timed> at;
        std::ranges::copy_if(e, std::back_inserter(at), [](const Timed& t) { return t.at == 7000; });
        REQUIRE(at.size() == 3);
        CHECK((at[0].event.kind == Kind::noteOff && at[0].event.value == 52));
        CHECK((at[1].event.kind == Kind::noteOff && at[1].event.value == 55));
        CHECK((at[2].event.kind == Kind::noteOn && at[2].event.value == 60));
    }
    SECTION("an external clock's early tick: one note open per key, each ending once")
    {
        for (const bool chord : {false, true})
        {
            seq::Arpeggiator arp(1);
            seq::ArpClockSettings c;
            c.source = seq::ArpTimeSource::external;
            c.gate = 0.9;
            arp.setClock(c);
            arp.prepare(48000.0);
            std::vector<seq::ArpKey> keys{{.offset = 500, .key = 48}};
            if (chord)
            {
                keys.push_back({.offset = 500, .key = 52});
                keys.push_back({.offset = 500, .key = 55});
            }
            for (const auto& k : std::vector<seq::ArpKey>(keys))
            {
                keys.push_back({.offset = 30000, .on = false, .key = k.key});
            }
            const auto e = run(arp, 40000, keys, {1000, 7000, 13000, 16000, 19000, 21000, 23000, 25000});
            CHECK(count(e, Kind::noteOn) == 8);
            CHECK(count(e, Kind::noteOff) == 8);
            std::size_t open = 0;
            for (const auto& t : e)
            {
                if (t.event.kind == Kind::noteOn)
                {
                    CHECK(open == 0); // every note-on finds no other note open
                    ++open;
                }
                else if (t.event.kind == Kind::noteOff)
                {
                    --open;
                }
            }
        }
    }
}

TEST_CASE("Arp router: any block length and input count; offsets past the block are its last sample",
          "[dsp][sequencing][arp-router]")
{
    SECTION("1000 key events in one block, the switch off: the same at host blocks 1 and 4096")
    {
        auto spec = specFor(4096, false);
        std::vector<ScriptIn> s;
        for (std::uint64_t i = 0; i < 500; ++i)
        {
            const int key = 36 + static_cast<int>(i % 48);
            s.push_back(press(i * 8, key));
            s.push_back(lift((i * 8) + 4, key));
        }
        s.push_back(switchAt(4000, true));
        spec.hostBlock = 4096;
        const auto whole = render<Library>(spec, s);
        spec.hostBlock = 1;
        const auto single = render<Library>(spec, s);
        CHECK(whole.dropped == 0);
        CHECK(whole.events.size() == 1000);
        CHECK(sameEvents(whole.events, single.events));
        CHECK(sameLevels(whole.levels, single.levels));
    }
    SECTION("300 external ticks in one block: the same at host blocks 1 and 4096")
    {
        auto spec = specFor(4096);
        spec.clock.source = seq::ArpTimeSource::external;
        for (std::uint64_t t = 0; t < 300; ++t)
        {
            spec.ticks.push_back(t * 13);
        }
        const auto s = chordAt(0, 4000);
        spec.hostBlock = 4096;
        const auto whole = render<Library>(spec, s);
        spec.hostBlock = 1;
        const auto single = render<Library>(spec, s);
        CHECK(whole.dropped == 0);
        CHECK(noteOns(whole.events).size() == 300);
        CHECK(sameEvents(whole.events, single.events));
        CHECK(sameLevels(whole.levels, single.levels));
    }
    SECTION("an offset past the block")
    {
        auto router = std::make_unique<Library>(1);
        router->setSwitchAtReset(false);
        router->prepare(48000.0);
        const std::array in{seq::RouterEvent{.offset = 900, .key = 48}};
        std::array<dsp::VoiceEvent, 16> out{};
        const auto w = router->process(64, in, noHost, out, noValues);
        REQUIRE(w.count == 1);
        CHECK(out[0].offset == 63);
    }
}

TEST_CASE("Arp router: the switch is the router's; setSteps() leaves it where it is", "[dsp][sequencing][arp-router]")
{
    auto router = std::make_unique<Library>(1);
    router->prepare(48000.0);
    seq::ArpSteps steps;
    steps.enabled = false;
    router->setSteps(steps); // after prepare(): the switch stays on
    CHECK(router->isOn());
    const std::array in{seq::RouterEvent{.offset = 0, .key = 48}};
    std::array<dsp::VoiceEvent, 16> out{};
    const auto w = router->process(64, in, noHost, out, noValues);
    REQUIRE(w.count == 1);
    CHECK(out[0].kind == Kind::noteOn); // the arpeggiator's step 0, not a dry note
    router->setSwitchAtReset(false);
    CHECK(router->isOn()); // until reset()
    (*router).reset();
    CHECK_FALSE(router->isOn());
}

TEST_CASE("Arp router: 64-sample pieces with 2048 events hold every key at a 22-sample step under Swing 200",
          "[dsp][sequencing][arp-router]")
{
    STATIC_REQUIRE(Library::pieceSamples == 64);
    STATIC_REQUIRE(Library::pieceEvents == 2048);
    auto router = std::make_unique<Library>(1);
    seq::PatternSettings p;
    p.mode = seq::ArpMode::chord;
    router->setPattern(p);
    seq::ArpClockSettings c;
    c.source = seq::ArpTimeSource::milliseconds;
    c.milliseconds = 22.0 / 48.0; // 22 samples, the shortest 11
    c.swing = 200.0;
    router->setClock(c);
    router->prepare(48000.0);
    std::vector<seq::RouterEvent> keys;
    keys.reserve(128);
    for (int k = 0; k < 128; ++k)
    {
        keys.push_back({.offset = 0, .key = k});
    }
    std::vector<dsp::VoiceEvent> out(Library::pieceEvents);
    std::size_t most = 0;
    std::size_t dropped = 0;
    for (std::size_t b = 0; b < 200; ++b)
    {
        const auto in = b == 0 ? std::span<const seq::RouterEvent>{keys} : std::span<const seq::RouterEvent>{};
        const auto w = router->process(Library::pieceSamples, in, noHost, out, noValues);
        most = std::max(most, w.count);
        dropped += w.dropped;
    }
    CHECK(dropped == 0);
    CHECK(most > 500);
    CHECK(most <= Library::pieceEvents);
}

// --- Per-channel notes (M1.8 task 2, decided 2026-12-03; docs/dsp/engine-midi.md) -------------

namespace
{

seq::RouterEvent keyIn(std::size_t at, int key, bool on, int channel)
{
    return {.offset = at, .kind = seq::RouterInput::key, .on = on, .key = key, .velocity = 100, .channel = channel};
}

seq::RouterEvent pedalIn(std::size_t at, bool down)
{
    return {.offset = at, .kind = seq::RouterInput::pedal, .on = down};
}

struct Routed
{
    std::vector<dsp::VoiceEvent> events;
    std::size_t dropped = 0;
};

/// One block of `n` samples through `router`.
Routed route(Library& router, std::size_t n, const std::vector<seq::RouterEvent>& in)
{
    std::vector<dsp::VoiceEvent> out(Library::pieceEvents);
    const auto w = router.process(n, in, noHost, out, noValues);
    out.resize(w.count);
    return {.events = out, .dropped = w.dropped};
}

/// A script in absolute samples over 1 s, in blocks of 64, the arpeggiator
/// on; its events in absolute samples.
std::vector<dsp::VoiceEvent> routeScript(const std::vector<seq::RouterEvent>& script)
{
    constexpr std::size_t blockLength = 64;
    Library router{7};
    router.prepare(48000.0);
    std::vector<dsp::VoiceEvent> all;
    for (std::size_t b = 0; b < 48000 / blockLength; ++b)
    {
        std::vector<seq::RouterEvent> in;
        for (const auto& e : script)
        {
            if (e.offset / blockLength == b)
            {
                auto local = e;
                local.offset -= b * blockLength;
                in.push_back(local);
            }
        }
        const auto r = route(router, blockLength, in);
        REQUIRE(r.dropped == 0);
        for (auto e : r.events)
        {
            e.offset += b * blockLength;
            all.push_back(e);
        }
    }
    return all;
}

/// The same events (offset, kind, key, velocity, channel).
bool sameRouted(const std::vector<dsp::VoiceEvent>& a, const std::vector<dsp::VoiceEvent>& b)
{
    return std::ranges::equal(a, b,
                              [](const dsp::VoiceEvent& x, const dsp::VoiceEvent& y)
                              {
                                  return x.offset == y.offset && x.kind == y.kind && x.value == y.value &&
                                         x.velocity == y.velocity && x.channel == y.channel;
                              });
}

std::size_t noteOnCount(const std::vector<dsp::VoiceEvent>& events)
{
    return static_cast<std::size_t>(
        std::ranges::count_if(events, [](const dsp::VoiceEvent& e) { return e.kind == Kind::noteOn; }));
}

} // namespace

TEST_CASE("Arp router: switched off, a dry note carries its channel and ends only on its own note-off",
          "[dsp][sequencing][arp-router][channels]")
{
    Library router{1};
    router.setSwitchAtReset(false);
    router.prepare(48000.0);
    const auto r = route(router, 64,
                         {
                             keyIn(0, 60, true, 1),
                             keyIn(10, 60, true, 2),
                             keyIn(20, 60, false, 1),
                             keyIn(30, 60, false, 3), // nothing on channel 3
                         });
    REQUIRE(r.events.size() == 3);
    CHECK((r.events[0].kind == Kind::noteOn && r.events[0].value == 60 && r.events[0].channel == 1));
    CHECK((r.events[1].kind == Kind::noteOn && r.events[1].channel == 2));
    CHECK((r.events[2].kind == Kind::noteOff && r.events[2].offset == 20 && r.events[2].channel == 1));

    // Switched on: the dry notes left end on their channels, in key order
    // and then channel order.
    const auto on = route(router, 64,
                          {
                              keyIn(0, 55, true, 4),
                              keyIn(0, 55, true, 0),
                              {.offset = 5, .kind = seq::RouterInput::arpSwitch, .on = true},
                          });
    std::vector<dsp::VoiceEvent> offs;
    std::ranges::copy_if(on.events, std::back_inserter(offs), [](const dsp::VoiceEvent& e) { return e.offset == 5; });
    REQUIRE(offs.size() == 3);
    CHECK((offs[0].value == 55 && offs[0].channel == 0));
    CHECK((offs[1].value == 55 && offs[1].channel == 4));
    CHECK((offs[2].value == 60 && offs[2].channel == 2));
    for (const auto& e : offs)
    {
        CHECK(e.kind == Kind::noteOff);
    }
}

TEST_CASE("Arp router: the arpeggiator's key is held while any channel holds it",
          "[dsp][sequencing][arp-router][channels]")
{
    // Two channels on one key, released in turn, are one channel re-pressed
    // and released at the second's note-off; the arpeggiator's notes are on
    // channel 0.
    const auto twoChannels = routeScript({
        keyIn(0, 60, true, 1),
        keyIn(100, 60, true, 2),
        keyIn(7000, 60, false, 1),
        keyIn(20000, 60, false, 2),
    });
    const auto oneRepressed = routeScript({
        keyIn(0, 60, true, 0),
        keyIn(100, 60, true, 0),
        keyIn(20000, 60, false, 0),
    });
    CHECK(sameRouted(twoChannels, oneRepressed));
    CHECK(noteOnCount(twoChannels) == 4); // steps at 0, 6000, 12000 and 18000
    // Ended at channel 1's note-off, as keys merged would have.
    const auto endedEarly = routeScript({
        keyIn(0, 60, true, 0),
        keyIn(100, 60, true, 0),
        keyIn(7000, 60, false, 0),
    });
    CHECK(noteOnCount(endedEarly) == 2);
}

TEST_CASE("Arp router: under the pedal, a key is latched once no channel holds it",
          "[dsp][sequencing][arp-router][channels]")
{
    const auto twoChannels = routeScript({
        keyIn(0, 60, true, 1),
        keyIn(0, 60, true, 2),
        pedalIn(10, true),
        keyIn(20, 60, false, 1),
        keyIn(9000, 60, false, 2),
        pedalIn(20000, false),
    });
    const auto oneChannel = routeScript({
        keyIn(0, 60, true, 0),
        keyIn(0, 60, true, 0),
        pedalIn(10, true),
        keyIn(9000, 60, false, 0),
        pedalIn(20000, false),
    });
    CHECK(sameRouted(twoChannels, oneChannel));
    CHECK(noteOnCount(twoChannels) == 4);
}

// --- All Notes Off (M1.6 task 5's rule, built in M1.8 task 2; docs/dsp/engine-midi.md) -------

namespace
{

seq::RouterEvent allOffIn(std::size_t at)
{
    return {.offset = at, .kind = seq::RouterInput::allNotesOff};
}

seq::RouterEvent switchIn(std::size_t at, bool on)
{
    return {.offset = at, .kind = seq::RouterInput::arpSwitch, .on = on};
}

/// The note-ons minus the note-offs up to `until`.
long soundingAt(const std::vector<dsp::VoiceEvent>& events, std::size_t until)
{
    long sounding = 0;
    for (const auto& e : events)
    {
        if (e.offset <= until)
        {
            sounding += e.kind == Kind::noteOn ? 1 : 0;
            sounding -= e.kind == Kind::noteOff ? 1 : 0;
        }
    }
    return sounding;
}

} // namespace

TEST_CASE("Arp router: All Notes Off is each held key released, the pedal up, the switch off and on, the pedal down",
          "[dsp][sequencing][arp-router][all-notes-off]")
{
    // The arpeggiator on, keys on three channels, the pedal down: the
    // stage-1 prototype's emulation with the inputs the router already took.
    const std::vector<seq::RouterEvent> before{
        keyIn(0, 60, true, 1),    keyIn(0, 64, true, 0),     pedalIn(10, true),
        keyIn(3000, 67, true, 2), keyIn(4000, 64, false, 0), // latched by the pedal
    };
    const std::vector<seq::RouterEvent> after{
        keyIn(15000, 62, true, 0),
        keyIn(30000, 62, false, 0), // latched again: the pedal went down again
    };
    auto native = before;
    native.push_back(allOffIn(7000)); // mid-note: the step at 6000 sounds to 9000
    native.insert(native.end(), after.begin(), after.end());
    auto emulated = before;
    emulated.insert(emulated.end(), {
                                        keyIn(7000, 60, false, 1),
                                        keyIn(7000, 67, false, 2),
                                        pedalIn(7000, false),
                                        switchIn(7000, false),
                                        switchIn(7000, true),
                                        pedalIn(7000, true),
                                    });
    emulated.insert(emulated.end(), after.begin(), after.end());

    const auto nativeEvents = routeScript(native);
    CHECK(sameRouted(nativeEvents, routeScript(emulated)));
    // Every note ended at 7000, the one sounding mid-step included; only 62
    // is played after it, to the end.
    CHECK(soundingAt(nativeEvents, 6999) > 0);
    CHECK(soundingAt(nativeEvents, 7000) == 0);
    CHECK(std::ranges::none_of(nativeEvents, [](const dsp::VoiceEvent& e)
                               { return e.offset > 7000 && e.kind == Kind::noteOn && e.value != 62; }));
    CHECK(std::ranges::count_if(nativeEvents, [](const dsp::VoiceEvent& e)
                                { return e.offset > 30000 && e.kind == Kind::noteOn && e.value == 62; }) > 0);
}

TEST_CASE("Arp router: switched off, All Notes Off ends the dry notes and lifts the pedal's sustain, keeping the pedal",
          "[dsp][sequencing][arp-router][all-notes-off]")
{
    Library router{1};
    router.setSwitchAtReset(false);
    router.prepare(48000.0);
    const auto r = route(router, 64,
                         {
                             keyIn(0, 60, true, 1),
                             keyIn(0, 64, true, 0),
                             pedalIn(5, true),
                             allOffIn(20),
                             keyIn(30, 62, true, 0),
                         });
    REQUIRE(r.dropped == 0);
    REQUIRE(r.events.size() == 8);
    const auto is = [&](std::size_t i, std::size_t at, Kind kind, int value)
    {
        return r.events[i].offset == at && r.events[i].kind == kind && r.events[i].value == value;
    };
    CHECK(is(0, 0, Kind::noteOn, 60));
    CHECK(is(1, 0, Kind::noteOn, 64));
    CHECK(is(2, 5, Kind::pedal, 127));
    // Channel by channel: 64 on channel 0, then 60 on channel 1.
    CHECK((is(3, 20, Kind::noteOff, 64) && r.events[3].channel == 0));
    CHECK((is(4, 20, Kind::noteOff, 60) && r.events[4].channel == 1));
    // The sustain lifted, then the pedal down again for what comes next.
    CHECK(is(5, 20, Kind::pedal, 0));
    CHECK(is(6, 20, Kind::pedal, 127));
    CHECK(is(7, 30, Kind::noteOn, 62));
}

TEST_CASE("Arp router: All Notes Off with nothing held and the pedal up changes nothing",
          "[dsp][sequencing][arp-router][all-notes-off]")
{
    Library router{1};
    router.setSwitchAtReset(false);
    router.prepare(48000.0);
    const auto r = route(router, 64, {allOffIn(0), allOffIn(10), keyIn(20, 60, true, 0)});
    REQUIRE(r.events.size() == 1);
    CHECK((r.events[0].offset == 20 && r.events[0].kind == Kind::noteOn));
}
