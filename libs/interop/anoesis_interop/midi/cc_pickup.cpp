// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "cc_pickup.hpp"

#include <bit>
#include <cmath>
#include <limits>

namespace anoesis::interop
{

namespace
{

constexpr float noCc = std::numeric_limits<float>::quiet_NaN();

bool samePickupBits(float a, float b) noexcept
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

} // namespace

CcPickup::CcPickup(std::size_t rows) : applied(rows, noCc), lastCc(rows, noCc), follows(rows, 0) {}

void CcPickup::watch(std::size_t row, float knob) noexcept
{
    if (follows[row] != 0 && !samePickupBits(knob, applied[row]))
    {
        follows[row] = 0;
        lastCc[row] = noCc;
    }
}

bool CcPickup::takes(std::size_t row, float value, float knob, bool pickup) noexcept
{
    const float before = lastCc[row];
    lastCc[row] = value;
    if (!pickup || follows[row] != 0)
    {
        return true;
    }
    const bool near = std::abs(value - knob) <= window;
    const bool crossed = !std::isnan(before) && (before - knob) * (value - knob) <= 0.0f;
    follows[row] = near || crossed ? 1 : 0;
    return follows[row] != 0;
}

void CcPickup::engage(std::size_t row) noexcept
{
    follows[row] = 1;
}

void CcPickup::moved(std::size_t row, float value) noexcept
{
    applied[row] = value;
}

} // namespace anoesis::interop
