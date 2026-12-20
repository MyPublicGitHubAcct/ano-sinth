// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "parameter_spec.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

namespace anoesis::interop
{

float intervalOf(const ParameterRange& row) noexcept
{
    switch (row.kind)
    {
    case ParameterKind::continuous:
        return 0.0f;
    case ParameterKind::stepped:
        return (row.maximum - row.minimum) / static_cast<float>(std::max(row.steps - 1, 1));
    case ParameterKind::toggle:
    case ParameterKind::choice:
        return 1.0f;
    }
    return 0.0f;
}

float denormalise(const ParameterRange& row, float normalised) noexcept
{
    const float n = std::clamp(normalised, 0.0f, 1.0f);
    float v = row.minimum + ((row.maximum - row.minimum) * n);
    const float interval = intervalOf(row);
    if (interval > 0.0f)
    {
        v = row.minimum + (interval * std::floor(((v - row.minimum) / interval) + 0.5f));
    }
    return std::clamp(v, row.minimum, row.maximum);
}

float normalise(const ParameterRange& row, float value) noexcept
{
    const float span = row.maximum - row.minimum;
    return span > 0.0f ? std::clamp((value - row.minimum) / span, 0.0f, 1.0f) : 0.0f;
}

float valueAt(const ParameterRange& row, float normalised) noexcept
{
    const float atDefault = normalise(row, row.defaultValue);
    if (std::bit_cast<std::uint32_t>(normalised) == std::bit_cast<std::uint32_t>(atDefault))
    {
        return row.defaultValue;
    }
    return denormalise(row, normalised);
}

float intervalOf(const ParameterSpec& row) noexcept
{
    return intervalOf(rangeOf(row));
}

float denormalise(const ParameterSpec& row, float normalised) noexcept
{
    return denormalise(rangeOf(row), normalised);
}

float normalise(const ParameterSpec& row, float value) noexcept
{
    return normalise(rangeOf(row), value);
}

float valueAt(const ParameterSpec& row, float normalised) noexcept
{
    return valueAt(rangeOf(row), normalised);
}

bool isValidParameterId(std::string_view id) noexcept
{
    if (id.empty() || id.front() < 'a' || id.front() > 'z' || id.back() == '.')
    {
        return false;
    }
    char previous = '.';
    for (const char c : id)
    {
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.';
        const bool emptySection = c == '.' && previous == '.';
        if (!allowed || emptySection)
        {
            return false;
        }
        previous = c;
    }
    return true;
}

} // namespace anoesis::interop
