// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "amp_link.hpp"

#include "locking.hpp"
#include "parameter_table.hpp"

#include <string_view>

namespace brutalis
{

std::vector<std::pair<std::size_t, std::size_t>> ampEnvelopePairs()
{
    std::vector<std::pair<std::size_t, std::size_t>> pairs;
    const auto& rows = parameterTable().rows;
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        if (!std::string_view{rows[r].id}.starts_with("amp_env.a."))
        {
            continue;
        }
        if (const auto other = counterpart(r))
        {
            pairs.emplace_back(r, *other);
        }
    }
    return pairs;
}

} // namespace brutalis
