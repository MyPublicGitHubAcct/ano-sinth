// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The candidates for the arpeggiator's way into the voices, measured (M1.6
// task 5, stage 1; docs/dsp/arpeggiator-voices.md). Hidden: run with
//   build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[arp-voices-report]"
// Prints Markdown tables:
//
// 1. played notes: Polyphony's steals at Gate 100%, and which onsets glide
//    under Normal and Slide, mono and poly (the 303 tutorial's patch);
// 2. the switch turned on with keys held: the first note's delay, Step
//    Velocity, the notes after the switch;
// 3. the switch turned off: what sounds after it, a key pressed again cut
//    short, hanging notes;
// 4. the hold pedal: steps after the keys go up, voices, steals;
// 5. a note still open at the next onset: random internal-clock patches, and
//    external clocks that jitter, speed up, slow down and step, with and
//    without the guard, and what Mono Legato makes of an overlap;
// 6. the events in a host block, against a bound.

#include "arp_voice_candidates.hpp"

#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/math/random.hpp>
#include <anoesis/dsp/sequencing/arp_clock.hpp>
#include <anoesis/dsp/sequencing/arp_modes.hpp>
#include <anoesis/dsp/sequencing/arp_steps.hpp>
#include <anoesis/dsp/sequencing/arpeggiator.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <span>
#include <sstream>
#include <string>
#include <vector>

namespace
{

using namespace anoesis::test::arp_voice;

constexpr std::uint64_t stepLength = 6000; // 1/16 at 120 BPM, 48 kHz
constexpr std::uint64_t never = std::numeric_limits<std::uint64_t>::max();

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

std::uint64_t uniform(dsp::Random& r, std::uint64_t from, std::uint64_t to)
{
    return from + (r.nextUint32() % (to - from));
}

std::string fixed(double v, int digits = 1)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

std::string percent(std::size_t part, std::size_t whole)
{
    return fixed(whole == 0 ? 0.0 : 100.0 * static_cast<double>(part) / static_cast<double>(whole)) + "%";
}

const char* name(SwitchOn r)
{
    switch (r)
    {
    case SwitchOn::join:
        return "join the running clock";
    case SwitchOn::restart:
        return "restart at the switch";
    case SwitchOn::waitForKey:
        return "wait for a key after silence";
    }
    return "";
}

const char* name(SwitchOff r)
{
    switch (r)
    {
    case SwitchOff::releaseWaitKey:
        return "release; keys when pressed";
    case SwitchOff::releaseKeysSound:
        return "release; keys sound now";
    case SwitchOff::gatesWaitKey:
        return "end at gates; keys when pressed";
    }
    return "";
}

const char* name(PedalRule r)
{
    switch (r)
    {
    case PedalRule::input:
        return "input (a latch)";
    case PedalRule::output:
        return "output (sustain)";
    case PedalRule::ignored:
        return "ignored";
    }
    return "";
}

/// Per key, the note-ons that come while another note on the key is open,
/// and by how many samples each such note was cut short: the allocator's
/// next note-off on the key ends it, before its own.
struct Overlaps
{
    std::size_t notes = 0;
    std::size_t overlaps = 0;
    double shortened = 0.0; ///< mean fraction of the overlapping note's own length lost
    bool twoOpen = false;
};

Overlaps overlapsOf(const std::vector<Timed>& events)
{
    Overlaps o;
    // Pair each on with its own off (first in, first out), and find where
    // the allocator ended it: the first off on the key after it.
    std::vector<std::array<std::uint64_t, 3>> notes; // on, own off, allocator's end
    std::array<std::vector<std::size_t>, 128> open{};
    for (const auto& e : events)
    {
        const auto k = static_cast<std::size_t>(std::clamp(e.event.value, 0, 127));
        if (e.event.kind == dsp::VoiceEventKind::noteOn)
        {
            if (!open[k].empty())
            {
                ++o.overlaps;
                o.twoOpen = true;
            }
            open[k].push_back(notes.size());
            notes.push_back({e.at, never, never});
            ++o.notes;
        }
        else if (e.event.kind == dsp::VoiceEventKind::noteOff && !open[k].empty())
        {
            // The allocator's end for every open note on the key.
            for (const auto i : open[k])
            {
                if (notes[i][2] == never)
                {
                    notes[i][2] = e.at;
                }
            }
            notes[open[k].front()][1] = e.at;
            open[k].erase(open[k].begin());
        }
    }
    double lost = 0.0;
    std::size_t counted = 0;
    for (const auto& n : notes)
    {
        if (n[1] != never && n[2] < n[1] && n[1] > n[0])
        {
            lost += static_cast<double>(n[1] - n[2]) / static_cast<double>(n[1] - n[0]);
            ++counted;
        }
    }
    o.shortened = counted == 0 ? 0.0 : lost / static_cast<double>(counted);
    return o;
}

// --- 1. Played notes ---

void playedNotes()
{
    std::cout << "\n## 1. Played notes\n\n### Polyphony at Gate 100% (Up over C3 E3 G3, 10 steps, release 0.3 s)\n\n"
                 "| Polyphony | note-ons | steals | most voices busy |\n|---:|---:|---:|---:|\n";
    for (const std::size_t poly : {std::size_t{1}, std::size_t{2}, std::size_t{4}, std::size_t{16}})
    {
        auto spec = specFor(60000);
        spec.audio = true;
        spec.clock.gate = 1.0;
        spec.pad.release = 0.3f;
        spec.polyphony = poly;
        const auto r = render(spec, chordAt(0, 59000));
        std::cout << "| " << poly << " | " << noteOns(r.events).size() << " | " << r.steals << " | "
                  << *std::ranges::max_element(r.busy) << " |\n";
    }

    std::cout << "\n### Which onsets glide (the 303 tutorial's patch: Step, one key held, holds on steps 2 and 5 of "
                 "8, Gate 50%, Portamento 20 ms)\n\n"
                 "A note glides if, 24 samples after its onset, its voice's pitch is more than 0.05 semitone from its "
                 "key.\n\n| Voicing | Portamento | tied-into onsets that glide | other onsets that glide |\n"
                 "|---|---|---:|---:|\n";
    for (const bool mono : {true, false})
    {
        for (const auto mode : {dsp::PortamentoMode::normal, dsp::PortamentoMode::slide})
        {
            auto spec = specFor(16 * stepLength);
            spec.audio = true;
            spec.hostBlock = 1;
            spec.tracePitch = true;
            spec.pattern.mode = seq::ArpMode::step;
            spec.pattern.wrap = 8;
            spec.pattern.transpose = {0, 7, 12, 5, 3, 10, 0, 7, 0, 0, 0, 0, 0, 0, 0, 0};
            spec.steps.steps[1].hold = true;
            spec.steps.steps[4].hold = true;
            spec.monoLegato = mono;
            spec.portamentoSeconds = 0.02f;
            spec.portamentoMode = mode;
            const auto r = render(spec, {press(0, 48), lift((16 * stepLength) - 10, 48)});
            const auto ons = noteOns(r.events);
            std::size_t tied = 0;
            std::size_t tiedGlide = 0;
            std::size_t other = 0;
            std::size_t otherGlide = 0;
            for (std::size_t i = 1; i < ons.size(); ++i)
            {
                const bool glides = r.glide[ons[i].at + 24] > 0.05f;
                const bool tiedInto = (i % 8) == 2 || (i % 8) == 5;
                (tiedInto ? tied : other) += 1;
                (tiedInto ? tiedGlide : otherGlide) += glides ? 1 : 0;
            }
            std::cout << "| " << (mono ? "Mono Legato" : "poly") << " | "
                      << (mode == dsp::PortamentoMode::normal ? "Normal" : "Slide") << " | " << tiedGlide << " of "
                      << tied << " | " << otherGlide << " of " << other << " |\n";
        }
    }
}

// --- 2. The switch on ---

void switchOn()
{
    std::cout << "\n## 2. The switch turned on with C3 E3 G3 held (arpeggiator off before)\n\n"
                 "500 renders, the switch uniform over steps 1-5 after the press (Up, Gate 50%). The dry chord ends at "
                 "the switch in every rule. Delay: from the switch to the first arpeggiated note.\n\n"
                 "| Rule | first note: mean delay | max delay | on the first key's grid | Step Velocity as "
                 "without the switch | notes in the 4 steps after |\n|---|---:|---:|---:|---:|---:|\n";
    for (const auto rule : {SwitchOn::join, SwitchOn::restart, SwitchOn::waitForKey})
    {
        dsp::Random random{0xA17};
        double delay = 0.0;
        std::uint64_t worst = 0;
        std::size_t played = 0;
        std::size_t onGrid = 0;
        std::size_t sameSource = 0;
        std::size_t notes = 0;
        constexpr std::size_t runs = 500;
        for (std::size_t run = 0; run < runs; ++run)
        {
            const auto at = uniform(random, 1000 + stepLength, 1000 + (5 * stepLength));
            auto script = chordAt(1000, 1000 + (12 * stepLength));
            auto spec = specFor(14 * stepLength, false);
            spec.router.on = rule;
            const auto before = render(spec, script);
            script.push_back(switchAt(at, true));
            const auto r = render(spec, script);
            const auto first = firstAtOrAfter(r.events, at, dsp::VoiceEventKind::noteOn);
            if (first != never && first < at + (4 * stepLength))
            {
                delay += static_cast<double>(first - at);
                worst = std::max(worst, first - at);
                ++played;
                onGrid += ((first - 1000) % stepLength) == 0 ? 1 : 0;
            }
            for (const auto& e : r.events)
            {
                notes +=
                    (e.at >= at && e.at < at + (4 * stepLength) && e.event.kind == dsp::VoiceEventKind::noteOn) ? 1 : 0;
            }
            sameSource += sameLevels(before.levels, r.levels) ? 1U : 0U;
        }
        std::cout << "| " << name(rule) << " | "
                  << (played == 0 ? std::string{"none while held"} : fixed(delay / static_cast<double>(played), 0))
                  << " | " << (played == 0 ? std::string{"-"} : std::to_string(worst)) << " | "
                  << (played == 0 ? std::string{"-"} : percent(onGrid, played)) << " | " << percent(sameSource, runs)
                  << " | " << fixed(static_cast<double>(notes) / runs, 2) << " |\n";
    }
}

// --- 3. The switch off ---

void switchOff()
{
    std::cout << "\n## 3. The switch turned off mid-sequence (Up over C3 E3 G3, holds on step 3, Step+Key)\n\n"
                 "500 renders: the switch uniform over steps 1-5; one of the three keys lifted 50 samples after it "
                 "and pressed again 0-6000 samples later. Sounding: an arpeggiated note's samples after the switch.\n\n"
                 "| Rule | arpeggiated sound after the switch (mean samples) | dry sound at the switch | a key pressed "
                 "again cut short | notes left open | voices busy at the end |\n|---|---:|---:|---:|---:|---:|\n";
    for (const auto rule : {SwitchOff::releaseWaitKey, SwitchOff::releaseKeysSound, SwitchOff::gatesWaitKey})
    {
        dsp::Random random{0xB0F};
        double tail = 0.0;
        std::size_t drySound = 0;
        std::size_t cut = 0;
        int open = 0;
        std::size_t busy = 0;
        constexpr std::size_t runs = 500;
        for (std::size_t run = 0; run < runs; ++run)
        {
            const auto at = uniform(random, stepLength, 5 * stepLength);
            const int key = std::array{48, 52, 55}[random.nextUint32() % 3];
            const auto again = at + 50 + uniform(random, 1, 6000);
            auto script = chordAt(0, 8 * stepLength);
            script.push_back(switchAt(at, false));
            script.push_back(lift(at + 50, key));
            script.push_back(press(again, key, 77));
            auto spec = specFor(12 * stepLength);
            spec.audio = true;
            spec.pad.release = 0.01f;
            spec.steps.velocity = seq::VelocityMode::stepKey;
            spec.steps.steps[2].hold = true;
            spec.router.off = rule;
            const auto r = render(spec, script);
            // The arpeggiated notes' last end after the switch, without the
            // key pressed again (every arpeggiated note ends within a step).
            auto plain = chordAt(0, 8 * stepLength);
            plain.push_back(switchAt(at, false));
            const auto p = render(spec, plain);
            std::uint64_t lastEnd = at;
            for (const auto& e : p.events)
            {
                if (e.at >= at && e.at <= at + stepLength && e.event.kind == dsp::VoiceEventKind::noteOff)
                {
                    lastEnd = std::max(lastEnd, e.at);
                }
            }
            tail += static_cast<double>(lastEnd - at);
            drySound += std::ranges::any_of(r.events, [&](const Timed& e)
                                            { return e.at == at && e.event.kind == dsp::VoiceEventKind::noteOn; })
                            ? 1U
                            : 0U;
            cut += r.counts.dryCuts > 0 ? 1 : 0;
            open += openNotes(r.events);
            busy += r.busyAtEnd;
        }
        std::cout << "| " << name(rule) << " | " << fixed(tail / runs, 0) << " | " << percent(drySound, runs) << " | "
                  << percent(cut, runs) << " | " << open << " | " << busy << " |\n";
    }
}

// --- 4. The pedal ---

void pedal()
{
    std::cout
        << "\n## 4. The hold pedal (Up over C3 E3 G3; pedal down at 0.5 steps, keys up at step 10, pedal up at "
           "step 14; release 10 ms)\n\n| Rule | Polyphony | steps after the keys go up | most voices busy | "
           "steals | pedal events to the allocator | voices busy at the end |\n|---|---:|---:|---:|---:|---:|---:|\n";
    for (const auto rule : {PedalRule::input, PedalRule::output, PedalRule::ignored})
    {
        for (const std::size_t poly : {std::size_t{16}, std::size_t{4}})
        {
            auto script = chordAt(0, 10 * stepLength);
            script.push_back(pedalAt(3000, true));
            script.push_back(pedalAt(14 * stepLength, false));
            auto spec = specFor(20 * stepLength);
            spec.audio = true;
            spec.pad.release = 0.01f;
            spec.polyphony = poly;
            spec.router.pedal = rule;
            const auto r = render(spec, script);
            const auto after = std::ranges::count_if(
                r.events,
                [](const Timed& e) { return e.at >= 10 * stepLength && e.event.kind == dsp::VoiceEventKind::noteOn; });
            const auto pedals = std::ranges::count_if(r.events, [](const Timed& e)
                                                      { return e.event.kind == dsp::VoiceEventKind::pedal; });
            std::cout << "| " << name(rule) << " | " << poly << " | " << after << " | "
                      << *std::ranges::max_element(r.busy) << " | " << r.steals << " | " << pedals << " | "
                      << r.busyAtEnd << " |\n";
        }
    }
    // The latch with the arpeggiator off: only Step Velocity hears it.
    const std::vector<ScriptIn> script{
        pedalAt(0, true), press(100, 48), lift(2000, 48), press(9000, 52), lift(20000, 52), pedalAt(30000, false),
    };
    auto spec = specFor(40000, false);
    spec.router.latchWhileOff = true;
    const auto latched = render(spec, script);
    spec.router.latchWhileOff = false;
    const auto unlatched = render(spec, script);
    const auto firstRise = [](const std::vector<TimedLevel>& levels, std::uint64_t after)
    {
        for (const auto& l : levels)
        {
            if (l.at >= after && l.level > 0.0f)
            {
                return l.at;
            }
        }
        return never;
    };
    std::cout << "\nWith the arpeggiator off (C3 pressed and released under the pedal, E3 pressed at 9000): the "
                 "allocator's events are "
              << (sameEvents(latched.events, unlatched.events) ? "the same" : "different")
              << " either way; Step Velocity's first step after E3 is at " << firstRise(latched.levels, 9000)
              << " with the latch (C3's sequence going on) and " << firstRise(unlatched.levels, 9000)
              << " without it (restarted at E3).\n";
}

// --- 5. The same key twice ---

std::vector<std::uint64_t> ticksOf(dsp::Random& random, int kind, std::size_t count)
{
    std::vector<std::uint64_t> t;
    double at = 1000.0;
    double interval = 6000.0;
    for (std::size_t i = 0; i < count; ++i)
    {
        t.push_back(static_cast<std::uint64_t>(std::llround(at)));
        switch (kind)
        {
        case 0: // steady
            break;
        case 1: // jitter +-10%
            at += interval * (1.0 + (0.1 * static_cast<double>(random.nextBipolar())));
            continue;
        case 2: // speeding up: 120 to 240 BPM over the ticks
            interval = 6000.0 / (1.0 + (static_cast<double>(i) / static_cast<double>(count)));
            break;
        case 3: // slowing down: 240 to 120 BPM
            interval = 3000.0 * (1.0 + (static_cast<double>(i) / static_cast<double>(count)));
            break;
        default:
            break;
        }
        at += interval;
    }
    return t;
}

void sameKey()
{
    std::cout << "\n## 5. A note still open at the next onset\n\n### The internal clock, random patches\n\n";
    for (const bool holds : {true, false})
    {
        dsp::Random random{holds ? 0x5A3EU : 0x5A3FU};
        std::size_t overlaps = 0;
        std::size_t overruns = 0;
        std::size_t notes = 0;
        constexpr std::array modes{
            seq::ArpMode::up,      seq::ArpMode::upDown2, seq::ArpMode::random,
            seq::ArpMode::ordered, seq::ArpMode::step,    seq::ArpMode::chord,
        };
        for (std::size_t run = 0; run < 400; ++run)
        {
            auto spec = specFor(40 * stepLength);
            spec.pattern.mode = modes[random.nextUint32() % modes.size()];
            spec.pattern.octaves = 1 + (random.nextUint32() % 4);
            spec.pattern.wrap = random.nextUint32() % 17;
            spec.clock.gate = static_cast<double>(random.nextUint32() % 10001) / 10000.0;
            spec.clock.swing = static_cast<double>(random.nextUint32() % 201);
            spec.steps.velocity = static_cast<seq::VelocityMode>(random.nextUint32() % seq::velocityModeCount);
            for (auto& st : spec.steps.steps)
            {
                st.hold = holds && (random.nextUint32() % 4) == 0;
                st.velocity = (random.nextUint32() % 6) == 0 ? 0 : 1 + static_cast<int>(random.nextUint32() % 127);
            }
            for (auto& t : spec.pattern.transpose)
            {
                t = static_cast<int>(random.nextUint32() % 25) - 12;
            }
            std::vector<ScriptIn> script;
            for (int k = 0; k < 4; ++k)
            {
                const int key = 40 + static_cast<int>(random.nextUint32() % 30);
                const auto on = uniform(random, 0, 20 * stepLength);
                script.push_back(press(on, key, 1 + static_cast<int>(random.nextUint32() % 127)));
                script.push_back(lift(uniform(random, on + 1, 39 * stepLength), key));
            }
            const auto r = render(spec, script);
            overlaps += r.counts.overlaps;
            overruns += r.counts.overruns;
            notes += noteOns(r.events).size();
        }
        std::cout << "- 400 patches " << (holds ? "with" : "without")
                  << " holds (random Mode, Octave, Wrap, Gate 0-100%, Swing 0-200, velocity mode, rests, transposes; "
                     "four keys pressed and released at random): "
                  << notes << " notes, " << overlaps << " started on a key whose note was open"
                  << (holds ? "" : ", " + std::to_string(overruns) + " open at the next onset untied") << ".\n";
    }

    std::cout << "\n### A key after silence while the last note rings (Up, Gate 50%: C3 pressed at 0 and lifted at "
                 "100, its note ending at 3000; E3 pressed at d)\n\n"
                 "| d | Voicing (Normal, 20 ms) | as is: C3 open at E3's onset | E3 glides | ended at the onset: E3 "
                 "glides |\n|---:|---|---:|---:|---:|\n";
    for (const std::uint64_t d : {std::uint64_t{500}, std::uint64_t{1500}, std::uint64_t{2900}, std::uint64_t{3100}})
    {
        for (const bool mono : {true, false})
        {
            auto spec = specFor(12000);
            spec.audio = true;
            spec.hostBlock = 1;
            spec.tracePitch = true;
            spec.monoLegato = mono;
            spec.portamentoSeconds = 0.02f;
            const std::vector<ScriptIn> script{press(0, 48), lift(100, 48), press(d, 52), lift(d + 1000, 52)};
            const auto r = render(spec, script);
            spec.router.overrun = Overrun::nextOnset;
            const auto e = render(spec, script);
            std::cout << "| " << d << " | " << (mono ? "Mono Legato" : "poly") << " | "
                      << (r.counts.overruns > 0 ? "yes" : "no") << " | " << (r.glide[d + 24] > 0.05f ? "yes" : "no")
                      << " | " << (e.glide[d + 24] > 0.05f ? "yes" : "no") << " |\n";
        }
    }

    std::cout << "\n### External clocks (64 ticks; Up, no holds)\n\n"
                 "Open at the next tick: notes whose end, Gate × the last interval, falls after the next tick. On "
                 "the same key the allocator's next note-off ends both notes, and the column after gives the share "
                 "of the new note's own length lost. Under the guard (each such note ended at the tick) none is "
                 "left.\n\n"
                 "| Ticks | keys | Gate | notes | open at the next tick | of them, its own key started again | "
                 "length lost (mean) | with the guard: open at a tick |\n|---|---|---:|---:|---:|---:|---:|---:|\n";
    constexpr std::array kinds{
        "steady",
        "jittered ±10%",
        "speeding up 120→240 BPM",
        "slowing down 240→120 BPM",
        "a step 120→240 BPM at tick 32",
    };
    const auto ticksFor = [](int kind)
    {
        dsp::Random random{0xC10C};
        if (kind == 4)
        {
            std::vector<std::uint64_t> t;
            std::uint64_t at = 1000;
            for (std::size_t i = 0; i < 64; ++i)
            {
                t.push_back(at);
                at += i < 32 ? 6000 : 3000;
            }
            return t;
        }
        return ticksOf(random, kind, 64);
    };
    for (int kind = 0; kind < 5; ++kind)
    {
        for (const bool chord : {false, true})
        {
            for (const double gate : {0.5, 0.9})
            {
                auto spec = specFor(400000);
                spec.clock.source = seq::ArpTimeSource::external;
                spec.clock.gate = gate;
                spec.ticks = ticksFor(kind);
                const auto script =
                    chord ? chordAt(500, 390000) : std::vector<ScriptIn>{press(500, 48), lift(390000, 48)};
                const auto r = render(spec, script);
                const auto o = overlapsOf(r.events);
                spec.router.overrun = Overrun::nextOnset;
                const auto g = render(spec, script);
                std::cout << "| " << kinds[static_cast<std::size_t>(kind)] << " | " << (chord ? "C3 E3 G3" : "C3")
                          << " | " << fixed(gate * 100.0, 0) << "% | " << o.notes << " | " << r.counts.overruns << " | "
                          << o.overlaps << " | " << fixed(o.shortened * 100.0) << "% | "
                          << (g.counts.overruns - g.counts.retriggers) << " |\n";
            }
        }
    }

    std::cout << "\n### What Mono Legato makes of it (C3 E3 G3, Gate 90%, Normal portamento 20 ms)\n\n"
                 "| Ticks | rule | notes | notes that glide (a legato overlap) |\n|---|---|---:|---:|\n";
    for (int kind = 0; kind < 5; ++kind)
    {
        for (const auto rule : {Overrun::asIs, Overrun::nextOnset})
        {
            auto spec = specFor(std::size_t{64} * 6000);
            spec.audio = true;
            spec.hostBlock = 1;
            spec.tracePitch = true;
            spec.monoLegato = true;
            spec.portamentoSeconds = 0.02f;
            spec.clock.source = seq::ArpTimeSource::external;
            spec.clock.gate = 0.9;
            spec.ticks = ticksFor(kind);
            spec.router.overrun = rule;
            const auto r = render(spec, chordAt(500, spec.length - 1000));
            const auto ons = noteOns(r.events);
            std::size_t glides = 0;
            for (const auto& on : ons)
            {
                glides += (on.at + 24 < r.glide.size() && r.glide[on.at + 24] > 0.05f) ? 1U : 0U;
            }
            std::cout << "| " << kinds[static_cast<std::size_t>(kind)] << " | "
                      << (rule == Overrun::asIs ? "as is" : "ended at the tick") << " | " << ons.size() << " | "
                      << glides << " |\n";
        }
    }
}

// --- 6. The events in a block ---

void budget()
{
    std::cout << "\n## 6. Voice events in one host block (the library's arpeggiator, Gate 50%)\n\n"
                 "Bound: each note is one on and one off, so a block holds at most 2 × (notes a step) × (steps "
                 "starting in it) + the notes sounding at its start (at most 256). Steps starting in a block of n "
                 "samples: at most ⌈n / L_min⌉ + 1, with L_min the shortest step (half a step under Swing 200).\n\n"
                 "| Keys | Mode | Time | BPM | step (samples) | block | most events in a block | bound |\n"
                 "|---:|---|---|---:|---:|---:|---:|---:|\n";
    struct Case
    {
        int keys = 0;
        seq::ArpMode mode = seq::ArpMode::up;
        dsp::NoteValue value = dsp::NoteValue::straight(1, 16);
        const char* label = "";
        double bpm = 120.0;
        double swing = 0.0;
    };
    const std::array cases{
        Case{
            .keys = 3,
            .mode = seq::ArpMode::up,
            .value = dsp::NoteValue::straight(1, 16),
            .label = "1/16",
            .bpm = 120.0,
        },
        Case{
            .keys = 10,
            .mode = seq::ArpMode::chord,
            .value = dsp::NoteValue::straight(1, 16),
            .label = "1/16",
            .bpm = 120.0,
        },
        Case{
            .keys = 10,
            .mode = seq::ArpMode::chord,
            .value = dsp::NoteValue::straight(1, 64),
            .label = "1/64",
            .bpm = 300.0,
            .swing = 200.0,
        },
        Case{
            .keys = 128,
            .mode = seq::ArpMode::chord,
            .value = dsp::NoteValue::straight(1, 64),
            .label = "1/64",
            .bpm = 300.0,
        },
        Case{
            .keys = 128,
            .mode = seq::ArpMode::chord,
            .value = dsp::NoteValue::straight(1, 64),
            .label = "1/64",
            .bpm = 999.0,
            .swing = 200.0,
        },
    };
    for (const auto& c : cases)
    {
        for (const std::size_t block : {std::size_t{512}, std::size_t{4096}})
        {
            auto arp = std::make_unique<seq::Arpeggiator>(1);
            seq::PatternSettings p;
            p.mode = c.mode;
            arp->setPattern(p);
            seq::ArpClockSettings clock;
            clock.value = c.value;
            clock.swing = c.swing;
            arp->setClock(clock);
            arp->prepare(48000.0);
            std::vector<seq::ArpKey> keys;
            keys.reserve(static_cast<std::size_t>(c.keys));
            for (int k = 0; k < c.keys; ++k)
            {
                keys.push_back({.offset = 0, .on = true, .key = c.keys == 128 ? k : 48 + (k * 3), .velocity = 100});
            }
            std::vector<dsp::VoiceEvent> out(1U << 16U);
            const std::array<seq::ArpTempo, 1> tempo{seq::ArpTempo{.offset = 0, .bpm = c.bpm}};
            std::size_t most = 0;
            for (std::size_t b = 0; b < 40; ++b)
            {
                const seq::ArpInput first{.tempo = tempo};
                const seq::ArpInput rest;
                const std::span<const seq::ArpKey> held =
                    b == 0 ? std::span<const seq::ArpKey>{keys} : std::span<const seq::ArpKey>{};
                const auto w = arp->process(block, held, b == 0 ? first : rest, out);
                most = std::max(most, w.count + w.dropped);
            }
            const double stepSamples = anoesis::dsp::noteSamples(c.value, c.bpm, 48000.0);
            const double shortest = c.swing > 0.0 ? stepSamples * (1.0 - (c.swing / 400.0)) : stepSamples;
            const auto notesPerStep = static_cast<std::size_t>(c.mode == seq::ArpMode::chord ? c.keys : 1);
            const auto steps = static_cast<std::size_t>(std::ceil(static_cast<double>(block) / shortest)) + 1;
            const auto bound = (2 * notesPerStep * steps) + std::min<std::size_t>(256, notesPerStep * 2);
            std::cout << "| " << c.keys << " | " << (c.mode == seq::ArpMode::chord ? "Chord" : "Up") << " | " << c.label
                      << (c.swing > 0.0 ? ", Swing 200" : "") << " | " << c.bpm << " | " << fixed(stepSamples, 1)
                      << " | " << block << " | " << most << " | " << bound << " |\n";
        }
    }
}

} // namespace

TEST_CASE("Arp voices: the candidates, measured", "[.][arp-voices-report]")
{
    std::cout << "# M1.6 task 5, stage 1: into the voices\n";
    playedNotes();
    switchOn();
    switchOff();
    pedal();
    sameKey();
    budget();
    SUCCEED();
}
