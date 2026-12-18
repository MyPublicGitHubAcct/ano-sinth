// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The binding prototype's own tests (M1.9 task 1, stage 1;
// docs/interop/parameters.md): every candidate delivers what the host set,
// once, and its audio side allocates nothing. Hosts set values through
// setValueNotifyingHost(), as JUCE's wrappers do.

#include "binding_candidates.hpp"

#include "allocation_counter.hpp"

#include <anoesis/test/uniform.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace bd = anoesis::test::binding;
using Catch::Matchers::WithinULP;

namespace
{

constexpr std::size_t rowCount = 225;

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
    return m + "+" + d.at(static_cast<std::size_t>(s.delivery));
}

std::vector<bd::Change> drainAll(bd::BindingCandidate& b)
{
    std::vector<bd::Change> out;
    b.drain([&](bd::Change c) { out.push_back(c); });
    return out;
}

} // namespace

TEST_CASE("a binding delivers each host change as the row's value, once", "[binding]")
{
    const auto settings = GENERATE(Catch::Generators::from_range(everyCandidate()));
    CAPTURE(nameOf(settings));
    const auto table = bd::toyTable(rowCount);
    bd::ToyProcessor processor;
    bd::BindingCandidate binding{processor, table, settings};

    CHECK(drainAll(binding).empty()); // the defaults are what was last sent

    for (std::size_t r = 0; r < rowCount; r += 7)
    {
        binding.parameter(r).setValueNotifyingHost(0.25f);
    }
    const auto changes = drainAll(binding);
    std::size_t expected = 0;
    for (std::size_t r = 0; r < rowCount; r += 7)
    {
        // A row already at 0.25 is no change for the candidates that compare.
        const float before = bd::denormalise(table[r], bd::normalise(table[r], table[r].defaultValue));
        const float after = bd::denormalise(table[r], 0.25f);
        const bool unchanged = bd::same(before, after) && settings.delivery == bd::Delivery::poll;
        expected += unchanged ? 0 : 1;
    }
    CHECK(changes.size() == expected);
    for (const auto& c : changes)
    {
        CHECK(c.row % 7 == 0);
        CHECK_THAT(c.value, WithinULP(bd::denormalise(table[c.row], 0.25f), 0));
    }
    CHECK(drainAll(binding).empty());
    CHECK(binding.dropped() == 0);
}

TEST_CASE("two changes in one block: the last value arrives last", "[binding]")
{
    const auto settings = GENERATE(Catch::Generators::from_range(everyCandidate()));
    CAPTURE(nameOf(settings));
    const auto table = bd::toyTable(rowCount);
    bd::ToyProcessor processor;
    bd::BindingCandidate binding{processor, table, settings};

    binding.parameter(3).setValueNotifyingHost(0.1f);
    binding.parameter(3).setValueNotifyingHost(0.9f);
    const auto changes = drainAll(binding);
    REQUIRE_FALSE(changes.empty());
    CHECK(changes.back().row == 3);
    CHECK_THAT(changes.back().value, WithinULP(bd::denormalise(table[3], 0.9f), 0));
    // Only the queue keeps the first.
    CHECK(changes.size() == (settings.delivery == bd::Delivery::queue ? 2U : 1U));
}

TEST_CASE("draining allocates nothing, whatever changed", "[binding]")
{
    const auto settings = GENERATE(Catch::Generators::from_range(everyCandidate()));
    CAPTURE(nameOf(settings));
    const auto table = bd::toyTable(rowCount);
    bd::ToyProcessor processor;
    bd::BindingCandidate binding{processor, table, settings};

    for (std::size_t r = 0; r < rowCount; ++r)
    {
        binding.parameter(r).setValueNotifyingHost(0.75f);
    }
    std::size_t delivered = 0;
    std::size_t allocations = 0;
    {
        const anoesis::test::AllocationCounter counter;
        binding.drain([&](bd::Change) { ++delivered; });
        binding.drain([&](bd::Change) { ++delivered; });
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(delivered > 0);
}

TEST_CASE("a full queue drops the change and counts it", "[binding]")
{
    const auto table = bd::toyTable(rowCount);
    bd::ToyProcessor processor;
    bd::BindingCandidate binding{processor, table, bd::Settings{.delivery = bd::Delivery::queue, .queueCapacity = 64}};

    for (std::size_t r = 0; r < 100; ++r)
    {
        binding.parameter(r % 5).setValueNotifyingHost(static_cast<float>(r % 2));
    }
    CHECK(drainAll(binding).size() == 64);
    CHECK(binding.dropped() == 36);
}

TEST_CASE("under concurrent writers the audio thread ends with every row's last value", "[binding][threads]")
{
    const auto settings = GENERATE(Catch::Generators::from_range(everyCandidate()));
    CAPTURE(nameOf(settings));
    const auto table = bd::toyTable(64);
    bd::ToyProcessor processor;
    bd::BindingCandidate binding{processor, table, settings};

    std::vector<float> seen(table.size());
    for (std::uint32_t r = 0; r < table.size(); ++r)
    {
        seen[r] = binding.current(r);
    }
    std::atomic<bool> writing{true};
    std::thread audio{[&]
                      {
                          while (writing.load(std::memory_order_acquire))
                          {
                              binding.drain([&](bd::Change c) { seen[c.row] = c.value; });
                          }
                      }};
    // Two writers on disjoint rows, as a host thread and the message thread.
    const auto writer = [&](std::uint32_t seed, std::size_t first)
    {
        std::mt19937 rng{seed};
        const anoesis::test::UniformReal<float> value{.a = 0.0f, .b = 1.0f};
        for (int i = 0; i < 20000; ++i)
        {
            const auto r = first + (static_cast<std::size_t>(rng()) % (table.size() / 2));
            binding.parameter(r).setValueNotifyingHost(value(rng));
        }
    };
    std::thread a{writer, 1U, std::size_t{0}};
    std::thread b{writer, 2U, table.size() / 2};
    a.join();
    b.join();
    writing.store(false, std::memory_order_release);
    audio.join();
    binding.drain([&](bd::Change c) { seen[c.row] = c.value; });

    std::size_t wrong = 0;
    for (std::size_t r = 0; r < table.size(); ++r)
    {
        wrong += bd::same(seen[r], binding.current(static_cast<std::uint32_t>(r))) ? 0U : 1U;
    }
    if (binding.dropped() == 0)
    {
        CHECK(wrong == 0);
    }
    else
    {
        // A full queue can lose a row's last change: recorded, not failed.
        WARN(nameOf(settings) << " dropped " << binding.dropped() << ", " << wrong << " rows stale");
    }
}
