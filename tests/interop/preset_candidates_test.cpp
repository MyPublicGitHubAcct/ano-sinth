// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The preset format's candidates on the toy table (M1.10 task 1, stage 1;
// docs/interop/preset-format.md).

#include "preset_candidates.hpp"

#include <anoesis/test/uniform.hpp>

#include <juce_core/juce_core.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace pr = anoesis::test::preset;
namespace io = anoesis::interop;

namespace
{

bool sameBits(const io::Patch& a, const io::Patch& b)
{
    if (a.rows.size() != b.rows.size() || a.cells.size() != b.cells.size())
    {
        return false;
    }
    const auto same = [](float x, float y)
    {
        return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y);
    };
    return std::ranges::equal(a.rows, b.rows, same) && std::ranges::equal(a.cells, b.cells, same);
}

/// A preset whose patch is whole: every row a host value, every cell an
/// entry.
bool whole(const pr::Layout& layout, const pr::Preset& p)
{
    if (p.patch.rows.size() != layout.rows.size() || p.patch.cells.size() != layout.cells.size())
    {
        return false;
    }
    const bool rowsOk =
        std::ranges::all_of(p.patch.rows, [](float v) { return std::isfinite(v) && v >= 0.0f && v <= 1.0f; });
    bool cellsOk = true;
    for (std::size_t c = 0; c < layout.cells.size(); ++c)
    {
        const float v = p.patch.cells[c];
        cellsOk = cellsOk && v >= 0.0f && v < static_cast<float>(layout.cells[c].keys.size()) && std::floor(v) <= v &&
                  std::floor(v) >= v;
    }
    return rowsOk && cellsOk;
}

pr::Preset toyPreset(const pr::Layout& layout, std::uint64_t seed)
{
    return pr::Preset{
        .meta =
            {
                .name = "Toy " + std::to_string(seed),
                .author = "Tests",
                .category = "Lead",
                .comment = "two\nlines & <marks> \"quoted\" é",
                .build = "0.1.0",
            },
        .patch = pr::randomPatch(layout, seed),
    };
}

std::span<const char> bytesOf(const std::string& s)
{
    return {s.data(), s.size()};
}

pr::Settings settingsFor(pr::Encoding e, pr::Units u, pr::MenuRows m = pr::MenuRows::key,
                         pr::Numbers n = pr::Numbers::shortest)
{
    return pr::Settings{.encoding = e, .units = u, .numbers = n, .menus = m};
}

constexpr std::array encodings{pr::Encoding::xml, pr::Encoding::json, pr::Encoding::binary};
constexpr std::array allUnits{pr::Units::host, pr::Units::both, pr::Units::row, pr::Units::shown};

} // namespace

TEST_CASE("presets: host values come back to the bit in every encoding, the metadata as written", "[preset]")
{
    const auto layout = pr::toyLayout(1);
    for (const auto e : encodings)
    {
        for (const auto u : {pr::Units::host, pr::Units::both})
        {
            for (const auto m : {pr::MenuRows::key, pr::MenuRows::value})
            {
                for (std::uint64_t seed = 1; seed <= 50; ++seed)
                {
                    const auto preset = toyPreset(layout, seed);
                    const auto s = settingsFor(e, u, m, seed % 2 == 0 ? pr::Numbers::shortest : pr::Numbers::juce);
                    const auto bytes = pr::encode(layout, preset, s);
                    const auto back = pr::decode(layout, bytesOf(bytes), s);
                    REQUIRE(back.preset.has_value());
                    const auto& p = back.preset.value_or(pr::Preset{});
                    CHECK(sameBits(p.patch, preset.patch));
                    CHECK(p.meta.name == preset.meta.name);
                    CHECK(p.meta.comment == preset.meta.comment);
                    CHECK(p.meta.build == preset.meta.build);
                    CHECK(back.report.unknown == 0);
                    CHECK(back.report.missing == 0);
                }
            }
        }
    }
}

TEST_CASE("presets: the shortest text reads back to the float, for a million host values and the extremes", "[preset]")
{
    std::mt19937_64 rng{77}; // NOLINT(bugprone-random-generator-seed): a fixed corpus
    const anoesis::test::UniformReal<float> unit{.a = 0.0f, .b = 1.0f};
    std::size_t wrong = 0;
    std::size_t longest = 0;
    const auto check = [&](float v)
    {
        const auto text = pr::shortestText(v);
        longest = std::max(longest, text.size());
        const auto back = pr::readNumber(text);
        wrong +=
            (back.has_value() && std::bit_cast<std::uint32_t>(back.value_or(0.0f)) == std::bit_cast<std::uint32_t>(v))
                ? 0U
                : 1U;
    };
    for (int i = 0; i < 1000000; ++i)
    {
        check(unit(rng));
    }
    for (const float v : {0.0f, 1.0f, 0.5f, 1.0e-6f, 1.0e-30f, 1.0e-40f, 0.1f, 1.0f / 3.0f, 10.0f / 15.0f})
    {
        check(v);
    }
    CHECK(wrong == 0);
    CHECK(pr::shortestText(0.5f) == "0.5");
    CHECK(pr::shortestText(0.1f) == "0.1");
    CHECK(pr::shortestText(1.0f) == "1");
}

TEST_CASE("presets: the positional encoding comes back to the bit in host units", "[preset]")
{
    const auto layout = pr::toyLayout(1);
    const auto s = settingsFor(pr::Encoding::positional, pr::Units::host, pr::MenuRows::value);
    for (std::uint64_t seed = 1; seed <= 50; ++seed)
    {
        const auto preset = toyPreset(layout, seed);
        const auto back = pr::decode(layout, bytesOf(pr::encode(layout, preset, s)), s);
        REQUIRE(back.preset.has_value());
        CHECK(sameBits(back.preset.value_or(pr::Preset{}).patch, preset.patch));
    }
}

TEST_CASE("presets: the row's units and the panel's text don't always come back to the bit", "[preset]")
{
    const auto layout = pr::toyLayout(1);
    for (const auto u : {pr::Units::row, pr::Units::shown})
    {
        std::size_t differ = 0;
        for (std::uint64_t seed = 1; seed <= 50; ++seed)
        {
            const auto preset = toyPreset(layout, seed);
            const auto s = settingsFor(pr::Encoding::xml, u);
            const auto back = pr::decode(layout, bytesOf(pr::encode(layout, preset, s)), s);
            REQUIRE(back.preset.has_value());
            differ += sameBits(back.preset.value_or(pr::Preset{}).patch, preset.patch) ? 0U : 1U;
            // Every stepped, toggle and choice row is exact in any units.
            for (std::size_t r = 0; r < layout.rows.size(); ++r)
            {
                if (layout.rows[r].kind != io::ParameterKind::continuous)
                {
                    CHECK(std::bit_cast<std::uint32_t>(back.preset.value_or(pr::Preset{}).patch.rows[r]) ==
                          std::bit_cast<std::uint32_t>(preset.patch.rows[r]));
                }
            }
        }
        CHECK(differ > 0);
    }
}

TEST_CASE("presets: tolerated without a step: unknown names, missing rows, unknown keys", "[preset]")
{
    const auto layout = pr::toyLayout(1);
    const auto preset = toyPreset(layout, 7);
    const pr::Settings s;
    auto doc = pr::toDocument(layout, preset, s);
    for (auto& section : doc.sections)
    {
        if (section.name == pr::rowsSection)
        {
            section.addNumber("osc.future_knob", 0.5);
            std::erase_if(section.entries, [](const auto& e) { return e.name == "fx.mix"; });
            for (auto& e : section.entries)
            {
                if (e.name == "osc.wave")
                {
                    e.text = "wavetable";
                }
            }
        }
        if (section.name == pr::menusSection)
        {
            for (auto& e : section.entries)
            {
                if (e.name == "mod.destination")
                {
                    e.text = "future.destination";
                }
            }
        }
    }
    doc.add("future_section").addText("anything", "at all");
    const auto back = pr::decode(layout, bytesOf(pr::write(layout, doc, s.encoding)), s);
    REQUIRE(back.preset.has_value());
    const auto& p = back.preset.value_or(pr::Preset{});
    const auto init = pr::defaults(layout);
    CHECK(back.report.unknown == 2);
    CHECK(back.report.missing == 1);
    CHECK(back.report.unknownKeys == 2);
    CHECK(std::bit_cast<std::uint32_t>(p.patch.rows[5]) == std::bit_cast<std::uint32_t>(init.rows[5]));
    CHECK(std::bit_cast<std::uint32_t>(p.patch.rows[2]) == std::bit_cast<std::uint32_t>(init.rows[2]));
    CHECK(p.patch.cells[0] <= 0.0f);
    CHECK(std::bit_cast<std::uint32_t>(p.patch.rows[0]) == std::bit_cast<std::uint32_t>(preset.patch.rows[0]));
}

TEST_CASE("presets: a bad value refuses the file, or loads that row at its default", "[preset]")
{
    const auto layout = pr::toyLayout(1);
    const auto preset = toyPreset(layout, 3);
    for (const auto* bad : {"abc", "inf", "1e400", "", "NaN"})
    {
        pr::Settings s;
        auto doc = pr::toDocument(layout, preset, s);
        for (auto& section : doc.sections)
        {
            for (auto& e : section.entries)
            {
                if (section.name == pr::rowsSection && e.name == "amp.gain")
                {
                    e.number.reset();
                    e.text = bad;
                }
            }
        }
        const auto bytes = pr::write(layout, doc, s.encoding);
        CHECK_FALSE(pr::decode(layout, bytesOf(bytes), s).preset.has_value());
        s.bad = pr::BadValue::rowDefault;
        const auto loaded = pr::decode(layout, bytesOf(bytes), s);
        REQUIRE(loaded.preset.has_value());
        CHECK(loaded.report.badValues == 1);
        CHECK(std::bit_cast<std::uint32_t>(loaded.preset.value_or(pr::Preset{}).patch.rows[6]) ==
              std::bit_cast<std::uint32_t>(pr::defaults(layout).rows[6]));
    }
}

TEST_CASE("presets: a row or a menu twice refuses the file", "[preset]")
{
    const auto layout = pr::toyLayout(1);
    const pr::Settings s;
    for (const auto section : {pr::rowsSection, pr::menusSection})
    {
        auto doc = pr::toDocument(layout, toyPreset(layout, 4), s);
        for (auto& sec : doc.sections)
        {
            if (sec.name == section)
            {
                sec.entries.push_back(sec.entries.front());
            }
        }
        // XML can't hold an attribute twice: JSON's writer keeps the last;
        // the document itself is the test.
        CHECK_FALSE(pr::fromDocument(layout, doc, s, {}).preset.has_value());
    }
}

TEST_CASE("presets: a newer format loads what this build knows, or is refused", "[preset]")
{
    const auto v1 = pr::toyLayout(1);
    const auto v2 = pr::toyLayout(2);
    const pr::Settings s;
    const auto preset = toyPreset(v2, 5);
    const auto bytes = pr::encode(v2, preset, s);
    const auto loaded = pr::decode(v1, bytesOf(bytes), s);
    REQUIRE(loaded.preset.has_value());
    CHECK(loaded.report.newer);
    CHECK(loaded.report.unknown == 2); // osc.volume, osc.detune
    pr::Settings refuse;
    refuse.newer = pr::Newer::refuse;
    CHECK_FALSE(pr::decode(v1, bytesOf(bytes), refuse).preset.has_value());
}

TEST_CASE("presets: a version 1 file in version 2: what each candidate keeps, with and without its steps", "[preset]")
{
    const auto v1 = pr::toyLayout(1);
    const auto v2 = pr::toyLayout(2);
    for (const auto u : allUnits)
    {
        for (const auto m : {pr::MenuRows::key, pr::MenuRows::value})
        {
            const auto s = settingsFor(pr::Encoding::xml, u, m);
            const auto steps = pr::toyMigrations(u, m);
            for (std::uint64_t seed = 1; seed <= 30; ++seed)
            {
                const auto preset = toyPreset(v1, seed);
                const auto bytes = pr::encode(v1, preset, s);
                const auto migrated = pr::decode(v2, bytesOf(bytes), s, steps);
                REQUIRE(migrated.preset.has_value());
                CHECK(migrated.report.migrated == 1);
                // With its steps every candidate keeps every row's meaning.
                CHECK(pr::toyChanged(preset.patch, migrated.preset.value_or(pr::Preset{}).patch).empty());
            }
        }
    }
    // Without them, the rename loses osc.level in every candidate.
    const auto s = settingsFor(pr::Encoding::xml, pr::Units::shown);
    const auto preset = toyPreset(v1, 9);
    const auto loaded = pr::decode(v2, bytesOf(pr::encode(v1, preset, s)), s);
    REQUIRE(loaded.preset.has_value());
    const auto changed = pr::toyChanged(preset.patch, loaded.preset.value_or(pr::Preset{}).patch);
    CHECK(std::ranges::find(changed, "osc.level") != changed.end());
}

TEST_CASE("presets: the positional encoding reads a version 1 file in version 2 at the wrong rows", "[preset]")
{
    const auto v1 = pr::toyLayout(1);
    const auto v2 = pr::toyLayout(2);
    const auto s = settingsFor(pr::Encoding::positional, pr::Units::host, pr::MenuRows::value);
    std::size_t changed = 0;
    for (std::uint64_t seed = 1; seed <= 30; ++seed)
    {
        const auto preset = toyPreset(v1, seed);
        const auto loaded = pr::decode(v2, bytesOf(pr::encode(v1, preset, s)), s);
        REQUIRE(loaded.preset.has_value());
        changed += pr::toyChanged(preset.patch, loaded.preset.value_or(pr::Preset{}).patch).size();
    }
    CHECK(changed > 30 * 4);
}

TEST_CASE("presets: a mutated file is refused or loads whole; a truncated one loads only in binary", "[preset]")
{
    const auto layout = pr::toyLayout(1);
    for (const auto e : {pr::Encoding::xml, pr::Encoding::json, pr::Encoding::binary, pr::Encoding::positional})
    {
        std::size_t truncatedLoads = 0;
        const auto s = settingsFor(e, pr::Units::host, pr::MenuRows::key);
        const auto preset = toyPreset(layout, 1);
        const auto original = pr::encode(layout, preset, s);
        std::mt19937_64 rng{1234}; // NOLINT(bugprone-random-generator-seed): a fixed fuzz corpus
        for (int i = 0; i < 2000; ++i)
        {
            auto bytes = original;
            const anoesis::test::UniformInt<std::size_t> at{.a = 0, .b = bytes.size() - 1};
            switch (i % 4)
            {
            case 0:
                for (int k = 0; k < 1 + (i % 7); ++k)
                {
                    bytes[at(rng)] = static_cast<char>(rng() & 0xFFU);
                }
                break;
            case 1:
                bytes.resize(at(rng));
                break;
            case 2:
                bytes.insert(at(rng), 1 + (rng() % 16), static_cast<char>(rng() & 0xFFU));
                break;
            default:
                bytes.erase(at(rng), 1 + (rng() % 16));
                break;
            }
            const auto loaded = pr::decode(layout, bytesOf(bytes), s);
            if (loaded.preset.has_value())
            {
                CHECK(whole(layout, loaded.preset.value_or(pr::Preset{})));
                // A cut that leaves the preset as written (a trailing newline) is
                // no load in part.
                const bool partial = !sameBits(loaded.preset.value_or(pr::Preset{}).patch, preset.patch);
                truncatedLoads += (i % 4 == 1 && partial) ? 1U : 0U;
            }
            else
            {
                CHECK_FALSE(loaded.report.error.empty());
            }
        }
        // A cut text file has no closing tag or brace; the positional one's
        // counts don't fit. JUCE's ValueTree returns the tree it read up to
        // the cut, the rest then at its defaults: a load in part.
        CHECK((e == pr::Encoding::binary) == (truncatedLoads > 0));
    }
}

TEST_CASE("presets: hostile text is refused: entities, depth, external files, size, encoding", "[preset]")
{
    const auto layout = pr::toyLayout(1);
    const pr::Settings s;
    std::string laughs = R"(<?xml version="1.0"?><!DOCTYPE t [<!ENTITY a "aaaaaaaaaa">)";
    for (int i = 1; i < 10; ++i)
    {
        laughs += "<!ENTITY " + std::string(1, static_cast<char>('a' + i)) + " \"";
        for (int k = 0; k < 10; ++k)
        {
            laughs += "&" + std::string(1, static_cast<char>('a' + i - 1)) + ";";
        }
        laughs += "\">";
    }
    laughs += R"(]><toy_preset format="1"><meta name="&j;"/></toy_preset>)";
    std::string deep = R"(<toy_preset format="1">)";
    for (int i = 0; i < 5000; ++i)
    {
        deep += "<x>";
    }
    for (int i = 0; i < 5000; ++i)
    {
        deep += "</x>";
    }
    deep += "</toy_preset>";
    const std::string external = R"(<?xml version="1.0"?><!DOCTYPE t [<!ENTITY e SYSTEM "/etc/passwd">]>)"
                                 R"(<toy_preset format="1"><meta name="&e;"/></toy_preset>)";
    const std::string notUtf8 = "<toy_preset format=\"1\"><meta name=\"\xff\xfe\"/></toy_preset>";
    const std::string huge(std::size_t{2} << 20U, ' ');
    for (const auto& text : {deep, notUtf8, huge, std::string{}})
    {
        CHECK_FALSE(pr::decode(layout, bytesOf(text), s).preset.has_value());
    }
    // JUCE 9.0.5 expands no DTD entity inside an attribute: each loads as its
    // own name, so neither the expansion nor the file happens.
    for (const auto& [text, name] : {std::pair{laughs, "j"}, std::pair{external, "e"}})
    {
        const auto loaded = pr::decode(layout, bytesOf(text), s);
        REQUIRE(loaded.preset.has_value());
        CHECK(loaded.preset.value_or(pr::Preset{}).meta.name == name);
    }
}

TEST_CASE("presets: file names: JUCE's rule leaves names Windows refuses; the candidate's doesn't", "[preset]")
{
    CHECK(pr::juceFileName("CON") == "CON");
    CHECK(pr::juceFileName("Pad.") == "Pad.");
    CHECK(pr::juceFileName(".hidden") == ".hidden");
    CHECK(pr::juceFileName("a\x01"
                           "b") == "a\x01"
                                   "b");
    CHECK(pr::safeFileName("CON", "Preset") == "_CON");
    CHECK(pr::safeFileName("com1.txt", "Preset") == "_com1.txt");
    CHECK(pr::safeFileName("Pad. ", "Preset") == "Pad");
    CHECK(pr::safeFileName("...hidden", "Preset") == "hidden");
    CHECK(pr::safeFileName("a\x01"
                           "b\tc",
                           "Preset") == "a b c");
    CHECK(pr::safeFileName("A/B: <Lead>?", "Preset") == "AB Lead");
    CHECK(pr::safeFileName("???", "Preset") == "Preset");
    CHECK(pr::safeFileName("", "Preset") == "Preset");
    // Cut at a character's start, never inside one.
    std::string accents;
    for (int i = 0; i < 80; ++i)
    {
        accents += "é";
    }
    const auto cut = pr::safeFileName(accents, "Preset");
    CHECK(cut.size() == 100);
    CHECK(juce::CharPointer_UTF8::isValidString(cut.c_str(), static_cast<int>(cut.size())));
}

TEST_CASE("presets: a diff of two files a knob apart is two lines in XML and JSON", "[preset]")
{
    const auto layout = pr::toyLayout(1);
    auto a = toyPreset(layout, 2);
    auto b = a;
    b.patch.rows[0] = 0.25f;
    a.patch.rows[0] = 0.75f;
    for (const auto e : {pr::Encoding::xml, pr::Encoding::json})
    {
        const auto s = settingsFor(e, pr::Units::host);
        CHECK(pr::diffLines(pr::encode(layout, a, s), pr::encode(layout, b, s)) == 2);
    }
}
