// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Banks' candidates (M1.10 task 2, stage 1; docs/interop/banks.md) on the
// toy table of preset_candidates.hpp: each store round-trips a bank of 512
// to the bit; a broken preset inside a bank leaves the others loaded; a cut
// or mutated bank never loads a preset in part; the host's program list's
// mapping; browsing; files loaded into slots.

#include "bank_candidates.hpp"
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
#include <utility>
#include <vector>

namespace
{

namespace io = anoesis::interop;
namespace pr = anoesis::test::preset;
namespace bk = anoesis::test::bank;

constexpr std::string_view extension = ".brutalis";

io::PresetLayout toyLayout()
{
    const auto toy = pr::toyLayout(1);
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

bool sameBits(const io::Patch& a, const io::Patch& b)
{
    const auto same = [](float x, float y)
    {
        return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y);
    };
    return a.rows.size() == b.rows.size() && a.cells.size() == b.cells.size() &&
           std::ranges::equal(a.rows, b.rows, same) && std::ranges::equal(a.cells, b.cells, same);
}

bool sameStoredPreset(const io::Preset& a, const io::Preset& b)
{
    return sameBits(a.patch, b.patch) && a.meta.name == b.meta.name && a.meta.author == b.meta.author &&
           a.meta.category == b.meta.category && a.meta.comment == b.meta.comment && a.meta.build == b.meta.build;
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

/// A bank of 512 random toy presets, named "Toy <slot>".
bk::Bank randomBank(std::uint64_t seed)
{
    const auto toy = pr::toyLayout(1);
    bk::Bank b;
    b.name = "Bank " + std::to_string(seed);
    b.author = "Tests";
    b.comment = "two\nlines & <marks> é";
    b.subBankNames = {"Leads", "Pads & Keys", "", "Ünïcode"};
    b.presets.reserve(bk::slots);
    for (std::size_t s = 0; s < bk::slots; ++s)
    {
        io::Preset p;
        p.meta = io::PresetMetadata{
            .name = "Toy " + std::to_string(s),
            .author = "Tests",
            .category = "Lead",
            .comment = "",
            .build = "0.1.0",
        };
        p.patch = pr::randomPatch(toy, (seed * 1000) + s);
        b.presets.push_back(std::move(p));
    }
    return b;
}

std::span<const char> bytesOf(const std::string& s)
{
    return {s.data(), s.size()};
}

std::span<const char> bytesOf(const juce::MemoryBlock& m)
{
    return {static_cast<const char*>(m.getData()), m.getSize()};
}

void checkWholeBank(const bk::BankLoad& loaded, const bk::Bank& original)
{
    REQUIRE(loaded.bank.has_value());
    const auto& b = loaded.bank.value_or(bk::Bank{});
    CHECK(loaded.refusedSlots.empty());
    CHECK(loaded.missing == 0);
    CHECK(loaded.unknown == 0);
    CHECK(b.name == original.name);
    CHECK(b.author == original.author);
    CHECK(b.comment == original.comment);
    CHECK(b.subBankNames == original.subBankNames);
    REQUIRE(b.presets.size() == bk::slots);
    std::size_t same = 0;
    for (std::size_t s = 0; s < bk::slots; ++s)
    {
        same += sameStoredPreset(b.presets[s], original.presets[s]) ? 1U : 0U;
    }
    CHECK(same == bk::slots);
}

/// A preset's document with row `id`'s value replaced by `value`.
std::string withRowValue(const std::string& text, const std::string& id, const std::string& value)
{
    const auto at = text.find(id + "=\"");
    REQUIRE(at != std::string::npos);
    const auto start = at + id.size() + 2;
    const auto end = text.find('"', start);
    return text.substr(0, start) + value + text.substr(end);
}

juce::File freshFolder(std::string_view name)
{
    auto dir = juce::File::createTempFile(juce::String{name.data(), name.size()});
    (void)dir.deleteRecursively();
    return dir;
}

} // namespace

TEST_CASE("banks: every store round-trips a bank of 512 to the bit", "[interop][bank]")
{
    const auto layout = toyLayout();
    const auto bank = randomBank(1);

    SECTION("inline")
    {
        checkWholeBank(bk::decodeInline(layout, bytesOf(bk::encodeInline(layout, bank))), bank);
    }
    SECTION("archive")
    {
        checkWholeBank(bk::decodeArchive(layout, bytesOf(bk::encodeArchive(layout, bank, extension))), bank);
    }
    SECTION("folder")
    {
        const auto dir = freshFolder("bank-roundtrip");
        REQUIRE(bk::writeFolder(layout, bank, dir, extension));
        const auto loaded = bk::readFolder(layout, dir, extension);
        // A folder's name is the bank's when bank.xml is lost; here it holds it.
        checkWholeBank(loaded, bank);
        CHECK_FALSE(bk::writeFolder(layout, bank, dir, extension)); // never into a folder with files
        (void)dir.deleteRecursively();
    }
}

TEST_CASE("banks: the same bank is the same bytes", "[interop][bank]")
{
    const auto layout = toyLayout();
    const auto bank = randomBank(2);
    CHECK(bk::encodeInline(layout, bank) == bk::encodeInline(layout, bank));
    CHECK(bk::encodeArchive(layout, bank, extension) == bk::encodeArchive(layout, bank, extension));
}

TEST_CASE("banks: a broken preset inside a bank leaves the others loaded", "[interop][bank]")
{
    const auto layout = toyLayout();
    const auto bank = randomBank(3);
    const std::size_t broken = 200; // sub-bank 2, slot 73
    const std::string row = layout.rows.front().id;

    const auto checkOne = [&](const bk::BankLoad& loaded)
    {
        REQUIRE(loaded.bank.has_value());
        REQUIRE(loaded.refusedSlots.size() == 1);
        CHECK(loaded.refusedSlots.front() == broken);
        const auto& b = loaded.bank.value_or(bk::Bank{});
        CHECK(b.presets[broken].meta.name == "Init");
        CHECK(sameBits(b.presets[broken].patch, io::presetDefaults(layout)));
        std::size_t same = 0;
        for (std::size_t s = 0; s < bk::slots; ++s)
        {
            same += (s != broken && sameStoredPreset(b.presets[s], bank.presets[s])) ? 1U : 0U;
        }
        CHECK(same == bk::slots - 1);
    };

    SECTION("inline: one preset's value isn't a number")
    {
        const auto text = bk::encodeInline(layout, bank);
        // The broken preset's own row, found after its slot's marker.
        const auto own = io::encodePreset(layout, bank.presets[broken]);
        const auto valueAt = own.find(row + "=\"");
        const auto value = own.substr(valueAt, own.find('"', valueAt + row.size() + 2) - valueAt + 1);
        const auto at = text.find(value, text.find("Toy " + std::to_string(broken) + "\""));
        REQUIRE(at != std::string::npos);
        auto damaged = text;
        damaged.replace(at, value.size(), row + "=\"abc\"");
        checkOne(bk::decodeInline(layout, bytesOf(damaged)));
    }
    SECTION("archive: one entry's value isn't a number")
    {
        // Encode, then rebuild the archive with one entry damaged: the
        // prototype's writer takes presets, so damage the preset's text by
        // a bank whose entry is written by hand.
        const auto good = bk::encodeArchive(layout, bank, extension);
        juce::MemoryInputStream in{good.getData(), good.getSize(), false};
        juce::ZipFile zip{in};
        juce::ZipFile::Builder builder;
        const juce::Time when{2026, 0, 1, 0, 0, 0, 0, false};
        for (int e = 0; e < zip.getNumEntries(); ++e)
        {
            const std::unique_ptr<juce::InputStream> entry{zip.createStreamForEntry(e)};
            auto text = entry->readEntireStreamAsString().toStdString();
            if (zip.getEntry(e)->filename == "2/073.brutalis")
            {
                text = withRowValue(text, row, "abc");
            }
            builder.addEntry(std::make_unique<juce::MemoryInputStream>(text.data(), text.size(), true), 9,
                             zip.getEntry(e)->filename, when);
        }
        juce::MemoryOutputStream out;
        REQUIRE(builder.writeToStream(out, nullptr));
        checkOne(bk::decodeArchive(layout, bytesOf(out.getMemoryBlock())));
    }
    SECTION("folder: one file's value isn't a number")
    {
        const auto dir = freshFolder("bank-broken");
        REQUIRE(bk::writeFolder(layout, bank, dir, extension));
        const auto files = dir.findChildFiles(juce::File::findFiles, true, "073 *.brutalis");
        const auto* const file = std::ranges::find_if(
            files, [](const juce::File& f) { return f.getParentDirectory().getFileName().startsWith("2 "); });
        REQUIRE(file != files.end());
        (void)file->replaceWithText(withRowValue(file->loadFileAsString().toStdString(), row, "abc"), false, false,
                                    "\n");
        checkOne(bk::readFolder(layout, dir, extension));
        (void)dir.deleteRecursively();
    }
}

TEST_CASE("banks: a cut bank file", "[interop][bank]")
{
    const auto layout = toyLayout();
    const auto bank = randomBank(4);

    SECTION("inline: refused whole at any cut")
    {
        const auto text = bk::encodeInline(layout, bank);
        for (const double at : {0.01, 0.5, 0.999})
        {
            const auto cut = text.substr(0, static_cast<std::size_t>(static_cast<double>(text.size()) * at));
            const auto loaded = bk::decodeInline(layout, bytesOf(cut));
            CHECK_FALSE(loaded.bank.has_value());
            CHECK(loaded.error == "not a bank");
        }
    }
    SECTION("archive: the directory is at the end, so a cut loses every entry")
    {
        const auto block = bk::encodeArchive(layout, bank, extension);
        for (const double at : {0.5, 0.999})
        {
            const auto size = static_cast<std::size_t>(static_cast<double>(block.getSize()) * at);
            const auto loaded =
                bk::decodeArchive(layout, std::span<const char>{static_cast<const char*>(block.getData()), size});
            CHECK_FALSE(loaded.bank.has_value());
        }
    }
}

TEST_CASE("banks: mutated bank files never crash and never load a preset in part", "[interop][bank]")
{
    const auto layout = toyLayout();
    auto bank = randomBank(5);
    // A small bank keeps the test quick: 32 presets, the rest missing.
    bank.presets.resize(32);
    const auto inlineText = bk::encodeInline(layout, bank);
    const auto archive = bk::encodeArchive(layout, bank, extension);
    const std::string archiveText{static_cast<const char*>(archive.getData()), archive.getSize()};

    std::mt19937_64 random{20261208}; // NOLINT(bugprone-random-generator-seed): repeatable
    const auto mutate = [&random](std::string s)
    {
        const anoesis::test::UniformInt<std::size_t> pos{.a = 0, .b = s.size() - 1};
        const anoesis::test::UniformInt<int> byte{.a = 0, .b = 255};
        switch (random() % 4)
        {
        case 0:
            s[pos(random)] = static_cast<char>(byte(random));
            break;
        case 1:
            s.resize(pos(random));
            break;
        case 2:
            s.insert(pos(random), 1, static_cast<char>(byte(random)));
            break;
        default:
            s.erase(pos(random), 1);
            break;
        }
        return s;
    };
    for (const auto* original : {&inlineText, &archiveText})
    {
        for (int i = 0; i < 300; ++i)
        {
            const auto damaged = mutate(*original);
            const auto loaded = original == &inlineText ? bk::decodeInline(layout, bytesOf(damaged))
                                                        : bk::decodeArchive(layout, bytesOf(damaged));
            if (!loaded.bank.has_value())
            {
                continue;
            }
            const auto& b = loaded.bank.value_or(bk::Bank{});
            REQUIRE(b.presets.size() == bk::slots);
            for (const auto& p : b.presets)
            {
                CHECK(whole(layout, p.patch));
            }
        }
    }
}

TEST_CASE("banks: the host's program list", "[interop][bank]")
{
    CHECK(bk::programCount(bk::HostList::none) == 1);
    CHECK(bk::programCount(bk::HostList::subBank) == 128);
    CHECK(bk::programCount(bk::HostList::whole) == 512);
    // Sub-bank 3 shown: the host's 0-127 are slots 256-383.
    CHECK(bk::slotOfProgram(bk::HostList::subBank, 300, 0) == 256);
    CHECK(bk::slotOfProgram(bk::HostList::subBank, 300, 127) == 383);
    CHECK(bk::slotOfProgram(bk::HostList::whole, 300, 511) == 511);
    CHECK(bk::slotOfProgram(bk::HostList::none, 300, 5) == 300);
    for (std::size_t s = 0; s < bk::slots; ++s)
    {
        CHECK(bk::slotOfProgram(bk::HostList::whole, 0, bk::programOfSlot(bk::HostList::whole, s)) == s);
        CHECK(bk::slotOfProgram(bk::HostList::subBank, s, bk::programOfSlot(bk::HostList::subBank, s)) == s);
    }
}

TEST_CASE("banks: browsing", "[interop][bank]")
{
    CHECK(bk::stepSlot(511, 1, bk::Edge::wrapBank) == 0);
    CHECK(bk::stepSlot(0, -1, bk::Edge::wrapBank) == 511);
    CHECK(bk::stepSlot(127, 1, bk::Edge::wrapBank) == 128); // into the next sub-bank
    CHECK(bk::stepSlot(255, 1, bk::Edge::wrapSubBank) == 128);
    CHECK(bk::stepSlot(128, -1, bk::Edge::wrapSubBank) == 255);
    CHECK(bk::stepSlot(511, 1, bk::Edge::stop) == 511);
    CHECK(bk::stepSlot(0, -1, bk::Edge::stop) == 0);
    CHECK(bk::subBankSlot(136, 3) == 392); // "137" in sub-bank 2 → the same number in sub-bank 4
    CHECK(bk::subBankSlot(5, 9) == 389);   // past the last sub-bank: the last

    const auto layout = toyLayout();
    auto bank = bk::initBank(layout, "Names");
    bank.presets[7].meta.name = "Warm Pad";
    bank.presets[300].meta.name = "warm pad";
    CHECK(bk::findByName(bank, "WARM PAD").value_or(999) == 7);
    CHECK(bk::findByName(bank, "Init").value_or(999) == 0);
    CHECK_FALSE(bk::findByName(bank, "Cold Pad").has_value());

    const std::vector<std::string> names{"bank 9", "Bank 10", "Arp", "Bank 2", "arp"};
    CHECK(bk::sorted(names, bk::Sort::bytes) == std::vector<std::string>{"Arp", "Bank 10", "Bank 2", "arp", "bank 9"});
    CHECK(bk::sorted(names, bk::Sort::caseless) ==
          std::vector<std::string>{"Arp", "arp", "Bank 10", "Bank 2", "bank 9"});
    CHECK(bk::sorted(names, bk::Sort::natural) ==
          std::vector<std::string>{"Arp", "arp", "Bank 2", "bank 9", "Bank 10"});
}

TEST_CASE("banks: preset files loaded into consecutive slots", "[interop][bank]")
{
    const auto layout = toyLayout();
    const auto source = randomBank(6);
    auto bank = bk::initBank(layout, "Target");
    std::vector<std::string> files;
    files.reserve(4);
    for (std::size_t s = 0; s < 4; ++s)
    {
        files.push_back(io::encodePreset(layout, source.presets[s]));
    }
    files[1] = "not a preset";
    const auto loaded = bk::loadFiles(layout, bank, 509, files);
    CHECK(loaded.loaded == 2);
    CHECK(loaded.refused == 1);
    CHECK(loaded.dropped == 1);
    CHECK(sameStoredPreset(bank.presets[509], source.presets[0]));
    CHECK(bank.presets[510].meta.name == "Init"); // the refused file's slot as it was
    CHECK(sameStoredPreset(bank.presets[511], source.presets[2]));
}

TEST_CASE("banks: a folder's files without numbers fill the free slots in natural order", "[interop][bank]")
{
    const auto layout = toyLayout();
    const auto source = randomBank(7);
    const auto dir = freshFolder("bank-loose");
    REQUIRE(dir.getChildFile("2 Pads").createDirectory());
    const auto write = [&](std::string_view name, std::size_t s)
    {
        const auto text = io::encodePreset(layout, source.presets[s]);
        REQUIRE(dir.getChildFile("2 Pads")
                    .getChildFile(juce::String{name.data(), name.size()})
                    .replaceWithData(text.data(), text.size()));
    };
    write("002 Numbered.brutalis", 0);
    write("Pad 10.brutalis", 1);
    write("Pad 9.brutalis", 2);
    write("002 Twice.brutalis", 3); // the slot taken: the next free one
    const auto loaded = bk::readFolder(layout, dir, extension);
    REQUIRE(loaded.bank.has_value());
    const auto& b = loaded.bank.value_or(bk::Bank{});
    CHECK(b.subBankNames.at(1) == "");
    CHECK(sameStoredPreset(b.presets[129], source.presets[0]));
    // "002 Twice", "Pad 9", "Pad 10" in natural order into 128, 130, 131.
    CHECK(sameStoredPreset(b.presets[128], source.presets[3]));
    CHECK(sameStoredPreset(b.presets[130], source.presets[2]));
    CHECK(sameStoredPreset(b.presets[131], source.presets[1]));
    CHECK(loaded.missing == bk::slots - 4);
    (void)dir.deleteRecursively();
}
