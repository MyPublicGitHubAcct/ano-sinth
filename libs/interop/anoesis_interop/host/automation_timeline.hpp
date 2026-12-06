// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace anoesis::interop
{

/// One automation point as a plugin format gives it, before the block it
/// belongs to: from sample `offset` of the block, row `row` holds the host
/// value `value` (0-1), reached along a line over the `ramp` samples before it
/// (0 or 1: a step). A VST3 queue's point is the end of a line from the point
/// before it (from -1 for the first); an AU ramp ends at its last frame.
struct HostPoint
{
    std::uint32_t row = 0;
    std::int32_t offset = 0;
    float value = 0.0f;
    std::int32_t ramp = 0;
};

/// A row's host value from a sample of the block on.
struct TimedValue
{
    std::int32_t offset = 0;
    std::uint32_t row = 0;
    float value = 0.0f;
};

/// The host's automation points, sample-accurate (docs/interop/host-bridge.md#as-built):
/// a block's points, collected before it, become the values each row takes in
/// time order: every point at its sample, and along a line every `grid`-th
/// sample counted from prepare() (an absolute grid, so the values don't depend
/// on how the host splits its blocks). Only changes are kept: a value equal
/// (bitwise) to the row's last is dropped, so a host resending a value never
/// moves the engine.
///
/// A row with points in a block takes them; whatever reached it otherwise in
/// that block (the dirty bits) is left to the caller to ignore. A row whose
/// points didn't fit is dropped from the block and falls back to the caller's
/// value at the block's start (counted by dropped()).
///
/// One thread (the audio thread): add() before the block, build() at its
/// start. Allocates only in the constructor and prepare().
class AutomationTimeline
{
public:
    /// `initial`: each row's host value now. `pointCapacity`: points a block
    /// holds. `grid`: the samples between values along a line (at least 1).
    AutomationTimeline(std::span<const float> initial, std::size_t pointCapacity, int grid);

    /// Restarts the grid's count and sizes the timeline for blocks of up to
    /// `maxBlockSize` (a larger block keeps every point, but may drop values
    /// along its lines). Discards any points waiting.
    void prepare(std::size_t maxBlockSize);

    /// A point for the next block. Past the capacity it is dropped, and its
    /// row with it.
    void add(const HostPoint& point) noexcept;

    /// Whether the row's points carry it in the next block.
    [[nodiscard]] bool takesPoints(std::size_t row) const noexcept
    {
        return pointed[row] == 1;
    }

    /// A value the row reached another way (the dirty bits): where its next
    /// line starts, and what a point must differ from.
    void set(std::size_t row, float value) noexcept
    {
        values[row] = value;
    }
    [[nodiscard]] float value(std::size_t row) const noexcept
    {
        return values[row];
    }

    /// The block of `n` samples: its values in time order (a row's own in the
    /// order they came), each a change, offsets in [0, n). A point past the
    /// block is its line's value at the block's last sample. Consumes the
    /// points and moves the grid on by `n`.
    [[nodiscard]] std::span<const TimedValue> build(std::size_t n) noexcept;

    /// Drops the points waiting (a block the plugin doesn't render) and moves
    /// the grid on by `n`.
    void skip(std::size_t n) noexcept;

    /// Points dropped since construction, and values along lines.
    [[nodiscard]] std::size_t dropped() const noexcept
    {
        return droppedCount;
    }

private:
    struct Point
    {
        HostPoint point;
        std::uint32_t order = 0;
    };
    struct Entry
    {
        TimedValue value;
        std::uint32_t order = 0;
    };

    void clearPoints() noexcept;

    std::vector<float> values;         ///< each row's host value, as last sent
    std::vector<std::uint8_t> pointed; ///< per row: 1 takes points, 2 dropped
    // Sized ahead (the constructor and prepare()) and filled by count, so the
    // audio thread never grows them.
    std::vector<Point> points;
    std::vector<Entry> entries;
    std::vector<TimedValue> changes;
    std::size_t pointCount = 0;
    std::size_t entryCount = 0;
    std::size_t lineCapacity = 0; ///< entries along lines a block holds
    std::uint64_t clock = 0;      ///< samples since prepare()
    std::int64_t grid;
    std::size_t droppedCount = 0;
    bool rowDropped = false; ///< a row dropped since the last block
};

} // namespace anoesis::interop
