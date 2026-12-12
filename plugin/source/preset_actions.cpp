// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "preset_actions.hpp"

#include "locking.hpp"
#include "parameter_table.hpp"
#include "preset_layout.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brutalis::actions
{

namespace io = anoesis::interop;

namespace
{

/// Rows Randomize keeps: how the patch is played and heard in the host, not
/// the sound.
constexpr std::array<std::string_view, 4> setupRows{"main.volume", "voice.polyphony", "voice.bend_range", "tempo.sync"};

/// A row drawn only over [low, high] of its host values.
struct Guard
{
    std::string_view id;
    float low = 0.0f;
    float high = 1.0f;
};

/// The ranges, in host values (docs/interop/preset-actions.md, table 1):
/// each oscillator's Volume from 3 to 6, the first oscillator of each part
/// with a voice, the parts' Mix from 4 to the init patch's (10 / 1.5);
/// attacks at most 3, releases at most 6; cutoffs at least 3, resonance at
/// most 6, drive at most 3; neither filter without an input; distortion at
/// most 4; the EQ's boosts at most 6 dB; the effects' feedback at most 50 %.
constexpr std::array guards{
    Guard{.id = "osc.a1.volume", .low = 0.3f, .high = 0.6f},
    Guard{.id = "osc.a2.volume", .low = 0.3f, .high = 0.6f},
    Guard{.id = "osc.b1.volume", .low = 0.3f, .high = 0.6f},
    Guard{.id = "osc.b2.volume", .low = 0.3f, .high = 0.6f},
    Guard{.id = "osc.a1.voices", .low = 0.1f, .high = 1.0f},
    Guard{.id = "osc.b1.voices", .low = 0.1f, .high = 1.0f},
    Guard{.id = "mix.a", .low = 0.4f, .high = 1.0f / 1.5f},
    Guard{.id = "mix.b", .low = 0.4f, .high = 1.0f / 1.5f},
    Guard{.id = "amp_env.a.attack", .low = 0.0f, .high = 0.3f},
    Guard{.id = "amp_env.b.attack", .low = 0.0f, .high = 0.3f},
    Guard{.id = "amp_env.a.release", .low = 0.0f, .high = 0.6f},
    Guard{.id = "amp_env.b.release", .low = 0.0f, .high = 0.6f},
    Guard{.id = "filter.a.cutoff", .low = 0.3f, .high = 1.0f},
    Guard{.id = "filter.b.cutoff", .low = 0.3f, .high = 1.0f},
    Guard{.id = "filter_control.cutoff", .low = 0.3f, .high = 1.0f},
    Guard{.id = "filter.a.resonance", .low = 0.0f, .high = 0.6f},
    Guard{.id = "filter.b.resonance", .low = 0.0f, .high = 0.6f},
    Guard{.id = "filter_control.resonance", .low = 0.0f, .high = 0.6f},
    Guard{.id = "filter.a.drive", .low = 0.0f, .high = 0.3f},
    Guard{.id = "filter.b.drive", .low = 0.0f, .high = 0.3f},
    Guard{.id = "filter.a.input", .low = 0.0f, .high = 0.5f},
    Guard{.id = "filter.b.input", .low = 0.0f, .high = 0.5f},
    Guard{.id = "fx.distortion.amount", .low = 0.0f, .high = 0.4f},
    Guard{.id = "fx.eq.bass", .low = 0.0f, .high = 0.4f},
    Guard{.id = "fx.eq.treble", .low = 0.0f, .high = 0.4f},
    Guard{.id = "fx.phaser.feedback", .low = 0.0f, .high = 0.5f},
    Guard{.id = "fx.chorus.feedback", .low = 0.0f, .high = 0.5f},
    Guard{.id = "fx.delay.feedback", .low = 0.0f, .high = 0.5f},
};

/// Every legal host value of a discrete row: a menu's real entries (its
/// labels, or its steps when it has none: the phaser's note values), not the
/// spare capacity a Phase 2 menu keeps; a stepped row's steps; a toggle's
/// two. None for a continuous row.
std::vector<float> legalValues(const Row& row)
{
    std::size_t entries = 0;
    switch (row.kind)
    {
    case io::ParameterKind::choice:
        entries = row.labels.empty() ? static_cast<std::size_t>(row.steps) : row.labels.size();
        break;
    case io::ParameterKind::stepped:
        entries = static_cast<std::size_t>(row.steps);
        break;
    case io::ParameterKind::toggle:
        entries = 2;
        break;
    case io::ParameterKind::continuous:
        break;
    }
    std::vector<float> v;
    v.reserve(entries);
    for (std::size_t k = 0; k < entries; ++k)
    {
        v.push_back(normalisedOf(row, row.minimum + static_cast<float>(k)));
    }
    return v;
}

std::vector<io::RowDraw> makeRowDraws()
{
    const auto& rows = parameterTable().rows;
    std::vector<io::RowDraw> d;
    d.reserve(rows.size());
    for (const auto& row : rows)
    {
        io::RowDraw rd{
            .drawn = std::ranges::find(setupRows, row.id) == setupRows.end(),
            .low = 0.0f,
            .high = 1.0f,
            .values = legalValues(row),
        };
        for (const auto& g : guards)
        {
            if (g.id == row.id)
            {
                rd.low = g.low;
                rd.high = g.high;
                std::erase_if(rd.values, [&](float v) { return v < g.low || v > g.high; });
            }
        }
        d.push_back(std::move(rd));
    }
    return d;
}

constexpr std::array<std::string_view, panels.size()> panelNames{
    "arp", "fx.distortion", "fx.phaser", "fx.chorus", "fx.eq", "fx.reverb", "fx.delay", "fx.comp",
};

std::vector<io::PanelLayout> makePanels()
{
    const auto& rows = parameterTable().rows;
    std::vector<io::PanelLayout> made;
    made.reserve(panelNames.size());
    for (const auto name : panelNames)
    {
        io::PanelLayout p{.name = std::string{name}, .rows = {}, .cells = {}};
        const auto prefix = p.name + ".";
        for (std::size_t r = 0; r < rows.size(); ++r)
        {
            const std::string_view id = rows[r].id;
            // The panel's on/off checkbox is whether it runs, not its
            // settings (AR20, the effects' hand-offs).
            if (id.starts_with(prefix) && id != prefix + "on")
            {
                p.rows.push_back(r);
            }
        }
        made.push_back(std::move(p));
    }
    return made;
}

} // namespace

const std::vector<io::RowDraw>& rowDraws()
{
    static const auto d = makeRowDraws();
    return d;
}

const std::vector<io::CellDraw>& cellDraws()
{
    static const auto d = []
    {
        const auto& cells = presets::layout().cells;
        std::vector<io::CellDraw> v;
        v.reserve(cells.size());
        for (std::size_t c = 0; c < cells.size(); ++c)
        {
            // The link's switch is the user's choice, never drawn.
            v.push_back(io::CellDraw{.drawn = c != linkCell, .entries = cells[c].keys.size()});
        }
        return v;
    }();
    return d;
}

const std::vector<io::RowMirror>& ampMirrors()
{
    static const auto m = []
    {
        std::vector<io::RowMirror> v;
        for (const std::string_view k : {"attack", "decay", "sustain", "release"})
        {
            const auto a = rowIndex(std::string{"amp_env.a."} + std::string{k});
            const auto b = rowIndex(std::string{"amp_env.b."} + std::string{k});
            if (a.has_value() && b.has_value())
            {
                v.push_back(io::RowMirror{.from = *a, .to = *b});
            }
        }
        return v;
    }();
    return m;
}

io::Patch randomize(const io::Patch& from, io::RandomDraws& draws)
{
    const bool linked = linkCell < from.cells.size() && from.cells[linkCell] >= 0.5f;
    auto p = io::randomizePatch(from, rowDraws(), cellDraws(),
                                linked ? std::span{ampMirrors()} : std::span<const io::RowMirror>{}, draws);
    // The oscillators sounding (a voice or more) total at most one
    // oscillator at full Volume, the init patch's: each scaled alike.
    // Volume's host value is its knob over 10.
    const auto& rows = parameterTable().rows;
    float total = 0.0f;
    std::array<std::size_t, detail::slotIds.size()> sounding{};
    std::size_t count = 0;
    for (const auto osc : detail::slotIds)
    {
        const auto voices = rowIndex(std::string{osc} + ".voices");
        const auto volume = rowIndex(std::string{osc} + ".volume");
        if (voices.has_value() && volume.has_value() && rowValueOf(rows[*voices], p.rows[*voices]) >= 1.0f)
        {
            total += p.rows[*volume];
            sounding.at(count++) = *volume;
        }
    }
    if (total > 1.0f)
    {
        for (std::size_t i = 0; i < count; ++i)
        {
            p.rows[sounding.at(i)] /= total;
        }
    }
    return p;
}

std::uint64_t randomSeed(std::uint64_t engineSeed) noexcept
{
    // The engine's seed with a constant mixed in, so the two streams
    // differ.
    return engineSeed ^ 0x6A09E667F3BCC909U;
}

std::string_view panelName(Panel p)
{
    return panelNames.at(static_cast<std::size_t>(p));
}

const io::PanelLayout& panelLayout(Panel p)
{
    static const auto made = makePanels();
    return made.at(static_cast<std::size_t>(p));
}

std::vector<std::pair<std::size_t, std::size_t>> twinPairs(std::string_view from, std::string_view to)
{
    std::vector<std::pair<std::size_t, std::size_t>> pairs;
    const bool joined =
        std::ranges::any_of(twins, [&](const auto& t)
                            { return std::ranges::find(t, from) != t.end() && std::ranges::find(t, to) != t.end(); });
    if (from.empty() || to.empty() || from == to || !joined)
    {
        return pairs;
    }
    const auto& rows = parameterTable().rows;
    const auto prefix = std::string{from} + ".";
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        const std::string_view id = rows[r].id;
        if (!id.starts_with(prefix))
        {
            continue;
        }
        if (const auto other = rowIndex(std::string{to} + "." + std::string{id.substr(prefix.size())}))
        {
            pairs.emplace_back(r, *other);
        }
    }
    return pairs;
}

std::optional<io::Patch> copyTo(const io::Patch& patch, std::string_view from, std::string_view to)
{
    const auto pairs = twinPairs(from, to);
    if (pairs.empty())
    {
        return std::nullopt;
    }
    return io::copyRows(patch, pairs);
}

} // namespace brutalis::actions
