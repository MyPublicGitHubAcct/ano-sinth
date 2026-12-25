// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The ladder's solve in SIMD lanes as built (docs/performance/filter-simd.md):
// LadderSolver::solveLanes() is solve() to the bit in every lane, Newton and
// the nested fallback, both saturators, both backends; processFilters() is
// each filter's own process() to the bit, through ramps, modulation,
// response changes, bypass, skip, mono and stereo, one filter or two, Warm
// Drive shared or not, NaN input, Newton's fallback, blocks of 1, 37 and
// 4096 samples and blocks of different lengths; nothing allocates.

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/core/simd.hpp>
#include <anoesis/dsp/filters/ladder_filter.hpp>
#include <anoesis/dsp/filters/ladder_solver.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <vector>

namespace
{

namespace dsp = anoesis::dsp;
namespace simd = anoesis::dsp::simd;
namespace test = anoesis::test;

[[nodiscard]] bool sameBits(float a, float b) noexcept
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

/// Random solves, a quarter of them where Newton falls back (near Nyquist,
/// high k and drive): every lane against LadderSolver::solve(). Returns the
/// lanes that differ in any bit of the solution or the state; counts the
/// fallbacks, checking each against the scalar solve's.
template <typename V, typename Sat>
std::size_t laneMismatches(std::uint32_t seed, std::size_t cases, std::size_t& fallbacks)
{
    std::mt19937 rng{seed};
    std::uniform_real_distribution<float> unit{-1.0f, 1.0f};
    std::uniform_real_distribution<float> fraction{0.0f, 1.0f};
    std::size_t mismatches = 0;
    for (std::size_t c = 0; c < cases; ++c)
    {
        std::array<dsp::LadderState, simd::laneCount> scalar{};
        std::array<float, simd::laneCount> x{};
        std::array<float, simd::laneCount> g{};
        std::array<float, simd::laneCount> k{};
        const bool heavy = c % 4 == 0;
        for (std::size_t l = 0; l < simd::laneCount; ++l)
        {
            const float stateScale = c % 3 == 0 ? 0.01f : 3.0f;
            for (auto& s : scalar[l].s)
            {
                s = unit(rng) * stateScale;
            }
            scalar[l].previousU = unit(rng) * 3.0f;
            x[l] = unit(rng) * (heavy ? 60.0f : 4.0f);
            g[l] = heavy ? 5.0f + (58.0f * fraction(rng)) : 0.0001f + (1.0f * fraction(rng));
            k[l] = heavy ? 4.0f + (20.0f * fraction(rng)) : 8.0f * fraction(rng);
        }
        if (c == 1)
        {
            x = {
                std::numeric_limits<float>::quiet_NaN(),
                std::numeric_limits<float>::infinity(),
                -std::numeric_limits<float>::infinity(),
                0.5f,
            };
        }
        dsp::LadderLaneState<V> state;
        for (std::size_t l = 0; l < simd::laneCount; ++l)
        {
            dsp::setLaneState(state, l, scalar[l]);
        }
        dsp::LadderLaneSolution<V> out;
        const auto fell =
            dsp::LadderSolver::solveLanes<Sat>(state, V::load(x.data()), V::load(g.data()), V::load(k.data()), out);
        fallbacks += static_cast<std::size_t>(std::popcount(fell));
        for (std::size_t l = 0; l < simd::laneCount; ++l)
        {
            dsp::LadderSolveStats stats;
            auto st = scalar[l];
            const auto solution = dsp::LadderSolver::solve<Sat>(st, x[l], g[l], k[l], &stats);
            const auto mine = dsp::laneState(state, l);
            bool same = sameBits(solution.u, simd::lane(out.u, l)) && sameBits(st.previousU, mine.previousU) &&
                        stats.fellBack == (((fell >> l) & 1U) != 0U);
            for (std::size_t i = 0; i < 4; ++i)
            {
                same = same && sameBits(solution.y[i], simd::lane(out.y[i], l)) && sameBits(st.s[i], mine.s[i]);
            }
            mismatches += same ? 0 : 1;
        }
    }
    return mismatches;
}

/// A saw at `hz`, `level`, from phase `phase`.
std::vector<float> saw(double hz, double rate, std::size_t n, float level, double phase = 0.0)
{
    std::vector<float> x(n);
    for (auto& v : x)
    {
        v = level * static_cast<float>((2.0 * phase) - 1.0);
        phase += hz / rate;
        phase -= std::floor(phase);
    }
    return x;
}

/// The two filters' control changes at an event, the same calls on the
/// reference and on the filters processed together.
void change(std::size_t event, std::size_t f, dsp::LadderFilter& filter)
{
    const bool a = f == 0;
    switch (event)
    {
    case 0:
        filter.setCutoff(a ? 5000.0f : 700.0f);
        break;
    case 1:
        filter.setResonance(a ? 4.6f : 2.0f);
        filter.setCutoffModulation(a ? -1.0f : 0.7f);
        break;
    case 2:
        filter.setResponse(a ? dsp::FilterResponse::bp12 : dsp::FilterResponse::hp24);
        filter.setResonanceModulation(a ? 1.5f : 0.0f);
        break;
    case 3:
        // The stress: near Nyquist at high k and drive, where Newton falls back.
        filter.setCutoff(a ? 1e6f : 300.0f);
        filter.setResonance(a ? 30.0f : 6.0f);
        filter.setDrive(a ? 60.0f : 16.0f);
        break;
    case 4:
        if (!a)
        {
            filter.setBypassed(true);
        }
        filter.setCutoff(a ? 900.0f : 2000.0f);
        filter.setDrive(a ? 2.0f : 1.0f);
        break;
    case 5:
        if (!a)
        {
            filter.setBypassed(false); // its grid restarts: the two now differ
        }
        break;
    case 6:
        filter.setWarm(false);
        filter.setResponse(a ? dsp::FilterResponse::lp12 : dsp::FilterResponse::bp24);
        // B's grid restarted at event 5, so a change read at its grid points
        // shows whether each filter keeps its own grid.
        filter.setCutoffModulation(a ? 0.4f : -1.2f);
        filter.setResonanceModulation(a ? 0.0f : 2.0f);
        break;
    case 7:
        if (!a)
        {
            filter.setWarm(true); // the two saturators differ: each solves its own lanes
        }
        break;
    default:
        break;
    }
}

constexpr std::array<std::size_t, 8> events{1500, 3333, 7001, 9000, 12345, 14100, 16000, 18000};
constexpr std::size_t length = 20000;

using Channels = std::array<std::vector<float>, 4>; ///< A L, A R, B L, B R

Channels inputs(double rate)
{
    Channels in;
    in[0] = saw(97.0, rate, length, 0.8f);
    in[1] = saw(98.5, rate, length, 0.7f, 0.3);
    in[2] = saw(146.0, rate, length, 0.9f, 0.1);
    in[3] = saw(147.2, rate, length, 0.6f, 0.6);
    in[1][8000] = std::numeric_limits<float>::quiet_NaN();
    in[2][8100] = std::numeric_limits<float>::infinity();
    return in;
}

void setUp(std::size_t f, dsp::LadderFilter& filter)
{
    filter.setCutoff(f == 0 ? 300.0f : 1200.0f);
    filter.setResonance(f == 0 ? 3.0f : 1.0f);
    filter.setDrive(f == 0 ? 3.0f : 1.5f);
}

enum class Mode : std::uint8_t
{
    alone,    ///< each filter's own process(): the reference
    together, ///< processFilters()
};

/// Which filters run: both, or only A (B never processed).
enum class Filters : std::uint8_t
{
    both,
    onlyA,
};

/// The two filters through the events, in blocks of `blockSize`.
template <typename V = simd::Floats>
Channels render(const Channels& in, double rate, std::size_t channels, std::size_t blockSize, Mode mode,
                Filters which = Filters::both)
{
    std::array<dsp::LadderFilter, 2> filters{};
    std::array<test::Buffer, 2> buffers{test::Buffer{channels, length}, test::Buffer{channels, length}};
    for (std::size_t f = 0; f < 2; ++f)
    {
        setUp(f, filters[f]);
        filters[f].prepare({.sampleRate = static_cast<float>(rate), .maxBlockSize = 4096, .numChannels = channels});
        for (std::size_t ch = 0; ch < channels; ++ch)
        {
            std::ranges::copy(in[(2 * f) + ch], buffers[f].channel(ch).begin());
        }
    }
    const bool withB = which == Filters::both;
    std::size_t start = 0;
    for (std::size_t e = 0; e <= events.size(); ++e)
    {
        const std::size_t end = e < events.size() ? events[e] : length;
        for (std::size_t at = start; at < end; at += blockSize)
        {
            const auto n = std::min(blockSize, end - at);
            const auto a = buffers[0].block().subBlock(at, n);
            const auto b = buffers[1].block().subBlock(at, n);
            if (mode == Mode::alone)
            {
                filters[0].process(a);
                if (withB)
                {
                    filters[1].process(b);
                }
            }
            else
            {
                dsp::processFilters<V>(filters[0], &a, filters[1], withB ? &b : nullptr);
            }
        }
        start = end;
        for (std::size_t f = 0; f < 2; ++f)
        {
            change(e, f, filters[f]);
        }
    }
    Channels out;
    for (std::size_t f = 0; f < 2; ++f)
    {
        for (std::size_t ch = 0; ch < channels; ++ch)
        {
            const auto c = buffers[f].channel(ch);
            out[(2 * f) + ch].assign(c.begin(), c.end());
        }
    }
    return out;
}

/// Samples whose bits differ, over every channel.
std::size_t differing(const Channels& a, const Channels& b)
{
    std::size_t n = 0;
    for (std::size_t c = 0; c < 4; ++c)
    {
        if (a[c].size() != b[c].size())
        {
            return std::numeric_limits<std::size_t>::max();
        }
        for (std::size_t i = 0; i < a[c].size(); ++i)
        {
            n += sameBits(a[c][i], b[c][i]) ? 0 : 1;
        }
    }
    return n;
}

} // namespace

TEMPLATE_TEST_CASE("Ladder lanes: solveLanes() is LadderSolver::solve() to the bit in every lane, fallback included",
                   "[dsp][filter][simd]", simd::Floats, simd::portable::Floats)
{
    std::size_t fallbacks = 0;
    CHECK(laneMismatches<TestType, dsp::TanhSaturator>(1, 20000, fallbacks) == 0);
    CHECK(laneMismatches<TestType, dsp::CubicSaturator>(2, 20000, fallbacks) == 0);
    // The heavy quarter reaches the nested solve, so the fallback was tested.
    CHECK(fallbacks > 100);
}

TEST_CASE("Ladder lanes: processFilters() is each filter's own process() to the bit", "[dsp][filter][simd]")
{
    for (const double rate : {44100.0, 96000.0})
    {
        const auto in = inputs(rate);
        for (const std::size_t channels : {std::size_t{2}, std::size_t{1}})
        {
            for (const auto which : {Filters::both, Filters::onlyA})
            {
                const auto reference = render(in, rate, channels, 4096, Mode::alone, which);
                for (const std::size_t blockSize : {std::size_t{4096}, std::size_t{37}, std::size_t{1}})
                {
                    CAPTURE(rate, channels, which == Filters::both, blockSize);
                    CHECK(differing(render(in, rate, channels, blockSize, Mode::together, which), reference) == 0);
                    CHECK(
                        differing(render<simd::portable::Floats>(in, rate, channels, blockSize, Mode::together, which),
                                  reference) == 0);
                }
            }
        }
    }
}

TEST_CASE("Ladder lanes: skip() between processFilters() calls keeps each filter on its own grid",
          "[dsp][filter][simd]")
{
    const double rate = 48000.0;
    const auto in = inputs(rate);
    std::array<dsp::LadderFilter, 2> alone{};
    std::array<dsp::LadderFilter, 2> together{};
    for (std::size_t f = 0; f < 2; ++f)
    {
        setUp(f, alone[f]);
        setUp(f, together[f]);
    }
    const dsp::ProcessSpec spec{.sampleRate = static_cast<float>(rate), .maxBlockSize = 4096, .numChannels = 2};
    for (auto& f : alone)
    {
        f.prepare(spec);
    }
    for (auto& f : together)
    {
        f.prepare(spec);
    }
    std::array<test::Buffer, 2> ref{test::Buffer{2, 64}, test::Buffer{2, 64}};
    std::array<test::Buffer, 2> got{test::Buffer{2, 64}, test::Buffer{2, 64}};
    std::size_t mismatches = 0;
    for (std::size_t block = 0; block < 200; ++block)
    {
        for (std::size_t f = 0; f < 2; ++f)
        {
            for (std::size_t ch = 0; ch < 2; ++ch)
            {
                for (std::size_t i = 0; i < 64; ++i)
                {
                    const float x = in[(2 * f) + ch][(block * 64) + i];
                    ref[f].channel(ch)[i] = x;
                    got[f].channel(ch)[i] = x;
                }
            }
        }
        if (block % 7 == 3)
        {
            // B skipped for 45 samples (off its grid) while A runs alone.
            alone[1].skip(45);
            together[1].skip(45);
            alone[0].process(ref[0].block().subBlock(0, 45));
            const auto first = got[0].block().subBlock(0, 45);
            dsp::processFilters(together[0], &first, together[1], nullptr);
            alone[0].process(ref[0].block().subBlock(45, 19));
            alone[1].process(ref[1].block().subBlock(45, 19));
            const auto restA = got[0].block().subBlock(45, 19);
            const auto restB = got[1].block().subBlock(45, 19);
            dsp::processFilters(together[0], &restA, together[1], &restB);
        }
        else
        {
            alone[0].process(ref[0].block());
            alone[1].process(ref[1].block());
            const auto blockA = got[0].block();
            const auto blockB = got[1].block();
            dsp::processFilters(together[0], &blockA, together[1], &blockB);
        }
        if (block == 100)
        {
            alone[0].setCutoffModulation(1.3f);
            together[0].setCutoffModulation(1.3f);
            for (auto* f : {&alone[1], &together[1]})
            {
                f->setResonance(5.0f);
                f->setCutoffModulation(-0.8f); // B is off A's grid: read at its own grid points
            }
        }
        for (std::size_t f = 0; f < 2; ++f)
        {
            for (std::size_t ch = 0; ch < 2; ++ch)
            {
                for (std::size_t i = 0; i < 64; ++i)
                {
                    mismatches += sameBits(ref[f].channel(ch)[i], got[f].channel(ch)[i]) ? 0 : 1;
                }
            }
        }
    }
    CHECK(mismatches == 0);
    for (std::size_t f = 0; f < 2; ++f)
    {
        CHECK(alone[f].isAtRest() == together[f].isAtRest());
    }
}

TEST_CASE("Ladder lanes: blocks of different lengths, the longer's rest filtered alone", "[dsp][filter][simd]")
{
    const double rate = 48000.0;
    const auto in = inputs(rate);
    std::array<dsp::LadderFilter, 2> alone{};
    std::array<dsp::LadderFilter, 2> together{};
    const dsp::ProcessSpec spec{.sampleRate = static_cast<float>(rate), .maxBlockSize = 4096, .numChannels = 2};
    for (std::size_t f = 0; f < 2; ++f)
    {
        setUp(f, alone[f]);
        setUp(f, together[f]);
        alone[f].prepare(spec);
        together[f].prepare(spec);
    }
    std::array<test::Buffer, 2> ref{test::Buffer{2, 1000}, test::Buffer{2, 1000}};
    std::array<test::Buffer, 2> got{test::Buffer{2, 1000}, test::Buffer{2, 1000}};
    for (std::size_t f = 0; f < 2; ++f)
    {
        for (std::size_t ch = 0; ch < 2; ++ch)
        {
            std::copy_n(in[(2 * f) + ch].begin(), 1000, ref[f].channel(ch).begin());
            std::copy_n(in[(2 * f) + ch].begin(), 1000, got[f].channel(ch).begin());
        }
    }
    alone[0].process(ref[0].block().subBlock(0, 1000));
    alone[1].process(ref[1].block().subBlock(0, 613));
    const auto a = got[0].block().subBlock(0, 1000);
    const auto b = got[1].block().subBlock(0, 613);
    dsp::processFilters(together[0], &a, together[1], &b);
    std::size_t mismatches = 0;
    for (std::size_t f = 0; f < 2; ++f)
    {
        for (std::size_t ch = 0; ch < 2; ++ch)
        {
            for (std::size_t i = 0; i < 1000; ++i)
            {
                mismatches += sameBits(ref[f].channel(ch)[i], got[f].channel(ch)[i]) ? 0 : 1;
            }
        }
    }
    CHECK(mismatches == 0);
}

TEST_CASE("Ladder lanes: processFilters() with neither filter, or both bypassed, changes nothing",
          "[dsp][filter][simd]")
{
    std::array<dsp::LadderFilter, 2> filters{};
    for (auto& f : filters)
    {
        f.prepare({.sampleRate = 48000.0f, .maxBlockSize = 64, .numChannels = 2});
    }
    test::Buffer a{2, 64};
    test::Buffer b{2, 64};
    a.channel(0)[3] = 0.5f;
    b.channel(1)[7] = -0.25f;
    dsp::processFilters(filters[0], nullptr, filters[1], nullptr);
    CHECK(filters[0].isAtRest());
    CHECK(filters[1].isAtRest());
    filters[0].setBypassed(true);
    filters[1].setBypassed(true);
    const auto blockA = a.block();
    const auto blockB = b.block();
    dsp::processFilters(filters[0], &blockA, filters[1], &blockB);
    CHECK(sameBits(a.channel(0)[3], 0.5f));
    CHECK(sameBits(b.channel(1)[7], -0.25f));
    CHECK(filters[0].isAtRest());
    CHECK(filters[1].isAtRest());
}

TEST_CASE("Ladder lanes: processFilters() allocates nothing", "[dsp][filter][simd]")
{
    std::array<dsp::LadderFilter, 2> filters{};
    for (auto& f : filters)
    {
        f.prepare({.sampleRate = 48000.0f, .maxBlockSize = 4096, .numChannels = 2});
    }
    test::Buffer a{2, 4096};
    test::Buffer b{2, 4096};
    const auto x = saw(100.0, 48000.0, 4096, 0.9f);
    std::ranges::copy(x, a.channel(0).begin());
    std::ranges::copy(x, b.channel(1).begin());
    std::size_t allocations = 0;
    {
        const test::AllocationCounter counter;
        const auto blockA = a.block();
        const auto blockB = b.block();
        dsp::processFilters(filters[0], &blockA, filters[1], &blockB);
        filters[0].setCutoff(1e6f);
        filters[0].setResonance(30.0f);
        filters[0].setDrive(60.0f);
        filters[1].setWarm(false);
        dsp::processFilters(filters[0], &blockA, filters[1], &blockB);
        dsp::processFilters<simd::portable::Floats>(filters[0], &blockA, filters[1], &blockB);
        filters[1].skip(100);
        dsp::processFilters(filters[0], &blockA, filters[1], nullptr);
        allocations = counter.count();
    }
    CHECK(allocations == 0);
}
