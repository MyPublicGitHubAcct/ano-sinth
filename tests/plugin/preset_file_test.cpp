// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Brutalis's preset file as decided (M1.10 task 1, stage 2;
// docs/interop/preset-format.md#as-built): libs/interop's codec on
// Brutalis's layout, the processor's savePreset() and loadPreset(), the
// AmpEnv link's rule, and the format's tracked names. The prototype
// (tests/plugin/preset_file_candidates.hpp) at the decided settings is the
// oracle: the same files byte for byte, the same patches.

#include "preset_file_candidates.hpp"

#include "amp_link.hpp"
#include "brutalis_info.hpp"
#include "lock_candidates.hpp"
#include "locking.hpp"
#include "menu_keys.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"
#include "preset_layout.hpp"
#include "session_layout.hpp"

#include <anoesis/test/golden.hpp>
#include <anoesis/test/uniform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <random>
#include <set>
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
/// Volume and the mixes at their defaults, the link off.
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

io::PresetMetadata meta(std::string name)
{
    return io::PresetMetadata{
        .name = std::move(name),
        .author = "Tests",
        .category = "Pad",
        .comment = "a comment",
        .build = brutalis::info::version,
    };
}

pr::Preset prototypeOf(const io::PresetMetadata& m, const io::Patch& patch)
{
    pr::Preset p;
    p.meta = pr::Metadata{
        .name = m.name,
        .author = m.author,
        .category = m.category,
        .comment = m.comment,
        .build = m.build,
    };
    p.patch = patch;
    return p;
}

io::Preset preset(io::PresetMetadata m, io::Patch patch)
{
    io::Preset p;
    p.meta = std::move(m);
    p.patch = std::move(patch);
    return p;
}

} // namespace

TEST_CASE("Brutalis presets: the layout: every row, the 18 menus of names by key, the 21 cells",
          "[plugin][preset-file]")
{
    const auto& l = presets::layout();
    const auto& rows = brutalis::parameterTable().rows;
    CHECK(l.root == presets::root);
    CHECK(l.format == presets::format);
    REQUIRE(l.rows.size() == rows.size());
    REQUIRE(l.rowKeys.size() == rows.size());
    std::size_t keyed = 0;
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        CAPTURE(rows[r].id);
        CHECK(l.rows[r].id == rows[r].id);
        const auto keys = brutalis::menus::menuRowKeys(rows[r].labels);
        CHECK(std::ranges::equal(l.rowKeys[r], keys));
        keyed += keys.empty() ? 0U : 1U;
    }
    CHECK(keyed == 18);
    REQUIRE(l.cells.size() == brutalis::patchCells);
    for (std::size_t c = 0; c < l.cells.size(); ++c)
    {
        CHECK(l.cells[c].name == brutalis::cellName(c));
    }
    CHECK(l.cells[0].keys.size() == brutalis::menus::destinationKeys.size());
    CHECK(l.cells[brutalis::destinationMenus].keys.size() == brutalis::menus::sourceKeys.size());
    CHECK(l.cells[brutalis::linkCell].keys == std::vector<std::string>{"off", "on"});
    CHECK(presets::migrations().empty());
}

TEST_CASE("Brutalis presets: the layout and its files are the prototype's, byte for byte", "[plugin][preset-file]")
{
    const auto& l = presets::layout();
    const auto& proto = pp::layout();
    CHECK(l.rowKeys == proto.rowKeys);
    REQUIRE(l.cells.size() == proto.cells.size());
    for (std::size_t c = 0; c < l.cells.size(); ++c)
    {
        CHECK(l.cells[c].name == proto.cells[c].name);
        CHECK(l.cells[c].keys == proto.cells[c].keys);
    }
    for (std::uint64_t k = 1; k <= 20; ++k)
    {
        const auto m = meta("Random " + std::to_string(k));
        const auto patch = pr::randomPatch(proto, k);
        const auto text = io::encodePreset(l, preset(m, patch));
        CHECK(text == pr::encode(proto, prototypeOf(m, patch), pr::Settings{}));
        const auto loaded = io::decodePreset(l, bytesOf(text), presets::migrations());
        REQUIRE(loaded.preset.has_value());
        CHECK(sameBits(loaded.preset.value_or(io::Preset{}).patch, patch));
        CHECK(loaded.report.unknown == 0);
        CHECK(loaded.report.missing == 0);
        CHECK(loaded.report.unknownKeys == 0);
    }
}

TEST_CASE("Brutalis presets: a preset saved and loaded into another instance plays as the original, to the bit",
          "[plugin][preset-file]")
{
    const lk::Instance original{seed, block};
    const lk::Instance copy{seed, block};
    original.processor->load(playable(5));
    (void)render(*original.processor, 1, false);
    auto m = meta("Played");
    m.build = "anything";
    const auto text = original.processor->savePreset(m);
    // This build's version, whatever the caller says.
    CHECK(text.find(std::string{"build=\""} + brutalis::info::version + "\"") != std::string::npos);
    m.build = brutalis::info::version;
    CHECK(text == io::encodePreset(presets::layout(), preset(m, original.processor->patch())));

    const auto loaded = copy.processor->loadPreset(bytesOf(text));
    REQUIRE(loaded.preset.has_value());
    CHECK(loaded.preset.value_or(io::Preset{}).meta.name == "Played");
    CHECK(loaded.report.error.empty());
    const lk::Instance reference{seed, block};
    reference.processor->load(original.processor->patch());
    const auto a = render(*reference.processor, 200, true);
    const auto b = render(*copy.processor, 200, true);
    CHECK(sameBits(copy.processor->patch(), original.processor->patch()));
    CHECK(a == b);
    CHECK(std::ranges::any_of(a, [](float v) { return v > 0.01f; }));
    CHECK(copy.processor->loadsByAudio() + copy.processor->loadsByTimer() == 1);
}

TEST_CASE("Brutalis presets: with the link on and A != B, part A's amp envelope wins", "[plugin][preset-file]")
{
    auto patch = playable(8);
    patch.cells[brutalis::linkCell] = 1.0f;
    const auto pairs = brutalis::ampEnvelopePairs();
    REQUIRE(pairs.size() == 4);
    for (const auto& [a, b] : pairs)
    {
        patch.rows[b] = patch.rows[a] >= 0.5f ? 0.1f : 0.9f;
    }
    const auto won = presets::partAWins(patch);
    for (const auto& [a, b] : pairs)
    {
        CHECK(std::bit_cast<std::uint32_t>(won.rows[b]) == std::bit_cast<std::uint32_t>(patch.rows[a]));
        CHECK(std::bit_cast<std::uint32_t>(won.rows[a]) == std::bit_cast<std::uint32_t>(patch.rows[a]));
    }
    CHECK(sameBits(won, pp::applyLinkRule(patch, pp::LinkRule::partAWins)));
    // The link off: the patch as stored.
    auto off = patch;
    off.cells[brutalis::linkCell] = 0.0f;
    CHECK(sameBits(presets::partAWins(off), off));

    const lk::Instance inst{seed, block};
    const auto text = io::encodePreset(presets::layout(), preset(meta("Linked"), patch));
    REQUIRE(inst.processor->loadPreset(bytesOf(text)).preset.has_value());
    (void)render(*inst.processor, 1, false);
    CHECK(inst.processor->ampLink());
    CHECK(sameBits(inst.processor->patch(), won));
}

TEST_CASE("Brutalis presets: a load leaves the interface, the settings, the locks and the seed alone",
          "[plugin][preset-file]")
{
    const lk::Instance inst{seed, block};
    auto& p = *inst.processor;
    p.setSolo(true);
    p.selectPart(1);
    p.showStepPage(1);
    const auto cutoff = brutalis::rowIndex("filter.a.cutoff").value_or(0);
    auto locks = p.locks();
    locks.setRow(cutoff, true);
    p.setLocks(locks);
    const auto settings = p.settings();
    const auto before = p.patch();
    const auto text = io::encodePreset(presets::layout(), preset(meta("Other"), playable(3)));
    REQUIRE(p.loadPreset(bytesOf(text)).preset.has_value());
    (void)render(p, 1, false);
    CHECK(p.solo());
    CHECK(p.selectedPart() == 1);
    CHECK(p.stepPage() == 1);
    CHECK(p.seed() == seed);
    CHECK(p.settings().driftCents >= settings.driftCents);
    CHECK(p.settings().driftCents <= settings.driftCents);
    CHECK(p.locks().text() == locks.text());
    CHECK(std::bit_cast<std::uint32_t>(p.patch().rows[cutoff]) == std::bit_cast<std::uint32_t>(before.rows[cutoff]));
    const auto expected = playable(3);
    CHECK(std::bit_cast<std::uint32_t>(p.patch().rows[0]) == std::bit_cast<std::uint32_t>(expected.rows[0]));
}

TEST_CASE("Brutalis presets: a refused file changes nothing and says why; a mutated one never loads in part",
          "[plugin][preset-file]")
{
    const lk::Instance inst{seed, block};
    auto& p = *inst.processor;
    p.load(playable(6));
    (void)render(p, 1, false);
    const auto start = p.patch();
    for (const auto& [bytes, why] : std::vector<std::pair<std::string, std::string>>{
             {"", "empty"},
             {"<other/>", "not a preset"},
             {std::string(io::maxPresetBytes + 1, ' '), "too large"},
         })
    {
        const auto loaded = p.loadPreset(bytesOf(bytes));
        (void)render(p, 1, false);
        CHECK_FALSE(loaded.preset.has_value());
        CHECK(loaded.report.error == why);
        CHECK(sameBits(p.patch(), start));
    }
    CHECK(p.loadsByAudio() + p.loadsByTimer() == 1);

    const auto original = io::encodePreset(presets::layout(), preset(meta("Fuzzed"), playable(4)));
    REQUIRE_FALSE(original.empty());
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
        const auto loaded = p.loadPreset(bytesOf(bytes));
        (void)render(p, 1, false);
        if (!loaded.preset.has_value())
        {
            CHECK(sameBits(p.patch(), before));
            continue;
        }
        const auto& got = loaded.preset.value_or(io::Preset{}).patch;
        if (i % 2 != 0)
        {
            // A cut loads only if it took no more than the last newline.
            CHECK(sameBits(got, playable(4)));
        }
        CHECK(sameBits(p.patch(), presets::partAWins(got)));
    }
}

TEST_CASE("Brutalis presets: a preset's file name", "[plugin][preset-file]")
{
    CHECK(presets::fileName("Warm Pad") == "Warm Pad.brutalis");
    CHECK(presets::fileName("Bass: 303/Acid?") == "Bass 303Acid.brutalis");
    CHECK(presets::fileName("CON") == "_CON.brutalis");
    CHECK(presets::fileName("...") == "Preset.brutalis");
}

TEST_CASE("Brutalis presets: every name of the format is in the tracked list", "[plugin][preset-file]")
{
    std::ifstream file{anoesis::test::defaultGoldenDirectory() / "parameters" / "preset_names.txt"};
    REQUIRE(file.good());
    std::set<std::pair<std::string, std::string>> list;
    std::string line;
    while (std::getline(file, line))
    {
        if (line.empty() || line.front() == '#')
        {
            continue;
        }
        std::istringstream fields{line};
        std::pair<std::string, std::string> e;
        fields >> e.first >> e.second;
        CHECK(list.insert(e).second);
    }
    namespace n = io::preset_names;
    const std::set<std::pair<std::string, std::string>> names{
        {"root", std::string{presets::root}},  {"extension", std::string{presets::extension}},
        {"attribute", std::string{n::format}}, {"section", std::string{n::meta}},
        {"section", std::string{n::rows}},     {"section", std::string{n::menus}},
        {"meta", std::string{n::name}},        {"meta", std::string{n::author}},
        {"meta", std::string{n::category}},    {"meta", std::string{n::comment}},
        {"meta", std::string{n::build}},
    };
    // A new name: append "<kind> <name>" to tests/golden/parameters/preset_names.txt;
    // one removed or renamed: names are permanent once released.
    CHECK(list == names);
}
