// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The bank corpus (M1.10 task 2, stage 2; docs/interop/banks.md#as-built):
// bank files of every bank format in tests/golden/banks/format-<n>/, each
// with what it must load to: the report, the bank's metadata and sub-bank
// names, and every slot it holds, each row's host value to the bit. The
// files hold a few slots each (a missing slot is the init preset), so the
// corpus stays small. Compatibility is permanent: every later build loads
// them the same. A file and its expectation are written once, by the hidden
// [.bank-corpus-write] test, which writes only what is missing: never
// regenerated, never edited.

#include "bank_layout.hpp"
#include "plugin_processor.hpp"
#include "preset_layout.hpp"

#include <anoesis/test/golden.hpp>
#include <anoesis/test/uniform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{

namespace io = anoesis::interop;
namespace banks = brutalis::banks;
namespace presets = brutalis::presets;
namespace fs = std::filesystem;

/// Every file of format 1, by name. A case is never removed or renamed.
constexpr std::array<std::string_view, 9> formatOneCases{
    "two-presets",  "every-sub-bank", "preset-refused",    "slot-twice",         "unknown-elements",
    "newer-format", "refused-cut",    "refused-no-format", "refused-other-root",
};

fs::path corpusFolder()
{
    return anoesis::test::defaultGoldenDirectory() / "banks" / "format-1";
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

std::string hexOf(float v)
{
    std::ostringstream s;
    s << std::hex << std::setw(8) << std::setfill('0') << std::bit_cast<std::uint32_t>(v);
    return s.str();
}

io::Preset randomPreset(std::uint64_t seed, std::string name)
{
    std::mt19937_64 random{seed};
    const anoesis::test::UniformReal<float> unit{.a = 0.0f, .b = 1.0f};
    const auto& layout = presets::layout();
    io::Preset p;
    p.meta = io::PresetMetadata{
        .name = std::move(name),
        .author = "Anoesis Audio",
        .category = "Test",
        .comment = "corpus",
        .build = "0.1.0",
    };
    p.patch = io::presetDefaults(layout);
    for (auto& v : p.patch.rows)
    {
        v = unit(random);
    }
    for (std::size_t c = 0; c + 1 < layout.cells.size(); ++c)
    {
        p.patch.cells[c] = static_cast<float>(random() % layout.cells[c].keys.size());
    }
    return p;
}

std::string textOf(const io::SessionSection& section)
{
    juce::XmlElement::TextFormat format;
    format.lineWrapLength = 0;
    format.newLineChars = "\n";
    return io::sectionElement(section)->toString(format).toStdString();
}

io::SessionEntry* entryOf(io::SessionSection& s, std::string_view name)
{
    const auto it = std::ranges::find(s.entries, name, &io::SessionEntry::name);
    return it == s.entries.end() ? nullptr : &*it;
}

/// A case's file.
std::string build(std::string_view name)
{
    auto bank = io::initBank(banks::layout(), presets::layout(), "Corpus " + std::string{name});
    bank.author = "Anoesis Audio";
    bank.comment = "M1.10 task 2's corpus";
    std::vector<std::uint8_t> only(banks::slots, 0);
    const auto hold = [&](std::size_t slot, std::uint64_t seed)
    {
        bank.presets[slot] = randomPreset(seed, "Slot " + std::to_string(slot + 1));
        only[slot] = 1;
    };
    if (name == "every-sub-bank")
    {
        bank.subBankNames = {"Leads", "Pads & Keys", "Bässe <low>", "\"FX\""};
        for (const std::size_t s : {0U, 129U, 258U, 511U})
        {
            hold(s, 100 + s);
        }
        return io::encodeBank(banks::layout(), presets::layout(), bank);
    }
    bank.subBankNames = {"One", "", "", ""};
    hold(0, 1);
    hold(136, 2);
    if (name == "two-presets")
    {
        return textOf(io::bankSection(banks::layout(), presets::layout(), bank, only));
    }
    hold(72, 3);
    hold(73, 4);
    auto section = io::bankSection(banks::layout(), presets::layout(), bank, only);
    auto& first = section.children.at(1);
    if (name == "preset-refused")
    {
        // Slot 73's cutoff isn't a number.
        auto& rows = first.children.at(1).children.at(1);
        entryOf(rows, "filter.a.cutoff")->text = "abc";
        return textOf(section);
    }
    if (name == "slot-twice")
    {
        // Slot 74's element again, as slot 73: the first kept.
        auto twice = first.children.at(2);
        entryOf(twice, io::bank_names::slot)->text = "73";
        first.children.push_back(twice);
        return textOf(section);
    }
    if (name == "unknown-elements")
    {
        section.addChild("future_part").addText("x", "1");
        first.addChild("future_note");
        auto past = first.children.at(0);
        entryOf(past, io::bank_names::slot)->text = "129";
        first.children.push_back(past);
        return textOf(section);
    }
    if (name == "newer-format")
    {
        entryOf(section, io::preset_names::format)->text = "2";
        entryOf(first.children.at(0), io::preset_names::format)->text = "7";
        return textOf(section);
    }
    const auto text = textOf(section);
    if (name == "refused-cut")
    {
        return text.substr(0, text.size() / 2);
    }
    if (name == "refused-no-format")
    {
        section.entries.clear();
        return textOf(section);
    }
    if (name == "refused-other-root")
    {
        section.name = "another_bank";
        return textOf(section);
    }
    FAIL_CHECK("no such case: " << name);
    return {};
}

/// What a bank file loads to, as text.
std::string loadedText(std::string_view name, const io::BankLoad& loaded)
{
    const auto& layout = presets::layout();
    std::ostringstream s;
    s << "# What tests/golden/banks/format-1/" << name << ".brutalisbank loads to (M1.10 task 2):\n"
      << "# its report, the bank's metadata and sub-bank names, then each slot it held\n"
      << "# that loaded: its name, its rows' host values as their floats' bits, its\n"
      << "# cells' keys. Written once; never regenerated or edited.\n";
    if (!loaded.bank.has_value())
    {
        s << "refused " << loaded.error << "\n";
        return s.str();
    }
    const auto& b = loaded.bank.value_or(io::Bank{});
    s << "report missing=" << loaded.missing << " unknown=" << loaded.unknown << " newer=" << (loaded.newer ? 1 : 0)
      << " newer_presets=" << loaded.newerPresets << " refused=";
    for (const auto r : loaded.refusedSlots)
    {
        s << (r + 1) << ",";
    }
    s << "\n";
    s << "bank name=" << b.name << "\nbank author=" << b.author << "\nbank comment=" << b.comment << "\n";
    for (std::size_t k = 0; k < b.subBankNames.size(); ++k)
    {
        s << "sub_bank " << (k + 1) << " " << b.subBankNames[k] << "\n";
    }
    for (std::size_t slot = 0; slot < b.presets.size(); ++slot)
    {
        if (loaded.held[slot] == 0 || std::ranges::find(loaded.refusedSlots, slot) != loaded.refusedSlots.end())
        {
            continue;
        }
        const auto& p = b.presets[slot];
        s << "slot " << (slot + 1) << " " << p.meta.name << "|" << p.meta.author << "|" << p.meta.category << "|"
          << p.meta.comment << "|" << p.meta.build << "\nrows";
        for (const auto v : p.patch.rows)
        {
            s << " " << hexOf(v);
        }
        s << "\ncells";
        for (std::size_t c = 0; c < layout.cells.size(); ++c)
        {
            s << " " << layout.cells[c].keys[static_cast<std::size_t>(p.patch.cells[c])];
        }
        s << "\n";
    }
    return s.str();
}

io::BankLoad decode(const std::string& text)
{
    return io::decodeBank(banks::layout(), presets::layout(), {text.data(), text.size()}, presets::migrations());
}

} // namespace

TEST_CASE("Brutalis banks: every file of the format 1 corpus loads to its bank, to the bit",
          "[plugin][bank][bank-corpus]")
{
    const auto folder = corpusFolder();
    std::size_t files = 0;
    for (const auto& entry : fs::directory_iterator{folder})
    {
        files += entry.path().extension() == banks::extension ? 1U : 0U;
    }
    // A case is never removed; a new one is added to formatOneCases.
    CHECK(files == formatOneCases.size());
    for (const auto name : formatOneCases)
    {
        CAPTURE(name);
        const auto text = readFile(folder / (std::string{name} + std::string{banks::extension}));
        const auto expected = readFile(folder / (std::string{name} + ".expected"));
        REQUIRE(text.has_value());
        REQUIRE(expected.has_value());
        CHECK(loadedText(name, decode(text.value_or(""))) == expected.value_or(""));
    }
}

TEST_CASE("Brutalis banks: writes the corpus files that are missing, never one that exists", "[.][bank-corpus-write]")
{
    const auto folder = corpusFolder();
    fs::create_directories(folder);
    for (const auto name : formatOneCases)
    {
        CAPTURE(name);
        const auto file = folder / (std::string{name} + std::string{banks::extension});
        const auto expectation = folder / (std::string{name} + ".expected");
        if (fs::exists(file) || fs::exists(expectation))
        {
            continue;
        }
        const auto text = build(name);
        const auto loaded = decode(text);
        // Each case is what its name says: "refused-" the whole bank.
        if (name.starts_with("refused"))
        {
            REQUIRE_FALSE(loaded.bank.has_value());
        }
        else
        {
            REQUIRE(loaded.bank.has_value());
        }
        std::ofstream{file, std::ios::binary} << text;
        std::ofstream{expectation, std::ios::binary} << loadedText(name, loaded);
    }
}
