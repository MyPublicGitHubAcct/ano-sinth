// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The preset corpus (M1.10 task 1, stage 2;
// docs/interop/preset-format.md#as-built): files of every format version in
// tests/golden/presets/format-<n>/, each with the patch it must load to, every
// row's host value to the bit. Compatibility is permanent: every later build
// loads them the same. A file and its expectation are written once, by the
// hidden [.preset-corpus-write] test, which writes only what is missing:
// never regenerated, never edited.

#include "preset_file_candidates.hpp"

#include "amp_link.hpp"
#include "brutalis_info.hpp"
#include "lock_candidates.hpp"
#include "locking.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"
#include "preset_layout.hpp"

#include <anoesis/test/golden.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{

namespace io = anoesis::interop;
namespace pp = anoesis::test::plugin_preset;
namespace pr = anoesis::test::preset;
namespace lk = anoesis::test::locks;
namespace presets = brutalis::presets;
namespace fs = std::filesystem;

/// Every file of format 1, by name. A case is never removed or renamed.
constexpr std::array<std::string_view, 26> formatOneCases{
    "init",           "random-1",          "random-2",          "random-3",           "random-4",
    "entries-01",     "entries-02",        "entries-03",        "entries-04",         "entries-05",
    "entries-06",     "entries-07",        "entries-08",        "entries-09",         "entries-10",
    "link-on-a-wins", "unknown-names",     "missing-rows",      "unknown-keys",       "newer-format",
    "out-of-range",   "refused-bad-value", "refused-row-twice", "refused-menu-twice", "refused-no-format",
    "refused-cut",
};

fs::path corpusFolder()
{
    return anoesis::test::defaultGoldenDirectory() / "presets" / "format-1";
}

std::span<const char> bytesOf(const std::string& s)
{
    return {s.data(), s.size()};
}

std::optional<std::string> readFile(const fs::path& path)
{
    std::ifstream in{path, std::ios::binary};
    if (!in.good())
    {
        return std::nullopt;
    }
    return std::string{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
}

/// What a file must load to: its report and its patch after part A wins, or
/// the error that refuses it.
struct Expected
{
    std::string refused;
    io::PresetReport report;
    io::Patch patch;
};

std::string hexOf(float v)
{
    std::ostringstream s;
    s << std::hex << std::setw(8) << std::setfill('0') << std::bit_cast<std::uint32_t>(v);
    return s.str();
}

std::string expectationText(std::string_view name, const Expected& e)
{
    const auto& l = presets::layout();
    std::ostringstream s;
    s << "# What tests/golden/presets/format-1/" << name << ".brutalis loads to (M1.10 task 1):\n"
      << "# its report, then each row's host value as its float's bits and each\n"
      << "# cell's key, after part A wins. Written once; never regenerated or edited.\n";
    if (!e.refused.empty())
    {
        s << "refused " << e.refused << "\n";
        return s.str();
    }
    s << "report unknown=" << e.report.unknown << " missing=" << e.report.missing
      << " unknown_keys=" << e.report.unknownKeys << " newer=" << (e.report.newer ? 1 : 0)
      << " migrated=" << e.report.migrated << "\n";
    for (std::size_t r = 0; r < l.rows.size(); ++r)
    {
        s << "row " << l.rows[r].id << " " << hexOf(e.patch.rows[r]) << "\n";
    }
    for (std::size_t c = 0; c < l.cells.size(); ++c)
    {
        s << "cell " << l.cells[c].name << " " << l.cells[c].keys[static_cast<std::size_t>(e.patch.cells[c])] << "\n";
    }
    return s.str();
}

std::optional<Expected> parseExpectation(const std::string& text)
{
    const auto& l = presets::layout();
    Expected e;
    e.patch = io::presetDefaults(l);
    std::vector<std::uint8_t> rowsSeen(l.rows.size(), 0);
    std::vector<std::uint8_t> cellsSeen(l.cells.size(), 0);
    bool reported = false;
    std::istringstream in{text};
    std::string line;
    while (std::getline(in, line))
    {
        if (line.empty() || line.front() == '#')
        {
            continue;
        }
        std::istringstream fields{line};
        std::string kind;
        fields >> kind;
        if (kind == "refused")
        {
            std::getline(fields >> std::ws, e.refused);
            return e;
        }
        if (kind == "report")
        {
            std::string field;
            std::map<std::string, long, std::less<>> values;
            while (fields >> field)
            {
                const auto eq = field.find('=');
                values[field.substr(0, eq)] = std::stol(field.substr(eq + 1));
            }
            e.report.unknown = static_cast<std::size_t>(values["unknown"]);
            e.report.missing = static_cast<std::size_t>(values["missing"]);
            e.report.unknownKeys = static_cast<std::size_t>(values["unknown_keys"]);
            e.report.newer = values["newer"] != 0;
            e.report.migrated = static_cast<int>(values["migrated"]);
            reported = true;
            continue;
        }
        std::string name;
        std::string value;
        fields >> name >> value;
        if (kind == "row")
        {
            const auto r = brutalis::rowIndex(name);
            if (!r.has_value())
            {
                return std::nullopt;
            }
            e.patch.rows[r.value_or(0)] =
                std::bit_cast<float>(static_cast<std::uint32_t>(std::stoul(value, nullptr, 16)));
            rowsSeen[r.value_or(0)] = 1;
            continue;
        }
        if (kind == "cell")
        {
            const auto cell =
                std::ranges::find_if(l.cells, [&name](const io::PresetCell& c) { return c.name == name; });
            if (cell == l.cells.end())
            {
                return std::nullopt;
            }
            const auto key = std::ranges::find(cell->keys, value);
            if (key == cell->keys.end())
            {
                return std::nullopt;
            }
            const auto c = static_cast<std::size_t>(std::distance(l.cells.begin(), cell));
            e.patch.cells[c] = static_cast<float>(std::distance(cell->keys.begin(), key));
            cellsSeen[c] = 1;
            continue;
        }
        return std::nullopt;
    }
    const bool complete = std::ranges::all_of(rowsSeen, [](std::uint8_t s) { return s != 0; }) &&
                          std::ranges::all_of(cellsSeen, [](std::uint8_t s) { return s != 0; });
    if (!reported || !complete)
    {
        return std::nullopt;
    }
    return e;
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

bool sameReport(const io::PresetReport& a, const io::PresetReport& b)
{
    return a.unknown == b.unknown && a.missing == b.missing && a.unknownKeys == b.unknownKeys && a.newer == b.newer &&
           a.migrated == b.migrated;
}

// ---------------------------------------------------------------------------
// The cases as first written.

io::PresetMetadata metaOf(std::string_view name)
{
    return io::PresetMetadata{
        .name = "Corpus " + std::string{name},
        .author = "Anoesis Audio",
        .category = "Test",
        .comment = "M1.10 task 1's corpus: \"quoted\", <marked> & accented: é",
        .build = brutalis::info::version,
    };
}

io::Patch randomOf(std::uint64_t k, bool link)
{
    auto p = pr::randomPatch(pp::layout(), k);
    p.cells[brutalis::linkCell] = link ? 1.0f : 0.0f;
    return p;
}

/// File f of the entries' cases: every menu of names and every cell takes
/// entry (f * members + member) % entries, so that ten files hold every
/// entry of every menu.
io::Patch entriesOf(std::size_t f)
{
    const auto& l = presets::layout();
    auto p = io::presetDefaults(l);
    std::map<std::vector<std::string>, std::size_t> members;
    for (std::size_t r = 0; r < l.rows.size(); ++r)
    {
        if (!l.rowKeys[r].empty())
        {
            ++members[l.rowKeys[r]];
        }
    }
    std::map<std::vector<std::string>, std::size_t> member;
    for (std::size_t r = 0; r < l.rows.size(); ++r)
    {
        const auto& keys = l.rowKeys[r];
        if (keys.empty())
        {
            continue;
        }
        const auto entry = ((f * members[keys]) + member[keys]++) % keys.size();
        p.rows[r] = io::normalise(l.rows[r], static_cast<float>(entry));
    }
    std::map<std::vector<std::string>, std::size_t> cellMembers;
    for (const auto& c : l.cells)
    {
        ++cellMembers[c.keys];
    }
    std::map<std::vector<std::string>, std::size_t> cellMember;
    for (std::size_t c = 0; c < l.cells.size(); ++c)
    {
        const auto& keys = l.cells[c].keys;
        p.cells[c] = static_cast<float>(((f * cellMembers[keys]) + cellMember[keys]++) % keys.size());
    }
    return p;
}

std::string encoded(std::string_view name, const io::Patch& patch)
{
    io::Preset p;
    p.meta = metaOf(name);
    p.patch = patch;
    return io::encodePreset(presets::layout(), p);
}

io::SessionState documentOf(std::string_view name, const io::Patch& patch)
{
    io::Preset p;
    p.meta = metaOf(name);
    p.patch = patch;
    return io::presetDocument(presets::layout(), p);
}

io::SessionEntry* entryIn(io::SessionState& doc, std::string_view section, std::string_view name)
{
    for (auto& s : doc.sections)
    {
        for (auto& e : s.entries)
        {
            if (s.name == section && e.name == name)
            {
                return &e;
            }
        }
    }
    return nullptr;
}

io::SessionSection* sectionIn(io::SessionState& doc, std::string_view section)
{
    const auto s = std::ranges::find_if(doc.sections, [section](const auto& x) { return x.name == section; });
    return s == doc.sections.end() ? nullptr : &*s;
}

std::size_t row(std::string_view id)
{
    return brutalis::rowIndex(id).value_or(0);
}

std::size_t cell(std::string_view name)
{
    const auto& cells = presets::layout().cells;
    return static_cast<std::size_t>(
        std::distance(cells.begin(), std::ranges::find_if(cells, [name](const auto& c) { return c.name == name; })));
}

/// A file that loads to `patch`, nothing to report.
Expected loadsTo(const io::Patch& patch)
{
    Expected e;
    e.patch = patch;
    return e;
}

struct Case
{
    std::string text;
    Expected expected;
};

/// The case as first written, and what it must load to, built without the
/// loader.
Case build(std::string_view name)
{
    namespace n = io::preset_names;
    const auto& l = presets::layout();
    const auto plain = [&](const io::Patch& patch)
    {
        return Case{.text = encoded(name, patch), .expected = loadsTo(patch)};
    };
    const auto refused = [&](std::string text, std::string why)
    {
        Case c{.text = std::move(text), .expected = {}};
        c.expected.refused = std::move(why);
        return c;
    };
    if (name == "init")
    {
        const lk::Instance fresh{1, 64};
        return plain(fresh.processor->patch());
    }
    if (name.starts_with("random-"))
    {
        return plain(randomOf(std::stoull(std::string{name.substr(7)}), false));
    }
    if (name.starts_with("entries-"))
    {
        return plain(entriesOf(std::stoul(std::string{name.substr(8)}) - 1));
    }
    if (name == "link-on-a-wins")
    {
        auto patch = randomOf(5, true);
        for (const auto& [a, b] : brutalis::ampEnvelopePairs())
        {
            patch.rows[b] = patch.rows[a] >= 0.5f ? 0.125f : 0.875f;
        }
        Case c{.text = encoded(name, patch), .expected = {}};
        c.expected.patch = patch;
        for (const auto& [a, b] : brutalis::ampEnvelopePairs())
        {
            c.expected.patch.rows[b] = patch.rows[a];
        }
        return c;
    }
    const auto patch = randomOf(6, false);
    auto doc = documentOf(name, patch);
    const auto write = [&doc, &l]
    {
        return io::writePresetDocument(doc, l.root);
    };
    if (name == "unknown-names")
    {
        sectionIn(doc, n::rows)->addText("osc.a1.future_knob", "0.5");
        sectionIn(doc, n::menus)->addText("mod.future_menu", "none");
        sectionIn(doc, n::meta)->addText("rating", "5");
        doc.add("future_section").addText("anything", "at all");
        Case c{.text = write(), .expected = loadsTo(patch)};
        c.expected.report.unknown = 4;
        return c;
    }
    if (name == "missing-rows")
    {
        std::erase_if(sectionIn(doc, n::rows)->entries,
                      [](const auto& e) { return e.name == "filter.a.cutoff" || e.name == "osc.a1.wave"; });
        Case c{.text = write(), .expected = loadsTo(patch)};
        const auto init = io::presetDefaults(l);
        for (const auto* id : {"filter.a.cutoff", "osc.a1.wave"})
        {
            c.expected.patch.rows[row(id)] = init.rows[row(id)];
        }
        c.expected.report.missing = 2;
        return c;
    }
    if (name == "unknown-keys")
    {
        entryIn(doc, n::rows, "osc.a1.wave")->text = "wavetable";
        entryIn(doc, n::menus, "mod.lfo_1.destination_1")->text = "future.destination";
        entryIn(doc, n::menus, "amp_env.link")->text = "maybe";
        Case c{.text = write(), .expected = loadsTo(patch)};
        c.expected.patch.rows[row("osc.a1.wave")] = io::presetDefaults(l).rows[row("osc.a1.wave")];
        c.expected.patch.cells[cell("mod.lfo_1.destination_1")] = 0.0f;
        c.expected.patch.cells[cell("amp_env.link")] = 0.0f;
        c.expected.report.unknownKeys = 3;
        return c;
    }
    if (name == "newer-format")
    {
        doc.version = 2;
        Case c{.text = write(), .expected = loadsTo(patch)};
        c.expected.report.newer = true;
        return c;
    }
    if (name == "out-of-range")
    {
        entryIn(doc, n::rows, "filter.a.cutoff")->text = "1.5";
        entryIn(doc, n::rows, "filter.a.resonance")->text = "-0.25";
        entryIn(doc, n::rows, "voice.polyphony")->text = "7";
        Case c{.text = write(), .expected = loadsTo(patch)};
        c.expected.patch.rows[row("filter.a.cutoff")] = 1.0f;
        c.expected.patch.rows[row("filter.a.resonance")] = 0.0f;
        c.expected.patch.rows[row("voice.polyphony")] = 1.0f;
        return c;
    }
    if (name == "refused-bad-value")
    {
        entryIn(doc, n::rows, "filter.a.cutoff")->text = "abc";
        return refused(write(), "a bad value: filter.a.cutoff");
    }
    if (name == "refused-row-twice")
    {
        // JUCE's writer keeps one of two attributes with a name: the file is
        // edited as a person would, the line repeated.
        auto text = encoded(name, patch);
        const auto at = text.find("filter.a.cutoff=");
        const auto end = text.find('\n', at);
        text.insert(end + 1, text.substr(text.rfind('\n', at) + 1, end - text.rfind('\n', at)));
        return refused(text, "a row twice: filter.a.cutoff");
    }
    if (name == "refused-menu-twice")
    {
        auto text = encoded(name, patch);
        const auto at = text.find("mod.lfo_1.destination_1=");
        const auto end = text.find('\n', at);
        text.insert(end + 1, text.substr(text.rfind('\n', at) + 1, end - text.rfind('\n', at)));
        return refused(text, "a menu twice: mod.lfo_1.destination_1");
    }
    if (name == "refused-no-format")
    {
        doc.version = 0;
        return refused(write(), "no format version");
    }
    if (name == "refused-cut")
    {
        const auto text = encoded(name, patch);
        return refused(text.substr(0, text.size() / 2), "not a preset");
    }
    FAIL_CHECK("no such case: " << name);
    return {};
}

void checkLoad(std::string_view name, const std::string& text, const Expected& e)
{
    CAPTURE(name);
    const auto loaded = io::decodePreset(presets::layout(), bytesOf(text), presets::migrations());
    if (!e.refused.empty())
    {
        CHECK_FALSE(loaded.preset.has_value());
        CHECK(loaded.report.error == e.refused);
        return;
    }
    REQUIRE(loaded.preset.has_value());
    CHECK(loaded.report.error.empty());
    CHECK(sameReport(loaded.report, e.report));
    CHECK(sameBits(presets::partAWins(loaded.preset.value_or(io::Preset{}).patch), e.patch));
}

/// checkLoad() as one answer, for the writer: nothing is written unless true.
bool loadsAs(const std::string& text, const Expected& e)
{
    const auto loaded = io::decodePreset(presets::layout(), bytesOf(text), presets::migrations());
    if (!e.refused.empty())
    {
        return !loaded.preset.has_value() && loaded.report.error == e.refused;
    }
    return loaded.preset.has_value() && loaded.report.error.empty() && sameReport(loaded.report, e.report) &&
           sameBits(presets::partAWins(loaded.preset.value_or(io::Preset{}).patch), e.patch);
}

} // namespace

TEST_CASE("Brutalis presets: every file of the format 1 corpus loads to its patch, to the bit",
          "[plugin][preset-file][preset-corpus]")
{
    const auto folder = corpusFolder();
    std::size_t files = 0;
    for (const auto& entry : fs::directory_iterator{folder})
    {
        files += entry.path().extension() == presets::extension ? 1U : 0U;
    }
    // A case is never removed; a new one is added to formatOneCases.
    CHECK(files == formatOneCases.size());
    const lk::Instance inst{11, 64};
    for (const auto name : formatOneCases)
    {
        CAPTURE(name);
        const auto text = readFile(folder / (std::string{name} + std::string{presets::extension}));
        const auto expectation = readFile(folder / (std::string{name} + ".expected"));
        REQUIRE(text.has_value());
        REQUIRE(expectation.has_value());
        const auto expected = parseExpectation(expectation.value_or(""));
        REQUIRE(expected.has_value());
        const auto& e = expected.value_or(Expected{});
        checkLoad(name, text.value_or(""), e);

        // Through the processor: what a load sets, or nothing.
        auto& p = *inst.processor;
        const auto before = p.patch();
        const auto loaded = p.loadPreset(bytesOf(text.value_or("")));
        juce::AudioBuffer<float> buffer{2, 64};
        juce::MidiBuffer midi;
        p.processBlock(buffer, midi);
        CHECK(loaded.preset.has_value() == e.refused.empty());
        CHECK(sameBits(p.patch(), e.refused.empty() ? e.patch : before));
    }
}

TEST_CASE("Brutalis presets: writes the corpus files that are missing, never one that exists",
          "[.][preset-corpus-write]")
{
    const auto folder = corpusFolder();
    fs::create_directories(folder);
    for (const auto name : formatOneCases)
    {
        CAPTURE(name);
        const auto file = folder / (std::string{name} + std::string{presets::extension});
        const auto expectation = folder / (std::string{name} + ".expected");
        if (fs::exists(file) || fs::exists(expectation))
        {
            continue;
        }
        const auto c = build(name);
        // The loader agrees with the expectation built without it, and the
        // expectation reads back as itself.
        REQUIRE(loadsAs(c.text, c.expected));
        const auto written = expectationText(name, c.expected);
        const auto parsed = parseExpectation(written);
        REQUIRE(parsed.has_value());
        REQUIRE(loadsAs(c.text, parsed.value_or(Expected{})));
        REQUIRE(parsed.value_or(Expected{}).refused == c.expected.refused);
        std::ofstream{file, std::ios::binary} << c.text;
        std::ofstream{expectation, std::ios::binary} << written;
    }
}
