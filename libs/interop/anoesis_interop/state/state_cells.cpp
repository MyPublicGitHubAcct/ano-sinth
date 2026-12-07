// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "state_cells.hpp"

#include <bit>

namespace anoesis::interop
{

StateCells::StateCells(std::span<const float> initial) : values(initial.size()), dirty(initial.size())
{
    for (std::size_t i = 0; i < initial.size(); ++i)
    {
        values[i].store(initial[i], std::memory_order_relaxed);
    }
}

void StateCells::set(std::size_t cell, float value) noexcept
{
    const float before = values[cell].exchange(value, std::memory_order_relaxed);
    if (std::bit_cast<std::uint32_t>(before) == std::bit_cast<std::uint32_t>(value))
    {
        return;
    }
    // The mark's release publishes the value to the thread that collects it.
    dirty.mark(static_cast<std::uint32_t>(cell));
}

} // namespace anoesis::interop
