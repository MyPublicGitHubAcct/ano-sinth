// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "dirty_bits.hpp"

namespace anoesis::interop
{

DirtyBits::DirtyBits(std::size_t rows) : words((rows + 63) / 64) {}

void DirtyBits::mark(std::uint32_t row) noexcept
{
    words[row / 64].fetch_or(std::uint64_t{1} << (row % 64), std::memory_order_release);
}

} // namespace anoesis::interop
