// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Tests for the lane-solve prototype (ladder_lanes_candidates.hpp,
// docs/performance/filter-simd.md): the masked lane solve is LadderSolver's
// to the bit, Newton and fallback, on both backends and both saturators;
// the voice pair is two LadderFilters to the bit in every layout, through
// ramps, modulation, response changes, bypass, skip, mono and stereo, NaN
// input, Newton's fallback and blocks of 1, 37 and 4096 samples; unmasked
// convergence stays within Newton's tolerance; nothing allocates.

#include "../support/allocation_counter.hpp"
#include "ladder_lanes_candidates.hpp"

#include <anoesis/dsp/filters/ladder_filter.hpp>
#include <anoesis/dsp/filters/ladder_solver.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <string>
#include <vector>

namespace
{

namespace dsp = anoesis::dsp;
namespace test = anoesis::test;
namespace ll = anoesis::test::ladder_lanes;

[[nodiscard]] bool sameBits(float a, float b) noexcept
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

/// Random solves, some where Newton falls back (near Nyquist, high k and
/// drive): every lane against LadderSolver::solve(). Returns the lanes
/// that differ in any bit (solution, state or iteration count); counts the
/// fallbacks.
template <typename V, typename Sat>
std::size_t laneMismatches(std::uint32_t seed, std::size_t cases, std::size_t& fallbacks)
{
    std::mt19937 rng{seed};
    std::uniform_real_distribution<float> unit{-1.0f, 1.0f};
    std::uniform_real_distribution<float> fraction{0.0f, 1.0f};
    std::size_t mismatches = 0;
    for (std::size_t c = 0; c < cases; ++c)
    {
        std::array<dsp::LadderState, ll::laneCount> scalar{};
        std::array<float, ll::laneCount> x{};
        std::array<float, ll::laneCount> g{};
        std::array<float, ll::laneCount> k{};
        const bool heavy = c % 4 == 0;
        for (std::size_t l = 0; l < ll::laneCount; ++l)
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
        ll::LaneState<V> state;
        for (std::size_t l = 0; l < ll::laneCount; ++l)
        {
            ll::setState(state, l, scalar[l]);
        }
        ll::LaneSolution<V> out;
        std::array<std::uint32_t, ll::laneCount> iterations{};
        const auto fell = ll::solveLanes<V, Sat, ll::Convergence::masked>(state, V::load(x.data()), V::load(g.data()),
                                                                          V::load(k.data()), out, &iterations);
        fallbacks += static_cast<std::size_t>(std::popcount(fell));
        for (std::size_t l = 0; l < ll::laneCount; ++l)
        {
            dsp::LadderSolveStats stats;
            auto st = scalar[l];
            const auto solution = dsp::LadderSolver::solve<Sat>(st, x[l], g[l], k[l], &stats);
            const auto mine = ll::stateOf(state, l);
            bool same = sameBits(solution.u, ll::lane(out.u, l)) && sameBits(st.previousU, mine.previousU) &&
                        stats.newtonIterations == iterations[l];
            for (std::size_t i = 0; i < 4; ++i)
            {
                same = same && sameBits(solution.y[i], ll::lane(out.y[i], l)) && sameBits(st.s[i], mine.s[i]);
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

/// The two filters' control changes at an event, the same calls on a
/// LadderFilter and on the pair's FilterControls.
template <typename F>
void change(std::size_t event, std::size_t f, F& filter)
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
    default:
        break;
    }
}

constexpr std::array<std::size_t, 7> events{1500, 3333, 7001, 9000, 12345, 14100, 16000};
constexpr std::size_t length = 20000;

struct Inputs
{
    std::array<std::vector<float>, 4> x; ///< A L, A R, B L, B R
};

Inputs inputs(double rate)
{
    Inputs in;
    in.x[0] = saw(97.0, rate, length, 0.8f);
    in.x[1] = saw(98.5, rate, length, 0.7f, 0.3);
    in.x[2] = saw(146.0, rate, length, 0.9f, 0.1);
    in.x[3] = saw(147.2, rate, length, 0.6f, 0.6);
    in.x[1][8000] = std::numeric_limits<float>::quiet_NaN();
    in.x[2][8100] = std::numeric_limits<float>::infinity();
    return in;
}

void setUp(std::size_t f, auto& filter)
{
    filter.setCutoff(f == 0 ? 300.0f : 1200.0f);
    filter.setResonance(f == 0 ? 3.0f : 1.0f);
    filter.setDrive(f == 0 ? 3.0f : 1.5f);
}

/// Two LadderFilters, as the voice runs them today.
std::array<std::vector<float>, 4> referenceRender(const Inputs& in, double rate, std::size_t channels,
                                                  std::size_t blockSize)
{
    std::array<dsp::LadderFilter, 2> filters{};
    std::array<test::Buffer, 2> buffers{test::Buffer{channels, length}, test::Buffer{channels, length}};
    for (std::size_t f = 0; f < 2; ++f)
    {
        setUp(f, filters[f]);
        filters[f].prepare({.sampleRate = static_cast<float>(rate), .maxBlockSize = 4096, .numChannels = channels});
        for (std::size_t ch = 0; ch < channels; ++ch)
        {
            std::ranges::copy(in.x[(2 * f) + ch], buffers[f].channel(ch).begin());
        }
    }
    std::size_t start = 0;
    for (std::size_t e = 0; e <= events.size(); ++e)
    {
        const std::size_t end = e < events.size() ? events[e] : length;
        for (std::size_t at = start; at < end; at += blockSize)
        {
            const auto n = std::min(blockSize, end - at);
            for (std::size_t f = 0; f < 2; ++f)
            {
                filters[f].process(buffers[f].block().subBlock(at, n));
            }
        }
        start = end;
        for (std::size_t f = 0; f < 2; ++f)
        {
            change(e, f, filters[f]);
        }
    }
    std::array<std::vector<float>, 4> out;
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

/// The same through the pair.
std::array<std::vector<float>, 4> pairRender(const Inputs& in, double rate, std::size_t channels, std::size_t blockSize,
                                             ll::Settings settings, std::uint64_t* fellBack = nullptr)
{
    ll::LadderPair pair{settings};
    std::array<test::Buffer, 2> buffers{test::Buffer{channels, length}, test::Buffer{channels, length}};
    for (std::size_t f = 0; f < 2; ++f)
    {
        setUp(f, pair.filter(f));
        for (std::size_t ch = 0; ch < channels; ++ch)
        {
            std::ranges::copy(in.x[(2 * f) + ch], buffers[f].channel(ch).begin());
        }
    }
    pair.prepare({.sampleRate = static_cast<float>(rate), .maxBlockSize = 4096, .numChannels = channels});
    std::size_t start = 0;
    for (std::size_t e = 0; e <= events.size(); ++e)
    {
        const std::size_t end = e < events.size() ? events[e] : length;
        for (std::size_t at = start; at < end; at += blockSize)
        {
            const auto n = std::min(blockSize, end - at);
            const auto a = buffers[0].block().subBlock(at, n);
            const auto b = buffers[1].block().subBlock(at, n);
            pair.process(&a, &b);
        }
        start = end;
        for (std::size_t f = 0; f < 2; ++f)
        {
            change(e, f, pair.filter(f));
        }
    }
    if (fellBack != nullptr)
    {
        *fellBack = pair.counts().fellBack;
    }
    std::array<std::vector<float>, 4> out;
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
std::size_t differing(const std::array<std::vector<float>, 4>& a, const std::array<std::vector<float>, 4>& b)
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

ll::Settings settingsOf(ll::Layout layout, ll::Backend backend, std::size_t minLanes = 2)
{
    return {.layout = layout, .backend = backend, .convergence = ll::Convergence::masked, .minLanes = minLanes};
}

} // namespace

TEST_CASE("Ladder lanes: the masked lane solve is LadderSolver's to the bit, fallback included", "[ladder-lanes]")
{
    std::size_t fallbacks = 0;
    CHECK(laneMismatches<ll::native::Floats, dsp::TanhSaturator>(1, 20000, fallbacks) == 0);
    CHECK(laneMismatches<ll::native::Floats, dsp::CubicSaturator>(2, 20000, fallbacks) == 0);
    CHECK(laneMismatches<ll::portable::Floats, dsp::TanhSaturator>(3, 20000, fallbacks) == 0);
    CHECK(laneMismatches<ll::portable::Floats, dsp::CubicSaturator>(4, 20000, fallbacks) == 0);
    // The heavy quarter reaches the nested solve, so the fallback was tested.
    CHECK(fallbacks > 100);
}

TEST_CASE("Ladder lanes: fastTanh over lanes is dsp::fastTanh to the bit", "[ladder-lanes]")
{
    std::mt19937 rng{5}; // NOLINT(bugprone-random-generator-seed): a fixed seed makes the test repeatable
    std::uniform_real_distribution<float> wide{-12.0f, 12.0f};
    std::size_t mismatches = 0;
    for (std::size_t c = 0; c < 50000; ++c)
    {
        std::array<float, ll::laneCount> x{wide(rng), wide(rng) * 0.01f, wide(rng) * 1e-5f, wide(rng)};
        if (c == 0)
        {
            x = {0.0f, -0.0f, 8.6f, -8.6f};
        }
        std::array<float, ll::laneCount> native{};
        std::array<float, ll::laneCount> portable{};
        ll::fastTanh(ll::native::Floats::load(x.data())).store(native.data());
        ll::fastTanh(ll::portable::Floats::load(x.data())).store(portable.data());
        for (std::size_t l = 0; l < ll::laneCount; ++l)
        {
            const float expected = dsp::fastTanh(x[l]);
            mismatches += sameBits(native[l], expected) && sameBits(portable[l], expected) ? 0 : 1;
        }
    }
    CHECK(mismatches == 0);
}

TEST_CASE("Ladder lanes: the voice pair is two LadderFilters to the bit, every layout and block size", "[ladder-lanes]")
{
    for (const double rate : {44100.0, 96000.0})
    {
        const auto in = inputs(rate);
        for (const std::size_t channels : {std::size_t{2}, std::size_t{1}})
        {
            const auto reference = referenceRender(in, rate, channels, 4096);
            for (const std::size_t blockSize : {std::size_t{4096}, std::size_t{37}, std::size_t{1}})
            {
                CAPTURE(rate, channels, blockSize);
                std::uint64_t fellBack = 0;
                CHECK(differing(pairRender(in, rate, channels, blockSize,
                                           settingsOf(ll::Layout::voice, ll::Backend::native), &fellBack),
                                reference) == 0);
                CHECK(fellBack > 0); // the stress reached the nested solve
                CHECK(differing(pairRender(in, rate, channels, blockSize,
                                           settingsOf(ll::Layout::voice, ll::Backend::portable)),
                                reference) == 0);
                CHECK(differing(pairRender(in, rate, channels, blockSize,
                                           settingsOf(ll::Layout::stereo, ll::Backend::native)),
                                reference) == 0);
                CHECK(differing(pairRender(in, rate, channels, blockSize,
                                           settingsOf(ll::Layout::voice, ll::Backend::native, 1)),
                                reference) == 0);
                CHECK(differing(pairRender(in, rate, channels, blockSize,
                                           settingsOf(ll::Layout::scalar, ll::Backend::native)),
                                reference) == 0);
            }
        }
    }
}

TEST_CASE("Ladder lanes: unmasked convergence moves a converged lane by less than Newton's tolerance", "[ladder-lanes]")
{
    const double rate = 96000.0;
    const auto in = inputs(rate);
    const auto reference = referenceRender(in, rate, 2, 4096);
    const ll::Settings unmasked{
        .layout = ll::Layout::voice,
        .backend = ll::Backend::native,
        .convergence = ll::Convergence::unmasked,
        .minLanes = 2,
    };
    const auto out = pairRender(in, rate, 2, 4096, unmasked);
    // The stress segment (drive 60 near Nyquist) is left out: its output is
    // chaotic, so any change of rounding grows. Elsewhere an extra step on a
    // converged lane moves y by about the square of a step under 1e-5,
    // then through the loop's gain.
    float largest = 0.0f;
    for (std::size_t c = 0; c < 4; ++c)
    {
        for (std::size_t i = 0; i < events[3]; ++i)
        {
            largest = std::max(largest, std::fabs(out[c][i] - reference[c][i]));
        }
    }
    CHECK(largest < 1e-5f);
    CHECK(differing(out, reference) > 0); // it isn't the scalar solve
}

TEST_CASE("Ladder lanes: skip() is LadderFilter::skip(), and the pair resumes in step", "[ladder-lanes]")
{
    const double rate = 48000.0;
    const auto in = inputs(rate);
    dsp::LadderFilter a;
    dsp::LadderFilter b;
    ll::LadderPair pair{settingsOf(ll::Layout::voice, ll::Backend::native)};
    for (std::size_t f = 0; f < 2; ++f)
    {
        setUp(f, f == 0 ? a : b);
        setUp(f, pair.filter(f));
    }
    const dsp::ProcessSpec spec{.sampleRate = static_cast<float>(rate), .maxBlockSize = 4096, .numChannels = 2};
    a.prepare(spec);
    b.prepare(spec);
    pair.prepare(spec);
    test::Buffer ra{2, 64};
    test::Buffer rb{2, 64};
    test::Buffer pa{2, 64};
    test::Buffer pb{2, 64};
    std::size_t mismatches = 0;
    for (std::size_t block = 0; block < 200; ++block)
    {
        for (std::size_t ch = 0; ch < 2; ++ch)
        {
            for (std::size_t i = 0; i < 64; ++i)
            {
                const auto at = (block * 64) + i;
                ra.channel(ch)[i] = in.x[ch][at];
                pa.channel(ch)[i] = in.x[ch][at];
                rb.channel(ch)[i] = in.x[2 + ch][at];
                pb.channel(ch)[i] = in.x[2 + ch][at];
            }
        }
        if (block % 7 == 3)
        {
            // B skipped for 45 samples (off its grid), A alone.
            b.skip(45);
            pair.skip(1, 45);
            a.process(ra.block().subBlock(0, 45));
            const auto first = pa.block().subBlock(0, 45);
            pair.process(&first, nullptr);
            a.process(ra.block().subBlock(45, 19));
            b.process(rb.block().subBlock(45, 19));
            const auto restA = pa.block().subBlock(45, 19);
            const auto restB = pb.block().subBlock(45, 19);
            pair.process(&restA, &restB);
        }
        else
        {
            a.process(ra.block());
            b.process(rb.block());
            const auto blockA = pa.block();
            const auto blockB = pb.block();
            pair.process(&blockA, &blockB);
        }
        if (block == 100)
        {
            a.setCutoffModulation(1.3f);
            pair.filter(0).setCutoffModulation(1.3f);
            b.setResonance(5.0f);
            pair.filter(1).setResonance(5.0f);
            // B is off A's grid (the skips): read at B's own grid points.
            b.setCutoffModulation(-0.8f);
            pair.filter(1).setCutoffModulation(-0.8f);
        }
        for (std::size_t ch = 0; ch < 2; ++ch)
        {
            for (std::size_t i = 0; i < 64; ++i)
            {
                mismatches += sameBits(ra.channel(ch)[i], pa.channel(ch)[i]) ? 0 : 1;
                mismatches += sameBits(rb.channel(ch)[i], pb.channel(ch)[i]) ? 0 : 1;
            }
        }
    }
    CHECK(mismatches == 0);
}

TEST_CASE("Ladder lanes: reset() starts the pair over, as a fresh one", "[ladder-lanes]")
{
    const double rate = 48000.0;
    const auto in = inputs(rate);
    const auto settings = settingsOf(ll::Layout::voice, ll::Backend::native);
    const auto render = [&](ll::LadderPair& pair)
    {
        test::Buffer a{2, 2000};
        test::Buffer b{2, 2000};
        for (std::size_t ch = 0; ch < 2; ++ch)
        {
            std::copy_n(in.x[ch].begin(), 2000, a.channel(ch).begin());
            std::copy_n(in.x[2 + ch].begin(), 2000, b.channel(ch).begin());
        }
        const auto blockA = a.block();
        const auto blockB = b.block();
        pair.process(&blockA, &blockB);
        return std::vector<float>(a.channel(1).begin(), a.channel(1).end());
    };
    ll::LadderPair fresh{settings};
    ll::LadderPair used{settings};
    for (auto* p : {&fresh, &used})
    {
        for (std::size_t f = 0; f < 2; ++f)
        {
            setUp(f, p->filter(f));
        }
        p->prepare({.sampleRate = static_cast<float>(rate), .maxBlockSize = 4096, .numChannels = 2});
    }
    static_cast<void>(render(used));
    used.reset();
    const auto expected = render(fresh);
    const auto got = render(used);
    REQUIRE(expected.size() == got.size());
    std::size_t mismatches = 0;
    for (std::size_t i = 0; i < got.size(); ++i)
    {
        mismatches += sameBits(expected[i], got[i]) ? 0 : 1;
    }
    CHECK(mismatches == 0);
}

TEST_CASE("Ladder lanes: the pair allocates nothing while processing", "[ladder-lanes]")
{
    for (const auto backend : {ll::Backend::native, ll::Backend::portable})
    {
        ll::LadderPair pair{settingsOf(ll::Layout::voice, backend)};
        pair.prepare({.sampleRate = 48000.0, .maxBlockSize = 4096, .numChannels = 2});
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
            pair.process(&blockA, &blockB);
            pair.filter(0).setCutoff(1e6f);
            pair.filter(0).setResonance(30.0f);
            pair.filter(0).setDrive(60.0f);
            pair.filter(1).setWarm(false);
            pair.process(&blockA, &blockB);
            pair.skip(1, 100);
            pair.process(&blockA, nullptr);
            allocations = counter.count();
        }
        CHECK(allocations == 0);
    }
}
