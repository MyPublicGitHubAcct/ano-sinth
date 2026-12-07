// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "parameter_binding.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace anoesis::interop
{

/// Pairs of rows held equal while a switch is on
/// (docs/interop/amp-envelope-link.md#as-built). An edit of either row of a
/// pair writes both, mirrored at the edit's source: the owner mirrors the
/// host's points and a CC's as it delivers them, and the drain mirrors a
/// changed row (the host's value, the editor's) with mirrorChange(). A load
/// or a session restore mirrors nothing: the owner marks each row it sets
/// with markLoaded() before setting it, and the drain skips that change. It
/// knows rows by index, never what a row means.
///
/// The pairs are set before any thread uses the link; after that every call
/// but the editor's (beginEdit(), edit(), endEdit(), turnOn()) may come from
/// any thread, and none allocates or locks.
class RowLink final
{
public:
    /// Which row of a pair, as pair() was given it.
    enum class Side : std::uint8_t
    {
        first,
        second,
    };

    /// A link over `rows` rows with no pairs, off.
    explicit RowLink(std::size_t rows);

    /// Links two rows. False, and nothing linked, for a row out of range,
    /// a row already in a pair, or a row with itself.
    bool pair(std::size_t first, std::size_t second);
    [[nodiscard]] std::size_t pairs() const noexcept
    {
        return order.size();
    }
    /// Pair `i`'s rows, in the order pair() was given them.
    [[nodiscard]] std::pair<std::size_t, std::size_t> rowsOf(std::size_t i) const noexcept;
    /// The other row of `row`'s pair, on or off; none for a row in no pair.
    [[nodiscard]] std::optional<std::size_t> partner(std::size_t row) const noexcept;

    /// The switch alone: no row moves. Any thread.
    void setOn(bool on) noexcept;
    [[nodiscard]] bool on() const noexcept;
    /// The row an edit of `row` also writes: its partner while on, else
    /// none. Any thread.
    [[nodiscard]] std::optional<std::size_t> mirrorOf(std::size_t row) const noexcept;

    /// A row a load or a restore is about to set: the drain's next change of
    /// it mirrors nothing. Mark before setting, so the change's dirty mark
    /// publishes this one. Any thread.
    void markLoaded(std::size_t row) noexcept;
    /// Whether `row`'s change is a load's, the mark cleared. The drain.
    [[nodiscard]] bool takeLoaded(std::size_t row) noexcept;

    /// The drain's mirror of a change to `row`, on the audio thread: unless
    /// the change is a load's, its partner (while on) takes its host value,
    /// set quietly (setValue(): the host isn't told) if it differs. Returns
    /// the partner set, or none.
    std::optional<std::size_t> mirrorChange(const ParameterBinding& binding, std::size_t row) noexcept;

    // The editor's drag, on the message thread: while on, both rows inside a
    // gesture each, opened and closed together, and both values told as set.

    void beginEdit(const ParameterBinding& binding, std::size_t row);
    void edit(const ParameterBinding& binding, std::size_t row, float hostValue) const;
    /// Closes the partner's gesture if beginEdit() opened it, on or off.
    void endEdit(const ParameterBinding& binding, std::size_t row);

    /// Turning the link on, on the message thread: each pair's row on side
    /// `from` keeps its value and the other takes it, each row that changes
    /// told with a gesture of its own (begin, set and end in a row); then on.
    /// Returns the rows that changed. Already on: nothing moves.
    std::size_t turnOn(const ParameterBinding& binding, Side from);

private:
    static constexpr std::int32_t none = -1;

    std::vector<std::int32_t> partners; ///< per row: its partner, or none
    std::vector<std::pair<std::uint32_t, std::uint32_t>> order;
    std::vector<std::atomic<std::uint8_t>> loaded; ///< per row: a load's change not yet drained
    std::vector<std::uint8_t> opened; ///< per row: a partner's gesture beginEdit() opened (the message thread's)
    std::atomic<bool> linked{false};
};

} // namespace anoesis::interop
