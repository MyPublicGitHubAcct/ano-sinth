// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The bank file as decided (M1.10 task 2, stage 2;
// docs/interop/banks.md#as-built): one XML file of fixed slots, each preset
// task 1's document read on its own, so a refused preset costs its slot
// alone and a cut file loads nothing; the bank's shape the plugin's. Run on
// the prototype's toy table (tests/interop/preset_candidates.hpp), whose
// inline bank at the decided settings is the oracle
// (tests/interop/bank_candidates.hpp): the library writes its files byte for
// byte and loads them to the same bank. Also browsing's helpers, files into
// slots, the atomic save and the once-per-process cache.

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
#include <string_view>
#include <utility>
#include <vector>

namespace
{

namespace io = anoesis::interop;
namespace pr = anoesis::test::preset;
namespace bk = anoesis::test::bank;

io::PresetLayout toyLayout(int version = 1)
{
    const auto toy = pr::toyLayout(version);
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

/// The prototype's bank: 4 sub-banks of 128 under its root.
io::BankLayout bankLayout()
{
    return io::BankLayout{
        .root = std::string{bk::bankRoot},
        .format = bk::bankFormat,
        .subBanks = bk::subBanks,
        .perSubBank = bk::perSubBank,
    };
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

io::Preset randomPreset(std::uint64_t seed, std::size_t slot)
{
    io::Preset p;
    p.meta = io::PresetMetadata{
        .name = "Toy " + std::to_string(slot),
        .author = "Tests",
        .category = "Lead",
        .comment = "",
        .build = "0.1.0",
    };
    p.patch = pr::randomPatch(pr::toyLayout(1), (seed * 1000) + slot);
    return p;
}

/// `slots` random toy presets, named "Toy <slot>".
io::Bank randomBank(std::uint64_t seed, std::size_t slots = bk::slots)
{
    io::Bank b;
    b.name = "Bank " + std::to_string(seed);
    b.author = "Tests";
    b.comment = "two\nlines & <marks> é";
    b.subBankNames = {"Leads", "Pads & Keys", "", "Ünïcode"};
    b.presets.reserve(slots);
    for (std::size_t s = 0; s < slots; ++s)
    {
        b.presets.push_back(randomPreset(seed, s));
    }
    return b;
}

/// The prototype's bank holding the same.
bk::Bank prototypeOf(const io::Bank& b)
{
    bk::Bank out;
    out.name = b.name;
    out.author = b.author;
    out.comment = b.comment;
    for (std::size_t k = 0; k < out.subBankNames.size() && k < b.subBankNames.size(); ++k)
    {
        out.subBankNames.at(k) = b.subBankNames[k];
    }
    out.presets = b.presets;
    return out;
}

std::span<const char> bytesOf(const std::string& s)
{
    return {s.data(), s.size()};
}

void checkWholeBank(const io::BankLoad& loaded, const io::Bank& original)
{
    REQUIRE(loaded.bank.has_value());
    const auto& b = loaded.bank.value_or(io::Bank{});
    CHECK(loaded.error.empty());
    CHECK(loaded.refusedSlots.empty());
    CHECK(loaded.missing == 0);
    CHECK(loaded.unknown == 0);
    CHECK_FALSE(loaded.newer);
    CHECK(loaded.newerPresets == 0);
    CHECK(b.name == original.name);
    CHECK(b.author == original.author);
    CHECK(b.comment == original.comment);
    CHECK(b.subBankNames == original.subBankNames);
    REQUIRE(b.presets.size() == original.presets.size());
    std::size_t same = 0;
    for (std::size_t s = 0; s < b.presets.size(); ++s)
    {
        same += io::samePreset(b.presets[s], original.presets[s]) ? 1U : 0U;
    }
    CHECK(same == original.presets.size());
    CHECK(std::ranges::count(loaded.held, std::uint8_t{1}) == static_cast<std::ptrdiff_t>(original.presets.size()));
}

/// The preset element of `slot` in a bank's section.
io::SessionSection& presetIn(io::SessionSection& bank, std::size_t slot)
{
    auto& sub = bank.children.at(1 + (slot / bk::perSubBank)); // after meta
    const auto wanted = std::to_string((slot % bk::perSubBank) + 1);
    const auto it = std::ranges::find_if(sub.children, [&](const io::SessionSection& p)
                                         { return p.text(io::bank_names::slot) == wanted; });
    REQUIRE(it != sub.children.end());
    return *it;
}

std::string textOf(const io::SessionSection& section)
{
    juce::XmlElement::TextFormat format;
    format.lineWrapLength = 0;
    format.newLineChars = "\n";
    return io::sectionElement(section)->toString(format).toStdString();
}

juce::File freshFile(std::string_view name)
{
    auto f = juce::File::createTempFile(juce::String{name.data(), name.size()});
    (void)f.deleteFile();
    return f;
}

} // namespace

TEST_CASE("bank file: written byte for byte as the prototype, read back to the bit", "[interop][bank-file]")
{
    const auto layout = toyLayout();
    const auto bank = randomBank(1);
    const auto text = io::encodeBank(bankLayout(), layout, bank);
    CHECK(text == bk::encodeInline(layout, prototypeOf(bank)));
    CHECK(text == io::encodeBank(bankLayout(), layout, bank));
    checkWholeBank(io::decodeBank(bankLayout(), layout, bytesOf(text)), bank);
}

TEST_CASE("bank file: the init bank is the init preset in every slot, every sub-bank unnamed", "[interop][bank-file]")
{
    const auto layout = toyLayout();
    const auto bank = io::initBank(bankLayout(), layout, "Init");
    CHECK(bank.name == "Init");
    CHECK(bank.subBankNames == std::vector<std::string>(bk::subBanks));
    REQUIRE(bank.presets.size() == bk::slots);
    const auto init = io::initPreset(layout);
    CHECK(init.meta.name == "Init");
    CHECK(sameBits(init.patch, io::presetDefaults(layout)));
    CHECK(std::ranges::all_of(bank.presets, [&](const io::Preset& p) { return io::samePreset(p, init); }));
    checkWholeBank(io::decodeBank(bankLayout(), layout, bytesOf(io::encodeBank(bankLayout(), layout, bank))), bank);
}

TEST_CASE("bank file: a bank of another shape is the plugin's choice", "[interop][bank-file]")
{
    const auto layout = toyLayout();
    const io::BankLayout small{.root = "toy_bank", .format = 1, .subBanks = 2, .perSubBank = 3};
    CHECK(small.slots() == 6);
    auto bank = randomBank(2, 6);
    bank.subBankNames = {"One", "Two"};
    const auto text = io::encodeBank(small, layout, bank);
    CHECK(text.starts_with("<?xml"));
    CHECK(text.find("<toy_bank") != std::string::npos);
    checkWholeBank(io::decodeBank(small, layout, bytesOf(text)), bank);
    // Another shape's root isn't this one's bank.
    CHECK(io::decodeBank(bankLayout(), layout, bytesOf(text)).error == "not a bank");
}

TEST_CASE("bank file: a refused preset leaves its slot at the init preset, the others loaded", "[interop][bank-file]")
{
    const auto layout = toyLayout();
    const auto bank = randomBank(3);
    const std::size_t broken = 200; // sub-bank 2, slot 73
    auto section = io::bankSection(bankLayout(), layout, bank);
    auto& rows = presetIn(section, broken).children.at(1);
    REQUIRE(rows.name == "rows");
    rows.entries.front().text = "abc";
    rows.entries.front().number.reset();
    const auto loaded = io::decodeBank(bankLayout(), layout, bytesOf(textOf(section)));
    REQUIRE(loaded.bank.has_value());
    CHECK(loaded.refusedSlots == std::vector<std::size_t>{broken});
    CHECK(loaded.missing == 0);
    CHECK(loaded.held[broken] == 1);
    const auto& b = loaded.bank.value_or(io::Bank{});
    CHECK(io::samePreset(b.presets[broken], io::initPreset(layout)));
    std::size_t same = 0;
    for (std::size_t s = 0; s < bk::slots; ++s)
    {
        same += (s != broken && io::samePreset(b.presets[s], bank.presets[s])) ? 1U : 0U;
    }
    CHECK(same == bk::slots - 1);
}

TEST_CASE("bank file: tolerated: slots missing, a slot or sub-bank twice, unknown elements", "[interop][bank-file]")
{
    const auto layout = toyLayout();
    const auto bank = randomBank(4);
    auto section = io::bankSection(bankLayout(), layout, bank);

    // Slot 5 gone; slot 6 held twice (the second a copy of slot 8's preset).
    auto& first = section.children.at(1);
    std::erase_if(first.children, [](const io::SessionSection& p) { return p.text(io::bank_names::slot) == "5"; });
    auto twice = presetIn(section, 7);
    std::ranges::find_if(twice.entries, [](const io::SessionEntry& e) { return e.name == "slot"; })->text = "6";
    first.children.push_back(twice);
    // A sub-bank twice: the second skipped with its presets.
    const auto again = section.children.at(2); // index 2 again
    section.children.push_back(again);
    // Unknown: a future element at the root, one in a sub-bank, a slot past 128.
    section.addChild("future_part");
    section.children.at(3).addChild("future_note");
    auto past = presetIn(section, 300);
    std::ranges::find_if(past.entries, [](const io::SessionEntry& e) { return e.name == "slot"; })->text = "129";
    section.children.at(3).children.push_back(past);

    const auto loaded = io::decodeBank(bankLayout(), layout, bytesOf(textOf(section)));
    REQUIRE(loaded.bank.has_value());
    const auto& b = loaded.bank.value_or(io::Bank{});
    CHECK(loaded.missing == 1);
    CHECK(loaded.held[4] == 0);
    CHECK(io::samePreset(b.presets[4], io::initPreset(layout)));
    CHECK(loaded.refusedSlots == std::vector<std::size_t>{5});
    CHECK(io::samePreset(b.presets[5], bank.presets[5])); // the first kept
    CHECK(loaded.unknown == 4);                           // the sub-bank twice, two elements, slot 129
    CHECK(b.subBankNames == bank.subBankNames);
}

TEST_CASE("bank file: refused whole, nothing loaded", "[interop][bank-file]")
{
    const auto layout = toyLayout();
    const auto bank = randomBank(5, 8);
    const auto text = io::encodeBank(bankLayout(), layout, bank);
    const auto refuses = [&](const std::string& bytes, std::string_view why)
    {
        const auto loaded = io::decodeBank(bankLayout(), layout, bytesOf(bytes));
        CHECK_FALSE(loaded.bank.has_value());
        CHECK(loaded.error == why);
        CHECK(loaded.refusedSlots.empty());
        CHECK(loaded.held.empty());
    };
    refuses("", "empty");
    refuses(std::string(io::maxBankBytes + 1, ' '), "too large");
    for (const double at : {0.01, 0.5, 0.999})
    {
        CAPTURE(at);
        refuses(text.substr(0, static_cast<std::size_t>(static_cast<double>(text.size()) * at)), "not a bank");
    }
    // Cut inside the root's start tag, which JUCE reads as an empty root.
    refuses(text.substr(0, text.find("format=\"1\"") + 10), "not a bank");
    refuses(std::string{"<other_bank format=\"1\"></other_bank>"}, "not a bank");
    refuses(std::string{"<brutalis_bank></brutalis_bank>"}, "no format version");
    refuses(std::string{"<brutalis_bank format=\"1\">\xff</brutalis_bank>"}, "not a bank");
    refuses(std::string{"not xml </brutalis_bank>"}, "not a bank");
}

TEST_CASE("bank file: a newer format loads what this build knows and says so", "[interop][bank-file]")
{
    const auto layout = toyLayout();
    const auto bank = randomBank(6, 4);
    auto section = io::bankSection(bankLayout(), layout, bank);
    section.entries.front().text = "2";
    std::ranges::find_if(presetIn(section, 1).entries, [](const io::SessionEntry& e) { return e.name == "format"; })
        ->text = "9";
    const auto loaded = io::decodeBank(bankLayout(), layout, bytesOf(textOf(section)));
    REQUIRE(loaded.bank.has_value());
    CHECK(loaded.newer);
    CHECK(loaded.newerPresets == 1);
    CHECK(io::samePreset(loaded.bank.value_or(io::Bank{}).presets[1], bank.presets[1]));
}

TEST_CASE("bank file: an older preset inside runs its migrations", "[interop][bank-file]")
{
    // The toy table's version 2 reading a version 1 bank: each preset migrated.
    const auto v1 = toyLayout(1);
    const auto v2 = toyLayout(2);
    std::vector<io::PresetMigration> steps;
    for (const auto& m : pr::toyMigrations(pr::Units::host, pr::MenuRows::key))
    {
        steps.push_back(io::PresetMigration{.to = m.to, .step = m.step});
    }
    const auto bank = randomBank(7, 3);
    const auto text = io::encodeBank(bankLayout(), v1, bank);
    const auto loaded = io::decodeBank(bankLayout(), v2, bytesOf(text), steps);
    REQUIRE(loaded.bank.has_value());
    for (std::size_t s = 0; s < 3; ++s)
    {
        const auto one = io::decodePreset(v2, bytesOf(io::encodePreset(v1, bank.presets[s])), steps);
        REQUIRE(one.preset.has_value());
        CHECK(io::samePreset(loaded.bank.value_or(io::Bank{}).presets[s], one.preset.value_or(io::Preset{})));
    }
}

TEST_CASE("bank file: mutated files never crash and never load a preset in part", "[interop][bank-file]")
{
    const auto layout = toyLayout();
    const auto bank = randomBank(8, 32);
    const auto text = io::encodeBank(bankLayout(), layout, bank);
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
    std::size_t loads = 0;
    for (int i = 0; i < 400; ++i)
    {
        const auto loaded = io::decodeBank(bankLayout(), layout, bytesOf(mutate(text)));
        if (!loaded.bank.has_value())
        {
            continue;
        }
        ++loads;
        const auto& b = loaded.bank.value_or(io::Bank{});
        REQUIRE(b.presets.size() == bk::slots);
        for (const auto& p : b.presets)
        {
            CHECK(whole(layout, p.patch));
        }
    }
    CHECK(loads > 0);
}

TEST_CASE("bank file: an embedded bank holds only the slots it marks", "[interop][bank-file]")
{
    const auto layout = toyLayout();
    const auto bank = randomBank(9);
    std::vector<std::uint8_t> only(bk::slots, 0);
    only[0] = 1;
    only[136] = 1;
    only[511] = 1;
    const auto section = io::bankSection(bankLayout(), layout, bank, only);
    const auto loaded = io::bankFromSection(bankLayout(), layout, section);
    REQUIRE(loaded.bank.has_value());
    CHECK(loaded.held == only);
    CHECK(loaded.missing == bk::slots - 3);
    const auto& b = loaded.bank.value_or(io::Bank{});
    CHECK(b.name == bank.name);
    CHECK(b.subBankNames == bank.subBankNames);
    for (const auto s : {std::size_t{0}, std::size_t{136}, std::size_t{511}})
    {
        CHECK(io::samePreset(b.presets[s], bank.presets[s]));
    }
    CHECK(io::samePreset(b.presets[1], io::initPreset(layout)));
    // Through a session and back, as a plugin's session holds it.
    io::SessionState state;
    state.version = 2;
    state.sections.push_back(section);
    const auto block = io::encodeSession(state, "toy_session");
    const auto back = io::decodeSession(block.getData(), block.getSize(), "toy_session");
    REQUIRE(back.has_value());
    const auto session = back.value_or(io::SessionState{});
    const auto* again = session.find(bk::bankRoot);
    REQUIRE(again != nullptr);
    CHECK(io::bankFromSection(bankLayout(), layout, *again).held == only);
}

TEST_CASE("bank file: written with only the slots it marks, the rest read back as the init preset",
          "[interop][bank-file]")
{
    // M1.10 task 5 (docs/interop/init-patch.md#as-built): a factory bank
    // whose few presets would otherwise be 500 copies of the init preset.
    const auto layout = toyLayout();
    auto bank = randomBank(13);
    std::vector<std::uint8_t> only(bk::slots, 0);
    only[0] = 1;
    only[200] = 1;
    only[511] = 1;
    const auto text = io::encodeBank(bankLayout(), layout, bank, only);
    CHECK(text == io::encodeBank(bankLayout(), layout, bank, only));
    CHECK(text.size() < io::encodeBank(bankLayout(), layout, bank).size() / 50);
    const auto loaded = io::decodeBank(bankLayout(), layout, bytesOf(text));
    REQUIRE(loaded.bank.has_value());
    CHECK(loaded.error.empty());
    CHECK(loaded.refusedSlots.empty());
    CHECK(loaded.held == only);
    CHECK(loaded.missing == bk::slots - 3);
    const auto& b = loaded.bank.value_or(io::Bank{});
    CHECK(b.name == bank.name);
    CHECK(b.author == bank.author);
    CHECK(b.comment == bank.comment);
    CHECK(b.subBankNames == bank.subBankNames);
    REQUIRE(b.presets.size() == bk::slots);
    for (std::size_t s = 0; s < bk::slots; ++s)
    {
        CAPTURE(s);
        CHECK(io::samePreset(b.presets[s], only[s] != 0 ? bank.presets[s] : io::initPreset(layout)));
    }
    // No mask, or a mask of every slot: the whole bank, as before.
    const std::vector<std::uint8_t> every(bk::slots, 1);
    CHECK(io::encodeBank(bankLayout(), layout, bank, every) == io::encodeBank(bankLayout(), layout, bank));
}

TEST_CASE("bank file: changed slots are the presets that differ, bit for bit or in their metadata",
          "[interop][bank-file]")
{
    const auto layout = toyLayout();
    const auto base = randomBank(10, 8);
    auto mine = base;
    CHECK(std::ranges::all_of(io::changedSlots(mine, base), [](std::uint8_t c) { return c == 0; }));
    mine.presets[2].patch.rows[0] = std::nextafter(mine.presets[2].patch.rows[0], 2.0f);
    mine.presets[5].meta.name = "Renamed";
    mine.name = "Another name"; // the bank's own metadata isn't a slot
    const auto changed = io::changedSlots(mine, base);
    CHECK(changed == std::vector<std::uint8_t>{0, 0, 1, 0, 0, 1, 0, 0});
    // A base with fewer slots: the rest changed.
    const auto& longer = base;
    auto fewer = base;
    fewer.presets.resize(6);
    CHECK(io::changedSlots(longer, fewer) == std::vector<std::uint8_t>{0, 0, 0, 0, 0, 0, 1, 1});
}

TEST_CASE("bank file: next and previous wrap across the whole bank", "[interop][bank-file]")
{
    const auto b = bankLayout();
    CHECK(io::stepSlot(b, 0, 1) == 1);
    CHECK(io::stepSlot(b, 127, 1) == 128); // into the next sub-bank
    CHECK(io::stepSlot(b, 511, 1) == 0);
    CHECK(io::stepSlot(b, 0, -1) == 511);
    CHECK(io::stepSlot(b, 128, -1) == 127);
    CHECK(io::stepSlot(b, 10, 600) == 98);
    CHECK(io::stepSlot(b, 999, 1) == 0); // past the end: from the last
}

TEST_CASE("bank file: a preset by name, case ignored, the first", "[interop][bank-file]")
{
    auto b = randomBank(11, 6);
    b.presets[4].meta.name = "toy 2";
    CHECK(io::findPreset(b, "TOY 2") == std::optional<std::size_t>{2});
    CHECK(io::findPreset(b, "Toy 5") == std::optional<std::size_t>{5});
    CHECK_FALSE(io::findPreset(b, "Toy 6").has_value());
    CHECK_FALSE(io::findPreset(b, "").has_value());
}

TEST_CASE("bank file: natural order, as a reader sorts", "[interop][bank-file]")
{
    std::vector<std::string> names{"bank 9", "Bank 10", "Arp", "Bank 2", "arp"};
    std::ranges::stable_sort(names, io::naturalLess);
    CHECK(names == bk::sorted({"bank 9", "Bank 10", "Arp", "Bank 2", "arp"}, bk::Sort::natural));
    CHECK(names == std::vector<std::string>{"Arp", "arp", "Bank 2", "bank 9", "Bank 10"});
}

TEST_CASE("bank file: preset files into consecutive slots, a refused one taking its turn", "[interop][bank-file]")
{
    const auto layout = toyLayout();
    auto bank = randomBank(12, 8);
    const auto before = bank;
    const auto a = io::encodePreset(layout, randomPreset(99, 1));
    const auto broken = std::string{"<toy_preset format=\"1\">"};
    const auto c = io::encodePreset(layout, randomPreset(99, 3));
    const auto d = io::encodePreset(layout, randomPreset(99, 4));
    const std::vector<std::span<const char>> files{bytesOf(a), bytesOf(broken), bytesOf(c), bytesOf(d)};
    const auto done = io::loadPresets(layout, bank, 5, files);
    CHECK(done.loaded == 2);
    REQUIRE(done.refused.size() == 1);
    CHECK(done.refused.front().report.error == "not a preset");
    CHECK(done.dropped == 1);
    CHECK(io::samePreset(bank.presets[5], randomPreset(99, 1)));
    CHECK(io::samePreset(bank.presets[6], before.presets[6]));
    CHECK(io::samePreset(bank.presets[7], randomPreset(99, 3)));
    CHECK(io::samePreset(bank.presets[4], before.presets[4]));
}

TEST_CASE("bank file: preset files decoded, then placed, as one load places them", "[interop][bank-file]")
{
    const auto layout = toyLayout();
    const auto a = io::encodePreset(layout, randomPreset(98, 1));
    const auto broken = std::string{"<toy_preset format=\"1\">"};
    const auto c = io::encodePreset(layout, randomPreset(98, 3));
    const auto d = io::encodePreset(layout, randomPreset(98, 4));
    const std::vector<std::span<const char>> files{bytesOf(broken), bytesOf(a), bytesOf(c), bytesOf(d)};

    auto once = randomBank(13, 8);
    auto twice = once;
    const auto loaded = io::loadPresets(layout, once, 5, files);
    auto decoded = io::decodePresets(layout, files);
    REQUIRE(decoded.size() == 4);
    CHECK_FALSE(decoded[0].preset.has_value());
    CHECK(decoded[3].preset.has_value()); // decoded, if past the last slot
    const auto placed = io::placePresets(twice, 5, std::move(decoded));

    CHECK(placed.loaded == loaded.loaded);
    CHECK(placed.loaded == 2);
    CHECK(placed.dropped == loaded.dropped);
    CHECK(placed.dropped == 1);
    CHECK(placed.refusedFiles == std::vector<std::size_t>{0});
    CHECK(loaded.refusedFiles == std::vector<std::size_t>{0});
    REQUIRE(placed.refused.size() == 1);
    CHECK(placed.refused.front().report.error == loaded.refused.front().report.error);
    for (std::size_t s = 0; s < once.presets.size(); ++s)
    {
        CHECK(io::samePreset(once.presets[s], twice.presets[s]));
    }
}

TEST_CASE("bank file: a save replaces the file whole, through a temporary file", "[interop][bank-file]")
{
    const auto file = freshFile("bank-atomic.toybank").getSiblingFile("bank-atomic-folder").getChildFile("a.toybank");
    (void)file.getParentDirectory().deleteRecursively();
    const std::string first{"first"};
    const std::string second{"second, longer"};
    REQUIRE(io::replaceFileAtomically(file, bytesOf(first)));
    CHECK(file.loadFileAsString() == "first");
    REQUIRE(io::replaceFileAtomically(file, bytesOf(second)));
    CHECK(file.loadFileAsString() == "second, longer");
    // Nothing left beside it.
    CHECK(file.getParentDirectory().getNumberOfChildFiles(juce::File::findFilesAndDirectories) == 1);
    (void)file.getParentDirectory().deleteRecursively();
}

TEST_CASE("bank file: the cache reads a file once, again when it changes, never a refused one", "[interop][bank-file]")
{
    const auto layout = toyLayout();
    const auto bl = bankLayout();
    io::BankCache cache{bl, layout, {}};
    const auto file = freshFile("bank-cache.toybank");
    const auto bank = randomBank(13, 4);
    const auto text = io::encodeBank(bl, layout, bank);
    REQUIRE(io::replaceFileAtomically(file, bytesOf(text)));

    const auto first = cache.read(file);
    const auto second = cache.read(file);
    CHECK(cache.reads() == 1);
    CHECK(first == second);
    REQUIRE(first->bank.has_value());
    CHECK(io::samePreset(first->bank.value_or(io::Bank{}).presets[3], bank.presets[3]));

    // Changed on disk (another size): read again.
    auto other = bank;
    other.name = "Changed, and longer";
    REQUIRE(io::replaceFileAtomically(file, bytesOf(io::encodeBank(bl, layout, other))));
    const auto third = cache.read(file);
    CHECK(cache.reads() == 2);
    CHECK(third->bank.value_or(io::Bank{}).name == "Changed, and longer");
    CHECK(first->bank.value_or(io::Bank{}).name == bank.name); // what was returned never changes

    // Forgotten: read again though unchanged.
    cache.forget(file);
    (void)cache.read(file);
    CHECK(cache.reads() == 3);

    // Refused: never kept.
    REQUIRE(io::replaceFileAtomically(file, bytesOf(text.substr(0, text.size() / 2))));
    CHECK(cache.read(file)->error == "not a bank");
    CHECK(cache.read(file)->error == "not a bank");
    CHECK(cache.reads() == 5);

    // Missing: refused, not a read.
    (void)file.deleteFile();
    CHECK(cache.read(file)->error == "missing");
    CHECK(cache.reads() == 5);
}
