// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <numbers>

namespace anoesis::gui::detail
{

/// A knob's sweep, as an Alt drag reads it and a knob draws it: 0 at 7:30, 1
/// at 4:30, in radians from 12 o'clock, clockwise.
inline constexpr float sweepStart = -0.75f * std::numbers::pi_v<float>;
inline constexpr float sweepEnd = 0.75f * std::numbers::pi_v<float>;

} // namespace anoesis::gui::detail
