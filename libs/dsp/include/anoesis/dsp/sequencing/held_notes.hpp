// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>
#include <utility>

/// The arpeggiator's held-note set (M1.6 task 2, decided 2026-11-27;
/// docs/dsp/arpeggiator-pattern.md, recommendation 3):
///
/// - One entry per MIDI key (128), so every key can be held and the set has
///   no limit to reach. Fixed size, no allocation.
/// - Pitch order is a 128-bit set: the i-th lowest key is found by popcount,
///   and forEachSorted() walks the keys once, lowest first.
/// - Press order is a list. A key pressed again while held moves to the end
///   of the press order and takes its new velocity.
/// - Each key's velocity, held to 1-127.
/// - sameAs() compares the keys and their press order: a velocity change
///   alone isn't a change of the set.
///
/// Keys outside 0-127 are ignored. Real-time safe.
/// Doc: docs/dsp/arpeggiator-pattern.md
namespace anoesis::dsp::sequencing
{

/// The MIDI keys, 0-127.
inline constexpr std::size_t keyCount = 128;

class HeldNotes
{
public:
    /// Holds `key` with `velocity` (held to 1-127), at the end of the press
    /// order, whether or not it was already held.
    void press(int key, int velocity) noexcept
    {
        if (!isKey(key))
        {
            return;
        }
        remove(key);
        const auto k = static_cast<std::size_t>(key);
        bits[k / 64] |= std::uint64_t{1} << (k % 64);
        order[count] = static_cast<std::uint8_t>(key);
        ++count;
        velocities[k] = static_cast<std::uint8_t>(clampVelocity(velocity));
    }

    /// Lets `key` go; nothing if it isn't held.
    void release(int key) noexcept
    {
        if (isKey(key))
        {
            remove(key);
        }
    }

    void clear() noexcept
    {
        bits = {};
        count = 0;
    }

    [[nodiscard]] std::size_t size() const noexcept
    {
        return count;
    }

    [[nodiscard]] bool empty() const noexcept
    {
        return count == 0;
    }

    [[nodiscard]] bool contains(int key) const noexcept
    {
        if (!isKey(key))
        {
            return false;
        }
        const auto k = static_cast<std::size_t>(key);
        return ((bits[k / 64] >> (k % 64)) & 1U) != 0;
    }

    /// The i-th lowest key, or -1 when i >= size().
    [[nodiscard]] int sorted(std::size_t i) const noexcept
    {
        for (std::size_t w = 0; w < bits.size(); ++w)
        {
            auto word = bits[w];
            const auto inWord = static_cast<std::size_t>(std::popcount(word));
            if (i < inWord)
            {
                for (std::size_t j = 0; j < i; ++j)
                {
                    word &= word - 1; // clear the lowest set bit
                }
                return static_cast<int>((w * 64) + static_cast<std::size_t>(std::countr_zero(word)));
            }
            i -= inWord;
        }
        return -1;
    }

    /// The i-th key in press order (0 the oldest), or -1 when i >= size().
    [[nodiscard]] int pressed(std::size_t i) const noexcept
    {
        return i < count ? order[i] : -1;
    }

    /// The most recently pressed key still held, or -1.
    [[nodiscard]] int newest() const noexcept
    {
        return count == 0 ? -1 : order[count - 1];
    }

    /// The velocity `key` was last pressed with (1-127); 0 outside 0-127.
    [[nodiscard]] int velocityOf(int key) const noexcept
    {
        return isKey(key) ? velocities[static_cast<std::size_t>(key)] : 0;
    }

    /// Calls f(key) for every held key, lowest first: one pass over the bits.
    template <typename F>
    void forEachSorted(const F& f) const noexcept(std::is_nothrow_invocable_v<const F&, int>)
    {
        for (std::size_t w = 0; w < bits.size(); ++w)
        {
            for (auto word = bits[w]; word != 0; word &= word - 1)
            {
                f(static_cast<int>((w * 64) + static_cast<std::size_t>(std::countr_zero(word))));
            }
        }
    }

    /// The same keys in the same press order (velocities aside).
    [[nodiscard]] bool sameAs(const HeldNotes& other) const noexcept
    {
        if (bits != other.bits || count != other.count)
        {
            return false;
        }
        for (std::size_t i = 0; i < count; ++i)
        {
            if (order[i] != other.order[i])
            {
                return false;
            }
        }
        return true;
    }

private:
    [[nodiscard]] static constexpr bool isKey(int key) noexcept
    {
        return key >= 0 && std::cmp_less(key, keyCount);
    }

    [[nodiscard]] static constexpr int clampVelocity(int velocity) noexcept
    {
        if (velocity < 1)
        {
            return 1;
        }
        return velocity > 127 ? 127 : velocity;
    }

    /// Takes a held key out of both orders.
    void remove(int key) noexcept
    {
        if (!contains(key))
        {
            return;
        }
        const auto k = static_cast<std::size_t>(key);
        bits[k / 64] &= ~(std::uint64_t{1} << (k % 64));
        const auto held = std::span{order}.first(count);
        const auto it = std::ranges::find(held, static_cast<std::uint8_t>(key));
        std::copy(it + 1, held.end(), it); // the later keys move down one place
        --count;
    }

    std::array<std::uint64_t, 2> bits{};
    std::array<std::uint8_t, keyCount> order{};
    std::array<std::uint8_t, keyCount> velocities{};
    std::size_t count = 0;
};

} // namespace anoesis::dsp::sequencing
