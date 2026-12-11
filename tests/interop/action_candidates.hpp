// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The preset and panel actions' candidates (M1.10 task 4, stage 1;
// docs/interop/preset-actions.md), generic: they know nothing about Brutalis.
// - **Randomize**: each row drawn over its own legal values or a range of
//   host values, or kept; each cell over its entries, or kept; pairs of rows
//   mirrored after the draw (a link's). One draw per row and per cell whether
//   it is drawn or kept, so the same seed gives a row the same value in every
//   scope that draws it.
// - **The bank's edits**: paste (overwrite a slot), insert and delete, each
//   shifting the slots after it across the whole bank or within the slot's
//   sub-bank.
// - **Edited**: the patch against a reference, every row and cell, or the
//   unlocked ones only.
// - **A panel's Copy, Paste and Init**: a panel's rows and cells as text in
//   the preset format (D7) under a root of its own; pasted over the patch
//   playing, refused whole if it is another panel's or damaged; Init, the
//   panel's rows at their defaults.
// - **Copy To**: rows copied onto other rows by pairs.
// - **The clipboard**: one per instance, or one per process.

#pragma once

#include <anoesis_interop/anoesis_interop.hpp>

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace anoesis::test::actions
{

using interop::Bank;
using interop::BankLayout;
using interop::LockSet;
using interop::Patch;
using interop::Preset;
using interop::PresetLayout;

/// A seeded source of draws, the same on every compiler and CPU: SplitMix64.
class Draws
{
public:
    explicit Draws(std::uint64_t seed) noexcept : state{seed} {}

    [[nodiscard]] std::uint64_t next() noexcept;
    /// Uniform on [0, 1): k / 2^24, exact in a float.
    [[nodiscard]] float unit() noexcept;
    /// Uniform on 0 to n - 1; 0 for n = 0.
    [[nodiscard]] std::size_t below(std::size_t n) noexcept;

private:
    std::uint64_t state;
};

/// How Randomize treats a row. Kept: not drawn. Else one of `values` (the
/// row's legal host values: a menu's real entries, a stepped row's steps, a
/// toggle's two), or, with none listed, uniform over [low, high) in host
/// value.
struct RowDraw
{
    bool drawn = false;
    float low = 0.0f;
    float high = 1.0f;
    std::vector<float> values;
};

/// How Randomize treats a cell: drawn over entries 0 to `entries` - 1, or
/// kept.
struct CellDraw
{
    bool drawn = false;
    std::size_t entries = 0;
};

/// After the draw, row `to` takes row `from`'s value (a link's partner).
struct Mirror
{
    std::size_t from = 0;
    std::size_t to = 0;
};

/// `from` with its rows and cells drawn: one draw per row, then one per
/// cell, in order, each consumed whether drawn or kept; then the mirrors.
[[nodiscard]] Patch randomize(const Patch& from, std::span<const RowDraw> rows, std::span<const CellDraw> cells,
                              std::span<const Mirror> mirrors, Draws& draws);

/// Where insert and delete shift the slots after the one edited.
enum class Shift : std::uint8_t
{
    bank,    ///< to the bank's last slot: the bank's order is one list (512)
    subBank, ///< to the sub-bank's last slot: each sub-bank is a list (128)
};

/// The slots an edit changed, first to last.
struct Changed
{
    std::size_t first = 0;
    std::size_t last = 0;

    [[nodiscard]] std::size_t count() const noexcept
    {
        return last + 1 - first;
    }
};

/// Paste: the slot's preset replaced. None past the bank.
std::optional<Changed> pasteSlot(Bank& bank, std::size_t slot, const Preset& preset);
/// Insert: the slots from `slot` move one later, the range's last one
/// dropped; `preset` takes the slot. None past the bank.
std::optional<Changed> insertSlot(Bank& bank, const BankLayout& layout, std::size_t slot, const Preset& preset,
                                  Shift shift);
/// Delete: the slots after `slot` move one earlier; the range's last slot
/// takes `blank`. None past the bank.
std::optional<Changed> deleteSlot(Bank& bank, const BankLayout& layout, std::size_t slot, const Preset& blank,
                                  Shift shift);

/// What counts as edited: any row or cell differing, bit for bit, from the
/// reference; or only the ones `locks` leaves free (a locked row kept apart
/// from the preset is no edit).
[[nodiscard]] bool differs(const Patch& now, const Patch& reference, const LockSet* excluding = nullptr);
/// The rows and cells that differ, counted.
[[nodiscard]] std::size_t differences(const Patch& now, const Patch& reference, const LockSet* excluding = nullptr);

/// A panel: its name, and the rows and cells its Copy, Paste and Init carry.
struct Panel
{
    std::string name;
    std::vector<std::size_t> rows;
    std::vector<std::size_t> cells;
};

/// The panel's rows and cells of `patch` as text: the preset format's
/// document under `root`, a `panel` section naming it, then `rows` and
/// `menus` holding only the panel's entries.
[[nodiscard]] std::string copyPanel(const PresetLayout& layout, std::string_view root, const Panel& panel,
                                    const Patch& patch);
/// The text pasted over `onto`: the panel's rows and cells take the text's,
/// everything else stays. Refused whole (none): not the format's document
/// under `root`, another panel's, a row or cell of the panel missing, or a
/// value the preset codec refuses.
[[nodiscard]] std::optional<Patch> pastePanel(const PresetLayout& layout, std::string_view root, const Panel& panel,
                                              const Patch& onto, std::span<const char> text);
/// Init: the panel's rows at their defaults, its cells at entry 0.
[[nodiscard]] Patch initPanel(const PresetLayout& layout, const Panel& panel, const Patch& onto);
/// Copy To: each pair's second row takes its first's value.
[[nodiscard]] Patch copyRows(const Patch& from, std::span<const std::pair<std::size_t, std::size_t>> pairs);

/// Where Copy puts the text and Paste reads it.
class Clipboard
{
public:
    Clipboard() = default;
    Clipboard(const Clipboard&) = delete;
    Clipboard& operator=(const Clipboard&) = delete;
    Clipboard(Clipboard&&) = delete;
    Clipboard& operator=(Clipboard&&) = delete;
    virtual ~Clipboard() = default;

    virtual void put(std::string text) = 0;
    [[nodiscard]] virtual std::string get() const = 0;
};

/// One per instance: another instance never sees it.
class InstanceClipboard final : public Clipboard
{
public:
    void put(std::string text) override;
    [[nodiscard]] std::string get() const override;

private:
    std::string held;
};

/// One per process: every instance in the host shares it.
class ProcessClipboard final : public Clipboard
{
public:
    void put(std::string text) override;
    [[nodiscard]] std::string get() const override;

private:
    static std::mutex& access();
    static std::string& held();
};

/// A toy layout of 8 rows and 2 cells: two twin oscillators (level, octave,
/// wave), an echo effect (on, time, mode), and a destination menu and its
/// amount. Panels: osc.a, osc.b, fx.echo (without its switch), mod.
[[nodiscard]] const PresetLayout& toyLayout();
[[nodiscard]] Panel toyPanel(std::string_view name);
inline constexpr std::string_view toyPanelRoot = "toy_panel";

} // namespace anoesis::test::actions
