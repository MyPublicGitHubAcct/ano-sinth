// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The init patch's and the factory content's measurements (M1.10 task 5,
// stage 1; docs/interop/init-patch.md), printed as the write-up's tables.
// Hidden: run in relwithdebinfo with
//   build/relwithdebinfo/tests/plugin/brutalis_plugin_tests_artefacts/RelWithDebInfo/brutalis_plugin_tests
//   "[init-patch-report]"

#include "init_patch_candidates.hpp"

#include "bank_layout.hpp"
#include "locking.hpp"
#include "parameter_table.hpp"
#include "parameter_text.hpp"
#include "preset_layout.hpp"

#include "bench_patches.hpp"
#include "render_case.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace
{

namespace io = anoesis::interop;
namespace ip = anoesis::test::init_patch;
namespace rd = anoesis::test::render;
namespace bt = brutalis;

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

std::string decibels(double db)
{
    return db <= -199.0 ? std::string{"-inf"} : fixed(db, 1);
}

double median(std::vector<double> v)
{
    if (v.empty())
    {
        return 0.0;
    }
    std::ranges::sort(v);
    return v[v.size() / 2];
}

std::string paramName(anoesis::dsp::engine::Param p, std::uint8_t index)
{
    return "Param " + std::to_string(static_cast<int>(p)) + "[" + std::to_string(index) + "]";
}

std::string shownDefault(const bt::Row& r)
{
    const auto p = bt::initPatch();
    const auto at = static_cast<std::size_t>(&r - bt::parameterTable().rows.data());
    return bt::toText(r, bt::rowValueOf(r, p.rows[at]), false);
}

std::size_t nearest(const ip::Inversion& inv)
{
    return static_cast<std::size_t>(
        std::ranges::count_if(inv.misses, [](const ip::Miss& m) { return m.why == "the nearest the law reaches"; }));
}

std::string valueText(float v)
{
    std::ostringstream s;
    s << std::setprecision(9) << v;
    return s.str();
}

template <typename F>
double millis(const F& f)
{
    std::vector<double> times;
    for (int i = 0; i < 5; ++i)
    {
        const auto t0 = std::chrono::steady_clock::now();
        f();
        times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    return median(times);
}

} // namespace

TEST_CASE("Init patch report", "[.][init-patch-report]")
{
    const auto& rows = bt::parameterTable().rows;

    // Table 1: the row-by-row check.
    {
        const auto checks = ip::defaultChecks();
        std::vector<std::vector<const bt::Row*>> groups(checks.size());
        for (const auto& r : rows)
        {
            groups[ip::checkOf(r.id)].push_back(&r);
        }
        std::cout << "\n### Table 1: the table's defaults, row by row\n\n"
                  << "| Rows | Count | Default (the first row's) | Verdict | Sources |\n|---|---|---|---|---|\n";
        for (std::size_t g = 0; g < checks.size(); ++g)
        {
            std::cout << "| `" << checks[g].rows << "` | " << groups[g].size() << " | "
                      << (groups[g].empty() ? std::string{} : shownDefault(*groups[g].front())) << " | "
                      << checks[g].verdict << " | " << checks[g].sources << " |\n";
        }
        std::size_t placeholders = 0;
        for (const auto& r : rows)
        {
            placeholders += r.placeholder.empty() ? 0U : 1U;
        }
        std::cout << "\nRows " << rows.size() << "; rows carrying a placeholder (law or default) " << placeholders
                  << ".\n";
    }

    // Table 2: the init patch's candidates.
    {
        std::cout << "\n### Table 2: the init patch's candidates\n\n"
                  << "At 48 kHz, 1x, drift 0, seed 1; held 1 s, then 0.5 s released.\n\n"
                  << "| Candidate | A2 alone: peak (dBFS) | RMS (dBFS) | C3 E3 G3 C4: peak | RMS | 16 keys: "
                  << "block of 512 (us, median) |\n|---|---|---|---|---|---|\n";
        for (const auto& c : ip::initCandidates())
        {
            const auto patch = ip::candidatePatch(c);
            const auto one = ip::renderProcessor(patch, 1, {.keys = {45}});
            const auto chord = ip::renderProcessor(patch, 1, {.keys = {48, 52, 55, 60}});
            std::vector<double> times;
            (void)ip::renderProcessor(
                patch, 1,
                {.keys = {36, 43, 48, 52, 55, 59, 60, 62, 64, 67, 69, 71, 72, 74, 76, 79}, .heldSeconds = 2.0}, &times);
            std::cout << "| " << c.name << " | " << decibels(ip::peakDb(one)) << " | " << decibels(ip::rmsDb(one))
                      << " | " << decibels(ip::peakDb(chord)) << " | " << decibels(ip::rmsDb(chord)) << " | "
                      << fixed(median(times), 1) << " |\n";
        }
    }

    // Table 3: the six as presets, against the engine.
    const auto patches = rd::benchmarkPatches();
    {
        std::cout
            << "\n### Table 3: the representative patches as presets\n\n"
            << "Each played with all its keys held 1 s, then 0.5 s released, at 48 kHz, 1x, drift 0, seed 1, "
            << "its tempo; the processor with the preset loaded against the engine with the patch.\n\n"
            << "The preset is the fresh engine's context (freshContext()), then the patch's settings, through the "
            << "table's laws.\n\n"
            << "| Patch | Settings | Exact | No row | Nearest | Moved | Samples differing | Largest difference | "
            << "Difference (dB re the sound) | Peak, all keys (dBFS) | Peak, first key | Preset (bytes) |\n"
            << "|---|---|---|---|---|---|---|---|---|---|---|---|\n";
        std::ostringstream misses;
        for (const auto& b : patches)
        {
            const auto inv = ip::benchAsPreset(b);
            const ip::Play all{.keys = b.keys, .bpm = b.base.bpm};
            const auto engine = ip::renderEngine(b.base.patch, 1, all);
            const auto processor = ip::renderProcessor(inv.patch, 1, all);
            const auto d = ip::compare(processor, engine);
            const ip::Play first{.keys = {b.keys.front()}, .bpm = b.base.bpm};
            const auto firstKey = ip::renderProcessor(inv.patch, 1, first);
            const io::Preset preset{.meta = {.name = b.base.name}, .patch = inv.patch};
            const auto text = io::encodePreset(bt::presets::layout(), preset);
            std::cout << "| " << b.base.name << " | " << inv.settings << " | " << inv.exact << " | " << inv.notARow
                      << " | " << nearest(inv) << " | " << inv.misses.size() - nearest(inv) << " | " << d.differing
                      << " of " << d.samples << " | " << d.maxAbs << " | " << decibels(d.differenceDb) << " | "
                      << decibels(d.peakDb) << " | " << decibels(ip::peakDb(firstKey)) << " | " << text.size()
                      << " |\n";
            for (const auto& m : inv.misses)
            {
                misses << "- " << b.base.name << ": " << paramName(m.param, m.index) << " wanted "
                       << valueText(m.wanted) << ", got " << valueText(m.got) << " (" << m.why << ")\n";
            }
        }
        std::cout << "\nMissed:\n" << misses.str();
    }

    // Table 4: the golden renders' cases through the table.
    {
        std::cout << "\n### Table 4: the golden renders' cases through the table\n\n"
                  << "| Case | Settings | Exact | No row | Missed |\n|---|---|---|---|---|\n";
        std::size_t all = 0;
        std::size_t exact = 0;
        std::size_t none = 0;
        std::size_t missed = 0;
        std::size_t whole = 0;
        const auto cases = rd::referenceCases();
        for (const auto& c : cases)
        {
            const auto inv = ip::invert(c.patch, bt::initPatch());
            std::cout << "| " << c.name << " | " << inv.settings << " | " << inv.exact << " | " << inv.notARow << " | "
                      << inv.misses.size() << " |\n";
            all += inv.settings;
            exact += inv.exact;
            none += inv.notARow;
            missed += inv.misses.size();
            whole += inv.misses.empty() && inv.notARow == 0 ? 1U : 0U;
        }
        std::cout << "| **all " << cases.size() << "** | " << all << " | " << exact << " | " << none << " | " << missed
                  << " |\n\nCases the table reaches whole: " << whole << " of " << cases.size() << ".\n";
    }

    // Table 5: the factory bank.
    {
        const auto presets = ip::examplePresets(patches);
        const auto bank = ip::factoryBank(presets);
        std::cout
            << "\n### Table 5: the factory bank\n\n"
            << "| Written | Bytes | Encode (ms, median of 5) | Decode (ms) | Slots held |\n|---|---|---|---|---|\n";
        for (const bool only : {false, true})
        {
            std::string text;
            const double enc = millis([&] { text = ip::bankText(bank, only); });
            io::BankLoad load;
            const double dec = millis(
                [&] { load = io::decodeBank(bt::banks::layout(), bt::presets::layout(), {text.data(), text.size()}); });
            std::cout << "| " << (only ? "the slots that aren't the init preset" : "every slot") << " | " << text.size()
                      << " | " << fixed(enc, 2) << " | " << fixed(dec, 2) << " | " << (bt::banks::slots - load.missing)
                      << " |\n";
        }
        std::size_t presetBytes = 0;
        for (const auto& p : presets)
        {
            presetBytes += io::encodePreset(bt::presets::layout(), p).size();
        }
        std::cout << "\nThe " << presets.size() << " presets as files: " << presetBytes << " bytes.\n";
    }
}
