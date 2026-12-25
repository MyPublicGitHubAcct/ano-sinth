// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The benchmark patches and their runner (M1.8 task 7, stage 1;
// docs/performance/engine-baselines.md): each patch plays what its name says,
// at a level that doesn't clip, with nothing dropped or repaired, and a timed
// block allocates nothing.

#include "bench_patches.hpp"

#include "../dsp/support/allocation_counter.hpp"

#include <anoesis/dsp/engine/engine_event.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <string>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::render;
using Catch::Matchers::WithinULP;

namespace
{

struct Expected
{
    std::string name;
    std::size_t notes = 0;  ///< sounding after the warm-up, all keys held
    std::size_t voices = 0; ///< oscillator voices sounding (the Voices readout)
    float peakBelow = 1.0f; ///< the output's peak, under this
};

float peakOf(const Buffer& b)
{
    float peak = 0.0f;
    for (std::size_t ch = 0; ch < b.numChannels(); ++ch)
    {
        for (const float x : b.channel(ch))
        {
            peak = std::max(peak, std::abs(x));
        }
    }
    return peak;
}

} // namespace

TEST_CASE("The benchmark patches, in their order", "[render][bench-patches]")
{
    const auto patches = benchmarkPatches();
    std::vector<std::string> names;
    names.reserve(patches.size());
    for (const auto& p : patches)
    {
        names.push_back(p.base.name);
    }
    CHECK(names ==
          std::vector<std::string>{"init", "pad", "arp-bass", "effects", "modulation", "everything", "init-patch"});
    CHECK(findPatch(patches, "pad") == &patches[1]);
    CHECK(findPatch(patches, "nothing") == nullptr);
}

namespace
{

/// The patches' expectations, checked at one factor. Split by factor into two
/// test cases: in a debug build the voice's lane solve is slower than the
/// scalar one (docs/performance/filter-simd.md), and the 14 renders together
/// passed CTest's 600 s limit on a slow machine.
void checkPatchesPlay(std::size_t factor)
{
    // The init patch is one saw per note (the tests' init patch); the pad and everything are four
    // slots of 8 unison voices per note; the bass is one note at a time
    // whatever is held; the modulation patch two slots of 2.
    const auto expected = GENERATE(values<Expected>({
        {"init", 16, 16},
        {"pad", 16, 512},
        {"arp-bass", 1, 3},
        {"effects", 4, 4},
        {"modulation", 16, 64},
        {"everything", 16, 512},
        // The init patch as decided: three of the 16 keys' notes at its own
        // Main Volume, over full scale (+4.3 dBFS; a chord's peak is
        // docs/interop/init-patch.md's table 2), under +6 dBFS.
        {"init-patch", 3, 3, 2.0f},
    }));
    CAPTURE(expected.name, factor);
    const auto patches = benchmarkPatches();
    const auto* patch = findPatch(patches, expected.name);
    REQUIRE(patch != nullptr);

    BenchRun run{*patch, {.factor = factor, .notes = 99}};
    float peak = 0.0f;
    std::size_t notes = 0;
    std::size_t voices = 0;
    for (int i = 0; i < 40; ++i)
    {
        run.block();
        peak = std::max(peak, peakOf(run.output()));
        notes = std::max(notes, run.activeNotes());
        voices = std::max(voices, run.activeVoices());
    }
    CHECK(notes == expected.notes);
    CHECK(voices == expected.voices);
    CHECK(run.activeNotes() == expected.notes);
    CHECK(peak > 0.05f);              // sounding: above -26 dBFS
    CHECK(peak < expected.peakBelow); // and below full scale, or the allowance
    CHECK(run.synth().guardCount() == 0);
    CHECK(run.synth().dropped() == 0);
}

} // namespace

TEST_CASE("Each benchmark patch plays what it says, without clipping, at 1x", "[render][bench-patches]")
{
    checkPatchesPlay(1);
}

TEST_CASE("Each benchmark patch plays what it says, without clipping, at 2x", "[render][bench-patches]")
{
    checkPatchesPlay(2);
}

TEST_CASE("With no notes held, a benchmark patch is silent but for its effects", "[render][bench-patches]")
{
    const auto patches = benchmarkPatches();
    for (const auto& p : patches)
    {
        CAPTURE(p.base.name);
        BenchRun run{p, {.factor = 1, .notes = 0, .warmSeconds = 0.1}};
        run.block();
        CHECK(run.activeNotes() == 0);
        CHECK_THAT(peakOf(run.output()), WithinULP(0.0f, 0)); // nothing plays, so even the effects are silent
    }
}

TEST_CASE("A timed block allocates nothing", "[render][bench-patches]")
{
    const auto patches = benchmarkPatches();
    for (const auto& p : patches)
    {
        CAPTURE(p.base.name);
        BenchRun run{p, {.factor = 2, .notes = 99, .warmSeconds = 0.1}};
        const AllocationCounter counter;
        for (int i = 0; i < 8; ++i)
        {
            run.block();
        }
        CHECK(counter.count() == 0);
    }
}

TEST_CASE("Automation: an event every `every` host samples, at absolute samples, within its range",
          "[render][bench-patches]")
{
    const lib::EngineEvent cutoff{.kind = lib::EventKind::parameter, .param = lib::Param::cutoff};
    lib::EngineEvent wheel{.kind = lib::EventKind::midi};
    wheel.midi = {.kind = lib::MidiKind::controller, .channel = 0, .number = 1, .value = 0};
    const std::vector<Automation> automation{
        {.event = cutoff, .low = 3.0f, .high = 7.0f, .every = 32, .hz = 2.0},
        {.event = wheel, .low = 0.0f, .high = 127.0f, .every = 100, .hz = 1.0},
    };
    std::vector<lib::EngineEvent> out;
    appendAutomation(automation, 1000, 512, 48000.0, out);

    // Cutoff at 1024, 1056, ... 1504 (16); the wheel at 1000, 1100, ... 1500 (6).
    REQUIRE(out.size() == 22);
    CHECK(std::ranges::is_sorted(out, {}, &lib::EngineEvent::offset));
    CHECK(out.front().offset == 0);
    CHECK(out.back().offset == 504);
    std::size_t cutoffs = 0;
    for (const auto& e : out)
    {
        if (e.kind == lib::EventKind::parameter)
        {
            ++cutoffs;
            CHECK((1000 + e.offset) % 32 == 0);
            CHECK(e.value >= 3.0f);
            CHECK(e.value <= 7.0f);
            const double t = static_cast<double>(1000 + e.offset) / 48000.0;
            const double want = 5.0 + (2.0 * std::sin(2.0 * std::numbers::pi * 2.0 * t));
            CHECK(std::abs(e.value - want) < 1e-4);
        }
        else
        {
            CHECK((1000 + e.offset) % 100 == 0);
            CHECK(e.midi.number == 1);
            CHECK(e.midi.value >= 0);
            CHECK(e.midi.value <= 127);
        }
    }
    CHECK(cutoffs == 16);

    // Appends: what was there stays first.
    appendAutomation(automation, 0, 32, 48000.0, out);
    CHECK(out.size() == 22 + 2);
}

TEST_CASE("The ablations each remove one part of the costliest patch", "[render][bench-patches]")
{
    const auto patches = benchmarkPatches();
    const auto* everything = findPatch(patches, "everything");
    REQUIRE(everything != nullptr);
    const auto variants = ablations(*everything);
    REQUIRE(variants.size() >= 4);
    for (const auto& v : variants)
    {
        CAPTURE(v.base.name);
        CHECK(v.base.name.starts_with("everything, "));
        CHECK(v.keys == everything->keys);
        // Each is the patch with settings appended, or with its automation removed.
        const bool moreSettings = v.base.patch.size() > everything->base.patch.size();
        const bool lessAutomation = v.automation.size() < everything->automation.size();
        CHECK(moreSettings != lessAutomation);
        CHECK(std::equal(everything->base.patch.begin(), everything->base.patch.end(), v.base.patch.begin(),
                         [](const Setting& a, const Setting& b)
                         {
                             return a.param == b.param && a.index == b.index &&
                                    std::bit_cast<std::uint32_t>(a.value) == std::bit_cast<std::uint32_t>(b.value);
                         }));
    }
}

TEST_CASE("The tracked baselines: every patch at 1x and 2x, with no keys and all of them", "[render][bench-patches]")
{
    // The project owner, 2026-12-05 (engine-baselines.md, The decision): the
    // 1x and 2x rows are tracked; 4x, 8x and 16x are timed only for a profile.
    const auto patches = benchmarkPatches();
    const auto tracked = baselineRows(patches);
    const auto others = otherFactorRows(patches);

    const auto count = [](const std::vector<BenchRow>& rows, std::size_t patch, std::size_t factor, std::size_t notes)
    {
        return std::ranges::count_if(rows, [&](const BenchRow& r)
                                     { return r.patch == patch && r.factor == factor && r.notes == notes; });
    };
    const auto shape = [&](const std::vector<BenchRow>& rows, std::vector<std::size_t> factors)
    {
        for (const auto& r : rows)
        {
            CHECK(r.patch < patches.size());
            CHECK(std::ranges::find(factors, r.factor) != factors.end());
        }
        for (std::size_t i = 0; i < patches.size(); ++i)
        {
            CAPTURE(patches[i].base.name);
            const bool firstVoice = patches[i].base.name == "init" || patches[i].base.name == "pad";
            for (const auto factor : factors)
            {
                CAPTURE(factor);
                CHECK(count(rows, i, factor, 0) == 1);
                CHECK(count(rows, i, factor, patches[i].keys.size()) == 1);
                // The first voice against the average of 16, where a patch plays 16.
                CHECK(count(rows, i, factor, 1) == (firstVoice ? 1 : 0));
            }
        }
        CHECK(rows.size() == factors.size() * ((2 * patches.size()) + 2));
    };
    shape(tracked, {1, 2});
    shape(others, {4, 8, 16});

    // Every name is the table's row, unique, and ends in " x512" so the table
    // gives the per-sample column.
    CHECK(benchName(patches[0], 2, 16, 512) == "init, 16 keys, 2x x512");
    CHECK(benchName(patches[2], 1, 16, 512) == "arp-bass, 3 keys, 1x x512");
    std::vector<std::string> names;
    for (const auto* rows : {&tracked, &others})
    {
        for (const auto& r : *rows)
        {
            names.push_back(benchName(patches[r.patch], r.factor, r.notes, 512));
            CHECK(names.back().ends_with(" x512"));
        }
    }
    std::ranges::sort(names);
    CHECK(std::ranges::adjacent_find(names) == names.end());
}
