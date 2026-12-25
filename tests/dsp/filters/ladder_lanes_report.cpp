// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The lane-solve prototype's measurements (docs/performance/filter-simd.md),
// printed as the write-up's tables. Hidden: run with
//   build/debug/tests/dsp/anoesis_dsp_tests "[ladder-lanes-report]"
//
//   1. Newton's iterations per sample on each workload, by first guess.
//   2. The lanes' spread: a lane's own iterations against the steps the
//      lane solve takes (the largest of the four lanes').
//   3. Exactness: each candidate against two LadderFilters.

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
#include <iomanip>
#include <iostream>
#include <numbers>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace
{

namespace dsp = anoesis::dsp;
namespace test = anoesis::test;
namespace ll = anoesis::test::ladder_lanes;

constexpr double rate = 96000.0; // 48 kHz at the real-time default, 2x
constexpr std::size_t seconds = 2;
constexpr std::size_t samples = static_cast<std::size_t>(rate) * seconds;

std::string fixed(double v, int places)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(places) << v;
    return s.str();
}

std::string sci(double v)
{
    std::ostringstream s;
    s << std::scientific << std::setprecision(1) << v;
    return s.str();
}

/// The pad's input: eight saws on C3, +-0.3 semitones, a stereo pair.
std::vector<float> padInput(std::uint32_t seed, float drive)
{
    return ll::unisonSaws(samples, rate, 130.81, 8, 0.3, drive, seed);
}

float gainOf(float hz)
{
    return std::tan(std::numbers::pi_v<float> * hz / static_cast<float>(rate));
}

void iterationsTable()
{
    std::cout << "\n### 1. Newton's iterations per sample, by first guess\n\n"
              << "Eight unison saws on C3 (+-0.3 semitones) at 96 kHz, 2 s, one channel, Warm on. Mean iterations "
                 "per sample (the largest, and the samples that fell back to the nested solve).\n\n"
              << "| Workload | Linearised (today) | Previous solution | Extrapolated |\n"
              << "|---|---|---|---|\n";
    for (const auto& w : ll::workloads)
    {
        const auto x = padInput(1, w.drive);
        std::cout << "| " << w.name;
        for (const auto guess : {ll::FirstGuess::linearised, ll::FirstGuess::previous, ll::FirstGuess::extrapolated})
        {
            ll::GuessCounter counter{guess};
            std::uint64_t total = 0;
            std::uint32_t largest = 0;
            for (std::size_t i = 0; i < samples; ++i)
            {
                const auto g = gainOf(ll::cutoffAt(w, static_cast<double>(i) / rate));
                std::uint32_t iterations = 0;
                static_cast<void>(counter.solve<dsp::TanhSaturator>(x[i], g, w.k, iterations));
                total += iterations;
                largest = std::max(largest, iterations);
            }
            std::cout << " | " << fixed(static_cast<double>(total) / static_cast<double>(samples), 2) << " (" << largest
                      << ", " << counter.fallbacks() << ")";
        }
        std::cout << " |\n";
    }
}

/// Four lanes' inputs and settings for one sample.
struct FourLanes
{
    std::array<float, 4> x{};
    std::array<float, 4> g{};
    std::array<float, 4> k{};
};

void spreadTable()
{
    std::cout << "\n### 2. The lanes' spread\n\n"
              << "Four lanes solved together, masked, native backend, at 96 kHz for 2 s. A lane's own mean "
                 "iterations against the steps the lane solve takes (the largest of the four lanes' each sample), "
                 "and what that costs: the steps taken over the lanes' own mean.\n\n"
              << "| Lanes | A lane's iterations | Steps taken | Ratio | Fell back |\n"
              << "|---|---|---|---|---|\n";
    struct Case
    {
        std::string_view name;
        ll::Workload a;
        ll::Workload b;
    };
    const auto& w = ll::workloads;
    const std::array cases{
        Case{.name = "the pad: A L, A R (9.35 kHz), B L, B R (13.2 kHz)", .a = w[0], .b = w[1]},
        Case{.name = "a sweep on A, the arp bass on B", .a = w[2], .b = w[3]},
        Case{.name = "heavy on both", .a = w[4], .b = w[4]},
    };
    for (const auto& c : cases)
    {
        const std::array<std::vector<float>, 4> inputs{
            padInput(1, c.a.drive),
            padInput(2, c.a.drive),
            padInput(3, c.b.drive),
            padInput(4, c.b.drive),
        };
        ll::LaneState<ll::native::Floats> state;
        std::uint64_t own = 0;
        std::uint64_t taken = 0;
        std::uint64_t fellBack = 0;
        for (std::size_t i = 0; i < samples; ++i)
        {
            const double t = static_cast<double>(i) / rate;
            const float ga = gainOf(ll::cutoffAt(c.a, t));
            const float gb = gainOf(ll::cutoffAt(c.b, t));
            const FourLanes in{
                .x = {inputs[0][i], inputs[1][i], inputs[2][i], inputs[3][i]},
                .g = {ga, ga, gb, gb},
                .k = {c.a.k, c.a.k, c.b.k, c.b.k},
            };
            ll::LaneSolution<ll::native::Floats> out;
            std::array<std::uint32_t, ll::laneCount> iterations{};
            fellBack += static_cast<std::uint64_t>(
                std::popcount(ll::solveLanes<ll::native::Floats, dsp::TanhSaturator, ll::Convergence::masked>(
                    state, ll::native::Floats::load(in.x.data()), ll::native::Floats::load(in.g.data()),
                    ll::native::Floats::load(in.k.data()), out, &iterations)));
            std::uint32_t most = 0;
            for (const auto n : iterations)
            {
                own += n;
                most = std::max(most, n);
            }
            taken += most;
        }
        const double perLane = static_cast<double>(own) / static_cast<double>(samples * ll::laneCount);
        const double steps = static_cast<double>(taken) / static_cast<double>(samples);
        std::cout << "| " << c.name << " | " << fixed(perLane, 2) << " | " << fixed(steps, 2) << " | "
                  << fixed(steps / perLane, 2) << " | " << fellBack << " |\n";
    }
}

/// Two LadderFilters, or the pair, over the pad's four channels with a
/// stress section; returns the four outputs.
std::array<std::vector<float>, 4> render(const ll::Settings* settings)
{
    constexpr std::size_t n = 48000;
    const std::array<std::vector<float>, 4> inputs{
        ll::unisonSaws(n, rate, 130.81, 8, 0.3, 1.0f, 1),
        ll::unisonSaws(n, rate, 130.81, 8, 0.3, 1.0f, 2),
        ll::unisonSaws(n, rate, 196.0, 8, 0.25, 1.0f, 3),
        ll::unisonSaws(n, rate, 196.0, 8, 0.25, 1.0f, 4),
    };
    std::array<test::Buffer, 2> buffers{test::Buffer{2, n}, test::Buffer{2, n}};
    for (std::size_t c = 0; c < 4; ++c)
    {
        std::ranges::copy(inputs[c], buffers[c / 2].channel(c % 2).begin());
    }
    const dsp::ProcessSpec spec{.sampleRate = static_cast<float>(rate), .maxBlockSize = 4096, .numChannels = 2};
    const auto configure = [](std::size_t f, auto& filter)
    {
        filter.setCutoff(f == 0 ? 9354.0f : 13228.0f);
        filter.setResonance(f == 0 ? 1.8f : 1.2f);
    };
    const auto modulate = [](std::size_t block, std::size_t f, auto& filter)
    {
        filter.setCutoffModulation(std::sin(static_cast<float>(block) * (f == 0 ? 0.05f : 0.031f)) * 3.0f);
    };
    std::array<dsp::LadderFilter, 2> filters{};
    ll::LadderPair pair{settings != nullptr ? *settings : ll::Settings{}};
    for (std::size_t f = 0; f < 2; ++f)
    {
        configure(f, filters[f]);
        filters[f].prepare(spec);
        configure(f, pair.filter(f));
    }
    pair.prepare(spec);
    for (std::size_t at = 0, block = 0; at < n; at += 32, ++block)
    {
        const auto a = buffers[0].block().subBlock(at, 32);
        const auto b = buffers[1].block().subBlock(at, 32);
        if (settings == nullptr)
        {
            filters[0].process(a);
            filters[1].process(b);
            modulate(block, 0, filters[0]);
            modulate(block, 1, filters[1]);
        }
        else
        {
            pair.process(&a, &b);
            modulate(block, 0, pair.filter(0));
            modulate(block, 1, pair.filter(1));
        }
    }
    std::array<std::vector<float>, 4> out;
    for (std::size_t c = 0; c < 4; ++c)
    {
        const auto ch = buffers[c / 2].channel(c % 2);
        out[c].assign(ch.begin(), ch.end());
    }
    return out;
}

void exactnessTable()
{
    std::cout << "\n### 3. Exactness against two LadderFilters\n\n"
              << "The pad's two stereo filters, each cutoff modulated every 32 samples (+-3 octaves), 0.5 s at 96 "
                 "kHz: samples that differ in any bit, and the largest difference.\n\n"
              << "| Candidate | Samples that differ | Largest difference |\n"
              << "|---|---|---|\n";
    const auto reference = render(nullptr);
    struct Row
    {
        std::string_view name;
        ll::Settings settings;
    };
    const std::array rows{
        Row{.name = "voice, native, masked", .settings = {}},
        Row{.name = "voice, portable, masked", .settings = {.backend = ll::Backend::portable}},
        Row{.name = "stereo, native, masked", .settings = {.layout = ll::Layout::stereo}},
        Row{.name = "voice, native, unmasked", .settings = {.convergence = ll::Convergence::unmasked}},
        Row{.name = "scalar", .settings = {.layout = ll::Layout::scalar}},
    };
    for (const auto& r : rows)
    {
        const auto out = render(&r.settings);
        std::size_t differ = 0;
        double largest = 0.0;
        for (std::size_t c = 0; c < 4; ++c)
        {
            for (std::size_t i = 0; i < out[c].size(); ++i)
            {
                const bool same =
                    std::bit_cast<std::uint32_t>(out[c][i]) == std::bit_cast<std::uint32_t>(reference[c][i]);
                differ += same ? 0 : 1;
                largest = std::max(largest, static_cast<double>(std::fabs(out[c][i] - reference[c][i])));
            }
        }
        std::cout << "| " << r.name << " | " << differ << " of " << (out[0].size() * 4) << " | "
                  << (largest > 0.0 ? sci(largest) : std::string{"0"}) << " |\n";
    }
}

} // namespace

TEST_CASE("Ladder lanes: report", "[.][ladder-lanes-report]")
{
    iterationsTable();
    spreadTable();
    exactnessTable();
    SUCCEED();
}
