// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The representative patches' CPU cost (M1.8 task 7;
// docs/performance/engine-baselines.md): µs a stereo block of 512 at 48 kHz,
// each patch with its keys held and with none (its idle cost, which the per-
// voice figure subtracts). Hidden. The tracked baselines, every patch at 1x
// and 2x: tools/bench.sh "[engine-patches]". For a profile, the other factors
// and the costliest patches' ablation: tools/bench.sh "[engine-profile]".

#include "bench_patches.hpp"

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <span>

using namespace anoesis::test::render;

namespace
{

constexpr std::size_t blockSize = 512;

void bench(const BenchPatch& p, std::size_t factor, std::size_t notes)
{
    BenchRun run{p, {.factor = factor, .notes = notes, .block = blockSize}};
    BENCHMARK(benchName(p, factor, notes, blockSize))
    {
        return run.block();
    };
}

void bench(std::span<const BenchPatch> patches, std::span<const BenchRow> rows)
{
    for (const auto& r : rows)
    {
        bench(patches[r.patch], r.factor, r.notes);
    }
}

} // namespace

TEST_CASE("The representative patches, CPU, the tracked baselines (M1.8 task 7)", "[!benchmark][engine-patches]")
{
    const auto patches = benchmarkPatches();
    bench(patches, baselineRows(patches));
}

TEST_CASE("The representative patches at 4x, 8x and 16x, CPU (M1.8 task 7)", "[!benchmark][engine-profile]")
{
    const auto patches = benchmarkPatches();
    bench(patches, otherFactorRows(patches));
}

TEST_CASE("The costliest patch's ablation, CPU (M1.8 task 7)", "[!benchmark][engine-profile]")
{
    const auto patches = benchmarkPatches();
    for (const auto* name : {"everything", "modulation"})
    {
        const auto* patch = findPatch(patches, name);
        REQUIRE(patch != nullptr);
        for (const std::size_t factor : {std::size_t{1}, std::size_t{2}})
        {
            bench(*patch, factor, patch->keys.size());
            for (const auto& v : ablations(*patch))
            {
                bench(v, factor, v.keys.size());
            }
        }
    }
}
