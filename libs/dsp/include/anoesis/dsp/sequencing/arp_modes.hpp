// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

/// The arpeggiator's modes (M1.6 task 2, decided 2026-11-27;
/// docs/dsp/arpeggiator-pattern.md, recommendations 2 and 4): a constexpr
/// registry of rows indexed by ArpMode, as the modulation registries are
/// (modulation/registry.hpp).
///
/// - ArpMode is in the demo's menu order (AR1), which is also the parameter's
///   value order (M1.9). Presets save a row's key, never its position.
/// - A row has its key, its kind, and for the walks three functions of n,
///   the number of notes in the set expanded over the Octave range: the
///   cycle's length, the expanded note's index at a position p, and whether
///   p is on the way up. Pattern (arp_pattern.hpp) owns everything else:
///   the expansion, Wrap, Random's draw, the step modes.
/// - Up/Down and Down/Up play their top and bottom notes once (2n - 2 steps,
///   1 for n = 1); the "2" variants play them twice (2n). AR2 is still the
///   demo's question; if it finds the reverse, the swap is in these rows.
/// - Rows are listed with their enum value and placed by it, and a
///   static_assert checks that every value has exactly one row.
///
/// Phase 2 adds a walk as an enum value and a row; a new kind is a row and
/// one branch in Pattern::next().
/// Doc: docs/dsp/arpeggiator-pattern.md
namespace anoesis::dsp::sequencing
{

/// The modes, in the menu's order (AR1).
enum class ArpMode : std::uint8_t
{
    up,
    down,
    upDown,
    upDown2,
    downUp,
    downUp2,
    random,
    ordered,
    step,
    chord,
};

inline constexpr std::size_t modeCount = 10;

/// How Pattern plays a mode.
enum class ModeKind : std::uint8_t
{
    pitchWalk, ///< a walk over the expanded set in pitch order
    pressWalk, ///< ... in press order (Ordered)
    random,    ///< an independent draw over the expanded set
    step,      ///< the newest key plus each step's transpose
    chord,     ///< every key plus each step's transpose
};

/// A mode's row. The functions are a walk's; the other kinds carry Up's,
/// which Pattern doesn't call.
struct ModeRow
{
    const char* key = "";
    ModeKind kind = ModeKind::pitchWalk;
    /// The cycle's length for n >= 1 expanded notes.
    std::size_t (*length)(std::size_t n) noexcept = nullptr;
    /// The expanded note's index (< n) at position p (< length(n)).
    std::size_t (*index)(std::size_t p, std::size_t n) noexcept = nullptr;
    /// Whether position p is on the way up (for a by-pitch continuation).
    bool (*ascending)(std::size_t p, std::size_t n) noexcept = nullptr;
};

/// A row with the mode it describes, for the list below.
struct ModeEntry
{
    ArpMode id = ArpMode::up;
    ModeRow row{};
};

namespace detail
{

[[nodiscard]] constexpr std::size_t straightLength(std::size_t n) noexcept
{
    return n < 1 ? 1 : n;
}

/// The ends once: 2n - 2 (1 for n = 1).
[[nodiscard]] constexpr std::size_t turnOnceLength(std::size_t n) noexcept
{
    return n <= 1 ? 1 : (2 * n) - 2;
}

/// The ends twice: 2n.
[[nodiscard]] constexpr std::size_t turnTwiceLength(std::size_t n) noexcept
{
    return n < 1 ? 1 : 2 * n;
}

[[nodiscard]] constexpr std::size_t upIndex(std::size_t p, std::size_t /*n*/) noexcept
{
    return p;
}

[[nodiscard]] constexpr std::size_t downIndex(std::size_t p, std::size_t n) noexcept
{
    return n - 1 - p;
}

/// Up, then down without repeating the top or the bottom.
[[nodiscard]] constexpr std::size_t upDownOnceIndex(std::size_t p, std::size_t n) noexcept
{
    return p < n ? p : (2 * n) - 2 - p;
}

/// Up, then down from the top again, to the bottom again.
[[nodiscard]] constexpr std::size_t upDownTwiceIndex(std::size_t p, std::size_t n) noexcept
{
    return p < n ? p : (2 * n) - 1 - p;
}

[[nodiscard]] constexpr std::size_t downUpOnceIndex(std::size_t p, std::size_t n) noexcept
{
    return n - 1 - upDownOnceIndex(p, n);
}

[[nodiscard]] constexpr std::size_t downUpTwiceIndex(std::size_t p, std::size_t n) noexcept
{
    return n - 1 - upDownTwiceIndex(p, n);
}

[[nodiscard]] constexpr bool alwaysUp(std::size_t /*p*/, std::size_t /*n*/) noexcept
{
    return true;
}

[[nodiscard]] constexpr bool alwaysDown(std::size_t /*p*/, std::size_t /*n*/) noexcept
{
    return false;
}

[[nodiscard]] constexpr bool upFirst(std::size_t p, std::size_t n) noexcept
{
    return p < n;
}

[[nodiscard]] constexpr bool downFirst(std::size_t p, std::size_t n) noexcept
{
    return p >= n;
}

[[nodiscard]] constexpr ModeEntry entry(ArpMode id, const char* key, ModeKind kind,
                                        std::size_t (*length)(std::size_t) noexcept,
                                        std::size_t (*index)(std::size_t, std::size_t) noexcept,
                                        bool (*ascending)(std::size_t, std::size_t) noexcept) noexcept
{
    return {
        .id = id,
        .row = {.key = key, .kind = kind, .length = length, .index = index, .ascending = ascending},
    };
}

/// A mode that isn't a walk: Up's functions, unused.
[[nodiscard]] constexpr ModeEntry entry(ArpMode id, const char* key, ModeKind kind) noexcept
{
    return entry(id, key, kind, straightLength, upIndex, alwaysUp);
}

} // namespace detail

/// Every mode's row, with its enum value.
inline constexpr std::array<ModeEntry, modeCount> modeEntries{
    detail::entry(ArpMode::up, "up", ModeKind::pitchWalk, detail::straightLength, detail::upIndex, detail::alwaysUp),
    detail::entry(ArpMode::down, "down", ModeKind::pitchWalk, detail::straightLength, detail::downIndex,
                  detail::alwaysDown),
    detail::entry(ArpMode::upDown, "up_down", ModeKind::pitchWalk, detail::turnOnceLength, detail::upDownOnceIndex,
                  detail::upFirst),
    detail::entry(ArpMode::upDown2, "up_down_2", ModeKind::pitchWalk, detail::turnTwiceLength, detail::upDownTwiceIndex,
                  detail::upFirst),
    detail::entry(ArpMode::downUp, "down_up", ModeKind::pitchWalk, detail::turnOnceLength, detail::downUpOnceIndex,
                  detail::downFirst),
    detail::entry(ArpMode::downUp2, "down_up_2", ModeKind::pitchWalk, detail::turnTwiceLength, detail::downUpTwiceIndex,
                  detail::downFirst),
    detail::entry(ArpMode::random, "random", ModeKind::random),
    detail::entry(ArpMode::ordered, "ordered", ModeKind::pressWalk, detail::straightLength, detail::upIndex,
                  detail::alwaysUp),
    detail::entry(ArpMode::step, "step", ModeKind::step),
    detail::entry(ArpMode::chord, "chord", ModeKind::chord),
};

namespace detail
{

/// True if every mode has exactly one entry.
[[nodiscard]] constexpr bool eachModeOnce() noexcept
{
    for (std::size_t i = 0; i < modeCount; ++i)
    {
        std::size_t found = 0;
        for (const auto& e : modeEntries)
        {
            found += static_cast<std::size_t>(e.id) == i ? 1U : 0U;
        }
        if (found != 1)
        {
            return false;
        }
    }
    return true;
}

/// Each entry's row at its enum value's index.
[[nodiscard]] constexpr std::array<ModeRow, modeCount> placedRows() noexcept
{
    std::array<ModeRow, modeCount> rows{};
    for (const auto& e : modeEntries)
    {
        rows[static_cast<std::size_t>(e.id)] = e.row;
    }
    return rows;
}

/// Every row has its three functions.
[[nodiscard]] constexpr bool everyRowComplete() noexcept
{
    return std::ranges::all_of(
        modeEntries, [](const ModeEntry& e)
        { return e.row.length != nullptr && e.row.index != nullptr && e.row.ascending != nullptr; });
}

} // namespace detail

static_assert(detail::eachModeOnce(), "every ArpMode needs exactly one row");
static_assert(detail::everyRowComplete(), "every mode row needs its three functions");

/// The rows, indexed by ArpMode.
inline constexpr std::array<ModeRow, modeCount> modeRows = detail::placedRows();

/// m's row; Up's for a value out of range.
[[nodiscard]] constexpr const ModeRow& modeRow(ArpMode m) noexcept
{
    const auto i = static_cast<std::size_t>(m);
    return modeRows[i < modeCount ? i : 0];
}

} // namespace anoesis::dsp::sequencing
