// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "program_change.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <thread>
#include <utility>

namespace anoesis::interop
{

namespace
{

constexpr int maxProgram = 127;

} // namespace

std::optional<std::size_t> slotOf(const BankLayout& bank, const ProgramRequest& r, std::size_t playing) noexcept
{
    if (bank.slots() == 0)
    {
        return std::nullopt;
    }
    switch (r.kind)
    {
    case ProgramRequest::Kind::next:
        return stepSlot(bank, playing, 1);
    case ProgramRequest::Kind::previous:
        return stepSlot(bank, playing, -1);
    case ProgramRequest::Kind::program:
        break;
    }
    if (r.program < 0 || std::cmp_greater_equal(r.program, bank.perSubBank))
    {
        return std::nullopt;
    }
    const auto subBank = r.subBank >= 0 ? static_cast<std::size_t>(r.subBank) : playing / bank.perSubBank;
    if (subBank >= bank.subBanks)
    {
        return std::nullopt;
    }
    return (subBank * bank.perSubBank) + static_cast<std::size_t>(r.program);
}

ProgramChangeReader::ProgramChangeReader(std::size_t subBanks) noexcept
    : subBankCount(static_cast<int>(std::min<std::size_t>(subBanks, maxProgram + 1)))
{
}

void ProgramChangeReader::setSwitches(ProgramSwitches s) noexcept
{
    on = s;
}

bool ProgramChangeReader::takes(int number) const noexcept
{
    return on.programChanges && on.bankSelect && (number == bankMsb || number == bankLsb);
}

void ProgramChangeReader::request(const ProgramRequest& r) noexcept
{
    if (pending.has_value())
    {
        ++replacedCount;
    }
    pending = r;
}

void ProgramChangeReader::choose(int subBank) noexcept
{
    // A sub-bank past the bank's chooses nothing: the last choice stands.
    if (subBank >= 0 && subBank < subBankCount)
    {
        chosen = subBank;
    }
}

bool ProgramChangeReader::programChange(int number) noexcept
{
    if (!on.programChanges || number < 0 || number > maxProgram)
    {
        return false;
    }
    request({.kind = ProgramRequest::Kind::program, .program = number, .subBank = chosen});
    return true;
}

bool ProgramChangeReader::controller(int number, int value) noexcept
{
    if (!takes(number))
    {
        return false;
    }
    if (number == bankMsb)
    {
        msbValue = value;
        // MIDI 1.0: a new MSB resets its LSB.
        lsbValue = -1;
    }
    else
    {
        lsbValue = value;
    }
    // CC 0's value, or CC 32's while CC 0 is 0 (or unsent).
    int subBank = msbValue;
    if (msbValue <= 0 && lsbValue >= 0)
    {
        subBank = lsbValue;
    }
    choose(subBank);
    return true;
}

void ProgramChangeReader::learnedProgram(int value) noexcept
{
    if (on.programChanges && value >= 0 && value <= maxProgram)
    {
        request({.kind = ProgramRequest::Kind::program, .program = value, .subBank = chosen});
    }
}

void ProgramChangeReader::learnedBank(int value) noexcept
{
    if (on.programChanges)
    {
        choose(value);
    }
}

void ProgramChangeReader::learnedStep(int direction, int value) noexcept
{
    // The edge is followed while the switch is off too, so turning it on
    // with the CC held up steps nothing.
    int& last = direction > 0 ? nextValue : previousValue;
    const bool rises = last < stepThreshold && value >= stepThreshold;
    last = value;
    if (rises && on.programChanges)
    {
        const ProgramRequest step{
            .kind = direction > 0 ? ProgramRequest::Kind::next : ProgramRequest::Kind::previous,
            .program = 0,
            .subBank = -1,
        };
        request(step);
    }
}

std::optional<ProgramRequest> ProgramChangeReader::take() noexcept
{
    auto r = pending;
    pending.reset();
    return r;
}

void ProgramChangeReader::putBack(const ProgramRequest& r) noexcept
{
    if (!pending.has_value())
    {
        pending = r;
    }
}

ProgramSwitch::Hold::~Hold()
{
    if (held != nullptr)
    {
        held->store(false, std::memory_order_release);
    }
}

ProgramSwitch::Hold::Hold(Hold&& other) noexcept : held(std::exchange(other.held, nullptr)) {}

ProgramSwitch::Hold& ProgramSwitch::Hold::operator=(Hold&& other) noexcept
{
    if (this != &other)
    {
        if (held != nullptr)
        {
            held->store(false, std::memory_order_release);
        }
        held = std::exchange(other.held, nullptr);
    }
    return *this;
}

ProgramSwitch::ProgramSwitch(std::size_t slots, std::size_t rows, std::size_t cells)
    : slotCount(slots),
      rowCount(rows),
      cellCount(cells),
      values(slots * (rows + cells), 0.0f),
      rowSizes(slots, 0),
      cellSizes(slots, 0),
      kept(slots, 0),
      rowTakes(rows, 1),
      cellTakes(cells, 1)
{
    scratch.rows.assign(rows, 0.0f);
    scratch.cells.assign(cells, 0.0f);
}

ProgramSwitch::Hold ProgramSwitch::hold() noexcept
{
    // The audio thread holds it for one selection at most: a few microseconds.
    while (gate.load(std::memory_order_relaxed) || gate.exchange(true, std::memory_order_acquire))
    {
        std::this_thread::yield();
    }
    return Hold{gate};
}

ProgramSwitch::Hold ProgramSwitch::tryHold() noexcept
{
    if (gate.load(std::memory_order_relaxed) || gate.exchange(true, std::memory_order_acquire))
    {
        return Hold{};
    }
    // Held, the pause is read after the message thread's last change to it.
    if (paused.load(std::memory_order_acquire) > 0)
    {
        gate.store(false, std::memory_order_release);
        return Hold{};
    }
    return Hold{gate};
}

ProgramSwitch::Pause::~Pause()
{
    paused->fetch_sub(1, std::memory_order_release);
}

ProgramSwitch::Pause ProgramSwitch::pause() noexcept
{
    paused.fetch_add(1, std::memory_order_acq_rel);
    // A selection that began before the pause ends before this returns; one
    // after it reads the pause.
    {
        const auto h = hold();
    }
    return Pause{paused};
}

void ProgramSwitch::setPlaying(std::size_t slot) noexcept
{
    if (slot < slotCount)
    {
        now.store(slot, std::memory_order_release);
    }
}

std::span<float> ProgramSwitch::rowsOf(std::size_t slot) noexcept
{
    return {values.data() + (slot * (rowCount + cellCount)), rowSizes[slot]};
}

std::span<float> ProgramSwitch::cellsOf(std::size_t slot) noexcept
{
    return {values.data() + (slot * (rowCount + cellCount)) + rowCount, cellSizes[slot]};
}

void ProgramSwitch::setSlot(std::size_t slot, const Patch& p) noexcept
{
    if (slot >= slotCount)
    {
        return;
    }
    rowSizes[slot] = static_cast<std::uint32_t>(std::min(p.rows.size(), rowCount));
    cellSizes[slot] = static_cast<std::uint32_t>(std::min(p.cells.size(), cellCount));
    const auto r = rowsOf(slot);
    const auto c = cellsOf(slot);
    std::copy_n(p.rows.begin(), r.size(), r.begin());
    std::copy_n(p.cells.begin(), c.size(), c.begin());
    kept[slot] = 0;
}

void ProgramSwitch::setLocks(const LockSet& locks) noexcept
{
    const auto lockRows = locks.layout().rowNames.size();
    const auto lockCells = locks.layout().cellNames.size();
    for (std::size_t r = 0; r < rowCount; ++r)
    {
        rowTakes[r] = (r < lockRows && locks.row(r)) ? 0 : 1;
    }
    for (std::size_t c = 0; c < cellCount; ++c)
    {
        cellTakes[c] = (c < lockCells && locks.cell(c)) ? 0 : 1;
    }
}

void ProgramSwitch::keepScratch(std::size_t from) noexcept
{
    const auto sameBits = [](std::span<const float> a, std::span<const float> b)
    {
        return std::ranges::equal(a, b, [](float x, float y)
                                  { return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y); });
    };
    if (sameBits(rowsOf(from), scratch.rows) && sameBits(cellsOf(from), scratch.cells))
    {
        return; // no edit
    }
    rowSizes[from] = static_cast<std::uint32_t>(rowCount);
    cellSizes[from] = static_cast<std::uint32_t>(cellCount);
    std::ranges::copy(scratch.rows, rowsOf(from).begin());
    std::ranges::copy(scratch.cells, cellsOf(from).begin());
    kept[from] = 1;
    keptCount.fetch_add(1, std::memory_order_relaxed);
}

void ProgramSwitch::copy(std::size_t slot, ResolvedLoad& out) const noexcept
{
    const auto base = slot * (rowCount + cellCount);
    for (std::size_t r = 0; r < out.values.rows.size(); ++r)
    {
        out.values.rows[r] = r < rowSizes[slot] ? values[base + r] : 0.0f;
    }
    for (std::size_t c = 0; c < out.values.cells.size(); ++c)
    {
        out.values.cells[c] = c < cellSizes[slot] ? values[base + rowCount + c] : 0.0f;
    }
}

void ProgramSwitch::mask(std::size_t slot, ResolvedLoad& out) const noexcept
{
    const auto outRows = std::min(out.values.rows.size(), out.rowMask.size());
    for (std::size_t r = 0; r < outRows; ++r)
    {
        const bool takes = r < rowSizes[slot] && rowTakes[r] != 0;
        out.rowMask[r] = takes ? 1 : 0;
        out.values.rows[r] = takes ? out.values.rows[r] : 0.0f;
    }
    const auto outCells = std::min(out.values.cells.size(), out.cellMask.size());
    for (std::size_t c = 0; c < outCells; ++c)
    {
        const bool takes = c < cellSizes[slot] && cellTakes[c] != 0;
        out.cellMask[c] = takes ? 1 : 0;
        out.values.cells[c] = takes ? out.values.cells[c] : 0.0f;
    }
}

} // namespace anoesis::interop
