// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "cc_laws.hpp"

#include <algorithm>
#include <cmath>

namespace anoesis::interop
{

namespace
{

float ccValueOf(int value) noexcept
{
    return static_cast<float>(std::clamp(value, 0, 127));
}

/// Step k of n from a CC value, in equal bins.
int ccBinOf(int value, int n) noexcept
{
    if (n <= 1)
    {
        return 0;
    }
    return std::min(n - 1, (std::clamp(value, 0, 127) * n) / 128);
}

/// k of n as a host value.
float ccStepValue(int k, int n) noexcept
{
    return n > 1 ? static_cast<float>(k) / static_cast<float>(n - 1) : 0.0f;
}

} // namespace

bool isBipolar(const ParameterSpec& row) noexcept
{
    const bool ranged = row.kind == ParameterKind::continuous || row.kind == ParameterKind::stepped;
    return ranged && row.minimum < 0.0f && row.maximum > 0.0f;
}

float hostValueForCc(const ParameterSpec& row, int value) noexcept
{
    switch (row.kind)
    {
    case ParameterKind::toggle:
        return value >= 64 ? 1.0f : 0.0f;
    case ParameterKind::choice:
    {
        const int capacity = std::max(row.steps, 1);
        const int entries = row.labels.empty() ? capacity : static_cast<int>(row.labels.size());
        return ccStepValue(ccBinOf(value, std::min(entries, capacity)), capacity);
    }
    case ParameterKind::stepped:
    {
        const int n = std::max(row.steps, 1);
        return ccStepValue(ccBinOf(value, n), n);
    }
    case ParameterKind::continuous:
        break;
    }
    const float v = ccValueOf(value);
    if (!isBipolar(row))
    {
        return v / 127.0f;
    }
    const float centre = (0.0f - row.minimum) / (row.maximum - row.minimum);
    if (v <= 64.0f)
    {
        return centre * v / 64.0f;
    }
    return centre + ((1.0f - centre) * (v - 64.0f) / 63.0f);
}

int bendForCc(int value) noexcept
{
    const int v = std::clamp(value, 0, 127);
    if (v <= 64)
    {
        return v * 128;
    }
    return 8192 + static_cast<int>(std::lround(static_cast<double>(v - 64) * 8191.0 / 63.0));
}

} // namespace anoesis::interop
