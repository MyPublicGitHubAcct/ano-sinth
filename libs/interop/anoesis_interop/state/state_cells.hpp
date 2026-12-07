// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "../parameters/dirty_bits.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace anoesis::interop
{

/// Values that aren't host parameters (interface state, a preset's menus, an
/// instance's settings), each with a dirty bit (docs/interop/session-state.md#as-built):
/// any thread sets a value; one thread (the audio thread) collects the
/// changed cells once a block, each with its value now. A cell set twice
/// before a collection is collected once, at its last value; a cell set to
/// the value it holds is no change. Lock-free; allocates only at
/// construction. It knows cells by index, never what a cell means.
class StateCells
{
public:
    /// One cell per value, starting at it, unmarked.
    explicit StateCells(std::span<const float> initial);

    /// Any thread. Marks the cell only if its value changed (bitwise).
    void set(std::size_t cell, float value) noexcept;

    /// Any thread.
    [[nodiscard]] float get(std::size_t cell) const noexcept
    {
        return values[cell].load(std::memory_order_relaxed);
    }

    [[nodiscard]] std::size_t size() const noexcept
    {
        return values.size();
    }

    /// One thread: f(cell, value) for each cell changed since the last call,
    /// in cell order. Allocates nothing.
    template <typename F>
    void drain(const F& f)
    {
        dirty.drain([&](std::uint32_t c)
                    { f(static_cast<std::size_t>(c), values[c].load(std::memory_order_relaxed)); });
    }

private:
    std::vector<std::atomic<float>> values;
    DirtyBits dirty;
};

} // namespace anoesis::interop
