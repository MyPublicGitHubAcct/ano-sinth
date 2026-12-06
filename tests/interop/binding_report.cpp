// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The binding prototype's measurements (M1.9 task 1, stage 1;
// docs/interop/parameters.md), printed as the write-up's tables. Hidden: run
// in relwithdebinfo with
//   build/relwithdebinfo/tests/interop/anoesis_interop_tests "[binding-report]"

#include "binding_candidates.hpp"

#include "allocation_counter.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace bd = anoesis::test::binding;

namespace
{

constexpr std::size_t rowCount = 225;
constexpr int runs = 15;

std::vector<bd::Settings> everyCandidate()
{
    std::vector<bd::Settings> all;
    for (const auto m : {bd::Mechanism::own, bd::Mechanism::apvts})
    {
        for (const auto d : {bd::Delivery::dirty, bd::Delivery::poll, bd::Delivery::queue})
        {
            all.push_back(bd::Settings{.mechanism = m, .delivery = d});
        }
    }
    return all;
}

std::string nameOf(const bd::Settings& s)
{
    const std::string m = s.mechanism == bd::Mechanism::own ? "own" : "apvts";
    const std::array<std::string, 3> d{"dirty", "poll", "queue"};
    return m + " + " + d.at(static_cast<std::size_t>(s.delivery));
}

/// The median over `runs` of the mean ns per call of `body` (`iterations` calls),
/// with `setup` run untimed before each call.
template <typename Setup, typename Body>
double medianNs(int iterations, const Setup& setup, const Body& body)
{
    using clock = std::chrono::steady_clock;
    std::vector<double> results;
    for (int r = 0; r < runs; ++r)
    {
        clock::duration total{};
        for (int i = 0; i < iterations; ++i)
        {
            setup();
            const auto t0 = clock::now();
            body();
            total += clock::now() - t0;
        }
        results.push_back(std::chrono::duration<double, std::nano>(total).count() / iterations);
    }
    std::ranges::sort(results);
    return results[results.size() / 2];
}

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

} // namespace

TEST_CASE("binding report", "[.][binding-report]")
{
    const auto table = bd::toyTable(rowCount);
    std::cout << "\n### Table 1: the audio thread's cost per block, " << rowCount << " rows (ns)\n\n"
              << "| Candidate | Nothing changed | One row changed | Every row changed | A host change (host side) |"
                 " Construction (ms) | Allocations |\n|---|---|---|---|---|---|---|\n";
    for (const auto& settings : everyCandidate())
    {
        bd::ToyProcessor processor;
        std::size_t allocations = 0;
        const auto t0 = std::chrono::steady_clock::now();
        auto binding = [&]
        {
            const anoesis::test::AllocationCounter counter;
            auto b = std::make_unique<bd::BindingCandidate>(processor, table, settings);
            allocations = counter.count();
            return b;
        }();
        const double constructionMs =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::size_t sink = 0;
        const auto drain = [&]
        {
            binding->drain([&](bd::Change c) { sink += c.row; });
        };
        float flip = 0.0f;
        const double none = medianNs(2000, [] {}, drain);
        const double one = medianNs(
            2000,
            [&]
            {
                flip = flip > 0.5f ? 0.25f : 0.75f;
                binding->parameter(17).setValueNotifyingHost(flip);
            },
            drain);
        const double all = medianNs(
            200,
            [&]
            {
                flip = flip > 0.5f ? 0.25f : 0.75f;
                for (std::size_t r = 0; r < rowCount; ++r)
                {
                    binding->parameter(r).setValueNotifyingHost(flip);
                }
            },
            drain);
        const double set = medianNs(
            2000, [] {},
            [&]
            {
                flip = flip > 0.5f ? 0.25f : 0.75f;
                binding->parameter(17).setValueNotifyingHost(flip);
            });
        drain();
        std::cout << "| " << nameOf(settings) << " | " << fixed(none, 0) << " | " << fixed(one, 0) << " | "
                  << fixed(all, 0) << " | " << fixed(set, 0) << " | " << fixed(constructionMs, 2) << " | "
                  << allocations << " |\n";
        CHECK(sink > 0);
        CHECK(binding->dropped() == 0);
    }
}
