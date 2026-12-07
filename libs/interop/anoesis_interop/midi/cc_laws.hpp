// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "../parameters/parameter_spec.hpp"

namespace anoesis::interop
{

// A 7-bit control change as a host parameter's value
// (docs/interop/midi-control.md#as-built). The laws depend only on the
// row's spec:
// - a continuous row: linear, v / 127; a bipolar row (minimum < 0 < maximum)
//   centred instead, 64 exactly its zero, linear on each side of it;
// - a stepped row: 128 values in equal bins, step floor(v x steps / 128);
// - a choice: the same bins over its real entries (its labels; its steps if
//   it has none), so a menu with room to grow has no dead travel;
// - a toggle: on from 64.

/// Whether a row's range has its zero inside it.
[[nodiscard]] bool isBipolar(const ParameterSpec& row) noexcept;

/// A CC value (0-127; others clamped) as the row's host value (0-1).
[[nodiscard]] float hostValueForCc(const ParameterSpec& row, int value) noexcept;

/// A CC value as a 14-bit pitch bend (0-16383), centred: 64 is 8192, the
/// bend at rest.
[[nodiscard]] int bendForCc(int value) noexcept;

} // namespace anoesis::interop
