// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Program change and bank select's candidates (M1.10 task 3, stage 1;
// docs/interop/program-change.md): what the audio thread reads from MIDI to
// select a program, and how it crosses to the message thread.
// - **Reader** (the audio thread): MIDI program changes, bank selects (CC 0
//   and CC 32) and the CCs learned to the program and the bank, read under
//   one set of candidate options into one request per block, the last.
// - **What a program change selects** (`Selects`): program n of the first
//   sub-bank (the manual's "only the first 128"), of the current sub-bank,
//   or of the sub-bank a bank select chose (else the current one).
// - **How bank select is read** (`BankCcs`): not at all, CC 0's value as the
//   sub-bank (the developer: "CC0 to change the sub-banks"), CC 0's or else
//   CC 32's, or the two as one 14-bit bank number (MIDI 1.0).
// - **Mailbox**: one request crossing to the message thread, lock-free, a
//   newer one replacing one not yet taken.
//
// Generic: a layout of sub-banks and slots, no MIDI library; the plugin's
// router (tests/plugin/program_change_router.hpp) feeds it JUCE's messages.

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace anoesis::test::program_change
{

/// The bank's shape: sub-banks of slots, slot s in sub-bank s / perSubBank.
struct Layout
{
    std::size_t subBanks = 4;
    std::size_t perSubBank = 128;
};

enum class Selects : std::uint8_t
{
    firstSubBank,   ///< program n is slot n: only the first sub-bank (the manual)
    currentSubBank, ///< program n of the sub-bank the current slot is in
    bankSelect,     ///< program n of the sub-bank a bank select chose, else the current one
};

enum class BankCcs : std::uint8_t
{
    none,        ///< CC 0 and CC 32 are ordinary CCs
    msb,         ///< CC 0's value is the sub-bank; CC 32 is an ordinary CC
    msbOrLsb,    ///< CC 0's value, or CC 32's while CC 0 is 0 (CC 0 resets CC 32)
    fourteenBit, ///< CC 0 x 128 + CC 32 is the bank number (CC 0 resets CC 32)
};

enum class LearnedBank : std::uint8_t
{
    index, ///< the CC's value is the sub-bank (0, 1, 2, 3), as CC 0's; past the last ignored
    bins,  ///< the CC's 128 values in equal bins, one per sub-bank (a fader; MC4's rule)
};

struct Options
{
    Selects selects = Selects::bankSelect;
    BankCcs bankCcs = BankCcs::msb;
    LearnedBank learnedBank = LearnedBank::index;
    /// The channel read, 1-16; 0 for every channel (omni).
    int channel = 0;
    /// Sylenth1's `programchanges`: off, nothing is read and nothing taken.
    bool respond = true;
};

/// What the audio thread asks for: a program within a sub-bank, and the
/// sub-bank a bank select chose, if any (the message thread resolves it
/// against the current slot).
struct Request
{
    int program = 0;  ///< 0-127
    int subBank = -1; ///< -1: none chosen
};

[[nodiscard]] bool operator==(const Request& a, const Request& b) noexcept;

/// The slot a request selects with `selects` while `current` plays; none for
/// a program past a sub-bank's slots.
[[nodiscard]] std::optional<std::size_t> slotOf(const Layout& layout, Selects selects, const Request& r,
                                                std::size_t current) noexcept;

/// The audio thread's reader. Each call is one message of the block, in
/// order; take() gives the block's last request. Allocates nothing.
class Reader
{
public:
    Reader(Layout layout, Options options) noexcept;

    /// A MIDI program change (channel 1-16, number 0-127). True if read.
    bool programChange(int channel, int number) noexcept;
    /// A CC (channel 1-16): true if it is a bank select the options read (so
    /// it isn't an ordinary CC: not learnable, not mapped, not the engine's).
    bool controller(int channel, int number, int value) noexcept;
    /// The value of a CC the user's map gives the program, or the bank (any
    /// channel: the map is omni, MC2).
    void learnedProgram(int value) noexcept;
    void learnedBank(int value) noexcept;

    /// The block's last request, once; none if the block held none.
    [[nodiscard]] std::optional<Request> take() noexcept;
    /// Requests a later one in the same block replaced, since construction.
    [[nodiscard]] std::size_t replaced() const noexcept
    {
        return replacedCount;
    }
    /// The sub-bank bank select has chosen; -1 for none yet.
    [[nodiscard]] int chosenSubBank() const noexcept
    {
        return chosen;
    }

private:
    [[nodiscard]] bool reads(int channel) const noexcept;
    void request(int program) noexcept;
    /// The sub-bank the bank CCs now name, if it exists.
    void chooseFromCcs() noexcept;

    Layout lay;
    Options opts;
    int msbValue = -1;
    int lsbValue = -1;
    int chosen = -1;
    std::optional<Request> pending;
    std::size_t replacedCount = 0;
};

/// One request from the audio thread to the message thread: post() replaces
/// a request not yet taken, take() empties the box. Lock-free, one word.
class Mailbox
{
public:
    /// The audio thread.
    void post(const Request& r) noexcept;
    /// The message thread.
    [[nodiscard]] std::optional<Request> take() noexcept;
    /// Requests a newer one replaced before the message thread took them.
    [[nodiscard]] std::size_t replaced() const noexcept
    {
        return replacedCount.load(std::memory_order_relaxed);
    }

    [[nodiscard]] static bool isLockFree() noexcept
    {
        return std::atomic<std::uint32_t>::is_always_lock_free;
    }

private:
    std::atomic<std::uint32_t> word{0};
    std::atomic<std::size_t> replacedCount{0};
};

} // namespace anoesis::test::program_change
