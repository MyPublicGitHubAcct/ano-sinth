// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "patch_load.hpp"
#include "preset_bank.hpp"
#include "preset_file.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace anoesis::interop
{

// The preset and panel actions' generic parts (docs/interop/preset-actions.md#as-built):
// Randomize's draws, the bank's Paste, Insert and Delete, what counts as an
// edit, a panel's Copy, Paste and Init as text, Copy To's rows, the
// clipboard, and a preset's name. They know nothing about what the rows and
// cells mean: the plugin gives the draws, the panels and the pairs.

/// A seeded source of draws, the same on every compiler and CPU: SplitMix64.
class RandomDraws
{
public:
    explicit RandomDraws(std::uint64_t seed) noexcept : state{seed} {}

    [[nodiscard]] std::uint64_t next() noexcept;
    /// Uniform on [0, 1): k / 2^24, exact in a float.
    [[nodiscard]] float unit() noexcept;
    /// Uniform on 0 to n - 1 (the top 32 bits scaled); 0 for n = 0.
    [[nodiscard]] std::size_t below(std::size_t n) noexcept;

private:
    std::uint64_t state;
};

/// How Randomize treats a row: kept (not drawn), or one of `values` (the
/// row's legal host values: a menu's real entries, a stepped row's steps, a
/// toggle's two), or, with none listed, uniform over [low, high) of its host
/// values.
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
struct RowMirror
{
    std::size_t from = 0;
    std::size_t to = 0;
};

/// `from` with its rows and cells drawn: one draw per row, then one per
/// cell, in order, each consumed whether drawn or kept (so a row's draw
/// doesn't depend on what else is drawn); then the mirrors.
[[nodiscard]] Patch randomizePatch(const Patch& from, std::span<const RowDraw> rows, std::span<const CellDraw> cells,
                                   std::span<const RowMirror> mirrors, RandomDraws& draws);

/// The slots an edit of the bank changed, first to last.
struct SlotRange
{
    std::size_t first = 0;
    std::size_t last = 0;

    [[nodiscard]] std::size_t count() const noexcept
    {
        return last + 1 - first;
    }
};

/// The last slot of `slot`'s sub-bank: where Insert and Delete stop.
[[nodiscard]] std::size_t subBankEnd(const BankLayout& layout, std::size_t slot) noexcept;

/// Paste: the slot's preset replaced. None past the bank.
std::optional<SlotRange> pasteSlot(Bank& bank, std::size_t slot, const Preset& preset);
/// Insert: the sub-bank's slots from `slot` move one later, its last
/// preset dropped; `preset` takes the slot. None past the bank, or a bank
/// not of the layout's size.
std::optional<SlotRange> insertSlot(Bank& bank, const BankLayout& layout, std::size_t slot, const Preset& preset);
/// Delete: the sub-bank's slots after `slot` move one earlier; its last
/// slot takes `blank`. None past the bank, or a bank not of the layout's
/// size.
std::optional<SlotRange> deleteSlot(Bank& bank, const BankLayout& layout, std::size_t slot, const Preset& blank);
/// The same shifts on anything kept per slot (a reference per slot).
template <typename T>
bool insertShift(std::vector<T>& perSlot, const BankLayout& layout, std::size_t slot, T value)
{
    if (slot >= perSlot.size() || perSlot.size() != layout.slots())
    {
        return false;
    }
    const auto end = static_cast<std::ptrdiff_t>(subBankEnd(layout, slot)) + 1;
    const auto first = perSlot.begin() + static_cast<std::ptrdiff_t>(slot);
    std::move_backward(first, perSlot.begin() + end - 1, perSlot.begin() + end);
    *first = std::move(value);
    return true;
}
template <typename T>
bool deleteShift(std::vector<T>& perSlot, const BankLayout& layout, std::size_t slot, T blank)
{
    if (slot >= perSlot.size() || perSlot.size() != layout.slots())
    {
        return false;
    }
    const auto end = perSlot.begin() + static_cast<std::ptrdiff_t>(subBankEnd(layout, slot)) + 1;
    const auto first = perSlot.begin() + static_cast<std::ptrdiff_t>(slot);
    std::move(first + 1, end, first);
    *(end - 1) = std::move(blank);
    return true;
}

/// The rows and cells of `now` that differ, bit for bit, from `reference`,
/// counted; with `excluding`, only those it doesn't lock (a locked row kept
/// apart from the preset is no edit). A row or cell one patch lacks differs.
[[nodiscard]] std::size_t patchDifferences(const Patch& now, const Patch& reference,
                                           const LockSet* excluding = nullptr);

/// A panel: its name, and the rows and cells its Copy, Paste and Init carry.
struct PanelLayout
{
    std::string name;
    std::vector<std::size_t> rows;
    std::vector<std::size_t> cells;
};

/// The panel document's names, permanent once released (the plugin's
/// tracked list checks them).
namespace panel_names
{
inline constexpr std::string_view panel = "panel";
inline constexpr std::string_view name = "name";
} // namespace panel_names

/// The panel's rows and cells of `patch` as text: the preset format's
/// document under `root` at the layout's format, a `panel` section naming
/// it, then `rows` and `menus` holding only the panel's entries.
[[nodiscard]] std::string encodePanel(const PresetLayout& layout, std::string_view root, const PanelLayout& panel,
                                      const Patch& patch);
/// The text pasted over `onto`: the panel's rows and cells take the text's,
/// everything else stays. Read as a preset is (its format's migrations run).
/// Refused whole (none): empty or too large, not the format's document
/// under `root`, another panel's, a row or cell of the panel missing, or a
/// value the preset codec refuses.
[[nodiscard]] std::optional<Patch> decodePanel(const PresetLayout& layout, std::string_view root,
                                               const PanelLayout& panel, const Patch& onto, std::span<const char> text,
                                               std::span<const PresetMigration> migrations = {});
/// `onto` with the panel's rows and cells taken from `from` (Init: from the
/// init patch).
[[nodiscard]] Patch copyPanelValues(const PanelLayout& panel, const Patch& from, const Patch& onto);
/// Copy To: each pair's second row takes its first's value from `from`.
[[nodiscard]] Patch copyRows(const Patch& from, std::span<const std::pair<std::size_t, std::size_t>> pairs);

/// Where Copy puts text and Paste reads it. The plugin's is the system's;
/// a test's, or a host with none, keeps it in memory.
class Clipboard
{
public:
    Clipboard() = default;
    Clipboard(const Clipboard&) = delete;
    Clipboard& operator=(const Clipboard&) = delete;
    Clipboard(Clipboard&&) = delete;
    Clipboard& operator=(Clipboard&&) = delete;
    virtual ~Clipboard() = default;

    virtual void put(const std::string& text) = 0;
    [[nodiscard]] virtual std::string get() const = 0;
};

/// A clipboard in memory, its owner's alone. Not thread-safe.
class MemoryClipboard final : public Clipboard
{
public:
    void put(const std::string& text) override
    {
        held = text;
    }
    [[nodiscard]] std::string get() const override
    {
        return held;
    }

private:
    std::string held;
};

/// The longest preset name, in characters (code points).
inline constexpr std::size_t maxPresetName = 64;

/// A name as a preset keeps it: surrounding spaces trimmed, control
/// characters (and invalid UTF-8's bytes) as spaces, at most maxPresetName
/// characters cut at a character's start, trimmed again. None if nothing is
/// left.
[[nodiscard]] std::optional<std::string> presetName(std::string_view name);

} // namespace anoesis::interop
