// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The arpeggiator clock's candidates, measured (M1.6 task 3, stage 1;
// docs/dsp/arpeggiator-clock.md). Hidden: run with
//   build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[arp-clock-report]"
// Prints Markdown tables:
//
// 1. step positions: three hours at 1/8T, 93 BPM, 44.1 kHz, with and
//    without Swing and Gate, for each position and rounding; the increment's
//    rounding at whole-sample steps; and every Time value at five tempos and
//    three rates against the exact ratio;
// 2. a tempo step under each rule;
// 3. a tempo ramp: the lag behind the host's grid, per block and corrected,
//    and a locate under the correction;
// 4. the gate: 100%, 0, rounding, and a tempo change under a sounding note;
// 5. swing: the laws, the parities, dotted and triplet values, the gate;
// 6. the onset's fraction of a sample: its spread, and what passing it to
//    the oscillator changes;
// 7. event order at one sample;
// 8. an external clock: three gates over four tick trains;
// 9. the transport and the position;
// 10. renders: every candidate at host blocks 1/37/4096, the stand-in
//     clock, and allocations.

#include "arp_clock_candidates.hpp"

#include "../oscillators/oscillator_support.hpp"

#include <anoesis/dsp/math/random.hpp>
#include <anoesis/dsp/oscillators/oscillator_slot.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <span>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace
{

using namespace anoesis::test::arp_clock;
using anoesis::dsp::NoteValue;
using anoesis::test::bitIdentical;
using anoesis::test::Buffer;
using anoesis::test::arp_pattern::chordOff;
using anoesis::test::arp_pattern::chordOn;
using anoesis::test::arp_pattern::lift;
using anoesis::test::arp_pattern::press;
using anoesis::test::arp_pattern::ScriptKey;
using anoesis::test::arp_pattern::sortScript;

constexpr int c3 = 48;
constexpr int e3 = 52;
constexpr int g3 = 55;
constexpr int c4 = 60;

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

std::string grouped(std::uint64_t v)
{
    std::string digits = std::to_string(v);
    for (auto i = static_cast<std::ptrdiff_t>(digits.size()) - 3; i > 0; i -= 3)
    {
        digits.insert(static_cast<std::size_t>(i), ",");
    }
    return digits;
}

std::vector<ScriptKey> heldKey(std::uint64_t length, int key = c3)
{
    return {press(0, key), lift(length, key)};
}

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

NoteLog logOf(const RenderSpec& spec, const std::vector<ScriptKey>& script)
{
    return renderClock(spec, script).log;
}

std::string valueName(const NoteValue& v)
{
    std::string out = std::to_string(v.base.numerator()) + "/" + std::to_string(v.base.denominator());
    if (v.kind == anoesis::dsp::NoteKind::triplet)
    {
        out += 'T';
    }
    if (v.kind == anoesis::dsp::NoteKind::dotted)
    {
        out += 'D';
    }
    return out;
}

const char* gateZeroLabel(double gate, GateZero rule)
{
    if (gate > 0.0)
    {
        return "";
    }
    return rule == GateZero::silent ? "silent" : "one sample";
}

const char* parityLabel(SwingParity parity)
{
    switch (parity)
    {
    case SwingParity::wrapResets:
        return "reset at each Wrap restart";
    case SwingParity::hostGrid:
        return "by the host's grid";
    case SwingParity::evenSteps:
        return "the even steps (a break)";
    case SwingParity::sequence:
        break;
    }
    return "by the sequence's step";
}

const char* roundingLabel(IncrementRounding rounding)
{
    switch (rounding)
    {
    case IncrementRounding::nearest:
        return "nearest";
    case IncrementRounding::down:
        return "down";
    case IncrementRounding::up:
        break;
    }
    return "up";
}

// --- 1. Step positions ---------------------------------------------------------------------------

struct Counts
{
    std::size_t steps = 0;
    std::size_t onsets = 0;
    std::size_t ends = 0;
    std::int64_t worst = 0;
};

template <typename Onset, typename End>
Counts countWrong(const NoteLog& log, Onset onset, End end)
{
    Counts c;
    c.steps = log.notes.size();
    for (const auto& n : log.notes)
    {
        const auto d = static_cast<std::int64_t>(n.on) - static_cast<std::int64_t>(onset(n.step));
        const auto e = static_cast<std::int64_t>(n.off) - static_cast<std::int64_t>(end(n.step));
        c.onsets += d != 0 ? 1U : 0U;
        c.ends += e != 0 ? 1U : 0U;
        c.worst = std::max({c.worst, std::abs(d), std::abs(e)});
    }
    return c;
}

constexpr std::uint64_t ceilDiv(std::uint64_t a, std::uint64_t b)
{
    return (a + b - 1) / b;
}

void printPositions()
{
    constexpr std::uint64_t length = 476280000;
    std::cout << "\n## 1. Step positions\n\n### Three hours at 1/8T, 93 BPM, 44.1 kHz (50,220 steps of 294000/31 "
                 "samples)\n\n";
    std::cout << "Each onset and gate end against the exact oracle, ceil(position x 294000/31). Straight: Gate 50%. "
                 "Swung: Swing 50 under law (a) (the odd steps 1/8 of a step late) and Gate 37.5% of each step's own "
                 "length.\n\n";
    std::cout << "| Position | Increment | straight: onsets wrong | gate ends wrong | swung: onsets wrong | gate "
                 "ends wrong | worst (samples) |\n|---|---|---:|---:|---:|---:|---:|\n";
    struct Row
    {
        const char* name;
        const char* inc;
        Position position;
        IncrementRounding rounding;
        GateRounding gate;
    };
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
    for (const auto& row : {
             Row{
                 .name = "64-bit phase",
                 .inc = "rounded up",
                 .position = Position::phase64,
                 .rounding = IncrementRounding::up,
                 .gate = GateRounding::fromStart,
             },
             Row{
                 .name = "64-bit phase",
                 .inc = "nearest",
                 .position = Position::phase64,
                 .rounding = IncrementRounding::nearest,
                 .gate = GateRounding::fromStart,
             },
             Row{
                 .name = "64-bit phase",
                 .inc = "rounded down (break)",
                 .position = Position::phase64,
                 .rounding = IncrementRounding::down,
                 .gate = GateRounding::fromStart,
             },
             Row{
                 .name = "exact ratio, ceil(k num / den)",
                 .inc = "",
                 .position = Position::exactRatio,
                 .rounding = IncrementRounding::up,
                 .gate = GateRounding::fromStart,
             },
             Row{
                 .name = "a rounded length added (break)",
                 .inc = "",
                 .position = Position::accumulated,
                 .rounding = IncrementRounding::up,
                 .gate = GateRounding::fromStart,
             },
             Row{
                 .name = "the floor, not the ceiling (break)",
                 .inc = "rounded up",
                 .position = Position::floorRounded,
                 .rounding = IncrementRounding::up,
                 .gate = GateRounding::fromStart,
             },
             Row{
                 .name = "64-bit phase, the gate's length added (break)",
                 .inc = "rounded up",
                 .position = Position::phase64,
                 .rounding = IncrementRounding::up,
                 .gate = GateRounding::added,
             },
         })
    {
        auto spec = specAt(93.0, 44100.0, length);
        spec.hostBlock = 4096;
        spec.logCapacity = 50300;
        spec.clock.value = NoteValue::triplet(1, 8);
        spec.clock.position = row.position;
        spec.clock.rounding = row.rounding;
        spec.clock.gateRounding = row.gate;
        const auto a = countWrong(logOf(spec, heldKey(length + 1)), straightOnset, straightEnd);
        spec.clock.swing = 50.0;
        spec.clock.gate = 0.375;
        const auto b = countWrong(logOf(spec, heldKey(length + 1)), swungOnset, swungEnd);
        std::cout << "| " << row.name << " | " << row.inc << " | " << grouped(a.onsets) << " | " << grouped(a.ends)
                  << " | " << grouped(b.onsets) << " | " << grouped(b.ends) << " | "
                  << grouped(static_cast<std::uint64_t>(std::max(a.worst, b.worst))) << " |\n";
    }

    // The increment's rounding where every step is a whole sample.
    std::cout << "\n### The increment's rounding where every position is a whole sample\n\n";
    std::cout << "One minute of 1/16 at 48 kHz, Gate 50%, at 120 BPM (6000 samples a step) and 150 BPM (4800): steps "
                 "and gate ends on the wrong sample. The fraction is that of 2^64 / samples per step, which nearest "
                 "rounding rounds up above 0.5 and down below it.\n\n| Tempo | Increment | fraction | onsets wrong "
                 "| ends wrong |\n|---|---|---:|---:|---:|\n";
    for (const auto& [bpm, step] : {std::pair{120.0, std::uint64_t{6000}}, std::pair{150.0, std::uint64_t{4800}}})
    {
        const auto dm = divMod({.hi = 1, .lo = 0}, step);
        for (const auto rounding : {IncrementRounding::up, IncrementRounding::nearest, IncrementRounding::down})
        {
            auto spec = specAt(bpm, 48000.0, std::size_t{48000} * 60);
            spec.hostBlock = 4096;
            spec.clock.rounding = rounding;
            const auto c = countWrong(
                logOf(spec, heldKey(std::size_t{48000} * 61)), [step](std::uint64_t k) { return k * step; },
                [step](std::uint64_t k) { return (k * step) + (step / 2); });
            const char* name = roundingLabel(rounding);
            std::cout << "| " << fixed(bpm, 0) << " | " << name << " | "
                      << fixed(static_cast<double>(dm.remainder) / static_cast<double>(step), 4) << " | "
                      << grouped(c.onsets) << " | " << grouped(c.ends) << " |\n";
        }
    }

    // Every Time value, five tempos, three rates: the phase against the ratio.
    std::cout << "\n### Every Time value from 1/1D to 1/64T, against the exact ratio\n\n";
    std::cout << "Two minutes each, Gate 33.33%, Swing 37.5 (law (a)): the 64-bit phase (rounded up) against "
                 "ceil(k num / den), onsets and gate ends.\n\n| Tempos | Rates | Values | notes | differ "
                 "|\n|---|---|---:|---:|---:|\n";
    std::size_t notes = 0;
    std::size_t differ = 0;
    std::size_t values = 0;
    for (const auto& value : anoesis::dsp::syncNoteValues)
    {
        if (value.wholeNotes() > anoesis::dsp::Ratio{3, 2})
        {
            continue;
        }
        ++values;
        for (const double bpm : {93.0, 93.75, 120.0, 128.5, 174.0})
        {
            for (const double fs : {44100.0, 48000.0, 96000.0})
            {
                auto spec = specAt(bpm, fs, static_cast<std::size_t>(fs * 120.0));
                spec.hostBlock = 4096;
                spec.logCapacity = 20000;
                spec.clock.value = value;
                spec.clock.gate = 0.3333;
                spec.clock.swing = 37.5;
                const auto a = logOf(spec, heldKey(static_cast<std::uint64_t>(fs * 121.0)));
                spec.clock.position = Position::exactRatio;
                const auto b = logOf(spec, heldKey(static_cast<std::uint64_t>(fs * 121.0)));
                notes += a.notes.size();
                for (std::size_t i = 0; i < std::min(a.notes.size(), b.notes.size()); ++i)
                {
                    differ += (a.notes[i].on != b.notes[i].on || a.notes[i].off != b.notes[i].off) ? 1U : 0U;
                }
                differ += a.notes.size() != b.notes.size() ? 1U : 0U;
            }
        }
    }
    std::cout << "| 93, 93.75, 120, 128.5, 174 | 44.1, 48, 96 kHz | " << values << " | " << grouped(notes) << " | "
              << grouped(differ) << " |\n";
}

// --- 2. A tempo step -----------------------------------------------------------------------------

void printTempoStep()
{
    std::cout << "\n## 2. A tempo step during a sequence\n\n";
    std::cout << "1/16 at 48 kHz, a key held from sample 0 (steps 0-3 at 0, 6000, 12000, 18000). The tempo "
                 "steps at sample 19800, 0.3 of the way into step 3. The ideal keeps that 0.3 and plays the "
                 "remaining 0.7 at the new tempo. Columns: the next three onsets, and the first new step's length "
                 "(from step 3's onset to step 4's).\n\n";
    std::cout << "| Step | Rule | step 4 | step 5 | step 6 | step 3's length | off the ideal (samples) |\n"
                 "|---|---|---:|---:|---:|---:|---:|\n";
    struct Rule
    {
        const char* name;
        Position position;
        TempoRule rule;
    };
    for (const double to : {140.0, 60.0, 240.0})
    {
        const double l = 6000.0 * 120.0 / to;
        const double ideal = 19800.0 + (0.7 * l);
        for (const auto& r : {
                 Rule{
                     .name = "phase kept (re-anchored at the change)",
                     .position = Position::phase64,
                     .rule = TempoRule::keepPhase,
                 },
                 Rule{.name = "taken at the next step", .position = Position::phase64, .rule = TempoRule::nextStep},
                 Rule{.name = "a restart at the change", .position = Position::phase64, .rule = TempoRule::restart},
                 Rule{
                     .name = "exact ratio, re-anchored at the next onset",
                     .position = Position::exactRatio,
                     .rule = TempoRule::keepPhase,
                 },
             })
        {
            auto spec = specAt(120.0, 48000.0, 96000);
            spec.host = {.from = 120.0, .to = to, .begin = 19800, .end = 19800, .sampleRate = 48000.0};
            spec.clock.position = r.position;
            spec.clock.tempoRule = r.rule;
            const auto log = logOf(spec, heldKey(100000));
            std::cout << "| 120 → " << fixed(to, 0) << " | " << r.name << " | " << log.notes[4].on << " | "
                      << log.notes[5].on << " | " << log.notes[6].on << " | " << (log.notes[4].on - log.notes[3].on)
                      << " | " << fixed(static_cast<double>(log.notes[4].on) - ideal, 1) << " |\n";
        }
    }
}

// --- 3. A ramp -----------------------------------------------------------------------------------

struct Lag
{
    double worst = 0.0;
    double atEnd = 0.0;
};

Lag lagOf(const RenderSpec& spec, const std::vector<ScriptKey>& script)
{
    const auto log = logOf(spec, script);
    Lag lag;
    const double q = spec.clock.value.quarterNotes().toDouble();
    for (const auto& n : log.notes)
    {
        const double grid = spec.host.sampleAtPpq(static_cast<double>(n.step) * q);
        const double d = (static_cast<double>(n.on) - grid) / spec.sampleRate * 1000.0;
        lag.worst = std::max(lag.worst, std::abs(d));
        if (static_cast<double>(n.on) <= static_cast<double>(spec.host.end))
        {
            lag.atEnd = d;
        }
    }
    return lag;
}

void printRamp()
{
    std::cout << "\n## 3. A tempo ramp\n\n";
    std::cout << "1/16 at 48 kHz, a key pressed on a beat at sample 0; the tempo ramps over 6 s from 1 s in, and "
                 "is held for 2 s after. The lag of each onset behind the host's grid (step k at the sample where "
                 "the host's position reaches k sixteenths), in ms: the worst, and at the ramp's end (positive is "
                 "late). A host reports its tempo once per block; \"events\" is a host that sends "
                 "the ramp sample-accurately, every 32 samples.\n\n";
    std::cout << "| Ramp | Delivery | Block | per block: worst | at the end | corrected: worst | at the end "
                 "|\n|---|---|---:|---:|---:|---:|---:|\n";
    for (const auto& [from, to] : {std::pair{120.0, 160.0}, std::pair{160.0, 120.0}})
    {
        for (const auto delivery : {TempoDelivery::perBlock, TempoDelivery::events})
        {
            for (const std::size_t block : {std::size_t{32}, std::size_t{512}, std::size_t{4096}})
            {
                if (delivery == TempoDelivery::events && block != 512)
                {
                    continue;
                }
                auto spec = specAt(from, 48000.0, std::size_t{48000} * 9);
                spec.host = {
                    .from = from,
                    .to = to,
                    .begin = 48000,
                    .end = std::size_t{48000} * 7,
                    .sampleRate = 48000.0,
                };
                spec.delivery = delivery;
                spec.hostBlock = block;
                const auto a = lagOf(spec, heldKey(std::size_t{48000} * 10));
                spec.clock.ramp = RampRule::positionCorrected;
                const auto b = lagOf(spec, heldKey(std::size_t{48000} * 10));
                std::cout << "| " << fixed(from, 0) << " → " << fixed(to, 0) << " | "
                          << (delivery == TempoDelivery::perBlock ? "per block" : "events") << " | " << block << " | "
                          << fixed(a.worst, 3) << " | " << fixed(a.atEnd, 3) << " | " << fixed(b.worst, 3) << " | "
                          << fixed(b.atEnd, 3) << " |\n";
            }
        }
    }

    std::cout << "\n### A locate under the correction (S11)\n\n";
    std::cout << "120 BPM, blocks of 512, the transport playing; the host's position jumps by the amount shown at "
                 "sample 100000. The onsets after it, against the same run without the jump.\n\n| Jump | per block: "
                 "onsets moved | corrected: onsets moved | corrected: the largest move (samples) "
                 "|\n|---|---:|---:|---:|\n";
    for (const double by : {16.0, 0.25, 0.1, 0.025, -0.1})
    {
        auto spec = specAt(120.0, 48000.0, std::size_t{48000} * 6);
        spec.delivery = TempoDelivery::perBlock;
        const auto plainBase = logOf(spec, heldKey(std::size_t{48000} * 7));
        spec.host.locateAt = 100000;
        spec.host.locateBy = by;
        const auto plain = logOf(spec, heldKey(std::size_t{48000} * 7));
        spec.clock.ramp = RampRule::positionCorrected;
        spec.host.locateBy = 0.0;
        const auto base = logOf(spec, heldKey(std::size_t{48000} * 7));
        spec.host.locateBy = by;
        const auto moved = logOf(spec, heldKey(std::size_t{48000} * 7));
        std::size_t plainMoved = 0;
        std::size_t count = 0;
        std::int64_t largest = 0;
        for (std::size_t i = 0; i < std::min(base.notes.size(), moved.notes.size()); ++i)
        {
            plainMoved += plain.notes[i].on != plainBase.notes[i].on ? 1U : 0U;
            const auto d = static_cast<std::int64_t>(moved.notes[i].on) - static_cast<std::int64_t>(base.notes[i].on);
            count += d != 0 ? 1U : 0U;
            largest = std::max(largest, std::abs(d));
        }
        std::cout << "| " << fixed(by, 3) << " quarter notes | " << plainMoved << " | " << count << " | " << largest
                  << " |\n";
    }
}

// --- 4. Gate -------------------------------------------------------------------------------------

double peakDb(const Buffer& b)
{
    float peak = 0.0f;
    for (std::size_t c = 0; c < 2; ++c)
    {
        for (const float x : b.channel(c))
        {
            peak = std::max(peak, std::abs(x));
        }
    }
    return peak > 0.0f ? 20.0 * std::log10(static_cast<double>(peak)) : -999.0;
}

void printGate()
{
    std::cout << "\n## 4. Gate\n\n### Gate 100%: off before on\n\n";
    std::cout << "Up over C3 E3 G3 and one key held (C3), 1/16 at 120 BPM, Swing 0 and 120: at each sample with "
                 "both a note-off and a note-on, which comes first.\n\n| Case | samples with both | off first | on "
                 "first |\n|---|---:|---:|---:|\n";
    for (const double swing : {0.0, 120.0})
    {
        for (const bool chord : {false, true})
        {
            auto spec = specAt(120.0, 48000.0, 48000);
            spec.clock.gate = 1.0;
            spec.clock.swing = swing;
            auto keys = chord ? chordOn(0, {c3, e3, g3}) : std::vector<ScriptKey>{press(0, c3)};
            sortScript(keys);
            const auto ev = eventsOf(spec, keys);
            std::size_t both = 0;
            std::size_t offFirst = 0;
            for (std::size_t i = 0; i < ev.size(); ++i)
            {
                if (ev[i].event.kind != anoesis::dsp::VoiceEventKind::noteOn)
                {
                    continue;
                }
                bool hasOff = false;
                bool before = false;
                for (std::size_t j = 0; j < ev.size(); ++j)
                {
                    if (ev[j].at == ev[i].at && ev[j].event.kind == anoesis::dsp::VoiceEventKind::noteOff)
                    {
                        hasOff = true;
                        before = before || j < i;
                    }
                }
                both += hasOff ? 1U : 0U;
                offFirst += before ? 1U : 0U;
            }
            std::cout << "| " << (chord ? "C3 E3 G3, Up" : "C3 alone") << ", Swing " << fixed(swing, 0) << " | " << both
                      << " | " << offFirst << " | " << (both - offFirst) << " |\n";
        }
    }

    std::cout << "\n### Gate 0 and the shortest gates\n\n";
    std::cout << "One key, 1/16 at 120 BPM, 48 kHz, the sine patch (instant attack, 5 ms release): notes played and "
                 "the output's peak over 1 s.\n\n| Gate | Gate 0 rule | notes | each note (samples) | peak "
                 "|\n|---|---|---:|---:|---:|\n";
    for (const double gate : {0.0, 0.0001, 0.001, 0.01})
    {
        for (const auto rule : {GateZero::silent, GateZero::oneSample})
        {
            if (gate > 0.0 && rule == GateZero::oneSample)
            {
                continue;
            }
            auto spec = specAt(120.0, 48000.0, 48000);
            spec.audio = true;
            spec.clock.gate = gate;
            spec.clock.gateZero = rule;
            const auto r = renderClock(spec, heldKey(50000));
            const std::uint64_t len = r.log.notes.empty() ? 0 : r.log.notes[0].off - r.log.notes[0].on;
            std::cout << "| " << fixed(gate * 100.0, 2) << "% | " << gateZeroLabel(gate, rule) << " | "
                      << r.log.notes.size() << " | " << len << " | "
                      << (r.log.notes.empty() ? std::string{"silence"} : fixed(peakDb(r.out), 1) + " dBFS") << " |\n";
        }
    }

    std::cout << "\n### A tempo change under a sounding note\n\n";
    std::cout << "Gate 50% at 1/16, 48 kHz. The tempo steps 1000 samples into step 1 (onset 6000, end 9000 at "
                 "120 BPM). The note's end, and step 2's onset, under each rule.\n\n| Step | end moves | end "
                 "fixed | step 2 | the note's share of its step, moves / fixed |\n|---|---:|---:|---:|---:|\n";
    for (const double to : {60.0, 240.0})
    {
        auto spec = specAt(120.0, 48000.0, 40000);
        spec.host = {.from = 120.0, .to = to, .begin = 7000, .end = 7000, .sampleRate = 48000.0};
        const auto a = logOf(spec, heldKey(50000));
        spec.clock.gateTempo = GateTempo::fixed;
        const auto b = logOf(spec, heldKey(50000));
        const auto len = static_cast<double>(a.notes[2].on - a.notes[1].on);
        std::cout << "| 120 → " << fixed(to, 0) << " | " << a.notes[1].off << " | " << b.notes[1].off << " | "
                  << a.notes[2].on << " | " << fixed(100.0 * static_cast<double>(a.notes[1].off - 6000) / len, 1)
                  << "% / " << fixed(100.0 * static_cast<double>(b.notes[1].off - 6000) / len, 1) << "% |\n";
    }
}

// --- 5. Swing ------------------------------------------------------------------------------------

void printSwing()
{
    std::cout << "\n## 5. Swing\n\n### The laws\n\n";
    std::cout << "The swung step's delay as a fraction of a step, and the pair's ratio (the first step's share of "
                 "the pair), for each law; and the delay in ms at 1/16, 120 BPM.\n\n| Swing | (a) s/400: delay | "
                 "pair | ms | (b) s/300: delay | pair | ms | (c) (s - 100)/200: delay | pair | ms "
                 "|\n|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|\n";
    for (const double s : {0.0, 25.0, 50.0, 100.0, 150.0, 200.0})
    {
        std::cout << "| " << fixed(s, 0);
        for (const auto law : {SwingLaw::quarterPair, SwingLaw::tripletAt100, SwingLaw::centred})
        {
            ClockSettings c;
            c.law = law;
            c.swing = s;
            const double d = static_cast<double>(swingDelayUnits(c)) / static_cast<double>(swingUnitsPerStep);
            std::cout << " | " << fixed(d, 4) << " | " << fixed(pairRatio(c), 1) << "% | " << fixed(d * 125.0, 2);
        }
        std::cout << " |\n";
    }

    std::cout << "\n### Which steps swing\n\n";
    std::cout << "Swing 200 under (a), 1/16 at 120 BPM. A key pressed one sixteenth after the bar (sample 6000, "
                 "ppq 0.25), Wrap 3. Each step's onset in samples from the press; a swung step is 3000 late.\n\n| "
                 "Parity | steps 0-7 |\n|---|---|\n";
    for (const auto parity : {SwingParity::sequence, SwingParity::wrapResets, SwingParity::hostGrid})
    {
        auto spec = specAt(120.0, 48000.0, 6000 + 48000);
        spec.clock.swing = 200.0;
        spec.clock.parity = parity;
        spec.pattern.wrap = 3;
        const auto log = logOf(spec, {press(6000, c3), lift(60000, c3)});
        std::string row;
        for (std::size_t i = 0; i < std::min<std::size_t>(8, log.notes.size()); ++i)
        {
            row += (i == 0 ? "" : ", ") + std::to_string(log.notes[i].on - 6000);
        }
        std::cout << "| " << parityLabel(parity) << " | " << row << " |\n";
    }

    std::cout << "\n### Dotted and triplet values\n\n";
    std::cout << "Swing 100 under (a), 120 BPM, 48 kHz: the first four onsets (exact) and the pair in ms.\n\n| "
                 "Value | step (samples) | onsets | pair (ms) |\n|---|---:|---|---|\n";
    for (const auto& v : {
             NoteValue::straight(1, 8),
             NoteValue::dotted(1, 8),
             NoteValue::triplet(1, 8),
             NoteValue::triplet(1, 16),
             NoteValue::dotted(1, 16),
         })
    {
        auto spec = specAt(120.0, 48000.0, 96000);
        spec.clock.swing = 100.0;
        spec.clock.value = v;
        const auto log = logOf(spec, heldKey(100000));
        std::string row;
        for (std::size_t i = 0; i < 4; ++i)
        {
            row += (i == 0 ? "" : ", ") + std::to_string(log.notes[i].on);
        }
        const double a = static_cast<double>(log.notes[1].on - log.notes[0].on) / 48.0;
        const double b = static_cast<double>(log.notes[2].on - log.notes[1].on) / 48.0;
        std::cout << "| " << valueName(v) << " | " << fixed(static_cast<double>(log.notes[2].on) / 2.0, 0) << " | "
                  << row << " | " << fixed(a, 2) << " + " << fixed(b, 2) << " |\n";
    }

    std::cout << "\n### The gate under swing\n\n";
    std::cout << "1/16 at 120 BPM, one key: the long and short steps' note lengths (samples), and the notes that "
                 "end after the next note starts (an overlap, which Mono Legato would play legato).\n\n| Swing | Gate "
                 "| own length: long, short | overlaps | straight length: long, short | overlaps "
                 "|\n|---:|---:|---|---:|---|---:|\n";
    for (const double swing : {100.0, 200.0})
    {
        for (const double gate : {0.5, 0.9, 1.0})
        {
            std::cout << "| " << fixed(swing, 0) << " | " << fixed(gate * 100.0, 0) << "%";
            for (const auto rule : {GateLength::ownStep, GateLength::straightStep})
            {
                auto spec = specAt(120.0, 48000.0, 48000);
                spec.clock.swing = swing;
                spec.clock.gate = gate;
                spec.clock.gateLength = rule;
                const auto log = logOf(spec, heldKey(50000));
                std::size_t overlaps = 0;
                for (std::size_t i = 0; i + 1 < log.notes.size(); ++i)
                {
                    overlaps += log.notes[i].off > log.notes[i + 1].on ? 1U : 0U;
                }
                std::cout << " | " << (log.notes[0].off - log.notes[0].on) << ", "
                          << (log.notes[1].off - log.notes[1].on) << " | " << overlaps << "/" << (log.notes.size() - 1);
            }
            std::cout << " |\n";
        }
    }
}

// --- 6. The onset's fraction ---------------------------------------------------------------------

/// The phase (radians) of a sine at `hz` in x[from, from + n), by projection.
double phaseOf(std::span<const float> x, std::size_t from, std::size_t n, double hz, double fs)
{
    double s = 0.0;
    double c = 0.0;
    for (std::size_t i = 0; i < n; ++i)
    {
        const double w = 2.0 * std::numbers::pi * hz * static_cast<double>(i) / fs;
        s += static_cast<double>(x[from + i]) * std::sin(w);
        c += static_cast<double>(x[from + i]) * std::cos(w);
    }
    return std::atan2(c, s);
}

void printSince()
{
    std::cout << "\n## 6. The onset's fraction of a sample\n\n";
    auto spec = specAt(93.0, 44100.0, std::size_t{44100} * 60);
    spec.clock.value = NoteValue::triplet(1, 8);
    spec.hostBlock = 4096;
    const auto log = logOf(spec, heldKey(std::size_t{44100} * 61));
    double sum = 0.0;
    double worst = 0.0;
    std::size_t whole = 0;
    for (const auto& n : log.notes)
    {
        sum += n.since;
        worst = std::max(worst, n.since);
        whole += n.since < 1e-9 ? 1U : 0U;
    }
    std::cout << "1/8T at 93 BPM, 44.1 kHz, one minute: " << log.notes.size() << " steps; " << whole
              << " on a whole sample; the onset sample follows the exact time by "
              << fixed(sum / static_cast<double>(log.notes.size()), 3) << " samples on average and " << fixed(worst, 3)
              << " at most (" << fixed(worst / 44.1 * 1000.0, 1) << " µs).\n\n";

    std::cout << "What passing it to the oscillators (`OscillatorSlot::noteOn(since)`, which exists) would "
                 "change: a note from silence (Retrig on, Phase 0, hard left), started at the onset sample with and "
                 "without `since`, for each of the 30 fractions k/31. Without it, the note starts up to a sample "
                 "late: a time error of since / fs. The difference between the two renders after the minBLEP's "
                 "first 64 samples, RMS against the note's own RMS, worst over the fractions, is what the jitter "
                 "changes in the waveform. With it, the phase measured by projection "
                 "over 100 ms has moved by exactly 2 pi f since / fs (the residual, as a time).\n\n";
    std::cout
        << "| Waveform | Pitch | without: time error | the difference (RMS, re the note) | with: residual time error "
           "|\n|---|---:|---:|---:|---:|\n";
    using Slot = anoesis::dsp::OscillatorSlot<anoesis::dsp::minBlepTaps>;
    for (const auto shape : {anoesis::dsp::Waveform::sine, anoesis::dsp::Waveform::saw})
    {
        for (const float note : {69.0f, 81.0f, 105.0f})
        {
            const double hz = 440.0 * std::pow(2.0, (static_cast<double>(note) - 69.0) / 12.0);
            const auto renderNote = [&](float since)
            {
                Slot slot{anoesis::test::d6::minBlepTable64()};
                slot.prepare({.sampleRate = 44100.0f, .maxBlockSize = 512, .numChannels = 2});
                slot.setWaveform(shape);
                slot.setPan(-1.0f);
                slot.reset();
                slot.noteOn(since);
                Buffer out{2, 4410 + 64};
                for (std::size_t start = 0; start < out.numSamples(); start += 512)
                {
                    slot.process(out.block().subBlock(start, std::min<std::size_t>(512, out.numSamples() - start)),
                                 note);
                }
                return out;
            };
            const auto plain = renderNote(0.0f);
            const double plainPhase = phaseOf(plain.channel(0), 64, 4410, hz, 44100.0);
            double largest = 0.0;
            double residual = 0.0;
            double power = 0.0;
            for (std::size_t i = 64; i < plain.numSamples(); ++i)
            {
                power += static_cast<double>(plain.channel(0)[i]) * static_cast<double>(plain.channel(0)[i]);
            }
            for (int r = 1; r < 31; ++r)
            {
                const float since = static_cast<float>(r) / 31.0f;
                const auto moved = renderNote(since);
                double error = 0.0;
                for (std::size_t i = 64; i < plain.numSamples(); ++i)
                {
                    const double d = static_cast<double>(plain.channel(0)[i] - moved.channel(0)[i]);
                    error += d * d;
                }
                largest = std::max(largest, std::sqrt(error / power));
                const double shift = phaseOf(moved.channel(0), 64, 4410, hz, 44100.0) - plainPhase;
                const double expected = 2.0 * std::numbers::pi * hz * static_cast<double>(since) / 44100.0;
                residual = std::max(residual, std::abs(std::remainder(shift - expected, 2.0 * std::numbers::pi)));
            }
            std::cout << "| " << (shape == anoesis::dsp::Waveform::sine ? "sine" : "saw") << " | " << fixed(hz, 0)
                      << " Hz | " << fixed(30.0 / 31.0 / 44100.0 * 1e6, 1) << " µs | "
                      << fixed(20.0 * std::log10(largest), 1) << " dB | "
                      << fixed(residual / (2.0 * std::numbers::pi * hz) * 1e6, 4) << " µs |\n";
        }
    }
}

// --- 7. Event order ------------------------------------------------------------------------------

void printOrder()
{
    std::cout << "\n## 7. Event order at one sample\n\n";
    std::cout << "Gate 100%, Swing 200 under (a), 1/16 at 120 BPM. C3 E3 held from 0; at step 2's sample (12000) "
                 "the chord changes to G3 C4, the host sending the offs first or the ons first. The voice events "
                 "at 12000, in order.\n\n| Host order | events at 12000 | the whole run the same |\n|---|---|---|\n";
    auto spec = specAt(120.0, 48000.0, 30000);
    spec.clock.gate = 1.0;
    spec.clock.swing = 200.0;
    std::vector<std::vector<TimedEvent>> runs;
    for (const bool offsFirst : {true, false})
    {
        auto keys = chordOn(0, {c3, e3});
        if (offsFirst)
        {
            anoesis::test::arp_pattern::append(keys, chordOff(12000, {c3, e3}));
            anoesis::test::arp_pattern::append(keys, chordOn(12000, {g3, c4}));
        }
        else
        {
            anoesis::test::arp_pattern::append(keys, chordOn(12000, {g3, c4}));
            anoesis::test::arp_pattern::append(keys, chordOff(12000, {c3, e3}));
        }
        sortScript(keys);
        runs.push_back(eventsOf(spec, keys));
    }
    for (std::size_t r = 0; r < 2; ++r)
    {
        std::string row;
        for (const auto& e : runs[r])
        {
            if (e.at == 12000)
            {
                row += (row.empty() ? "" : ", ") +
                       std::string{e.event.kind == anoesis::dsp::VoiceEventKind::noteOn ? "on " : "off "} +
                       anoesis::test::arp_pattern::noteName(e.event.value);
            }
        }
        bool same = runs[0].size() == runs[1].size();
        for (std::size_t i = 0; same && i < runs[0].size(); ++i)
        {
            same = runs[0][i].at == runs[1][i].at && runs[0][i].event.value == runs[1][i].event.value &&
                   runs[0][i].event.kind == runs[1][i].event.kind;
        }
        std::cout << "| " << (r == 0 ? "offs first" : "ons first") << " | " << row << " | " << (same ? "yes" : "no")
                  << " |\n";
    }
}

// --- 8. External clock ---------------------------------------------------------------------------

void printExternal()
{
    std::cout << "\n## 8. An external clock (R1)\n\n";
    std::cout << "Up over C3 E3 G3, Gate as shown, 48 kHz; 24 ticks. The host tempo (120 BPM, 1/16: 6000 samples) "
                 "is the first note's length under \"last interval\". Overlaps: notes still sounding at the next "
                 "note-on. Gate's error: |note length - Gate x the interval to the next tick|, in % of that "
                 "interval, for the first note (which has no interval before it) and the worst of the rest.\n\n| "
                 "Ticks | Gate | last interval: overlaps | first | rest | tempo's length: overlaps | first | rest | "
                 "until the next tick: overlaps | first | rest |\n|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|"
                 "---:|\n";
    anoesis::dsp::Random rng{5};
    struct Train
    {
        const char* name;
        std::vector<std::uint64_t> ticks;
    };
    std::vector<Train> trains;
    const auto make = [](const char* name, auto interval)
    {
        Train t{.name = name, .ticks = {}};
        std::uint64_t at = 1000;
        for (std::size_t i = 0; i < 24; ++i)
        {
            t.ticks.push_back(at);
            at += interval(i);
        }
        return t;
    };
    trains.push_back(make("steady, 6000", [](std::size_t) { return std::uint64_t{6000}; }));
    trains.push_back(make("speeding up, 6000 → 3000", [](std::size_t i) { return std::uint64_t{6000 - (i * 130)}; }));
    trains.push_back(make("slowing down, 3000 → 6000", [](std::size_t i) { return std::uint64_t{3000 + (i * 130)}; }));
    trains.push_back(make("jittered, 4000 ± 400",
                          [&](std::size_t) { return static_cast<std::uint64_t>(3600 + (rng.nextUint32() % 801U)); }));
    for (const auto& train : trains)
    {
        for (const double gate : {0.5, 0.9})
        {
            std::cout << "| " << train.name << " | " << fixed(gate * 100.0, 0) << "%";
            for (const auto rule : {ExternalGate::lastInterval, ExternalGate::tempoLength, ExternalGate::untilNextTick})
            {
                auto spec = specAt(120.0, 48000.0, static_cast<std::size_t>(train.ticks.back() + 8000));
                spec.clock.source = TimeSource::external;
                spec.clock.externalGate = rule;
                spec.clock.gate = gate;
                spec.ticks = train.ticks;
                auto keys = chordOn(0, {c3, e3, g3});
                sortScript(keys);
                const auto log = logOf(spec, keys);
                std::size_t overlaps = 0;
                double error = 0.0;
                double first = 0.0;
                for (std::size_t i = 0; i + 1 < log.notes.size(); ++i)
                {
                    overlaps += log.notes[i].off > log.notes[i + 1].on ? 1U : 0U;
                    const auto interval = static_cast<double>(log.notes[i + 1].on - log.notes[i].on);
                    const auto len = static_cast<double>(log.notes[i].off - log.notes[i].on);
                    const double e = std::abs(len - (gate * interval)) / interval * 100.0;
                    if (i == 0)
                    {
                        first = e;
                    }
                    else
                    {
                        error = std::max(error, e);
                    }
                }
                std::cout << " | " << overlaps << " | " << fixed(first, 1) << "% | " << fixed(error, 1) << "%";
            }
            std::cout << " |\n";
        }
    }
}

// --- 9. The transport ----------------------------------------------------------------------------

void printTransport()
{
    std::cout << "\n## 9. The transport and the position\n\n";
    anoesis::dsp::Random rng{3};
    std::size_t atPress = 0;
    std::size_t presses = 0;
    for (int i = 0; i < 200; ++i)
    {
        const std::uint64_t at = rng.nextUint32() % 40000U;
        auto const spec = specAt(120.0, 48000.0, 60000);
        const auto log = logOf(spec, {press(at, c3), lift(at + 13000, c3)});
        atPress += (!log.notes.empty() && log.notes[0].on == at && log.notes[1].on == at + 6000) ? 1U : 0U;
        ++presses;
    }
    std::cout << "- **The first step at the press (S7):** " << atPress << " of " << presses
              << " random presses play their first note at the press's sample and the next 6000 samples later.\n";
    const auto script = busyScript();
    std::size_t same = 0;
    std::size_t total = 0;
    for (const auto position : {Position::phase64, Position::exactRatio})
    {
        for (const auto parity : {SwingParity::sequence, SwingParity::wrapResets})
        {
            auto spec = specAt(120.0, 48000.0, 76000);
            spec.audio = true;
            spec.logCapacity = 0;
            spec.clock.position = position;
            spec.clock.parity = parity;
            spec.clock.swing = 80.0;
            const auto a = renderClock(spec, script);
            spec.host.playing = false;
            const auto b = renderClock(spec, script);
            spec.host.playing = true;
            spec.host.ppqOffset = 7.3;
            spec.host.locateAt = 30000;
            spec.host.locateBy = -3.0;
            const auto c = renderClock(spec, script);
            same += bitIdentical(a.out, b.out) ? 1U : 0U;
            same += bitIdentical(a.out, c.out) ? 1U : 0U;
            total += 2;
        }
    }
    std::cout << "- **The transport stopped, and the position anywhere or jumping (S8, S11):** " << same << " of "
              << total
              << " renders are the same to the bit as with the transport playing from 0 (the 64-bit phase and the "
                 "exact ratio, Swing 80 by the sequence's step or reset at Wrap). Only the host-grid parity and the "
                 "correction read the position.\n";
    StepClock clock;
    const ClockSettings defaults;
    clock.configure(defaults, 48000.0);
    std::cout << "- **No tempo yet (S13):** " << fixed(clock.bpm(), 0) << " BPM, " << fixed(clock.samplesPerStep(), 0)
              << " samples a 1/16 step at 48 kHz.\n";
}

// --- 10. Renders ---------------------------------------------------------------------------------

void printRenders()
{
    std::cout << "\n## 10. Renders, block sizes and allocation\n\n";
    const auto script = busyScript();
    std::size_t combos = 0;
    std::size_t identical = 0;
    std::size_t allocations = 0;
    std::size_t standIn = 0;
    std::size_t standInTotal = 0;
    const auto settingsList = []
    {
        std::vector<ClockSettings> list;
        for (const auto position : {Position::phase64, Position::exactRatio})
        {
            for (const auto rule : {TempoRule::keepPhase, TempoRule::nextStep, TempoRule::restart})
            {
                for (const auto gateTempo : {GateTempo::moves, GateTempo::fixed})
                {
                    for (const auto law : {SwingLaw::quarterPair, SwingLaw::tripletAt100, SwingLaw::centred})
                    {
                        for (const auto length : {GateLength::ownStep, GateLength::straightStep})
                        {
                            ClockSettings c;
                            c.position = position;
                            c.tempoRule = rule;
                            c.gateTempo = gateTempo;
                            c.law = law;
                            c.gateLength = length;
                            c.swing = 140.0;
                            c.gate = 0.8;
                            list.push_back(c);
                        }
                    }
                }
            }
        }
        return list;
    }();
    for (const auto& c : settingsList)
    {
        for (const auto& host : {
                 HostTimeline{.from = 120.0, .to = 131.0, .begin = 30011, .end = 30011},
                 HostTimeline{.from = 120.0, .to = 150.0, .begin = 10000, .end = 60000},
             })
        {
            std::vector<Buffer> outs;
            for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
            {
                auto spec = specAt(120.0, 48000.0, 76000);
                spec.host = host;
                spec.host.sampleRate = 48000.0;
                spec.clock = c;
                spec.hostBlock = block;
                spec.audio = true;
                spec.logCapacity = 0;
                const auto r = renderClock(spec, script);
                allocations += r.allocations;
                outs.push_back(r.out);
            }
            ++combos;
            identical += (bitIdentical(outs[0], outs[1]) && bitIdentical(outs[0], outs[2])) ? 1U : 0U;
        }
        auto steady = c;
        steady.swing = c.law == SwingLaw::centred ? 100.0 : 0.0;
        steady.gate = 0.5;
        for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
        {
            auto spec = specAt(120.0, 48000.0, 76000);
            spec.clock = steady;
            spec.hostBlock = block;
            spec.audio = true;
            spec.logCapacity = 0;
            anoesis::dsp::sequencing::PatternSettings const ps;
            const auto a = renderClock(spec, script);
            const auto b = anoesis::test::arp_pattern::renderLibrary(ps, script, 76000, block);
            standIn += bitIdentical(a.out, b.out) ? 1U : 0U;
            ++standInTotal;
        }
    }
    std::cout << "- **Block sizes:** " << identical << " of " << combos
              << " settings (2 positions x 3 tempo rules x 2 gate-tempo rules x 3 laws x 2 gate lengths, Swing 140, "
                 "Gate 80%, under a tempo step at a sample inside a block and under a ramp sent as sample-accurate "
                 "events) render the same to the bit at host blocks of 1, 37 and 4096.\n";
    std::cout << "- **The stand-in clock:** " << standIn << " of " << standInTotal
              << " renders at straight swing (0, or 100 under law (c)), Gate 50%, 120 BPM, 48 kHz are task 2's "
                 "stand-in on the library to the bit.\n";
    std::cout << "- **Allocation:** " << allocations << " allocations over every render.\n";

    // A ramp reported per block depends on the block size: how much.
    auto spec = specAt(120.0, 48000.0, 76000);
    spec.host = {.from = 120.0, .to = 150.0, .begin = 10000, .end = 60000, .sampleRate = 48000.0};
    spec.delivery = TempoDelivery::perBlock;
    spec.audio = true;
    spec.logCapacity = 0;
    std::vector<Buffer> outs;
    for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
    {
        spec.hostBlock = block;
        outs.push_back(renderClock(spec, script).out);
    }
    const auto d = anoesis::test::arp_pattern::difference(outs[0], outs[2]);
    std::cout << "- **A ramp reported once per block** is not the same across block sizes (as tempo-sync.md found "
                 "for the LFOs): blocks of 1 and 4096 first differ at sample "
              << d.first << ", by up to " << fixed(d.peakDb, 1) << " dBFS.\n";
}

} // namespace

TEST_CASE("Arp clock: the candidates, measured", "[.][arp-clock-report]")
{
    std::cout << "# The arpeggiator's clock (M1.6 task 3, stage 1)\n";
    printPositions();
    printTempoStep();
    printRamp();
    printGate();
    printSwing();
    printSince();
    printOrder();
    printExternal();
    printTransport();
    printRenders();
    SUCCEED();
}
