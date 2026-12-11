// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "preset_layout.hpp"

#include "amp_link.hpp"
#include "locking.hpp"
#include "menu_keys.hpp"
#include "parameter_table.hpp"
#include "session_layout.hpp"

#include <cstddef>
#include <span>
#include <utility>

namespace brutalis::presets
{

namespace
{

namespace io = anoesis::interop;

io::PresetLayout build()
{
    io::PresetLayout l;
    l.root = std::string{root};
    l.format = format;
    l.rows = parameterSpecs();
    for (const auto& row : parameterTable().rows)
    {
        const auto keys = menus::menuRowKeys(row.labels);
        l.rowKeys.emplace_back(keys.begin(), keys.end());
    }
    for (std::size_t c = 0; c < patchCells; ++c)
    {
        io::PresetCell cell{.name = cellName(c), .keys = {}};
        if (c < destinationMenus)
        {
            for (const auto& r : menus::destinationKeys)
            {
                cell.keys.emplace_back(r.key);
            }
        }
        else if (c < linkCell)
        {
            for (const auto& r : menus::sourceKeys)
            {
                cell.keys.emplace_back(r.key);
            }
        }
        else
        {
            cell.keys = {std::string{session::linkOff}, std::string{session::linkOn}};
        }
        l.cells.push_back(std::move(cell));
    }
    return l;
}

} // namespace

const io::PresetLayout& layout()
{
    static const io::PresetLayout l = build();
    return l;
}

std::span<const io::PresetMigration> migrations()
{
    return {};
}

void partAWins(std::span<float> rows, std::span<const float> cells) noexcept
{
    // Built once, at the first call.
    static const auto pairs = ampEnvelopePairs();
    if (linkCell < cells.size() && cells[linkCell] >= 0.5f)
    {
        for (const auto& [a, b] : pairs)
        {
            if (a < rows.size() && b < rows.size())
            {
                rows[b] = rows[a];
            }
        }
    }
}

io::Patch partAWins(io::Patch patch)
{
    partAWins(std::span<float>{patch.rows}, std::span<const float>{patch.cells});
    return patch;
}

std::string fileName(std::string_view presetName)
{
    return io::safeFileName(presetName, fallbackName) + std::string{extension};
}

} // namespace brutalis::presets
