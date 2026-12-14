// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// MIDI control's generic parts as decided (M1.9 task 5, stage 2;
// docs/interop/midi-control.md#as-built): the CC map (one to one, reserved
// CCs, learn, the text), the laws on a spec, the centred bend, pickup, a
// parameter's notification alone, and text in the settings file.

#include <anoesis_interop/anoesis_interop.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace io = anoesis::interop;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinULP;

namespace
{

constexpr std::array<int, 2> reservedPair{1, 64};

std::string nameOf(std::int32_t t)
{
    if (t == -2)
    {
        return "special";
    }
    return t >= 0 && t < 10 ? "row" + std::to_string(t) : std::string{};
}

std::optional<std::int32_t> targetOf(std::string_view name)
{
    if (name == "special")
    {
        return -2;
    }
    if (name.size() == 4 && name.starts_with("row") && name[3] >= '0' && name[3] <= '9')
    {
        return name[3] - '0';
    }
    return std::nullopt;
}

io::ParameterSpec spec(io::ParameterKind kind, float minimum, float maximum, int steps)
{
    io::ParameterSpec s;
    s.id = "test.row";
    s.name = "Row";
    s.kind = kind;
    s.minimum = minimum;
    s.maximum = maximum;
    s.steps = steps;
    return s;
}

/// A temporary folder, removed with everything in it.
struct MidiTemporaryFolder
{
    juce::File folder = juce::File::createTempFile("midi");
    MidiTemporaryFolder()
    {
        REQUIRE(folder.createDirectory());
    }
    ~MidiTemporaryFolder()
    {
        folder.deleteRecursively();
    }
    MidiTemporaryFolder(const MidiTemporaryFolder&) = delete;
    MidiTemporaryFolder& operator=(const MidiTemporaryFolder&) = delete;
    MidiTemporaryFolder(MidiTemporaryFolder&&) = delete;
    MidiTemporaryFolder& operator=(MidiTemporaryFolder&&) = delete;
};

} // namespace

TEST_CASE("CC map: one to one; reserved CCs are never mapped; out of range is none", "[interop][midi]")
{
    io::CcMap map{reservedPair};
    CHECK(map.target(30) == io::CcMap::none);
    CHECK(map.assign(30, 5));
    CHECK(map.target(30) == 5);
    CHECK(map.ccOf(5) == 30);
    // The target moves to its new CC; the CC forgets its old target.
    CHECK(map.assign(31, 5));
    CHECK(map.target(30) == io::CcMap::none);
    CHECK(map.ccOf(5) == 31);
    CHECK(map.assign(31, 6));
    CHECK(map.ccOf(5) == -1);
    CHECK(map.target(31) == 6);
    // Reserved, out of range, none: nothing changes.
    CHECK_FALSE(map.assign(1, 7));
    CHECK_FALSE(map.assign(64, 7));
    CHECK_FALSE(map.assign(128, 7));
    CHECK_FALSE(map.assign(-1, 7));
    CHECK_FALSE(map.assign(40, io::CcMap::none));
    CHECK(map.ccOf(7) == -1);
    CHECK(map.target(-5) == io::CcMap::none);
    CHECK(map.target(200) == io::CcMap::none);
    CHECK(map.isReserved(1));
    CHECK_FALSE(map.isReserved(2));
    map.forget(6);
    CHECK(map.target(31) == io::CcMap::none);
    CHECK(map.assign(2, 8));
    map.clear();
    CHECK(map.target(2) == io::CcMap::none);
}

TEST_CASE("CC map: a learn takes the first CC that isn't reserved, once, and says so", "[interop][midi]")
{
    io::CcMap map{reservedPair};
    REQUIRE(map.assign(74, 3));
    CHECK_FALSE(map.learn(20)); // nothing armed
    map.arm(3);
    CHECK(map.armedTarget() == 3);
    CHECK_FALSE(map.learn(1)); // the wheel: waits
    CHECK_FALSE(map.learn(64));
    CHECK(map.armedTarget() == 3);
    CHECK(map.learn(20));
    CHECK(map.armedTarget() == io::CcMap::none);
    CHECK(map.target(20) == 3);
    CHECK(map.target(74) == io::CcMap::none); // one to one
    CHECK(map.takeLearned());
    CHECK_FALSE(map.takeLearned());
    CHECK_FALSE(map.learn(21)); // taken once
    map.arm(4);
    map.disarm();
    CHECK_FALSE(map.learn(22));
}

TEST_CASE("CC map: the last learn: its CC, its target and the one it displaced, counted", "[interop][midi]")
{
    io::CcMap map{reservedPair};
    const auto none = map.lastLearn();
    CHECK(none.count == 0);
    CHECK(none.cc == -1);
    CHECK(none.target == io::CcMap::none);
    CHECK(none.displaced == io::CcMap::none);

    REQUIRE(map.assign(20, 7));
    map.arm(3);
    REQUIRE(map.learn(20));
    const auto first = map.lastLearn();
    CHECK(first.count == 1);
    CHECK(first.cc == 20);
    CHECK(first.target == 3);
    CHECK(first.displaced == 7);

    // The same CC again for the same target displaces nothing.
    map.arm(3);
    REQUIRE(map.learn(20));
    CHECK(map.lastLearn().count == 2);
    CHECK(map.lastLearn().displaced == io::CcMap::none);

    // A free CC, and a negative target (the plugin's own), round trip.
    map.arm(-5);
    REQUIRE(map.learn(127));
    const auto third = map.lastLearn();
    CHECK(third.count == 3);
    CHECK(third.cc == 127);
    CHECK(third.target == -5);
    CHECK(third.displaced == io::CcMap::none);

    // A learn that doesn't complete leaves it.
    CHECK_FALSE(map.learn(30));
    CHECK(map.lastLearn().count == 3);
}

TEST_CASE("CC map: text round trip, the name lookup the caller's; a load skips what it can't read", "[interop][midi]")
{
    io::CcMap map{reservedPair};
    REQUIRE(map.assign(74, 3));
    REQUIRE(map.assign(5, 0));
    REQUIRE(map.assign(90, -2));
    REQUIRE(map.assign(91, 50)); // a target with no name: left out
    CHECK(map.toText(nameOf) == "5=row0;74=row3;90=special;");

    io::CcMap back{reservedPair};
    CHECK(back.fromText(map.toText(nameOf), targetOf) == 0);
    for (int cc = 0; cc < io::CcMap::ccCount; ++cc)
    {
        const bool named = cc != 91;
        CHECK(back.target(cc) == (named ? map.target(cc) : io::CcMap::none));
    }
    // Skipped: no '=', a CC out of range, reserved, not a number, an unknown
    // name; empty entries are nothing. The last entry for a target wins.
    CHECK(back.fromText("7=row1;;nonsense;200=row2;1=row3;x7=row4;8=nobody;9=row1;10=row5", targetOf) == 5);
    CHECK(back.target(7) == io::CcMap::none);
    CHECK(back.target(9) == 1);
    CHECK(back.target(10) == 5);
    CHECK(back.target(1) == io::CcMap::none);
    CHECK(back.target(74) == io::CcMap::none); // the load replaced the map
    CHECK(back.fromText("", targetOf) == 0);
    CHECK(back.ccOf(5) == -1);
}

TEST_CASE("CC laws: centred at 64 on a bipolar row, linear otherwise; both ends reached", "[interop][midi]")
{
    // A pan, -1 to 1, and asymmetric ranges: 64 is exactly the zero.
    for (const auto& [lo, hi] : {std::pair{-1.0f, 1.0f}, std::pair{-12.0f, 36.0f}, std::pair{-100.0f, 25.0f}})
    {
        const auto row = spec(io::ParameterKind::continuous, lo, hi, 0);
        CHECK(io::isBipolar(row));
        CHECK_THAT(io::hostValueForCc(row, 0), WithinULP(0.0f, 0));
        CHECK_THAT(io::hostValueForCc(row, 127), WithinULP(1.0f, 0));
        // The centre is a float in [0, 1]: denormalised, it is off zero by at
        // most one float step of 1 times the range.
        const double oneStep = static_cast<double>(hi - lo) * 1.2e-7;
        CHECK_THAT(io::denormalise(row, io::hostValueForCc(row, 64)), WithinAbs(0.0, oneStep));
        float before = -1.0f;
        for (int v = 0; v < 128; ++v)
        {
            const float h = io::hostValueForCc(row, v);
            CHECK(h > before);
            before = h;
        }
    }
    const auto unipolar = spec(io::ParameterKind::continuous, 0.0f, 10.0f, 0);
    CHECK_FALSE(io::isBipolar(unipolar));
    CHECK_THAT(io::hostValueForCc(unipolar, 64), WithinULP(64.0f / 127.0f, 0));
    CHECK_THAT(io::hostValueForCc(unipolar, -3), WithinULP(0.0f, 0));
    CHECK_THAT(io::hostValueForCc(unipolar, 300), WithinULP(1.0f, 0));
}

TEST_CASE("CC laws: steps in equal bins, menus over their real entries, a toggle on from 64", "[interop][midi]")
{
    // 4 steps: 32 CC values each.
    const auto stepped = spec(io::ParameterKind::stepped, 0.0f, 3.0f, 4);
    std::array<int, 4> counts{};
    for (int v = 0; v < 128; ++v)
    {
        const auto k = static_cast<std::size_t>(std::lround(io::hostValueForCc(stepped, v) * 3.0f));
        ++counts.at(k);
    }
    CHECK(counts == std::array<int, 4>{32, 32, 32, 32});

    // A menu with room for 16 entries and 5 today: every CC value is one of
    // the five, in equal bins.
    auto menu = spec(io::ParameterKind::choice, 0.0f, 15.0f, 16);
    menu.labels = {"a", "b", "c", "d", "e"};
    std::array<int, 16> entries{};
    for (int v = 0; v < 128; ++v)
    {
        const auto k = static_cast<std::size_t>(std::lround(io::hostValueForCc(menu, v) * 15.0f));
        ++entries.at(k);
    }
    CHECK(entries[0] == 26);
    CHECK(entries[4] == 25);
    CHECK(entries[0] + entries[1] + entries[2] + entries[3] + entries[4] == 128);
    // A menu without labels: over its steps.
    const auto bare = spec(io::ParameterKind::choice, 0.0f, 3.0f, 4);
    CHECK_THAT(io::hostValueForCc(bare, 127), WithinULP(1.0f, 0));

    const auto toggle = spec(io::ParameterKind::toggle, 0.0f, 1.0f, 2);
    CHECK_THAT(io::hostValueForCc(toggle, 63), WithinULP(0.0f, 0));
    CHECK_THAT(io::hostValueForCc(toggle, 64), WithinULP(1.0f, 0));

    // A bipolar stepped row (a semitone knob, -12 to 12): 64 is its zero.
    const auto semis = spec(io::ParameterKind::stepped, -12.0f, 12.0f, 25);
    CHECK(io::isBipolar(semis));
    CHECK_THAT(io::denormalise(semis, io::hostValueForCc(semis, 64)), WithinULP(0.0f, 0));
}

TEST_CASE("CC laws: the bend from a CC is centred: 64 is the bend at rest, both ends reached", "[interop][midi]")
{
    CHECK(io::bendForCc(0) == 0);
    CHECK(io::bendForCc(64) == 8192);
    CHECK(io::bendForCc(127) == 16383);
    CHECK(io::bendForCc(32) == 4096);
    CHECK(io::bendForCc(-1) == 0);
    CHECK(io::bendForCc(500) == 16383);
    int before = -1;
    for (int v = 0; v < 128; ++v)
    {
        CHECK(io::bendForCc(v) > before);
        before = io::bendForCc(v);
    }
}

TEST_CASE("CC pickup: jump by default; picked up by crossing or within half a step; lost when the knob moves",
          "[interop][midi]")
{
    io::CcPickup p{2};
    // Jump: every CC moves the row.
    CHECK(p.takes(0, 0.1f, 0.5f, false));
    CHECK(p.takes(0, 0.9f, 0.5f, false));

    // Pickup: the knob at 0.3; a controller swept up from 0.
    const float knob = 0.3f;
    int firstTaken = -1;
    for (int v = 0; v < 128 && firstTaken < 0; ++v)
    {
        const float value = static_cast<float>(v) / 127.0f;
        if (p.takes(1, value, knob, true))
        {
            firstTaken = v;
        }
    }
    CHECK(firstTaken == 38); // 38/127 = 0.2992, within half a step
    CHECK(p.engaged(1));
    p.moved(1, 38.0f / 127.0f);
    // Following: every CC after, even far away.
    CHECK(p.takes(1, 0.9f, 38.0f / 127.0f, true));
    p.moved(1, 0.9f);
    // The same value: nothing moved it.
    p.watch(1, 0.9f);
    CHECK(p.engaged(1));
    // The host moved it: picked up again, by crossing.
    p.watch(1, 0.2f);
    CHECK_FALSE(p.engaged(1));
    CHECK_FALSE(p.takes(1, 0.8f, 0.2f, true));
    CHECK_FALSE(p.takes(1, 0.5f, 0.2f, true));
    CHECK(p.takes(1, 0.1f, 0.2f, true)); // from 0.5 to 0.1: across 0.2
    // A learn engages at once.
    p.watch(1, 0.7f);
    p.engage(1);
    CHECK(p.takes(1, 0.0f, 0.7f, true));
}

TEST_CASE("Parameter: notifyHost() tells the listeners the value it holds, and changes nothing", "[interop][midi]")
{
    struct Heard final : juce::AudioProcessorParameter::Listener
    {
        std::vector<float> values;
        void parameterValueChanged(int /*parameterIndex*/, float newValue) override
        {
            values.push_back(newValue);
        }
        void parameterGestureChanged(int /*parameterIndex*/, bool /*gestureIsStarting*/) override {}
    };
    struct NoRows final : io::RowValues
    {
        [[nodiscard]] float rowValue(std::size_t /*row*/) const noexcept override
        {
            return 0.0f;
        }
    };
    const auto s = spec(io::ParameterKind::continuous, 0.0f, 1.0f, 0);
    io::DirtyBits dirty{1};
    const NoRows rows;
    io::Parameter p{s, 0, dirty, rows};
    Heard heard;
    p.addListener(&heard);
    p.setValue(0.25f);
    dirty.drain([](std::uint32_t) {});
    p.notifyHost();
    p.removeListener(&heard);
    REQUIRE(heard.values.size() == 1);
    CHECK_THAT(heard.values[0], WithinULP(0.25f, 0));
    CHECK_THAT(p.getValue(), WithinULP(0.25f, 0));
    // No new change for the audio thread.
    std::size_t marked = 0;
    dirty.drain([&](std::uint32_t) { ++marked; });
    CHECK(marked == 0);
}

TEST_CASE("User settings file: text values, written at once and read back by another reader", "[interop][midi]")
{
    const MidiTemporaryFolder temp;
    const auto file = temp.folder.getChildFile("a.settings");
    {
        io::UserSettingsFile f{file, "anoesis.test.midi"};
        CHECK_FALSE(f.text("map").has_value());
        f.setText("map", "74=row3;5=row0;");
        f.setText("empty", "");
        REQUIRE(f.save());
    }
    const io::UserSettingsFile g{file, "anoesis.test.midi"};
    CHECK(g.text("map").value_or("") == "74=row3;5=row0;");
    // Present and empty is not missing.
    REQUIRE(g.text("empty").has_value());
    CHECK(g.text("empty").value_or("x").empty());
}

TEST_CASE("CC map: threads: learns on the audio thread, arming, forgetting and loading on another", "[interop][midi]")
{
    io::CcMap map{reservedPair};
    std::atomic<bool> done{false};
    std::thread audio{[&]
                      {
                          int cc = 0;
                          while (!done.load(std::memory_order_acquire))
                          {
                              (void)map.learn(cc);
                              (void)map.target(cc);
                              cc = (cc + 7) % io::CcMap::ccCount;
                          }
                      }};
    for (int i = 0; i < 2000; ++i)
    {
        map.arm(i % 10);
        map.forget((i + 3) % 10);
        if (i % 100 == 0)
        {
            (void)map.fromText("5=row0;74=row3;", targetOf);
            (void)map.toText(nameOf);
        }
        (void)map.takeLearned();
    }
    done.store(true, std::memory_order_release);
    audio.join();
    // Whatever interleaving: every target the map holds is one of ours.
    for (int cc = 0; cc < io::CcMap::ccCount; ++cc)
    {
        const auto t = map.target(cc);
        CHECK((t == io::CcMap::none || (t >= 0 && t < 10)));
    }
    CHECK(map.target(1) == io::CcMap::none);
    CHECK(map.target(64) == io::CcMap::none);
}
