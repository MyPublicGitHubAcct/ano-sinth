// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The menus stored by key (M1.9 task 2, stage 1): the keys agree with M1.5's
// model and libs/dsp's registries, and the table's labels with the enums.

#include "menu_keys.hpp"
#include "table_candidates.hpp"

#include "../dsp/modulation/modulation_model.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string_view>

namespace
{

namespace menus = anoesis::test::menus;
namespace model = anoesis::test::modulation;
namespace seq = anoesis::dsp::sequencing;
namespace fx = anoesis::dsp::effects;

} // namespace

TEST_CASE("the destinations' and sources' keys, labels and groups are M1.5's", "[table][menu-keys]")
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

TEST_CASE("the velocity modes' labels are the table's", "[table][menu-keys]")
{
    for (std::size_t i = 0; i < menus::velocityModeKeys.size(); ++i)
    {
        CHECK(menus::velocityModeKeys[i].label == anoesis::test::table::arpVelocityLabels.at(i));
    }
}

TEST_CASE("the registries' keys are valid and unique, one per menu entry", "[table][menu-keys]")
{
    namespace table = anoesis::test::table;
    STATIC_REQUIRE(table::arpModeLabels.size() == seq::modeCount);
    STATIC_REQUIRE(table::distortionTypeLabels.size() == fx::distortionTypeCount);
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

TEST_CASE("a stored key finds its entry; an unknown key finds nothing", "[table][menu-keys]")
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

TEST_CASE("the key check rejects what a key must not be", "[table][menu-keys]")
{
    CHECK(menus::keyCharactersValid("fx.chorus.mode"));
    CHECK_FALSE(menus::keyCharactersValid(""));
    CHECK_FALSE(menus::keyCharactersValid("Osc.volume"));
    CHECK_FALSE(menus::keyCharactersValid("osc..volume"));
    CHECK_FALSE(menus::keyCharactersValid("osc.volume."));
    CHECK_FALSE(menus::keyCharactersValid("1osc"));
    CHECK_FALSE(menus::keyCharactersValid("osc volume"));
}
