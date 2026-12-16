// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "patch_load.hpp"

#include <algorithm>
#include <map>
#include <thread>

namespace anoesis::interop
{

LockSet::LockSet(const LockLayout& layout)
    : lay(&layout),
      rowsOwn(layout.rowNames.size(), 0),
      cellsOwn(layout.cellNames.size(), 0),
      groupsOn(layout.groups.size(), 0),
      rowGroups(layout.rowNames.size(), 0),
      cellGroups(layout.cellNames.size(), 0)
{
}

void LockSet::setRow(std::size_t row, bool on) noexcept
{
    if (row < rowsOwn.size())
    {
        rowsOwn[row] = on ? 1 : 0;
    }
}

void LockSet::setCell(std::size_t cell, bool on) noexcept
{
    if (cell < cellsOwn.size())
    {
        cellsOwn[cell] = on ? 1 : 0;
    }
}

void LockSet::count(std::size_t g, int by) noexcept
{
    const auto& group = lay->groups[g];
    for (const auto r : group.rows)
    {
        rowGroups[r] = static_cast<std::uint16_t>(rowGroups[r] + by);
    }
    for (const auto c : group.cells)
    {
        cellGroups[c] = static_cast<std::uint16_t>(cellGroups[c] + by);
    }
}

void LockSet::setGroup(std::size_t group, bool on) noexcept
{
    if (group >= groupsOn.size() || (groupsOn[group] != 0) == on)
    {
        return;
    }
    groupsOn[group] = on ? 1 : 0;
    count(group, on ? 1 : -1);
}

bool LockSet::setGroup(std::string_view name, bool on) noexcept
{
    const auto& groups = lay->groups;
    const auto it = std::ranges::find(groups, name, &LockGroup::name);
    if (it == groups.end())
    {
        return false;
    }
    setGroup(static_cast<std::size_t>(it - groups.begin()), on);
    return true;
}

void LockSet::clear() noexcept
{
    std::ranges::fill(rowsOwn, std::uint8_t{0});
    std::ranges::fill(cellsOwn, std::uint8_t{0});
    std::ranges::fill(groupsOn, std::uint8_t{0});
    std::ranges::fill(rowGroups, std::uint16_t{0});
    std::ranges::fill(cellGroups, std::uint16_t{0});
}

bool LockSet::row(std::size_t r) const noexcept
{
    return r < rowsOwn.size() && (rowsOwn[r] != 0 || rowGroups[r] != 0);
}

bool LockSet::cell(std::size_t c) const noexcept
{
    return c < cellsOwn.size() && (cellsOwn[c] != 0 || cellGroups[c] != 0);
}

bool LockSet::ownRow(std::size_t r) const noexcept
{
    return r < rowsOwn.size() && rowsOwn[r] != 0;
}

bool LockSet::ownCell(std::size_t c) const noexcept
{
    return c < cellsOwn.size() && cellsOwn[c] != 0;
}

bool LockSet::group(std::size_t g) const noexcept
{
    return g < groupsOn.size() && groupsOn[g] != 0;
}

std::size_t LockSet::lockedRows() const noexcept
{
    std::size_t n = 0;
    for (std::size_t r = 0; r < rowsOwn.size(); ++r)
    {
        n += row(r) ? 1U : 0U;
    }
    return n;
}

std::size_t LockSet::lockedCells() const noexcept
{
    std::size_t n = 0;
    for (std::size_t c = 0; c < cellsOwn.size(); ++c)
    {
        n += cell(c) ? 1U : 0U;
    }
    return n;
}

std::vector<std::string> LockSet::names() const
{
    std::vector<std::string> v;
    for (std::size_t r = 0; r < rowsOwn.size(); ++r)
    {
        if (rowsOwn[r] != 0)
        {
            v.push_back(lay->rowNames[r]);
        }
    }
    for (std::size_t c = 0; c < cellsOwn.size(); ++c)
    {
        if (cellsOwn[c] != 0)
        {
            v.push_back(lay->cellNames[c]);
        }
    }
    for (std::size_t g = 0; g < groupsOn.size(); ++g)
    {
        if (groupsOn[g] != 0)
        {
            v.push_back(lay->groups[g].name);
        }
    }
    return v;
}

std::size_t LockSet::setNames(std::span<const std::string> names)
{
    enum class Kind : std::uint8_t
    {
        row,
        cell,
        group,
    };
    std::map<std::string_view, std::pair<Kind, std::size_t>, std::less<>> byName;
    for (std::size_t r = 0; r < lay->rowNames.size(); ++r)
    {
        byName.emplace(lay->rowNames[r], std::pair{Kind::row, r});
    }
    for (std::size_t c = 0; c < lay->cellNames.size(); ++c)
    {
        byName.emplace(lay->cellNames[c], std::pair{Kind::cell, c});
    }
    for (std::size_t g = 0; g < lay->groups.size(); ++g)
    {
        byName.emplace(lay->groups[g].name, std::pair{Kind::group, g});
    }
    clear();
    std::size_t unknown = 0;
    for (const auto& n : names)
    {
        const auto it = byName.find(n);
        if (it == byName.end())
        {
            ++unknown;
            continue;
        }
        const auto [kind, index] = it->second;
        if (kind == Kind::row)
        {
            setRow(index, true);
        }
        else if (kind == Kind::cell)
        {
            setCell(index, true);
        }
        else
        {
            setGroup(index, true);
        }
    }
    return unknown;
}

std::string LockSet::text() const
{
    std::string t;
    for (const auto& n : names())
    {
        if (!t.empty())
        {
            t += ' ';
        }
        t += n;
    }
    return t;
}

std::size_t LockSet::setText(std::string_view text)
{
    std::vector<std::string> v;
    std::size_t at = 0;
    while (at < text.size())
    {
        const auto start = text.find_first_not_of(' ', at);
        if (start == std::string_view::npos)
        {
            break;
        }
        const auto end = std::min(text.find(' ', start), text.size());
        v.emplace_back(text.substr(start, end - start));
        at = end;
    }
    return setNames(v);
}

void resolve(const Patch& target, const LockSet& locks, ResolvedLoad& out)
{
    const auto rows = locks.layout().rowNames.size();
    const auto cells = locks.layout().cellNames.size();
    out.values.rows.resize(rows);
    out.values.cells.resize(cells);
    out.rowMask.resize(rows);
    out.cellMask.resize(cells);
    for (std::size_t r = 0; r < rows; ++r)
    {
        const bool takes = r < target.rows.size() && !locks.row(r);
        out.values.rows[r] = takes ? target.rows[r] : 0.0f;
        out.rowMask[r] = takes ? 1 : 0;
    }
    for (std::size_t c = 0; c < cells; ++c)
    {
        const bool takes = c < target.cells.size() && !locks.cell(c);
        out.values.cells[c] = takes ? target.cells[c] : 0.0f;
        out.cellMask[c] = takes ? 1 : 0;
    }
}

LoadSlot::LoadSlot(std::size_t rows, std::size_t cells, int patience) : patienceTicks(patience)
{
    pending.values.rows.assign(rows, 0.0f);
    pending.values.cells.assign(cells, 0.0f);
    pending.rowMask.assign(rows, 0);
    pending.cellMask.assign(cells, 0);
}

void LoadSlot::post(const Patch& target, const LockSet& locks)
{
    // Claim the slot: idle, or a load no block has taken yet (replaced).
    for (;;)
    {
        State s = state.load(std::memory_order_acquire);
        if ((s == State::idle || s == State::ready) &&
            state.compare_exchange_weak(s, State::writing, std::memory_order_acquire))
        {
            break;
        }
        std::this_thread::yield();
    }
    resolve(target, locks, pending);
    waited = 0;
    state.store(State::ready, std::memory_order_release);
}

bool LoadSlot::overlay(Patch& patch) const
{
    // Waiting, or being applied by the audio thread now: either way the
    // block's rows will be the load's. Only post() writes the load, and the
    // owner keeps it from running, so reading it here races nothing.
    const State s = state.load(std::memory_order_acquire);
    if (s != State::ready && s != State::applying)
    {
        return false;
    }
    const auto rows = std::min(patch.rows.size(), pending.values.rows.size());
    for (std::size_t r = 0; r < rows; ++r)
    {
        if (pending.rowMask[r] != 0)
        {
            patch.rows[r] = pending.values.rows[r];
        }
    }
    const auto cells = std::min(patch.cells.size(), pending.values.cells.size());
    for (std::size_t c = 0; c < cells; ++c)
    {
        if (pending.cellMask[c] != 0)
        {
            patch.cells[c] = pending.values.cells[c];
        }
    }
    return true;
}

bool LoadSlot::drop()
{
    for (;;)
    {
        State s = state.load(std::memory_order_acquire);
        if (s == State::ready)
        {
            // Not taken: dropped, unless the audio thread claims it first.
            if (state.compare_exchange_weak(s, State::idle, std::memory_order_acq_rel))
            {
                waited = 0;
                return true;
            }
            continue;
        }
        if (s == State::idle)
        {
            return false;
        }
        // The audio thread applies it: taken, it stays.
        std::this_thread::yield();
    }
}

bool LoadSlot::settled()
{
    for (;;)
    {
        const State s = state.load(std::memory_order_acquire);
        if (s != State::applying)
        {
            return s != State::ready;
        }
        std::this_thread::yield();
    }
}

} // namespace anoesis::interop
