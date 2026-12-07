// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <cstddef>
#include <utility>
#include <vector>

namespace brutalis
{

/// The AmpEnv A/B link's pairs (docs/interop/amp-envelope-link.md#as-built):
/// each of part A's four amp envelope rows (Attack, Decay, Sustain, Release)
/// with part B's same knob, part A's first, in the table's order. The
/// processor's anoesis::interop::RowLink links them; its switch is the
/// patch's cell linkCell (locking.hpp).
[[nodiscard]] std::vector<std::pair<std::size_t, std::size_t>> ampEnvelopePairs();

} // namespace brutalis
