// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "parameter_table.hpp"

#include <anoesis_interop/anoesis_interop.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace brutalis
{

/// The text a host shows for a row's value, and its parsing back
/// (docs/interop/parameter-table.md#as-built): the LCD's two decimals and
/// unit for a linear row; four significant digits for a law's Hz, ms or
/// ratio; note values; menu labels (a spare entry shows the last real one);
/// On and Off; "-" at 0 for Wrap and a step's Velocity. Parsing ignores case,
/// spaces and a missing unit, and inverts a law by bisection.

/// Whether a synced one-knob row shows its note value: Sync on and, for an
/// LFO's Rate, Free off (a free LFO ignores Sync: manual p. 20). `rows` holds
/// every row's current value.
[[nodiscard]] bool showsNote(const Table& table, const Row& row, const anoesis::interop::RowValues& rows) noexcept;

/// The row's value as a host shows it; `note` is showsNote()'s answer.
[[nodiscard]] std::string toText(const Row& row, float value, bool note);
/// A host's text back to the row's value, or nothing for text it can't read.
[[nodiscard]] std::optional<float> fromText(const Row& row, std::string_view text, bool note);

/// A cutoff knob's own term in Hz, 4.5675 Hz x 2^knob for a knob of 0 to 10
/// (M1.11 task 4, docs/gui/layout.md#as-built): below 1 kHz to a tenth, as
/// "146.2 Hz"; above, in kHz to two decimals, as "4.68 kHz". The editor's
/// text when the user's cutoff-in-Hz setting is on; never the host's.
[[nodiscard]] std::string cutoffHzText(float knob);

} // namespace brutalis
