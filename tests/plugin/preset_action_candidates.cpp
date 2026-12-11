// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "preset_action_candidates.hpp"

#include "locking.hpp"
#include "parameter_table.hpp"
#include "preset_layout.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace anoesis::test::plugin_actions
{

namespace io = anoesis::interop;

namespace
{

/// Rows Randomize's sound scopes keep: how the patch is played and heard
/// in the host, not the sound.
constexpr std::array<std::string_view, 4> setupRows{"main.volume", "voice.polyphony", "voice.bend_range", "tempo.sync"};

/// A guard: the row drawn only over [low, high] of its host values.
struct Guard
{
    std::string_view id;
    float low = 0.0f;
    float high = 1.0f;
};

/// The guarded scopes' ranges (host values, linear in each knob's units):
/// every oscillator at least at 3, the first oscillator of each part with a
/// voice, the parts' Mix at least 4; attacks at most 3, releases at most 6;
/// cutoffs at least 3, resonance at most 8, drive at most 6; neither filter
/// without an input; distortion at most 6; the effects' feedback at most
/// 70 %.
constexpr std::array guards{
    Guard{.id = "osc.a1.volume", .low = 0.3f, .high = 1.0f},
    Guard{.id = "osc.a2.volume", .low = 0.3f, .high = 1.0f},
    Guard{.id = "osc.b1.volume", .low = 0.3f, .high = 1.0f},
    Guard{.id = "osc.b2.volume", .low = 0.3f, .high = 1.0f},
    Guard{.id = "osc.a1.voices", .low = 0.1f, .high = 1.0f},
    Guard{.id = "osc.b1.voices", .low = 0.1f, .high = 1.0f},
    Guard{.id = "mix.a", .low = 0.4f, .high = 1.0f},
    Guard{.id = "mix.b", .low = 0.4f, .high = 1.0f},
    Guard{.id = "amp_env.a.attack", .low = 0.0f, .high = 0.3f},
    Guard{.id = "amp_env.b.attack", .low = 0.0f, .high = 0.3f},
    Guard{.id = "amp_env.a.release", .low = 0.0f, .high = 0.6f},
    Guard{.id = "amp_env.b.release", .low = 0.0f, .high = 0.6f},
    Guard{.id = "filter.a.cutoff", .low = 0.3f, .high = 1.0f},
    Guard{.id = "filter.b.cutoff", .low = 0.3f, .high = 1.0f},
    Guard{.id = "filter_control.cutoff", .low = 0.3f, .high = 1.0f},
    Guard{.id = "filter.a.resonance", .low = 0.0f, .high = 0.8f},
    Guard{.id = "filter.b.resonance", .low = 0.0f, .high = 0.8f},
    Guard{.id = "filter_control.resonance", .low = 0.0f, .high = 0.8f},
    Guard{.id = "filter.a.drive", .low = 0.0f, .high = 0.6f},
    Guard{.id = "filter.b.drive", .low = 0.0f, .high = 0.6f},
    Guard{.id = "filter.a.input", .low = 0.0f, .high = 0.5f},
    Guard{.id = "filter.b.input", .low = 0.0f, .high = 0.5f},
    Guard{.id = "fx.distortion.amount", .low = 0.0f, .high = 0.6f},
    Guard{.id = "fx.phaser.feedback", .low = 0.0f, .high = 0.7f},
    Guard{.id = "fx.chorus.feedback", .low = 0.0f, .high = 0.7f},
    Guard{.id = "fx.delay.feedback", .low = 0.0f, .high = 0.7f},
};

/// The levelled scope's caps, over the guards: each oscillator from 3 to 6,
/// each part's Mix at most the init patch's (10 / 1.5), resonance at most 6,
/// drive at most 3, distortion at most 4, the EQ's boosts at most 6 dB, the
/// effects' feedback at most 50 %.
constexpr std::array levels{
    Guard{.id = "osc.a1.volume", .low = 0.3f, .high = 0.6f},
    Guard{.id = "osc.a2.volume", .low = 0.3f, .high = 0.6f},
    Guard{.id = "osc.b1.volume", .low = 0.3f, .high = 0.6f},
    Guard{.id = "osc.b2.volume", .low = 0.3f, .high = 0.6f},
    Guard{.id = "mix.a", .low = 0.4f, .high = 1.0f / 1.5f},
    Guard{.id = "mix.b", .low = 0.4f, .high = 1.0f / 1.5f},
    Guard{.id = "filter.a.resonance", .low = 0.0f, .high = 0.6f},
    Guard{.id = "filter.b.resonance", .low = 0.0f, .high = 0.6f},
    Guard{.id = "filter_control.resonance", .low = 0.0f, .high = 0.6f},
    Guard{.id = "filter.a.drive", .low = 0.0f, .high = 0.3f},
    Guard{.id = "filter.b.drive", .low = 0.0f, .high = 0.3f},
    Guard{.id = "fx.distortion.amount", .low = 0.0f, .high = 0.4f},
    Guard{.id = "fx.eq.bass", .low = 0.0f, .high = 0.4f},
    Guard{.id = "fx.eq.treble", .low = 0.0f, .high = 0.4f},
    Guard{.id = "fx.phaser.feedback", .low = 0.0f, .high = 0.5f},
    Guard{.id = "fx.chorus.feedback", .low = 0.0f, .high = 0.5f},
    Guard{.id = "fx.delay.feedback", .low = 0.0f, .high = 0.5f},
};

/// Every legal host value of a discrete row: a menu's real entries (not
/// the capacity kept for Phase 2), a stepped row's steps, a toggle's two.
std::vector<float> legalValues(const brutalis::Row& row)
{
    std::vector<float> v;
    std::size_t entries = 0;
    switch (row.kind)
    {
    case io::ParameterKind::choice:
        // A menu of note values (the phaser's LFO rate) has no labels: its
        // steps are its entries.
        entries = row.labels.empty() ? static_cast<std::size_t>(row.steps) : row.labels.size();
        break;
    case io::ParameterKind::stepped:
        entries = static_cast<std::size_t>(row.steps);
        break;
    case io::ParameterKind::toggle:
        entries = 2;
        break;
    case io::ParameterKind::continuous:
        return v;
    }
    for (std::size_t k = 0; k < entries; ++k)
    {
        v.push_back(brutalis::normalisedOf(row, row.minimum + static_cast<float>(k)));
    }
    return v;
}

std::vector<ac::RowDraw> makeDraws(Scope s)
{
    const auto& rows = brutalis::parameterTable().rows;
    std::vector<ac::RowDraw> d;
    d.reserve(rows.size());
    for (const auto& row : rows)
    {
        ac::RowDraw rd{.drawn = true, .low = 0.0f, .high = 1.0f, .values = legalValues(row)};
        if (s != Scope::everything && std::ranges::find(setupRows, row.id) != setupRows.end())
        {
            rd.drawn = false;
        }
        const auto apply = [&](std::span<const Guard> list)
        {
            if (const auto g = std::ranges::find(list, row.id, &Guard::id); g != list.end())
            {
                rd.low = g->low;
                rd.high = g->high;
                std::erase_if(rd.values, [&](float v) { return v < g->low || v > g->high; });
            }
        };
        if (s == Scope::guarded || s == Scope::levelled || s == Scope::balanced)
        {
            apply(guards);
        }
        if (s == Scope::levelled || s == Scope::balanced)
        {
            apply(levels);
        }
        d.push_back(std::move(rd));
    }
    return d;
}

std::vector<ac::Panel> makePanels()
{
    const auto& rows = brutalis::parameterTable().rows;
    std::vector<ac::Panel> panels;
    const std::array<std::string_view, 8> names{
        "arp", "fx.distortion", "fx.phaser", "fx.chorus", "fx.eq", "fx.reverb", "fx.delay", "fx.comp",
    };
    for (const auto name : names)
    {
        ac::Panel p{.name = std::string{name}, .rows = {}, .cells = {}};
        const auto prefix = p.name + ".";
        for (std::size_t r = 0; r < rows.size(); ++r)
        {
            const std::string_view id = rows[r].id;
            // The panel's on/off checkbox is not its settings (AR20, the
            // effects' hand-offs).
            if (id.starts_with(prefix) && id != prefix + "on")
            {
                p.rows.push_back(r);
            }
        }
        panels.push_back(std::move(p));
    }
    return panels;
}

io::Patch partAWins(const io::Patch& p)
{
    return brutalis::presets::partAWins(p);
}

} // namespace

std::string_view scopeName(Scope s) noexcept
{
    switch (s)
    {
    case Scope::everything:
        return "everything";
    case Scope::sound:
        return "the sound";
    case Scope::guarded:
        return "the sound, guarded";
    case Scope::levelled:
        return "the sound, guarded and levelled";
    case Scope::balanced:
        return "the sound, guarded, levelled and balanced";
    }
    return {};
}

const std::vector<ac::RowDraw>& rowDraws(Scope s)
{
    static const std::array all{
        makeDraws(Scope::everything), makeDraws(Scope::sound),    makeDraws(Scope::guarded),
        makeDraws(Scope::levelled),   makeDraws(Scope::balanced),
    };
    return all.at(static_cast<std::size_t>(s));
}

const std::vector<ac::CellDraw>& cellDraws()
{
    static const auto d = []
    {
        const auto& cells = brutalis::presets::layout().cells;
        std::vector<ac::CellDraw> v;
        v.reserve(cells.size());
        for (std::size_t c = 0; c < cells.size(); ++c)
        {
            // The link's switch is the user's choice, never drawn.
            v.push_back(ac::CellDraw{.drawn = c != brutalis::linkCell, .entries = cells[c].keys.size()});
        }
        return v;
    }();
    return d;
}

const std::vector<ac::Mirror>& ampMirrors()
{
    static const auto m = []
    {
        std::vector<ac::Mirror> v;
        for (const std::string_view k : {"attack", "decay", "sustain", "release"})
        {
            const auto a = brutalis::rowIndex(std::string{"amp_env.a."} + std::string{k});
            const auto b = brutalis::rowIndex(std::string{"amp_env.b."} + std::string{k});
            if (a.has_value() && b.has_value())
            {
                v.push_back(ac::Mirror{.from = *a, .to = *b});
            }
        }
        return v;
    }();
    return m;
}

Patch randomize(const Patch& from, Scope s, ac::Draws& draws)
{
    const bool linked = brutalis::linkCell < from.cells.size() && from.cells[brutalis::linkCell] >= 0.5f;
    auto p = ac::randomize(from, rowDraws(s), cellDraws(),
                           linked ? std::span{ampMirrors()} : std::span<const ac::Mirror>{}, draws);
    if (s == Scope::balanced)
    {
        // The oscillators sounding (a voice or more) total at most one
        // oscillator at full Volume, the init patch's: each scaled alike.
        // Volume's host value is its knob over 10.
        const auto& rows = brutalis::parameterTable().rows;
        float total = 0.0f;
        std::vector<std::size_t> sounding;
        for (const auto osc : brutalis::detail::slotIds)
        {
            const auto voices = brutalis::rowIndex(std::string{osc} + ".voices");
            const auto volume = brutalis::rowIndex(std::string{osc} + ".volume");
            if (voices.has_value() && volume.has_value() &&
                brutalis::rowValueOf(rows[*voices], p.rows[*voices]) >= 1.0f)
            {
                total += p.rows[*volume];
                sounding.push_back(*volume);
            }
        }
        if (total > 1.0f)
        {
            for (const auto v : sounding)
            {
                p.rows[v] /= total;
            }
        }
    }
    return p;
}

const std::vector<ac::Panel>& panelMenus()
{
    static const auto p = makePanels();
    return p;
}

const ac::Panel& panelMenu(std::string_view name)
{
    const auto& p = panelMenus();
    const auto it = std::ranges::find(p, name, &ac::Panel::name);
    if (it == p.end())
    {
        throw std::out_of_range{"no such panel"};
    }
    return *it;
}

std::string copyPanel(const Patch& patch, const ac::Panel& panel)
{
    return ac::copyPanel(brutalis::presets::layout(), panelRoot, panel, patch);
}

std::optional<Patch> pastePanel(const Patch& onto, const ac::Panel& panel, std::string_view text)
{
    return ac::pastePanel(brutalis::presets::layout(), panelRoot, panel, onto, std::span{text.data(), text.size()});
}

Patch initPanel(const Patch& onto, const ac::Panel& panel)
{
    const auto init = brutalis::initPatch();
    auto p = onto;
    for (const auto r : panel.rows)
    {
        p.rows.at(r) = init.rows.at(r);
    }
    for (const auto c : panel.cells)
    {
        p.cells.at(c) = init.cells.at(c);
    }
    return p;
}

std::vector<std::pair<std::size_t, std::size_t>> twinPairs(std::string_view from, std::string_view to)
{
    std::vector<std::pair<std::size_t, std::size_t>> pairs;
    const bool joined =
        std::ranges::any_of(twins, [&](const Twin& t)
                            { return std::ranges::find(t, from) != t.end() && std::ranges::find(t, to) != t.end(); });
    if (from.empty() || to.empty() || from == to || !joined)
    {
        return pairs;
    }
    const auto& rows = brutalis::parameterTable().rows;
    const auto prefix = std::string{from} + ".";
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        const std::string_view id = rows[r].id;
        if (!id.starts_with(prefix))
        {
            continue;
        }
        if (const auto other = brutalis::rowIndex(std::string{to} + "." + std::string{id.substr(prefix.size())}))
        {
            pairs.emplace_back(r, *other);
        }
    }
    return pairs;
}

Patch copyTo(const Patch& patch, std::string_view from, std::string_view to)
{
    const auto pairs = twinPairs(from, to);
    return ac::copyRows(patch, pairs);
}

Front::Front(brutalis::PluginProcessor& p, Reference r) : processor{&p}, kind{r}, references{p.bank().presets} {}

bool Front::select(std::size_t slot)
{
    return processor->selectProgram(slot);
}

io::FilesLoad Front::loadPresetFiles(std::span<const juce::File> files)
{
    const auto first = processor->currentProgram();
    const auto before = processor->bank();
    auto done = processor->loadPresetFiles(files);
    if (kind == Reference::lastLoaded)
    {
        // The slots a file took are the files' presets now.
        const auto after = processor->bank();
        for (std::size_t s = first; s < after.presets.size() && s < first + files.size(); ++s)
        {
            if (!io::samePreset(before.presets[s], after.presets[s]))
            {
                references[s] = after.presets[s];
            }
        }
    }
    return done;
}

void Front::clear()
{
    processor->load(brutalis::initPatch());
}

void Front::randomize(Scope s, std::uint64_t seed)
{
    ac::Draws draws{seed};
    processor->load(plugin_actions::randomize(processor->patch(), s, draws));
}

void Front::reset()
{
    processor->load(partAWins(references.at(processor->currentProgram()).patch));
}

std::size_t Front::differences(Edited rule) const
{
    const auto reference = partAWins(references.at(processor->currentProgram()).patch);
    if (rule == Edited::everyRow)
    {
        return ac::differences(processor->patch(), reference);
    }
    const auto locks = processor->locks();
    return ac::differences(processor->patch(), reference, &locks);
}

bool Front::edited(Edited rule) const
{
    return differences(rule) != 0;
}

} // namespace anoesis::test::plugin_actions
