// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The menus stored by key (M1.9 task 2; docs/interop/parameter-table.md):
// the keys agree with M1.5's model and libs/dsp's registries, the labels with
// the table's, and every key is in the tracked list
// tests/golden/parameters/menu_keys.txt, which is edited by hand, never
// regenerated.

#include "menu_keys.hpp"
#include "parameter_laws.hpp"
#include "parameter_table.hpp"

#include "../dsp/modulation/modulation_model.hpp"

#include <anoesis/test/golden.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <fstream>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

namespace
{

namespace menus = brutalis::menus;
namespace model = anoesis::test::modulation;
namespace seq = anoesis::dsp::sequencing;
namespace fx = anoesis::dsp::effects;

using Entry = std::pair<std::string, std::string>; // menu, key

/// The tracked list's entries. Blank lines and lines starting with '#' are
/// skipped.
std::set<Entry> readList(std::set<Entry>& duplicates)
{
    std::ifstream file{anoesis::test::defaultGoldenDirectory() / "parameters" / "menu_keys.txt"};
    REQUIRE(file.good());
    std::set<Entry> entries;
    std::string line;
    while (std::getline(file, line))
    {
        if (line.empty() || line.front() == '#')
        {
            continue;
        }
        std::istringstream fields{line};
        Entry e;
        fields >> e.first >> e.second;
        if (!entries.insert(e).second)
        {
            duplicates.insert(e);
        }
    }
    return entries;
}

/// Every key the plugin's menus hold.
std::set<Entry> plugin()
{
    std::set<Entry> keys;
    const auto add = [&](std::string_view menu, std::string_view key)
    {
        CHECK(keys.emplace(std::string{menu}, std::string{key}).second);
    };
    for (const auto& r : menus::destinationKeys)
    {
        add("destination", r.key);
    }
    for (const auto& r : menus::sourceKeys)
    {
        add("source", r.key);
    }
    for (const auto& r : menus::velocityModeKeys)
    {
        add("arp_velocity", r.key);
    }
    for (std::size_t i = 0; i < seq::modeCount; ++i)
    {
        add("arp_mode", menus::arpModeKey(static_cast<seq::ArpMode>(i)));
    }
    for (std::size_t i = 0; i < fx::distortionTypeCount; ++i)
    {
        add("distortion_type", menus::distortionTypeKey(static_cast<fx::DistortionType>(i)));
    }
    const auto addAll = [&](std::string_view menu, std::span<const std::string_view> list)
    {
        for (const auto k : list)
        {
            add(menu, k);
        }
    };
    addAll("osc_wave", menus::oscWaveKeys);
    addAll("lfo_wave", menus::lfoWaveKeys);
    addAll("filter_input", menus::filterInputKeys);
    addAll("filter_type", menus::filterTypeKeys);
    addAll("filter_slope", menus::filterSlopeKeys);
    addAll("portamento_mode", menus::portamentoModeKeys);
    addAll("chorus_mode", menus::chorusModeKeys);
    addAll("eq_mode", menus::eqModeKeys);
    return keys;
}

} // namespace

TEST_CASE("the destinations' and sources' keys, labels and groups are M1.5's", "[plugin][menu-keys]")
{
    for (std::size_t i = 0; i < menus::destinationKeys.size(); ++i)
    {
        INFO("destination " << i);
        CHECK(menus::destinationKeys[i].key == model::destinationRows[i].key);
        CHECK(menus::destinationKeys[i].label == model::destinationRows[i].name);
        CHECK(static_cast<int>(menus::destinationKeys[i].group) == static_cast<int>(model::destinationRows[i].group));
    }
    for (std::size_t i = 0; i < menus::sourceKeys.size(); ++i)
    {
        INFO("source " << i);
        CHECK(menus::sourceKeys[i].key == model::sourceRows[i].key);
        CHECK(menus::sourceKeys[i].label == model::sourceRows[i].name);
    }
}

TEST_CASE("the velocity modes' labels are the table's", "[plugin][menu-keys]")
{
    for (std::size_t i = 0; i < menus::velocityModeKeys.size(); ++i)
    {
        CHECK(menus::velocityModeKeys[i].label == brutalis::arpVelocityLabels.at(i));
    }
}

TEST_CASE("the registries' keys are valid and unique, one per menu entry", "[plugin][menu-keys]")
{
    STATIC_REQUIRE(brutalis::arpModeLabels.size() == seq::modeCount);
    STATIC_REQUIRE(brutalis::distortionTypeLabels.size() == fx::distortionTypeCount);
    for (std::size_t i = 0; i < seq::modeCount; ++i)
    {
        const auto key = menus::arpModeKey(static_cast<seq::ArpMode>(i));
        INFO("arp mode " << i << " " << key);
        CHECK(menus::keyCharactersValid(key));
        for (std::size_t j = 0; j < i; ++j)
        {
            CHECK(key != menus::arpModeKey(static_cast<seq::ArpMode>(j)));
        }
    }
    for (std::size_t i = 0; i < fx::distortionTypeCount; ++i)
    {
        const auto key = menus::distortionTypeKey(static_cast<fx::DistortionType>(i));
        INFO("distortion type " << i << " " << key);
        CHECK(menus::keyCharactersValid(key));
        for (std::size_t j = 0; j < i; ++j)
        {
            CHECK(key != menus::distortionTypeKey(static_cast<fx::DistortionType>(j)));
        }
    }
}

TEST_CASE("a stored key finds its entry; an unknown key finds nothing", "[plugin][menu-keys]")
{
    for (const auto& r : menus::destinationKeys)
    {
        CHECK(menus::byKey(menus::destinationKeys, r.key) == r.id);
    }
    for (const auto& r : menus::sourceKeys)
    {
        CHECK(menus::byKey(menus::sourceKeys, r.key) == r.id);
    }
    CHECK_FALSE(menus::byKey(menus::destinationKeys, "osc.volume.c").has_value());
    // Labels are not keys: a preset never stores one.
    CHECK_FALSE(menus::byKey(menus::sourceKeys, "Mod Wheel").has_value());
}

TEST_CASE("the key check rejects what a key must not be", "[plugin][menu-keys]")
{
    CHECK(menus::keyCharactersValid("fx.chorus.mode"));
    CHECK_FALSE(menus::keyCharactersValid(""));
    CHECK_FALSE(menus::keyCharactersValid("Osc.volume"));
    CHECK_FALSE(menus::keyCharactersValid("osc..volume"));
    CHECK_FALSE(menus::keyCharactersValid("osc.volume."));
    CHECK_FALSE(menus::keyCharactersValid("1osc"));
    CHECK_FALSE(menus::keyCharactersValid("osc volume"));
}

TEST_CASE("every menu key is in the tracked list", "[plugin][menu-keys]")
{
    std::set<Entry> duplicates;
    const auto list = readList(duplicates);
    CHECK(duplicates.empty());
    const auto keys = plugin();
    for (const auto& e : keys)
    {
        CAPTURE(e.first, e.second);
        // A new entry: add "<menu> <key>" to tests/golden/parameters/menu_keys.txt.
        CHECK(list.contains(e));
    }
    for (const auto& e : list)
    {
        CAPTURE(e.first, e.second);
        // Removed or renamed: keys are permanent once released.
        CHECK(keys.contains(e));
    }
}

TEST_CASE("every menu row of names has a key per entry; the phaser's LFO rate is no menu of names",
          "[plugin][menu-keys]")
{
    const auto& rows = brutalis::parameterTable().rows;
    std::size_t keyed = 0;
    for (const auto& row : rows)
    {
        CAPTURE(row.id);
        const auto keys = menus::menuRowKeys(row.labels);
        if (row.kind != brutalis::Kind::choice || row.id == "fx.phaser.lfo_rate")
        {
            CHECK(keys.empty());
            continue;
        }
        ++keyed;
        CHECK(keys.size() == row.labels.size());
    }
    CHECK(keyed == 18);
    // The registries' keys, as the arrays hold them.
    CHECK(menus::arpModeKeys[0] == menus::arpModeKey(seq::ArpMode{}));
    CHECK(menus::arpVelocityKeys[3] == "step_key");
}
