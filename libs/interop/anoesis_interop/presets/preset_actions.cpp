// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "preset_actions.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace anoesis::interop
{

std::uint64_t RandomDraws::next() noexcept
{
    state += 0x9E3779B97F4A7C15U;
    auto z = state;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9U;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBU;
    return z ^ (z >> 31U);
}

namespace
{

/// A draw's top 24 bits as [0, 1), exact in a float.
float unitOf(std::uint64_t raw) noexcept
{
    return static_cast<float>(raw >> 40U) * 0x1p-24f;
}

/// A draw's top 32 bits scaled to 0 to n - 1 (Lemire's multiply).
std::size_t belowOf(std::uint64_t raw, std::size_t n) noexcept
{
    return static_cast<std::size_t>(((raw >> 32U) * static_cast<std::uint64_t>(n)) >> 32U);
}

bool sameFloat(float a, float b) noexcept
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

} // namespace

float RandomDraws::unit() noexcept
{
    return unitOf(next());
}

std::size_t RandomDraws::below(std::size_t n) noexcept
{
    return n == 0 ? 0 : belowOf(next(), n);
}

Patch randomizePatch(const Patch& from, std::span<const RowDraw> rows, std::span<const CellDraw> cells,
                     std::span<const RowMirror> mirrors, RandomDraws& draws)
{
    auto p = from;
    for (std::size_t r = 0; r < p.rows.size(); ++r)
    {
        const auto raw = draws.next();
        if (r >= rows.size() || !rows[r].drawn)
        {
            continue;
        }
        const auto& d = rows[r];
        if (!d.values.empty())
        {
            p.rows[r] = d.values[belowOf(raw, d.values.size())];
            continue;
        }
        p.rows[r] = std::clamp(d.low + (unitOf(raw) * (d.high - d.low)), 0.0f, 1.0f);
    }
    for (std::size_t c = 0; c < p.cells.size(); ++c)
    {
        const auto raw = draws.next();
        if (c < cells.size() && cells[c].drawn && cells[c].entries != 0)
        {
            p.cells[c] = static_cast<float>(belowOf(raw, cells[c].entries));
        }
    }
    for (const auto& m : mirrors)
    {
        if (m.from < p.rows.size() && m.to < p.rows.size())
        {
            p.rows[m.to] = p.rows[m.from];
        }
    }
    return p;
}

std::size_t subBankEnd(const BankLayout& layout, std::size_t slot) noexcept
{
    if (layout.perSubBank == 0)
    {
        return slot;
    }
    return ((slot / layout.perSubBank) * layout.perSubBank) + layout.perSubBank - 1;
}

std::optional<SlotRange> pasteSlot(Bank& bank, std::size_t slot, const Preset& preset)
{
    if (slot >= bank.presets.size())
    {
        return std::nullopt;
    }
    bank.presets[slot] = preset;
    return SlotRange{.first = slot, .last = slot};
}

std::optional<SlotRange> insertSlot(Bank& bank, const BankLayout& layout, std::size_t slot, const Preset& preset)
{
    if (!insertShift(bank.presets, layout, slot, preset))
    {
        return std::nullopt;
    }
    return SlotRange{.first = slot, .last = subBankEnd(layout, slot)};
}

std::optional<SlotRange> deleteSlot(Bank& bank, const BankLayout& layout, std::size_t slot, const Preset& blank)
{
    if (!deleteShift(bank.presets, layout, slot, blank))
    {
        return std::nullopt;
    }
    return SlotRange{.first = slot, .last = subBankEnd(layout, slot)};
}

std::size_t patchDifferences(const Patch& now, const Patch& reference, const LockSet* excluding)
{
    std::size_t n = 0;
    const auto rows = std::max(now.rows.size(), reference.rows.size());
    for (std::size_t r = 0; r < rows; ++r)
    {
        if (excluding != nullptr && excluding->row(r))
        {
            continue;
        }
        if (r >= now.rows.size() || r >= reference.rows.size() || !sameFloat(now.rows[r], reference.rows[r]))
        {
            ++n;
        }
    }
    const auto cells = std::max(now.cells.size(), reference.cells.size());
    for (std::size_t c = 0; c < cells; ++c)
    {
        if (excluding != nullptr && excluding->cell(c))
        {
            continue;
        }
        if (c >= now.cells.size() || c >= reference.cells.size() || !sameFloat(now.cells[c], reference.cells[c]))
        {
            ++n;
        }
    }
    return n;
}

namespace
{

const SessionEntry* entryOf(const SessionSection& section, std::string_view name)
{
    const auto it = std::ranges::find(section.entries, name, &SessionEntry::name);
    return it == section.entries.end() ? nullptr : std::addressof(*it);
}

} // namespace

std::string encodePanel(const PresetLayout& layout, std::string_view root, const PanelLayout& panel, const Patch& patch)
{
    Preset preset;
    preset.patch = patch;
    const auto whole = presetDocument(layout, preset);
    SessionState doc;
    doc.version = whole.version;
    doc.add(std::string{panel_names::panel}).addText(std::string{panel_names::name}, panel.name);
    const auto* rows = whole.find(preset_names::rows);
    const auto* menus = whole.find(preset_names::menus);
    auto& outRows = doc.add(std::string{preset_names::rows});
    for (const auto r : panel.rows)
    {
        if (const auto* e = rows == nullptr || r >= layout.rows.size() ? nullptr : entryOf(*rows, layout.rows[r].id))
        {
            outRows.addText(e->name, e->text);
        }
    }
    auto& outMenus = doc.add(std::string{preset_names::menus});
    for (const auto c : panel.cells)
    {
        if (const auto* e =
                menus == nullptr || c >= layout.cells.size() ? nullptr : entryOf(*menus, layout.cells[c].name))
        {
            outMenus.addText(e->name, e->text);
        }
    }
    return writePresetDocument(doc, root);
}

std::optional<Patch> decodePanel(const PresetLayout& layout, std::string_view root, const PanelLayout& panel,
                                 const Patch& onto, std::span<const char> text,
                                 std::span<const PresetMigration> migrations)
{
    if (text.empty() || text.size() > maxPresetBytes)
    {
        return std::nullopt;
    }
    auto doc = readPresetDocument(text, root);
    if (!doc.has_value())
    {
        return std::nullopt;
    }
    const auto* named = doc->find(panel_names::panel);
    const auto* name = named == nullptr ? nullptr : entryOf(*named, panel_names::name);
    if (name == nullptr || name->text != panel.name)
    {
        return std::nullopt;
    }
    // Every row and cell of the panel present: a panel never pastes in part.
    const auto* rows = doc->find(preset_names::rows);
    const auto* menus = doc->find(preset_names::menus);
    for (const auto r : panel.rows)
    {
        if (rows == nullptr || r >= layout.rows.size() || entryOf(*rows, layout.rows[r].id) == nullptr)
        {
            return std::nullopt;
        }
    }
    for (const auto c : panel.cells)
    {
        if (menus == nullptr || c >= layout.cells.size() || entryOf(*menus, layout.cells[c].name) == nullptr)
        {
            return std::nullopt;
        }
    }
    // Read as a preset, so its format's migrations run; only the panel's
    // rows and cells are taken.
    const auto read = presetFromDocument(layout, std::move(*doc), migrations);
    if (!read.preset.has_value())
    {
        return std::nullopt;
    }
    return copyPanelValues(panel, read.preset.value_or(Preset{}).patch, onto);
}

Patch copyPanelValues(const PanelLayout& panel, const Patch& from, const Patch& onto)
{
    auto p = onto;
    for (const auto r : panel.rows)
    {
        if (r < p.rows.size() && r < from.rows.size())
        {
            p.rows[r] = from.rows[r];
        }
    }
    for (const auto c : panel.cells)
    {
        if (c < p.cells.size() && c < from.cells.size())
        {
            p.cells[c] = from.cells[c];
        }
    }
    return p;
}

Patch copyRows(const Patch& from, std::span<const std::pair<std::size_t, std::size_t>> pairs)
{
    auto p = from;
    for (const auto& [a, b] : pairs)
    {
        if (a < from.rows.size() && b < p.rows.size())
        {
            p.rows[b] = from.rows[a];
        }
    }
    return p;
}

namespace
{

/// The length of the UTF-8 character starting at `at`: 1 to 4, or 0 if the
/// bytes there aren't one (a stray continuation, a cut or overlong
/// sequence, a surrogate, past U+10FFFF).
std::size_t characterAt(std::string_view s, std::size_t at)
{
    const auto byte = [&](std::size_t i)
    {
        return static_cast<unsigned char>(s[i]);
    };
    const auto lead = byte(at);
    if (lead < 0x80U)
    {
        return 1;
    }
    std::size_t length = 0;
    std::uint32_t code = 0;
    if ((lead & 0xE0U) == 0xC0U)
    {
        length = 2;
        code = lead & 0x1FU;
    }
    else if ((lead & 0xF0U) == 0xE0U)
    {
        length = 3;
        code = lead & 0x0FU;
    }
    else if ((lead & 0xF8U) == 0xF0U)
    {
        length = 4;
        code = lead & 0x07U;
    }
    else
    {
        return 0;
    }
    if (at + length > s.size())
    {
        return 0;
    }
    for (std::size_t i = 1; i < length; ++i)
    {
        if ((byte(at + i) & 0xC0U) != 0x80U)
        {
            return 0;
        }
        code = (code << 6U) | (byte(at + i) & 0x3FU);
    }
    constexpr std::array<std::uint32_t, 5> least{0, 0, 0x80, 0x800, 0x10000};
    if (code < least.at(length) || code > 0x10FFFFU || (code >= 0xD800U && code <= 0xDFFFU))
    {
        return 0;
    }
    return length;
}

std::string_view trimmed(std::string_view s)
{
    const auto first = s.find_first_not_of(' ');
    if (first == std::string_view::npos)
    {
        return {};
    }
    return s.substr(first, s.find_last_not_of(' ') - first + 1);
}

} // namespace

std::optional<std::string> presetName(std::string_view name)
{
    // Control characters and bytes that aren't UTF-8 as spaces, so a
    // trimming sees them.
    std::string spaced;
    spaced.reserve(name.size());
    for (std::size_t at = 0; at < name.size();)
    {
        const auto length = characterAt(name, at);
        const auto lead = static_cast<unsigned char>(name[at]);
        if (length == 0 || lead < 0x20U || lead == 0x7FU)
        {
            spaced += ' ';
            at += length == 0 ? 1 : length;
            continue;
        }
        spaced.append(name.substr(at, length));
        at += length;
    }
    const auto inner = trimmed(spaced);
    // At most maxPresetName characters, cut at a character's start.
    std::size_t end = 0;
    for (std::size_t count = 0; end < inner.size() && count < maxPresetName; ++count)
    {
        end += characterAt(inner, end);
    }
    const auto kept = trimmed(inner.substr(0, end));
    if (kept.empty())
    {
        return std::nullopt;
    }
    return std::string{kept};
}

} // namespace anoesis::interop
