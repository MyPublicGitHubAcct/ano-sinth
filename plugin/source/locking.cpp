// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "locking.hpp"

#include "parameter_table.hpp"

#include <anoesis/dsp/modulation/registry.hpp>

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

namespace brutalis
{

namespace
{

/// The prefixes of part A's rows and their part B counterparts.
constexpr std::array partPrefixes{
    std::pair<std::string_view, std::string_view>{"osc.a1.", "osc.b1."},
    std::pair<std::string_view, std::string_view>{"osc.a2.", "osc.b2."},
    std::pair<std::string_view, std::string_view>{"filter.a.", "filter.b."},
    std::pair<std::string_view, std::string_view>{"amp_env.a.", "amp_env.b."},
    std::pair<std::string_view, std::string_view>{"mix.a", "mix.b"},
};

anoesis::interop::LockLayout makeLayout()
{
    anoesis::interop::LockLayout l;
    const auto& rows = parameterTable().rows;
    l.rowNames.reserve(rows.size());
    for (const auto& r : rows)
    {
        l.rowNames.emplace_back(r.id);
    }
    l.cellNames.reserve(patchCells);
    for (std::size_t c = 0; c < patchCells; ++c)
    {
        l.cellNames.push_back(cellName(c));
    }

    anoesis::interop::LockGroup a{.name = std::string{locking::partA}, .rows = {}, .cells = {}};
    anoesis::interop::LockGroup b{.name = std::string{locking::partB}, .rows = {}, .cells = {}};
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        if (const auto p = partOfRow(rows[r].id))
        {
            (*p == Part::a ? a : b).rows.push_back(static_cast<std::uint32_t>(r));
        }
    }
    l.groups.push_back(std::move(a));
    l.groups.push_back(std::move(b));

    // The panels, in the table's order, then any panel only menus are on.
    const auto panelGroup = [&](const std::string& panel) -> anoesis::interop::LockGroup&
    {
        const auto name = std::string{locking::panelPrefix} + panel;
        const auto it = std::ranges::find(l.groups, name, &anoesis::interop::LockGroup::name);
        if (it != l.groups.end())
        {
            return *it;
        }
        return l.groups.emplace_back(anoesis::interop::LockGroup{.name = name, .rows = {}, .cells = {}});
    };
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        panelGroup(panelOf(rows[r].id)).rows.push_back(static_cast<std::uint32_t>(r));
    }
    for (std::size_t c = 0; c < patchCells; ++c)
    {
        panelGroup(panelOf(l.cellNames[c])).cells.push_back(static_cast<std::uint32_t>(c));
    }
    return l;
}

} // namespace

std::optional<Part> partOfRow(std::string_view id) noexcept
{
    for (const auto& [a, b] : partPrefixes)
    {
        if (id.starts_with(a))
        {
            return Part::a;
        }
        if (id.starts_with(b))
        {
            return Part::b;
        }
    }
    return std::nullopt;
}

std::string panelOf(std::string_view id)
{
    if (id.starts_with("arp."))
    {
        return "arp";
    }
    const auto dot = id.rfind('.');
    return std::string{dot == std::string_view::npos ? id : id.substr(0, dot)};
}

std::optional<std::size_t> counterpart(std::size_t row)
{
    const auto& rows = parameterTable().rows;
    if (row >= rows.size())
    {
        return std::nullopt;
    }
    const std::string_view id = rows[row].id;
    for (const auto& [a, b] : partPrefixes)
    {
        if (id.starts_with(a))
        {
            return rowIndex(std::string{b} + std::string{id.substr(a.size())});
        }
        if (id.starts_with(b))
        {
            return rowIndex(std::string{a} + std::string{id.substr(b.size())});
        }
    }
    return std::nullopt;
}

std::string cellName(std::size_t cell)
{
    return cell < destinationMenus ? session::destinationName(cell) : session::miscSourceName(cell - destinationMenus);
}

const anoesis::interop::LockLayout& lockLayout()
{
    static const auto layout = makeLayout();
    return layout;
}

anoesis::interop::Patch initPatch()
{
    anoesis::interop::Patch p;
    const auto& rows = parameterTable().rows;
    p.rows.reserve(rows.size());
    for (const auto& r : rows)
    {
        p.rows.push_back(normalisedOf(r, r.defaultValue));
    }
    p.cells.assign(patchCells, static_cast<float>(anoesis::dsp::modulation::Destination::none));
    return p;
}

anoesis::interop::Patch copyToPart(const anoesis::interop::Patch& from, Part to)
{
    auto p = from;
    const auto& rows = parameterTable().rows;
    const Part source = to == Part::a ? Part::b : Part::a;
    for (std::size_t r = 0; r < rows.size() && r < from.rows.size(); ++r)
    {
        if (partOfRow(rows[r].id) != source)
        {
            continue;
        }
        if (const auto c = counterpart(r); c.has_value() && *c < p.rows.size())
        {
            p.rows[*c] = from.rows[r];
        }
    }
    return p;
}

} // namespace brutalis
