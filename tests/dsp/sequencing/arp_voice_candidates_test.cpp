// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Pins each stage-1 candidate for the arpeggiator's way into the voices
// (M1.6 task 5; docs/dsp/arpeggiator-voices.md): the router's pass-through
// with the arpeggiator off, the library's events with it on, the notes as
// played notes in the real VoiceAllocator, the switch's six rules, the
// pedal's three, the same-key guard, every key held, and host blocks.

#include "arp_voice_candidates.hpp"

#include <anoesis/dsp/sequencing/arp_clock.hpp>
#include <anoesis/dsp/sequencing/arp_modes.hpp>
#include <anoesis/dsp/sequencing/arp_steps.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace
{

using namespace anoesis::test::arp_voice;

constexpr std::uint64_t stepLength = 6000; // 1/16 at 120 BPM, 48 kHz

Spec specFor(std::size_t length, bool arpOn = true)
{
    Spec s;
    s.length = length;
    s.steps.enabled = arpOn;
    s.audio = false;
    return s;
}

std::vector<ScriptIn> chordAt(std::uint64_t at, std::uint64_t until)
{
    return {
        press(at, 48, 90), press(at, 52, 70), press(at, 55, 110), lift(until, 48), lift(until, 52), lift(until, 55),
    };
}

std::size_t onsAfter(const std::vector<Timed>& events, std::uint64_t t)
{
    return static_cast<std::size_t>(std::ranges::count_if(
        events, [&](const Timed& e) { return e.at >= t && e.event.kind == dsp::VoiceEventKind::noteOn; }));
}

std::size_t pedalEvents(const std::vector<Timed>& events)
{
    return static_cast<std::size_t>(
        std::ranges::count_if(events, [](const Timed& e) { return e.event.kind == dsp::VoiceEventKind::pedal; }));
}

std::size_t noteOffs(const std::vector<Timed>& events)
{
    return static_cast<std::size_t>(
        std::ranges::count_if(events, [](const Timed& e) { return e.event.kind == dsp::VoiceEventKind::noteOff; }));
}

/// Whether any key has two note-ons with no note-off between them.
bool twoOpenOnOneKey(const std::vector<Timed>& events)
{
    std::array<int, 128> open{};
    for (const auto& e : events)
    {
        const auto k = static_cast<std::size_t>(e.event.value);
        if (e.event.kind == dsp::VoiceEventKind::noteOn)
        {
            if (open[k] > 0)
            {
                return true;
            }
            ++open[k];
        }
        else if (e.event.kind == dsp::VoiceEventKind::noteOff)
        {
            open[k] = 0;
        }
    }
    return false;
}

/// A script with a chord, a re-press, the pedal and two switches.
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

} // namespace

TEST_CASE("Arp voices: with the arpeggiator off the router is the keys straight to the allocator, to the bit",
          "[dsp][sequencing][arp-voices]")
{
    for (const auto rule : {PedalRule::input, PedalRule::output, PedalRule::ignored})
    {
        for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
        {
            auto spec = specFor(24000, false);
            spec.audio = true;
            spec.hostBlock = block;
            spec.router.pedal = rule;
            spec.pad.release = 0.05f;
            const std::vector<ScriptIn> script{
                press(100, 48),       press(900, 52, 40), pedalAt(4000, true),   lift(6000, 48),
                press(7000, 48, 120), lift(9000, 52),     pedalAt(15000, false), lift(18000, 48),
            };
            const auto r = render(spec, script);
            CHECK(sameAudio(r.out, renderDirect(spec, script)));
            CHECK(r.allocations == 0);
            CHECK(r.dropped == 0);
        }
    }
}

TEST_CASE("Arp voices: with the arpeggiator on and no pedal or switch, the router sends the library's events",
          "[dsp][sequencing][arp-voices]")
{
    for (const auto mode : {seq::ArpMode::upDown, seq::ArpMode::random, seq::ArpMode::step, seq::ArpMode::chord})
    {
        for (const auto guard : {Overrun::asIs, Overrun::sameKey, Overrun::nextOnset})
        {
            for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
            {
                auto spec = specFor(96000);
                spec.hostBlock = block;
                spec.pattern.mode = mode;
                spec.pattern.octaves = 2;
                spec.pattern.wrap = 5;
                spec.pattern.transpose[2] = 7;
                spec.clock.gate = 1.0;
                spec.clock.swing = 60.0;
                spec.steps.steps[1].hold = true;
                spec.steps.steps[3].velocity = 0;
                spec.router.overrun = guard;
                std::vector<ScriptIn> script = chordAt(500, 60000);
                script.push_back(lift(30000, 52));
                script.push_back(press(31000, 59, 33));
                const auto r = render(spec, script);
                CHECK(sameEvents(r.events, libraryEvents(spec, script)));
                CHECK(r.counts.overlaps == 0);
                CHECK(r.counts.overruns == 0);
            }
        }
    }
}

TEST_CASE("Arp voices: the notes are played notes, so Polyphony steals and Mono Legato and portamento apply",
          "[dsp][sequencing][arp-voices]")
{
    SECTION("at Gate 100% with a long release, Polyphony 1 steals at every step and 16 never does")
    {
        for (const std::size_t poly : {std::size_t{1}, std::size_t{2}, std::size_t{16}})
        {
            auto spec = specFor(60000);
            spec.audio = true;
            spec.clock.gate = 1.0;
            spec.pad.release = 0.3f;
            spec.polyphony = poly;
            const auto r = render(spec, chordAt(0, 59000));
            const auto ons = noteOns(r.events).size();
            CHECK(ons == 10);
            CHECK(*std::ranges::max_element(r.busy) <= poly);
            if (poly == 1)
            {
                CHECK(r.steals == ons - 1);
            }
            if (poly == 16)
            {
                CHECK(r.steals == 0);
            }
        }
    }
    SECTION("one key in Step mode with two holds: Normal glides into the tied steps only, Slide into every step")
    {
        for (const bool mono : {true, false})
        {
            for (const auto mode : {dsp::PortamentoMode::normal, dsp::PortamentoMode::slide})
            {
                auto spec = specFor(8 * stepLength);
                spec.audio = true;
                spec.hostBlock = 1;
                spec.tracePitch = true;
                spec.pattern.mode = seq::ArpMode::step;
                spec.pattern.transpose = {0, 7, 12, 5, 3, 10, 0, 7, 0, 0, 0, 0, 0, 0, 0, 0};
                spec.steps.steps[1].hold = true;
                spec.steps.steps[4].hold = true;
                spec.monoLegato = mono;
                spec.portamentoSeconds = 0.02f;
                spec.portamentoMode = mode;
                const auto r = render(spec, {press(0, 48), lift((8 * stepLength) - 10, 48)});
                const auto ons = noteOns(r.events);
                REQUIRE(ons.size() == 8);
                for (std::size_t i = 1; i < ons.size(); ++i)
                {
                    const bool glides = r.glide[ons[i].at + 24] > 0.05f;
                    const bool tiedInto = i == 2 || i == 5;
                    CHECK(glides == (mode == dsp::PortamentoMode::slide || tiedInto));
                }
            }
        }
    }
    SECTION("each note's key is the key plus its step's transpose, at its step's velocity")
    {
        auto spec = specFor(4 * stepLength);
        spec.audio = true;
        spec.hostBlock = 1;
        spec.tracePitch = true;
        spec.monoLegato = true;
        spec.pattern.mode = seq::ArpMode::step;
        spec.pattern.transpose[1] = 7;
        spec.pattern.transpose[2] = -12;
        spec.pattern.transpose[3] = 24;
        spec.steps.velocity = seq::VelocityMode::step;
        spec.steps.steps[1].velocity = 40;
        const auto r = render(spec, {press(0, 60, 90)});
        const auto ons = noteOns(r.events);
        REQUIRE(ons.size() == 4);
        CHECK(ons[1].event.value == 67);
        CHECK(ons[2].event.value == 48);
        CHECK(ons[3].event.value == 84);
        CHECK(ons[0].event.velocity == 127);
        CHECK(ons[1].event.velocity == 40);
        CHECK(*std::ranges::max_element(r.glide) < 1e-4f); // the voice's pitch is the note's key
    }
}

TEST_CASE("Arp voices: switched on with keys held, the dry notes end, then the arpeggiator joins, restarts or waits",
          "[dsp][sequencing][arp-voices]")
{
    constexpr std::uint64_t on = 1000 + (12 * stepLength / 5); // 2.4 steps after the press
    auto script = chordAt(1000, 30000);
    script.push_back(press(40000, 48));
    script.push_back(lift(52000, 48));
    const auto quiet = specFor(60000, false);
    const auto noSwitch = render(quiet, script);
    script.push_back(switchAt(on, true));
    for (const auto rule : {SwitchOn::join, SwitchOn::restart, SwitchOn::waitForKey})
    {
        auto spec = quiet;
        spec.router.on = rule;
        const auto r = render(spec, script);
        // The three dry notes end at the switch, before anything else there.
        std::size_t offsAtSwitch = 0;
        for (const auto& e : r.events)
        {
            if (e.at == on)
            {
                CHECK(e.event.kind == dsp::VoiceEventKind::noteOff);
                ++offsAtSwitch;
                if (offsAtSwitch == 3)
                {
                    break;
                }
            }
        }
        CHECK(offsAtSwitch == 3);
        const auto first = firstAtOrAfter(r.events, on, dsp::VoiceEventKind::noteOn);
        switch (rule)
        {
        case SwitchOn::join:
            CHECK(first == 1000 + (3 * stepLength)); // the running clock's next step
            CHECK(sameLevels(r.levels, noSwitch.levels));
            break;
        case SwitchOn::restart:
            CHECK(first == on);
            CHECK(r.counts.restarts == 1);
            CHECK(r.levels.front().at == noSwitch.levels.front().at);
            CHECK_FALSE(sameLevels(r.levels, noSwitch.levels)); // Step Velocity restarted too
            break;
        case SwitchOn::waitForKey:
            CHECK(first == 40000); // the next key after silence
            CHECK(sameLevels(r.levels, noSwitch.levels));
            break;
        }
        CHECK(openNotes(r.events) == 0);
    }
}

TEST_CASE("Arp voices: a restart keeps the host's tempo; switching on under the pedal releases the dry notes",
          "[dsp][sequencing][arp-voices]")
{
    SECTION("at 100 BPM the restarted steps are 7200 samples apart")
    {
        auto spec = specFor(60000, false);
        spec.bpm = 100.0;
        spec.router.on = SwitchOn::restart;
        auto script = chordAt(1000, 50000);
        script.push_back(switchAt(15400, true));
        const auto ons = noteOns(render(spec, script).events);
        REQUIRE(ons.size() >= 6);
        CHECK(ons[3].at == 15400);
        CHECK(ons[4].at == 15400 + 7200);
    }
    SECTION("the chord sustained by the pedal ends at the switch (under every rule), and the arpeggiated notes are "
            "sustained only under output")
    {
        for (const auto rule : {PedalRule::input, PedalRule::output, PedalRule::ignored})
        {
            auto spec = specFor(20 * stepLength, false);
            spec.audio = true;
            spec.pad.release = 0.01f;
            spec.router.pedal = rule;
            const std::vector<ScriptIn> script{
                pedalAt(0, true),
                press(100, 48),
                press(100, 52),
                lift(2000, 48),
                lift(2000, 52),
                switchAt(3000, true),
                press(7000, 55),
                lift(16 * stepLength, 55),
                pedalAt(18 * stepLength, false),
            };
            const auto r = render(spec, script);
            CHECK(std::ranges::any_of(
                r.events, [](const Timed& e)
                { return e.at == 3000 && e.event.kind == dsp::VoiceEventKind::pedal && e.event.value == 0; }));
            // Before the switch the pedal sustains C3 and E3; after it at most
            // one arpeggiated note sounds at a time (from 6100 under the latch,
            // which kept C3 and E3; from G3's press at 7000 otherwise).
            CHECK(r.busy[(3000 / 512) - 1] == 2);
            CHECK(r.busy[5000 / 512] == 0); // released at 3000, silent 10 ms later
            if (rule != PedalRule::output)
            {
                CHECK(*std::ranges::max_element(std::span{r.busy}.subspan((6000 / 512) + 1)) <= 1);
            }
        }
    }
}

TEST_CASE("Arp voices: switched off, the arpeggiator's notes end now or at their gates; the keys sound now or later",
          "[dsp][sequencing][arp-voices]")
{
    constexpr std::uint64_t off = (9 * stepLength) / 4; // into step 2 (G3, gate end at 15000)
    auto script = chordAt(0, 40000);
    script.push_back(switchAt(off, false));
    script.push_back(lift(14000, 55));
    script.push_back(press(14100, 55, 64)); // G3 again, before its arpeggiated note's gate end
    for (const auto rule : {SwitchOff::releaseWaitKey, SwitchOff::releaseKeysSound, SwitchOff::gatesWaitKey})
    {
        auto spec = specFor(60000);
        spec.router.off = rule;
        const auto r = render(spec, script);
        const auto arpEnd = std::ranges::find_if(
            r.events, [](const Timed& e) { return e.event.kind == dsp::VoiceEventKind::noteOff && e.at >= 12000; });
        REQUIRE(arpEnd != r.events.end());
        CHECK(arpEnd->event.value == 55);
        const auto onsAtSwitch = static_cast<std::size_t>(std::ranges::count_if(
            r.events, [&](const Timed& e) { return e.at == off && e.event.kind == dsp::VoiceEventKind::noteOn; }));
        switch (rule)
        {
        case SwitchOff::releaseWaitKey:
            CHECK(arpEnd->at == off);
            CHECK(onsAtSwitch == 0);
            CHECK(r.counts.dryCuts == 0);
            break;
        case SwitchOff::releaseKeysSound:
            CHECK(arpEnd->at == off);
            CHECK(onsAtSwitch == 3);
            for (const auto& e : r.events)
            {
                if (e.at == off && e.event.kind == dsp::VoiceEventKind::noteOn)
                {
                    CHECK(e.event.velocity == (e.event.value == 48 ? 90 : e.event.value == 52 ? 70 : 110));
                }
            }
            CHECK(r.counts.dryCuts == 0);
            break;
        case SwitchOff::gatesWaitKey:
            CHECK(arpEnd->at == 15000); // its own gate end
            CHECK(onsAtSwitch == 0);
            CHECK(r.counts.dryCuts == 1); // ... which ends the G3 pressed again at 14100
            break;
        }
        CHECK(firstAtOrAfter(r.events, off + 1, dsp::VoiceEventKind::noteOn) == 14100);
        CHECK(openNotes(r.events) == 0);
    }
}

TEST_CASE("Arp voices: the pedal latches the input keys, sustains the output notes, or is ignored",
          "[dsp][sequencing][arp-voices]")
{
    constexpr std::uint64_t keysUp = 10 * stepLength;
    constexpr std::uint64_t pedalUp = 14 * stepLength;
    auto script = chordAt(0, keysUp);
    script.push_back(pedalAt(3000, true));
    script.push_back(pedalAt(pedalUp, false));
    for (const auto rule : {PedalRule::input, PedalRule::output, PedalRule::ignored})
    {
        auto spec = specFor(20 * stepLength);
        spec.audio = true;
        spec.pad.release = 0.01f;
        spec.router.pedal = rule;
        const auto r = render(spec, script);
        const auto busiest = *std::ranges::max_element(r.busy);
        switch (rule)
        {
        case PedalRule::input:
            CHECK(onsAfter(r.events, keysUp) == 4); // the latch plays on to the pedal
            CHECK(onsAfter(r.events, pedalUp) == 0);
            CHECK(pedalEvents(r.events) == 0);
            CHECK(busiest <= 2);
            break;
        case PedalRule::output:
            CHECK(onsAfter(r.events, keysUp) == 0);
            CHECK(pedalEvents(r.events) == 2);
            CHECK(busiest == 9); // every step's note under the pedal sustained, a new voice each
            break;
        case PedalRule::ignored:
            CHECK(onsAfter(r.events, keysUp) == 0);
            CHECK(pedalEvents(r.events) == 0);
            CHECK(busiest <= 2);
            break;
        }
        CHECK(r.busyAtEnd == 0);
        CHECK(openNotes(r.events) == 0);
    }
}

TEST_CASE("Arp voices: the pedal's latch with the arpeggiator off moves only Step Velocity",
          "[dsp][sequencing][arp-voices]")
{
    // C3 under the pedal, released; E3 pressed later: with the latch the set
    // never empties, so E3 doesn't restart Step Velocity's sequence.
    const std::vector<ScriptIn> script{
        pedalAt(0, true), press(100, 48), lift(2000, 48), press(9000, 52), lift(20000, 52), pedalAt(30000, false),
    };
    auto spec = specFor(40000, false);
    spec.router.latchWhileOff = true;
    const auto latched = render(spec, script);
    spec.router.latchWhileOff = false;
    const auto unlatched = render(spec, script);
    CHECK(sameEvents(latched.events, unlatched.events)); // the allocator sees the same
    CHECK_FALSE(sameLevels(latched.levels, unlatched.levels));
}

TEST_CASE("Arp voices: an external clock that speeds up leaves notes open at the next tick; the rules end them",
          "[dsp][sequencing][arp-voices]")
{
    auto spec = specFor(40000);
    spec.clock.source = seq::ArpTimeSource::external;
    spec.clock.gate = 0.9;
    spec.ticks = {1000, 7000, 13000, 16000, 19000, 21000, 23000, 25000};
    SECTION("one key: started again while open")
    {
        const std::vector<ScriptIn> script{press(500, 48), lift(30000, 48)};
        const auto asIs = render(spec, script);
        CHECK(asIs.counts.overlaps > 0);
        CHECK(asIs.counts.overruns == asIs.counts.overlaps);
        CHECK(twoOpenOnOneKey(asIs.events)); // the allocator's next note-off ends both
        for (const auto rule : {Overrun::sameKey, Overrun::nextOnset})
        {
            spec.router.overrun = rule;
            const auto guarded = render(spec, script);
            CHECK(guarded.counts.retriggers == asIs.counts.overlaps);
            CHECK_FALSE(twoOpenOnOneKey(guarded.events));
            CHECK(noteOns(guarded.events).size() == noteOns(asIs.events).size());
            CHECK(noteOffs(guarded.events) == noteOns(guarded.events).size()); // each note ends once
            CHECK(openNotes(guarded.events) == 0);
        }
    }
    SECTION("three keys: an untied note overlaps the next, which Mono Legato would take as a tie")
    {
        const auto script = chordAt(500, 30000);
        const auto asIs = render(spec, script);
        CHECK(asIs.counts.overlaps == 0);
        CHECK(asIs.counts.overruns > 0);
        spec.router.overrun = Overrun::sameKey;
        CHECK(render(spec, script).counts.retriggers == 0);
        spec.router.overrun = Overrun::nextOnset;
        const auto ended = render(spec, script);
        CHECK(ended.counts.retriggers == asIs.counts.overruns);
        CHECK(noteOffs(ended.events) == noteOns(ended.events).size()); // each note ends once
        // Every note-on now finds no other arpeggiated note open.
        std::size_t open = 0;
        for (const auto& e : ended.events)
        {
            if (e.event.kind == dsp::VoiceEventKind::noteOn)
            {
                CHECK(open == 0);
                ++open;
            }
            else if (e.event.kind == dsp::VoiceEventKind::noteOff && open > 0)
            {
                --open;
            }
        }
    }
}

TEST_CASE("Arp voices: a key after silence starts a sequence while the last one's note rings; the rule ends it",
          "[dsp][sequencing][arp-voices]")
{
    // C3's note ends at its gate (3000), after its key went up at 100; E3 at
    // 1000 starts a new sequence while it still sounds.
    const std::vector<ScriptIn> script{press(0, 48), lift(100, 48), press(1000, 52), lift(2000, 52)};
    for (const bool mono : {false, true})
    {
        auto spec = specFor(12000);
        spec.audio = true;
        spec.hostBlock = 1;
        spec.tracePitch = true;
        spec.monoLegato = mono;
        spec.portamentoSeconds = 0.02f;
        const auto asIs = render(spec, script);
        CHECK(asIs.counts.overruns == 1);
        const auto ons = noteOns(asIs.events);
        REQUIRE(ons.size() == 2);
        CHECK(ons[1].at == 1000);
        CHECK(firstAtOrAfter(asIs.events, 1, dsp::VoiceEventKind::noteOff) == 3000);
        CHECK((asIs.glide[1024] > 0.05f) == true); // Normal glides: another note is held (mono: legato)
        spec.router.overrun = Overrun::nextOnset;
        const auto ended = render(spec, script);
        CHECK(firstAtOrAfter(ended.events, 1, dsp::VoiceEventKind::noteOff) == 1000);
        CHECK(ended.glide[1024] < 1e-4f);
    }
}

TEST_CASE("Arp voices: the same key after silence while its last note rings loses the new note at the old end",
          "[dsp][sequencing][arp-voices]")
{
    const std::vector<ScriptIn> script{press(0, 48), lift(100, 48), press(1000, 48), lift(5000, 48)};
    auto spec = specFor(12000);
    const auto asIs = render(spec, script);
    CHECK(asIs.counts.overlaps == 1);
    CHECK(twoOpenOnOneKey(asIs.events)); // the old note's end at 3000 releases the new one too
    spec.router.overrun = Overrun::nextOnset;
    const auto ended = render(spec, script);
    CHECK_FALSE(twoOpenOnOneKey(ended.events));
    CHECK(firstAtOrAfter(ended.events, 1, dsp::VoiceEventKind::noteOff) == 1000);
    CHECK(noteOffs(ended.events) == noteOns(ended.events).size());
}

TEST_CASE("Arp voices: with every key held, Up plays all 128", "[dsp][sequencing][arp-voices]")
{
    auto spec = specFor(std::size_t{130} * 48);
    spec.clock.source = seq::ArpTimeSource::milliseconds;
    spec.clock.milliseconds = 1.0; // 48 samples a step
    std::vector<ScriptIn> script;
    script.reserve(128);
    for (int k = 0; k < 128; ++k)
    {
        script.push_back(press(0, k, 1 + (k % 127)));
    }
    const auto r = render(spec, script);
    const auto ons = noteOns(r.events);
    REQUIRE(ons.size() >= 128);
    for (std::size_t i = 0; i < 128; ++i)
    {
        CHECK(ons[i].event.value == static_cast<int>(i));
    }
    CHECK(r.dropped == 0);
}

TEST_CASE("Arp voices: every candidate renders the same at host blocks 1/37/4096, and nothing allocates",
          "[dsp][sequencing][arp-voices]")
{
    const auto script = busyScript();
    for (const auto on : {SwitchOn::join, SwitchOn::restart, SwitchOn::waitForKey})
    {
        for (const auto off : {SwitchOff::releaseWaitKey, SwitchOff::releaseKeysSound, SwitchOff::gatesWaitKey})
        {
            for (const auto rule : {PedalRule::input, PedalRule::output, PedalRule::ignored})
            {
                auto spec = specFor(96000);
                spec.audio = true;
                spec.router = {.on = on, .off = off, .pedal = rule, .overrun = Overrun::nextOnset};
                spec.hostBlock = 4096;
                const auto reference = render(spec, script);
                CHECK(reference.allocations == 0);
                CHECK(reference.busyAtEnd == 0);
                for (const std::size_t block : {std::size_t{1}, std::size_t{37}})
                {
                    spec.hostBlock = block;
                    spec.audio = block == 37; // the audio at one block size: the events carry it
                    const auto r = render(spec, script);
                    CHECK(sameEvents(r.events, reference.events));
                    CHECK(sameLevels(r.levels, reference.levels));
                    if (spec.audio)
                    {
                        CHECK(sameAudio(r.out, reference.out));
                    }
                    CHECK(r.allocations == 0);
                }
            }
        }
    }
}
