// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "program_change_candidates.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

namespace anoesis::test::program_change
{

namespace
{

constexpr int bankMsb = 0;
constexpr int bankLsb = 32;
constexpr int valuesPerCc = 128;

// A request in one word: bit 31 set, the program in bits 0-7, the sub-bank
// plus one in bits 8-23 (0: none chosen). Zero is an empty box.
constexpr std::uint32_t present = 0x8000'0000U;

std::uint32_t pack(const Request& r) noexcept
{
    return present | (static_cast<std::uint32_t>(r.program) & 0xFFU) |
           ((static_cast<std::uint32_t>(r.subBank + 1) & 0xFFFFU) << 8U);
}

Request unpack(std::uint32_t w) noexcept
{
    return {.program = static_cast<int>(w & 0xFFU), .subBank = static_cast<int>((w >> 8U) & 0xFFFFU) - 1};
}

} // namespace

bool operator==(const Request& a, const Request& b) noexcept
{
    return a.program == b.program && a.subBank == b.subBank;
}

std::optional<std::size_t> slotOf(const Layout& layout, Selects selects, const Request& r, std::size_t current) noexcept
{
    if (r.program < 0 || std::cmp_greater_equal(r.program, layout.perSubBank))
    {
        return std::nullopt;
    }
    const auto program = static_cast<std::size_t>(r.program);
    const auto currentSubBank = current / layout.perSubBank;
    std::size_t subBank = 0;
    switch (selects)
    {
    case Selects::firstSubBank:
        subBank = 0;
        break;
    case Selects::currentSubBank:
        subBank = currentSubBank;
        break;
    case Selects::bankSelect:
        subBank = r.subBank >= 0 ? static_cast<std::size_t>(r.subBank) : currentSubBank;
        break;
    }
    if (subBank >= layout.subBanks)
    {
        return std::nullopt;
    }
    return (subBank * layout.perSubBank) + program;
}

Reader::Reader(Layout layout, Options options) noexcept : lay(layout), opts(options) {}

bool Reader::reads(int channel) const noexcept
{
    return opts.respond && (opts.channel == 0 || opts.channel == channel);
}

void Reader::request(int program) noexcept
{
    if (pending.has_value())
    {
        ++replacedCount;
    }
    pending = Request{.program = program, .subBank = chosen};
}

bool Reader::programChange(int channel, int number) noexcept
{
    if (!reads(channel))
    {
        return false;
    }
    request(number);
    return true;
}

void Reader::chooseFromCcs() noexcept
{
    int bank = -1;
    switch (opts.bankCcs)
    {
    case BankCcs::none:
        return;
    case BankCcs::msb:
        bank = msbValue;
        break;
    case BankCcs::msbOrLsb:
        // CC 0's value, or CC 32's while CC 0 is 0 (or unsent).
        bank = msbValue;
        if (msbValue <= 0 && lsbValue >= 0)
        {
            bank = lsbValue;
        }
        break;
    case BankCcs::fourteenBit:
        if (msbValue >= 0 || lsbValue >= 0)
        {
            bank = (std::max(msbValue, 0) * valuesPerCc) + std::max(lsbValue, 0);
        }
        break;
    }
    // A bank that doesn't exist chooses nothing: the last choice stands.
    if (bank >= 0 && std::cmp_less(bank, lay.subBanks))
    {
        chosen = bank;
    }
}

bool Reader::controller(int channel, int number, int value) noexcept
{
    if (!reads(channel) || opts.bankCcs == BankCcs::none)
    {
        return false;
    }
    if (number == bankMsb)
    {
        msbValue = value;
        // MIDI 1.0: a new MSB resets its LSB.
        lsbValue = -1;
        chooseFromCcs();
        return true;
    }
    if (number == bankLsb && opts.bankCcs != BankCcs::msb)
    {
        lsbValue = value;
        chooseFromCcs();
        return true;
    }
    return false;
}

void Reader::learnedProgram(int value) noexcept
{
    if (opts.respond)
    {
        request(value);
    }
}

void Reader::learnedBank(int value) noexcept
{
    if (!opts.respond)
    {
        return;
    }
    if (opts.learnedBank == LearnedBank::bins)
    {
        chosen = static_cast<int>((static_cast<std::size_t>(value) * lay.subBanks) / valuesPerCc);
    }
    else if (value >= 0 && std::cmp_less(value, lay.subBanks))
    {
        chosen = value;
    }
}

std::optional<Request> Reader::take() noexcept
{
    auto r = pending;
    pending.reset();
    return r;
}

void Mailbox::post(const Request& r) noexcept
{
    if (word.exchange(pack(r), std::memory_order_acq_rel) != 0)
    {
        replacedCount.fetch_add(1, std::memory_order_relaxed);
    }
}

std::optional<Request> Mailbox::take() noexcept
{
    const auto w = word.exchange(0, std::memory_order_acq_rel);
    if (w == 0)
    {
        return std::nullopt;
    }
    return unpack(w);
}

} // namespace anoesis::test::program_change
