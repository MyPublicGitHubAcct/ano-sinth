// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The parameter class and the binding as decided (M1.9 task 1, stage 2;
// docs/interop/parameters.md#as-built): our own parameter class, dirty bits,
// the row's value in its own range. Checked against the stage-1 prototype in
// its decided settings (own + dirty) to the bit, on its toy table.

#include "binding_candidates.hpp"

#include "allocation_counter.hpp"

#include <anoesis/test/uniform.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

namespace bd = anoesis::test::binding;
namespace io = anoesis::interop;
using Catch::Matchers::WithinULP;

namespace
{

constexpr std::size_t rowCount = 225;

io::ParameterKind kindOf(bd::Kind k)
{
    switch (k)
    {
    case bd::Kind::continuous:
        return io::ParameterKind::continuous;
    case bd::Kind::stepped:
        return io::ParameterKind::stepped;
    case bd::Kind::toggle:
        return io::ParameterKind::toggle;
    case bd::Kind::choice:
        return io::ParameterKind::choice;
    }
    return io::ParameterKind::continuous;
}

/// The prototype's toy table as the library's specs.
std::vector<io::ParameterSpec> specsOf(const std::vector<bd::RowSpec>& rows)
{
    std::vector<io::ParameterSpec> specs;
    for (const auto& r : rows)
    {
        io::ParameterSpec s;
        s.id = r.id;
        s.name = r.name;
        s.kind = kindOf(r.kind);
        s.minimum = r.minimum;
        s.maximum = r.maximum;
        s.defaultValue = r.defaultValue;
        s.steps = r.steps;
        specs.push_back(std::move(s));
    }
    return specs;
}

std::vector<bd::Change> drainPrototype(bd::BindingCandidate& b)
{
    std::vector<bd::Change> out;
    b.drain([&](bd::Change c) { out.push_back(c); });
    return out;
}

std::vector<io::ParameterChange> drainLibrary(io::ParameterBinding& b)
{
    std::vector<io::ParameterChange> out;
    b.drain([&](io::ParameterChange c) { out.push_back(c); });
    return out;
}

} // namespace

TEST_CASE("a row's value is the prototype's, to the bit, over its whole range", "[interop][parameters]")
{
    const auto rows = bd::toyTable(10);
    const auto specs = specsOf(rows);
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        for (int i = -10; i <= 1010; ++i)
        {
            const float n = static_cast<float>(i) / 1000.0f;
            CHECK(bd::same(io::denormalise(specs[r], n), bd::denormalise(rows[r], n)));
            const float v = rows[r].minimum + ((rows[r].maximum - rows[r].minimum) * n);
            CHECK(bd::same(io::normalise(specs[r], v), bd::normalise(rows[r], v)));
        }
    }
}

TEST_CASE("a stepped row snaps to its steps, and its values round-trip", "[interop][parameters]")
{
    const io::ParameterSpec octave{
        .id = "osc.octave",
        .name = "Octave",
        .kind = io::ParameterKind::stepped,
        .minimum = -4.0f,
        .maximum = 4.0f,
        .steps = 9,
    };
    for (int step = -4; step <= 4; ++step)
    {
        const auto v = static_cast<float>(step);
        CHECK_THAT(io::denormalise(octave, io::normalise(octave, v)), WithinULP(v, 0));
    }
    CHECK_THAT(io::denormalise(octave, 0.49f), WithinULP(0.0f, 0));
    CHECK_THAT(io::denormalise(octave, 0.44f), WithinULP(0.0f, 0));  // -0.48 rounds to 0
    CHECK_THAT(io::denormalise(octave, 0.43f), WithinULP(-1.0f, 0)); // -0.56 to -1
}

TEST_CASE("a row's range alone converts as its whole spec does, and holds no container", "[interop][parameters]")
{
    // The audio thread converts values through a ParameterRange: a spec's
    // strings and labels are containers, which MSVC's debug library
    // allocates for even when empty.
    static_assert(std::is_trivially_copyable_v<io::ParameterRange>);
    static_assert(std::is_trivially_destructible_v<io::ParameterRange>);
    const auto rows = bd::toyTable(10);
    const auto specs = specsOf(rows);
    for (const auto& spec : specs)
    {
        const io::ParameterRange range = io::rangeOf(spec);
        CHECK(bd::same(io::intervalOf(range), io::intervalOf(spec)));
        for (int i = -10; i <= 1010; ++i)
        {
            const float n = static_cast<float>(i) / 1000.0f;
            CHECK(bd::same(io::denormalise(range, n), io::denormalise(spec, n)));
            CHECK(bd::same(io::valueAt(range, n), io::valueAt(spec, n)));
            const float v = spec.minimum + ((spec.maximum - spec.minimum) * n);
            CHECK(bd::same(io::normalise(range, v), io::normalise(spec, v)));
        }
        CHECK(bd::same(io::valueAt(range, io::normalise(range, spec.defaultValue)), spec.defaultValue));
    }
}

TEST_CASE("parameter IDs: a-z, 0-9, '.' and '_', dotted by section", "[interop][parameters]")
{
    CHECK(io::isValidParameterId("osc.a1.volume"));
    CHECK(io::isValidParameterId("filter_control.cutoff"));
    CHECK(io::isValidParameterId("arp.step.16.hold"));
    CHECK_FALSE(io::isValidParameterId(""));
    CHECK_FALSE(io::isValidParameterId("Osc.volume"));
    CHECK_FALSE(io::isValidParameterId("1osc"));
    CHECK_FALSE(io::isValidParameterId(".osc"));
    CHECK_FALSE(io::isValidParameterId("osc."));
    CHECK_FALSE(io::isValidParameterId("osc..volume"));
    CHECK_FALSE(io::isValidParameterId("osc volume"));
    CHECK_FALSE(io::isValidParameterId("osc-volume"));
}

TEST_CASE("a parameter shows the host what the prototype's did", "[interop][parameters]")
{
    const auto rows = bd::toyTable(rowCount);
    const auto specs = specsOf(rows);
    bd::ToyProcessor a;
    bd::ToyProcessor b;
    const bd::BindingCandidate prototype{a, rows, bd::Settings{}};
    const io::ParameterBinding binding{b, specs};
    REQUIRE(binding.size() == rowCount);
    REQUIRE(b.getParameters().size() == static_cast<int>(rowCount));
    for (std::size_t r = 0; r < rowCount; ++r)
    {
        const auto& p = dynamic_cast<const juce::AudioProcessorParameterWithID&>(prototype.parameter(r));
        const auto& q = binding.parameter(r);
        CHECK(q.paramID == p.paramID);
        CHECK(q.getVersionHint() == 1);
        CHECK(q.getName(64) == p.getName(64));
        CHECK(bd::same(q.getValue(), p.getValue()));
        CHECK(bd::same(q.getDefaultValue(), p.getDefaultValue()));
        CHECK(q.getNumSteps() == p.getNumSteps());
        CHECK(q.isDiscrete() == p.isDiscrete());
        CHECK(q.isBoolean() == p.isBoolean());
        CHECK(b.getParameters()[static_cast<int>(r)] == &q);
    }
}

TEST_CASE("a parameter's text: numbers, On and Off, and a choice's labels", "[interop][parameters]")
{
    const std::vector<io::ParameterSpec> specs{
        {.id = "knob", .name = "Knob", .maximum = 10.0f, .defaultValue = 5.0f},
        {.id = "switch", .name = "Switch", .kind = io::ParameterKind::toggle},
        {
            .id = "menu",
            .name = "Menu",
            .kind = io::ParameterKind::choice,
            .maximum = 2.0f,
            .steps = 3,
            .labels = {"Saw", "Pulse", "Sine"},
        },
        {.id = "plain_menu", .name = "Plain", .kind = io::ParameterKind::choice, .maximum = 3.0f, .steps = 4},
    };
    bd::ToyProcessor processor;
    const io::ParameterBinding binding{processor, specs};
    const auto& knob = binding.parameter(0);
    const auto& toggle = binding.parameter(1);
    const auto& menu = binding.parameter(2);
    const auto& plain = binding.parameter(3);

    CHECK(knob.getText(0.25f, 0) == "2.50");
    CHECK_THAT(knob.getValueForText("7.5"), WithinULP(0.75f, 0));
    CHECK(toggle.getText(1.0f, 0) == "On");
    CHECK(toggle.getText(0.0f, 0) == "Off");
    CHECK_THAT(toggle.getValueForText("on"), WithinULP(1.0f, 0));
    CHECK_THAT(toggle.getValueForText("Off"), WithinULP(0.0f, 0));
    CHECK(menu.getText(0.5f, 0) == "Pulse");
    CHECK(menu.getText(1.0f, 3) == "Sin");
    CHECK_THAT(menu.getValueForText("sine"), WithinULP(1.0f, 0));
    CHECK(plain.getText(1.0f, 0) == "3");
    CHECK_THAT(plain.getValueForText("1"), WithinULP(1.0f / 3.0f, 0));
    for (int i = 0; i <= 2; ++i)
    {
        const float n = io::normalise(specs[2], static_cast<float>(i));
        CHECK_THAT(menu.getValueForText(menu.getText(n, 0)), WithinULP(n, 0));
    }
}

TEST_CASE("a parameter's text it can't read is none, and the host's call keeps the value", "[interop][parameters]")
{
    // A row with its own parsing (M1.11 task 2: a screen reader's typed
    // value must not move a control on text the row can't read).
    const std::vector<io::ParameterSpec> specs{
        {
            .id = "own",
            .name = "Own",
            .maximum = 10.0f,
            .defaultValue = 5.0f,
            .parse = [](std::string_view t, const io::RowValues& /*rows*/) -> std::optional<float>
            {
                if (t == "half")
                {
                    return 5.0f;
                }
                return std::nullopt;
            },
        },
        {.id = "knob", .name = "Knob", .maximum = 10.0f, .defaultValue = 5.0f},
        {.id = "switch", .name = "Switch", .kind = io::ParameterKind::toggle},
    };
    bd::ToyProcessor processor;
    const io::ParameterBinding binding{processor, specs};
    auto& own = binding.parameter(0);
    own.setValue(0.2f);
    CHECK_THAT(own.valueForText(" half ").value_or(-1.0f), WithinULP(0.5f, 0));
    CHECK_FALSE(own.valueForText("loud").has_value());
    CHECK_THAT(own.getValueForText("loud"), WithinULP(0.2f, 0));
    CHECK_THAT(own.getValueForText("half"), WithinULP(0.5f, 0));
    // A kind's own parsing reads anything, as getValueForText() does.
    CHECK_THAT(binding.parameter(1).valueForText("7.5").value_or(-1.0f), WithinULP(0.75f, 0));
    CHECK_THAT(binding.parameter(2).valueForText("on").value_or(-1.0f), WithinULP(1.0f, 0));
}

TEST_CASE("the binding delivers what the prototype delivered, to the bit", "[interop][parameters]")
{
    const auto rows = bd::toyTable(rowCount);
    const auto specs = specsOf(rows);
    bd::ToyProcessor a;
    bd::ToyProcessor b;
    bd::BindingCandidate prototype{a, rows, bd::Settings{}};
    io::ParameterBinding binding{b, specs};

    CHECK(drainLibrary(binding).empty()); // the defaults count as delivered
    std::mt19937 rng{7};                  // NOLINT(bugprone-random-generator-seed): the same changes every run
    const anoesis::test::UniformReal<float> value{.a = -0.1f, .b = 1.1f};
    for (int block = 0; block < 200; ++block)
    {
        const auto changes = static_cast<int>(rng() % 12);
        for (int c = 0; c < changes; ++c)
        {
            const auto r = static_cast<std::size_t>(rng() % rowCount);
            const float v = value(rng);
            prototype.parameter(r).setValueNotifyingHost(v);
            binding.parameter(r).setValueNotifyingHost(v);
        }
        const auto expected = drainPrototype(prototype);
        const auto got = drainLibrary(binding);
        REQUIRE(got.size() == expected.size());
        for (std::size_t i = 0; i < got.size(); ++i)
        {
            CHECK(got[i].row == expected[i].row);
            CHECK(bd::same(got[i].value, expected[i].value));
        }
    }
}

TEST_CASE("two changes in one block arrive as the last, once", "[interop][parameters]")
{
    const auto specs = specsOf(bd::toyTable(rowCount));
    bd::ToyProcessor processor;
    io::ParameterBinding binding{processor, specs};
    binding.parameter(3).setValueNotifyingHost(0.1f);
    binding.parameter(3).setValueNotifyingHost(0.9f);
    binding.parameter(200).setValueNotifyingHost(0.5f);
    const auto changes = drainLibrary(binding);
    REQUIRE(changes.size() == 2);
    CHECK(changes[0].row == 3);
    CHECK_THAT(changes[0].value, WithinULP(io::denormalise(specs[3], 0.9f), 0));
    CHECK(changes[1].row == 200);
    CHECK(drainLibrary(binding).empty());
}

TEST_CASE("draining allocates nothing, whatever changed", "[interop][parameters]")
{
    const auto specs = specsOf(bd::toyTable(rowCount));
    bd::ToyProcessor processor;
    io::ParameterBinding binding{processor, specs};
    for (std::size_t r = 0; r < rowCount; ++r)
    {
        binding.parameter(r).setValueNotifyingHost(0.75f);
    }
    std::size_t delivered = 0;
    std::size_t allocations = 0;
    {
        const anoesis::test::AllocationCounter counter;
        binding.drain([&](io::ParameterChange) { ++delivered; });
        binding.drain([&](io::ParameterChange) { ++delivered; });
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(delivered == rowCount);
}

TEST_CASE("under concurrent writers the audio thread ends with every row's last value",
          "[interop][parameters][threads]")
{
    const auto specs = specsOf(bd::toyTable(128));
    bd::ToyProcessor processor;
    io::ParameterBinding binding{processor, specs};

    std::vector<float> seen(specs.size());
    for (std::size_t r = 0; r < specs.size(); ++r)
    {
        seen[r] = binding.parameter(r).value();
    }
    std::atomic<bool> writing{true};
    std::thread audio{[&]
                      {
                          while (writing.load(std::memory_order_acquire))
                          {
                              binding.drain([&](io::ParameterChange c) { seen[c.row] = c.value; });
                          }
                      }};
    // Two writers on disjoint rows, as a host thread and the message thread,
    // and both on one shared row, which ends at whichever wrote last.
    const auto writer = [&](std::uint32_t seed, std::size_t first)
    {
        std::mt19937 rng{seed};
        const anoesis::test::UniformReal<float> value{.a = 0.0f, .b = 1.0f};
        for (int i = 0; i < 20000; ++i)
        {
            const auto r = first + (static_cast<std::size_t>(rng()) % ((specs.size() / 2) - 1));
            binding.parameter(r).setValueNotifyingHost(value(rng));
            binding.parameter(specs.size() - 1).setValueNotifyingHost(value(rng));
        }
    };
    std::thread a{writer, 1U, std::size_t{0}};
    std::thread b{writer, 2U, specs.size() / 2};
    a.join();
    b.join();
    writing.store(false, std::memory_order_release);
    audio.join();
    binding.drain([&](io::ParameterChange c) { seen[c.row] = c.value; });

    std::size_t wrong = 0;
    for (std::size_t r = 0; r < specs.size(); ++r)
    {
        wrong += bd::same(seen[r], binding.parameter(r).value()) ? 0U : 1U;
    }
    CHECK(wrong == 0);
}

TEST_CASE("a row's own text and parsing, which may read other rows", "[interop][parameters]")
{
    // A rate whose text follows a sync switch (row 1), as a synced knob's does.
    const std::vector<io::ParameterSpec> specs{
        {
            .id = "rate",
            .name = "Rate",
            .text = [](float v, const io::RowValues& rows)
            { return rows.rowValue(1) > 0.5f ? std::string{"synced"} : std::to_string(static_cast<int>(v * 100.0f)); },
            .parse = [](std::string_view t, const io::RowValues& /*rows*/) -> std::optional<float>
            {
                if (t == "half")
                {
                    return 0.5f;
                }
                return std::nullopt;
            },
        },
        {.id = "sync", .name = "Sync", .kind = io::ParameterKind::toggle},
    };
    bd::ToyProcessor processor;
    const io::ParameterBinding binding{processor, specs};
    auto& rate = binding.parameter(0);
    auto& sync = binding.parameter(1);

    CHECK(rate.getText(0.25f, 0) == "25");
    sync.setValueNotifyingHost(1.0f);
    CHECK_THAT(binding.rowValue(1), WithinULP(1.0f, 0));
    CHECK(rate.getText(0.25f, 0) == "synced");
    CHECK(rate.getText(0.25f, 3) == "syn");
    CHECK_THAT(rate.getValueForText(" half "), WithinULP(0.5f, 0));
    // Text it can't read leaves the value as it is.
    rate.setValueNotifyingHost(0.3f);
    CHECK_THAT(rate.getValueForText("fast"), WithinULP(0.3f, 0));
    // A row without its own text keeps its kind's.
    CHECK(sync.getText(1.0f, 0) == "On");
}
