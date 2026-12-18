// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Banks' measurements (M1.10 task 2, stage 1; docs/interop/banks.md),
// printed as the write-up's tables. Hidden: run in relwithdebinfo with
//   build/relwithdebinfo/tests/plugin/brutalis_plugin_tests_artefacts/RelWithDebInfo/brutalis_plugin_tests
//   "[bank-report]"

#include "program_candidates.hpp"

#include "lock_candidates.hpp"
#include "parameter_table.hpp"
#include "preset_file_candidates.hpp"
#include "preset_layout.hpp"

#include <anoesis/test/uniform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <juce_core/juce_core.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <random>
#include <span>
#include <sstream>
#include <string>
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

constexpr int runs = 7;
using Clock = std::chrono::steady_clock;

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

template <typename F>
double medianMilliseconds(const F& f)
{
    std::vector<double> t;
    t.reserve(runs);
    for (int i = 0; i < runs; ++i)
    {
        const auto start = Clock::now();
        f();
        t.push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
    }
    std::ranges::sort(t);
    return t[t.size() / 2];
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

std::span<const char> bytesOf(const std::string& s)
{
    return {s.data(), s.size()};
}

std::span<const char> bytesOf(const juce::MemoryBlock& m)
{
    return {static_cast<const char*>(m.getData()), m.getSize()};
}

std::size_t gzipped(std::span<const char> bytes)
{
    juce::MemoryOutputStream out;
    {
        juce::GZIPCompressorOutputStream zip{out, 9};
        (void)zip.write(bytes.data(), bytes.size());
    }
    return out.getDataSize();
}

bk::Bank randomBank(std::size_t count)
{
    bk::Bank b;
    b.name = "Report";
    b.subBankNames = {"Leads", "Pads", "Bass", "FX"};
    b.presets.reserve(count);
    for (std::size_t k = 0; k < count; ++k)
    {
        io::Preset p;
        p.meta = io::PresetMetadata{
            .name = "Preset " + std::to_string(k + 1),
            .author = "Anoesis Audio",
            .category = "Lead",
            .comment = "",
            .build = "0.1.0",
        };
        p.patch = pr::randomPatch(pp::layout(), 7000 + k);
        b.presets.push_back(std::move(p));
    }
    return b;
}

std::size_t folderBytes(const juce::File& dir)
{
    std::size_t n = 0;
    for (const auto& f : dir.findChildFiles(juce::File::findFiles, true))
    {
        n += static_cast<std::size_t>(f.getSize());
    }
    return n;
}

juce::File freshFolder()
{
    auto dir = juce::File::createTempFile("bank-report");
    (void)dir.deleteRecursively();
    return dir;
}

} // namespace

TEST_CASE("bank report", "[.bank-report]")
{
    const auto& layout = brutalis::presets::layout();
    const auto ext = brutalis::presets::extension;
    const auto bank = randomBank(bk::slots);

    // Table 1: the stores.
    std::cout << "\n### Table 1: a bank of 512 random presets (Brutalis's layout), median of " << runs << "\n\n";
    std::cout << "| Store | Bytes | Gzipped | Files | Save (ms) | Load (ms) | Presets exact "
                 "|\n|---|---|---|---|---|---|---|\n";
    const auto exact = [&](const bk::BankLoad& l)
    {
        std::size_t n = 0;
        if (l.bank.has_value())
        {
            const auto& b = l.bank.value_or(bk::Bank{});
            for (std::size_t s = 0; s < bk::slots; ++s)
            {
                n += sameBits(b.presets[s].patch, bank.presets[s].patch) ? 1U : 0U;
            }
        }
        return n;
    };
    {
        std::string text;
        const auto save = medianMilliseconds([&] { text = bk::encodeInline(layout, bank); });
        bk::BankLoad loaded;
        const auto load = medianMilliseconds([&] { loaded = bk::decodeInline(layout, bytesOf(text)); });
        std::cout << "| inline (one XML file) | " << text.size() << " | " << gzipped(bytesOf(text)) << " | 1 | "
                  << fixed(save, 1) << " | " << fixed(load, 1) << " | " << exact(loaded) << " |\n";
    }
    {
        juce::MemoryBlock zip;
        const auto save = medianMilliseconds([&] { zip = bk::encodeArchive(layout, bank, ext); });
        bk::BankLoad loaded;
        const auto load = medianMilliseconds([&] { loaded = bk::decodeArchive(layout, bytesOf(zip)); });
        std::cout << "| archive (one zip file) | " << zip.getSize() << " | — | 1 | " << fixed(save, 1) << " | "
                  << fixed(load, 1) << " | " << exact(loaded) << " |\n";
    }
    {
        std::vector<juce::File> dirs;
        const auto save = medianMilliseconds(
            [&]
            {
                dirs.push_back(freshFolder());
                REQUIRE(bk::writeFolder(layout, bank, dirs.back(), ext));
            });
        bk::BankLoad loaded;
        const auto load = medianMilliseconds([&] { loaded = bk::readFolder(layout, dirs.back(), ext); });
        const auto files = dirs.back().findChildFiles(juce::File::findFiles, true).size();
        std::cout << "| folder (four sub-folders) | " << folderBytes(dirs.back()) << " | — | " << files << " | "
                  << fixed(save, 1) << " | " << fixed(load, 1) << " | " << exact(loaded) << " |\n";
        for (const auto& d : dirs)
        {
            (void)d.deleteRecursively();
        }
    }

    // Table 2: damaged bank files.
    constexpr int mutations = 1000;
    const auto small = randomBank(32);
    std::cout << "\n### Table 2: " << mutations
              << " mutated bank files each (32 presets; a quarter each of byte flips, cuts, insertions, deletions)\n\n";
    std::cout
        << "| Store | Refused whole | Loaded, every preset as written | Loaded, presets refused | Loaded, a preset "
           "changed silently | Presets lost per mutation (mean) | Crashes |\n|---|---|---|---|---|---|---|\n";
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
    const auto zip = bk::encodeArchive(layout, small, ext);
    for (const auto store : {bk::Store::inlineXml, bk::Store::archive})
    {
        const auto original = store == bk::Store::inlineXml
                                  ? bk::encodeInline(layout, small)
                                  : std::string{static_cast<const char*>(zip.getData()), zip.getSize()};
        int refused = 0;
        int intact = 0;
        int partial = 0;
        int changed = 0;
        double lost = 0.0;
        for (int i = 0; i < mutations; ++i)
        {
            const auto damaged = mutate(original);
            const auto l = store == bk::Store::inlineXml ? bk::decodeInline(layout, bytesOf(damaged))
                                                         : bk::decodeArchive(layout, bytesOf(damaged));
            if (!l.bank.has_value())
            {
                ++refused;
                lost += static_cast<double>(small.presets.size());
                continue;
            }
            const auto& b = l.bank.value_or(bk::Bank{});
            std::size_t same = 0;
            for (std::size_t s = 0; s < small.presets.size(); ++s)
            {
                same += sameBits(b.presets[s].patch, small.presets[s].patch) ? 1U : 0U;
            }
            const auto missingOrRefused = l.refusedSlots.size() + (l.missing - (bk::slots - small.presets.size()));
            lost += static_cast<double>(missingOrRefused);
            if (same == small.presets.size())
            {
                ++intact;
            }
            else if (same + missingOrRefused >= small.presets.size())
            {
                ++partial;
            }
            else
            {
                ++changed;
            }
        }
        std::cout << "| " << (store == bk::Store::inlineXml ? "inline" : "archive") << " | " << refused << " | "
                  << intact << " | " << partial << " | " << changed << " | "
                  << fixed(lost / static_cast<double>(mutations), 2) << " | 0 |\n";
    }

    // Table 3: the session.
    std::cout << "\n### Table 3: the session (the init patch's instance, then a random preset; median of " << runs
              << ")\n\n";
    std::cout << "| Session | Bytes | Gzipped | Save (ms) | Restore (ms) |\n|---|---|---|---|---|\n";
    const lk::Instance inst{31, 512};
    pg::Browser browser{
        .bank = bank,
        .bankFile = "Report.brutalis_bank",
        .current = bk::slots,
        .edits = pg::Edits::dropped,
    };
    pg::select(*inst.processor, browser, 3);
    {
        juce::AudioBuffer<float> buffer{2, 512};
        juce::MidiBuffer midi;
        inst.processor->processBlock(buffer, midi);
    }
    const auto row = [&](std::string_view name, const auto& save)
    {
        juce::MemoryBlock block;
        const auto saveMs = medianMilliseconds([&] { block = save(); });
        const lk::Instance other{32, 512};
        const auto restoreMs = medianMilliseconds(
            [&] { other.processor->setStateInformation(block.getData(), static_cast<int>(block.getSize())); });
        std::cout << "| " << name << " | " << block.getSize() << " | " << gzipped(bytesOf(block)) << " | "
                  << fixed(saveMs, 2) << " | " << fixed(restoreMs, 2) << " |\n";
    };
    row("as built (rows and menus as sections)",
        [&]
        {
            juce::MemoryBlock b;
            inst.processor->getStateInformation(b);
            return b;
        });
    row("current only (as built + `program`)",
        [&] { return pg::saveSession(*inst.processor, browser, pg::SessionKind::currentOnly); });
    row("changed slots, none changed (as current only)",
        [&] { return pg::saveSession(*inst.processor, browser, pg::SessionKind::changedSlots, &bank); });
    auto edited = browser;
    for (std::size_t s = 0; s < 16; ++s)
    {
        edited.bank.presets[s * 31].patch.rows[0] = 0.5f + (static_cast<float>(s) / 64.0f);
    }
    row("changed slots, 16 changed",
        [&] { return pg::saveSession(*inst.processor, edited, pg::SessionKind::changedSlots, &bank); });
    row("whole bank (as built + `program` + 512 presets)",
        [&] { return pg::saveSession(*inst.processor, browser, pg::SessionKind::wholeBank); });
    row("current only, the preset in D7's format in place of the sections",
        [&]
        {
            juce::MemoryBlock own;
            inst.processor->getStateInformation(own);
            auto xml = juce::AudioProcessor::getXmlFromBinary(own.getData(), static_cast<int>(own.getSize()));
            xml->deleteAllChildElementsWithTagName("rows");
            xml->deleteAllChildElementsWithTagName("menus");
            const auto text = inst.processor->savePreset(io::PresetMetadata{
                .name = "Preset 4",
                .author = "",
                .category = "",
                .comment = "",
                .build = "",
            });
            xml->addChildElement(juce::parseXML(juce::String::fromUTF8(text.c_str())).release());
            juce::MemoryBlock out;
            juce::AudioProcessor::copyXmlToBinary(*xml, out);
            return out;
        });

    // Table 4: selecting a program.
    std::cout << "\n### Table 4: selecting a program (median of " << runs << ", µs)\n\n";
    std::cout << "| From | Message thread (µs) |\n|---|---|\n";
    std::size_t next = 10;
    const auto fromMemory = medianMilliseconds(
        [&]
        {
            pg::select(*inst.processor, browser, next++);
            juce::AudioBuffer<float> buffer{2, 512};
            juce::MidiBuffer midi;
            inst.processor->processBlock(buffer, midi);
        });
    std::cout << "| the bank in memory (one load() and the block that takes it) | " << fixed(fromMemory * 1000.0, 0)
              << " |\n";
    const auto file = io::encodePreset(layout, bank.presets[20]);
    const auto fromFile = medianMilliseconds(
        [&]
        {
            (void)inst.processor->loadPreset(bytesOf(file));
            juce::AudioBuffer<float> buffer{2, 512};
            juce::MidiBuffer midi;
            inst.processor->processBlock(buffer, midi);
        });
    std::cout << "| a preset file read from memory, decoded (loadPreset() and the block) | "
              << fixed(fromFile * 1000.0, 0) << " |\n";
    const auto folder = freshFolder();
    REQUIRE(bk::writeFolder(layout, bank, folder, ext));
    const auto files = folder.findChildFiles(juce::File::findFiles, true, "*" + juce::String{ext.data(), ext.size()});
    std::size_t pick = 0;
    const auto fromDisk = medianMilliseconds(
        [&]
        {
            juce::MemoryBlock data;
            (void)files[static_cast<int>(pick++ % static_cast<std::size_t>(files.size()))].loadFileAsData(data);
            (void)inst.processor->loadPreset(bytesOf(data));
            juce::AudioBuffer<float> buffer{2, 512};
            juce::MidiBuffer midi;
            inst.processor->processBlock(buffer, midi);
        });
    std::cout << "| a preset file read from disk (a folder's) | " << fixed(fromDisk * 1000.0, 0) << " |\n";
    (void)folder.deleteRecursively();

    // Where files go on this machine.
    std::cout << "\n### Table 5: JUCE's per-user folders on this machine\n\n| JUCE location | Path |\n|---|---|\n";
    for (const auto& [name, where] : {
             std::pair{"userApplicationDataDirectory", juce::File::userApplicationDataDirectory},
             std::pair{"userDocumentsDirectory", juce::File::userDocumentsDirectory},
             std::pair{"userMusicDirectory", juce::File::userMusicDirectory},
             std::pair{"commonApplicationDataDirectory", juce::File::commonApplicationDataDirectory},
         })
    {
        std::cout << "| `" << name << "` | `"
                  << juce::File::getSpecialLocation(where).getFullPathName().replace(
                         juce::File::getSpecialLocation(juce::File::userHomeDirectory).getFullPathName(), "~")
                  << "` |\n";
    }
    std::cout << '\n';
}
