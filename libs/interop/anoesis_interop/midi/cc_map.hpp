// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace anoesis::interop
{

/// What each of the 128 control changes drives (docs/interop/midi-control.md#as-built):
/// a target, as a number the plugin gives meaning to (a row's index, or a
/// negative number of its own for something that isn't a row), or nothing.
/// One map holds the defaults and the learned CCs alike: learn and forget
/// edit it, and assign() and fromText() fill it.
///
/// A link is one to one: a CC drives one target, and a target is driven by
/// one CC. The CCs the map is made with as reserved (the ones an engine reads
/// itself) are never in it.
///
/// Threads: the audio thread reads targets and completes a learn; the
/// message thread arms a learn, forgets, assigns and loads. Lock-free; it
/// never allocates but in toText().
class CcMap
{
public:
    static constexpr std::int32_t none = -1;
    static constexpr int ccCount = 128;

    /// No CC reserved.
    CcMap() noexcept;
    /// `reserved`: CCs never mapped and never learned.
    explicit CcMap(std::span<const int> reserved) noexcept;

    /// The CC's target, or none. Any CC number; one out of 0-127 is none.
    [[nodiscard]] std::int32_t target(int cc) const noexcept;
    /// The CC that drives `target`, or -1.
    [[nodiscard]] int ccOf(std::int32_t target) const noexcept;
    [[nodiscard]] bool isReserved(int cc) const noexcept;

    /// Every CC to none.
    void clear() noexcept;
    /// `cc` drives `target` from now on: the CC forgets its earlier target and
    /// the target its earlier CC. False (nothing changed) for a reserved CC,
    /// one out of 0-127, or a target of none.
    bool assign(int cc, std::int32_t target) noexcept;
    /// `target` driven by no CC.
    void forget(std::int32_t target) noexcept;

    /// The next CC that isn't reserved will drive `target` (learn()).
    void arm(std::int32_t target) noexcept
    {
        armed.store(target, std::memory_order_release);
    }
    void disarm() noexcept
    {
        armed.store(none, std::memory_order_release);
    }
    /// The target a learn waits for, or none.
    [[nodiscard]] std::int32_t armedTarget() const noexcept
    {
        return armed.load(std::memory_order_acquire);
    }
    /// The audio thread, for each CC as it comes: completes an armed learn
    /// with `cc` (as assign()). True if it did.
    bool learn(int cc) noexcept;
    /// Whether a learn completed since the last call (the message thread then
    /// saves the map).
    [[nodiscard]] bool takeLearned() noexcept
    {
        return learned.exchange(false, std::memory_order_acq_rel);
    }

    /// The map as text, "cc=name;" for each mapped CC in order, a target's
    /// name from `nameOf` (a target it gives no name is left out).
    [[nodiscard]] std::string toText(const std::function<std::string(std::int32_t)>& nameOf) const;
    /// Clears the map, then reads `text` as toText() writes it, each name's
    /// target from `targetOf`. Entries it can't read (no '=', a CC out of
    /// range or reserved, an unknown name) are skipped; for a CC or a target
    /// given twice, the last entry wins. Returns the entries skipped.
    std::size_t fromText(std::string_view text,
                         const std::function<std::optional<std::int32_t>(std::string_view)>& targetOf);

private:
    std::array<std::atomic<std::int32_t>, ccCount> targets;
    std::array<bool, ccCount> reservedCcs{};
    std::atomic<std::int32_t> armed{none};
    std::atomic<bool> learned{false};
};

} // namespace anoesis::interop
