// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <array>
#include <atomic>
#include <cstddef>

namespace brutalis::shim
{

/// The AU shim's instances (docs/interop/host-bridge.md#as-built): JUCE's
/// instance pointer, which every AU method gets as `self`, and its shim. AU
/// calls its methods through plain function pointers, the same for every
/// instance, so a method finds its shim here. Lock-free: an instance is added
/// at Open and removed at Close (any thread), and found on the audio thread.
/// Past `Slots` instances an instance runs without a shim.
template <typename T, std::size_t Slots = 128>
class InstanceRegistry
{
public:
    /// Adds `self` and its shim. False when every slot is taken.
    bool add(const void* self, T* shim) noexcept
    {
        for (auto& e : entries)
        {
            const void* expected = nullptr;
            if (e.self.compare_exchange_strong(expected, self, std::memory_order_acq_rel))
            {
                e.shim.store(shim, std::memory_order_release);
                return true;
            }
        }
        return false;
    }

    /// The shim of `self`, or nullptr (none, or not yet stored).
    [[nodiscard]] T* find(const void* self) const noexcept
    {
        for (const auto& e : entries)
        {
            if (e.self.load(std::memory_order_acquire) == self)
            {
                return e.shim.load(std::memory_order_acquire);
            }
        }
        return nullptr;
    }

    /// Removes `self`, handing back its shim to delete (nullptr: none). The
    /// host renders no more with it (AU's Close).
    T* remove(const void* self) noexcept
    {
        for (auto& e : entries)
        {
            if (e.self.load(std::memory_order_acquire) == self)
            {
                auto* shim = e.shim.exchange(nullptr, std::memory_order_acq_rel);
                e.self.store(nullptr, std::memory_order_release);
                return shim;
            }
        }
        return nullptr;
    }

private:
    struct Entry
    {
        std::atomic<const void*> self{nullptr};
        std::atomic<T*> shim{nullptr};
    };
    std::array<Entry, Slots> entries{};
};

} // namespace brutalis::shim
