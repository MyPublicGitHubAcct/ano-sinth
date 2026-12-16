// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Locking's generic parts as decided (M1.9 task 6, stage 2;
// docs/interop/locking.md#as-built): the lock set (rows, cells and named
// groups, combined as flags, persisted by name), the resolve of a patch over
// it, and the slot that hands one whole load to the audio thread, with the
// message thread's timer as its fallback.

#include "allocation_counter.hpp"

#include <anoesis_interop/anoesis_interop.hpp>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

namespace io = anoesis::interop;

namespace
{

bool same(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

/// Six rows (two parts of two, a panel of two), two cells (the panel holds
/// the second), and groups that overlap: part.a and edge (row 1 and 2).
const io::LockLayout& layout()
{
    static const io::LockLayout l{
        .rowNames = {"a.x", "a.y", "b.x", "b.y", "fx.mix", "fx.time"},
        .cellNames = {"menu.one", "fx.menu"},
        .groups =
            {
                {.name = "part.a", .rows = {0, 1}, .cells = {}},
                {.name = "part.b", .rows = {2, 3}, .cells = {}},
                {.name = "panel.fx", .rows = {4, 5}, .cells = {1}},
                {.name = "edge", .rows = {1, 2}, .cells = {}},
            },
    };
    return l;
}

io::Patch patchOf(float rowValue, float cellValue)
{
    return io::Patch{
        .rows = std::vector<float>(layout().rowNames.size(), rowValue),
        .cells = std::vector<float>(layout().cellNames.size(), cellValue),
    };
}

std::vector<std::size_t> lockedRows(const io::LockSet& l)
{
    std::vector<std::size_t> v;
    for (std::size_t r = 0; r < layout().rowNames.size(); ++r)
    {
        if (l.row(r))
        {
            v.push_back(r);
        }
    }
    return v;
}

} // namespace

TEST_CASE("Locking: scopes combine as flags: unlocking a group gives back what was locked on its own", "[locks]")
{
    io::LockSet l{layout()};
    CHECK(l.lockedRows() == 0);
    CHECK(l.lockedCells() == 0);

    l.setRow(0, true);
    CHECK(l.setGroup("part.a", true));
    CHECK(lockedRows(l) == std::vector<std::size_t>{0, 1});
    // Two groups hold row 1: it stays locked until both unlock.
    CHECK(l.setGroup("edge", true));
    CHECK(lockedRows(l) == std::vector<std::size_t>{0, 1, 2});
    CHECK(l.setGroup("part.a", false));
    CHECK(lockedRows(l) == std::vector<std::size_t>{0, 1, 2});
    CHECK(l.setGroup("edge", false));
    CHECK(lockedRows(l) == std::vector<std::size_t>{0});
    CHECK(l.ownRow(0));
    CHECK_FALSE(l.ownRow(1));

    // Locking a group twice counts once.
    CHECK(l.setGroup("panel.fx", true));
    CHECK(l.setGroup("panel.fx", true));
    CHECK(l.cell(1));
    CHECK_FALSE(l.cell(0));
    CHECK(l.lockedCells() == 1);
    CHECK(l.setGroup("panel.fx", false));
    CHECK(lockedRows(l) == std::vector<std::size_t>{0});
    CHECK(l.lockedCells() == 0);

    CHECK_FALSE(l.setGroup("panel.none", true));
    // Out of range: nothing, and not locked.
    l.setRow(99, true);
    l.setCell(99, true);
    CHECK_FALSE(l.row(99));
    CHECK_FALSE(l.cell(99));
    l.clear();
    CHECK(l.lockedRows() == 0);
    CHECK(l.names().empty());
}

TEST_CASE("Locking: the locks persist by name as the scopes chosen, and a name this build doesn't know is skipped",
          "[locks]")
{
    io::LockSet l{layout()};
    l.setCell(0, true);
    l.setRow(5, true);
    (void)l.setGroup("part.b", true);
    l.setRow(1, true);
    // Rows, then cells, then groups, each in the layout's order.
    CHECK(l.names() == std::vector<std::string>{"a.y", "fx.time", "menu.one", "part.b"});
    CHECK(l.text() == "a.y fx.time menu.one part.b");

    io::LockSet back{layout()};
    back.setRow(0, true); // replaced by the names
    CHECK(back.setText(l.text()) == 0);
    CHECK(back.names() == l.names());
    CHECK(lockedRows(back) == lockedRows(l));

    CHECK(back.setText("  part.c a.x   panel.nowhere menu.one ") == 2);
    CHECK(back.names() == std::vector<std::string>{"a.x", "menu.one"});
    CHECK(back.setText("") == 0);
    CHECK(back.names().empty());
}

TEST_CASE("Locking: a load over the locks keeps each locked row and cell", "[locks]")
{
    io::LockSet l{layout()};
    l.setRow(0, true);
    (void)l.setGroup("panel.fx", true);
    io::ResolvedLoad out;
    io::resolve(patchOf(0.25f, 3.0f), l, out);
    CHECK(out.rowMask == std::vector<std::uint8_t>{0, 1, 1, 1, 0, 0});
    CHECK(out.cellMask == std::vector<std::uint8_t>{1, 0});
    CHECK(same(out.values.rows[1], 0.25f));
    CHECK(same(out.values.cells[0], 3.0f));

    // A patch short of rows or cells (an older preset's) keeps the rest.
    io::resolve(io::Patch{.rows = {0.5f, 0.5f}, .cells = {}}, io::LockSet{layout()}, out);
    CHECK(out.rowMask == std::vector<std::uint8_t>{1, 1, 0, 0, 0, 0});
    CHECK(out.cellMask == std::vector<std::uint8_t>{0, 0});
}

TEST_CASE("Locking: the slot hands one load to the audio thread, a newer load replacing one not taken", "[locks]")
{
    io::LoadSlot slot{layout().rowNames.size(), layout().cellNames.size()};
    const io::LockSet none{layout()};
    std::vector<float> seen;
    std::size_t applied = 0;
    const auto apply = [&](const io::ResolvedLoad& load)
    {
        seen = load.values.rows;
        ++applied;
    };
    CHECK_FALSE(slot.take(apply));
    CHECK_FALSE(slot.waiting());

    slot.post(patchOf(0.1f, 0.0f), none);
    CHECK(slot.waiting());
    slot.post(patchOf(0.2f, 0.0f), none);
    CHECK(slot.take(apply));
    CHECK(applied == 1);
    CHECK(same(seen[3], 0.2f));
    CHECK_FALSE(slot.take(apply));
    CHECK(applied == 1);
}

TEST_CASE("Locking: a load no block takes is applied by the message thread's timer after its patience", "[locks]")
{
    io::LoadSlot slot{layout().rowNames.size(), layout().cellNames.size(), 2};
    const io::LockSet none{layout()};
    std::size_t applied = 0;
    const auto apply = [&](const io::ResolvedLoad&)
    {
        ++applied;
    };

    CHECK_FALSE(slot.tick(apply)); // nothing waits
    slot.post(patchOf(0.5f, 1.0f), none);
    CHECK_FALSE(slot.tick(apply));
    CHECK_FALSE(slot.tick(apply));
    CHECK(slot.tick(apply));
    CHECK(applied == 1);
    CHECK_FALSE(slot.take(apply));

    // A load the audio thread took leaves the timer nothing; a new load
    // waits its full patience again.
    slot.post(patchOf(0.6f, 1.0f), none);
    CHECK_FALSE(slot.tick(apply));
    CHECK(slot.take(apply));
    CHECK_FALSE(slot.tick(apply));
    slot.post(patchOf(0.7f, 1.0f), none);
    CHECK_FALSE(slot.tick(apply));
    CHECK_FALSE(slot.tick(apply));
    CHECK(slot.tick(apply));
    CHECK(applied == 3);
}

TEST_CASE("Locking: a load no block has taken can be dropped, and the slot says when none waits", "[locks]")
{
    // M1.10 task 2 (docs/interop/banks.md#as-built): a session restored, or
    // a bank replaced, after a program was selected and before a block.
    io::LoadSlot slot{layout().rowNames.size(), layout().cellNames.size()};
    const io::LockSet none{layout()};
    std::size_t applied = 0;
    const auto apply = [&](const io::ResolvedLoad&)
    {
        ++applied;
    };
    CHECK(slot.settled());
    CHECK_FALSE(slot.drop()); // nothing to drop

    slot.post(patchOf(0.3f, 1.0f), none);
    CHECK_FALSE(slot.settled());
    CHECK(slot.drop());
    CHECK(slot.settled());
    CHECK_FALSE(slot.waiting());
    // Dropped: no block takes it, nor the timer.
    CHECK_FALSE(slot.take(apply));
    CHECK_FALSE(slot.tick(apply));
    CHECK_FALSE(slot.tick(apply));
    CHECK_FALSE(slot.tick(apply));
    CHECK(applied == 0);

    // Taken, a load stays taken.
    slot.post(patchOf(0.4f, 1.0f), none);
    CHECK(slot.take(apply));
    CHECK_FALSE(slot.drop());
    CHECK(slot.settled());
    CHECK(applied == 1);

    // The slot still takes the next.
    slot.post(patchOf(0.5f, 1.0f), none);
    CHECK(slot.take(apply));
    CHECK(applied == 2);
}

TEST_CASE("Locking: a save reads a load no block has taken over the patch, and nothing once none waits", "[locks]")
{
    // M1.12 task 2 (docs/plugin/validators-and-state.md#as-built): a session
    // saved after a program's selection and before its block holds the
    // program's patch, as the block will leave it, not the rows before it.
    io::LoadSlot slot{layout().rowNames.size(), layout().cellNames.size()};
    io::LockSet locks{layout()};
    (void)locks.setGroup("panel.fx", true);
    const auto apply = [](const io::ResolvedLoad&) {};

    auto rows = patchOf(0.9f, 7.0f);
    CHECK_FALSE(slot.overlay(rows));
    CHECK(rows.rows == patchOf(0.9f, 7.0f).rows);

    slot.post(patchOf(0.2f, 3.0f), locks);
    CHECK(slot.overlay(rows));
    // The rows the load takes are its; the locked ones (fx.mix, fx.time and
    // fx.menu) stay as they are.
    CHECK(rows.rows == std::vector<float>{0.2f, 0.2f, 0.2f, 0.2f, 0.9f, 0.9f});
    CHECK(rows.cells == std::vector<float>{3.0f, 7.0f});
    // Read, not taken: the block still applies it.
    CHECK(slot.waiting());
    CHECK(slot.take(apply));

    // Taken, or dropped: nothing to lay over.
    auto after = patchOf(0.9f, 7.0f);
    CHECK_FALSE(slot.overlay(after));
    slot.post(patchOf(0.4f, 1.0f), locks);
    CHECK(slot.drop());
    CHECK_FALSE(slot.overlay(after));
    CHECK(after.rows == patchOf(0.9f, 7.0f).rows);
    CHECK(after.cells == patchOf(0.9f, 7.0f).cells);

    // A patch shorter than the slot's (another layout's) takes what it holds.
    slot.post(patchOf(0.5f, 2.0f), io::LockSet{layout()});
    io::Patch shorter{.rows = {0.0f, 0.0f}, .cells = {}};
    CHECK(slot.overlay(shorter));
    CHECK(shorter.rows == std::vector<float>{0.5f, 0.5f});
    CHECK(shorter.cells.empty());
}

TEST_CASE("Locking: dropping waits while the audio thread applies a load, and never tears it", "[locks]")
{
    io::LoadSlot slot{layout().rowNames.size(), layout().cellNames.size()};
    std::atomic<bool> done{false};
    std::atomic<std::size_t> taken{0};
    std::thread audio{[&]
                      {
                          while (!done.load())
                          {
                              (void)slot.take([&](const io::ResolvedLoad&) { taken.fetch_add(1); });
                          }
                      }};
    const io::LockSet none{layout()};
    std::size_t dropped = 0;
    for (int i = 0; i < 4000; ++i)
    {
        slot.post(patchOf(0.25f, 1.0f), none);
        dropped += slot.drop() ? 1U : 0U;
        // Either way, nothing waits after a drop.
        CHECK(slot.settled());
    }
    done.store(true);
    audio.join();
    // Each load was either dropped or taken, never both, never lost.
    CHECK(dropped + taken.load() == 4000);
}

TEST_CASE("Locking: the audio thread takes a load without allocating", "[locks]")
{
    io::LoadSlot slot{layout().rowNames.size(), layout().cellNames.size()};
    const io::LockSet none{layout()};
    float sum = 0.0f;
    std::size_t allocations = 0;
    for (int i = 0; i < 16; ++i)
    {
        slot.post(patchOf(static_cast<float>(i) / 16.0f, 0.0f), none);
        const anoesis::test::AllocationCounter counter;
        (void)slot.take(
            [&](const io::ResolvedLoad& load)
            {
                for (const float v : load.values.rows)
                {
                    sum += v;
                }
            });
        allocations += counter.count();
    }
    CHECK(allocations == 0);
    CHECK(sum > 0.0f);
}

TEST_CASE("Locking: a load is taken whole while the message thread posts others", "[locks]")
{
    io::LoadSlot slot{layout().rowNames.size(), layout().cellNames.size()};
    std::atomic<bool> done{false};
    std::thread poster{[&]
                       {
                           const io::LockSet none{layout()};
                           const auto a = patchOf(0.25f, 1.0f);
                           const auto b = patchOf(0.75f, 2.0f);
                           for (int i = 0; i < 4000; ++i)
                           {
                               slot.post((i % 2) == 0 ? a : b, none);
                           }
                           done.store(true);
                       }};
    std::size_t taken = 0;
    std::size_t torn = 0;
    while (!done.load() || slot.waiting())
    {
        (void)slot.take(
            [&](const io::ResolvedLoad& load)
            {
                ++taken;
                const float first = load.values.rows.front();
                for (const float v : load.values.rows)
                {
                    torn += same(v, first) ? 0U : 1U;
                }
                const float cell = load.values.cells.front();
                torn += same(cell, same(first, 0.25f) ? 1.0f : 2.0f) ? 0U : 1U;
            });
    }
    poster.join();
    CHECK(taken > 0);
    CHECK(torn == 0);
}
