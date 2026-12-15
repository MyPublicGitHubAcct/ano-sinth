// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace anoesis::interop
{

/// A whole patch, what a preset holds (docs/interop/locking.md#as-built):
/// every row's host value (0-1) and every lockable cell's value (a preset's
/// menus). It knows nothing about what the rows and cells mean.
struct Patch
{
    std::vector<float> rows;
    std::vector<float> cells;
};

/// Rows and cells locked as one under one name (a part, a panel).
struct LockGroup
{
    std::string name;
    std::vector<std::uint32_t> rows;
    std::vector<std::uint32_t> cells;
};

/// What can be locked, and the names a lock persists under: each row's, each
/// cell's, each group's. The plugin gives it; no name may hold a space.
struct LockLayout
{
    std::vector<std::string> rowNames;
    std::vector<std::string> cellNames;
    std::vector<LockGroup> groups;
};

/// The user's locks: rows, cells and groups, combined as flags (a row is
/// locked if it is, or a group holding it is), so unlocking a group gives
/// back what was locked on its own. A load leaves a locked row or cell as it
/// is; nothing else reads them. Not thread-safe: its owner guards it.
class LockSet
{
public:
    /// `layout` must outlive the set and every copy of it.
    explicit LockSet(const LockLayout& layout);

    void setRow(std::size_t row, bool on) noexcept;
    void setCell(std::size_t cell, bool on) noexcept;
    void setGroup(std::size_t group, bool on) noexcept;
    /// False if no group has that name.
    bool setGroup(std::string_view name, bool on) noexcept;
    /// Nothing locked.
    void clear() noexcept;

    /// Locked: on its own or by a group.
    [[nodiscard]] bool row(std::size_t r) const noexcept;
    [[nodiscard]] bool cell(std::size_t c) const noexcept;
    /// Locked on its own.
    [[nodiscard]] bool ownRow(std::size_t r) const noexcept;
    [[nodiscard]] bool ownCell(std::size_t c) const noexcept;
    [[nodiscard]] bool group(std::size_t g) const noexcept;
    [[nodiscard]] std::size_t lockedRows() const noexcept;
    [[nodiscard]] std::size_t lockedCells() const noexcept;

    /// The locks as the scopes chosen, by name: the rows locked on their own,
    /// the cells, then the groups, each in the layout's order.
    [[nodiscard]] std::vector<std::string> names() const;
    /// The locks from names, replacing these; returns how many names the
    /// layout doesn't know (a newer build's), which are skipped.
    std::size_t setNames(std::span<const std::string> names);
    /// names() separated by spaces, and back (any run of spaces separates).
    [[nodiscard]] std::string text() const;
    std::size_t setText(std::string_view text);

    [[nodiscard]] const LockLayout& layout() const noexcept
    {
        return *lay;
    }

private:
    void count(std::size_t g, int by) noexcept;

    const LockLayout* lay;
    std::vector<std::uint8_t> rowsOwn;
    std::vector<std::uint8_t> cellsOwn;
    std::vector<std::uint8_t> groupsOn;
    std::vector<std::uint16_t> rowGroups; ///< per row: the locked groups holding it
    std::vector<std::uint16_t> cellGroups;
};

/// A load over the locks: the patch's values, and which rows and cells take
/// them (1) and which a lock keeps (0).
struct ResolvedLoad
{
    Patch values;
    std::vector<std::uint8_t> rowMask;
    std::vector<std::uint8_t> cellMask;
};

/// `target` over `locks` into `out`, reusing its storage. A row or cell past
/// the target's size is kept as if locked.
void resolve(const Patch& target, const LockSet& locks, ResolvedLoad& out);

/// One whole-patch load at a time, from the message thread to the audio
/// thread (docs/interop/locking.md#as-built): post() resolves the patch over
/// the locks into the slot, replacing a load no block has taken; the audio
/// thread's take() applies it whole before a block; a load no block takes
/// within `patience` of the message thread's ticks, tick() applies there (a
/// host that isn't running the audio). So a block never starts with part of
/// a patch, and the audio thread never reads a lock. Lock-free; take() and
/// tick() allocate nothing; post() allocates only past the sizes given at
/// construction.
class LoadSlot
{
public:
    static constexpr int defaultPatience = 2;

    LoadSlot(std::size_t rows, std::size_t cells, int patience = defaultPatience);

    /// The message thread. Waits while the audio thread applies an earlier
    /// load.
    void post(const Patch& target, const LockSet& locks);

    /// The audio thread, before a block: apply(load) if a load waits. True if
    /// one did.
    template <typename F>
    bool take(const F& apply) noexcept(noexcept(apply(std::declval<const ResolvedLoad&>())))
    {
        return claim(apply);
    }

    /// The message thread's timer: apply(load) if a load has waited past the
    /// patience. True if one did.
    template <typename F>
    bool tick(const F& apply)
    {
        if (state.load(std::memory_order_acquire) != State::ready)
        {
            waited = 0;
            return false;
        }
        if (++waited <= patienceTicks)
        {
            return false;
        }
        waited = 0;
        return claim(apply);
    }

    /// A load posted and not yet applied. Any thread.
    [[nodiscard]] bool waiting() const noexcept
    {
        return state.load(std::memory_order_acquire) == State::ready;
    }

    /// A load no block has taken, laid over `patch`: each row and cell it
    /// takes at the load's value, the rest (locked, or past the load's
    /// sizes) as they are. True if one waits. What a save must hold: until a
    /// block takes the load, the rows are the patch before it. Any thread,
    /// while its owner keeps post() from running (its guard).
    bool overlay(Patch& patch) const;

    /// The message thread: a load no block has taken is dropped, never
    /// applied (a session restored over it, a bank replaced under it). True
    /// if one was. Waits while the audio thread applies one: taken, it stays.
    bool drop();
    /// The message thread: true once no load waits, after waiting while the
    /// audio thread applies one; the rows are then the last load's and every
    /// edit's since.
    [[nodiscard]] bool settled();

private:
    enum class State : std::uint8_t
    {
        idle,
        writing,
        ready,
        applying,
    };

    template <typename F>
    bool claim(const F& apply)
    {
        State expected = State::ready;
        if (!state.compare_exchange_strong(expected, State::applying, std::memory_order_acquire))
        {
            return false;
        }
        apply(static_cast<const ResolvedLoad&>(pending));
        state.store(State::idle, std::memory_order_release);
        return true;
    }

    std::atomic<State> state{State::idle};
    ResolvedLoad pending;
    int patienceTicks;
    int waited = 0; ///< the message thread's
};

} // namespace anoesis::interop
