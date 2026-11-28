// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The arpeggiator clock's stage-1 candidates (M1.6 task 3; docs/dsp/
// arpeggiator-clock.md): what each one does, pinned against exact integer
// oracles, through the library's Pattern and the real VoiceAllocator. The
// deliberate breaks (a rounded length added, the floor, the increment
// rounded down, a gate added, the even steps swung) are settings here, and
// each must be caught by the oracle that the candidates pass.

#include "arp_clock_candidates.hpp"

#include "../oscillators/oscillator_support.hpp"

#include <anoesis/dsp/math/random.hpp>
#include <anoesis/dsp/oscillators/oscillator_slot.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <vector>

namespace
{

using namespace anoesis::test::arp_clock;
using anoesis::test::bitIdentical;
using anoesis::test::arp_pattern::chordOff;
using anoesis::test::arp_pattern::chordOn;
using anoesis::test::arp_pattern::lift;
using anoesis::test::arp_pattern::press;
using anoesis::test::arp_pattern::ScriptKey;
using anoesis::test::arp_pattern::sortScript;
using Catch::Matchers::WithinULP;

constexpr int c3 = 48;
constexpr int e3 = 52;
constexpr int g3 = 55;
constexpr int c4 = 60;

/// Task 2's busy script: a chord, a key added and one released, silence, a
/// loose chord, and a quantised chord change (76000 samples).
std::vector<ScriptKey> busyScript()
{
    std::vector<ScriptKey> s;
    anoesis::test::arp_pattern::append(s, chordOn(1000, {c3, e3, g3}));
    s.push_back(press(20500, c4));
    s.push_back(lift(31000, e3));
    anoesis::test::arp_pattern::append(s, chordOff(44000, {c3, g3, c4}));
    s.push_back(press(50000, g3));
    s.push_back(press(50120, c3));
    s.push_back(press(50250, e3));
    anoesis::test::arp_pattern::append(s, chordOff(62000, {g3, c3, e3}));
    anoesis::test::arp_pattern::append(s, chordOn(62000, {c4, e3}));
    anoesis::test::arp_pattern::append(s, chordOff(75000, {c4, e3}));
    sortScript(s);
    return s;
}

/// One key held from sample 0 for `length` samples.
std::vector<ScriptKey> heldKey(std::uint64_t length, int key = c3)
{
    return {press(0, key), lift(length, key)};
}

RenderSpec specAt(double bpm, double fs, std::size_t length)
{
    RenderSpec r;
    r.sampleRate = fs;
    r.length = length;
    r.host = {.from = bpm, .to = bpm, .sampleRate = fs};
    r.audio = false;
    r.logCapacity = 8192;
    return r;
}

/// ceil(a / b) for the oracles, in 64 bits (a stays far below 2^63 here).
constexpr std::uint64_t ceilDiv(std::uint64_t a, std::uint64_t b)
{
    return (a + b - 1) / b;
}

std::vector<std::uint64_t> onsets(const NoteLog& log)
{
    std::vector<std::uint64_t> out;
    out.reserve(log.notes.size());
    for (const auto& n : log.notes)
    {
        out.push_back(n.on);
    }
    return out;
}

} // namespace

TEST_CASE("Arp clock: the 128-bit helpers are exact, and the portable division is the native one",
          "[dsp][sequencing][arp-clock]")
{
    anoesis::dsp::Random rng{11};
    for (int i = 0; i < 20000; ++i)
    {
        const std::uint64_t a = (static_cast<std::uint64_t>(rng.nextUint32()) << 32U) | rng.nextUint32();
        const std::uint64_t b = (static_cast<std::uint64_t>(rng.nextUint32()) << 32U) | rng.nextUint32();
        const std::uint64_t d = std::max<std::uint64_t>(b | 1U, 2);
        const U128 x{.hi = a % d, .lo = b};
        const auto p = divModPortable(x, d);
        const auto n = divMod(x, d);
        REQUIRE(p.quotient == n.quotient);
        REQUIRE(p.remainder == n.remainder);
        // quotient x d + remainder is x again.
        REQUIRE(add(mul(p.quotient, d), {.hi = 0, .lo = p.remainder}) == x);
    }
    STATIC_CHECK(mul(0xFFFFFFFFFFFFFFFFU, 0xFFFFFFFFFFFFFFFFU) == U128{.hi = 0xFFFFFFFFFFFFFFFEU, .lo = 1});
    STATIC_CHECK(sub(U128{.hi = 1, .lo = 0}, U128{.hi = 0, .lo = 1}) == U128{.hi = 0, .lo = 0xFFFFFFFFFFFFFFFFU});
}

TEST_CASE("Arp clock: at 1/16, 120 BPM, 48 kHz, every candidate is the stand-in clock to the bit",
          "[dsp][sequencing][arp-clock]")
{
    // 6000 samples a step and 3000 a gate, exactly: the case the stand-in
    // clock was written for. Every position here is a whole sample, so the
    // increment must round up (or the ratio be exact).
    const auto script = busyScript();
    anoesis::dsp::sequencing::PatternSettings ps;
    ps.mode = anoesis::dsp::sequencing::ArpMode::upDown;
    ps.octaves = 2;
    for (const auto position : {Position::phase64, Position::exactRatio})
    {
        for (const auto rule : {TempoRule::keepPhase, TempoRule::nextStep, TempoRule::restart})
        {
            for (const auto gateTempo : {GateTempo::moves, GateTempo::fixed})
            {
                for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
                {
                    CAPTURE(static_cast<int>(position), static_cast<int>(rule), static_cast<int>(gateTempo), block);
                    auto spec = specAt(120.0, 48000.0, 76000);
                    spec.pattern = ps;
                    spec.clock.position = position;
                    spec.clock.tempoRule = rule;
                    spec.clock.gateTempo = gateTempo;
                    spec.hostBlock = block;
                    spec.audio = true;
                    spec.logCapacity = 0;
                    const auto r = renderClock(spec, script);
                    const auto standIn = anoesis::test::arp_pattern::renderLibrary(ps, script, 76000, block);
                    REQUIRE(bitIdentical(r.out, standIn.out));
                    REQUIRE(r.allocations == 0);
                    REQUIRE(r.overflow == 0);
                }
            }
        }
    }
}

TEST_CASE("Arp clock: three hours at 1/8T, 93 BPM, 44.1 kHz put every step and every gate end on its sample",
          "[dsp][sequencing][arp-clock]")
{
    // 294000/31 samples a step: a step lands exactly on a sample every 31
    // steps. 3 h is 476,280,000 samples, so 50,220 steps (k = 0..50219).
    constexpr std::uint64_t length = 476280000;
    constexpr std::uint64_t steps = 50220;
    const auto run = [&](const ClockSettings& c)
    {
        auto spec = specAt(93.0, 44100.0, length);
        spec.clock = c;
        spec.hostBlock = 4096;
        spec.logCapacity = steps + 8;
        return renderClock(spec, heldKey(length + 1)).log;
    };
    ClockSettings straight;
    straight.value = anoesis::dsp::NoteValue::triplet(1, 8);
    straight.gate = 0.5;
    // Swing 50 under law (a) delays the odd steps by 1/8 of a step, and Gate
    // 37.5% of each step's own length is 27/64 (even) or 21/64 (odd) of one.
    ClockSettings swung = straight;
    swung.swing = 50.0;
    swung.gate = 0.375;

    const auto straightOnset = [](std::uint64_t k)
    {
        return ceilDiv(k * 294000U, 31U);
    };
    const auto straightEnd = [](std::uint64_t k)
    {
        return ceilDiv(((2 * k) + 1) * 147000U, 31U);
    };
    const auto swungOnset = [](std::uint64_t k)
    {
        return ceilDiv(((64 * k) + ((k % 2U) == 1U ? 8U : 0U)) * 294000U, std::uint64_t{1984});
    };
    const auto swungEnd = [](std::uint64_t k)
    {
        return ceilDiv(((64 * k) + ((k % 2U) == 1U ? 29U : 27U)) * 294000U, std::uint64_t{1984});
    };
    const auto wrong = [](const NoteLog& log, auto onset, auto end)
    {
        std::size_t bad = 0;
        for (const auto& n : log.notes)
        {
            bad += (n.on != onset(n.step) || n.off != end(n.step)) ? 1U : 0U;
        }
        return bad;
    };

    for (const auto position : {Position::phase64, Position::exactRatio})
    {
        CAPTURE(static_cast<int>(position));
        auto c = straight;
        c.position = position;
        const auto a = run(c);
        REQUIRE(a.notes.size() == steps);
        CHECK(wrong(a, straightOnset, straightEnd) == 0);
        c = swung;
        c.position = position;
        const auto b = run(c);
        REQUIRE(b.notes.size() == steps);
        CHECK(wrong(b, swungOnset, swungEnd) == 0);
    }

    // The breaks, each caught by the same oracle.
    for (const auto breakCase : {0, 1, 2, 3})
    {
        CAPTURE(breakCase);
        auto c = swung;
        switch (breakCase)
        {
        case 0:
            c.position = Position::accumulated;
            break;
        case 1:
            c.position = Position::floorRounded;
            break;
        case 2:
            c.rounding = IncrementRounding::down;
            break;
        default:
            c.gateRounding = GateRounding::added;
            break;
        }
        CHECK(wrong(run(c), swungOnset, swungEnd) > 0);
    }
}

TEST_CASE("Arp clock: a tempo step keeps the phase within the step, and the block size doesn't matter",
          "[dsp][sequencing][arp-clock]")
{
    // 120 -> 140 BPM at sample 19800, 0.3 of the way into step 3 (1/16,
    // 48 kHz). At 140 a step is 36000/7 samples, so the rest of step 3 is
    // 0.7 x 36000/7 = 3600 samples: step 4 at 23400, then 23400 + j x 36000/7.
    auto spec = specAt(120.0, 48000.0, 60000);
    spec.host = {.from = 120.0, .to = 140.0, .begin = 19800, .end = 19800, .sampleRate = 48000.0};
    const auto script = heldKey(70000);
    const auto expect = [](TempoRule rule)
    {
        std::vector<std::uint64_t> out{0, 6000, 12000, 18000};
        std::uint64_t base = 19800; // a restart: step 4 at the change
        if (rule == TempoRule::keepPhase)
        {
            base = 23400;
        }
        else if (rule == TempoRule::nextStep)
        {
            base = 24000;
        }
        for (std::uint64_t j = 0; base + ceilDiv(j * 36000, 7) < 60000; ++j)
        {
            out.push_back(base + ceilDiv(j * 36000, 7));
        }
        return out;
    };
    for (const auto rule : {TempoRule::keepPhase, TempoRule::nextStep, TempoRule::restart})
    {
        CAPTURE(static_cast<int>(rule));
        std::vector<std::uint64_t> first;
        for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
        {
            CAPTURE(block);
            spec.clock.tempoRule = rule;
            spec.hostBlock = block;
            const auto log = renderClock(spec, script).log;
            CHECK(onsets(log) == expect(rule));
            if (first.empty())
            {
                first = onsets(log);
            }
            CHECK(onsets(log) == first);
        }
    }
    // The exact ratio re-anchors at the next onset: the next-step rule.
    spec.clock.tempoRule = TempoRule::keepPhase;
    spec.clock.position = Position::exactRatio;
    CHECK(onsets(renderClock(spec, script).log) == expect(TempoRule::nextStep));
}

TEST_CASE("Arp clock: under a ramp, a tempo per block lags the host's grid and the position's correction doesn't",
          "[dsp][sequencing][arp-clock]")
{
    // 120 -> 160 BPM over 6 s from 1 s in, 1/16 at 48 kHz, reported once
    // per block of 512: the lag of each onset behind the host's grid
    // (the key pressed on a beat at sample 0).
    auto spec = specAt(120.0, 48000.0, std::size_t{48000} * 9);
    spec.host = {
        .from = 120.0,
        .to = 160.0,
        .begin = 48000,
        .end = std::size_t{48000} * 7,
        .sampleRate = 48000.0,
    };
    spec.delivery = TempoDelivery::perBlock;
    spec.hostBlock = 512;
    const auto script = heldKey(std::size_t{48000} * 10);
    const auto worstLag = [&](RampRule rule)
    {
        spec.clock.ramp = rule;
        const auto log = renderClock(spec, script).log;
        double worst = 0.0;
        for (const auto& n : log.notes)
        {
            const double grid = spec.host.sampleAtPpq(static_cast<double>(n.step) * 0.25);
            worst = std::max(worst, std::abs(static_cast<double>(n.on) - grid));
        }
        return worst;
    };
    const double perBlock = worstLag(RampRule::perBlock);
    const double corrected = worstLag(RampRule::positionCorrected);
    CHECK(perBlock > 48.0); // more than 1 ms
    CHECK(corrected < 2.0); // the onset's own rounding, and one block's curvature
    // At a steady tempo the correction does nothing, to the bit.
    auto steady = specAt(128.0, 48000.0, 96000);
    steady.audio = true;
    steady.logCapacity = 0;
    steady.delivery = TempoDelivery::perBlock;
    const auto a = renderClock(steady, busyScript());
    steady.clock.ramp = RampRule::positionCorrected;
    const auto b = renderClock(steady, busyScript());
    CHECK(bitIdentical(a.out, b.out));
}

TEST_CASE("Arp clock: Gate 100% ends each note at the next onset, off first; Gate 0 is silent or one sample",
          "[dsp][sequencing][arp-clock]")
{
    auto spec = specAt(120.0, 48000.0, 30000);
    spec.clock.gate = 1.0;
    spec.clock.swing = 120.0;
    const auto events = eventsOf(spec, heldKey(40000));
    std::size_t pairs = 0;
    for (std::size_t i = 1; i < events.size(); ++i)
    {
        if (events[i].event.kind == anoesis::dsp::VoiceEventKind::noteOn && events[i - 1].at == events[i].at)
        {
            CHECK(events[i - 1].event.kind == anoesis::dsp::VoiceEventKind::noteOff);
            ++pairs;
        }
    }
    CHECK(pairs >= 4);

    spec.clock.gate = 0.0;
    spec.clock.swing = 0.0;
    spec.clock.gateZero = GateZero::silent;
    CHECK(eventsOf(spec, heldKey(40000)).empty());
    spec.clock.gateZero = GateZero::oneSample;
    const auto log = renderClock(spec, heldKey(40000)).log;
    REQUIRE(log.notes.size() == 5);
    for (const auto& n : log.notes)
    {
        CHECK(n.off == n.on + 1);
    }
}

TEST_CASE("Arp clock: the three swing laws", "[dsp][sequencing][arp-clock]")
{
    // 1/16 at 120 BPM, 48 kHz: 6000 samples a step. Each law's odd-step
    // delay at 0, 100 and 200.
    struct Row
    {
        SwingLaw law;
        double swing;
        std::uint64_t secondOnset;
        double pair;
    };
    for (const auto& row : {
             Row{.law = SwingLaw::quarterPair, .swing = 0.0, .secondOnset = 6000, .pair = 50.0},
             Row{.law = SwingLaw::quarterPair, .swing = 100.0, .secondOnset = 7500, .pair = 62.5},
             Row{.law = SwingLaw::quarterPair, .swing = 200.0, .secondOnset = 9000, .pair = 75.0},
             Row{.law = SwingLaw::tripletAt100, .swing = 100.0, .secondOnset = 8000, .pair = 200.0 / 3.0},
             Row{.law = SwingLaw::tripletAt100, .swing = 200.0, .secondOnset = 10000, .pair = 250.0 / 3.0},
             Row{.law = SwingLaw::centred, .swing = 0.0, .secondOnset = 3000, .pair = 25.0},
             Row{.law = SwingLaw::centred, .swing = 100.0, .secondOnset = 6000, .pair = 50.0},
             Row{.law = SwingLaw::centred, .swing = 200.0, .secondOnset = 9000, .pair = 75.0},
         })
    {
        CAPTURE(static_cast<int>(row.law), row.swing);
        auto spec = specAt(120.0, 48000.0, 24001);
        spec.clock.law = row.law;
        spec.clock.swing = row.swing;
        CHECK(std::abs(pairRatio(spec.clock) - row.pair) < 1e-9);
        const auto on = onsets(renderClock(spec, heldKey(30000)).log);
        REQUIRE(on.size() == 5);
        CHECK(on[0] == 0);
        CHECK(on[1] == row.secondOnset);
        CHECK(on[2] == 12000);
        CHECK(on[3] == 12000 + row.secondOnset);
    }
}

TEST_CASE("Arp clock: which steps swing: by the sequence, reset at Wrap, or by the host's grid",
          "[dsp][sequencing][arp-clock]")
{
    // Swing 200 under law (a): a swung step is 3000 samples late. The key is
    // pressed one sixteenth after the bar (sample 6000), and Wrap is 3.
    auto spec = specAt(120.0, 48000.0, 6000 + 36000);
    spec.clock.swing = 200.0;
    spec.pattern.wrap = 3;
    const std::vector<ScriptKey> keys{press(6000, c3), lift(60000, c3)};
    const auto swungSteps = [&](SwingParity parity)
    {
        spec.clock.parity = parity;
        std::vector<int> out;
        for (const auto& n : renderClock(spec, keys).log.notes)
        {
            out.push_back(n.on == 6000 + (n.step * 6000) ? 0 : 1);
        }
        return out;
    };
    CHECK(swungSteps(SwingParity::sequence) == std::vector<int>{0, 1, 0, 1, 0, 1});
    CHECK(swungSteps(SwingParity::wrapResets) == std::vector<int>{0, 1, 0, 0, 1, 0});
    CHECK(swungSteps(SwingParity::hostGrid) == std::vector<int>{1, 0, 1, 0, 1, 0});
    CHECK(swungSteps(SwingParity::evenSteps) == std::vector<int>{0, 0, 1, 0, 1, 0});
}

TEST_CASE("Arp clock: swing at dotted and triplet values, and the gate under swing", "[dsp][sequencing][arp-clock]")
{
    // 1/8D is 18000 samples and 1/8T 8000 at 120 BPM, 48 kHz; Swing 100
    // under law (a) delays the odd steps by a quarter of a step.
    auto spec = specAt(120.0, 48000.0, 40000);
    spec.clock.swing = 100.0;
    spec.clock.value = anoesis::dsp::NoteValue::dotted(1, 8);
    CHECK(onsets(renderClock(spec, heldKey(50000)).log) == std::vector<std::uint64_t>{0, 22500, 36000});
    spec.clock.value = anoesis::dsp::NoteValue::triplet(1, 8);
    CHECK(onsets(renderClock(spec, heldKey(50000)).log) == std::vector<std::uint64_t>{0, 10000, 16000, 26000, 32000});

    // Swing 200 at 1/16: the pair is 9000 + 3000 samples. Gate 50% of each
    // step's own length is 4500 and 1500; of the straight step, 3000 each.
    spec = specAt(120.0, 48000.0, 24000);
    spec.clock.swing = 200.0;
    const auto lengths = [&](GateLength rule, double gate)
    {
        spec.clock.gateLength = rule;
        spec.clock.gate = gate;
        std::vector<std::uint64_t> out;
        for (const auto& n : renderClock(spec, heldKey(30000)).log.notes)
        {
            out.push_back(n.off - n.on);
        }
        return out;
    };
    CHECK(lengths(GateLength::ownStep, 0.5) == std::vector<std::uint64_t>{4500, 1500, 4500, 1500});
    CHECK(lengths(GateLength::straightStep, 0.5) == std::vector<std::uint64_t>{3000, 3000, 3000, 3000});
    // At Gate 100%, each own-length note ends at the next onset; a
    // straight-length one leaves a gap after the long step and overlaps the
    // next note after the short one.
    CHECK(lengths(GateLength::ownStep, 1.0) == std::vector<std::uint64_t>{9000, 3000, 9000, 3000});
    CHECK(lengths(GateLength::straightStep, 1.0) == std::vector<std::uint64_t>{6000, 6000, 6000, 6000});
}

TEST_CASE("Arp clock: a tempo change moves a sounding note's end, or leaves it", "[dsp][sequencing][arp-clock]")
{
    // 120 -> 60 BPM 1000 samples into step 1 (sample 7000), Gate 50%: 2000
    // samples of the gate are left at 120, so 4000 at 60 if the end moves.
    auto spec = specAt(120.0, 48000.0, 20000);
    spec.host = {.from = 120.0, .to = 60.0, .begin = 7000, .end = 7000, .sampleRate = 48000.0};
    spec.clock.gateTempo = GateTempo::moves;
    CHECK(renderClock(spec, heldKey(30000)).log.notes[1].off == 11000);
    spec.clock.gateTempo = GateTempo::fixed;
    CHECK(renderClock(spec, heldKey(30000)).log.notes[1].off == 9000);
}

TEST_CASE("Arp clock: at one sample, gate ends, then keys, then the empty-set check, then the step",
          "[dsp][sequencing][arp-clock]")
{
    // Gate 100%, Swing 200, and a quantised chord change at a step's sample
    // (12000), sent offs first and then ons first: the old note ends, the
    // new chord's first note plays on time, and both orders are the same.
    auto spec = specAt(120.0, 48000.0, 30000);
    spec.clock.gate = 1.0;
    spec.clock.swing = 200.0;
    auto offsFirst = chordOn(0, {c3, e3});
    anoesis::test::arp_pattern::append(offsFirst, chordOff(12000, {c3, e3}));
    anoesis::test::arp_pattern::append(offsFirst, chordOn(12000, {g3, c4}));
    sortScript(offsFirst);
    auto onsFirst = chordOn(0, {c3, e3});
    anoesis::test::arp_pattern::append(onsFirst, chordOn(12000, {g3, c4}));
    anoesis::test::arp_pattern::append(onsFirst, chordOff(12000, {c3, e3}));
    sortScript(onsFirst);
    const auto a = eventsOf(spec, offsFirst);
    const auto b = eventsOf(spec, onsFirst);
    REQUIRE(a.size() == b.size());
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        CHECK(a[i].at == b[i].at);
        CHECK(a[i].event.kind == b[i].event.kind);
        CHECK(a[i].event.value == b[i].event.value);
    }
    // At 12000: the note-off of step 1's E3 (its gate ends at the next
    // onset), then step 2's note-on, G3 (the new set by index: position 2
    // of a 2-note cycle is 0, the lowest).
    std::vector<TimedEvent> at;
    std::ranges::copy_if(a, std::back_inserter(at), [](const TimedEvent& e) { return e.at == 12000; });
    REQUIRE(at.size() == 2);
    CHECK(at[0].event.kind == anoesis::dsp::VoiceEventKind::noteOff);
    CHECK(at[0].event.value == e3);
    CHECK(at[1].event.kind == anoesis::dsp::VoiceEventKind::noteOn);
    CHECK(at[1].event.value == g3);
}

TEST_CASE("Arp clock: an external clock steps at its ticks and restarts at a reset", "[dsp][sequencing][arp-clock]")
{
    // Ticks every 5000 samples, then every 3000; a reset before the tick
    // at 26000. Up over C3 E3 G3. The host's tempo (120 BPM, 1/16) is
    // only the first note's gate under "last interval".
    auto spec = specAt(120.0, 48000.0, 40000);
    spec.clock.source = TimeSource::external;
    spec.ticks = {1000, 6000, 11000, 16000, 21000, 24000, 27000, 30000};
    spec.resets = {25000};
    auto keys = chordOn(0, {c3, e3, g3});
    sortScript(keys);
    const auto log = renderClock(spec, keys).log;
    REQUIRE(log.notes.size() == 8);
    CHECK(onsets(log) == std::vector<std::uint64_t>(spec.ticks.begin(), spec.ticks.end()));
    std::vector<int> played;
    std::vector<std::uint64_t> lengths;
    for (const auto& n : log.notes)
    {
        played.push_back(n.key);
        lengths.push_back(n.off - n.on);
    }
    CHECK(played == std::vector<int>{c3, e3, g3, c3, e3, g3, c3, e3});
    CHECK(lengths == std::vector<std::uint64_t>{3000, 2500, 2500, 2500, 2500, 1500, 1500, 1500});

    spec.clock.externalGate = ExternalGate::tempoLength;
    lengths.clear();
    for (const auto& n : renderClock(spec, keys).log.notes)
    {
        lengths.push_back(n.off - n.on);
    }
    CHECK(lengths == std::vector<std::uint64_t>(8, 3000));

    spec.clock.externalGate = ExternalGate::untilNextTick;
    const auto until = renderClock(spec, keys).log;
    for (std::size_t i = 0; i + 1 < until.notes.size(); ++i)
    {
        CHECK(until.notes[i].off == until.notes[i + 1].on);
    }
}

TEST_CASE("Arp clock: with Sync off, Time in ms ignores the tempo", "[dsp][sequencing][arp-clock]")
{
    // 125 ms at 48 kHz is 6000 samples, whatever the host does.
    auto spec = specAt(120.0, 48000.0, 30001);
    spec.host = {.from = 120.0, .to = 60.0, .begin = 9000, .end = 9000, .sampleRate = 48000.0};
    spec.clock.source = TimeSource::milliseconds;
    spec.clock.milliseconds = 125.0;
    CHECK(onsets(renderClock(spec, heldKey(40000)).log) ==
          std::vector<std::uint64_t>{0, 6000, 12000, 18000, 24000, 30000});
}

TEST_CASE("Arp clock: the first step is at the press, and the transport and the position change nothing",
          "[dsp][sequencing][arp-clock]")
{
    // A press off the grid (sample 1234), the transport playing or stopped,
    // and the host's position anywhere: the same audio, to the bit, for the
    // candidates that don't read the position.
    const std::vector<ScriptKey> keys{press(1234, c3), press(1300, g3), lift(40000, c3), lift(40000, g3)};
    auto spec = specAt(120.0, 48000.0, 48000);
    spec.audio = true;
    spec.logCapacity = 0;
    const auto playing = renderClock(spec, keys);
    spec.host.playing = false;
    const auto stopped = renderClock(spec, keys);
    spec.host.playing = true;
    spec.host.ppqOffset = 13.37;
    const auto elsewhere = renderClock(spec, keys);
    CHECK(bitIdentical(playing.out, stopped.out));
    CHECK(bitIdentical(playing.out, elsewhere.out));
    spec.audio = false;
    spec.logCapacity = 64;
    const auto log = renderClock(spec, keys).log;
    CHECK(log.notes.front().on == 1234);
    CHECK(log.notes[1].on == 1234 + 6000);
}

TEST_CASE("Arp clock: 120 BPM until the host reports a tempo; bad reports are ignored", "[dsp][sequencing][arp-clock]")
{
    StepClock clock;
    const ClockSettings defaults;
    clock.configure(defaults, 48000.0);
    CHECK_THAT(clock.bpm(), WithinULP(120.0, 0));
    CHECK_THAT(clock.samplesPerStep(), WithinULP(6000.0, 0));
    clock.setTempo(0.0, 0);
    clock.setTempo(std::numeric_limits<double>::quiet_NaN(), 0);
    clock.setTempo(-5.0, 0);
    CHECK_THAT(clock.bpm(), WithinULP(120.0, 0));
    clock.setTempo(150.0, 0);
    CHECK_THAT(clock.samplesPerStep(), WithinULP(4800.0, 0));
}

TEST_CASE("Arp clock: the onset's fraction of a sample, and noteOn(0) as the slot's noteOn()",
          "[dsp][sequencing][arp-clock]")
{
    // At 1/8T, 93 BPM, 44.1 kHz, step k is at k x 294000/31 samples: its
    // onset sample follows it by (31 - k x 294000 mod 31) / 31 (0 when whole).
    auto spec = specAt(93.0, 44100.0, 300000);
    spec.clock.value = anoesis::dsp::NoteValue::triplet(1, 8);
    for (const auto position : {Position::phase64, Position::exactRatio})
    {
        spec.clock.position = position;
        for (const auto& n : renderClock(spec, heldKey(400000)).log.notes)
        {
            const std::uint64_t r = (n.step * 294000) % 31;
            const double expected = r == 0 ? 0.0 : static_cast<double>(31 - r) / 31.0;
            CHECK(std::abs(n.since - expected) < 1e-9);
        }
    }
    // Passing since = 0 to the slot is today's note-on, bit for bit (the
    // invariant a NoteStart::since field would keep with the arp off).
    using Slot = anoesis::dsp::OscillatorSlot<anoesis::dsp::minBlepTaps>;
    Slot a{anoesis::test::d6::minBlepTable64()};
    Slot b{anoesis::test::d6::minBlepTable64()};
    for (Slot* slot : {&a, &b})
    {
        slot->prepare({.sampleRate = 44100.0f, .maxBlockSize = 512, .numChannels = 2});
        slot->setWaveform(anoesis::dsp::Waveform::saw);
        slot->setPhaseDegrees(40.0f);
    }
    anoesis::test::Buffer x{2, 4000};
    anoesis::test::Buffer y{2, 4000};
    a.noteOn();
    b.noteOn(0.0f);
    a.process(x.block().subBlock(0, 1500), 69.0f);
    b.process(y.block().subBlock(0, 1500), 69.0f);
    a.noteOn();
    b.noteOn(0.0f);
    a.process(x.block().subBlock(1500, 2500), 69.0f);
    b.process(y.block().subBlock(1500, 2500), 69.0f);
    CHECK(bitIdentical(x, y));
}

TEST_CASE("Arp clock: the increment must round up: nearest is late wherever it rounds down",
          "[dsp][sequencing][arp-clock]")
{
    // 1/16 at 150 BPM, 48 kHz: 4800 samples a step, every onset a whole
    // sample. 2^64 / 4800 has a fraction of 0.253, so nearest rounds it
    // down and every step but the first lands one sample late.
    for (const auto rounding : {IncrementRounding::up, IncrementRounding::nearest})
    {
        CAPTURE(static_cast<int>(rounding));
        auto spec = specAt(150.0, 48000.0, 48000);
        spec.clock.rounding = rounding;
        std::size_t late = 0;
        for (const auto& n : renderClock(spec, heldKey(50000)).log.notes)
        {
            late += n.on != n.step * 4800 ? 1U : 0U;
        }
        CHECK(late == (rounding == IncrementRounding::up ? 0U : 9U));
    }
}
