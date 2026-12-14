// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The tails measured (M1.12 task 1, stage 1; docs/plugin/host-contract.md):
// every representative patch and the init patch's longest variants, held 2 s
// and released, at the plugin's real-time factor (2x) and its render factor
// (4x), 48 kHz: the time from the release to the last sample at -96 and
// -120 dBFS and to isAtRest(). Hidden: run in relwithdebinfo with
//   build/relwithdebinfo/tests/render/anoesis_render_tests "[tail-report]"

#include "tail_candidates.hpp"

#include <catch2/catch_test_macros.hpp>

#include <iomanip>
#include <iostream>
#include <vector>

using namespace anoesis::test::render;

TEST_CASE("Tail report: each patch's tail after its last note, and the longest", "[.][tail-report]")
{
    const auto patches = benchmarkPatches();
    std::vector<BenchPatch> rows(patches.begin(), patches.end());
    for (const char* base : {"init-patch", "everything"})
    {
        const auto* p = findPatch(patches, base);
        REQUIRE(p != nullptr);
        const auto longest = longestTails(*p);
        rows.insert(rows.end(), longest.begin(), longest.end());
    }
    std::cout << "| patch | factor | to -96 dBFS (s) | to -120 dBFS (s) | to at rest (s) |\n|---|---|---|---|---|\n"
              << std::fixed << std::setprecision(2);
    for (const auto& p : rows)
    {
        for (const std::size_t factor : {std::size_t{2}, std::size_t{4}})
        {
            const auto t = measureTail(p, {.factor = factor});
            std::cout << "| " << p.base.name << " | " << factor << "x | " << t.above96 << " | " << t.above120 << " | "
                      << (t.reachedRest ? "" : "> ") << t.atRest << " |\n";
        }
    }
    SUCCEED();
}
