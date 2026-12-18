// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The preset file as decided (M1.10 task 1, stage 2;
// docs/interop/preset-format.md#as-built): XML with the shortest exact
// numbers, host values, menus by key, a bad value refusing the file, a newer
// format loaded and reported, migrations in order. Run on the prototype's toy
// table (tests/interop/preset_candidates.hpp), whose codec at the decided
// settings is the oracle: the library writes its files byte for byte and
// loads them to the same patch.

#include "preset_candidates.hpp"

#include <anoesis/test/uniform.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <juce_core/juce_core.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{

namespace io = anoesis::interop;
namespace pr = anoesis::test::preset;

io::PresetLayout layoutOf(const pr::Layout& toy)
{
    io::PresetLayout l;
    l.root = toy.root;
    l.format = toy.format;
    l.rows = toy.rows;
    l.rowKeys = toy.rowKeys;
    for (const auto& c : toy.cells)
    {
        l.cells.push_back(io::PresetCell{.name = c.name, .keys = c.keys});
    }
    return l;
}

std::vector<io::PresetMigration> migrationsOf(const std::vector<pr::Migration>& steps)
{
    std::vector<io::PresetMigration> out;
    out.reserve(steps.size());
    for (const auto& m : steps)
    {
        out.push_back(io::PresetMigration{.to = m.to, .step = m.step});
    }
    return out;
}

bool sameBits(const io::Patch& a, const io::Patch& b)
{
    const auto same = [](float x, float y)
    {
        return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y);
    };
    return a.rows.size() == b.rows.size() && a.cells.size() == b.cells.size() &&
           std::ranges::equal(a.rows, b.rows, same) && std::ranges::equal(a.cells, b.cells, same);
}

bool sameBits(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

/// Every row a host value, every cell one of its entries.
bool whole(const io::PresetLayout& layout, const io::Patch& p)
{
    if (p.rows.size() != layout.rows.size() || p.cells.size() != layout.cells.size())
    {
        return false;
    }
    const bool rowsOk = std::ranges::all_of(p.rows, [](float v) { return std::isfinite(v) && v >= 0.0f && v <= 1.0f; });
    bool cellsOk = true;
    for (std::size_t c = 0; c < layout.cells.size(); ++c)
    {
        const float v = p.cells[c];
        cellsOk = cellsOk && v >= 0.0f && v < static_cast<float>(layout.cells[c].keys.size()) && std::floor(v) <= v &&
                  std::floor(v) >= v;
    }
    return rowsOk && cellsOk;
}

io::Preset toyPreset(const pr::Layout& toy, std::uint64_t seed)
{
    io::Preset p;
    p.meta = io::PresetMetadata{
        .name = "Toy " + std::to_string(seed),
        .author = "Tests",
        .category = "Lead",
        .comment = "two\nlines & <marks> \"quoted\" é",
        .build = "0.1.0",
    };
    p.patch = pr::randomPatch(toy, seed);
    return p;
}

pr::Preset prototypeOf(const io::Preset& p)
{
    pr::Preset out;
    out.meta = pr::Metadata{
        .name = p.meta.name,
        .author = p.meta.author,
        .category = p.meta.category,
        .comment = p.meta.comment,
        .build = p.meta.build,
    };
    out.patch = p.patch;
    return out;
}

std::span<const char> bytesOf(const std::string& s)
{
    return {s.data(), s.size()};
}

io::Patch loadedPatch(const io::PresetLoad& loaded)
{
    REQUIRE(loaded.preset.has_value());
    return loaded.preset.value_or(io::Preset{}).patch;
}

/// The document of `preset` with `edit` applied to the entry `name` of
/// `section`.
template <typename F>
std::string edited(const io::PresetLayout& layout, const io::Preset& preset, std::string_view section,
                   std::string_view name, const F& edit)
{
    auto doc = io::presetDocument(layout, preset);
    for (auto& s : doc.sections)
    {
        for (auto& e : s.entries)
        {
            if (s.name == section && e.name == name)
            {
                edit(e);
            }
        }
    }
    return io::writePresetDocument(doc, layout.root);
}

} // namespace

TEST_CASE("preset file: written byte for byte as the prototype at the decided settings", "[interop][preset-file]")
{
    for (const int version : {1, 2})
    {
        const auto toy = pr::toyLayout(version);
        const auto layout = layoutOf(toy);
        for (std::uint64_t seed = 1; seed <= 100; ++seed)
        {
            const auto preset = toyPreset(toy, seed);
            const auto text = io::encodePreset(layout, preset);
            CHECK(text == pr::encode(toy, prototypeOf(preset), pr::Settings{}));
            const auto loaded = io::decodePreset(layout, bytesOf(text));
            const auto oracle = pr::decode(toy, bytesOf(text), pr::Settings{});
            REQUIRE(oracle.preset.has_value());
            CHECK(sameBits(loadedPatch(loaded), oracle.preset.value_or(pr::Preset{}).patch));
        }
    }
}

TEST_CASE("preset file: every host value comes back to the bit, the metadata as written", "[interop][preset-file]")
{
    const auto toy = pr::toyLayout(1);
    const auto layout = layoutOf(toy);
    for (std::uint64_t seed = 1; seed <= 200; ++seed)
    {
        const auto preset = toyPreset(toy, seed);
        const auto loaded = io::decodePreset(layout, bytesOf(io::encodePreset(layout, preset)));
        REQUIRE(loaded.preset.has_value());
        const auto& p = loaded.preset.value_or(io::Preset{});
        CHECK(sameBits(p.patch, preset.patch));
        CHECK(p.meta.name == preset.meta.name);
        CHECK(p.meta.author == preset.meta.author);
        CHECK(p.meta.category == preset.meta.category);
        CHECK(p.meta.comment == preset.meta.comment);
        CHECK(p.meta.build == preset.meta.build);
        CHECK(loaded.report.error.empty());
        CHECK(loaded.report.unknown == 0);
        CHECK(loaded.report.missing == 0);
        CHECK(loaded.report.unknownKeys == 0);
        CHECK(loaded.report.migrated == 0);
        CHECK_FALSE(loaded.report.newer);
    }
}

TEST_CASE("preset file: the init patch is every row's default and every cell's first entry", "[interop][preset-file]")
{
    const auto toy = pr::toyLayout(1);
    const auto layout = layoutOf(toy);
    CHECK(sameBits(io::presetDefaults(layout), pr::defaults(toy)));
    const auto p = io::presetDefaults(layout);
    REQUIRE(p.rows.size() == layout.rows.size());
    CHECK(sameBits(p.rows[6], io::normalise(layout.rows[6], 10.0f))); // amp.gain, 10 of 0-15
    CHECK(std::ranges::all_of(p.cells, [](float c) { return c <= 0.0f && c >= 0.0f; }));
}

TEST_CASE("preset file: the shortest text reads back to the float", "[interop][preset-file]")
{
    std::mt19937_64 rng{77}; // NOLINT(bugprone-random-generator-seed): a fixed corpus
    const anoesis::test::UniformReal<float> unit{.a = 0.0f, .b = 1.0f};
    std::size_t wrong = 0;
    std::size_t unlikePrototype = 0;
    const auto check = [&](float v)
    {
        const auto text = io::shortestNumberText(v);
        const auto back = io::readNumberText(text);
        wrong += (back.has_value() && sameBits(back.value_or(0.0f), v)) ? 0U : 1U;
        unlikePrototype += text == pr::shortestText(v) ? 0U : 1U;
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
    CHECK(unlikePrototype == 0);
    CHECK(io::shortestNumberText(0.5f) == "0.5");
    CHECK(io::shortestNumberText(0.1f) == "0.1");
    CHECK(io::shortestNumberText(1.0f) == "1");
    CHECK(io::shortestNumberText(0.0f) == "0");
    for (const auto* bad : {"", "abc", "1.5x", " ", "--", ".", "e"})
    {
        CHECK_FALSE(io::readNumberText(bad).has_value());
    }
    CHECK(io::readNumberText(" 0.25 ").value_or(-1.0f) >= 0.25f);
}

TEST_CASE("preset file: the text is XML, LF only, one entry a line, UTF-8 with its header", "[interop][preset-file]")
{
    const auto toy = pr::toyLayout(1);
    const auto layout = layoutOf(toy);
    const auto text = io::encodePreset(layout, toyPreset(toy, 3));
    CHECK(text.starts_with(R"(<?xml version="1.0" encoding="UTF-8"?>)"));
    CHECK(text.find('\r') == std::string::npos);
    CHECK(text.find(R"(<toy_preset format="1">)") != std::string::npos);
    CHECK(text.find(R"(<rows osc.level=")") != std::string::npos);
    CHECK(text.find("\n        osc.octave=\"") != std::string::npos);
    CHECK(text.find(R"(osc.wave=")") != std::string::npos);
    CHECK(text.find(R"(mod.source=")") != std::string::npos);
    // A menu row by key, never by value.
    const auto wave = io::presetDefaults(layout);
    io::Preset saw;
    saw.patch = wave;
    CHECK(io::encodePreset(layout, saw).find(R"(osc.wave="saw")") != std::string::npos);
}

TEST_CASE("preset file: a diff of two files a knob apart is two lines", "[interop][preset-file]")
{
    const auto toy = pr::toyLayout(1);
    const auto layout = layoutOf(toy);
    auto a = toyPreset(toy, 2);
    auto b = a;
    a.patch.rows[0] = 0.75f;
    b.patch.rows[0] = 0.25f;
    CHECK(pr::diffLines(io::encodePreset(layout, a), io::encodePreset(layout, b)) == 2);
    b = a;
    b.patch.cells[1] = a.patch.cells[1] >= 1.0f ? 0.0f : 1.0f;
    CHECK(pr::diffLines(io::encodePreset(layout, a), io::encodePreset(layout, b)) == 2);
}

TEST_CASE("preset file: tolerated: unknown names and sections, missing rows, unknown keys", "[interop][preset-file]")
{
    const auto toy = pr::toyLayout(1);
    const auto layout = layoutOf(toy);
    const auto preset = toyPreset(toy, 7);
    auto doc = io::presetDocument(layout, preset);
    for (auto& section : doc.sections)
    {
        if (section.name == io::preset_names::rows)
        {
            section.addText("osc.future_knob", "0.5");
            std::erase_if(section.entries, [](const auto& e) { return e.name == "fx.mix"; });
            for (auto& e : section.entries)
            {
                e.text = e.name == "osc.wave" ? "wavetable" : e.text;
            }
        }
        if (section.name == io::preset_names::menus)
        {
            for (auto& e : section.entries)
            {
                e.text = e.name == "mod.destination" ? "future.destination" : e.text;
            }
            section.addText("mod.future_menu", "none");
        }
        if (section.name == io::preset_names::meta)
        {
            section.addText("rating", "5");
        }
    }
    doc.add("future_section").addText("anything", "at all");
    const auto loaded = io::decodePreset(layout, bytesOf(io::writePresetDocument(doc, layout.root)));
    const auto p = loadedPatch(loaded);
    const auto init = io::presetDefaults(layout);
    CHECK(loaded.report.unknown == 4); // osc.future_knob, mod.future_menu, rating, future_section
    CHECK(loaded.report.missing == 1);
    CHECK(loaded.report.unknownKeys == 2);
    CHECK(sameBits(p.rows[5], init.rows[5])); // fx.mix missing: its default
    CHECK(sameBits(p.rows[2], init.rows[2])); // osc.wave's unknown key: its default
    CHECK(p.cells[0] <= 0.0f);                // an unknown cell key: its first entry
    CHECK(sameBits(p.cells[1], preset.patch.cells[1]));
    for (const std::size_t r : {0U, 1U, 3U, 4U, 6U, 7U, 8U})
    {
        CHECK(sameBits(p.rows[r], preset.patch.rows[r]));
    }
}

TEST_CASE("preset file: a value outside 0-1 is clamped, a stepped one snapped", "[interop][preset-file]")
{
    const auto toy = pr::toyLayout(1);
    const auto layout = layoutOf(toy);
    const auto preset = toyPreset(toy, 8);
    const auto set = [](std::string text)
    {
        return [t = std::move(text)](io::SessionEntry& e)
        {
            e.number.reset();
            e.text = t;
        };
    };
    CHECK(sameBits(
        loadedPatch(io::decodePreset(layout, bytesOf(edited(layout, preset, "rows", "fx.mix", set("1.5"))))).rows[5],
        1.0f));
    CHECK(sameBits(
        loadedPatch(io::decodePreset(layout, bytesOf(edited(layout, preset, "rows", "fx.mix", set("-0.25"))))).rows[5],
        0.0f));
    // osc.octave, -2..2 in 5 steps: 0.3 is the step at 0.25.
    CHECK(sameBits(
        loadedPatch(io::decodePreset(layout, bytesOf(edited(layout, preset, "rows", "osc.octave", set("0.3")))))
            .rows[1],
        0.25f));
}

TEST_CASE("preset file: a bad value refuses the whole file and says which", "[interop][preset-file]")
{
    const auto toy = pr::toyLayout(1);
    const auto layout = layoutOf(toy);
    const auto preset = toyPreset(toy, 3);
    for (const auto* bad : {"abc", "inf", "1e400", "", "NaN", "0.5.5"})
    {
        CAPTURE(bad);
        const auto text = edited(layout, preset, "rows", "amp.gain",
                                 [bad](io::SessionEntry& e)
                                 {
                                     e.number.reset();
                                     e.text = bad;
                                 });
        const auto loaded = io::decodePreset(layout, bytesOf(text));
        CHECK_FALSE(loaded.preset.has_value());
        CHECK(loaded.report.error == "a bad value: amp.gain");
    }
}

TEST_CASE("preset file: a row or a menu twice refuses the file", "[interop][preset-file]")
{
    const auto toy = pr::toyLayout(1);
    const auto layout = layoutOf(toy);
    for (const auto section : {io::preset_names::rows, io::preset_names::menus})
    {
        auto doc = io::presetDocument(layout, toyPreset(toy, 4));
        for (auto& s : doc.sections)
        {
            if (s.name == section)
            {
                s.entries.push_back(s.entries.front());
            }
        }
        // XML can't hold an attribute twice; the document itself is the test.
        const auto loaded = io::presetFromDocument(layout, doc, {});
        CHECK_FALSE(loaded.preset.has_value());
        CHECK(loaded.report.error.starts_with(section == io::preset_names::rows ? "a row twice" : "a menu twice"));
    }
}

TEST_CASE("preset file: no format version, another root or no XML is refused", "[interop][preset-file]")
{
    const auto toy = pr::toyLayout(1);
    const auto layout = layoutOf(toy);
    const auto text = io::encodePreset(layout, toyPreset(toy, 5));
    auto noFormat = text;
    noFormat.replace(noFormat.find(R"( format="1")"), 11, "");
    auto zero = text;
    zero.replace(zero.find(R"(format="1")"), 10, R"(format="0")");
    auto otherRoot = text;
    otherRoot.replace(otherRoot.find("<toy_preset"), 11, "<other_root");
    otherRoot.replace(otherRoot.find("</toy_preset>"), 13, "</other_root>");
    // JUCE reads a file cut inside the root's start tag as an empty root.
    const auto cutInStart = text.substr(0, text.find(R"(format="1")") + 10);
    const std::vector<std::pair<std::string, std::string>> cases{
        {cutInStart, "not a preset"}, {noFormat, "not a preset"},     {zero, "no format version"},
        {otherRoot, "not a preset"},  {"plain text", "not a preset"}, {"", "empty"},
    };
    for (const auto& [bytes, why] : cases)
    {
        const auto loaded = io::decodePreset(layout, bytesOf(bytes));
        CHECK_FALSE(loaded.preset.has_value());
        CHECK(loaded.report.error == why);
    }
}

TEST_CASE("preset file: a preset as a section is its file's XML, and reads back to the bit", "[interop][preset-file]")
{
    // M1.10 task 2 (docs/interop/banks.md#as-built): a bank's presets and a
    // session's patch are this section.
    const auto toy = pr::toyLayout(1);
    const auto layout = layoutOf(toy);
    juce::XmlElement::TextFormat format;
    format.lineWrapLength = 0;
    format.newLineChars = "\n";
    for (std::uint64_t seed = 1; seed <= 50; ++seed)
    {
        const auto preset = toyPreset(toy, seed);
        auto section = io::presetSection(layout, preset);
        CHECK(section.name == layout.root);
        CHECK(section.text(io::preset_names::format) == std::optional<std::string_view>{"1"});
        const auto element = io::sectionElement(section);
        REQUIRE(element != nullptr);
        CHECK(element->toString(format).toStdString() == io::encodePreset(layout, preset));

        // Another entry of its own (a bank's slot) is skipped.
        section.addText("slot", "7");
        const auto loaded = io::presetFromSection(layout, section);
        REQUIRE(loaded.preset.has_value());
        const auto& p = loaded.preset.value_or(io::Preset{});
        CHECK(sameBits(p.patch, preset.patch));
        CHECK(p.meta.comment == preset.meta.comment);
        CHECK(loaded.report.unknown == 0);
        CHECK(loaded.report.missing == 0);

        // Through XML text and back.
        const auto parsed = juce::parseXML(element->toString(format));
        REQUIRE(parsed != nullptr);
        CHECK(sameBits(loadedPatch(io::presetFromSection(layout, io::sectionOf(*parsed))), preset.patch));
    }

    auto other = io::presetSection(layout, toyPreset(toy, 3));
    auto noFormat = other;
    noFormat.entries.clear();
    auto zero = other;
    zero.entries.front().text = "0";
    other.name = "other_root";
    for (const auto& [section, why] : std::vector<std::pair<io::SessionSection, std::string>>{
             {other, "not a preset"},
             {noFormat, "not a preset"},
             {zero, "no format version"},
         })
    {
        const auto loaded = io::presetFromSection(layout, section);
        CHECK_FALSE(loaded.preset.has_value());
        CHECK(loaded.report.error == why);
    }
}

TEST_CASE("preset file: a newer format loads what this build knows and says so", "[interop][preset-file]")
{
    const auto v1 = pr::toyLayout(1);
    const auto v2 = pr::toyLayout(2);
    const auto preset = toyPreset(v2, 5);
    const auto loaded = io::decodePreset(layoutOf(v1), bytesOf(io::encodePreset(layoutOf(v2), preset)));
    const auto p = loadedPatch(loaded);
    CHECK(loaded.report.newer);
    CHECK(loaded.report.unknown == 2); // osc.volume, osc.detune
    CHECK(loaded.report.missing == 1); // osc.level
    CHECK(loaded.report.migrated == 0);
    // filter.on, fx.mix and the attacks are the same rows in both.
    CHECK(sameBits(p.rows[4], preset.patch.rows[5]));
    CHECK(sameBits(p.rows[5], preset.patch.rows[6]));
}

TEST_CASE("preset file: an older format runs its migration steps in order", "[interop][preset-file]")
{
    const auto v1 = pr::toyLayout(1);
    const auto v2 = pr::toyLayout(2);
    auto steps = migrationsOf(pr::toyMigrations(pr::Units::host, pr::MenuRows::key));
    // Kept in any order: a step to a format the file already has is skipped,
    // and one past this build's never runs.
    int ran = 0;
    steps.push_back(io::PresetMigration{.to = 3, .step = [&ran](io::SessionState&) { ++ran; }});
    steps.insert(steps.begin(), io::PresetMigration{.to = 1, .step = [&ran](io::SessionState&) { ++ran; }});
    for (std::uint64_t seed = 1; seed <= 30; ++seed)
    {
        const auto preset = toyPreset(v1, seed);
        const auto loaded = io::decodePreset(layoutOf(v2), bytesOf(io::encodePreset(layoutOf(v1), preset)), steps);
        const auto p = loadedPatch(loaded);
        CHECK(loaded.report.migrated == 1);
        CHECK(loaded.report.unknown == 0);
        CHECK(loaded.report.missing == 1); // osc.detune, new in version 2
        CHECK(pr::toyChanged(preset.patch, p).empty());
    }
    CHECK(ran == 0);
    // Without them the rename, the octave's range and the cutoff's law lose
    // their meaning.
    const auto preset = toyPreset(v1, 9);
    const auto p = loadedPatch(io::decodePreset(layoutOf(v2), bytesOf(io::encodePreset(layoutOf(v1), preset))));
    const auto changed = pr::toyChanged(preset.patch, p);
    CHECK(std::ranges::find(changed, "osc.level") != changed.end());
}

TEST_CASE("preset file: a mutated file is refused or loads whole; a cut one never loads in part",
          "[interop][preset-file]")
{
    const auto toy = pr::toyLayout(1);
    const auto layout = layoutOf(toy);
    std::size_t refused = 0;
    std::size_t partial = 0;
    for (std::uint64_t seed = 1; seed <= 2; ++seed)
    {
        const auto preset = toyPreset(toy, seed);
        const auto original = io::encodePreset(layout, preset);
        REQUIRE_FALSE(original.empty());
        std::mt19937_64 rng{1234 + seed}; // NOLINT(bugprone-random-generator-seed): a fixed fuzz corpus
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
            const auto loaded = io::decodePreset(layout, bytesOf(bytes));
            if (!loaded.preset.has_value())
            {
                ++refused;
                CHECK_FALSE(loaded.report.error.empty());
                continue;
            }
            const auto& p = loaded.preset.value_or(io::Preset{}).patch;
            CHECK(whole(layout, p));
            partial += (i % 4 == 1 && !sameBits(p, preset.patch)) ? 1U : 0U;
        }
    }
    CHECK(partial == 0);
    CHECK(refused > 2000);
}

TEST_CASE("preset file: hostile text is refused or harmless", "[interop][preset-file]")
{
    const auto layout = layoutOf(pr::toyLayout(1));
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
    const std::string huge(io::maxPresetBytes + 1, ' ');
    const std::vector<std::pair<std::string, std::string>> refusedCases{
        {deep, "not a preset"},
        {notUtf8, "not a preset"},
        {huge, "too large"},
    };
    for (const auto& [text, why] : refusedCases)
    {
        const auto loaded = io::decodePreset(layout, bytesOf(text));
        CHECK_FALSE(loaded.preset.has_value());
        CHECK(loaded.report.error == why);
    }
    // JUCE 9.0.5 expands no entity inside an attribute: each loads as its
    // own name, so neither the expansion nor the file read happens.
    for (const auto& [text, name] : {std::pair{laughs, "j"}, std::pair{external, "e"}})
    {
        const auto loaded = io::decodePreset(layout, bytesOf(text));
        REQUIRE(loaded.preset.has_value());
        CHECK(loaded.preset.value_or(io::Preset{}).meta.name == name);
    }
}

TEST_CASE("preset file: a preset's name as a file name every system accepts", "[interop][preset-file]")
{
    const std::vector<std::pair<std::string, std::string>> cases{
        {"Warm Pad", "Warm Pad"},
        {"Bass: 303/Acid?", "Bass 303Acid"},
        {"CON", "_CON"},
        {"com1.txt", "_com1.txt"},
        {"lpt1.old", "_lpt1.old"},
        {"Console", "Console"},
        {"Pad. ", "Pad"},
        {"Pad...", "Pad"},
        {"...hidden", "hidden"},
        {"a\001b\tc", "a b c"},
        {"A/B: <Lead>?", "AB Lead"},
        {"???", "Preset"},
        {"", "Preset"},
    };
    for (const auto& [name, file] : cases)
    {
        CAPTURE(name);
        CHECK(io::safeFileName(name, "Preset") == file);
        CHECK(io::safeFileName(name, "Preset") == pr::safeFileName(name, "Preset"));
    }
    // Cut at a character's start, never inside one.
    std::string accents;
    for (int i = 0; i < 80; ++i)
    {
        accents += "é";
    }
    const auto cut = io::safeFileName(accents, "Preset");
    CHECK(cut.size() == 100);
    CHECK(juce::CharPointer_UTF8::isValidString(cut.c_str(), static_cast<int>(cut.size())));
    CHECK(io::safeFileName(std::string(101, 'a'), "Preset").size() == 100);
}
