// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The tail measurement itself (M1.12 task 1, stage 1;
// docs/plugin/host-contract.md): a released note comes to rest, its tail
// follows its release, and the variants lengthen what they say they do.

#include "tail_candidates.hpp"

#include <catch2/catch_test_macros.hpp>

using namespace anoesis::test::render;

namespace
{

const BenchPatch& initPatch(const std::vector<BenchPatch>& patches)
{
    const auto* p = findPatch(patches, "init-patch");
    REQUIRE(p != nullptr);
    return *p;
}

} // namespace

TEST_CASE("The tail: the init patch released comes to rest, its -120 dB time before its rest",
          "[render][tail-candidates]")
{
    const auto patches = benchmarkPatches();
    const auto tail = measureTail(initPatch(patches), {.holdSeconds = 0.5, .capSeconds = 60.0});
    CHECK(tail.reachedRest);
    CHECK(tail.above96 > 0.0);
    CHECK(tail.above96 <= tail.above120);
    CHECK(tail.above120 <= tail.atRest);
}

TEST_CASE("The tail: a 25 s release sounds for at least 1 s more than the patch's own, and the variants are named",
          "[render][tail-candidates]")
{
    const auto patches = benchmarkPatches();
    const auto& init = initPatch(patches);
    const auto variants = longestTails(init);
    REQUIRE(variants.size() == 4);
    CHECK(variants[0].base.name == "init-patch + release 25 s");
    CHECK(variants[3].base.name == "init-patch + all three");
    const TailSettings quick{.holdSeconds = 0.5, .capSeconds = 60.0};
    const auto own = measureTail(init, quick);
    const auto longer = measureTail(variants[0], quick);
    CHECK(longer.above96 > own.above96 + 1.0);
}
