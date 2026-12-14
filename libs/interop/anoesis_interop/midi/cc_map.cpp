// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "cc_map.hpp"

#include <algorithm>
#include <charconv>
#include <system_error>

namespace anoesis::interop
{

namespace
{

bool isCcNumber(int cc) noexcept
{
    return cc >= 0 && cc < CcMap::ccCount;
}

std::uint64_t field16(std::int32_t v) noexcept
{
    return static_cast<std::uint64_t>(static_cast<std::uint16_t>(static_cast<std::int16_t>(v)));
}

std::int32_t signed16(std::uint64_t word, unsigned shift) noexcept
{
    return static_cast<std::int16_t>(static_cast<std::uint16_t>((word >> shift) & 0xFFFFU));
}

} // namespace

CcMap::CcMap() noexcept
{
    clear();
}

CcMap::CcMap(std::span<const int> reserved) noexcept : CcMap()
{
    for (const int cc : reserved)
    {
        if (isCcNumber(cc))
        {
            reservedCcs[static_cast<std::size_t>(cc)] = true;
        }
    }
}

std::int32_t CcMap::target(int cc) const noexcept
{
    if (!isCcNumber(cc))
    {
        return none;
    }
    return targets[static_cast<std::size_t>(cc)].load(std::memory_order_relaxed);
}

int CcMap::ccOf(std::int32_t target) const noexcept
{
    if (target == none)
    {
        return -1;
    }
    for (std::size_t c = 0; c < targets.size(); ++c)
    {
        if (targets[c].load(std::memory_order_relaxed) == target)
        {
            return static_cast<int>(c);
        }
    }
    return -1;
}

bool CcMap::isReserved(int cc) const noexcept
{
    return isCcNumber(cc) && reservedCcs[static_cast<std::size_t>(cc)];
}

void CcMap::clear() noexcept
{
    for (auto& t : targets)
    {
        t.store(none, std::memory_order_relaxed);
    }
}

bool CcMap::assign(int cc, std::int32_t target) noexcept
{
    if (!isCcNumber(cc) || isReserved(cc) || target == none)
    {
        return false;
    }
    forget(target);
    targets[static_cast<std::size_t>(cc)].store(target, std::memory_order_relaxed);
    return true;
}

void CcMap::forget(std::int32_t target) noexcept
{
    if (target == none)
    {
        return;
    }
    for (auto& t : targets)
    {
        std::int32_t expected = target;
        t.compare_exchange_strong(expected, none, std::memory_order_relaxed);
    }
}

bool CcMap::learn(int cc) noexcept
{
    std::int32_t t = armed.load(std::memory_order_acquire);
    if (t == none || !isCcNumber(cc) || isReserved(cc))
    {
        return false;
    }
    // Only one learn takes an armed target.
    if (!armed.compare_exchange_strong(t, none, std::memory_order_acq_rel))
    {
        return false;
    }
    const std::int32_t before = target(cc);
    assign(cc, t);
    const auto previous = lastLearn();
    lastLearned.store(packLearn({
                          .count = previous.count + 1U,
                          .cc = cc,
                          .target = t,
                          .displaced = before == t ? none : before,
                      }),
                      std::memory_order_release);
    learned.store(true, std::memory_order_release);
    return true;
}

std::uint64_t CcMap::packLearn(const Learn& l) noexcept
{
    const auto cc = static_cast<std::uint64_t>(static_cast<std::uint8_t>(l.cc));
    return ((static_cast<std::uint64_t>(l.count) & 0xFFFFU) << 48U) | (cc << 40U) | (field16(l.target) << 16U) |
           field16(l.displaced);
}

CcMap::Learn CcMap::lastLearn() const noexcept
{
    const auto w = lastLearned.load(std::memory_order_acquire);
    const auto cc = static_cast<std::uint8_t>((w >> 40U) & 0xFFU);
    return {
        .count = static_cast<std::uint32_t>(w >> 48U),
        .cc = cc == 0xFFU ? -1 : static_cast<int>(cc),
        .target = signed16(w, 16U),
        .displaced = signed16(w, 0U),
    };
}

std::string CcMap::toText(const std::function<std::string(std::int32_t)>& nameOf) const
{
    std::string out;
    for (std::size_t c = 0; c < targets.size(); ++c)
    {
        const auto t = targets[c].load(std::memory_order_relaxed);
        if (t == none)
        {
            continue;
        }
        const auto name = nameOf(t);
        if (name.empty())
        {
            continue;
        }
        out += std::to_string(c);
        out += '=';
        out += name;
        out += ';';
    }
    return out;
}

std::size_t CcMap::fromText(std::string_view text,
                            const std::function<std::optional<std::int32_t>(std::string_view)>& targetOf)
{
    clear();
    std::size_t skipped = 0;
    while (!text.empty())
    {
        const auto end = std::min(text.find(';'), text.size());
        const auto entry = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        if (entry.empty())
        {
            continue;
        }
        const auto eq = entry.find('=');
        if (eq == std::string_view::npos)
        {
            ++skipped;
            continue;
        }
        const std::string number{entry.substr(0, eq)};
        int cc = -1;
        const auto parsed = std::from_chars(number.data(), number.data() + number.size(), cc);
        const bool whole = parsed.ec == std::errc{} && parsed.ptr == number.data() + number.size();
        const auto target = whole ? targetOf(entry.substr(eq + 1)) : std::nullopt;
        if (!target.has_value() || !assign(cc, target.value_or(none)))
        {
            ++skipped;
        }
    }
    return skipped;
}

} // namespace anoesis::interop
