// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The row link as decided (M1.9 task 7, stage 2;
// docs/interop/amp-envelope-link.md#as-built): pairs of rows held equal
// while on; a change mirrored quietly unless a load's; the editor's drag in
// both gestures; turning on, each copied row begin, set and end in a row.

#include "binding_candidates.hpp"

#include "allocation_counter.hpp"

#include <anoesis_interop/anoesis_interop.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace bd = anoesis::test::binding;
namespace io = anoesis::interop;

namespace
{

constexpr std::size_t linkRows = 8;

std::vector<io::ParameterSpec> linkSpecs()
{
    std::vector<io::ParameterSpec> specs;
    for (std::size_t r = 0; r < linkRows; ++r)
    {
        io::ParameterSpec s;
        s.id = "test.row_" + std::to_string(r);
        s.name = "Row " + std::to_string(r);
        s.kind = io::ParameterKind::continuous;
        s.minimum = 0.0f;
        s.maximum = 10.0f;
        s.defaultValue = 0.0f;
        specs.push_back(std::move(s));
    }
    return specs;
}

bool sameBits(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

/// What a host hears through JUCE's listener calls, in order.
struct Heard
{
    enum class Kind : std::uint8_t
    {
        begin,
        change,
        end,
    };
    Kind kind = Kind::change;
    int row = 0;

    bool operator==(const Heard&) const = default;
};

class Recorder final : public juce::AudioProcessorListener
{
public:
    std::vector<Heard> heard;

    void audioProcessorParameterChanged(juce::AudioProcessor* /*p*/, int index, float /*value*/) override
    {
        heard.push_back({.kind = Heard::Kind::change, .row = index});
    }
    void audioProcessorChanged(juce::AudioProcessor* /*p*/, const ChangeDetails& /*d*/) override {}
    void audioProcessorParameterChangeGestureBegin(juce::AudioProcessor* /*p*/, int index) override
    {
        heard.push_back({.kind = Heard::Kind::begin, .row = index});
    }
    void audioProcessorParameterChangeGestureEnd(juce::AudioProcessor* /*p*/, int index) override
    {
        heard.push_back({.kind = Heard::Kind::end, .row = index});
    }
};

/// A toy processor's binding, a link pairing rows 1-5 and 2-6, and what the
/// host hears.
struct LinkFixture
{
    std::vector<io::ParameterSpec> specs = linkSpecs();
    bd::ToyProcessor processor;
    io::ParameterBinding binding{processor, specs};
    io::RowLink link{linkRows};
    Recorder host;

    LinkFixture()
    {
        REQUIRE(link.pair(1, 5));
        REQUIRE(link.pair(2, 6));
        processor.addListener(&host);
    }
    ~LinkFixture()
    {
        processor.removeListener(&host);
    }
    LinkFixture(const LinkFixture&) = delete;
    LinkFixture& operator=(const LinkFixture&) = delete;
    LinkFixture(LinkFixture&&) = delete;
    LinkFixture& operator=(LinkFixture&&) = delete;

    [[nodiscard]] float value(std::size_t row) const
    {
        return binding.parameter(row).getValue();
    }
    std::vector<std::uint32_t> drained()
    {
        std::vector<std::uint32_t> rows;
        binding.drain([&](io::ParameterChange c) { rows.push_back(c.row); });
        return rows;
    }
};

} // namespace

TEST_CASE("row link: pairs of rows, each the other's partner", "[interop][link]")
{
    io::RowLink link{linkRows};
    CHECK(link.pairs() == 0);
    CHECK(link.pair(0, 4));
    CHECK(link.pair(3, 7));
    CHECK_FALSE(link.pair(4, 5)); // a row already in a pair
    CHECK_FALSE(link.pair(1, 1)); // a row with itself
    CHECK_FALSE(link.pair(2, linkRows));
    REQUIRE(link.pairs() == 2);
    CHECK(link.rowsOf(0) == std::pair<std::size_t, std::size_t>{0, 4});
    CHECK(link.rowsOf(1) == std::pair<std::size_t, std::size_t>{3, 7});
    CHECK(link.partner(0) == 4);
    CHECK(link.partner(4) == 0);
    CHECK(link.partner(7) == 3);
    CHECK_FALSE(link.partner(1).has_value());
    CHECK_FALSE(link.partner(5).has_value()); // pair(4, 5) linked nothing
    CHECK_FALSE(link.partner(linkRows).has_value());
}

TEST_CASE("row link: an edit mirrors only while on", "[interop][link]")
{
    io::RowLink link{linkRows};
    REQUIRE(link.pair(0, 4));
    CHECK_FALSE(link.on());
    CHECK_FALSE(link.mirrorOf(0).has_value());
    link.setOn(true);
    CHECK(link.on());
    CHECK(link.mirrorOf(0) == 4);
    CHECK(link.mirrorOf(4) == 0);
    CHECK_FALSE(link.mirrorOf(1).has_value());
    link.setOn(false);
    CHECK_FALSE(link.mirrorOf(4).has_value());
}

TEST_CASE("row link: the drain mirrors a change quietly, and a load's not at all", "[interop][link]")
{
    LinkFixture f;
    SECTION("off: nothing mirrored")
    {
        f.binding.parameter(1).setValueNotifyingHost(0.3f);
        for (const auto r : f.drained())
        {
            CHECK_FALSE(f.link.mirrorChange(f.binding, r).has_value());
        }
        CHECK(sameBits(f.value(5), 0.0f));
    }
    SECTION("on: the partner takes the value, the host not told")
    {
        f.link.setOn(true);
        f.binding.parameter(1).setValueNotifyingHost(0.3f);
        f.host.heard.clear();
        const auto rows = f.drained();
        REQUIRE(rows == std::vector<std::uint32_t>{1});
        CHECK(f.link.mirrorChange(f.binding, 1) == 5);
        CHECK(sameBits(f.value(5), 0.3f));
        CHECK(f.host.heard.empty());
        // The partner's change is drained next, and mirrors nothing back.
        const auto next = f.drained();
        REQUIRE(next == std::vector<std::uint32_t>{5});
        CHECK_FALSE(f.link.mirrorChange(f.binding, 5).has_value());
        CHECK(sameBits(f.value(1), 0.3f));
    }
    SECTION("on: a load's change mirrors nothing, once")
    {
        f.link.setOn(true);
        f.link.markLoaded(1);
        f.binding.parameter(1).setValue(0.7f);
        CHECK(f.drained() == std::vector<std::uint32_t>{1});
        CHECK_FALSE(f.link.mirrorChange(f.binding, 1).has_value());
        CHECK(sameBits(f.value(5), 0.0f));
        // The next edit of it mirrors.
        f.binding.parameter(1).setValue(0.6f);
        CHECK(f.drained() == std::vector<std::uint32_t>{1});
        CHECK(f.link.mirrorChange(f.binding, 1) == 5);
        CHECK(sameBits(f.value(5), 0.6f));
    }
    SECTION("a load's mark is taken even while off")
    {
        f.link.markLoaded(2);
        f.binding.parameter(2).setValue(0.4f);
        (void)f.drained();
        CHECK_FALSE(f.link.mirrorChange(f.binding, 2).has_value());
        f.link.setOn(true);
        f.binding.parameter(2).setValue(0.5f);
        (void)f.drained();
        CHECK(f.link.mirrorChange(f.binding, 2) == 6);
    }
    SECTION("an unequal pair: the edit equalises its own row only")
    {
        f.binding.parameter(1).setValue(0.2f);
        f.binding.parameter(2).setValue(0.8f);
        (void)f.drained();
        f.link.setOn(true);
        f.binding.parameter(1).setValue(0.25f);
        (void)f.drained();
        CHECK(f.link.mirrorChange(f.binding, 1) == 5);
        CHECK(sameBits(f.value(5), 0.25f));
        CHECK(sameBits(f.value(6), 0.0f)); // row 2's partner keeps its value
    }
}

TEST_CASE("row link: the editor's drag opens and closes both gestures together", "[interop][link]")
{
    LinkFixture f;
    using K = Heard::Kind;
    SECTION("on")
    {
        f.link.setOn(true);
        f.link.beginEdit(f.binding, 1);
        f.link.edit(f.binding, 1, 0.4f);
        f.link.edit(f.binding, 1, 0.5f);
        f.link.endEdit(f.binding, 1);
        const std::vector<Heard> expected{
            {.kind = K::begin, .row = 1},  {.kind = K::begin, .row = 5},  {.kind = K::change, .row = 1},
            {.kind = K::change, .row = 5}, {.kind = K::change, .row = 1}, {.kind = K::change, .row = 5},
            {.kind = K::end, .row = 1},    {.kind = K::end, .row = 5},
        };
        CHECK(f.host.heard == expected);
        CHECK(sameBits(f.value(5), 0.5f));
    }
    SECTION("off: the dragged row alone")
    {
        f.link.beginEdit(f.binding, 6);
        f.link.edit(f.binding, 6, 0.4f);
        f.link.endEdit(f.binding, 6);
        const std::vector<Heard> expected{
            {.kind = K::begin, .row = 6},
            {.kind = K::change, .row = 6},
            {.kind = K::end, .row = 6},
        };
        CHECK(f.host.heard == expected);
        CHECK(sameBits(f.value(2), 0.0f));
    }
    SECTION("turned off mid-drag: the partner's gesture still closes")
    {
        f.link.setOn(true);
        f.link.beginEdit(f.binding, 5);
        f.link.setOn(false);
        f.link.edit(f.binding, 5, 0.9f);
        f.link.endEdit(f.binding, 5);
        const std::vector<Heard> expected{
            {.kind = K::begin, .row = 5}, {.kind = K::begin, .row = 1}, {.kind = K::change, .row = 5},
            {.kind = K::end, .row = 5},   {.kind = K::end, .row = 1},
        };
        CHECK(f.host.heard == expected);
    }
    SECTION("a partner already at the value isn't told it again")
    {
        f.link.setOn(true);
        f.binding.parameter(1).setValue(0.5f);
        f.binding.parameter(5).setValue(0.5f);
        f.host.heard.clear();
        f.link.beginEdit(f.binding, 1);
        f.link.edit(f.binding, 1, 0.5f);
        f.link.endEdit(f.binding, 1);
        const std::vector<Heard> expected{
            {.kind = K::begin, .row = 1}, {.kind = K::begin, .row = 5}, {.kind = K::change, .row = 1},
            {.kind = K::end, .row = 1},   {.kind = K::end, .row = 5},
        };
        CHECK(f.host.heard == expected);
    }
}

TEST_CASE("row link: turning on copies one side, each changed row begin, set and end in a row", "[interop][link]")
{
    LinkFixture f;
    using K = Heard::Kind;
    f.binding.parameter(1).setValue(0.1f);
    f.binding.parameter(2).setValue(0.2f);
    f.binding.parameter(6).setValue(0.2f); // already equal: not told
    f.binding.parameter(5).setValue(0.9f);
    SECTION("from the first")
    {
        CHECK(f.link.turnOn(f.binding, io::RowLink::Side::first) == 1);
        CHECK(f.link.on());
        const std::vector<Heard> expected{
            {.kind = K::begin, .row = 5},
            {.kind = K::change, .row = 5},
            {.kind = K::end, .row = 5},
        };
        CHECK(f.host.heard == expected);
        CHECK(sameBits(f.value(5), 0.1f));
        CHECK(sameBits(f.value(1), 0.1f));
    }
    SECTION("from the second")
    {
        CHECK(f.link.turnOn(f.binding, io::RowLink::Side::second) == 1);
        const std::vector<Heard> expected{
            {.kind = K::begin, .row = 1},
            {.kind = K::change, .row = 1},
            {.kind = K::end, .row = 1},
        };
        CHECK(f.host.heard == expected);
        CHECK(sameBits(f.value(1), 0.9f));
    }
    SECTION("already on: nothing moves")
    {
        f.link.setOn(true);
        CHECK(f.link.turnOn(f.binding, io::RowLink::Side::first) == 0);
        CHECK(f.host.heard.empty());
        CHECK(sameBits(f.value(5), 0.9f));
    }
    SECTION("turning off moves nothing")
    {
        (void)f.link.turnOn(f.binding, io::RowLink::Side::first);
        f.host.heard.clear();
        f.link.setOn(false);
        CHECK(f.host.heard.empty());
        CHECK(sameBits(f.value(5), 0.1f));
    }
}

TEST_CASE("row link: the audio thread's calls allocate nothing", "[interop][link]")
{
    LinkFixture f;
    f.link.setOn(true);
    std::size_t allocations = 0;
    std::size_t mirrored = 0;
    {
        const anoesis::test::AllocationCounter counter;
        for (int i = 0; i < 100; ++i)
        {
            f.link.markLoaded(2);
            f.binding.parameter(1).setValue(static_cast<float>(i) / 100.0f);
            f.binding.parameter(2).setValue(static_cast<float>(i) / 200.0f);
            f.binding.drain(
                [&](io::ParameterChange c)
                {
                    if (f.link.mirrorChange(f.binding, c.row).has_value())
                    {
                        ++mirrored;
                    }
                });
        }
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(mirrored == 99); // row 1's, but for 0 where its partner already was
}
