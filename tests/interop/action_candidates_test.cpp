// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The preset and panel actions' generic candidates (M1.10 task 4, stage 1;
// docs/interop/preset-actions.md) on a toy table of their own: Randomize
// repeating from its seed, drawing only legal values and mirroring a link's
// pairs; the bank's edits shifting across the bank or the sub-bank; what
// counts as edited, with and without the locks; a panel's Copy, Paste and
// Init; Copy To; the two clipboards.

#include "action_candidates.hpp"

#include <anoesis_interop/anoesis_interop.hpp>

#include <catch2/catch_test_macros.hpp>

#include <bit>
#include <cstddef>
#include <cstdint>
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

/// A discrete row's entries: a menu's labels, a toggle's two, a stepped
/// row's steps.
std::size_t entriesOf(const io::ParameterSpec& s)
{
    switch (s.kind)
    {
    case io::ParameterKind::choice:
        return s.labels.size();
    case io::ParameterKind::toggle:
        return 2;
    case io::ParameterKind::stepped:
        return static_cast<std::size_t>(s.steps);
    case io::ParameterKind::continuous:
        return 0;
    }
    return 0;
}

io::Preset presetOf(const io::Patch& p)
{
    io::Preset preset;
    preset.patch = p;
    return preset;
}

/// Every row drawn over its legal values (continuous: its whole range), the
/// cell over its keys.
std::vector<ac::RowDraw> drawAll()
{
    const auto& l = ac::toyLayout();
    std::vector<ac::RowDraw> d;
    d.reserve(l.rows.size());
    for (const auto& s : l.rows)
    {
        ac::RowDraw rd{.drawn = true, .low = 0.0f, .high = 1.0f, .values = {}};
        if (s.kind == io::ParameterKind::continuous)
        {
            d.push_back(std::move(rd));
            continue;
        }
        const auto entries = entriesOf(s);
        for (std::size_t k = 0; k < entries; ++k)
        {
            rd.values.push_back(io::normalise(s, s.minimum + static_cast<float>(k)));
        }
        d.push_back(std::move(rd));
    }
    return d;
}

std::vector<ac::CellDraw> drawCells()
{
    std::vector<ac::CellDraw> d;
    for (const auto& c : ac::toyLayout().cells)
    {
        d.push_back(ac::CellDraw{.drawn = true, .entries = c.keys.size()});
    }
    return d;
}

io::Preset named(const std::string& name, float level)
{
    io::Preset p;
    p.meta.name = name;
    p.patch = io::presetDefaults(ac::toyLayout());
    p.patch.rows[0] = level;
    return p;
}

io::Bank bankOf(const io::BankLayout& layout)
{
    io::Bank b;
    for (std::size_t s = 0; s < layout.slots(); ++s)
    {
        b.presets.push_back(named("P" + std::to_string(s), 0.0f));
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

} // namespace

TEST_CASE("Randomize repeats from its seed, draws only legal values and mirrors a pair", "[interop][actions]")
{
    const auto& l = ac::toyLayout();
    const auto from = io::presetDefaults(l);
    const auto rows = drawAll();
    const auto cells = drawCells();

    ac::Draws one{7};
    ac::Draws again{7};
    ac::Draws other{8};
    const auto a = ac::randomize(from, rows, cells, {}, one);
    CHECK(sameBits(a, ac::randomize(from, rows, cells, {}, again)));
    CHECK_FALSE(sameBits(a, ac::randomize(from, rows, cells, {}, other)));

    // Over many draws: every value legal, and every entry of a menu reached
    // (none of the 5 extra steps the wave's capacity holds).
    ac::Draws many{1};
    std::vector<int> waves(8, 0);
    for (int i = 0; i < 2000; ++i)
    {
        const auto p = ac::randomize(from, rows, cells, {}, many);
        // A drawn patch is a preset the codec takes back exactly.
        const auto text = io::encodePreset(l, presetOf(p));
        const auto back = io::decodePreset(l, std::span<const char>{text.data(), text.size()});
        REQUIRE(back.preset.has_value());
        REQUIRE(sameBits(back.preset.value_or(io::Preset{}).patch, p));
        const auto wave = static_cast<std::size_t>(io::denormalise(l.rows[2], p.rows[2]));
        REQUIRE(wave < waves.size());
        ++waves[wave];
        REQUIRE(p.cells[0] < 4.0f);
    }
    CHECK(waves[0] > 0);
    CHECK(waves[1] > 0);
    CHECK(waves[2] > 0);
    CHECK(waves[3] + waves[4] + waves[5] + waves[6] + waves[7] == 0);

    // A kept row isn't drawn, and the rows drawn in both get the same values:
    // one draw per row whether drawn or kept.
    auto keepB = rows;
    keepB[3].drawn = false;
    ac::Draws withB{3};
    ac::Draws withoutB{3};
    const auto all = ac::randomize(from, rows, cells, {}, withB);
    const auto kept = ac::randomize(from, keepB, cells, {}, withoutB);
    CHECK(std::bit_cast<std::uint32_t>(kept.rows[3]) == std::bit_cast<std::uint32_t>(from.rows[3]));
    for (std::size_t r = 0; r < all.rows.size(); ++r)
    {
        if (r != 3)
        {
            CHECK(std::bit_cast<std::uint32_t>(kept.rows[r]) == std::bit_cast<std::uint32_t>(all.rows[r]));
        }
    }

    // A range: osc.a.level only from 5 to 10.
    auto ranged = rows;
    ranged[0].low = 0.5f;
    ac::Draws r{4};
    for (int i = 0; i < 500; ++i)
    {
        const auto p = ac::randomize(from, ranged, cells, {}, r);
        REQUIRE(p.rows[0] >= 0.5f);
        REQUIRE(p.rows[0] < 1.0f);
    }

    // A link's pair: osc.b.level takes osc.a.level's draw.
    const std::vector<ac::Mirror> mirror{{.from = 0, .to = 3}};
    ac::Draws m{5};
    for (int i = 0; i < 100; ++i)
    {
        const auto p = ac::randomize(from, rows, cells, mirror, m);
        REQUIRE(std::bit_cast<std::uint32_t>(p.rows[3]) == std::bit_cast<std::uint32_t>(p.rows[0]));
    }
}

TEST_CASE("The bank's edits shift across the bank or within the sub-bank", "[interop][actions]")
{
    const io::BankLayout layout{.root = "toy_bank", .format = 1, .subBanks = 3, .perSubBank = 4};
    const auto blank = named("Init", 0.0f);

    SECTION("paste replaces one slot")
    {
        auto b = bankOf(layout);
        const auto c = ac::pasteSlot(b, 5, named("X", 0.5f));
        REQUIRE(c.has_value());
        CHECK(c.value_or(ac::Changed{}).count() == 1);
        CHECK(b.presets[5].meta.name == "X");
        CHECK_FALSE(ac::pasteSlot(b, 12, blank).has_value());
    }
    SECTION("insert across the bank drops the bank's last")
    {
        auto b = bankOf(layout);
        const auto c = ac::insertSlot(b, layout, 5, named("X", 0.5f), ac::Shift::bank);
        CHECK(c.value_or(ac::Changed{}).first == 5);
        CHECK(c.value_or(ac::Changed{}).last == 11);
        CHECK(names(b) ==
              std::vector<std::string>{"P0", "P1", "P2", "P3", "P4", "X", "P5", "P6", "P7", "P8", "P9", "P10"});
    }
    SECTION("insert within the sub-bank drops the sub-bank's last; the others stay")
    {
        auto b = bankOf(layout);
        const auto c = ac::insertSlot(b, layout, 5, named("X", 0.5f), ac::Shift::subBank);
        CHECK(c.value_or(ac::Changed{}).count() == 3);
        CHECK(names(b) ==
              std::vector<std::string>{"P0", "P1", "P2", "P3", "P4", "X", "P5", "P6", "P8", "P9", "P10", "P11"});
    }
    SECTION("delete across the bank: the bank's last slot is the blank")
    {
        auto b = bankOf(layout);
        const auto c = ac::deleteSlot(b, layout, 1, blank, ac::Shift::bank);
        CHECK(c.value_or(ac::Changed{}).count() == 11);
        CHECK(names(b) ==
              std::vector<std::string>{"P0", "P2", "P3", "P4", "P5", "P6", "P7", "P8", "P9", "P10", "P11", "Init"});
    }
    SECTION("delete within the sub-bank: the sub-bank's last slot is the blank")
    {
        auto b = bankOf(layout);
        (void)ac::deleteSlot(b, layout, 9, blank, ac::Shift::subBank);
        CHECK(names(b) ==
              std::vector<std::string>{"P0", "P1", "P2", "P3", "P4", "P5", "P6", "P7", "P8", "P10", "P11", "Init"});
        // The last slot of a range: only itself.
        auto e = bankOf(layout);
        const auto c = ac::deleteSlot(e, layout, 7, blank, ac::Shift::subBank);
        CHECK(c.value_or(ac::Changed{}).count() == 1);
        CHECK(e.presets[7].meta.name == "Init");
    }
    SECTION("insert then delete at the same slot gives the bank back but for the slot dropped")
    {
        auto b = bankOf(layout);
        const auto before = b;
        (void)ac::insertSlot(b, layout, 2, named("X", 0.5f), ac::Shift::subBank);
        (void)ac::deleteSlot(b, layout, 2, blank, ac::Shift::subBank);
        const auto changed = io::changedSlots(b, before);
        CHECK(changed == std::vector<std::uint8_t>{0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0});
    }
}

TEST_CASE("Edited: every row, or the unlocked rows only", "[interop][actions]")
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
    CHECK_FALSE(ac::differs(now, reference));

    // A locked row kept apart from the preset: edited by every row, not by
    // the unlocked ones.
    set.setRow(0, true);
    now.rows[0] = 0.2f;
    CHECK(ac::differs(now, reference));
    CHECK_FALSE(ac::differs(now, reference, &set));

    // An unlocked edit counts either way; a menu too.
    now.rows[7] = 0.9f;
    CHECK(ac::differs(now, reference, &set));
    now.rows[7] = reference.rows[7];
    now.cells[0] = 2.0f;
    CHECK(ac::differences(now, reference) == 2);
    CHECK(ac::differences(now, reference, &set) == 1);

    // Bit for bit: -0 isn't 0.
    auto zero = reference;
    zero.rows[3] = -0.0f;
    CHECK(ac::differs(zero, reference));
}

TEST_CASE("A panel's Copy, Paste and Init carry the panel's rows and cells only", "[interop][actions]")
{
    const auto& l = ac::toyLayout();
    const auto echo = ac::toyPanel("fx.echo");
    REQUIRE(echo.rows == std::vector<std::size_t>{7}); // the switch isn't the panel's settings
    const auto mod = ac::toyPanel("mod");
    REQUIRE(mod.rows == std::vector<std::size_t>{8});
    REQUIRE(mod.cells == std::vector<std::size_t>{0});

    auto source = io::presetDefaults(l);
    source.rows[6] = 1.0f;  // the echo on
    source.rows[7] = 0.75f; // its time
    source.rows[0] = 0.1f;  // another panel's
    const auto text = ac::copyPanel(l, ac::toyPanelRoot, echo, source);
    CHECK(text.find("fx.echo.time") != std::string::npos);
    CHECK(text.find("fx.echo.on") == std::string::npos);
    CHECK(text.find("osc.a.level") == std::string::npos);

    auto target = io::presetDefaults(l);
    target.rows[0] = 0.6f;
    const auto pasted =
        ac::pastePanel(l, ac::toyPanelRoot, echo, target, std::span<const char>{text.data(), text.size()});
    REQUIRE(pasted.has_value());
    auto expected = target;
    expected.rows[7] = 0.75f;
    CHECK(sameBits(pasted.value_or(io::Patch{}), expected));

    // A menu by key, and back exactly.
    auto modSource = io::presetDefaults(l);
    modSource.rows[8] = 0.3f;
    modSource.cells[0] = 3.0f;
    const auto modText = ac::copyPanel(l, ac::toyPanelRoot, mod, modSource);
    CHECK(modText.find("echo_time") != std::string::npos);
    const auto modPasted =
        ac::pastePanel(l, ac::toyPanelRoot, mod, target, std::span<const char>{modText.data(), modText.size()});
    REQUIRE(modPasted.has_value());
    CHECK(std::bit_cast<std::uint32_t>(modPasted.value_or(io::Patch{}).cells[0]) == std::bit_cast<std::uint32_t>(3.0f));

    // Refused whole: another panel's, cut, not the root, a row missing, a
    // value the codec refuses.
    const auto refused = [&](const std::string& t, const ac::Panel& p)
    {
        return !ac::pastePanel(l, ac::toyPanelRoot, p, target, std::span<const char>{t.data(), t.size()}).has_value();
    };
    CHECK(refused(text, mod));
    CHECK(refused(text.substr(0, text.size() / 2), echo));
    CHECK(refused(ac::copyPanel(l, "other_root", echo, source), echo));
    CHECK(refused(std::string{}, echo));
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

    // Init: the panel's rows at their defaults, the rest as it was.
    const auto init = ac::initPanel(l, echo, source);
    auto initExpected = source;
    initExpected.rows[7] = io::normalise(l.rows[7], 0.25f);
    CHECK(sameBits(init, initExpected));
}

TEST_CASE("Copy To copies rows by pairs", "[interop][actions]")
{
    const auto& l = ac::toyLayout();
    auto p = io::presetDefaults(l);
    p.rows[0] = 0.3f;
    p.rows[1] = 0.75f;
    p.rows[2] = 2.0f / 7.0f;
    const std::vector<std::pair<std::size_t, std::size_t>> aToB{{0, 3}, {1, 4}, {2, 5}};
    const auto c = ac::copyRows(p, aToB);
    auto expected = p;
    expected.rows[3] = p.rows[0];
    expected.rows[4] = p.rows[1];
    expected.rows[5] = p.rows[2];
    CHECK(sameBits(c, expected));
}

TEST_CASE("The instance's clipboard is its own; the process's is shared", "[interop][actions]")
{
    ac::InstanceClipboard first;
    const ac::InstanceClipboard second;
    first.put("one");
    CHECK(first.get() == "one");
    CHECK(second.get().empty());

    ac::ProcessClipboard a;
    const ac::ProcessClipboard b;
    a.put("shared");
    CHECK(b.get() == "shared");
}
