// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace anoesis::interop
{

/// A value one thread publishes and others read whole, under a sequence lock
/// (docs/interop/session-state.md#as-built): the audio thread's readouts for
/// the GUI. The writer never waits: it bumps the sequence to odd, stores the
/// value as atomic words, and bumps it to even. A reader retries while the
/// sequence is odd or moved during its read, so it always gets one
/// publish's value, never a mix of two. The payload is atomics with fences,
/// so the race a reader retries on is no data race (Boehm, MSPC 2012).
/// Allocates nothing. One writer at a time.
template <typename T>
class Published
{
    static_assert(std::is_trivially_copyable_v<T>, "copied as words");
    static_assert(std::is_default_constructible_v<T>, "read into a T");

    using Word = std::uint64_t;
    static constexpr std::size_t wordCount = (sizeof(T) + sizeof(Word) - 1) / sizeof(Word);
    static_assert(std::atomic<Word>::is_always_lock_free);
    static_assert(std::atomic<std::uint32_t>::is_always_lock_free);

public:
    /// Holds T{} until the first publish.
    Published() noexcept
    {
        publish(T{});
    }

    /// The writer's thread.
    void publish(const T& value) noexcept
    {
        std::array<Word, wordCount> w{};
        std::memcpy(w.data(), &value, sizeof(T));
        const auto s = sequence.load(std::memory_order_relaxed);
        sequence.store(s + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        for (std::size_t i = 0; i < wordCount; ++i)
        {
            words[i].store(w[i], std::memory_order_relaxed);
        }
        sequence.store(s + 2, std::memory_order_release);
    }

    /// Any thread: the last value published.
    [[nodiscard]] T read() const noexcept
    {
        for (;;)
        {
            const auto before = sequence.load(std::memory_order_acquire);
            if ((before & 1U) != 0)
            {
                continue;
            }
            std::array<Word, wordCount> w{};
            for (std::size_t i = 0; i < wordCount; ++i)
            {
                w[i] = words[i].load(std::memory_order_relaxed);
            }
            std::atomic_thread_fence(std::memory_order_acquire);
            if (sequence.load(std::memory_order_relaxed) == before)
            {
                T value{};
                // Through void*: T may have default member initializers, and GCC
                // warns of a copy over those though T is trivially copyable.
                std::memcpy(static_cast<void*>(&value), w.data(), sizeof(T));
                return value;
            }
        }
    }

private:
    std::atomic<std::uint32_t> sequence{0};
    std::array<std::atomic<Word>, wordCount> words{};
};

} // namespace anoesis::interop
