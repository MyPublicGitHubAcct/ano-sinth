// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// MIDI control's candidates (M1.9 task 5, stage 1; docs/interop/midi-control.md):
// what each candidate does, pinned before the report measures them.

#include "midi_candidates.hpp"

#include "parameter_table.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace mc = anoesis::test::midi;

namespace
{

constexpr int block = 512;
constexpr std::uint64_t seed = 7;

bool sameBits(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

bool sameOutput(const std::vector<float>& a, const std::vector<float>& b)
{
    return a.size() == b.size() && std::ranges::equal(a, b, [](float x, float y) { return sameBits(x, y); });
}

const std::vector<brutalis::Row>& rows()
{
    return brutalis::parameterTable().rows;
}

mc::Settings defaults()
{
    return mc::Settings{};
}

std::shared_ptr<mc::CcMap> noMap()
{
    return std::make_shared<mc::CcMap>();
}

std::shared_ptr<mc::CcMap> manualMap()
{
    const auto map = std::make_shared<mc::CcMap>();
    map->reset(mc::Defaults::manual);
    return map;
}

/// A held C3 from sample 0, with `extra` added.
juce::MidiBuffer note()
{
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::noteOn(1, 48, std::uint8_t{100}), 0);
    return m;
}

juce::MidiMessage cc(int number, int value, int channel = 1)
{
    return juce::MidiMessage::controllerEvent(channel, number, value);
}

std::vector<float> renderWith(const mc::Settings& s, const juce::MidiBuffer& script, std::shared_ptr<mc::CcMap> map,
                              int length = 12000)
{
    auto p = mc::makeProcessor(seed, block);
    mc::MidiFront front{*p, std::move(map), s};
    return mc::render(front, *p, script, mc::Render{.length = length, .block = block});
}

} // namespace

TEST_CASE("MIDI candidates: the manual's map names a row for every knob", "[plugin][midi]")
{
    const auto map = mc::manualMap();
    REQUIRE(map.size() == 80);
    std::set<int> numbers;
    std::size_t knobs = 0;
    for (const auto& e : map)
    {
        CHECK(numbers.insert(e.cc).second);
        if (e.id.empty())
        {
            CHECK(mc::engineReads(e.cc));
            continue;
        }
        ++knobs;
        INFO(e.id);
        CHECK(mc::rowIndex(e.id) < rows().size());
        CHECK_FALSE(mc::engineReads(e.cc));
    }
    CHECK(knobs == 77);
}

TEST_CASE("MIDI candidates: the laws reach both ends, in order", "[plugin][midi]")
{
    for (const auto law : {mc::Law::linear, mc::Law::centredBipolar, mc::Law::centredAll})
    {
        for (const auto steps : {mc::StepLaw::nearest, mc::StepLaw::bins})
        {
            const mc::Settings s{.law = law, .steps = steps, .menus = mc::MenuLaw::hostSteps};
            for (const auto& row : rows())
            {
                INFO(row.id);
                CHECK(sameBits(mc::hostValueOf(row, 0, s), 0.0f));
                CHECK(sameBits(mc::hostValueOf(row, 127, s), 1.0f));
                for (int v = 1; v < 128; ++v)
                {
                    CHECK(mc::hostValueOf(row, v, s) >= mc::hostValueOf(row, v - 1, s));
                }
            }
        }
    }
}

TEST_CASE("MIDI candidates: centred, 64 is a bipolar knob's zero; linear never reaches it", "[plugin][midi]")
{
    const mc::Settings centred{.law = mc::Law::centredBipolar};
    const mc::Settings linear{.law = mc::Law::linear};
    const auto& pan = rows()[mc::rowIndex("osc.a1.pan")];
    REQUIRE(mc::isBipolar(pan));
    CHECK(sameBits(brutalis::rowValueOf(pan, mc::hostValueOf(pan, 64, centred)), 0.0f));
    for (int v = 0; v < 128; ++v)
    {
        CHECK_FALSE(sameBits(std::abs(brutalis::rowValueOf(pan, mc::hostValueOf(pan, v, linear))), 0.0f));
    }
    CHECK(brutalis::rowValueOf(pan, mc::hostValueOf(pan, 63, linear)) < 0.0f);
    CHECK(brutalis::rowValueOf(pan, mc::hostValueOf(pan, 64, linear)) > 0.0f);
}

TEST_CASE("MIDI candidates: a menu over its real entries never lands past them", "[plugin][midi]")
{
    std::size_t extensible = 0;
    for (const auto& row : rows())
    {
        if (row.kind != brutalis::Kind::choice || row.labels.empty() || std::cmp_equal(row.labels.size(), row.steps))
        {
            continue;
        }
        ++extensible;
        INFO(row.id);
        const auto last = static_cast<float>(row.labels.size() - 1) / static_cast<float>(row.steps - 1);
        int past = 0;
        for (int v = 0; v < 128; ++v)
        {
            CHECK(mc::hostValueOf(row, v, mc::Settings{.menus = mc::MenuLaw::realEntries}) <= last);
            past += mc::hostValueOf(row, v, mc::Settings{.menus = mc::MenuLaw::hostSteps}) > last ? 1 : 0;
        }
        CHECK(past > 0);
    }
    CHECK(extensible > 0);
}

TEST_CASE("MIDI candidates: the bend from a CC rests at the centre only when centred", "[plugin][midi]")
{
    CHECK(mc::bendOf(64, mc::Law::centredBipolar) == 8192);
    CHECK(mc::bendOf(64, mc::Law::linear) == 8256);
    for (const auto law : {mc::Law::linear, mc::Law::centredBipolar})
    {
        CHECK(mc::bendOf(0, law) == 0);
        CHECK(mc::bendOf(127, law) == 16383);
    }
}

TEST_CASE("MIDI candidates: a CC is the host's point at its sample, to the bit", "[plugin][midi]")
{
    const auto cutoff = mc::rowIndex("filter_control.cutoff");
    const mc::Settings s{};
    auto script = note();
    std::vector<std::pair<int, int>> moves;
    moves.reserve(40);
    for (int i = 0; i < 40; ++i)
    {
        moves.emplace_back(150 + (i * 263), (i * 37) % 128);
    }
    for (const auto& [at, v] : moves)
    {
        script.addEvent(cc(74, v), at);
    }
    const auto viaCc = renderWith(s, script, manualMap());

    // The same values as a host's points.
    std::vector<mc::Notification> lane;
    lane.reserve(moves.size());
    for (const auto& [at, v] : moves)
    {
        lane.push_back(mc::Notification{.sample = at, .row = cutoff, .value = mc::hostValueOf(rows()[cutoff], v, s)});
    }
    auto p = mc::makeProcessor(seed, block);
    const auto empty = std::make_shared<mc::CcMap>();
    mc::MidiFront front{*p, empty, s};
    const auto viaHost = mc::render(front, *p, note(), mc::Render{.length = 12000, .block = block, .lane = lane});
    CHECK(sameOutput(viaCc, viaHost));
    CHECK_FALSE(sameOutput(viaCc, renderWith(s, note(), manualMap())));
}

TEST_CASE("MIDI candidates: the views: who learns of a CC's move", "[plugin][midi]")
{
    const auto volume = mc::rowIndex("main.volume");
    for (const auto view : {
             mc::HostView::engineOnly,
             mc::HostView::row,
             mc::HostView::audioThread,
             mc::HostView::messageSet,
             mc::HostView::messageNotify,
         })
    {
        auto p = mc::makeProcessor(seed, block);
        const float before = p->parameter(volume).getValue();
        mc::MidiFront front{*p, manualMap(), mc::Settings{.view = view}};
        auto script = note();
        script.addEvent(cc(7, 20), 100);
        std::ignore = mc::render(front, *p, script, mc::Render{.length = 2048, .block = block});
        const float expected = mc::hostValueOf(rows()[volume], 20, mc::Settings{});
        INFO(static_cast<int>(view));
        if (view == mc::HostView::engineOnly)
        {
            CHECK(sameBits(p->parameter(volume).getValue(), before));
        }
        else
        {
            CHECK(sameBits(p->parameter(volume).getValue(), expected));
        }
        const auto& heard = front.notifications();
        if (view == mc::HostView::audioThread)
        {
            REQUIRE(heard.size() == 1);
            CHECK(heard[0].audioThread);
        }
        else
        {
            CHECK(heard.empty());
        }
        front.timer();
        if (view == mc::HostView::messageSet || view == mc::HostView::messageNotify)
        {
            REQUIRE(front.notifications().size() == 1);
            CHECK_FALSE(front.notifications()[0].audioThread);
            CHECK(sameBits(front.notifications()[0].value, expected));
        }
    }
}

TEST_CASE("MIDI candidates: learn takes the next CC, and forgets the old links", "[plugin][midi]")
{
    const auto cutoff = static_cast<std::int32_t>(mc::rowIndex("filter.a.cutoff"));
    const auto map = manualMap();
    REQUIRE(map->target(72) == cutoff);
    REQUIRE(map->target(74) == static_cast<std::int32_t>(mc::rowIndex("filter_control.cutoff")));

    map->arm(cutoff);
    CHECK_FALSE(map->learn(64, mc::Learnable::notEngineCcs)); // the pedal is refused; still armed
    CHECK(map->armedTarget() == cutoff);
    CHECK(map->learn(74, mc::Learnable::notEngineCcs));
    CHECK(map->target(74) == cutoff);
    CHECK(map->target(72) == static_cast<std::int32_t>(mc::Special::none)); // its old CC forgot it
    CHECK(map->ccOf(static_cast<std::int32_t>(mc::rowIndex("filter_control.cutoff"))) == -1);
    CHECK(map->takeChanged());
    CHECK_FALSE(map->takeChanged());

    map->arm(cutoff);
    CHECK(map->learn(64, mc::Learnable::all));
    CHECK(map->target(64) == cutoff);

    map->forget(cutoff);
    CHECK(map->ccOf(cutoff) == -1);

    // The text round trip, specials included.
    map->reset(mc::Defaults::manual);
    map->arm(static_cast<std::int32_t>(mc::Special::bend));
    CHECK(map->learn(2, mc::Learnable::notEngineCcs));
    mc::CcMap copy;
    copy.fromText(map->toText());
    for (int c = 0; c < 128; ++c)
    {
        CHECK(copy.target(c) == map->target(c));
    }
    copy.fromText("74=no.such.row;300=main.volume;x=mix.a;5=voice.portamento");
    CHECK(copy.target(74) == static_cast<std::int32_t>(mc::Special::none));
    CHECK(copy.target(5) == static_cast<std::int32_t>(mc::rowIndex("voice.portamento")));
}

TEST_CASE("MIDI candidates: a learned engine CC does both", "[plugin][midi]")
{
    // The pedal learned to Cutoff: the CC moves the knob and still holds the note.
    const auto map = std::make_shared<mc::CcMap>();
    map->arm(static_cast<std::int32_t>(mc::rowIndex("filter_control.cutoff")));
    auto script = note();
    script.addEvent(cc(64, 127), 50);
    script.addEvent(juce::MidiMessage::noteOff(1, 48), 1000);
    const auto both = renderWith(mc::Settings{.learnable = mc::Learnable::all}, script, map, 8000);
    auto held = note();
    held.addEvent(cc(64, 127), 50);
    held.addEvent(juce::MidiMessage::noteOff(1, 48), 1000);
    const auto pedalOnly = renderWith(defaults(), held, noMap(), 8000);
    CHECK_FALSE(sameOutput(both, pedalOnly));
    // Refused, the learn waits, and the pedal is only the pedal.
    const auto armed = std::make_shared<mc::CcMap>();
    armed->arm(static_cast<std::int32_t>(mc::rowIndex("filter_control.cutoff")));
    CHECK(
        sameOutput(renderWith(mc::Settings{.learnable = mc::Learnable::notEngineCcs}, script, armed, 8000), pedalOnly));
    CHECK(armed->armedTarget() >= 0);
}

TEST_CASE("MIDI candidates: one map per process is live in every instance; copies aren't", "[plugin][midi]")
{
    const auto shared = std::make_shared<mc::CcMap>();
    auto p1 = mc::makeProcessor(1, block);
    auto p2 = mc::makeProcessor(2, block);
    mc::MidiFront a{*p1, shared, mc::Settings{}};
    mc::MidiFront b{*p2, shared, mc::Settings{}};
    const auto copy = std::make_shared<mc::CcMap>();
    copy->fromText(shared->toText());
    auto p3 = mc::makeProcessor(3, block);
    mc::MidiFront c{*p3, copy, mc::Settings{}};

    const auto mix = mc::rowIndex("mix.a");
    shared->arm(static_cast<std::int32_t>(mix));
    juce::MidiBuffer learn;
    learn.addEvent(cc(30, 100), 0);
    std::ignore = mc::render(a, *p1, learn, mc::Render{.length = block, .block = block});
    juce::MidiBuffer move;
    move.addEvent(cc(30, 10), 0);
    std::ignore = mc::render(b, *p2, move, mc::Render{.length = block, .block = block});
    std::ignore = mc::render(c, *p3, move, mc::Render{.length = block, .block = block});
    CHECK(b.moved() == 1);
    CHECK(c.moved() == 0);
    CHECK(sameBits(p2->parameter(mix).getValue(), mc::hostValueOf(rows()[mix], 10, mc::Settings{})));
}

TEST_CASE("MIDI candidates: takeover: jump, pickup, and pickup by equality", "[plugin][midi]")
{
    const auto pan = mc::rowIndex("osc.a1.pan"); // centred at 0, CC 14
    juce::MidiBuffer sweep;
    for (int v = 0; v < 128; ++v)
    {
        sweep.addEvent(cc(14, v), v * 16);
    }
    for (const auto takeover : {mc::Takeover::jump, mc::Takeover::pickup, mc::Takeover::pickupEquals})
    {
        auto p = mc::makeProcessor(seed, block);
        // The knob was set another way first: the host put it at 0.3, between
        // CC 38 (0.2992) and 39 (0.3071).
        p->parameter(pan).setValueNotifyingHost(0.3f);
        mc::MidiFront front{*p, manualMap(), mc::Settings{.law = mc::Law::linear, .takeover = takeover}};
        std::ignore = mc::render(front, *p, sweep, mc::Render{.length = 2048 + block, .block = block});
        INFO(static_cast<int>(takeover));
        switch (takeover)
        {
        case mc::Takeover::jump:
            CHECK(front.moved() == 128);
            CHECK(front.ignored() == 0);
            break;
        case mc::Takeover::pickup:
            // Ignored until CC 38 comes within half a step.
            CHECK(front.ignored() == 38);
            CHECK(front.moved() == 90);
            break;
        case mc::Takeover::pickupEquals:
            // No CC gives the knob's 0.3 exactly: never picked up.
            CHECK(front.moved() == 0);
            break;
        }
    }
}

TEST_CASE("MIDI candidates: a knob moved another way waits to be picked up again", "[plugin][midi]")
{
    const auto volume = mc::rowIndex("main.volume");
    auto p = mc::makeProcessor(seed, block);
    mc::MidiFront front{*p, manualMap(), mc::Settings{.takeover = mc::Takeover::pickup}};
    juce::MidiBuffer first;
    first.addEvent(cc(7, 100), 0);
    first.addEvent(cc(7, 101), 10);
    p->parameter(volume).setValueNotifyingHost(mc::hostValueOf(rows()[volume], 100, mc::Settings{}));
    std::ignore = mc::render(front, *p, first, mc::Render{.length = block, .block = block});
    REQUIRE(front.moved() == 2);
    // The host moves it; the controller's next value is far off.
    p->parameter(volume).setValueNotifyingHost(0.1f);
    juce::MidiBuffer next;
    next.addEvent(cc(7, 102), 0);
    std::ignore = mc::render(front, *p, next, mc::Render{.length = block, .block = block});
    CHECK(front.moved() == 2);
    CHECK(front.ignored() == 1);
    CHECK(sameBits(p->parameter(volume).getValue(), 0.1f));
}

TEST_CASE("MIDI candidates: a CC learned to the bend at 64 is no bend, centred", "[plugin][midi]")
{
    const auto map = std::make_shared<mc::CcMap>();
    map->arm(static_cast<std::int32_t>(mc::Special::bend));
    REQUIRE(map->learn(2, mc::Learnable::notEngineCcs));
    auto script = note();
    script.addEvent(cc(2, 64), 0);
    const auto still = renderWith(defaults(), note(), noMap());
    CHECK(sameOutput(renderWith(mc::Settings{.law = mc::Law::centredBipolar}, script, map), still));
    map->arm(static_cast<std::int32_t>(mc::Special::bend));
    REQUIRE(map->learn(2, mc::Learnable::notEngineCcs));
    CHECK_FALSE(sameOutput(renderWith(mc::Settings{.law = mc::Law::linear}, script, map), still));
}

TEST_CASE("MIDI candidates: a General MIDI track's opening CCs move the manual map's knobs", "[plugin][midi]")
{
    auto gm = note();
    for (const auto& [number, v] :
         {std::pair{7, 100}, std::pair{10, 64}, std::pair{11, 127}, std::pair{91, 40}, std::pair{93, 0}})
    {
        gm.addEvent(cc(number, v), 0);
    }
    const auto plain = renderWith(defaults(), note(), manualMap());
    CHECK_FALSE(sameOutput(renderWith(defaults(), gm, manualMap()), plain));
    const auto safe = std::make_shared<mc::CcMap>();
    safe->reset(mc::Defaults::gmSafe);
    CHECK(sameOutput(renderWith(defaults(), gm, safe), plain));
    CHECK(sameOutput(renderWith(mc::Settings{.respondToCcs = false}, gm, manualMap()), plain));
}

TEST_CASE("MIDI candidates: the program and bank targets keep the CC's value", "[plugin][midi]")
{
    const auto map = std::make_shared<mc::CcMap>();
    map->arm(static_cast<std::int32_t>(mc::Special::program));
    auto p = mc::makeProcessor(seed, block);
    mc::MidiFront front{*p, map, mc::Settings{}};
    juce::MidiBuffer m;
    m.addEvent(cc(3, 17), 0);
    m.addEvent(cc(3, 42), 5);
    std::ignore = mc::render(front, *p, m, mc::Render{.length = block, .block = block});
    CHECK(front.lastProgram() == 42);
}

TEST_CASE("MIDI candidates: learn and forget across threads", "[plugin][midi]")
{
    const auto map = manualMap();
    auto p = mc::makeProcessor(seed, 64);
    mc::MidiFront front{*p, map, mc::Settings{.view = mc::HostView::messageNotify}};
    std::atomic<bool> done{false};
    std::thread message{[&]
                        {
                            std::int32_t t = 0;
                            while (!done.load(std::memory_order_acquire))
                            {
                                map->arm(t);
                                front.timer();
                                map->forget((t + 7) % 220);
                                std::ignore = map->takeChanged();
                                t = (t + 1) % 220;
                            }
                        }};
    juce::AudioBuffer<float> buffer(2, 64);
    juce::MidiBuffer midi;
    for (int i = 0; i < 3000; ++i)
    {
        midi.clear();
        midi.addEvent(cc(20 + (i % 40), i % 128), i % 64);
        front.processBlock(buffer, midi);
    }
    done.store(true, std::memory_order_release);
    message.join();
    // Every target is driven by one CC at most.
    std::set<std::int32_t> seen;
    for (int c = 0; c < 128; ++c)
    {
        const auto t = map->target(c);
        if (t != static_cast<std::int32_t>(mc::Special::none))
        {
            CHECK(seen.insert(t).second);
        }
    }
}
