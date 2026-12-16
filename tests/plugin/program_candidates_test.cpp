// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Banks, programs and the session on Brutalis (M1.10 task 2, stage 1;
// docs/interop/banks.md): a bank of Brutalis's presets in each store; a
// program selected plays as its preset file loaded; what a slot keeps after
// an edit; a program selected just before a session restore; the session's
// three candidates, a missing bank file, and a duplicated track.

#include "program_candidates.hpp"

#include "lock_candidates.hpp"
#include "parameter_table.hpp"
#include "preset_file_candidates.hpp"
#include "preset_layout.hpp"
#include "session_layout.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{

namespace io = anoesis::interop;
namespace bk = anoesis::test::bank;
namespace pg = anoesis::test::programs;
namespace pp = anoesis::test::plugin_preset;
namespace pr = anoesis::test::preset;
namespace lk = anoesis::test::locks;

constexpr int block = 64;
constexpr std::uint64_t seed = 21;

bool sameBits(const io::Patch& a, const io::Patch& b)
{
    const auto same = [](float x, float y)
    {
        return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y);
    };
    return a.rows.size() == b.rows.size() && a.cells.size() == b.cells.size() &&
           std::ranges::equal(a.rows, b.rows, same) && std::ranges::equal(a.cells, b.cells, same);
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

/// A random patch that sounds (as task 1's tests make one).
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

/// A bank of 512 playable presets named "Preset <slot>".
bk::Bank playableBank(std::uint64_t s)
{
    bk::Bank b;
    b.name = "Bank " + std::to_string(s);
    b.subBankNames = {"One", "Two", "Three", "Four"};
    b.presets.reserve(bk::slots);
    for (std::size_t k = 0; k < bk::slots; ++k)
    {
        io::Preset p;
        p.meta.name = "Preset " + std::to_string(k + 1);
        p.meta.build = "0.1.0";
        p.patch = playable((s * 1000) + k);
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

std::size_t row(std::string_view id)
{
    return brutalis::rowIndex(id).value_or(0);
}

/// The user's edit of a row, as the editor's drag makes it.
void edit(brutalis::PluginProcessor& p, std::size_t r, float hostValue)
{
    p.beginDrag(r);
    p.drag(r, hostValue);
    p.endDrag(r);
}

pg::BankReader readerOf(const bk::Bank* bank)
{
    return [bank](const std::string& file) -> std::optional<bk::Bank>
    {
        if (bank == nullptr || file != "Bank.brutalis_bank")
        {
            return std::nullopt;
        }
        return *bank;
    };
}

} // namespace

TEST_CASE("Brutalis banks: a bank of 512 presets round-trips in each store", "[plugin][bank]")
{
    const auto& layout = brutalis::presets::layout();
    const auto bank = playableBank(1);
    const auto check = [&](const bk::BankLoad& loaded)
    {
        REQUIRE(loaded.bank.has_value());
        const auto& b = loaded.bank.value_or(bk::Bank{});
        CHECK(loaded.refusedSlots.empty());
        CHECK(loaded.missing == 0);
        REQUIRE(b.presets.size() == bk::slots);
        std::size_t same = 0;
        for (std::size_t s = 0; s < bk::slots; ++s)
        {
            same += (sameBits(b.presets[s].patch, bank.presets[s].patch) &&
                     b.presets[s].meta.name == bank.presets[s].meta.name)
                        ? 1U
                        : 0U;
        }
        CHECK(same == bk::slots);
        CHECK(b.subBankNames == bank.subBankNames);
    };
    check(bk::decodeInline(layout, bytesOf(bk::encodeInline(layout, bank)), brutalis::presets::migrations()));
    check(bk::decodeArchive(layout, bytesOf(bk::encodeArchive(layout, bank, brutalis::presets::extension)),
                            brutalis::presets::migrations()));
}

TEST_CASE("Brutalis banks: a program selected plays as its preset file loaded, to the bit", "[plugin][bank]")
{
    pg::Browser browser{
        .bank = playableBank(2),
        .bankFile = {},
        .current = bk::slots,
        .edits = pg::Edits::keptInSlot,
    };
    const lk::Instance selected{seed, block};
    pg::select(*selected.processor, browser, 136); // "137" in sub-bank 2
    const lk::Instance loaded{seed, block};
    const auto file = io::encodePreset(brutalis::presets::layout(), browser.bank.presets[136]);
    REQUIRE(loaded.processor->loadPreset(bytesOf(file)).preset.has_value());
    const auto a = render(*selected.processor, 200, true);
    const auto b = render(*loaded.processor, 200, true);
    CHECK(sameBits(selected.processor->patch(), loaded.processor->patch()));
    CHECK(a == b);
    CHECK(std::ranges::any_of(a, [](float v) { return v > 0.01f; }));
    CHECK(browser.current == 136);
}

TEST_CASE("Brutalis banks: what a slot keeps after an edit and another selection", "[plugin][bank]")
{
    const auto cutoff = row("filter.a.cutoff");
    for (const auto edits : {pg::Edits::keptInSlot, pg::Edits::dropped})
    {
        pg::Browser browser{
            .bank = playableBank(3),
            .bankFile = {},
            .current = bk::slots,
            .edits = edits,
        };
        const lk::Instance inst{seed, block};
        pg::select(*inst.processor, browser, 5);
        (void)render(*inst.processor, 1, false);
        edit(*inst.processor, cutoff, 0.123f);
        pg::select(*inst.processor, browser, 6);
        (void)render(*inst.processor, 1, false);
        pg::select(*inst.processor, browser, 5);
        (void)render(*inst.processor, 1, false);
        const float back = inst.processor->patch().rows[cutoff];
        if (edits == pg::Edits::keptInSlot)
        {
            CHECK(std::bit_cast<std::uint32_t>(back) == std::bit_cast<std::uint32_t>(0.123f));
        }
        else
        {
            CHECK(std::bit_cast<std::uint32_t>(back) ==
                  std::bit_cast<std::uint32_t>(playableBank(3).presets[5].patch.rows[cutoff]));
        }
    }
}

TEST_CASE("Brutalis banks: a program selected just before a session restore", "[plugin][bank]")
{
    // The host restores a project right after something selected a program
    // (a VST3 host's program parameter, pluginval's state tests set every
    // automatable parameter at random, the Program one included): the load
    // waits in the slot for the next block. Stage 1 found the restore didn't
    // drop it; since stage 2 it does (docs/interop/banks.md#as-built), so the
    // project reopens as saved either way.
    for (const bool reassert : {false, true})
    {
        const lk::Instance inst{seed, block};
        pg::Browser browser{
            .bank = playableBank(4),
            .bankFile = {},
            .current = bk::slots,
            .edits = pg::Edits::dropped,
        };
        pg::select(*inst.processor, browser, 1);
        (void)render(*inst.processor, 1, false);
        const auto saved = pg::saveSession(*inst.processor, browser, pg::SessionKind::currentOnly);
        const auto savedPatch = inst.processor->patch();

        pg::select(*inst.processor, browser, 2); // posted, not yet taken
        (void)pg::restoreSession(*inst.processor, saved, readerOf(nullptr), reassert);
        CHECK(sameBits(inst.processor->patch(), savedPatch)); // the restore, at once
        (void)render(*inst.processor, 1, false);
        // Before stage 2 the next block took the waiting load, the program
        // selected before the restore overwriting it unless the restore
        // posted its own. Now the restore drops it.
        CHECK(sameBits(inst.processor->patch(), savedPatch));
    }
}

TEST_CASE("Brutalis banks: the session's three candidates", "[plugin][bank]")
{
    const auto cutoff = row("filter.a.cutoff");
    const auto fileBank = playableBank(5);

    SECTION("current only: the bank read again from its file, the edited preset as saved")
    {
        const lk::Instance inst{seed, block};
        pg::Browser browser{
            .bank = fileBank,
            .bankFile = "Bank.brutalis_bank",
            .current = bk::slots,
            .edits = pg::Edits::dropped,
        };
        pg::select(*inst.processor, browser, 40);
        (void)render(*inst.processor, 1, false);
        edit(*inst.processor, cutoff, 0.25f);
        const auto session = pg::saveSession(*inst.processor, browser, pg::SessionKind::currentOnly);
        const auto patch = inst.processor->patch();

        const lk::Instance reopened{seed, block};
        const auto found = pg::restoreSession(*reopened.processor, session, readerOf(&fileBank), true);
        CHECK(found.bankFound);
        CHECK_FALSE(found.bankFromSession);
        CHECK(found.browser.current == 40);
        CHECK(sameBits(reopened.processor->patch(), patch));                               // the edit as saved
        CHECK(sameBits(found.browser.bank.presets[40].patch, fileBank.presets[40].patch)); // the slot as on disk

        // The file gone: the session's patch under its name, in its slot.
        const lk::Instance lost{seed, block};
        const auto missing = pg::restoreSession(*lost.processor, session, readerOf(nullptr), true);
        CHECK_FALSE(missing.bankFound);
        CHECK(missing.browser.current == 40);
        CHECK(missing.browser.bank.presets[40].meta.name == "Preset 41");
        CHECK(sameBits(missing.browser.bank.presets[40].patch, patch));
        CHECK(missing.browser.bank.presets[41].meta.name == "Init");
        CHECK(sameBits(lost.processor->patch(), patch));
    }
    SECTION("whole bank: every slot as it was, edits included, with no file")
    {
        const lk::Instance inst{seed, block};
        pg::Browser browser{
            .bank = fileBank,
            .bankFile = "Bank.brutalis_bank",
            .current = bk::slots,
            .edits = pg::Edits::keptInSlot,
        };
        pg::select(*inst.processor, browser, 40);
        (void)render(*inst.processor, 1, false);
        edit(*inst.processor, cutoff, 0.25f);
        pg::select(*inst.processor, browser, 41); // the edit kept in slot 40
        (void)render(*inst.processor, 1, false);
        const auto session = pg::saveSession(*inst.processor, browser, pg::SessionKind::wholeBank);

        const lk::Instance reopened{seed, block};
        const auto restored = pg::restoreSession(*reopened.processor, session, readerOf(nullptr), true);
        CHECK(restored.bankFromSession);
        CHECK(restored.browser.current == 41);
        CHECK(std::bit_cast<std::uint32_t>(restored.browser.bank.presets[40].patch.rows[cutoff]) ==
              std::bit_cast<std::uint32_t>(0.25f));
        std::size_t same = 0;
        for (std::size_t s = 0; s < bk::slots; ++s)
        {
            same += sameBits(restored.browser.bank.presets[s].patch, browser.bank.presets[s].patch) ? 1U : 0U;
        }
        CHECK(same == bk::slots);
        CHECK(sameBits(reopened.processor->patch(), inst.processor->patch()));
        // The processor as built skips the two elements it doesn't know, as
        // whole sections, without counting them.
        CHECK(reopened.processor->lastLoad().unknown == 0);
    }
    SECTION("changed slots: the bank file's, with the slots this instance changed over it")
    {
        const lk::Instance inst{seed, block};
        pg::Browser browser{
            .bank = fileBank,
            .bankFile = "Bank.brutalis_bank",
            .current = bk::slots,
            .edits = pg::Edits::keptInSlot,
        };
        pg::select(*inst.processor, browser, 40);
        (void)render(*inst.processor, 1, false);
        edit(*inst.processor, cutoff, 0.25f);
        pg::select(*inst.processor, browser, 41); // the edit kept in slot 40
        (void)render(*inst.processor, 1, false);
        const auto session = pg::saveSession(*inst.processor, browser, pg::SessionKind::changedSlots, &fileBank);
        const auto current = pg::saveSession(*inst.processor, browser, pg::SessionKind::currentOnly);
        // One preset more than current only.
        CHECK(session.getSize() > current.getSize());
        CHECK(session.getSize() < current.getSize() + 10000);

        const lk::Instance reopened{seed, block};
        const auto found = pg::restoreSession(*reopened.processor, session, readerOf(&fileBank), true);
        CHECK(found.bankFound);
        CHECK(found.browser.current == 41);
        std::size_t same = 0;
        for (std::size_t s = 0; s < bk::slots; ++s)
        {
            same += sameBits(found.browser.bank.presets[s].patch, browser.bank.presets[s].patch) ? 1U : 0U;
        }
        CHECK(same == bk::slots); // slot 40's edit included
        CHECK(std::bit_cast<std::uint32_t>(found.browser.bank.presets[40].patch.rows[cutoff]) ==
              std::bit_cast<std::uint32_t>(0.25f));

        // The file gone: the changed slot and the current one, the rest Init.
        const lk::Instance lost{seed, block};
        const auto missing = pg::restoreSession(*lost.processor, session, readerOf(nullptr), true);
        CHECK_FALSE(missing.bankFound);
        CHECK(sameBits(missing.browser.bank.presets[40].patch, browser.bank.presets[40].patch));
        CHECK(sameBits(missing.browser.bank.presets[41].patch, inst.processor->patch()));
        CHECK(missing.browser.bank.presets[41].meta.name == "Preset 42");
        CHECK(missing.browser.bank.presets[42].meta.name == "Init");
    }
    SECTION("a duplicated track gets the original's session, whichever it is")
    {
        for (const auto kind :
             {pg::SessionKind::currentOnly, pg::SessionKind::changedSlots, pg::SessionKind::wholeBank})
        {
            const lk::Instance inst{seed, block};
            pg::Browser browser{
                .bank = fileBank,
                .bankFile = "Bank.brutalis_bank",
                .current = bk::slots,
                .edits = pg::Edits::keptInSlot,
            };
            pg::select(*inst.processor, browser, 7);
            (void)render(*inst.processor, 1, false);
            const auto session = pg::saveSession(*inst.processor, browser, kind, &fileBank);
            const lk::Instance copy{seed + 1, block};
            const auto restored = pg::restoreSession(*copy.processor, session, readerOf(&fileBank), true);
            CHECK(restored.browser.current == 7);
            CHECK(sameBits(copy.processor->patch(), inst.processor->patch()));
            CHECK(sameBits(restored.browser.bank.presets[7].patch, fileBank.presets[7].patch));
        }
    }
}
