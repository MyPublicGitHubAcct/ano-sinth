// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The arpeggiator's pattern as built (M1.6 task 2, stage 2;
// docs/dsp/arpeggiator-pattern.md, "As built"): dsp::sequencing's HeldNotes,
// the mode registry and Pattern.
//
// - Each piece's behaviour on its own: the held set, the registry, the modes'
//   cycles, Octave, Wrap, the step modes, a changing set, notes past the
//   range, velocities, Random's seed, start() as an external reset.
// - Bit for bit the stage-1 prototype in its default settings (which are the
//   decided ones): every step's notes and velocities for every mode x Octave
//   1-4 x Wrap 0-16 over random sets, under random set changes, and under
//   settings changed between steps.
// - The same through the real VoiceAllocator: the stand-in clock on the
//   library (arp_library_clock.hpp) against the prototype's Arp on stage 1's
//   scripts, to the bit at host blocks of 1, 37 and 4096, with no allocation.

#include "arp_library_clock.hpp"
#include "arp_pattern_candidates.hpp"
#include "arp_pattern_support.hpp"

#include <anoesis/dsp/math/random.hpp>
#include <anoesis/dsp/sequencing/arp_modes.hpp>
#include <anoesis/dsp/sequencing/arp_pattern.hpp>
#include <anoesis/dsp/sequencing/held_notes.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace
{

namespace seq = anoesis::dsp::sequencing;
namespace proto = anoesis::test::arp_pattern;
using anoesis::test::bitIdentical;
using anoesis::test::Buffer;
using seq::ArpMode;

constexpr int c3 = 48;
constexpr int d3 = 50;
constexpr int e3 = 52;
constexpr int f3 = 53;
constexpr int g3 = 55;
constexpr int a3 = 57;
constexpr int c4 = 60;
constexpr int e4 = 64;
constexpr int g4 = 67;

seq::PatternSettings mode(ArpMode m, std::size_t octaves = 1, std::size_t wrap = 0)
{
    seq::PatternSettings s;
    s.mode = m;
    s.octaves = octaves;
    s.wrap = wrap;
    return s;
}

std::vector<int> cycle(std::initializer_list<int> keys)
{
    return {keys};
}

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

seq::HeldNotes holding(std::initializer_list<int> keys, int velocity = 100)
{
    seq::HeldNotes h;
    for (const int k : keys)
    {
        h.press(k, velocity);
    }
    return h;
}

/// Each step's first key, or -1 for a rest, over `steps` steps of a fixed set.
std::vector<int> play(const seq::PatternSettings& s, std::initializer_list<int> keys, std::size_t steps,
                      std::uint64_t seed = 1)
{
    const auto held = holding(keys);
    seq::Pattern pattern{seed};
    pattern.reset();
    seq::StepNotes notes;
    std::vector<int> out;
    for (std::size_t i = 0; i < steps; ++i)
    {
        pattern.next(held, s, notes);
        out.push_back(notes.count == 0 ? -1 : notes.notes[0].key);
    }
    return out;
}

/// The library and the prototype side by side: one held set each, one
/// pattern each from the same seed, compared step by step.
struct Twin
{
    explicit Twin(std::uint64_t seed) : pattern(seed), reference(seed)
    {
        pattern.reset();
        reference.reset();
    }

    void press(int key, int velocity)
    {
        held.press(key, velocity);
        referenceHeld.press(key, velocity);
    }
    void release(int key)
    {
        held.release(key);
        referenceHeld.release(key);
    }

    /// One step of each; true if they played the same notes, each with the
    /// same velocity, in the same order.
    bool step(const seq::PatternSettings& s)
    {
        pattern.next(held, s, notes);
        reference.next(referenceHeld, proto::prototypeOf(s), referenceNotes);
        if (notes.count != referenceNotes.count)
        {
            return false;
        }
        for (std::size_t i = 0; i < notes.count; ++i)
        {
            if (notes.notes[i].key != referenceNotes.notes[i].key ||
                notes.notes[i].velocity != referenceNotes.notes[i].velocity)
            {
                return false;
            }
        }
        return true;
    }

    [[nodiscard]] std::string describe() const
    {
        std::ostringstream o;
        o << "library:";
        for (std::size_t i = 0; i < notes.count; ++i)
        {
            o << " " << notes.notes[i].key << "/" << notes.notes[i].velocity;
        }
        o << "; prototype:";
        for (std::size_t i = 0; i < referenceNotes.count; ++i)
        {
            o << " " << referenceNotes.notes[i].key << "/" << referenceNotes.notes[i].velocity;
        }
        return o.str();
    }

    seq::HeldNotes held;
    proto::HeldNotes referenceHeld;
    seq::Pattern pattern;
    proto::Pattern reference;
    seq::StepNotes notes;
    proto::StepNotes referenceNotes;
};

/// A uniform integer in [lo, hi].
int uniformInt(anoesis::dsp::Random& rng, int lo, int hi)
{
    return lo + static_cast<int>(rng.nextUint32() % static_cast<std::uint32_t>(hi - lo + 1));
}

/// A key: usually in the playing range, sometimes anywhere in 0-127 (so
/// Octave and the transposes reach past the range).
int randomKey(anoesis::dsp::Random& rng)
{
    if (rng.nextUint32() % 4U == 0)
    {
        return uniformInt(rng, 0, 127);
    }
    return uniformInt(rng, 36, 84);
}

/// A velocity, sometimes past 1-127 (the set clamps it).
int randomVelocity(anoesis::dsp::Random& rng)
{
    if (rng.nextUint32() % 16U == 0)
    {
        return uniformInt(rng, -20, 200);
    }
    return uniformInt(rng, 1, 127);
}

std::array<int, seq::stepCount> randomTransposes(anoesis::dsp::Random& rng)
{
    std::array<int, seq::stepCount> t{};
    for (auto& x : t)
    {
        x = rng.nextUint32() % 8U == 0 ? uniformInt(rng, -70, 70) : uniformInt(rng, -24, 24);
    }
    return t;
}

constexpr std::array<std::size_t, 7> setSizes{1, 2, 3, 4, 6, 11, 40};

} // namespace

// --- The held-note set ---------------------------------------------------------------------------

TEST_CASE("Sequencing: HeldNotes keeps pitch order, press order and velocities", "[sequencing]")
{
    seq::HeldNotes h;
    CHECK(h.empty());
    CHECK(h.newest() == -1);
    h.press(g3, 90);
    h.press(c3, 80);
    h.press(e3, 70);
    REQUIRE(h.size() == 3);
    CHECK(!h.empty());
    CHECK(h.sorted(0) == c3);
    CHECK(h.sorted(1) == e3);
    CHECK(h.sorted(2) == g3);
    CHECK(h.pressed(0) == g3);
    CHECK(h.pressed(1) == c3);
    CHECK(h.pressed(2) == e3);
    CHECK(h.newest() == e3);
    CHECK(h.velocityOf(c3) == 80);
    CHECK(h.velocityOf(g3) == 90);
    CHECK(h.contains(e3));
    CHECK(!h.contains(d3));

    SECTION("a key pressed again moves to the end of the press order and takes its new velocity")
    {
        h.press(g3, 50);
        CHECK(h.size() == 3);
        CHECK(h.pressed(0) == c3);
        CHECK(h.pressed(1) == e3);
        CHECK(h.newest() == g3);
        CHECK(h.velocityOf(g3) == 50);
        CHECK(h.sorted(2) == g3);
    }
    SECTION("a release removes the key from both orders")
    {
        h.release(c3);
        CHECK(h.size() == 2);
        CHECK(h.sorted(0) == e3);
        CHECK(h.pressed(0) == g3);
        CHECK(h.pressed(1) == e3);
        CHECK(!h.contains(c3));
        h.release(c3); // not held: nothing
        CHECK(h.size() == 2);
        h.clear();
        CHECK(h.empty());
        CHECK(!h.contains(e3));
    }
    SECTION("both 64-bit words, and keys past 0-127 ignored")
    {
        h.press(0, 1);
        h.press(127, 127);
        h.press(63, 10);
        h.press(64, 10);
        h.press(-1, 100);
        h.press(128, 100);
        h.release(-1);
        h.release(128);
        CHECK(h.size() == 7);
        CHECK(h.sorted(0) == 0);
        CHECK(h.sorted(4) == 63);
        CHECK(h.sorted(5) == 64);
        CHECK(h.sorted(6) == 127);
        CHECK(!h.contains(-1));
        CHECK(!h.contains(128));
    }
    SECTION("velocities are held to 1-127")
    {
        h.press(d3, 0);
        h.press(f3, 300);
        CHECK(h.velocityOf(d3) == 1);
        CHECK(h.velocityOf(f3) == 127);
    }
    SECTION("every key can be held")
    {
        for (int k = 127; k >= 0; --k)
        {
            h.press(k, 1 + (k % 127));
        }
        CHECK(h.size() == seq::keyCount);
        CHECK(h.pressed(0) == 127);
        CHECK(h.newest() == 0);
        for (std::size_t i = 0; i < seq::keyCount; ++i)
        {
            CHECK(h.sorted(i) == static_cast<int>(i));
        }
    }
}

TEST_CASE("Sequencing: HeldNotes walks its keys in pitch order once", "[sequencing]")
{
    const auto h = holding({127, 64, g3, 0, 63, c3});
    std::vector<int> walked;
    h.forEachSorted([&](int key) { walked.push_back(key); });
    CHECK(walked == cycle({0, c3, g3, 63, 64, 127}));
    const seq::HeldNotes none;
    std::size_t calls = 0;
    none.forEachSorted([&](int /*key*/) { ++calls; });
    CHECK(calls == 0);
}

TEST_CASE("Sequencing: HeldNotes::sameAs compares the keys and their press order", "[sequencing]")
{
    const auto h = holding({g3, c3, e3});
    auto other = h;
    CHECK(other.sameAs(h));

    other.press(c3, 20); // a velocity change and a move to the end
    CHECK(!other.sameAs(h));

    auto velocityOnly = holding({g3, c3});
    velocityOnly.press(e3, 1); // the same keys pressed in the same order
    CHECK(velocityOnly.sameAs(h));

    auto fewer = h;
    fewer.release(e3);
    CHECK(!fewer.sameAs(h));
    CHECK(!h.sameAs(fewer));

    const auto different = holding({g3, c3, d3});
    CHECK(!different.sameAs(h));
}

// --- The registry --------------------------------------------------------------------------------

TEST_CASE("Sequencing: the mode registry is placed by enum, in the menu's order, with unique keys", "[sequencing]")
{
    static_assert(seq::modeCount == 10);
    static_assert(seq::modeRow(ArpMode::upDown2).kind == seq::ModeKind::pitchWalk);
    static_assert(seq::modeRow(ArpMode::ordered).kind == seq::ModeKind::pressWalk);
    static_assert(seq::modeRow(ArpMode::random).kind == seq::ModeKind::random);
    static_assert(seq::modeRow(ArpMode::step).kind == seq::ModeKind::step);
    static_assert(seq::modeRow(ArpMode::chord).kind == seq::ModeKind::chord);

    // Each entry's row sits at its enum value.
    for (const auto& entry : seq::modeEntries)
    {
        const auto& row = seq::modeRows[static_cast<std::size_t>(entry.id)];
        CHECK(std::string_view{row.key} == entry.row.key);
        CHECK(row.kind == entry.row.kind);
    }

    // The menu's order (AR1), the prototype's order and keys.
    const std::array<std::string_view, 10> menu{
        "up", "down", "up_down", "up_down_2", "down_up", "down_up_2", "random", "ordered", "step", "chord",
    };
    std::set<std::string_view> keys;
    for (std::size_t m = 0; m < seq::modeCount; ++m)
    {
        const auto& row = seq::modeRow(static_cast<ArpMode>(m));
        CAPTURE(m);
        CHECK(std::string_view{row.key} == menu[m]);
        CHECK(std::string_view{row.key} == proto::modeRows[m].key);
        keys.insert(row.key);
        // Not a static_assert: GCC can't compare a function's address with
        // null in a constant expression under -fsanitize=undefined.
        CHECK(row.length != nullptr);
        CHECK(row.index != nullptr);
        CHECK(row.ascending != nullptr);
    }
    CHECK(keys.size() == seq::modeCount);
}

TEST_CASE("Sequencing: each walk's cycle length, note and direction", "[sequencing]")
{
    const auto& up = seq::modeRow(ArpMode::up);
    const auto& upDown = seq::modeRow(ArpMode::upDown);
    const auto& upDown2 = seq::modeRow(ArpMode::upDown2);
    const auto& downUp = seq::modeRow(ArpMode::downUp);
    const auto& downUp2 = seq::modeRow(ArpMode::downUp2);
    for (std::size_t n = 1; n <= 6; ++n)
    {
        CAPTURE(n);
        CHECK(up.length(n) == n);
        CHECK(seq::modeRow(ArpMode::down).length(n) == n);
        CHECK(seq::modeRow(ArpMode::ordered).length(n) == n);
        // The plain variants play the ends once, the "2" variants twice.
        CHECK(upDown.length(n) == (n == 1 ? 1 : (2 * n) - 2));
        CHECK(downUp.length(n) == upDown.length(n));
        CHECK(upDown2.length(n) == 2 * n);
        CHECK(downUp2.length(n) == 2 * n);
        for (std::size_t p = 0; p < upDown2.length(n); ++p)
        {
            CHECK(upDown2.index(p, n) < n);
            CHECK(downUp2.index(p, n) == n - 1 - upDown2.index(p, n));
            CHECK(upDown2.ascending(p, n) == (p < n));
            CHECK(downUp2.ascending(p, n) == (p >= n));
        }
        for (std::size_t p = 0; p < upDown.length(n); ++p)
        {
            CHECK(upDown.index(p, n) < n);
            CHECK(downUp.index(p, n) == n - 1 - upDown.index(p, n));
        }
    }
    CHECK(upDown.index(3, 3) == 1);
    CHECK(upDown2.index(3, 3) == 2);
    CHECK(upDown2.index(5, 3) == 0);
}

// --- The pattern's behaviour ---------------------------------------------------------------------

TEST_CASE("Sequencing: each mode's cycle on C3 E3 G3", "[sequencing]")
{
    const auto run = [](ArpMode m)
    {
        return play(mode(m), {c3, e3, g3}, 12);
    };
    CHECK(run(ArpMode::up) == repeated(cycle({c3, e3, g3}), 12));
    CHECK(run(ArpMode::down) == repeated(cycle({g3, e3, c3}), 12));
    CHECK(run(ArpMode::upDown) == repeated(cycle({c3, e3, g3, e3}), 12));
    CHECK(run(ArpMode::upDown2) == repeated(cycle({c3, e3, g3, g3, e3, c3}), 12));
    CHECK(run(ArpMode::downUp) == repeated(cycle({g3, e3, c3, e3}), 12));
    CHECK(run(ArpMode::downUp2) == repeated(cycle({g3, e3, c3, c3, e3, g3}), 12));
    CHECK(play(mode(ArpMode::ordered), {g3, c3, e3}, 6) == repeated(cycle({g3, c3, e3}), 6));

    // One key: every mode plays it. Two: Up/Down is Up, Up/Down2 repeats both.
    for (std::size_t m = 0; m < seq::modeCount; ++m)
    {
        CAPTURE(m);
        CHECK(play(mode(static_cast<ArpMode>(m)), {e3}, 8) == repeated(cycle({e3}), 8));
    }
    CHECK(play(mode(ArpMode::upDown), {c3, g3}, 4) == repeated(cycle({c3, g3}), 4));
    CHECK(play(mode(ArpMode::upDown2), {c3, g3}, 8) == repeated(cycle({c3, g3, g3, c3}), 8));
    CHECK(play(mode(ArpMode::downUp2), {c3, g3}, 8) == repeated(cycle({g3, c3, c3, g3}), 8));
}

TEST_CASE("Sequencing: Octave is note-major, and ignored in the step modes", "[sequencing]")
{
    CHECK(play(mode(ArpMode::up, 2), {c3, e3, g3}, 6) == cycle({c3, e3, g3, c4, e4, g4}));
    CHECK(play(mode(ArpMode::down, 2), {c3, e3, g3}, 6) == cycle({g4, e4, c4, g3, e3, c3}));
    // Up/Down turns at the top of the top octave.
    CHECK(play(mode(ArpMode::upDown, 2), {c3, e3, g3}, 10) == cycle({c3, e3, g3, c4, e4, g4, e4, c4, g3, e3}));
    // Ordered repeats the press order in each octave.
    CHECK(play(mode(ArpMode::ordered, 2), {g3, c3, e3}, 6) == cycle({g3, c3, e3, g3 + 12, c4, e4}));
    // Octave 4: four octaves of the set.
    const auto four = play(mode(ArpMode::up, 4), {c3, g3}, 8);
    CHECK(four == cycle({c3, g3, c4, g4, c3 + 24, g3 + 24, c3 + 36, g3 + 36}));
    // Past 4 is 4: eight notes, so the ninth step starts the cycle again at
    // C3, not at C7. And 0 is 1.
    CHECK(play(mode(ArpMode::up, 9), {c3, g3}, 10) == repeated(four, 10));
    CHECK(play(mode(ArpMode::up, 0), {c3, g3}, 4) == repeated(cycle({c3, g3}), 4));

    // Random draws over the expanded set: each octave about a third at Octave 3.
    const auto random = play(mode(ArpMode::random, 3), {c3, e3, g3}, 3000, 5);
    std::array<std::size_t, 3> octave{};
    for (const int k : random)
    {
        octave[static_cast<std::size_t>((k - c3) / 12)] += 1;
    }
    for (const auto count : octave)
    {
        CHECK(count > 900);
        CHECK(count < 1100);
    }

    // The step modes ignore Octave.
    auto st = mode(ArpMode::step, 3);
    st.transpose[1] = 7;
    auto plain = st;
    plain.octaves = 1;
    CHECK(play(st, {c3}, 18) == play(plain, {c3}, 18));
    CHECK(play(st, {c3}, 2) == cycle({c3, g3}));
}

TEST_CASE("Sequencing: Wrap restarts every N steps, whatever the pattern's length", "[sequencing]")
{
    // Shorter than the pattern.
    CHECK(play(mode(ArpMode::up, 2, 4), {c3, e3, g3}, 8) == repeated(cycle({c3, e3, g3, c4}), 8));
    // Longer: 3 keys at Wrap 8 make an 8-step figure.
    CHECK(play(mode(ArpMode::up, 1, 8), {c3, e3, g3}, 16) == repeated(cycle({c3, e3, g3, c3, e3, g3, c3, e3}), 16));
    CHECK(play(mode(ArpMode::up, 2, 7), {c3, e3, g3}, 14) == repeated(cycle({c3, e3, g3, c4, e4, g4, c3}), 14));
    // The developer's example: 4 keys at Wrap 4 never reach the way down.
    for (const auto m : {ArpMode::up, ArpMode::upDown, ArpMode::upDown2})
    {
        CHECK(play(mode(m, 1, 4), {c3, e3, g3, c4}, 16) == repeated(cycle({c3, e3, g3, c4}), 16));
    }
    // Past 16 is 16.
    CHECK(play(mode(ArpMode::up, 4, 40), {c3, e3, g3, c4, e4}, 40) ==
          play(mode(ArpMode::up, 4, 16), {c3, e3, g3, c4, e4}, 40));

    // The step modes: Wrap 0 is 16 steps, else Wrap's.
    auto st = mode(ArpMode::step);
    for (std::size_t i = 0; i < seq::stepCount; ++i)
    {
        st.transpose[i] = static_cast<int>(i);
    }
    const auto sixteen = play(st, {c3}, 32);
    CHECK(sixteen[15] == c3 + 15);
    CHECK(sixteen[16] == c3);
    CHECK(sixteen[31] == c3 + 15);
    st.wrap = 16;
    CHECK(play(st, {c3}, 32) == sixteen);
    st.wrap = 5;
    CHECK(play(st, {c3}, 10) == repeated(cycle({c3, c3 + 1, c3 + 2, c3 + 3, c3 + 4}), 10));

    // Random has no position: Wrap changes nothing.
    CHECK(play(mode(ArpMode::random, 2, 3), {c3, e3, g3, c4}, 64, 9) ==
          play(mode(ArpMode::random, 2, 0), {c3, e3, g3, c4}, 64, 9));
}

TEST_CASE("Sequencing: Step plays the newest key, Chord every key, each plus the step's transpose", "[sequencing]")
{
    auto s = mode(ArpMode::step, 1, 4);
    s.transpose = {0, 7, 12, -12, 24, -24};
    // Pressed G3, C3, E3: the newest is E3.
    CHECK(play(s, {g3, c3, e3}, 4) == cycle({e3, e3 + 7, e3 + 12, e3 - 12}));

    // A key change doesn't restart the pattern: the position goes on.
    auto held = holding({c3}, 90);
    seq::Pattern pattern{1};
    pattern.reset();
    seq::StepNotes notes;
    pattern.next(held, s, notes);
    CHECK(notes.notes[0].key == c3);
    held.press(g3, 40);
    pattern.next(held, s, notes);
    REQUIRE(notes.count == 1);
    CHECK(notes.notes[0].key == g3 + 7);
    CHECK(notes.notes[0].velocity == 40);

    // Chord: every key, lowest first, each with its velocity.
    auto c = mode(ArpMode::chord);
    c.transpose[1] = 5;
    held = holding({g3, c3});
    held.press(e3, 30);
    pattern.reset();
    pattern.next(held, c, notes);
    REQUIRE(notes.count == 3);
    CHECK(notes.notes[0].key == c3);
    CHECK(notes.notes[1].key == e3);
    CHECK(notes.notes[1].velocity == 30);
    CHECK(notes.notes[2].key == g3);
    pattern.next(held, c, notes);
    REQUIRE(notes.count == 3);
    CHECK(notes.notes[0].key == c3 + 5);
    CHECK(notes.notes[2].key == g3 + 5);
    CHECK(notes.view().size() == 3);
}

TEST_CASE("Sequencing: a changing set continues by index", "[sequencing]")
{
    // Up, C3 E3 G3; D3 added after the fifth step (E3): E3 again, then on.
    const auto run = [](const auto& change, ArpMode m = ArpMode::up, std::size_t at = 5, std::size_t steps = 10)
    {
        auto held = holding({c3, e3, g3});
        seq::Pattern pattern{1};
        pattern.reset();
        seq::StepNotes notes;
        std::vector<int> out;
        for (std::size_t i = 0; i < steps; ++i)
        {
            if (i == at)
            {
                change(held);
            }
            pattern.next(held, mode(m), notes);
            out.push_back(notes.notes[0].key);
        }
        return out;
    };
    CHECK(run([](seq::HeldNotes& h) { h.press(d3, 100); }) == cycle({c3, e3, g3, c3, e3, e3, g3, c3, d3, e3}));
    CHECK(run([](seq::HeldNotes& h) { h.press(a3, 100); }) == cycle({c3, e3, g3, c3, e3, g3, a3, c3, e3, g3}));
    // E3 released while it plays: G3 is skipped.
    CHECK(run([](seq::HeldNotes& h) { h.release(e3); }) == cycle({c3, e3, g3, c3, e3, c3, g3, c3, g3, c3}));
    // A legato chord change: the position goes on.
    CHECK(run(
              [](seq::HeldNotes& h)
              {
                  h.clear();
                  for (const int k : {d3, f3, a3})
                  {
                      h.press(k, 100);
                  }
              }) == cycle({c3, e3, g3, c3, e3, a3, d3, f3, a3, d3}));
    // The old cycle's last position: the new cycle goes on from its start,
    // not from old + 1 (G3 is the third of three; a fourth key added).
    CHECK(run([](seq::HeldNotes& h) { h.press(a3, 100); }, ArpMode::up, 6) ==
          cycle({c3, e3, g3, c3, e3, g3, c3, e3, g3, a3}));
}

TEST_CASE("Sequencing: notes past 0-127 are skipped", "[sequencing]")
{
    // Up, Octave 4, C7 E7 (96, 100): ... C9 E9, then two rests.
    const auto up = play(mode(ArpMode::up, 4), {96, 100}, 8);
    CHECK(up == cycle({96, 100, 108, 112, 120, 124, -1, -1}));

    // Step from C9 (120): Transpose 0, +12, +24, -24 is C9, -, -, C7.
    auto st = mode(ArpMode::step, 1, 4);
    st.transpose = {0, 12, 24, -24};
    CHECK(play(st, {120}, 4) == cycle({120, -1, -1, 96}));
    // From A#-1 (10), -24 is a rest, not C-1.
    CHECK(play(st, {10}, 4) == cycle({10, 22, 34, -1}));

    // Chord: only the note past the range is dropped.
    auto ch = mode(ArpMode::chord, 1, 2);
    ch.transpose = {0, 10};
    const auto held = holding({100, 118, 120});
    seq::Pattern pattern{1};
    pattern.reset();
    seq::StepNotes notes;
    pattern.next(held, ch, notes);
    CHECK(notes.count == 3);
    pattern.next(held, ch, notes);
    REQUIRE(notes.count == 1);
    CHECK(notes.notes[0].key == 110);
    // A rest still counts as a step.
    CHECK(pattern.steps() == 2);
}

TEST_CASE("Sequencing: each note carries its own key's velocity", "[sequencing]")
{
    seq::HeldNotes held;
    held.press(g3, 30);
    held.press(c3, 60);
    held.press(e3, 90);
    seq::Pattern pattern{1};
    pattern.reset();
    seq::StepNotes notes;
    std::vector<int> velocities;
    for (std::size_t i = 0; i < 6; ++i)
    {
        pattern.next(held, mode(ArpMode::up, 2), notes);
        velocities.push_back(notes.notes[0].velocity);
    }
    CHECK(velocities == cycle({60, 90, 30, 60, 90, 30}));

    // A velocity change alone takes effect without moving the pattern.
    held.press(c3, 10);
    pattern.next(held, mode(ArpMode::up, 2), notes);
    CHECK(notes.notes[0].key == c3);
    CHECK(notes.notes[0].velocity == 10);
}

TEST_CASE("Sequencing: an empty set plays nothing and leaves the pattern where it was", "[sequencing]")
{
    for (std::size_t m = 0; m < seq::modeCount; ++m)
    {
        CAPTURE(m);
        const auto s = mode(static_cast<ArpMode>(m), 2, 3);
        const auto held = holding({c3, e3, g3});
        const seq::HeldNotes none;
        seq::Pattern a{4};
        seq::Pattern b{4};
        a.reset();
        b.reset();
        seq::StepNotes x;
        seq::StepNotes y;
        for (std::size_t i = 0; i < 12; ++i)
        {
            a.next(held, s, x);
            b.next(none, s, y);
            CHECK(y.count == 0);
            b.next(held, s, y);
            CHECK(x.count == y.count);
            CHECK(x.notes[0].key == y.notes[0].key);
        }
        CHECK(b.steps() == a.steps());
    }
}

TEST_CASE("Sequencing: Random is reproducible from its seed, and start() is an external reset", "[sequencing]")
{
    const auto s = mode(ArpMode::random, 2);
    const std::initializer_list<int> keys{c3, e3, g3, c4};
    CHECK(play(s, keys, 500, 3) == play(s, keys, 500, 3));
    CHECK(play(s, keys, 500, 3) != play(s, keys, 500, 4));

    // An independent draw: 1 in n immediate repeats (n = 6 distinct notes,
    // 666 of 3999 expected, sigma 24).
    const auto drawn = play(s, {c3, e3, g3}, 4000, 5);
    std::size_t repeats = 0;
    for (std::size_t i = 1; i < drawn.size(); ++i)
    {
        repeats += drawn[i] == drawn[i - 1] ? 1U : 0U;
    }
    CHECK(repeats > 595);
    CHECK(repeats < 737);

    const auto held = holding(keys);
    seq::Pattern pattern{3};
    pattern.reset();
    seq::StepNotes notes;
    std::vector<int> first;
    for (std::size_t i = 0; i < 50; ++i)
    {
        pattern.next(held, s, notes);
        first.push_back(notes.notes[0].key);
    }
    CHECK(pattern.steps() == 50);

    // reset(): as prepared, the same draws again.
    pattern.reset();
    CHECK(pattern.steps() == 0);
    std::vector<int> again;
    for (std::size_t i = 0; i < 50; ++i)
    {
        pattern.next(held, s, notes);
        again.push_back(notes.notes[0].key);
    }
    CHECK(again == first);

    // start(): a new sequence; the random stream goes on.
    pattern.start();
    CHECK(pattern.steps() == 0);
    std::vector<int> later;
    for (std::size_t i = 0; i < 50; ++i)
    {
        pattern.next(held, s, notes);
        later.push_back(notes.notes[0].key);
    }
    CHECK(later != first);
    const auto continuous = play(s, keys, 100, 3);
    CHECK(later == std::vector<int>(continuous.begin() + 50, continuous.end()));

    // start() mid-sequence, as R1's reset input: every walk and step mode
    // plays from its first position, as a fresh pattern would.
    for (const auto m : {ArpMode::up, ArpMode::downUp2, ArpMode::ordered, ArpMode::step, ArpMode::chord})
    {
        CAPTURE(static_cast<int>(m));
        auto w = mode(m, 3, 0);
        w.transpose = {0, 3, 5, 7, 12};
        seq::Pattern p{1};
        p.reset();
        for (std::size_t i = 0; i < 7; ++i)
        {
            p.next(held, w, notes);
        }
        p.start();
        std::vector<int> restarted;
        for (std::size_t i = 0; i < 20; ++i)
        {
            p.next(held, w, notes);
            restarted.push_back(notes.notes[0].key);
        }
        CHECK(restarted == play(w, keys, 20));
    }

    // start() also restarts Wrap's count.
    const auto wrapped = mode(ArpMode::up, 1, 3);
    seq::Pattern p{1};
    p.reset();
    p.next(held, wrapped, notes);
    p.next(held, wrapped, notes);
    p.start();
    std::vector<int> afterReset;
    for (std::size_t i = 0; i < 6; ++i)
    {
        p.next(held, wrapped, notes);
        afterReset.push_back(notes.notes[0].key);
    }
    CHECK(afterReset == repeated(cycle({c3, e3, g3}), 6));
}

// --- Bit for bit the prototype -------------------------------------------------------------------

TEST_CASE("Sequencing: the pattern is the prototype's, every mode x Octave x Wrap over random sets", "[sequencing]")
{
    anoesis::dsp::Random rng{2026};
    std::size_t steps = 0;
    std::size_t mismatches = 0;
    std::string first;
    for (std::size_t m = 0; m < seq::modeCount; ++m)
    {
        for (std::size_t octaves = 1; octaves <= seq::maxOctaves; ++octaves)
        {
            for (std::size_t wrap = 0; wrap <= seq::maxWrap; ++wrap)
            {
                for (const auto size : setSizes)
                {
                    auto s = mode(static_cast<ArpMode>(m), octaves, wrap);
                    s.transpose = randomTransposes(rng);
                    Twin twin{rng.nextUint32()};
                    while (twin.held.size() < size)
                    {
                        twin.press(randomKey(rng), randomVelocity(rng));
                    }
                    for (std::size_t i = 0; i < 40; ++i)
                    {
                        ++steps;
                        if (!twin.step(s))
                        {
                            if (mismatches == 0)
                            {
                                first = "mode " + std::to_string(m) + ", Octave " + std::to_string(octaves) +
                                        ", Wrap " + std::to_string(wrap) + ", " + std::to_string(size) +
                                        " keys, step " + std::to_string(i) + ": " + twin.describe();
                            }
                            ++mismatches;
                        }
                    }
                }
            }
        }
    }
    INFO(first);
    CHECK(steps == std::size_t{10} * 4 * 17 * setSizes.size() * 40);
    CHECK(mismatches == 0);
}

TEST_CASE("Sequencing: the pattern is the prototype's under random set changes between steps", "[sequencing]")
{
    anoesis::dsp::Random rng{1127};
    std::size_t mismatches = 0;
    std::size_t changes = 0;
    std::string first;
    for (std::size_t m = 0; m < seq::modeCount; ++m)
    {
        for (std::size_t octaves = 1; octaves <= seq::maxOctaves; ++octaves)
        {
            for (std::size_t wrap = 0; wrap <= seq::maxWrap; ++wrap)
            {
                for (std::size_t trial = 0; trial < 3; ++trial)
                {
                    auto s = mode(static_cast<ArpMode>(m), octaves, wrap);
                    s.transpose = randomTransposes(rng);
                    Twin twin{rng.nextUint32()};
                    const auto size = 2 + (rng.nextUint32() % 6U);
                    while (twin.held.size() < size)
                    {
                        twin.press(randomKey(rng), randomVelocity(rng));
                    }
                    for (std::size_t i = 0; i < 48; ++i)
                    {
                        const auto roll = rng.nextUint32() % 10U;
                        if (roll < 2)
                        {
                            twin.press(randomKey(rng), randomVelocity(rng)); // a new key, or one re-pressed
                            ++changes;
                        }
                        else if (roll < 4 && twin.held.size() > 1)
                        {
                            twin.release(twin.held.sorted(rng.nextUint32() % twin.held.size()));
                            ++changes;
                        }
                        else if (roll < 5)
                        {
                            const int key = twin.held.pressed(rng.nextUint32() % twin.held.size());
                            twin.press(key, randomVelocity(rng)); // to the end of the press order
                            ++changes;
                        }
                        if (!twin.step(s))
                        {
                            if (mismatches == 0)
                            {
                                first = "mode " + std::to_string(m) + ", Octave " + std::to_string(octaves) +
                                        ", Wrap " + std::to_string(wrap) + ", trial " + std::to_string(trial) +
                                        ", step " + std::to_string(i) + ": " + twin.describe();
                            }
                            ++mismatches;
                        }
                    }
                }
            }
        }
    }
    INFO(first);
    CHECK(changes > 10000);
    CHECK(mismatches == 0);
}

TEST_CASE("Sequencing: the pattern is the prototype's when the settings change between steps", "[sequencing]")
{
    anoesis::dsp::Random rng{77};
    std::size_t mismatches = 0;
    std::string first;
    for (std::size_t trial = 0; trial < 200; ++trial)
    {
        Twin twin{trial};
        const auto size = 1 + (rng.nextUint32() % 8U);
        while (twin.held.size() < size)
        {
            twin.press(randomKey(rng), randomVelocity(rng));
        }
        auto s = mode(ArpMode::up);
        s.transpose = randomTransposes(rng);
        for (std::size_t i = 0; i < 64; ++i)
        {
            if (rng.nextUint32() % 4U == 0)
            {
                s.mode = static_cast<ArpMode>(rng.nextUint32() % seq::modeCount);
                s.octaves = 1 + (rng.nextUint32() % seq::maxOctaves);
                s.wrap = rng.nextUint32() % (seq::maxWrap + 1);
            }
            if (rng.nextUint32() % 8U == 0)
            {
                twin.press(randomKey(rng), randomVelocity(rng));
            }
            if (!twin.step(s))
            {
                if (mismatches == 0)
                {
                    first = "trial " + std::to_string(trial) + ", step " + std::to_string(i) + ": " + twin.describe();
                }
                ++mismatches;
            }
        }
    }
    INFO(first);
    CHECK(mismatches == 0);
}

TEST_CASE("Sequencing: the pattern is the prototype's on the transposes and notes past the range", "[sequencing]")
{
    std::size_t mismatches = 0;
    for (const auto m :
         {ArpMode::up, ArpMode::downUp, ArpMode::ordered, ArpMode::random, ArpMode::step, ArpMode::chord})
    {
        for (const auto& keys : {
                 std::vector<int>{96, 100},
                 std::vector<int>{120},
                 std::vector<int>{10},
                 std::vector<int>{0, 1, 126, 127},
                 std::vector<int>{100, 118, 120},
             })
        {
            for (const std::size_t wrap : {0U, 4U, 7U})
            {
                auto s = mode(m, 4, wrap);
                s.transpose = {0, 12, 24, -24, 70, -70, 1, -1, 27, -27, 5, 0, 0, 0, 0, 127};
                Twin twin{9};
                for (const int k : keys)
                {
                    twin.press(k, 64 + (k / 4));
                }
                for (std::size_t i = 0; i < 40; ++i)
                {
                    mismatches += twin.step(s) ? 0U : 1U;
                }
            }
        }
    }
    CHECK(mismatches == 0);
}

// --- Through the real VoiceAllocator -------------------------------------------------------------

namespace
{

/// Stage 1's render script (the report's section 9): a chord, a key added and
/// one released, silence, and a loose chord.
std::vector<proto::ScriptKey> busyScript()
{
    using proto::chordOff;
    using proto::chordOn;
    using proto::lift;
    using proto::press;
    std::vector<proto::ScriptKey> script;
    proto::append(script, chordOn(1000, {c3, e3, g3}));
    script.push_back(press(20011, d3, 70));
    script.push_back(lift(31000, e3));
    proto::append(script, chordOff(50000, {c3, d3, g3}));
    script.push_back(press(56003, g3, 40));
    script.push_back(press(56099, c4, 90));
    script.push_back(press(56150, e3, 127));
    proto::append(script, chordOff(70000, {g3, c4, e3}));
    proto::sortScript(script);
    return script;
}

/// Stage 1's quantised chord change (offs then ons on the step) and a gap
/// shorter than a step, one after the other.
std::vector<proto::ScriptKey> changeScript()
{
    using proto::chordOff;
    using proto::chordOn;
    std::vector<proto::ScriptKey> script = chordOn(0, {c3, e3, g3});
    proto::append(script, chordOff(24000, {c3, e3, g3}));
    proto::append(script, chordOn(24000, {d3, g3}));
    proto::append(script, chordOff(44000, {d3, g3}));
    proto::append(script, chordOn(45000, {f3, a3, c4}));
    proto::append(script, chordOff(64000, {f3, a3, c4}));
    proto::sortScript(script);
    return script;
}

/// Stage 1's legato melody (section 4): a new key every step, pressed 5 ms
/// before it, the previous released 10 ms after the press.
std::vector<proto::ScriptKey> legatoScript()
{
    anoesis::dsp::Random rng{3};
    std::vector<proto::ScriptKey> script;
    int previous = -1;
    for (std::size_t i = 0; i < 10; ++i)
    {
        int key = previous;
        while (key == previous)
        {
            key = 48 + static_cast<int>(rng.nextUint32() % 13U);
        }
        const std::uint64_t at = (6000 * (i + 1)) - 240;
        script.push_back(proto::press(i == 0 ? 0 : at, key, 30 + (static_cast<int>(i) * 9)));
        if (previous >= 0)
        {
            script.push_back(proto::lift(at + 480, previous));
        }
        previous = key;
    }
    script.push_back(proto::lift((6000 * 11) - 240 + 480, previous));
    proto::sortScript(script);
    return script;
}

/// The library at host blocks of 4096, 37 and 1 against the prototype at
/// 4096: each the same to the bit, sounding, with no allocation.
void checkRenders(const seq::PatternSettings& s, const std::vector<proto::ScriptKey>& script, std::size_t length)
{
    const auto reference = proto::render(proto::prototypeOf(s), script, length, 4096);
    REQUIRE(reference.allocations == 0);
    REQUIRE(!proto::difference(reference.out, Buffer{2, length}).identical);
    for (const std::size_t block : {4096U, 37U, 1U})
    {
        CAPTURE(block);
        const auto r = proto::renderLibrary(s, script, length, block);
        CHECK(bitIdentical(r.out, reference.out));
        CHECK(r.allocations == 0);
        CHECK(r.overflow == 0);
    }
}

} // namespace

TEST_CASE("Sequencing: through the allocator, the prototype's renders to the bit, every mode", "[sequencing]")
{
    const auto script = busyScript();
    for (std::size_t m = 0; m < seq::modeCount; ++m)
    {
        CAPTURE(m);
        checkRenders(mode(static_cast<ArpMode>(m)), script, 76000);
        auto wide = mode(static_cast<ArpMode>(m), 3, 5);
        wide.transpose = {0, 12, 7, -5, 3};
        checkRenders(wide, script, 76000);
    }
}

TEST_CASE("Sequencing: through the allocator, the prototype's renders to the bit, chord changes and legato",
          "[sequencing]")
{
    for (const auto m :
         {ArpMode::up, ArpMode::upDown2, ArpMode::random, ArpMode::ordered, ArpMode::step, ArpMode::chord})
    {
        CAPTURE(static_cast<int>(m));
        auto s = mode(m, 4, 16);
        s.transpose = {0, 24, -24, 12, 7, -12, 5, 19, 0, 3, -3, 10, 2, -7, 14, 1};
        checkRenders(s, changeScript(), 66000);
        checkRenders(mode(m, 2, 3), legatoScript(), 67000);
    }
}
