// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "row_link.hpp"

#include <bit>

namespace anoesis::interop
{

namespace
{

bool sameValue(float a, float b) noexcept
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

} // namespace

RowLink::RowLink(std::size_t rows) : partners(rows, none), loaded(rows), opened(rows, 0) {}

bool RowLink::pair(std::size_t first, std::size_t second)
{
    if (first >= partners.size() || second >= partners.size() || first == second || partners[first] != none ||
        partners[second] != none)
    {
        return false;
    }
    partners[first] = static_cast<std::int32_t>(second);
    partners[second] = static_cast<std::int32_t>(first);
    order.emplace_back(static_cast<std::uint32_t>(first), static_cast<std::uint32_t>(second));
    return true;
}

std::pair<std::size_t, std::size_t> RowLink::rowsOf(std::size_t i) const noexcept
{
    return {order[i].first, order[i].second};
}

std::optional<std::size_t> RowLink::partner(std::size_t row) const noexcept
{
    if (row >= partners.size() || partners[row] == none)
    {
        return std::nullopt;
    }
    return static_cast<std::size_t>(partners[row]);
}

void RowLink::setOn(bool on) noexcept
{
    linked.store(on, std::memory_order_release);
}

bool RowLink::on() const noexcept
{
    return linked.load(std::memory_order_acquire);
}

std::optional<std::size_t> RowLink::mirrorOf(std::size_t row) const noexcept
{
    return on() ? partner(row) : std::nullopt;
}

void RowLink::markLoaded(std::size_t row) noexcept
{
    if (row < loaded.size())
    {
        loaded[row].store(1, std::memory_order_relaxed);
    }
}

bool RowLink::takeLoaded(std::size_t row) noexcept
{
    return row < loaded.size() && loaded[row].exchange(0, std::memory_order_relaxed) != 0;
}

std::optional<std::size_t> RowLink::mirrorChange(const ParameterBinding& binding, std::size_t row) noexcept
{
    // The mark is taken whether or not the link is on: a load's change is
    // drained once.
    if (takeLoaded(row))
    {
        return std::nullopt;
    }
    const auto other = mirrorOf(row);
    if (!other.has_value())
    {
        return std::nullopt;
    }
    const float v = binding.parameter(row).getValue();
    auto& p = binding.parameter(*other);
    if (sameValue(p.getValue(), v))
    {
        return std::nullopt;
    }
    p.setValue(v);
    return other;
}

void RowLink::beginEdit(const ParameterBinding& binding, std::size_t row)
{
    binding.parameter(row).beginChangeGesture();
    if (const auto other = mirrorOf(row); other.has_value() && opened[*other] == 0)
    {
        opened[*other] = 1;
        binding.parameter(*other).beginChangeGesture();
    }
}

void RowLink::edit(const ParameterBinding& binding, std::size_t row, float hostValue) const
{
    binding.parameter(row).setValueNotifyingHost(hostValue);
    if (const auto other = mirrorOf(row))
    {
        auto& p = binding.parameter(*other);
        if (!sameValue(p.getValue(), hostValue))
        {
            p.setValueNotifyingHost(hostValue);
        }
    }
}

void RowLink::endEdit(const ParameterBinding& binding, std::size_t row)
{
    binding.parameter(row).endChangeGesture();
    if (const auto other = partner(row); other.has_value() && opened[*other] != 0)
    {
        opened[*other] = 0;
        binding.parameter(*other).endChangeGesture();
    }
}

std::size_t RowLink::turnOn(const ParameterBinding& binding, Side from)
{
    if (on())
    {
        return 0;
    }
    std::size_t changed = 0;
    for (const auto& [first, second] : order)
    {
        const auto source = from == Side::first ? first : second;
        const auto target = from == Side::first ? second : first;
        const float v = binding.parameter(source).getValue();
        auto& p = binding.parameter(target);
        if (sameValue(p.getValue(), v))
        {
            continue;
        }
        // A button's way (the VST 3 portal): begin, set and end in a row.
        p.beginChangeGesture();
        p.setValueNotifyingHost(v);
        p.endChangeGesture();
        ++changed;
    }
    setOn(true);
    return changed;
}

} // namespace anoesis::interop
