// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Program change and bank select's candidates on a toy bank of their own
// (M1.10 task 3, stage 1; docs/interop/program-change.md): what each rule
// selects, how each reading of bank select chooses a sub-bank, the channel,
// the switch, the learned CCs, the block's last request, and the mailbox
// across two threads.

#include "program_change_candidates.hpp"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace
{

namespace pc = anoesis::test::program_change;

/// Three sub-banks of five slots: a program past 4 selects nothing.
constexpr pc::Layout toy{.subBanks = 3, .perSubBank = 5};

/// The sub-bank a sequence of bank CCs on channel 1 chooses; -1 for none.
int chosenBy(pc::BankCcs ccs, std::initializer_list<std::pair<int, int>> sequence)
{
    pc::Reader r{toy, {.bankCcs = ccs}};
    for (const auto& [number, value] : sequence)
    {
        (void)r.controller(1, number, value);
    }
    return r.chosenSubBank();
}

} // namespace

TEST_CASE("Program change: what a program change selects under each rule", "[interop][program-change]")
{
    const pc::Request plain{.program = 3, .subBank = -1};
    const pc::Request banked{.program = 3, .subBank = 2};
    // Slot 7 plays: sub-bank 1.
    CHECK(pc::slotOf(toy, pc::Selects::firstSubBank, plain, 7) == 3);
    CHECK(pc::slotOf(toy, pc::Selects::firstSubBank, banked, 7) == 3);
    CHECK(pc::slotOf(toy, pc::Selects::currentSubBank, plain, 7) == 8);
    CHECK(pc::slotOf(toy, pc::Selects::currentSubBank, banked, 7) == 8);
    CHECK(pc::slotOf(toy, pc::Selects::bankSelect, plain, 7) == 8);
    CHECK(pc::slotOf(toy, pc::Selects::bankSelect, banked, 7) == 13);
    // A program past a sub-bank's slots, or a sub-bank past the bank.
    CHECK_FALSE(pc::slotOf(toy, pc::Selects::currentSubBank, {.program = 5, .subBank = -1}, 0).has_value());
    CHECK_FALSE(pc::slotOf(toy, pc::Selects::bankSelect, {.program = 0, .subBank = 3}, 0).has_value());
}

TEST_CASE("Program change: each reading of bank select", "[interop][program-change]")
{
    using enum pc::BankCcs;
    // CC 0 alone, as the developer describes and Live's Bank field sends.
    CHECK(chosenBy(none, {{0, 1}}) == -1);
    CHECK(chosenBy(msb, {{0, 1}}) == 1);
    CHECK(chosenBy(msbOrLsb, {{0, 1}}) == 1);
    CHECK(chosenBy(fourteenBit, {{0, 1}}) == -1); // bank 128: none
    // CC 32 alone.
    CHECK(chosenBy(msb, {{32, 2}}) == -1);
    CHECK(chosenBy(msbOrLsb, {{32, 2}}) == 2);
    CHECK(chosenBy(fourteenBit, {{32, 2}}) == 2);
    // A pair, MSB then LSB.
    CHECK(chosenBy(msb, {{0, 0}, {32, 2}}) == 0);
    CHECK(chosenBy(msbOrLsb, {{0, 0}, {32, 2}}) == 2);
    CHECK(chosenBy(fourteenBit, {{0, 0}, {32, 2}}) == 2);
    CHECK(chosenBy(msb, {{0, 2}, {32, 0}}) == 2);
    CHECK(chosenBy(msbOrLsb, {{0, 2}, {32, 0}}) == 2);
    CHECK(chosenBy(fourteenBit, {{0, 2}, {32, 0}}) == -1); // bank 256
    // A new MSB resets the LSB: CC 32 = 2, then CC 0 = 0 means bank 0.
    CHECK(chosenBy(msbOrLsb, {{32, 2}, {0, 0}}) == 0);
    CHECK(chosenBy(fourteenBit, {{32, 2}, {0, 0}}) == 0);
    // A bank past the last leaves the last choice standing.
    CHECK(chosenBy(msb, {{0, 1}, {0, 9}}) == 1);
}

TEST_CASE("Program change: a bank select is consumed only where it is read", "[interop][program-change]")
{
    pc::Reader none{toy, {.bankCcs = pc::BankCcs::none}};
    CHECK_FALSE(none.controller(1, 0, 1));
    pc::Reader msb{toy, {.bankCcs = pc::BankCcs::msb}};
    CHECK(msb.controller(1, 0, 1));
    CHECK_FALSE(msb.controller(1, 32, 1));
    CHECK_FALSE(msb.controller(1, 74, 1));
    pc::Reader both{toy, {.bankCcs = pc::BankCcs::msbOrLsb}};
    CHECK(both.controller(1, 32, 1));
}

TEST_CASE("Program change: a request carries the sub-bank chosen before it", "[interop][program-change]")
{
    pc::Reader r{toy, {}};
    CHECK(r.programChange(1, 4));
    CHECK(r.take() == pc::Request{.program = 4, .subBank = -1});
    CHECK_FALSE(r.take().has_value());
    (void)r.controller(1, 0, 2);
    CHECK(r.programChange(1, 1));
    CHECK(r.take() == pc::Request{.program = 1, .subBank = 2});
    // The choice stands for later program changes (MIDI 1.0).
    CHECK(r.programChange(1, 0));
    CHECK(r.take() == pc::Request{.program = 0, .subBank = 2});
}

TEST_CASE("Program change: the block's last request, the earlier ones counted", "[interop][program-change]")
{
    pc::Reader r{toy, {}};
    CHECK(r.programChange(1, 1));
    CHECK(r.programChange(1, 2));
    (void)r.controller(1, 0, 1);
    CHECK(r.programChange(1, 3));
    CHECK(r.take() == pc::Request{.program = 3, .subBank = 1});
    CHECK(r.replaced() == 2);
}

TEST_CASE("Program change: the channel and the switch", "[interop][program-change]")
{
    pc::Reader omni{toy, {.channel = 0}};
    CHECK(omni.programChange(16, 1));
    pc::Reader one{toy, {.channel = 1}};
    CHECK_FALSE(one.programChange(2, 1));
    CHECK_FALSE(one.controller(2, 0, 1));
    CHECK(one.chosenSubBank() == -1);
    CHECK(one.programChange(1, 1));

    pc::Reader off{toy, {.respond = false}};
    CHECK_FALSE(off.programChange(1, 1));
    CHECK_FALSE(off.controller(1, 0, 1));
    off.learnedProgram(2);
    off.learnedBank(1);
    CHECK_FALSE(off.take().has_value());
    CHECK(off.chosenSubBank() == -1);
}

TEST_CASE("Program change: the learned program and bank CCs", "[interop][program-change]")
{
    pc::Reader index{toy, {.learnedBank = pc::LearnedBank::index}};
    index.learnedBank(2);
    CHECK(index.chosenSubBank() == 2);
    index.learnedBank(3); // past the last: the choice stands
    CHECK(index.chosenSubBank() == 2);
    index.learnedProgram(4);
    CHECK(index.take() == pc::Request{.program = 4, .subBank = 2});

    pc::Reader bins{toy, {.learnedBank = pc::LearnedBank::bins}};
    std::vector<int> firsts;
    int last = -1;
    for (int v = 0; v < 128; ++v)
    {
        bins.learnedBank(v);
        if (bins.chosenSubBank() != last)
        {
            last = bins.chosenSubBank();
            firsts.push_back(v);
        }
    }
    // Three equal bins: 0-42, 43-85, 86-127.
    CHECK(firsts == std::vector<int>{0, 43, 86});
}

TEST_CASE("Program change: the mailbox keeps the newest request across threads", "[interop][program-change]")
{
    CHECK(pc::Mailbox::isLockFree());
    pc::Mailbox box;
    CHECK_FALSE(box.take().has_value());
    box.post({.program = 1, .subBank = -1});
    box.post({.program = 127, .subBank = 3});
    CHECK(box.take() == pc::Request{.program = 127, .subBank = 3});
    CHECK_FALSE(box.take().has_value());
    CHECK(box.replaced() == 1);

    // One thread posts, another takes: the last request is never lost, and
    // each one is either taken or replaced.
    pc::Mailbox shared;
    constexpr int posts = 20000;
    std::atomic<bool> done{false};
    std::vector<int> taken;
    std::thread audio{[&]
                      {
                          for (int i = 0; i < posts; ++i)
                          {
                              shared.post({.program = i % 128, .subBank = (i / 128) % 4});
                          }
                          done.store(true, std::memory_order_release);
                      }};
    while (!done.load(std::memory_order_acquire))
    {
        if (const auto r = shared.take())
        {
            taken.push_back((r->subBank * 128) + r->program);
        }
    }
    audio.join();
    if (const auto r = shared.take())
    {
        taken.push_back((r->subBank * 128) + r->program);
    }
    REQUIRE_FALSE(taken.empty());
    CHECK(taken.back() == (posts - 1) % 512);
    CHECK(taken.size() + shared.replaced() == static_cast<std::size_t>(posts));
}
