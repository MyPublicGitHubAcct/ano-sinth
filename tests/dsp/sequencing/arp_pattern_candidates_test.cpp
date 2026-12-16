// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The arpeggiator pattern's stage-1 prototype (M1.6 task 2;
// docs/dsp/arpeggiator-pattern.md), pinned: the held-note set, every mode's
// cycle under each candidate reading, Wrap, Random's draws, the step modes,
// the rules for a changing set, the end of a sequence, a loose chord, notes
// past the MIDI range; and the stand-in clock through the real
// VoiceAllocator, the same at host blocks of 1, 37 and 4096, with no
// allocation. The hidden report ("[arp-pattern-report]") measures the
// candidates against each other.

#include "arp_pattern_candidates.hpp"
#include "arp_pattern_support.hpp"

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace anoesis::test::arp_pattern;
using anoesis::test::bitIdentical;
using anoesis::test::Buffer;

namespace
{

constexpr int c3 = 48;
constexpr int d3 = 50;
constexpr int e3 = 52;
constexpr int g3 = 55;
constexpr int c4 = 60;
constexpr int e4 = 64;
constexpr int g4 = 67;

Settings mode(Mode m)
{
    Settings s;
    s.mode = m;
    return s;
}

std::vector<int> cycle(std::initializer_list<int> keys)
{
    return {keys};
}

/// `pattern` repeated to `steps` steps.
std::vector<int> repeated(const std::vector<int>& pattern, std::size_t steps)
{
    std::vector<int> out;
    out.reserve(steps);
    for (std::size_t i = 0; i < steps; ++i)
    {
        out.push_back(pattern[i % pattern.size()]);
    }
    return out;
}

} // namespace

TEST_CASE("Arp pattern: the held-note set keeps pitch order and press order", "[arp-pattern]")
{
    HeldNotes h;
    h.press(g3, 90);
    h.press(c3, 80);
    h.press(e3, 70);
    REQUIRE(h.size() == 3);
    CHECK(h.sorted(0) == c3);
    CHECK(h.sorted(1) == e3);
    CHECK(h.sorted(2) == g3);
    CHECK(h.pressed(0) == g3);
    CHECK(h.pressed(2) == e3);
    CHECK(h.newest() == e3);
    CHECK(h.velocityOf(c3) == 80);

    // A key pressed again moves to the end of the press order.
    h.press(g3, 50);
    CHECK(h.size() == 3);
    CHECK(h.pressed(0) == c3);
    CHECK(h.newest() == g3);
    CHECK(h.velocityOf(g3) == 50);

    h.release(c3);
    CHECK(h.size() == 2);
    CHECK(h.sorted(0) == e3);
    CHECK(!h.contains(c3));

    // Both words of the 128-bit set.
    h.press(0, 1);
    h.press(127, 127);
    CHECK(h.sorted(0) == 0);
    CHECK(h.sorted(3) == 127);
    CHECK(h.size() == 4);

    HeldNotes other = h;
    CHECK(other.sameAs(h));
    other.press(e3, 1); // e3 moves to the end: a different press order
    CHECK(!other.sameAs(h));
}

TEST_CASE("Arp pattern: the modes' registry is placed by enum, with unique keys", "[arp-pattern]")
{
    std::set<std::string> keys;
    for (const auto& row : modeRows)
    {
        keys.insert(row.key);
    }
    CHECK(keys.size() == modeCount);
}

TEST_CASE("Arp pattern: each mode's cycle on C3 E3 G3", "[arp-pattern]")
{
    const auto run = [](Mode m, Turns turns = Turns::plainSkipsEnds)
    {
        auto s = mode(m);
        s.turns = turns;
        return play(s, {c3, e3, g3}, 12);
    };
    CHECK(run(Mode::up) == repeated(cycle({c3, e3, g3}), 12));
    CHECK(run(Mode::down) == repeated(cycle({g3, e3, c3}), 12));
    CHECK(run(Mode::upDown) == repeated(cycle({c3, e3, g3, e3}), 12));
    CHECK(run(Mode::upDown2) == repeated(cycle({c3, e3, g3, g3, e3, c3}), 12));
    CHECK(run(Mode::downUp) == repeated(cycle({g3, e3, c3, e3}), 12));
    CHECK(run(Mode::downUp2) == repeated(cycle({g3, e3, c3, c3, e3, g3}), 12));

    // The other reading swaps the variants.
    CHECK(run(Mode::upDown, Turns::plainRepeatsEnds) == run(Mode::upDown2));
    CHECK(run(Mode::upDown2, Turns::plainRepeatsEnds) == run(Mode::upDown));
    CHECK(run(Mode::downUp2, Turns::plainRepeatsEnds) == run(Mode::downUp));

    // Ordered: the press order.
    CHECK(play(mode(Mode::ordered), {g3, c3, e3}, 6) == repeated(cycle({g3, c3, e3}), 6));
}

TEST_CASE("Arp pattern: one and two held keys", "[arp-pattern]")
{
    for (std::size_t m = 0; m < modeCount; ++m)
    {
        const auto s = mode(static_cast<Mode>(m));
        CAPTURE(m);
        CHECK(play(s, {e3}, 8) == repeated(cycle({e3}), 8));
    }
    CHECK(play(mode(Mode::upDown), {c3, g3}, 4) == repeated(cycle({c3, g3}), 4));
    CHECK(play(mode(Mode::upDown2), {c3, g3}, 8) == repeated(cycle({c3, g3, g3, c3}), 8));
}

TEST_CASE("Arp pattern: Octave, note-major and octave-major", "[arp-pattern]")
{
    auto s = mode(Mode::up);
    s.octaves = 2;
    CHECK(play(s, {c3, e3, g3}, 6) == cycle({c3, e3, g3, c4, e4, g4}));
    s.octaveOrder = OctaveOrder::octaveMajor;
    CHECK(play(s, {c3, e3, g3}, 6) == cycle({c3, c4, e3, e4, g3, g4}));

    // Up/Down turns at the top of the top octave.
    auto t = mode(Mode::upDown);
    t.octaves = 2;
    CHECK(play(t, {c3, e3, g3}, 10) == cycle({c3, e3, g3, c4, e4, g4, e4, c4, g3, e3}));
}

TEST_CASE("Arp pattern: Wrap", "[arp-pattern]")
{
    auto s = mode(Mode::up);
    s.octaves = 2;
    s.wrap = 4;
    CHECK(play(s, {c3, e3, g3}, 8) == repeated(cycle({c3, e3, g3, c4}), 8));

    // Longer than the pattern: restarts, or does nothing.
    auto r = mode(Mode::up);
    r.wrap = 4;
    CHECK(play(r, {c3, e3, g3}, 8) == repeated(cycle({c3, e3, g3, c3}), 8));
    r.wrapCount = WrapCount::shortensOnly;
    CHECK(play(r, {c3, e3, g3}, 8) == repeated(cycle({c3, e3, g3}), 8));

    // The developer's example: 4 keys at Wrap 4 never reach the way down.
    for (const auto turns : {Turns::plainSkipsEnds, Turns::plainRepeatsEnds})
    {
        for (const auto m : {Mode::up, Mode::upDown, Mode::upDown2})
        {
            auto w = mode(m);
            w.turns = turns;
            w.wrap = 4;
            CHECK(play(w, {c3, e3, g3, c4}, 16) == repeated(cycle({c3, e3, g3, c4}), 16));
        }
    }

    // The step modes: 16 steps at Wrap 0, else Wrap's.
    auto st = mode(Mode::step);
    for (std::size_t i = 0; i < stepCount; ++i)
    {
        st.transpose[i] = static_cast<int>(i);
    }
    const auto sixteen = play(st, {c3}, 32);
    CHECK(sixteen[15] == c3 + 15);
    CHECK(sixteen[16] == c3);
    st.wrap = 8;
    const auto eight = play(st, {c3}, 16);
    CHECK(eight[7] == c3 + 7);
    CHECK(eight[8] == c3);
}

TEST_CASE("Arp pattern: Random's draws", "[arp-pattern]")
{
    const auto run = [](RandomDraw d, std::uint64_t seed, std::size_t steps = 4000)
    {
        auto s = mode(Mode::random);
        s.randomDraw = d;
        return play(s, {c3, e3, g3, c4}, steps, seed);
    };
    const auto repeats = [](const std::vector<int>& keys)
    {
        std::size_t n = 0;
        for (std::size_t i = 1; i < keys.size(); ++i)
        {
            n += keys[i] == keys[i - 1] ? 1U : 0U;
        }
        return static_cast<double>(n) / static_cast<double>(keys.size() - 1);
    };

    SECTION("reproducible, and seeded")
    {
        for (const auto d : {RandomDraw::independent, RandomDraw::noRepeat, RandomDraw::shuffle, RandomDraw::walk})
        {
            CHECK(run(d, 3) == run(d, 3));
            CHECK(run(d, 3) != run(d, 4));
        }
    }
    SECTION("an independent draw repeats about a quarter of the time with 4 keys")
    {
        const double r = repeats(run(RandomDraw::independent, 5));
        CHECK(r > 0.22);
        CHECK(r < 0.28);
    }
    SECTION("no-repeat never repeats")
    {
        CHECK(repeats(run(RandomDraw::noRepeat, 5)) <= 0.0);
    }
    SECTION("a shuffle plays every key once per cycle")
    {
        const auto keys = run(RandomDraw::shuffle, 5, 400);
        for (std::size_t c = 0; c + 4 <= keys.size(); c += 4)
        {
            std::vector<int> one(keys.begin() + static_cast<std::ptrdiff_t>(c),
                                 keys.begin() + static_cast<std::ptrdiff_t>(c + 4));
            std::ranges::sort(one);
            CHECK(one == cycle({c3, e3, g3, c4}));
        }
    }
    SECTION("a walk moves one place")
    {
        const std::array<int, 4> order{c3, e3, g3, c4};
        const auto keys = run(RandomDraw::walk, 5, 400);
        for (std::size_t i = 1; i < keys.size(); ++i)
        {
            const auto a = std::ranges::find(order, keys[i - 1]) - order.begin();
            const auto b = std::ranges::find(order, keys[i]) - order.begin();
            CHECK(std::abs(a - b) == 1);
        }
    }
    SECTION("Wrap can repeat the draws")
    {
        auto s = mode(Mode::random);
        s.wrap = 4;
        s.wrapRepeatsRandom = true;
        const auto keys = play(s, {c3, e3, g3, c4}, 32, 9);
        CHECK(keys == repeated(std::vector<int>(keys.begin(), keys.begin() + 4), 32));
    }
}

TEST_CASE("Arp pattern: the step modes", "[arp-pattern]")
{
    auto s = mode(Mode::step);
    s.transpose = {0, 7, 12, -12, 24, -24};
    s.wrap = 4;
    // Keys pressed G3, C3, E3: newest E3, lowest C3, highest G3, oldest G3.
    const auto from = [&](StepBase b)
    {
        s.stepBase = b;
        return play(s, {g3, c3, e3}, 4);
    };
    CHECK(from(StepBase::newest) == cycle({e3, e3 + 7, e3 + 12, e3 - 12}));
    CHECK(from(StepBase::lowest) == cycle({c3, c3 + 7, c3 + 12, c3 - 12}));
    CHECK(from(StepBase::highest) == cycle({g3, g3 + 7, g3 + 12, g3 - 12}));
    CHECK(from(StepBase::oldest) == from(StepBase::highest));

    // Octave: ignored, or a pass an octave up.
    auto p = mode(Mode::step);
    p.octaves = 2;
    CHECK(play(p, {c3}, 32) == repeated(cycle({c3}), 32));
    p.stepOctaves = StepOctaves::passes;
    const auto passes = play(p, {c3}, 32);
    CHECK(passes[15] == c3);
    CHECK(passes[16] == c4);

    // Chord: every key plus the step's transpose.
    auto c = mode(Mode::chord);
    c.transpose[1] = 5;
    HeldNotes held;
    for (const int k : {c3, e3, g3})
    {
        held.press(k, 100);
    }
    Pattern pattern{1};
    pattern.reset();
    StepNotes notes;
    pattern.next(held, c, notes);
    CHECK(notes.count == 3);
    pattern.next(held, c, notes);
    REQUIRE(notes.count == 3);
    CHECK(notes.notes[0].key == c3 + 5);
    CHECK(notes.notes[2].key == g3 + 5);
}

TEST_CASE("Arp pattern: a set changing mid-sequence", "[arp-pattern]")
{
    // Up, C3 E3 G3, at the step playing E3 (step 4 of the run), D3 is added.
    const auto run = [](Continuation c)
    {
        auto s = mode(Mode::up);
        s.continuation = c;
        HeldNotes held;
        for (const int k : {c3, e3, g3})
        {
            held.press(k, 100);
        }
        Pattern pattern{1};
        pattern.reset();
        StepNotes notes;
        std::vector<int> out;
        for (std::size_t i = 0; i < 8; ++i)
        {
            if (i == 5)
            {
                held.press(d3, 100);
            }
            pattern.next(held, s, notes);
            out.push_back(notes.notes[0].key);
        }
        return out;
    };
    // Steps 0-4: C E G C E; then the change.
    CHECK(run(Continuation::byIndex) == cycle({c3, e3, g3, c3, e3, e3, g3, c3}));
    CHECK(run(Continuation::byPitch) == cycle({c3, e3, g3, c3, e3, g3, c3, d3}));
    CHECK(run(Continuation::restart) == cycle({c3, e3, g3, c3, e3, c3, d3, e3}));
    // By counter: step 5 of a 4-note cycle is position 1.
    CHECK(run(Continuation::byCounter) == cycle({c3, e3, g3, c3, e3, d3, e3, g3}));
}

TEST_CASE("Arp pattern: by pitch follows the cycle's order across octaves", "[arp-pattern]")
{
    // D3 F4 G#4 over 2 octaves, note-major: D3 F4 G#4 D4 F5 G#5, not
    // monotonic in pitch. After G#4, B3 added: the next note is D4 (its
    // place), not B4 (the next higher pitch), which would skip D4.
    auto s = mode(Mode::up);
    s.octaves = 2;
    s.continuation = Continuation::byPitch;
    HeldNotes held;
    for (const int k : {50, 65, 68})
    {
        held.press(k, 100);
    }
    Pattern pattern{1};
    pattern.reset();
    StepNotes notes;
    for (std::size_t i = 0; i < 3; ++i)
    {
        pattern.next(held, s, notes);
    }
    CHECK(notes.notes[0].key == 68);
    held.press(59, 100);
    pattern.next(held, s, notes);
    CHECK(notes.notes[0].key == 62);
}

TEST_CASE("Arp pattern: notes past the MIDI range", "[arp-pattern]")
{
    auto s = mode(Mode::up);
    s.octaves = 2;
    for (const auto& [rule, top] :
         {std::pair{OutOfRange::skip, -1}, std::pair{OutOfRange::clamp, 127}, std::pair{OutOfRange::fold, 120}})
    {
        s.outOfRange = rule;
        CHECK(play(s, {120}, 2) == cycle({120, top}));
    }
}

TEST_CASE("Arp pattern: the stand-in clock into the allocator, at any host block size", "[arp-pattern]")
{
    std::vector<ScriptKey> script;
    append(script, chordOn(1000, {c3, e3, g3}));
    script.push_back(press(20011, d3));
    script.push_back(lift(31000, e3));
    append(script, chordOff(50000, {c3, d3, g3}));
    append(script, chordOn(56003, {g3, c4}));
    append(script, chordOff(70000, {g3, c4}));
    sortScript(script);
    constexpr std::size_t length = 76000;

    std::vector<Settings> candidates;
    for (const auto c : {Continuation::byCounter, Continuation::byIndex, Continuation::byPitch, Continuation::restart})
    {
        auto s = mode(Mode::upDown);
        s.octaves = 2;
        s.continuation = c;
        candidates.push_back(s);
    }
    auto r = mode(Mode::random);
    r.randomDraw = RandomDraw::shuffle;
    candidates.push_back(r);
    auto st = mode(Mode::chord);
    st.transpose = {0, 12, 7, -5};
    st.wrap = 4;
    st.lastNote = LastNote::atRelease;
    st.silence = Silence::untilNextStep;
    st.gather = 240;
    candidates.push_back(st);

    for (std::size_t i = 0; i < candidates.size(); ++i)
    {
        CAPTURE(i);
        const auto a = render(candidates[i], script, length, 4096);
        const auto b = render(candidates[i], script, length, 37);
        const auto c = render(candidates[i], script, length, 1);
        CHECK(bitIdentical(a.out, b.out));
        CHECK(bitIdentical(a.out, c.out));
        CHECK(a.allocations == 0);
        CHECK(b.allocations == 0);
        CHECK(a.overflow == 0);
        CHECK(!difference(a.out, Buffer{2, length}).identical); // it sounds
    }
}

TEST_CASE("Arp pattern: when a sequence ends and restarts", "[arp-pattern]")
{
    const Timing timing{};
    // C3 E3 G3 from 0; at step 4 (24000) a quantised chord change, every
    // key off and then the new keys on, at the same sample.
    std::vector<ScriptKey> script = chordOn(0, {c3, e3, g3});
    append(script, chordOff(24000, {c3, e3, g3}));
    append(script, chordOn(24000, {d3, g3}));
    append(script, chordOff(60000, {d3, g3}));
    sortScript(script);

    const auto indices = [&](Silence silence)
    {
        auto s = mode(Mode::up);
        s.silence = silence;
        std::vector<std::uint64_t> out;
        for (const auto& st : stepsOf(s, script, 66000, timing))
        {
            out.push_back(st.index);
        }
        return out;
    };
    // Evaluated after each event, the change restarts the sequence.
    CHECK(indices(Silence::perEvent)[4] == 0);
    CHECK(indices(Silence::perSample)[4] == 4);
    CHECK(indices(Silence::untilNextStep)[4] == 4);

    // A gap shorter than a step: the next press restarts the sequence there,
    // or, until the next step, the sequence goes on on its grid.
    std::vector<ScriptKey> gap = chordOn(0, {c3, e3});
    append(gap, chordOff(20000, {c3, e3}));
    append(gap, chordOn(21000, {d3, g3}));
    append(gap, chordOff(40000, {d3, g3}));
    sortScript(gap);
    const auto restarting = mode(Mode::up);
    const auto a = stepsOf(restarting, gap, 42000, timing);
    REQUIRE(a.size() > 4);
    CHECK(a[4].at == 21000);
    CHECK(a[4].index == 0);
    auto graceful = restarting;
    graceful.silence = Silence::untilNextStep;
    const auto b = stepsOf(graceful, gap, 42000, timing);
    REQUIRE(b.size() > 4);
    CHECK(b[4].at == 24000);
    CHECK(b[4].index == 4);
}

TEST_CASE("Arp pattern: the last note's end, and a loose chord", "[arp-pattern]")
{
    // A key released at 30% of the step's 80% gate.
    const Timing timing{.step = 6000, .gate = 4800};
    const std::vector<ScriptKey> script{press(0, c3), lift(1800, c3)};
    auto s = mode(Mode::up);
    const auto atGate = render(s, script, 8000, 512, timing);
    s.lastNote = LastNote::atRelease;
    const auto atRelease = render(s, script, 8000, 512, timing);
    const auto d = difference(atGate.out, atRelease.out);
    CHECK(!d.identical);
    CHECK(d.first >= 1800);
    CHECK(d.first <= 1801);

    // G3, E3, C3 pressed 2 ms apart: alone at the press, or gathered.
    std::vector<ScriptKey> loose{press(0, g3), press(96, e3), press(192, c3)};
    append(loose, chordOff(30000, {c3, e3, g3}));
    auto up = mode(Mode::up);
    CHECK(firstKeys(stepsOf(up, loose, 30000, Timing{}))[0] == g3);
    up.gather = 240;
    const auto gathered = stepsOf(up, loose, 30000, Timing{});
    CHECK(gathered[0].at == 240);
    CHECK(firstKeys(gathered) == cycle({c3, e3, g3, c3, e3}));
}
