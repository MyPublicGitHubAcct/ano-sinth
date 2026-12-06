// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace anoesis::interop
{

/// An atomic bitset, one bit per row: any thread marks a row, one thread (the
/// audio thread) collects and clears the marks. Lock-free; allocates only at
/// construction. A row marked twice before a collection is collected once.
class DirtyBits
{
public:
    explicit DirtyBits(std::size_t rows);

    /// Any thread. Release: what the marking thread wrote before (the row's
    /// value) is visible to the thread that collects the mark.
    void mark(std::uint32_t row) noexcept;

    /// One thread. Calls f(row) for every marked row, in row order, clearing
    /// each 64-row word with one exchange.
    template <typename F>
    void drain(const F& f)
    {
        for (std::size_t w = 0; w < words.size(); ++w)
        {
            auto bits = words[w].exchange(0, std::memory_order_acquire);
            while (bits != 0)
            {
                const auto bit = static_cast<std::uint32_t>(std::countr_zero(bits));
                f(static_cast<std::uint32_t>((w * 64) + bit));
                bits &= bits - 1;
            }
        }
    }

    /// The rows it has room for (a multiple of 64).
    [[nodiscard]] std::size_t capacity() const noexcept
    {
        return words.size() * 64;
    }

private:
    std::vector<std::atomic<std::uint64_t>> words;
};

} // namespace anoesis::interop
