// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "action_candidates.hpp"

#include <algorithm>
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

namespace anoesis::test::actions
{

namespace io = anoesis::interop;

std::uint64_t Draws::next() noexcept
{
    state += 0x9E3779B97F4A7C15U;
    auto z = state;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9U;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBU;
    return z ^ (z >> 31U);
}

float Draws::unit() noexcept
{
    return static_cast<float>(next() >> 40U) * 0x1p-24f;
}

std::size_t Draws::below(std::size_t n) noexcept
{
    if (n == 0)
    {
        return 0;
    }
    // The top 32 bits scaled (Lemire's multiply), the same on every compiler.
    const auto top = next() >> 32U;
    return static_cast<std::size_t>((top * static_cast<std::uint64_t>(n)) >> 32U);
}

Patch randomize(const Patch& from, std::span<const RowDraw> rows, std::span<const CellDraw> cells,
                std::span<const Mirror> mirrors, Draws& draws)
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
            const auto top = raw >> 32U;
            p.rows[r] = d.values[static_cast<std::size_t>((top * d.values.size()) >> 32U)];
            continue;
        }
        const float u = static_cast<float>(raw >> 40U) * 0x1p-24f;
        p.rows[r] = std::clamp(d.low + (u * (d.high - d.low)), 0.0f, 1.0f);
    }
    for (std::size_t c = 0; c < p.cells.size(); ++c)
    {
        const auto raw = draws.next();
        if (c >= cells.size() || !cells[c].drawn || cells[c].entries == 0)
        {
            continue;
        }
        const auto top = raw >> 32U;
        p.cells[c] = static_cast<float>((top * cells[c].entries) >> 32U);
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

namespace
{

/// The last slot an insert or delete at `slot` shifts.
std::size_t rangeEnd(const BankLayout& layout, std::size_t slot, Shift shift)
{
    if (shift == Shift::bank || layout.perSubBank == 0)
    {
        return layout.slots() - 1;
    }
    return ((slot / layout.perSubBank) * layout.perSubBank) + layout.perSubBank - 1;
}

bool sameFloat(float a, float b) noexcept
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

} // namespace

std::optional<Changed> pasteSlot(Bank& bank, std::size_t slot, const Preset& preset)
{
    if (slot >= bank.presets.size())
    {
        return std::nullopt;
    }
    bank.presets[slot] = preset;
    return Changed{.first = slot, .last = slot};
}

std::optional<Changed> insertSlot(Bank& bank, const BankLayout& layout, std::size_t slot, const Preset& preset,
                                  Shift shift)
{
    if (slot >= bank.presets.size() || bank.presets.size() != layout.slots())
    {
        return std::nullopt;
    }
    const auto end = rangeEnd(layout, slot, shift);
    const auto first = bank.presets.begin() + static_cast<std::ptrdiff_t>(slot);
    const auto last = bank.presets.begin() + static_cast<std::ptrdiff_t>(end) + 1;
    std::move_backward(first, last - 1, last);
    *first = preset;
    return Changed{.first = slot, .last = end};
}

std::optional<Changed> deleteSlot(Bank& bank, const BankLayout& layout, std::size_t slot, const Preset& blank,
                                  Shift shift)
{
    if (slot >= bank.presets.size() || bank.presets.size() != layout.slots())
    {
        return std::nullopt;
    }
    const auto end = rangeEnd(layout, slot, shift);
    const auto first = bank.presets.begin() + static_cast<std::ptrdiff_t>(slot);
    const auto last = bank.presets.begin() + static_cast<std::ptrdiff_t>(end) + 1;
    std::move(first + 1, last, first);
    *(last - 1) = blank;
    return Changed{.first = slot, .last = end};
}

std::size_t differences(const Patch& now, const Patch& reference, const LockSet* excluding)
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

bool differs(const Patch& now, const Patch& reference, const LockSet* excluding)
{
    return differences(now, reference, excluding) != 0;
}

namespace
{

constexpr std::string_view panelSection = "panel";
constexpr std::string_view panelName = "name";

const io::SessionEntry* entryOf(const io::SessionSection& section, std::string_view name)
{
    const auto it = std::ranges::find(section.entries, name, &io::SessionEntry::name);
    return it == section.entries.end() ? nullptr : std::addressof(*it);
}

} // namespace

std::string copyPanel(const PresetLayout& layout, std::string_view root, const Panel& panel, const Patch& patch)
{
    Preset preset;
    preset.patch = patch;
    const auto whole = io::presetDocument(layout, preset);
    io::SessionState doc;
    doc.version = whole.version;
    doc.add(std::string{panelSection}).addText(std::string{panelName}, panel.name);
    const auto* rows = whole.find(io::preset_names::rows);
    const auto* menus = whole.find(io::preset_names::menus);
    auto& outRows = doc.add(std::string{io::preset_names::rows});
    for (const auto r : panel.rows)
    {
        if (const auto* e = rows == nullptr || r >= layout.rows.size() ? nullptr : entryOf(*rows, layout.rows[r].id))
        {
            outRows.addText(e->name, e->text);
        }
    }
    auto& outMenus = doc.add(std::string{io::preset_names::menus});
    for (const auto c : panel.cells)
    {
        if (const auto* e =
                menus == nullptr || c >= layout.cells.size() ? nullptr : entryOf(*menus, layout.cells[c].name))
        {
            outMenus.addText(e->name, e->text);
        }
    }
    return io::writePresetDocument(doc, root);
}

std::optional<Patch> pastePanel(const PresetLayout& layout, std::string_view root, const Panel& panel,
                                const Patch& onto, std::span<const char> text)
{
    if (text.empty() || text.size() > io::maxPresetBytes)
    {
        return std::nullopt;
    }
    auto doc = io::readPresetDocument(text, root);
    if (!doc.has_value())
    {
        return std::nullopt;
    }
    const auto* named = doc->find(panelSection);
    const auto* name = named == nullptr ? nullptr : entryOf(*named, panelName);
    if (name == nullptr || name->text != panel.name)
    {
        return std::nullopt;
    }
    // Every row and cell of the panel present: a clipboard never pastes a
    // panel in part.
    const auto* rows = doc->find(io::preset_names::rows);
    const auto* menus = doc->find(io::preset_names::menus);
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
    // Decoded alone, as a preset, so its own format's migrations would run on
    // it; only the panel's rows and cells are taken.
    const auto read = io::presetFromDocument(layout, std::move(*doc), {});
    if (!read.preset.has_value())
    {
        return std::nullopt;
    }
    const auto& got = read.preset.value_or(Preset{}).patch;
    auto p = onto;
    for (const auto r : panel.rows)
    {
        if (r < p.rows.size() && r < got.rows.size())
        {
            p.rows[r] = got.rows[r];
        }
    }
    for (const auto c : panel.cells)
    {
        if (c < p.cells.size() && c < got.cells.size())
        {
            p.cells[c] = got.cells[c];
        }
    }
    return p;
}

Patch initPanel(const PresetLayout& layout, const Panel& panel, const Patch& onto)
{
    const auto defaults = io::presetDefaults(layout);
    auto p = onto;
    for (const auto r : panel.rows)
    {
        if (r < p.rows.size() && r < defaults.rows.size())
        {
            p.rows[r] = defaults.rows[r];
        }
    }
    for (const auto c : panel.cells)
    {
        if (c < p.cells.size() && c < defaults.cells.size())
        {
            p.cells[c] = defaults.cells[c];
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

void InstanceClipboard::put(std::string text)
{
    held = std::move(text);
}

std::string InstanceClipboard::get() const
{
    return held;
}

std::mutex& ProcessClipboard::access()
{
    static std::mutex m;
    return m;
}

std::string& ProcessClipboard::held()
{
    static std::string text;
    return text;
}

void ProcessClipboard::put(std::string text)
{
    const std::scoped_lock guard{access()};
    held() = std::move(text);
}

std::string ProcessClipboard::get() const
{
    const std::scoped_lock guard{access()};
    return held();
}

namespace
{

io::ParameterSpec spec(std::string id, io::ParameterKind kind, float lo, float hi, float def, int steps = 0)
{
    io::ParameterSpec s;
    s.id = std::move(id);
    s.name = s.id;
    s.kind = kind;
    s.minimum = lo;
    s.maximum = hi;
    s.defaultValue = def;
    s.steps = steps;
    return s;
}

PresetLayout makeToy()
{
    PresetLayout l;
    l.root = "toy_preset";
    l.format = 1;
    const auto add = [&](io::ParameterSpec s, std::vector<std::string> keys = {})
    {
        l.rows.push_back(std::move(s));
        l.rowKeys.push_back(std::move(keys));
    };
    for (const std::string osc : {"osc.a", "osc.b"})
    {
        add(spec(osc + ".level", io::ParameterKind::continuous, 0.0f, 10.0f, osc == "osc.a" ? 8.0f : 0.0f));
        add(spec(osc + ".octave", io::ParameterKind::stepped, -2.0f, 2.0f, 0.0f, 5));
        auto wave = spec(osc + ".wave", io::ParameterKind::choice, 0.0f, 7.0f, 1.0f, 8);
        wave.labels = {"Sine", "Saw", "Square"};
        add(std::move(wave), {"sine", "saw", "square"});
    }
    add(spec("fx.echo.on", io::ParameterKind::toggle, 0.0f, 1.0f, 0.0f));
    add(spec("fx.echo.time", io::ParameterKind::continuous, 0.0f, 1.0f, 0.25f));
    add(spec("mod.amount", io::ParameterKind::continuous, -10.0f, 10.0f, 0.0f));
    l.cells.push_back(io::PresetCell{.name = "mod.destination", .keys = {"none", "level_a", "level_b", "echo_time"}});
    return l;
}

} // namespace

const PresetLayout& toyLayout()
{
    static const auto l = makeToy();
    return l;
}

Panel toyPanel(std::string_view name)
{
    const auto& l = toyLayout();
    Panel p{.name = std::string{name}, .rows = {}, .cells = {}};
    for (std::size_t r = 0; r < l.rows.size(); ++r)
    {
        const std::string_view id = l.rows[r].id;
        // A panel's on/off switch is the panel's own, not its settings.
        if (id.starts_with(p.name + ".") && !id.ends_with(".on"))
        {
            p.rows.push_back(r);
        }
    }
    for (std::size_t c = 0; c < l.cells.size(); ++c)
    {
        if (l.cells[c].name.starts_with(p.name + "."))
        {
            p.cells.push_back(c);
        }
    }
    return p;
}

} // namespace anoesis::test::actions
