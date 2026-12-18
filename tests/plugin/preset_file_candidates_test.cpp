// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The preset format's candidates on Brutalis's table and the plugin as built
// (M1.10 task 1, stage 1; docs/interop/preset-format.md).

#include "preset_file_candidates.hpp"

#include "amp_link.hpp"
#include "lock_candidates.hpp"
#include "locking.hpp"
#include "menu_keys.hpp"
#include "parameter_table.hpp"

#include <anoesis/test/uniform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <random>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace io = anoesis::interop;
namespace pp = anoesis::test::plugin_preset;
namespace pr = anoesis::test::preset;
namespace lk = anoesis::test::locks;

namespace
{

constexpr int block = 64;
constexpr std::uint64_t seed = 11;

bool sameBits(const io::Patch& a, const io::Patch& b)
{
    const auto same = [](float x, float y)
    {
        return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y);
    };
    return a.rows.size() == b.rows.size() && a.cells.size() == b.cells.size() &&
           std::ranges::equal(a.rows, b.rows, same) && std::ranges::equal(a.cells, b.cells, same);
}

std::span<const char> bytesOf(const std::string& s)
{
    return {s.data(), s.size()};
}

std::vector<float> render(brutalis::PluginProcessor& p, int blocks, bool notes)
{
    std::vector<float> out;
    juce::AudioBuffer<float> buffer{2, block};
    for (int b = 0; b < blocks; ++b)
    {
        buffer.clear();
        juce::MidiBuffer midi;
        if (b == 1 && notes)
        {
            for (const int key : {48, 55, 60, 64})
            {
                midi.addEvent(juce::MidiMessage::noteOn(1, key, std::uint8_t{100}), 0);
            }
        }
        p.processBlock(buffer, midi);
        for (int i = 0; i < block; ++i)
        {
            out.push_back(buffer.getSample(0, i));
            out.push_back(buffer.getSample(1, i));
        }
    }
    return out;
}

/// A random patch that sounds: polyphony 8, the arpeggiator off, Main
/// Volume and the mixes at their defaults.
io::Patch playable(std::uint64_t s)
{
    auto p = pr::randomPatch(pp::layout(), s);
    const auto& rows = brutalis::parameterTable().rows;
    const auto set = [&](std::string_view id, float value)
    {
        const auto r = brutalis::rowIndex(id).value_or(0);
        p.rows[r] = brutalis::normalisedOf(rows[r], value);
    };
    set("voice.polyphony", 8.0f);
    set("arp.on", 0.0f);
    for (const auto* id : {"main.volume", "mix.a", "mix.b"})
    {
        set(id, rows[brutalis::rowIndex(id).value_or(0)].defaultValue);
    }
    p.cells[brutalis::linkCell] = 0.0f;
    return p;
}

pr::Metadata meta(std::string name)
{
    return pr::Metadata{.name = std::move(name), .author = "Tests", .category = "", .comment = "", .build = "0.1.0"};
}

} // namespace

TEST_CASE("Brutalis presets: every menu row has a key per entry; the new ones valid and unique", "[plugin][preset]")
{
    const auto& l = pp::layout();
    const auto& rows = brutalis::parameterTable().rows;
    std::size_t keyed = 0;
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        const auto& keys = l.rowKeys[r];
        if (rows[r].kind != io::ParameterKind::choice)
        {
            CHECK(keys.empty());
            continue;
        }
        if (rows[r].id == "fx.phaser.lfo_rate")
        {
            // A position in the note list, not a menu of names.
            CHECK(keys.empty());
            continue;
        }
        ++keyed;
        CHECK(keys.size() == rows[r].labels.size());
        const std::set<std::string> unique{keys.begin(), keys.end()};
        CHECK(unique.size() == keys.size());
        for (const auto& k : keys)
        {
            CHECK(brutalis::menus::keyCharactersValid(k));
        }
    }
    CHECK(keyed == 18);
    CHECK(pp::provisionalKeyRows().size() == 15);
    CHECK(l.cells.size() == brutalis::patchCells);
}

TEST_CASE("Brutalis presets: the whole patch comes back to the bit in host units and keys", "[plugin][preset]")
{
    for (const auto e : {pr::Encoding::xml, pr::Encoding::json, pr::Encoding::binary})
    {
        const pr::Settings s{.encoding = e};
        for (std::uint64_t k = 1; k <= 20; ++k)
        {
            const pr::Preset preset{.meta = meta("Random"), .patch = pr::randomPatch(pp::layout(), k)};
            const auto bytes = pr::encode(pp::layout(), preset, s);
            const auto back = pr::decode(pp::layout(), bytesOf(bytes), s);
            REQUIRE(back.preset.has_value());
            CHECK(sameBits(back.preset.value_or(pr::Preset{}).patch, preset.patch));
            CHECK(back.report.unknown == 0);
            CHECK(back.report.unknownKeys == 0);
        }
    }
}

TEST_CASE("Brutalis presets: a preset saved and loaded into another instance plays as the original, to the bit",
          "[plugin][preset]")
{
    const pp::Settings s;
    const lk::Instance original{seed, block};
    const lk::Instance copy{seed, block};
    original.processor->load(playable(5));
    (void)render(*original.processor, 1, false);
    const auto bytes = pp::save(*original.processor, meta("Played"), s);

    const auto loaded = pp::load(*copy.processor, bytesOf(bytes), s);
    REQUIRE(loaded.preset.has_value());
    // A fresh original: the same patch loaded at the same block.
    const lk::Instance reference{seed, block};
    reference.processor->load(original.processor->patch());
    const auto a = render(*reference.processor, 200, true);
    const auto b = render(*copy.processor, 200, true);
    CHECK(sameBits(copy.processor->patch(), original.processor->patch()));
    CHECK(a == b);
    CHECK(std::ranges::any_of(a, [](float v) { return v > 0.01f; }));
}

TEST_CASE("Brutalis presets: the link on with A != B: part A wins in the patch built, or it loads as stored",
          "[plugin][preset]")
{
    auto patch = playable(8);
    patch.cells[brutalis::linkCell] = 1.0f;
    const auto pairs = brutalis::ampEnvelopePairs();
    REQUIRE(pairs.size() == 4);
    for (const auto& [a, b] : pairs)
    {
        patch.rows[b] = patch.rows[a];
    }
    patch.rows[pairs[0].first] = 0.2f;
    patch.rows[pairs[0].second] = 0.7f;
    const auto bytes = pr::encode(pp::layout(), pr::Preset{.meta = meta("Linked"), .patch = patch}, pr::Settings{});
    for (const auto rule : {pp::LinkRule::partAWins, pp::LinkRule::asStored})
    {
        const lk::Instance inst{seed, block};
        pp::Settings s;
        s.link = rule;
        REQUIRE(pp::load(*inst.processor, bytesOf(bytes), s).preset.has_value());
        (void)render(*inst.processor, 1, false);
        const auto now = inst.processor->patch();
        CHECK(inst.processor->ampLink());
        for (const auto& [a, b] : pairs)
        {
            const bool equal = std::bit_cast<std::uint32_t>(now.rows[a]) == std::bit_cast<std::uint32_t>(now.rows[b]);
            CHECK(equal == (rule == pp::LinkRule::partAWins || a != pairs[0].first));
        }
    }
}

TEST_CASE("Brutalis presets: a load leaves the interface, the settings, the locks and the seed alone",
          "[plugin][preset]")
{
    const lk::Instance inst{seed, block};
    auto& p = *inst.processor;
    p.setSolo(true);
    p.selectPart(1);
    p.showStepPage(1);
    auto locks = p.locks();
    locks.setRow(brutalis::rowIndex("filter.a.cutoff").value_or(0), true);
    p.setLocks(locks);
    const auto settings = p.settings();
    const auto before = p.patch();
    const auto bytes =
        pr::encode(pp::layout(), pr::Preset{.meta = meta("Other"), .patch = playable(3)}, pr::Settings{});
    REQUIRE(pp::load(p, bytesOf(bytes), pp::Settings{}).preset.has_value());
    (void)render(p, 1, false);
    CHECK(p.solo());
    CHECK(p.selectedPart() == 1);
    CHECK(p.stepPage() == 1);
    CHECK(p.seed() == seed);
    CHECK(p.settings().driftCents >= settings.driftCents);
    CHECK(p.settings().driftCents <= settings.driftCents);
    CHECK(p.locks().text() == locks.text());
    const auto cutoff = brutalis::rowIndex("filter.a.cutoff").value_or(0);
    CHECK(std::bit_cast<std::uint32_t>(p.patch().rows[cutoff]) == std::bit_cast<std::uint32_t>(before.rows[cutoff]));
}

TEST_CASE("Brutalis presets: a refused or mutated file never loads in part", "[plugin][preset]")
{
    const pp::Settings s;
    const auto preset = pr::Preset{.meta = meta("Fuzzed"), .patch = playable(4)};
    const auto original = pr::encode(pp::layout(), preset, s.codec);
    const lk::Instance inst{seed, block};
    auto& p = *inst.processor;
    std::mt19937_64 rng{99}; // NOLINT(bugprone-random-generator-seed): a fixed fuzz corpus
    for (int i = 0; i < 300; ++i)
    {
        auto bytes = original;
        const anoesis::test::UniformInt<std::size_t> at{.a = 0, .b = bytes.size() - 1};
        if (i % 2 == 0)
        {
            bytes[at(rng)] = static_cast<char>(rng() & 0xFFU);
        }
        else
        {
            bytes.resize(at(rng));
        }
        const auto before = p.patch();
        const auto loaded = pp::load(p, bytesOf(bytes), s);
        (void)render(p, 1, false);
        if (!loaded.preset.has_value())
        {
            CHECK(sameBits(p.patch(), before));
        }
        else
        {
            CHECK(sameBits(p.patch(), pp::applyLinkRule(loaded.preset.value_or(pr::Preset{}).patch, s.link)));
        }
    }
}
