// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "automation_timeline.hpp"

#include <algorithm>
#include <bit>

namespace anoesis::interop
{

namespace
{

/// Values along lines a block holds at most, whatever the rows and the
/// block: 1 MB of entries. Past it a line's values thin out; its points stay.
constexpr std::size_t maxLineEntries = std::size_t{1} << 16U;

/// The line through (x0, y0) and (x1, y1) at x, in double, rounded once.
float onLine(double x0, double y0, double x1, double y1, double x) noexcept
{
    return static_cast<float>(y0 + ((y1 - y0) * (x - x0) / (x1 - x0)));
}

} // namespace

AutomationTimeline::AutomationTimeline(std::span<const float> initial, std::size_t pointCapacity, int gridSamples)
    : values(initial.begin(), initial.end()), pointed(initial.size(), 0), grid(std::max(gridSamples, 1))
{
    points.resize(std::max<std::size_t>(pointCapacity, 1));
    entries.resize(points.size());
    changes.resize(points.size());
}

void AutomationTimeline::prepare(std::size_t maxBlockSize)
{
    const auto perRow = (maxBlockSize / static_cast<std::size_t>(grid)) + 2;
    lineCapacity = std::min(values.size() * perRow, maxLineEntries);
    // Each point is one entry, plus the values along lines.
    entries.resize(points.size() + lineCapacity);
    changes.resize(entries.size());
    clearPoints();
    clock = 0;
}

void AutomationTimeline::add(const HostPoint& point) noexcept
{
    if (point.row >= pointed.size() || pointed[point.row] == 2)
    {
        ++droppedCount;
        return;
    }
    if (pointCount == points.size())
    {
        // The row's other points go with it: it takes the caller's value.
        pointed[point.row] = 2;
        rowDropped = true;
        ++droppedCount;
        return;
    }
    points[pointCount] = {.point = point, .order = static_cast<std::uint32_t>(pointCount)};
    ++pointCount;
    pointed[point.row] = 1;
}

std::span<const TimedValue> AutomationTimeline::build(std::size_t n) noexcept
{
    entryCount = 0;
    if (n == 0)
    {
        clearPoints();
        return {};
    }
    // Each row's points in time, then in the order they came.
    const std::span held{points.data(), pointCount};
    std::ranges::sort(held,
                      [](const Point& a, const Point& b)
                      {
                          if (a.point.row != b.point.row)
                          {
                              return a.point.row < b.point.row;
                          }
                          if (a.point.offset != b.point.offset)
                          {
                              return a.point.offset < b.point.offset;
                          }
                          return a.order < b.order;
                      });

    const auto block = static_cast<std::int64_t>(n);
    const auto last = static_cast<std::int32_t>(n - 1);
    const auto now = static_cast<std::int64_t>(clock);
    std::uint32_t order = 0;
    std::size_t lineEntries = 0;
    const auto push = [&](std::int32_t at, std::uint32_t row, float v)
    {
        entries[entryCount] = {.value = {.offset = at, .row = row, .value = v}, .order = order++};
        ++entryCount;
    };

    for (std::size_t i = 0; i < held.size(); ++i)
    {
        const auto& p = held[i].point;
        if (pointed[p.row] != 1)
        {
            continue;
        }
        // The line starts at the row's point before (this block's), else at
        // its value now, from the block's -1 at the earliest.
        const bool first = i == 0 || held[i - 1].point.row != p.row;
        const float from = first ? values[p.row] : entries[entryCount - 1].value.value;
        const auto begin = std::max<std::int64_t>(std::int64_t{p.offset} - p.ramp, -1);
        const bool ramped = p.ramp > 1;
        if (ramped)
        {
            // Every grid-th sample from the prepare() on, after the line's start.
            const auto firstAbs = now + std::max<std::int64_t>(begin + 1, 0);
            auto t = ((firstAbs + grid - 1) / grid * grid) - now;
            for (; t < p.offset && t < block; t += grid)
            {
                if (lineEntries == lineCapacity)
                {
                    ++droppedCount;
                    continue;
                }
                ++lineEntries;
                push(static_cast<std::int32_t>(t), p.row,
                     onLine(static_cast<double>(begin), from, static_cast<double>(p.offset), p.value,
                            static_cast<double>(t)));
            }
        }
        if (p.offset > last && ramped)
        {
            // Past the block: the line's value at its last sample, where the
            // next block's line starts.
            push(last, p.row,
                 begin < last ? onLine(static_cast<double>(begin), from, static_cast<double>(p.offset), p.value,
                                       static_cast<double>(last))
                              : from);
        }
        else
        {
            push(std::clamp(p.offset, 0, last), p.row, p.value);
        }
    }

    const std::span built{entries.data(), entryCount};
    std::ranges::sort(
        built, [](const Entry& a, const Entry& b)
        { return a.value.offset < b.value.offset || (a.value.offset == b.value.offset && a.order < b.order); });
    std::size_t changeCount = 0;
    for (const auto& e : built)
    {
        auto& v = values[e.value.row];
        if (std::bit_cast<std::uint32_t>(v) != std::bit_cast<std::uint32_t>(e.value.value))
        {
            v = e.value.value;
            changes[changeCount] = e.value;
            ++changeCount;
        }
    }
    clearPoints();
    clock += n;
    return {changes.data(), changeCount};
}

void AutomationTimeline::skip(std::size_t n) noexcept
{
    clearPoints();
    clock += n;
}

void AutomationTimeline::clearPoints() noexcept
{
    for (const auto& p : std::span{points.data(), pointCount})
    {
        pointed[p.point.row] = 0;
    }
    // A row dropped may have no point kept.
    if (rowDropped)
    {
        std::ranges::fill(pointed, std::uint8_t{0});
        rowDropped = false;
    }
    pointCount = 0;
}

} // namespace anoesis::interop
