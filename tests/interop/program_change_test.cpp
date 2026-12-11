// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// MIDI program change and bank select as decided (M1.10 task 3, stage 2;
// docs/interop/program-change.md#as-built), on a toy bank of 3 sub-banks of
// 5 slots: the slot a request selects; the reader of program changes, bank
// selects and the learned CCs under the two switches; and the switch the
// audio thread selects from, its hold, its kept edits and its two threads.

#include "allocation_counter.hpp"

#include <anoesis_interop/anoesis_interop.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <span>
#include <thread>
#include <vector>

namespace
{

namespace io = anoesis::interop;
using Kind = io::ProgramRequest::Kind;
using Selection = io::ProgramSwitch::Selection;
using Catch::Matchers::WithinULP;

const io::BankLayout toy{.root = "toy", .format = 1, .subBanks = 3, .perSubBank = 5};

constexpr std::size_t rows = 4;
constexpr std::size_t cells = 2;

io::ProgramRequest program(int n, int subBank = -1)
{
    return {.kind = Kind::program, .program = n, .subBank = subBank};
}

/// Slot s's patch: every value s + its index / 10.
io::Patch patchOf(std::size_t s)
{
    io::Patch p;
    for (std::size_t r = 0; r < rows; ++r)
    {
        p.rows.push_back(static_cast<float>(s) + (static_cast<float>(r) / 10.0f));
    }
    for (std::size_t c = 0; c < cells; ++c)
    {
        p.cells.push_back(static_cast<float>(s) + (static_cast<float>(rows + c) / 10.0f));
    }
    return p;
}

bool same(std::span<const float> a, std::span<const float> b)
{
    if (a.size() != b.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        if (std::bit_cast<std::uint32_t>(a[i]) != std::bit_cast<std::uint32_t>(b[i]))
        {
            return false;
        }
    }
    return true;
}

/// A slot's patch as stored is the patch a selection loads.
void asStored(std::span<float> /*rows*/, std::span<const float> /*cells*/) {}

/// A load of the switch's sizes, as a selection fills it without allocating.
io::ResolvedLoad loadStorage()
{
    io::ResolvedLoad l;
    l.values.rows.assign(rows, 0.0f);
    l.values.cells.assign(cells, 0.0f);
    l.rowMask.assign(rows, 0);
    l.cellMask.assign(cells, 0);
    return l;
}

/// A switch over the toy bank, every slot its patchOf().
struct Toy
{
    io::ProgramSwitch sw{toy.slots(), rows, cells};
    io::ResolvedLoad out = loadStorage();
    /// What the next selection captures as the patch playing.
    io::Patch playing = patchOf(0);

    Toy()
    {
        const auto h = sw.hold();
        for (std::size_t s = 0; s < toy.slots(); ++s)
        {
            sw.setSlot(s, patchOf(s));
        }
    }

    Selection select(std::size_t slot)
    {
        const auto h = sw.tryHold();
        REQUIRE(h);
        return sw.select(
            slot,
            [this](std::span<float> r, std::span<float> c)
            {
                std::ranges::copy(playing.rows, r.begin());
                std::ranges::copy(playing.cells, c.begin());
            },
            asStored, out);
    }

    /// The edits collected, by slot.
    std::vector<std::optional<io::Patch>> collect()
    {
        std::vector<std::optional<io::Patch>> got(toy.slots());
        const auto h = sw.hold();
        (void)sw.collect([&](std::size_t s, std::span<const float> r, std::span<const float> c)
                         { got[s] = io::Patch{.rows = {r.begin(), r.end()}, .cells = {c.begin(), c.end()}}; });
        return got;
    }
};

} // namespace

TEST_CASE("Program change: program n of the sub-bank bank select chose, else of the one playing",
          "[interop][program-change]")
{
    CHECK(io::slotOf(toy, program(3), 0) == 3);
    CHECK(io::slotOf(toy, program(3), 7) == 8);     // sub-bank 1 playing
    CHECK(io::slotOf(toy, program(3, 2), 7) == 13); // bank select's sub-bank 2
    CHECK(io::slotOf(toy, program(0, 0), 14) == 0);
    // Past a sub-bank's slots, or past the bank's sub-banks: nothing.
    CHECK_FALSE(io::slotOf(toy, program(5), 0).has_value());
    CHECK_FALSE(io::slotOf(toy, program(-1), 0).has_value());
    CHECK_FALSE(io::slotOf(toy, program(1, 3), 0).has_value());
    // A step wraps the bank.
    CHECK(io::slotOf(toy, {.kind = Kind::next}, 4) == 5);
    CHECK(io::slotOf(toy, {.kind = Kind::next}, 14) == 0);
    CHECK(io::slotOf(toy, {.kind = Kind::previous}, 0) == 14);
    CHECK(io::slotOf(toy, {.kind = Kind::previous}, 6) == 5);
}

TEST_CASE("Program change: bank select by CC 0, or CC 32 while CC 0 is 0", "[interop][program-change]")
{
    io::ProgramChangeReader reader{toy.subBanks};
    // A program change before any bank select: none chosen.
    CHECK(reader.programChange(4));
    CHECK(reader.take() == program(4));
    // CC 0's value names the sub-bank; alone, it selects nothing.
    CHECK(reader.controller(0, 2));
    CHECK_FALSE(reader.take().has_value());
    CHECK(reader.programChange(1));
    CHECK(reader.take() == program(1, 2));
    // The choice stands.
    CHECK(reader.programChange(3));
    CHECK(reader.take() == program(3, 2));
    // CC 32 while CC 0 is 0.
    CHECK(reader.controller(0, 0));
    CHECK(reader.chosenSubBank() == 0);
    CHECK(reader.controller(32, 1));
    CHECK(reader.chosenSubBank() == 1);
    // CC 32 while CC 0 isn't 0: CC 0's stands.
    CHECK(reader.controller(0, 2));
    CHECK(reader.controller(32, 1));
    CHECK(reader.chosenSubBank() == 2);
    // A new CC 0 resets CC 32: 0 is sub-bank 0 again.
    CHECK(reader.controller(0, 0));
    CHECK(reader.chosenSubBank() == 0);
    // A sub-bank past the bank's chooses nothing: the last choice stands.
    CHECK(reader.controller(0, 1));
    CHECK(reader.controller(0, 3));
    CHECK(reader.chosenSubBank() == 1);
    CHECK(reader.controller(0, 127));
    CHECK(reader.chosenSubBank() == 1);
    // Other CCs aren't bank selects.
    CHECK_FALSE(reader.controller(1, 64));
    CHECK_FALSE(reader.controller(33, 2));
    CHECK(reader.takes(0));
    CHECK(reader.takes(32));
    CHECK_FALSE(reader.takes(7));
}

TEST_CASE("Program change: the two switches", "[interop][program-change]")
{
    io::ProgramChangeReader reader{toy.subBanks};
    // Bank select off: CC 0 and CC 32 are ordinary CCs; a program change is
    // program n of the sub-bank playing.
    reader.setSwitches({.programChanges = true, .bankSelect = false});
    CHECK_FALSE(reader.takes(0));
    CHECK_FALSE(reader.controller(0, 2));
    CHECK_FALSE(reader.controller(32, 2));
    CHECK(reader.programChange(1));
    CHECK(reader.take() == program(1));
    // Program changes off: nothing is read, nothing taken, the learned CCs
    // ignored.
    reader.setSwitches({.programChanges = false, .bankSelect = true});
    CHECK_FALSE(reader.takes(0));
    CHECK_FALSE(reader.takes(32));
    CHECK_FALSE(reader.controller(0, 2));
    CHECK_FALSE(reader.programChange(1));
    reader.learnedProgram(2);
    reader.learnedBank(1);
    reader.learnedStep(1, 127);
    CHECK_FALSE(reader.take().has_value());
    CHECK(reader.chosenSubBank() == -1);
    // On again.
    reader.setSwitches({});
    CHECK(reader.takes(0));
    CHECK(reader.controller(0, 2));
    CHECK(reader.programChange(1));
    CHECK(reader.take() == program(1, 2));
}

TEST_CASE("Program change: the learned program, bank and step CCs", "[interop][program-change]")
{
    io::ProgramChangeReader reader{toy.subBanks};
    // The bank's value is the sub-bank, as CC 0's; past the bank, nothing.
    reader.learnedBank(2);
    CHECK(reader.chosenSubBank() == 2);
    reader.learnedBank(3);
    CHECK(reader.chosenSubBank() == 2);
    CHECK_FALSE(reader.take().has_value());
    reader.learnedProgram(4);
    CHECK(reader.take() == program(4, 2));
    // A step when the CC rises to 64 or above from below: a button's press.
    reader.learnedStep(1, 127);
    CHECK(reader.take() == io::ProgramRequest{.kind = Kind::next});
    reader.learnedStep(1, 100); // still pressed
    CHECK_FALSE(reader.take().has_value());
    reader.learnedStep(1, 0);
    CHECK_FALSE(reader.take().has_value());
    reader.learnedStep(1, 64);
    CHECK(reader.take() == io::ProgramRequest{.kind = Kind::next});
    reader.learnedStep(-1, 63);
    CHECK_FALSE(reader.take().has_value());
    reader.learnedStep(-1, 64);
    CHECK(reader.take() == io::ProgramRequest{.kind = Kind::previous});
}

TEST_CASE("Program change: the last request wins; one put back waits for a newer", "[interop][program-change]")
{
    io::ProgramChangeReader reader{toy.subBanks};
    CHECK(reader.programChange(1));
    CHECK(reader.programChange(2));
    reader.learnedStep(1, 127);
    CHECK(reader.programChange(3));
    CHECK(reader.replaced() == 3);
    const auto r = reader.take();
    REQUIRE(r.has_value());
    const auto taken = r.value_or(io::ProgramRequest{});
    CHECK(taken == program(3));
    CHECK_FALSE(reader.take().has_value());
    // Put back, it waits for the next take.
    reader.putBack(taken);
    CHECK(reader.take() == program(3));
    // Unless a newer one comes first.
    reader.putBack(taken);
    CHECK(reader.programChange(4));
    CHECK(reader.take() == program(4));
    // Put back behind a newer one, it is dropped.
    CHECK(reader.programChange(1));
    reader.putBack(program(2));
    CHECK(reader.take() == program(1));
}

TEST_CASE("Program change: the switch selects a slot's patch over the locks", "[interop][program-change]")
{
    Toy t;
    CHECK(t.sw.playing() == 0);
    CHECK(t.select(7) == Selection::selected);
    CHECK(t.sw.playing() == 7);
    CHECK(same(t.out.values.rows, patchOf(7).rows));
    CHECK(same(t.out.values.cells, patchOf(7).cells));
    CHECK(t.out.rowMask == std::vector<std::uint8_t>(rows, 1));
    CHECK(t.out.cellMask == std::vector<std::uint8_t>(cells, 1));
    // The slot playing, or one past the bank: nothing.
    CHECK(t.select(7) == Selection::unchanged);
    CHECK(t.select(15) == Selection::unchanged);
    CHECK(t.sw.playing() == 7);

    // Locks: a locked row or cell is masked, its value 0, as resolve() gives.
    const io::LockLayout layout{.rowNames = {"a", "b", "c", "d"}, .cellNames = {"x", "y"}, .groups = {}};
    io::LockSet locks{layout};
    locks.setRow(1, true);
    locks.setCell(0, true);
    {
        const auto h = t.sw.hold();
        t.sw.setLocks(locks);
    }
    t.playing = patchOf(7);
    CHECK(t.select(3) == Selection::selected);
    io::ResolvedLoad expected;
    io::resolve(patchOf(3), locks, expected);
    CHECK(same(t.out.values.rows, expected.values.rows));
    CHECK(same(t.out.values.cells, expected.values.cells));
    CHECK(t.out.rowMask == expected.rowMask);
    CHECK(t.out.cellMask == expected.cellMask);

    // A patch short of rows: the missing ones kept, as if locked.
    {
        const auto h = t.sw.hold();
        t.sw.setLocks(io::LockSet{layout});
        t.sw.setSlot(9, io::Patch{.rows = {0.5f, 0.25f}, .cells = {}});
    }
    t.playing = patchOf(3);
    CHECK(t.select(9) == Selection::selected);
    CHECK(t.out.rowMask == std::vector<std::uint8_t>{1, 1, 0, 0});
    CHECK(t.out.cellMask == std::vector<std::uint8_t>{0, 0});

    // Before any patch is set, a slot loads nothing.
    io::ProgramSwitch empty{toy.slots(), rows, cells};
    auto out = loadStorage();
    const auto h = empty.tryHold();
    REQUIRE(h);
    CHECK(empty.select(2, [](std::span<float> /*r*/, std::span<float> /*c*/) {}, asStored, out) == Selection::selected);
    CHECK(out.rowMask == std::vector<std::uint8_t>(rows, 0));
}

TEST_CASE("Program change: the owner's rule applies to the slot's patch before the locks", "[interop][program-change]")
{
    // A rule like the AmpEnv link's: row 1 takes row 0's value. With row 0
    // locked, row 1 still takes the slot's row 0, as a load built from the
    // patch first, then resolved, gives.
    Toy t;
    const io::LockLayout layout{.rowNames = {"a", "b", "c", "d"}, .cellNames = {"x", "y"}, .groups = {}};
    io::LockSet locks{layout};
    locks.setRow(0, true);
    {
        const auto h = t.sw.hold();
        t.sw.setLocks(locks);
    }
    const auto h = t.sw.tryHold();
    REQUIRE(h);
    const auto s = t.sw.select(
        6, [](std::span<float> /*r*/, std::span<float> /*c*/) {},
        [](std::span<float> r, std::span<const float> /*c*/) { r[1] = r[0]; }, t.out);
    CHECK(s == Selection::selected);
    CHECK(t.out.rowMask == std::vector<std::uint8_t>{0, 1, 1, 1});
    CHECK_THAT(t.out.values.rows[1], WithinULP(patchOf(6).rows[0], 0));
    CHECK_THAT(t.out.values.rows[0], WithinULP(0.0f, 0));
}

TEST_CASE("Program change: the edit a selection leaves is kept in its slot, then collected",
          "[interop][program-change]")
{
    Toy t;
    // Unedited: the patch playing is the slot's, so nothing is kept.
    t.playing = patchOf(0);
    CHECK(t.select(4) == Selection::selected);
    CHECK(t.sw.keptEdits() == 0);
    // Edited: kept in slot 4.
    t.playing = patchOf(4);
    t.playing.rows[2] = 0.75f;
    CHECK(t.select(5) == Selection::selected);
    CHECK(t.sw.keptEdits() == 1);
    // Selected again before the message thread collects it: the edit plays.
    t.playing = patchOf(5);
    CHECK(t.select(4) == Selection::selected);
    CHECK_THAT(t.out.values.rows[2], WithinULP(0.75f, 0));
    const auto got = t.collect();
    REQUIRE(got[4].has_value());
    CHECK_THAT(got[4].value_or(io::Patch{}).rows[2], WithinULP(0.75f, 0));
    for (std::size_t s = 0; s < got.size(); ++s)
    {
        CHECK(got[s].has_value() == (s == 4));
    }
    // Collected once.
    const auto again = t.collect();
    CHECK_FALSE(again[4].has_value());

    // The message thread's own patch for a slot replaces a kept edit.
    t.playing = patchOf(4);
    t.playing.rows[0] = 0.125f;
    CHECK(t.select(6) == Selection::selected);
    {
        const auto h = t.sw.hold();
        t.sw.setSlot(4, patchOf(4));
    }
    CHECK_FALSE(t.collect()[4].has_value());
    t.playing = patchOf(6);
    CHECK(t.select(4) == Selection::selected);
    CHECK(same(t.out.values.rows, patchOf(4).rows));
}

TEST_CASE("Program change: the hold: the audio thread's try is empty while the message thread holds it",
          "[interop][program-change]")
{
    io::ProgramSwitch sw{toy.slots(), rows, cells};
    {
        const auto h = sw.hold();
        CHECK(h);
        CHECK_FALSE(sw.tryHold());
        sw.setPlaying(12);
    }
    CHECK(sw.playing() == 12);
    {
        auto h = sw.tryHold();
        CHECK(h);
        CHECK_FALSE(sw.tryHold());
        // Moved, it is still held; released once.
        auto moved = std::move(h);
        CHECK(moved);
        CHECK_FALSE(sw.tryHold());
    }
    CHECK(sw.tryHold());
    // Past the bank, the slot playing stays.
    {
        const auto h = sw.hold();
        sw.setPlaying(15);
    }
    CHECK(sw.playing() == 12);
}

TEST_CASE("Program change: a pause holds selections off without holding the switch", "[interop][program-change]")
{
    io::ProgramSwitch sw{toy.slots(), rows, cells};
    {
        const auto paused = sw.pause();
        CHECK_FALSE(sw.tryHold());
        // The message thread can still hold it meanwhile.
        CHECK(sw.hold());
        CHECK_FALSE(sw.tryHold());
        {
            const auto again = sw.pause(); // pauses nest
        }
        CHECK_FALSE(sw.tryHold());
    }
    CHECK(sw.tryHold());
}

TEST_CASE("Program change: a selection allocates nothing", "[interop][program-change]")
{
    Toy t;
    t.playing.rows[1] = 0.5f; // an edit to keep
    std::size_t allocations = 0;
    Selection s = Selection::unchanged;
    bool held = false;
    {
        const anoesis::test::AllocationCounter counter;
        const auto h = t.sw.tryHold();
        held = static_cast<bool>(h);
        s = t.sw.select(
            8,
            [&t](std::span<float> r, std::span<float> c)
            {
                std::ranges::copy(t.playing.rows, r.begin());
                std::ranges::copy(t.playing.cells, c.begin());
            },
            asStored, t.out);
        allocations = counter.count();
    }
    CHECK(held);
    CHECK(s == Selection::selected);
    CHECK(allocations == 0);
}

TEST_CASE("Program change: the switch from two threads at once", "[interop][program-change]")
{
    // The audio thread selects at random, each patch it leaves an edit of its
    // own; the message thread holds the switch to collect them and to change
    // the locks. Every edit ends in its slot, the last for each slot.
    Toy t;
    std::vector<float> expected(toy.slots(), -1.0f); // the audio thread's record
    std::vector<float> collected(toy.slots(), -1.0f);
    std::atomic<bool> done{false};
    std::size_t selections = 0; // the audio thread's, read after the join
    std::thread audio{
        [&]
        {
            std::mt19937 random{11}; // NOLINT(bugprone-random-generator-seed): a fixed seed, so a failure repeats
            auto out = loadStorage();
            for (int step = 1; step <= 20000; ++step)
            {
                const auto h = t.sw.tryHold();
                if (!h)
                {
                    continue; // the message thread holds it: the next block
                }
                const auto from = t.sw.playing();
                const auto stamp = static_cast<float>(step);
                const auto s = t.sw.select(
                    random() % toy.slots(),
                    [stamp](std::span<float> r, std::span<float> c)
                    {
                        std::ranges::fill(r, stamp);
                        std::ranges::fill(c, stamp);
                    },
                    asStored, out);
                if (s == Selection::selected)
                {
                    expected[from] = stamp;
                    ++selections;
                }
            }
            done.store(true, std::memory_order_release);
        }};
    const io::LockLayout layout{.rowNames = {"a", "b", "c", "d"}, .cellNames = {"x", "y"}, .groups = {}};
    io::LockSet locks{layout};
    std::size_t round = 0;
    const auto collect = [&]
    {
        const auto h = t.sw.hold();
        (void)t.sw.collect([&](std::size_t s, std::span<const float> r, std::span<const float> /*c*/)
                           { collected[s] = r[0]; });
        locks.setRow(round % rows, (round % 2) == 0);
        t.sw.setLocks(locks);
        ++round;
    };
    while (!done.load(std::memory_order_acquire))
    {
        collect();
        std::this_thread::yield();
    }
    audio.join();
    collect();
    CHECK(selections > 1000); // most tries find the switch free
    CHECK(collected == expected);
    CHECK(round > 1);
}
