// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The preset and panel actions' generic parts as decided (M1.10 task 4,
// stage 2; docs/interop/preset-actions.md#as-built), on stage 1's toy table:
// the draws repeating from their seed, the same on every compiler; Randomize
// drawing only legal values, one draw per row whether drawn or kept, and
// mirroring a link's pairs; Paste, Insert and Delete within the sub-bank,
// and the same shifts on what is kept per slot; what counts as an edit; a
// panel's text, pasted exactly and refused whole; Copy To; the clipboard; a
// preset's name.

#include "action_candidates.hpp"

#include <anoesis_interop/anoesis_interop.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace
{

namespace io = anoesis::interop;
namespace ac = anoesis::test::actions;

bool sameBits(const io::Patch& a, const io::Patch& b)
{
    const auto same = [](std::span<const float> x, std::span<const float> y)
    {
        if (x.size() != y.size())
        {
            return false;
        }
        for (std::size_t i = 0; i < x.size(); ++i)
        {
            if (std::bit_cast<std::uint32_t>(x[i]) != std::bit_cast<std::uint32_t>(y[i]))
            {
                return false;
            }
        }
        return true;
    };
    return same(a.rows, b.rows) && same(a.cells, b.cells);
}

bool sameFloat(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

io::Preset presetOf(const io::Patch& p)
{
    io::Preset preset;
    preset.patch = p;
    return preset;
}

/// Every row drawn over its legal values (continuous: its whole range), the
/// cell over its keys.
std::vector<io::RowDraw> drawAll()
{
    const auto& l = ac::toyLayout();
    std::vector<io::RowDraw> d;
    d.reserve(l.rows.size());
    for (const auto& s : l.rows)
    {
        io::RowDraw rd{.drawn = true, .low = 0.0f, .high = 1.0f, .values = {}};
        std::size_t entries = 0;
        switch (s.kind)
        {
        case io::ParameterKind::choice:
            entries = s.labels.size();
            break;
        case io::ParameterKind::toggle:
            entries = 2;
            break;
        case io::ParameterKind::stepped:
            entries = static_cast<std::size_t>(s.steps);
            break;
        case io::ParameterKind::continuous:
            break;
        }
        rd.values.reserve(entries);
        for (std::size_t k = 0; k < entries; ++k)
        {
            rd.values.push_back(io::normalise(s, s.minimum + static_cast<float>(k)));
        }
        d.push_back(std::move(rd));
    }
    return d;
}

std::vector<io::CellDraw> drawCells()
{
    std::vector<io::CellDraw> d;
    d.reserve(ac::toyLayout().cells.size());
    for (const auto& c : ac::toyLayout().cells)
    {
        d.push_back(io::CellDraw{.drawn = true, .entries = c.keys.size()});
    }
    return d;
}

io::Preset named(const std::string& name)
{
    io::Preset p;
    p.meta.name = name;
    p.patch = io::presetDefaults(ac::toyLayout());
    return p;
}

io::Bank bankOf(const io::BankLayout& layout)
{
    io::Bank b;
    b.presets.reserve(layout.slots());
    for (std::size_t s = 0; s < layout.slots(); ++s)
    {
        b.presets.push_back(named("P" + std::to_string(s)));
    }
    return b;
}

std::vector<std::string> names(const io::Bank& b)
{
    std::vector<std::string> n;
    n.reserve(b.presets.size());
    for (const auto& p : b.presets)
    {
        n.push_back(p.meta.name);
    }
    return n;
}

io::PanelLayout panelOf(const ac::Panel& p)
{
    return io::PanelLayout{.name = p.name, .rows = p.rows, .cells = p.cells};
}

} // namespace

TEST_CASE("Preset actions: the draws repeat from their seed, the same on every compiler", "[interop][actions]")
{
    // SplitMix64's published first outputs from seed 0 and seed 1.
    io::RandomDraws zero{0};
    CHECK(zero.next() == 0xE220A8397B1DCDAFU);
    CHECK(zero.next() == 0x6E789E6AA1B965F4U);
    io::RandomDraws one{1};
    CHECK(one.next() == 0x910A2DEC89025CC1U);

    io::RandomDraws d{42};
    for (int i = 0; i < 10000; ++i)
    {
        const float u = d.unit();
        REQUIRE(u >= 0.0f);
        REQUIRE(u < 1.0f);
        REQUIRE(d.below(7) < 7);
    }
    CHECK(d.below(0) == 0);
    CHECK(d.below(1) == 0);
}

TEST_CASE("Preset actions: Randomize draws only legal values, one draw per row, and mirrors a pair",
          "[interop][actions]")
{
    const auto& l = ac::toyLayout();
    const auto from = io::presetDefaults(l);
    const auto rows = drawAll();
    const auto cells = drawCells();

    io::RandomDraws one{7};
    io::RandomDraws again{7};
    io::RandomDraws other{8};
    const auto a = io::randomizePatch(from, rows, cells, {}, one);
    CHECK(sameBits(a, io::randomizePatch(from, rows, cells, {}, again)));
    CHECK_FALSE(sameBits(a, io::randomizePatch(from, rows, cells, {}, other)));

    // Every value legal: a drawn patch is a preset the codec takes back
    // exactly; every entry of a menu reached, none of its spare steps.
    io::RandomDraws many{1};
    std::array<int, 8> waves{};
    for (int i = 0; i < 2000; ++i)
    {
        const auto p = io::randomizePatch(from, rows, cells, {}, many);
        const auto text = io::encodePreset(l, presetOf(p));
        const auto back = io::decodePreset(l, std::span<const char>{text.data(), text.size()});
        REQUIRE(back.preset.has_value());
        REQUIRE(sameBits(back.preset.value_or(io::Preset{}).patch, p));
        const auto wave = static_cast<std::size_t>(io::denormalise(l.rows[2], p.rows[2]));
        REQUIRE(wave < waves.size());
        ++waves.at(wave);
        REQUIRE(p.cells[0] < 4.0f);
    }
    CHECK(waves[0] > 0);
    CHECK(waves[1] > 0);
    CHECK(waves[2] > 0);
    CHECK(waves[3] + waves[4] + waves[5] + waves[6] + waves[7] == 0);

    // A kept row isn't drawn; the others get the same values either way.
    auto keepB = rows;
    keepB[3].drawn = false;
    auto keepCell = cells;
    keepCell[0].drawn = false;
    io::RandomDraws withB{3};
    io::RandomDraws withoutB{3};
    const auto all = io::randomizePatch(from, rows, cells, {}, withB);
    const auto kept = io::randomizePatch(from, keepB, keepCell, {}, withoutB);
    CHECK(sameFloat(kept.rows[3], from.rows[3]));
    CHECK(sameFloat(kept.cells[0], from.cells[0]));
    for (std::size_t r = 0; r < all.rows.size(); ++r)
    {
        if (r != 3)
        {
            CHECK(sameFloat(kept.rows[r], all.rows[r]));
        }
    }

    // A range: osc.a.level only from 5 to 10.
    auto ranged = rows;
    ranged[0].low = 0.5f;
    io::RandomDraws r{4};
    for (int i = 0; i < 500; ++i)
    {
        const auto p = io::randomizePatch(from, ranged, cells, {}, r);
        REQUIRE(p.rows[0] >= 0.5f);
        REQUIRE(p.rows[0] < 1.0f);
    }

    // A link's pair: osc.b.level takes osc.a.level's draw.
    const std::vector<io::RowMirror> mirror{{.from = 0, .to = 3}};
    io::RandomDraws m{5};
    for (int i = 0; i < 100; ++i)
    {
        const auto p = io::randomizePatch(from, rows, cells, mirror, m);
        REQUIRE(sameFloat(p.rows[3], p.rows[0]));
    }
}

TEST_CASE("Preset actions: Paste, Insert and Delete, the shifts within the sub-bank", "[interop][actions]")
{
    const io::BankLayout layout{.root = "toy_bank", .format = 1, .subBanks = 3, .perSubBank = 4};
    const auto blank = named("Init");
    CHECK(io::subBankEnd(layout, 0) == 3);
    CHECK(io::subBankEnd(layout, 5) == 7);
    CHECK(io::subBankEnd(layout, 11) == 11);

    SECTION("paste replaces one slot")
    {
        auto b = bankOf(layout);
        const auto c = io::pasteSlot(b, 5, named("X"));
        REQUIRE(c.has_value());
        CHECK(c.value_or(io::SlotRange{}).count() == 1);
        CHECK(b.presets[5].meta.name == "X");
        CHECK_FALSE(io::pasteSlot(b, 12, blank).has_value());
    }
    SECTION("insert drops the sub-bank's last; the other sub-banks stay")
    {
        auto b = bankOf(layout);
        const auto c = io::insertSlot(b, layout, 5, named("X"));
        CHECK(c.value_or(io::SlotRange{}).first == 5);
        CHECK(c.value_or(io::SlotRange{}).last == 7);
        CHECK(names(b) ==
              std::vector<std::string>{"P0", "P1", "P2", "P3", "P4", "X", "P5", "P6", "P8", "P9", "P10", "P11"});
        CHECK_FALSE(io::insertSlot(b, layout, 12, blank).has_value());
    }
    SECTION("delete leaves the blank at the sub-bank's end")
    {
        auto b = bankOf(layout);
        const auto c = io::deleteSlot(b, layout, 9, blank);
        CHECK(c.value_or(io::SlotRange{}).count() == 3);
        CHECK(names(b) ==
              std::vector<std::string>{"P0", "P1", "P2", "P3", "P4", "P5", "P6", "P7", "P8", "P10", "P11", "Init"});
        // The sub-bank's last slot: only itself.
        auto e = bankOf(layout);
        CHECK(io::deleteSlot(e, layout, 7, blank).value_or(io::SlotRange{}).count() == 1);
        CHECK(e.presets[7].meta.name == "Init");
        CHECK_FALSE(io::deleteSlot(e, layout, 12, blank).has_value());
    }
    SECTION("a bank not of the layout's size changes nothing")
    {
        auto b = bankOf(layout);
        b.presets.pop_back();
        const auto before = names(b);
        CHECK_FALSE(io::insertSlot(b, layout, 1, named("X")).has_value());
        CHECK_FALSE(io::deleteSlot(b, layout, 1, blank).has_value());
        CHECK(names(b) == before);
    }
    SECTION("what is kept per slot shifts the same way")
    {
        std::vector<int> kept{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
        REQUIRE(io::insertShift(kept, layout, 5, 50));
        CHECK(kept == std::vector<int>{0, 1, 2, 3, 4, 50, 5, 6, 8, 9, 10, 11});
        REQUIRE(io::deleteShift(kept, layout, 1, -1));
        CHECK(kept == std::vector<int>{0, 2, 3, -1, 4, 50, 5, 6, 8, 9, 10, 11});
        CHECK_FALSE(io::insertShift(kept, layout, 12, 0));
        std::vector<int> wrong(5, 0);
        CHECK_FALSE(io::deleteShift(wrong, layout, 1, 0));
    }
    SECTION("insert then delete at the same slot gives the bank back but for the slot dropped")
    {
        auto b = bankOf(layout);
        const auto before = b;
        (void)io::insertSlot(b, layout, 2, named("X"));
        (void)io::deleteSlot(b, layout, 2, blank);
        CHECK(io::changedSlots(b, before) == std::vector<std::uint8_t>{0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0});
    }
}

TEST_CASE("Preset actions: an edit is a row or menu no lock holds, bit for bit", "[interop][actions]")
{
    const auto& l = ac::toyLayout();
    const io::LockLayout locks{
        .rowNames =
            {
                "osc.a.level",
                "osc.a.octave",
                "osc.a.wave",
                "osc.b.level",
                "osc.b.octave",
                "osc.b.wave",
                "fx.echo.on",
                "fx.echo.time",
                "mod.amount",
            },
        .cellNames = {"mod.destination"},
        .groups = {},
    };
    io::LockSet set{locks};
    const auto reference = io::presetDefaults(l);
    auto now = reference;
    CHECK(io::patchDifferences(now, reference) == 0);
    CHECK(io::patchDifferences(now, reference, &set) == 0);

    // A locked row kept apart from the preset is no edit.
    set.setRow(0, true);
    now.rows[0] = 0.2f;
    CHECK(io::patchDifferences(now, reference) == 1);
    CHECK(io::patchDifferences(now, reference, &set) == 0);

    // An unlocked row and a menu are.
    now.rows[7] = 0.9f;
    now.cells[0] = 2.0f;
    CHECK(io::patchDifferences(now, reference) == 3);
    CHECK(io::patchDifferences(now, reference, &set) == 2);
    set.setCell(0, true);
    CHECK(io::patchDifferences(now, reference, &set) == 1);

    // Bit for bit: -0 isn't 0. A row one patch lacks differs.
    auto zero = reference;
    zero.rows[3] = -0.0f;
    CHECK(io::patchDifferences(zero, reference) == 1);
    auto shorter = reference;
    shorter.rows.pop_back();
    CHECK(io::patchDifferences(shorter, reference) == 1);
}

TEST_CASE("Preset actions: a panel's text pastes exactly and is refused whole", "[interop][actions]")
{
    const auto& l = ac::toyLayout();
    const auto echo = panelOf(ac::toyPanel("fx.echo"));
    REQUIRE(echo.rows == std::vector<std::size_t>{7});
    const auto mod = panelOf(ac::toyPanel("mod"));
    REQUIRE(mod.cells == std::vector<std::size_t>{0});
    constexpr std::string_view root = "toy_panel";

    auto source = io::presetDefaults(l);
    source.rows[6] = 1.0f;  // the echo on
    source.rows[7] = 0.75f; // its time
    source.rows[0] = 0.1f;  // another panel's
    const auto text = io::encodePanel(l, root, echo, source);
    CHECK(text.starts_with("<?xml"));
    CHECK(text.find("<toy_panel") != std::string::npos);
    CHECK(text.find("name=\"fx.echo\"") != std::string::npos);
    CHECK(text.find("fx.echo.time") != std::string::npos);
    CHECK(text.find("fx.echo.on") == std::string::npos);
    CHECK(text.find("osc.a.level") == std::string::npos);

    auto target = io::presetDefaults(l);
    target.rows[0] = 0.6f;
    const auto pasted = io::decodePanel(l, root, echo, target, std::span<const char>{text.data(), text.size()});
    REQUIRE(pasted.has_value());
    auto expected = target;
    expected.rows[7] = 0.75f;
    CHECK(sameBits(pasted.value_or(io::Patch{}), expected));

    // A menu by key, and back exactly.
    auto modSource = io::presetDefaults(l);
    modSource.rows[8] = 0.3f;
    modSource.cells[0] = 3.0f;
    const auto modText = io::encodePanel(l, root, mod, modSource);
    CHECK(modText.find("echo_time") != std::string::npos);
    const auto modPasted = io::decodePanel(l, root, mod, target, std::span<const char>{modText.data(), modText.size()});
    REQUIRE(modPasted.has_value());
    CHECK(sameFloat(modPasted.value_or(io::Patch{}).cells[0], 3.0f));
    CHECK(sameFloat(modPasted.value_or(io::Patch{}).rows[8], 0.3f));

    // Refused whole.
    const auto refused = [&](const std::string& t, const io::PanelLayout& p)
    {
        return !io::decodePanel(l, root, p, target, std::span<const char>{t.data(), t.size()}).has_value();
    };
    CHECK(refused(text, mod)); // another panel's
    {
        // Another panel's name over the same rows: the name alone refuses it.
        auto alias = echo;
        alias.name = "fx.echo2";
        CHECK(refused(text, alias));
    }
    CHECK(refused(text.substr(0, text.size() / 2), echo));           // cut
    CHECK(refused(io::encodePanel(l, "other", echo, source), echo)); // not ours
    CHECK(refused(io::encodePreset(l, presetOf(source)), echo));     // a preset, not a panel
    CHECK(refused(std::string{}, echo));
    CHECK(refused(std::string(io::maxPresetBytes + 1, ' '), echo));
    {
        auto missing = text;
        const auto at = missing.find("fx.echo.time");
        missing.replace(at, 12, "fx.echo.xxxx");
        CHECK(refused(missing, echo));
    }
    {
        auto bad = text;
        const auto at = bad.find("\"0.75\"");
        REQUIRE(at != std::string::npos);
        bad.replace(at, 6, "\"nan\"");
        CHECK(refused(bad, echo));
    }

    // Init: the panel's rows and cells from the init patch, the rest kept.
    const auto defaults = io::presetDefaults(l);
    const auto init = io::copyPanelValues(echo, defaults, source);
    auto initExpected = source;
    initExpected.rows[7] = defaults.rows[7];
    CHECK(sameBits(init, initExpected));
}

TEST_CASE("Preset actions: Copy To copies rows by pairs", "[interop][actions]")
{
    const auto& l = ac::toyLayout();
    auto p = io::presetDefaults(l);
    p.rows[0] = 0.3f;
    p.rows[1] = 0.75f;
    p.rows[2] = 2.0f / 7.0f;
    const std::vector<std::pair<std::size_t, std::size_t>> aToB{{0, 3}, {1, 4}, {2, 5}, {0, 99}};
    const auto c = io::copyRows(p, aToB);
    auto expected = p;
    expected.rows[3] = p.rows[0];
    expected.rows[4] = p.rows[1];
    expected.rows[5] = p.rows[2];
    CHECK(sameBits(c, expected));
}

TEST_CASE("Preset actions: the clipboard in memory", "[interop][actions]")
{
    io::MemoryClipboard first;
    const io::MemoryClipboard second;
    CHECK(first.get().empty());
    first.put("one");
    CHECK(first.get() == "one");
    CHECK(second.get().empty());
}

TEST_CASE("Preset actions: a preset's name is trimmed, spaced and at most 64 characters", "[interop][actions]")
{
    CHECK(io::presetName("Bass") == std::optional<std::string>{"Bass"});
    CHECK(io::presetName("  Lead  ") == std::optional<std::string>{"Lead"});
    CHECK(io::presetName("A\tB\nC") == std::optional<std::string>{"A B C"});
    CHECK(io::presetName("\x7f"
                         "Pad") == std::optional<std::string>{"Pad"});
    CHECK_FALSE(io::presetName("").has_value());
    CHECK_FALSE(io::presetName("   \t ").has_value());

    // 64 characters, cut at a character's start: "é" is two bytes.
    std::string longName;
    for (int i = 0; i < 70; ++i)
    {
        longName += "\xc3\xa9";
    }
    const auto cut = io::presetName(longName).value_or("");
    CHECK(cut.size() == 128);
    CHECK(cut == longName.substr(0, 128));
    CHECK(io::presetName(std::string(64, 'x')).value_or("").size() == 64);
    CHECK(io::presetName(std::string(65, 'x')).value_or("").size() == 64);
    // Trimmed before the cut: leading spaces don't count toward the 64.
    CHECK(io::presetName("  " + std::string(70, 'x')).value_or("") == std::string(64, 'x'));
    // Cut, then trimmed: no trailing space left by the cut.
    CHECK(io::presetName(std::string(63, 'x') + "  y").value_or("") == std::string(63, 'x'));

    // Bytes that aren't UTF-8 are spaces.
    CHECK(io::presetName("A\xff"
                         "B") == std::optional<std::string>{"A B"});
}
