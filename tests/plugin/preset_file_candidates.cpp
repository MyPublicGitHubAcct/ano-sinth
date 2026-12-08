// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "preset_file_candidates.hpp"

#include "amp_link.hpp"
#include "locking.hpp"
#include "menu_keys.hpp"
#include "parameter_laws.hpp"
#include "parameter_table.hpp"
#include "session_layout.hpp"

#include <array>
#include <cstddef>
#include <string_view>
#include <utility>

namespace anoesis::test::plugin_preset
{

namespace
{

namespace io = anoesis::interop;

template <std::size_t N>
std::vector<std::string> keysOf(const std::array<std::string_view, N>& keys)
{
    return {keys.begin(), keys.end()};
}

// Provisional keys for the menu rows without any (M1.9 keyed only the
// arpeggiator's and the distortion's menus), one per label in the table's
// order.
constexpr std::array<std::string_view, 8> oscWaveKeys{
    "sine", "saw", "triangle", "pulse", "hpulse", "qpulse", "trisaw", "noise",
};
constexpr std::array<std::string_view, 11> lfoWaveKeys{
    "sine", "saw", "ramp", "triangle", "pulse", "hpulse", "qpulse", "trisaw", "lorenz", "sample_hold", "smooth",
};
constexpr std::array<std::string_view, 3> filterInputKeys{"own", "both", "none"};
constexpr std::array<std::string_view, 4> filterTypeKeys{"bypass", "lowpass", "bandpass", "highpass"};
constexpr std::array<std::string_view, 2> filterSlopeKeys{"db12", "db24"};
constexpr std::array<std::string_view, 2> portamentoModeKeys{"slide", "normal"};
constexpr std::array<std::string_view, 2> chorusModeKeys{"single", "dual"};
constexpr std::array<std::string_view, 2> eqModeKeys{"one_pole", "two_pole"};

/// A menu row's keys, by its labels; empty for the phaser's LFO rate.
std::vector<std::string> rowKeys(const brutalis::Row& row, bool& provisional)
{
    namespace b = brutalis;
    provisional = true;
    const auto* labels = row.labels.data();
    if (labels == b::oscWaveLabels.data())
    {
        return keysOf(oscWaveKeys);
    }
    if (labels == b::lfoWaveLabels.data())
    {
        return keysOf(lfoWaveKeys);
    }
    if (labels == b::filterAInputLabels.data() || labels == b::filterBInputLabels.data())
    {
        return keysOf(filterInputKeys);
    }
    if (labels == b::filterTypeLabels.data())
    {
        return keysOf(filterTypeKeys);
    }
    if (labels == b::filterSlopeLabels.data())
    {
        return keysOf(filterSlopeKeys);
    }
    if (labels == b::portamentoModeLabels.data())
    {
        return keysOf(portamentoModeKeys);
    }
    if (labels == b::chorusModeLabels.data())
    {
        return keysOf(chorusModeKeys);
    }
    if (labels == b::eqModeLabels.data())
    {
        return keysOf(eqModeKeys);
    }
    provisional = false;
    std::vector<std::string> keys;
    if (labels == b::arpModeLabels.data())
    {
        for (std::size_t m = 0; m < anoesis::dsp::sequencing::modeCount; ++m)
        {
            keys.emplace_back(b::menus::arpModeKey(static_cast<anoesis::dsp::sequencing::ArpMode>(m)));
        }
    }
    else if (labels == b::arpVelocityLabels.data())
    {
        for (const auto& r : b::menus::velocityModeKeys)
        {
            keys.emplace_back(r.key);
        }
    }
    else if (labels == b::distortionTypeLabels.data())
    {
        for (std::size_t t = 0; t < anoesis::dsp::effects::distortionTypeCount; ++t)
        {
            keys.emplace_back(b::menus::distortionTypeKey(static_cast<anoesis::dsp::effects::DistortionType>(t)));
        }
    }
    return keys;
}

struct Built
{
    pr::Layout layout;
    std::vector<std::string> provisional;
};

Built build()
{
    namespace b = brutalis;
    Built out;
    auto& l = out.layout;
    l.root = std::string{root};
    l.format = format;
    l.rows = b::parameterSpecs();
    const auto& rows = b::parameterTable().rows;
    for (const auto& row : rows)
    {
        bool provisional = false;
        auto keys = row.kind == io::ParameterKind::choice ? rowKeys(row, provisional) : std::vector<std::string>{};
        if (provisional && !keys.empty())
        {
            out.provisional.emplace_back(row.id);
        }
        l.rowKeys.push_back(std::move(keys));
    }
    for (std::size_t c = 0; c < b::patchCells; ++c)
    {
        pr::CellSpec cell{.name = b::cellName(c), .keys = {}};
        if (c < b::destinationMenus)
        {
            for (const auto& r : b::menus::destinationKeys)
            {
                cell.keys.emplace_back(r.key);
            }
        }
        else if (c < b::linkCell)
        {
            for (const auto& r : b::menus::sourceKeys)
            {
                cell.keys.emplace_back(r.key);
            }
        }
        else
        {
            cell.keys = {std::string{b::session::linkOff}, std::string{b::session::linkOn}};
        }
        l.cells.push_back(std::move(cell));
    }
    return out;
}

const Built& built()
{
    static const Built b = build();
    return b;
}

} // namespace

const pr::Layout& layout()
{
    return built().layout;
}

std::vector<std::string> provisionalKeyRows()
{
    return built().provisional;
}

pr::Preset capture(const brutalis::PluginProcessor& p, pr::Metadata meta)
{
    return pr::Preset{.meta = std::move(meta), .patch = p.patch()};
}

std::string save(const brutalis::PluginProcessor& p, pr::Metadata meta, const Settings& s)
{
    return pr::encode(layout(), capture(p, std::move(meta)), s.codec);
}

io::Patch applyLinkRule(io::Patch patch, LinkRule rule)
{
    if (rule == LinkRule::partAWins && patch.cells[brutalis::linkCell] >= 0.5f)
    {
        for (const auto& [a, b] : brutalis::ampEnvelopePairs())
        {
            patch.rows[b] = patch.rows[a];
        }
    }
    return patch;
}

pr::Loaded load(brutalis::PluginProcessor& p, std::span<const char> bytes, const Settings& s)
{
    auto loaded = pr::decode(layout(), bytes, s.codec);
    if (loaded.preset.has_value())
    {
        p.load(applyLinkRule(loaded.preset.value_or(pr::Preset{}).patch, s.link));
    }
    return loaded;
}

} // namespace anoesis::test::plugin_preset
