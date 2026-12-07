// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace anoesis::interop
{

/// Whether a CC moves its row (docs/interop/midi-control.md#as-built). By
/// default a row jumps to every CC's value. With pickup on, a row whose knob
/// is somewhere else waits: it takes the controller when a CC comes within
/// half a 7-bit step of the knob, or when two CCs in a row fall on either
/// side of it (the controller crossed it). Once taken it follows every CC,
/// until the knob is moved another way (the host, the editor, a load) and has
/// to be picked up again.
///
/// One thread (the audio thread); allocates only at construction.
class CcPickup
{
public:
    /// Half a 7-bit step, in host values.
    static constexpr float window = 0.5f / 127.0f;

    explicit CcPickup(std::size_t rows);

    /// Before a block's CCs, for each row: `knob` is the row's host value
    /// now. A row a CC set that has moved since waits to be picked up again.
    void watch(std::size_t row, float knob) noexcept;
    /// Whether a CC's host value `value` moves the row whose knob is at
    /// `knob`: always unless `pickup`. Either way, it remembers the CC.
    [[nodiscard]] bool takes(std::size_t row, float value, float knob, bool pickup) noexcept;
    /// The row follows the controller from now on (a learn).
    void engage(std::size_t row) noexcept;
    /// A CC set the row to `value`.
    void moved(std::size_t row, float value) noexcept;
    [[nodiscard]] bool engaged(std::size_t row) const noexcept
    {
        return follows[row] != 0;
    }

private:
    std::vector<float> applied; ///< the host value a CC last set, NaN for none
    std::vector<float> lastCc;  ///< the last CC's host value, NaN for none
    std::vector<std::uint8_t> follows;
};

} // namespace anoesis::interop
