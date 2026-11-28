// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The arpeggiator's clock as built (M1.6 task 3, stage 2; docs/dsp/
// arpeggiator-clock.md, "As built"): dsp::UInt128's helpers, ArpClock and
// Arpeggiator in dsp::sequencing, pinned against exact integer oracles and,
// bit for bit, against the stage-1 prototype in its decided settings,
// through the real VoiceAllocator at host blocks 1/37/4096.

#include "arp_clock_library.hpp"

#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/math/random.hpp>
#include <anoesis/dsp/math/wide.hpp>
#include <anoesis/dsp/sequencing/arp_clock.hpp>
#include <anoesis/dsp/sequencing/arpeggiator.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace
{

using namespace anoesis::test::arp_clock;
using anoesis::dsp::NoteValue;
using anoesis::test::bitIdentical;
using anoesis::test::arp_pattern::append;
using anoesis::test::arp_pattern::chordOff;
using anoesis::test::arp_pattern::chordOn;
using anoesis::test::arp_pattern::lift;
using anoesis::test::arp_pattern::press;
using anoesis::test::arp_pattern::ScriptKey;
using anoesis::test::arp_pattern::sortScript;
using Catch::Matchers::WithinULP;
namespace ds = anoesis::dsp::sequencing;

const std::span<const ds::ArpKey> noKeys{};
const ds::ArpInput noInput{};

constexpr int c3 = 48;
constexpr int e3 = 52;
constexpr int g3 = 55;
constexpr int c4 = 60;

std::vector<ScriptKey> busyScript()
{
    std::vector<ScriptKey> s;
    append(s, chordOn(1000, {c3, e3, g3}));
    s.push_back(press(20500, c4));
    s.push_back(lift(31000, e3));
    append(s, chordOff(44000, {c3, g3, c4}));
    s.push_back(press(50000, g3));
    s.push_back(press(50120, c3));
    s.push_back(press(50250, e3));
    append(s, chordOff(62000, {g3, c3, e3}));
    append(s, chordOn(62000, {c4, e3}));
    append(s, chordOff(75000, {c4, e3}));
    sortScript(s);
    return s;
}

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
    r.logCapacity = 0;
    r.clock.endOverruns = true; // the library ends overruns (task 5)
    return r;
}

constexpr std::uint64_t ceilDiv(std::uint64_t a, std::uint64_t b)
{
    return (a + b - 1) / b;
}

/// The same events at the same absolute samples (the offsets within a
/// block follow from the samples and the block size).
bool sameEvents(const std::vector<TimedEvent>& a, const std::vector<TimedEvent>& b)
{
    if (a.size() != b.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        if (a[i].at != b[i].at || a[i].event.kind != b[i].event.kind || a[i].event.value != b[i].event.value ||
            a[i].event.velocity != b[i].event.velocity)
        {
            return false;
        }
    }
    return true;
}

std::vector<std::uint64_t> onsets(const std::vector<PlayedNote>& notes)
{
    std::vector<std::uint64_t> out;
    out.reserve(notes.size());
    for (const auto& n : notes)
    {
        out.push_back(n.on);
    }
    return out;
}

/// The decided settings with a few values varied, for the comparisons.
std::vector<ClockSettings> decidedVariants()
{
    std::vector<ClockSettings> list;
    for (const double gate : {0.0, 0.3333, 0.5, 0.9, 1.0})
    {
        for (const double swing : {0.0, 37.5, 140.0, 200.0})
        {
            ClockSettings c;
            c.gate = gate;
            c.swing = swing;
            list.push_back(c);
        }
    }
    ClockSettings t;
    t.value = NoteValue::triplet(1, 8);
    t.swing = 60.0;
    list.push_back(t);
    t.value = NoteValue::dotted(1, 16);
    list.push_back(t);
    ClockSettings ms;
    ms.source = TimeSource::milliseconds;
    ms.milliseconds = 97.3;
    ms.swing = 80.0;
    list.push_back(ms);
    return list;
}

} // namespace

TEST_CASE("UInt128: the product, sum and difference are exact, and every division path agrees", "[dsp][math][wide]")
{
    using anoesis::dsp::UInt128;
    anoesis::dsp::Random rng{17};
    for (int i = 0; i < 20000; ++i)
    {
        const std::uint64_t a = (static_cast<std::uint64_t>(rng.nextUint32()) << 32U) | rng.nextUint32();
        const std::uint64_t b = (static_cast<std::uint64_t>(rng.nextUint32()) << 32U) | rng.nextUint32();
        const std::uint64_t d = std::max<std::uint64_t>(b | 1U, 2);
        const UInt128 x{.hi = a % d, .lo = b};
        const auto p = anoesis::dsp::divModPortable(x, d);
        const auto n = anoesis::dsp::divModWide(x, d);
        REQUIRE(p.quotient == n.quotient);
        REQUIRE(p.remainder == n.remainder);
        REQUIRE(p.remainder < d);
        REQUIRE(anoesis::dsp::addWide(anoesis::dsp::mulWide(p.quotient, d), {.hi = 0, .lo = p.remainder}) == x);
        // The prototype's helpers, which stage 1 measured with, agree too.
        const auto proto = divMod({.hi = x.hi, .lo = x.lo}, d);
        REQUIRE(proto.quotient == n.quotient);
        REQUIRE(anoesis::dsp::divCeilWide(x, d) == n.quotient + (n.remainder != 0 ? 1U : 0U));
    }
    STATIC_CHECK(anoesis::dsp::mulWide(0xFFFFFFFFFFFFFFFFU, 0xFFFFFFFFFFFFFFFFU) ==
                 UInt128{.hi = 0xFFFFFFFFFFFFFFFEU, .lo = 1});
    STATIC_CHECK(anoesis::dsp::subWide(UInt128{.hi = 1, .lo = 0}, UInt128{.hi = 0, .lo = 1}) ==
                 UInt128{.hi = 0, .lo = 0xFFFFFFFFFFFFFFFFU});
    STATIC_CHECK(anoesis::dsp::addWide(UInt128{.hi = 0, .lo = 0xFFFFFFFFFFFFFFFFU}, UInt128{.hi = 0, .lo = 1}) ==
                 UInt128{.hi = 1, .lo = 0});
    STATIC_CHECK(anoesis::dsp::divModPortable(UInt128{.hi = 2, .lo = 5}, 3).remainder == 1); // (2^65 + 5) mod 3
}

TEST_CASE("ArpClock: Gate and Swing as exact units, the law, and the settings held to their ranges",
          "[dsp][sequencing][arp-clock-library]")
{
    ds::ArpClock clock;
    clock.prepare(48000.0);
    ds::ArpClockSettings s;
    for (const auto& [swing, delay] : {
             std::pair{0.0, 0},
             std::pair{50.0, 15000},
             std::pair{100.0, 30000},
             std::pair{200.0, 60000},
             std::pair{250.0, 60000},
             std::pair{-3.0, 0},
             std::pair{12.34, 3702},
         })
    {
        CAPTURE(swing);
        s.swing = swing;
        clock.setSettings(s, 0);
        CHECK(clock.swingDelay() == delay); // s/400 of a step, in 1/120000, kept to 0.01
    }
    for (const auto& [gate, units] : {
             std::pair{0.5, 5000},
             std::pair{0.12345, 1235},
             std::pair{1.5, 10000},
             std::pair{-0.2, 0},
             std::pair{1.0, 10000},
         })
    {
        CAPTURE(gate);
        s.gate = gate;
        clock.setSettings(s, 0);
        CHECK(clock.gate() == units); // 0.01 % steps
    }
    // The odd steps swing, counted from the start; each step's own length.
    s.gate = 0.5;
    s.swing = 200.0;
    clock.setSettings(s, 0);
    CHECK_FALSE(clock.swung(0));
    CHECK(clock.swung(1));
    CHECK_FALSE(clock.swung(2));
    CHECK(clock.onsetUnits(1) == ds::ArpClock::unitsPerStep + (60000 * ds::ArpClock::gateUnitsPerFraction));
    CHECK(clock.lengthUnits(0) == 180000);
    CHECK(clock.lengthUnits(1) == 60000);
    CHECK(clock.gateEndUnits(0) == 5000 * 180000);
    // 120 BPM until a tempo arrives; bad reports are ignored.
    CHECK_THAT(clock.bpm(), WithinULP(120.0, 0));
    CHECK_THAT(clock.samplesPerStep(), WithinULP(6000.0, 0));
    clock.setTempo(0.0, 0);
    clock.setTempo(std::numeric_limits<double>::quiet_NaN(), 0);
    CHECK_THAT(clock.bpm(), WithinULP(120.0, 0));
    clock.setTempo(150.0, 0);
    CHECK_THAT(clock.samplesPerStep(), WithinULP(4800.0, 0));
    // The step is never shorter than 2 samples (the increment stays below 2^63).
    s.source = ds::ArpTimeSource::milliseconds;
    s.milliseconds = 0.001;
    clock.setSettings(s, 0);
    CHECK_THAT(clock.samplesPerStep(), WithinULP(2.0, 0));
    CHECK(clock.phaseIncrement() == std::uint64_t{1} << 63U);
    s.milliseconds = 0.031; // 1.488 samples
    clock.setSettings(s, 0);
    CHECK(clock.phaseIncrement() == std::uint64_t{1} << 63U);
    s.milliseconds = 0.125; // 6 samples
    clock.setSettings(s, 0);
    CHECK(clock.phaseIncrement() == (0xFFFFFFFFFFFFFFFFU / 6) + 1);
    // reset(): 120 BPM again, stopped.
    clock.reset();
    CHECK_THAT(clock.bpm(), WithinULP(120.0, 0));
    CHECK_FALSE(clock.isRunning());
}

TEST_CASE("Arpeggiator: three hours at 1/8T, 93 BPM, 44.1 kHz put every step and every gate end on its sample",
          "[dsp][sequencing][arp-clock-library]")
{
    constexpr std::uint64_t length = 476280000;
    constexpr std::size_t steps = 50220;
    const auto run = [&](double swing, double gate)
    {
        auto spec = specAt(93.0, 44100.0, length);
        spec.clock.value = NoteValue::triplet(1, 8);
        spec.clock.swing = swing;
        spec.clock.gate = gate;
        spec.hostBlock = 4096;
        return notesOf(libraryEventsOf(spec, heldKey(length + 1)));
    };
    const auto straight = run(0.0, 0.5);
    REQUIRE(straight.size() == steps);
    std::size_t wrong = 0;
    for (std::uint64_t k = 0; k < steps; ++k)
    {
        wrong += (straight[k].on != ceilDiv(k * 294000, 31) || straight[k].off != ceilDiv(((2 * k) + 1) * 147000, 31))
                     ? 1U
                     : 0U;
    }
    CHECK(wrong == 0);
    // Swing 50 (the odd steps 1/8 of a step late), Gate 37.5% of each own length.
    const auto swung = run(50.0, 0.375);
    REQUIRE(swung.size() == steps);
    wrong = 0;
    for (std::uint64_t k = 0; k < steps; ++k)
    {
        const bool odd = (k % 2U) == 1U;
        const std::uint64_t on = ceilDiv(((64 * k) + (odd ? 8U : 0U)) * 294000, std::uint64_t{1984});
        const std::uint64_t off = ceilDiv(((64 * k) + (odd ? 29U : 27U)) * 294000, std::uint64_t{1984});
        wrong += (swung[k].on != on || swung[k].off != off) ? 1U : 0U;
    }
    CHECK(wrong == 0);
}

TEST_CASE("Arpeggiator: every whole-sample step is on its sample (the increment rounded up)",
          "[dsp][sequencing][arp-clock-library]")
{
    // 4800 and 6000 samples a step: 2^64 / L rounds down to nearest at
    // 4800, which stage 1 found a sample late at every step.
    for (const auto& [bpm, step] : {std::pair{150.0, std::uint64_t{4800}}, std::pair{120.0, std::uint64_t{6000}}})
    {
        CAPTURE(bpm);
        const auto notes = notesOf(libraryEventsOf(specAt(bpm, 48000.0, 480000), heldKey(500000)));
        REQUIRE(notes.size() == 480000 / step);
        for (std::uint64_t k = 0; k < notes.size(); ++k)
        {
            REQUIRE(notes[k].on == k * step);
            REQUIRE(notes[k].off == (k * step) + (step / 2));
        }
    }
}

TEST_CASE("Arpeggiator: the stage-1 prototype in its decided settings, to the bit, at host blocks 1/37/4096",
          "[dsp][sequencing][arp-clock-library]")
{
    // The busy script under each variant, with a tempo step at a sample
    // inside a block, and under a ramp sent sample-accurately and once per
    // block: the voice events and the audio through the real allocator.
    const auto script = busyScript();
    std::size_t renders = 0;
    for (const auto& c : decidedVariants())
    {
        for (const auto& host : {
                 HostTimeline{.from = 120.0, .to = 120.0},
                 HostTimeline{.from = 120.0, .to = 131.0, .begin = 30011, .end = 30011},
                 HostTimeline{.from = 120.0, .to = 150.0, .begin = 10000, .end = 60000},
             })
        {
            for (const auto delivery : {TempoDelivery::events, TempoDelivery::perBlock})
            {
                for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
                {
                    CAPTURE(c.gate, c.swing, static_cast<int>(c.source), host.to, host.end, static_cast<int>(delivery),
                            block);
                    auto spec = specAt(120.0, 48000.0, 76000);
                    spec.host = host;
                    spec.host.sampleRate = 48000.0;
                    spec.clock = c;
                    spec.clock.endOverruns = true;
                    spec.delivery = delivery;
                    spec.hostBlock = block;
                    spec.pattern.mode = ds::ArpMode::upDown;
                    spec.pattern.octaves = 2;
                    REQUIRE(sameEvents(libraryEventsOf(spec, script), eventsOf(spec, script)));
                    if (block != 37 && c.gate > 0.0)
                    {
                        spec.audio = true;
                        const auto lib = renderLibraryClock(spec, script);
                        const auto proto = renderClock(spec, script);
                        REQUIRE(bitIdentical(lib.out, proto.out));
                        REQUIRE(lib.allocations == 0);
                        REQUIRE(lib.overflow == 0);
                        ++renders;
                    }
                }
            }
        }
    }
    CHECK(renders > 100);
}

TEST_CASE("Arpeggiator: every Time value at five tempos and three rates is the prototype's, to the bit",
          "[dsp][sequencing][arp-clock-library]")
{
    std::size_t runs = 0;
    for (const auto& value : anoesis::dsp::syncNoteValues)
    {
        if (value.wholeNotes() > anoesis::dsp::Ratio{3, 2})
        {
            continue;
        }
        for (const double bpm : {93.0, 93.75, 120.0, 128.5, 174.0})
        {
            for (const double fs : {44100.0, 48000.0, 96000.0})
            {
                auto spec = specAt(bpm, fs, static_cast<std::size_t>(fs * 6.0));
                spec.hostBlock = 4096;
                spec.clock.value = value;
                spec.clock.gate = 0.3333;
                spec.clock.swing = 37.5;
                const auto script = heldKey(static_cast<std::uint64_t>(fs * 7.0));
                REQUIRE(sameEvents(libraryEventsOf(spec, script), eventsOf(spec, script)));
                ++runs;
            }
        }
    }
    CHECK(runs == 22 * 15);
}

TEST_CASE("Arpeggiator: a tempo step keeps the phase within the step and moves a sounding note's end",
          "[dsp][sequencing][arp-clock-library]")
{
    // 120 -> 140 at sample 19800, 0.3 into step 3: step 4 at 23400, then
    // 23400 + j x 36000/7.
    auto spec = specAt(120.0, 48000.0, 60000);
    spec.host = {.from = 120.0, .to = 140.0, .begin = 19800, .end = 19800, .sampleRate = 48000.0};
    std::vector<std::uint64_t> expect{0, 6000, 12000, 18000};
    for (std::uint64_t j = 0; 23400 + ceilDiv(j * 36000, 7) < 60000; ++j)
    {
        expect.push_back(23400 + ceilDiv(j * 36000, 7));
    }
    for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
    {
        spec.hostBlock = block;
        CHECK(onsets(notesOf(libraryEventsOf(spec, heldKey(70000)))) == expect);
    }
    // 120 -> 60 1000 samples into step 1 at Gate 50%: the end moves from
    // 9000 to 11000 (2000 samples of gate left at 120 are 4000 at 60).
    spec = specAt(120.0, 48000.0, 20000);
    spec.host = {.from = 120.0, .to = 60.0, .begin = 7000, .end = 7000, .sampleRate = 48000.0};
    CHECK(notesOf(libraryEventsOf(spec, heldKey(30000)))[1].off == 11000);
}

TEST_CASE("Arpeggiator: Gate 100% is off before on; Gate 0 is silent and still advances the pattern",
          "[dsp][sequencing][arp-clock-library]")
{
    auto spec = specAt(120.0, 48000.0, 30000);
    spec.clock.gate = 1.0;
    spec.clock.swing = 120.0;
    const auto events = libraryEventsOf(spec, heldKey(40000));
    std::size_t pairs = 0;
    for (std::size_t i = 1; i < events.size(); ++i)
    {
        if (events[i].event.kind == anoesis::dsp::VoiceEventKind::noteOn && events[i - 1].at == events[i].at)
        {
            CHECK(events[i - 1].event.kind == anoesis::dsp::VoiceEventKind::noteOff);
            ++pairs;
        }
    }
    CHECK(pairs == 4);

    // Up over C3 E3 G3: Gate 0 for the first two steps, then 50%. The third
    // step plays G3: the silent steps still moved the pattern on.
    ds::Arpeggiator arp{7};
    ds::ArpClockSettings c;
    c.gate = 0.0;
    arp.setClock(c);
    arp.prepare(48000.0);
    std::array<anoesis::dsp::VoiceEvent, 64> out{};
    const std::array<ds::ArpKey, 3> keys{
        ds::ArpKey{.offset = 0, .on = true, .key = c3, .velocity = 100},
        ds::ArpKey{.offset = 0, .on = true, .key = e3, .velocity = 100},
        ds::ArpKey{.offset = 0, .on = true, .key = g3, .velocity = 100},
    };
    CHECK(arp.process(12000, keys, noInput, out).count == 0);
    c.gate = 0.5;
    arp.setClock(c);
    const auto written = arp.process(6000, noKeys, noInput, out);
    REQUIRE(written.count == 2);
    CHECK(out[0].kind == anoesis::dsp::VoiceEventKind::noteOn);
    CHECK(out[0].value == g3);
    CHECK(out[0].offset == 0);
    CHECK(out[1].offset == 3000);
}

TEST_CASE("Arpeggiator: settings changed between blocks: Time keeps the phase, Gate and Swing apply to new steps",
          "[dsp][sequencing][arp-clock-library]")
{
    ds::Arpeggiator arp{7};
    ds::ArpClockSettings c; // 1/16 at 120 BPM: 6000 samples
    arp.setClock(c);
    arp.prepare(48000.0);
    std::array<anoesis::dsp::VoiceEvent, 64> out{};
    const std::array<ds::ArpKey, 1> key{ds::ArpKey{.offset = 0, .on = true, .key = c3, .velocity = 100}};
    // Steps at 0 and 6000; at 9000 (half of step 1, its note sounding to
    // 9000 exactly, which ends here) Time becomes 1/8: the rest of step 1
    // is half of 12000, so step 2 at 15000.
    CHECK(arp.process(9000, key, noInput, out).count == 3);
    c.value = NoteValue::straight(1, 8);
    c.gate = 0.25;
    arp.setClock(c);
    const auto w = arp.process(20000, noKeys, noInput, out);
    REQUIRE(w.count >= 3);
    CHECK(out[0].kind == anoesis::dsp::VoiceEventKind::noteOff); // step 1's note, at its gate (9000)
    CHECK(out[0].offset == 0);
    CHECK(out[1].kind == anoesis::dsp::VoiceEventKind::noteOn);
    CHECK(out[1].offset == 6000); // 15000
    CHECK(out[2].offset == 9000); // 15000 + 0.25 x 12000
}

TEST_CASE("Arpeggiator: an external clock steps at its ticks, restarts at a reset, and gates by the last interval",
          "[dsp][sequencing][arp-clock-library]")
{
    auto spec = specAt(120.0, 48000.0, 40000);
    spec.clock.source = TimeSource::external;
    spec.ticks = {1000, 6000, 11000, 16000, 21000, 24000, 27000, 30000};
    spec.resets = {22500}; // before the tick at 24000, which plays step 0 again
    auto keys = chordOn(0, {c3, e3, g3});
    sortScript(keys);
    for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
    {
        spec.hostBlock = block;
        const auto notes = notesOf(libraryEventsOf(spec, keys));
        REQUIRE(notes.size() == 8);
        std::vector<int> played;
        std::vector<std::uint64_t> lengths;
        for (const auto& n : notes)
        {
            played.push_back(n.key);
            lengths.push_back(n.off - n.on);
        }
        CHECK(onsets(notes) == std::vector<std::uint64_t>(spec.ticks.begin(), spec.ticks.end()));
        CHECK(played == std::vector<int>{c3, e3, g3, c3, e3, c3, e3, g3});
        CHECK(lengths == std::vector<std::uint64_t>{3000, 2500, 2500, 2500, 2500, 1500, 1500, 1500});
        CHECK(sameEvents(libraryEventsOf(spec, keys), eventsOf(spec, keys)));
    }
    // Swing on the odd ticks: a quarter of the last interval at Swing 100.
    spec.clock.swing = 100.0;
    spec.hostBlock = 512;
    CHECK(sameEvents(libraryEventsOf(spec, keys), eventsOf(spec, keys)));
    CHECK(notesOf(libraryEventsOf(spec, keys))[1].on == 6000 + 1250);
}

TEST_CASE("Arpeggiator: the first step is at the press; with Sync off, Time in ms ignores the tempo",
          "[dsp][sequencing][arp-clock-library]")
{
    anoesis::dsp::Random rng{3};
    for (int i = 0; i < 50; ++i)
    {
        const std::uint64_t at = rng.nextUint32() % 40000U;
        const auto notes =
            notesOf(libraryEventsOf(specAt(120.0, 48000.0, 60000), {press(at, c3), lift(at + 13000, c3)}));
        REQUIRE(notes.size() >= 2);
        CHECK(notes[0].on == at);
        CHECK(notes[1].on == at + 6000);
    }
    auto spec = specAt(120.0, 48000.0, 30001);
    spec.host = {.from = 120.0, .to = 60.0, .begin = 9000, .end = 9000, .sampleRate = 48000.0};
    spec.clock.source = TimeSource::milliseconds;
    spec.clock.milliseconds = 125.0;
    CHECK(onsets(notesOf(libraryEventsOf(spec, heldKey(40000)))) ==
          std::vector<std::uint64_t>{0, 6000, 12000, 18000, 24000, 30000});
}

TEST_CASE("Arpeggiator: at one sample, gate ends, keys, the empty-set check, then the step, in either host order",
          "[dsp][sequencing][arp-clock-library]")
{
    auto spec = specAt(120.0, 48000.0, 30000);
    spec.clock.gate = 1.0;
    spec.clock.swing = 200.0;
    auto offsFirst = chordOn(0, {c3, e3});
    append(offsFirst, chordOff(12000, {c3, e3}));
    append(offsFirst, chordOn(12000, {g3, c4}));
    sortScript(offsFirst);
    auto onsFirst = chordOn(0, {c3, e3});
    append(onsFirst, chordOn(12000, {g3, c4}));
    append(onsFirst, chordOff(12000, {c3, e3}));
    sortScript(onsFirst);
    const auto a = libraryEventsOf(spec, offsFirst);
    CHECK(sameEvents(a, libraryEventsOf(spec, onsFirst)));
    CHECK(sameEvents(a, eventsOf(spec, offsFirst)));
    std::vector<TimedEvent> at;
    for (const auto& e : a)
    {
        if (e.at == 12000)
        {
            at.push_back(e);
        }
    }
    REQUIRE(at.size() == 2);
    CHECK(at[0].event.kind == anoesis::dsp::VoiceEventKind::noteOff);
    CHECK(at[0].event.value == e3);
    CHECK(at[1].event.value == g3);
}

TEST_CASE("ArpClock: the onset's fraction of a sample", "[dsp][sequencing][arp-clock-library]")
{
    // 1/8T, 93 BPM, 44.1 kHz: step k is (31 - k x 294000 mod 31)/31 of a
    // sample before its onset sample (0 when whole, to the increment's
    // rounding).
    ds::ArpClock clock;
    ds::ArpClockSettings s;
    s.value = NoteValue::triplet(1, 8);
    clock.setSettings(s, 0);
    clock.prepare(44100.0);
    clock.setTempo(93.0, 0);
    clock.start(0);
    for (std::uint64_t k = 0; k < 200; ++k)
    {
        const std::uint64_t r = (k * 294000) % 31;
        const double expected = r == 0 ? 0.0 : static_cast<double>(31 - r) / 31.0;
        CHECK(clock.onsetSample(k) == ceilDiv(k * 294000, 31));
        CHECK(std::abs(clock.fractionOf(clock.onsetUnits(k)) - expected) < 1e-9);
    }
}

TEST_CASE("Arpeggiator: the loop always ends, and a full output buffer drops events without harm",
          "[dsp][sequencing][arp-clock-library]")
{
    // The shortest step (2 samples), Gate 100%, Swing 200 (a swung onset 1
    // sample in), Chord over 20 keys: a dense stream of events at shared
    // samples. Every note-on is paired with a note-off, and the stream is
    // the same at any block size.
    std::vector<std::vector<TimedEvent>> runs;
    for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
    {
        auto spec = specAt(120.0, 48000.0, 12000);
        spec.hostBlock = block;
        spec.clock.source = TimeSource::milliseconds;
        spec.clock.milliseconds = 0.0001;
        spec.clock.gate = 1.0;
        spec.clock.swing = 200.0;
        spec.pattern.mode = ds::ArpMode::chord;
        std::vector<ScriptKey> keys;
        for (int k = 0; k < 20; ++k)
        {
            keys.push_back(press(10, 40 + k));
            keys.push_back(lift(11000, 40 + k));
        }
        sortScript(keys);
        runs.push_back(libraryEventsOf(spec, keys));
    }
    CHECK(sameEvents(runs[0], runs[1]));
    CHECK(sameEvents(runs[0], runs[2]));
    std::size_t ons = 0;
    std::size_t offs = 0;
    for (const auto& e : runs[0])
    {
        ons += e.event.kind == anoesis::dsp::VoiceEventKind::noteOn ? 1U : 0U;
        offs += e.event.kind == anoesis::dsp::VoiceEventKind::noteOff ? 1U : 0U;
    }
    CHECK(ons > 20 * 3000);
    CHECK(ons == offs);

    // An output buffer of 4 events for a 20-note chord: the rest is dropped
    // and counted, and nothing writes past the buffer.
    ds::Arpeggiator arp{1};
    ds::ArpClockSettings c;
    c.gate = 0.5;
    arp.setPattern({.mode = ds::ArpMode::chord});
    arp.setClock(c);
    arp.prepare(48000.0);
    std::array<anoesis::dsp::VoiceEvent, 5> out{};
    std::array<ds::ArpKey, 20> chord{};
    for (std::size_t k = 0; k < chord.size(); ++k)
    {
        chord[k] = {.offset = 0, .on = true, .key = 40 + static_cast<int>(k), .velocity = 100};
    }
    const auto w = arp.process(512, chord, noInput, std::span{out}.first(4));
    CHECK(w.count == 4);
    CHECK(w.dropped == 16);
}

TEST_CASE("Arpeggiator: no allocation, and nothing out without keys", "[dsp][sequencing][arp-clock-library]")
{
    auto spec = specAt(120.0, 48000.0, 76000);
    spec.clock.swing = 90.0;
    spec.audio = true;
    for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
    {
        spec.hostBlock = block;
        CHECK(renderLibraryClock(spec, busyScript()).allocations == 0);
    }
    ds::Arpeggiator arp{1};
    arp.prepare(48000.0);
    std::array<anoesis::dsp::VoiceEvent, 8> out{};
    for (int i = 0; i < 100; ++i)
    {
        CHECK(arp.process(4096, noKeys, noInput, out).count == 0);
    }
}

TEST_CASE("Arpeggiator: a step whose position has passed plays at the block's first sample, never before it",
          "[dsp][sequencing][arp-clock-library]")
{
    // Swing 200 at 1/16: step 1 is due at 9000. At 7000 Swing goes to 0,
    // so step 1's position (6000) has passed: it plays at the next block's
    // first sample, and no offset falls outside the block.
    ds::Arpeggiator arp{1};
    ds::ArpClockSettings c;
    c.swing = 200.0;
    arp.setClock(c);
    arp.prepare(48000.0);
    std::array<anoesis::dsp::VoiceEvent, 32> out{};
    const std::array<ds::ArpKey, 1> key{ds::ArpKey{.offset = 0, .on = true, .key = c3, .velocity = 100}};
    CHECK(arp.process(7000, key, noInput, out).count == 2); // step 0's on and its off at 4500
    c.swing = 0.0;
    arp.setClock(c);
    const auto w = arp.process(4096, noKeys, noInput, out);
    REQUIRE(w.count >= 1);
    CHECK(out[0].kind == anoesis::dsp::VoiceEventKind::noteOn);
    CHECK(out[0].offset == 0);
    for (std::size_t i = 0; i < w.count; ++i)
    {
        CHECK(out[i].offset < 4096);
    }
}
