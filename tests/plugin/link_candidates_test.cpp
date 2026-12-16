// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The AmpEnv A/B link's candidates (M1.9 task 7, stage 1;
// docs/interop/amp-envelope-link.md): what each candidate does, pinned before
// the report measures them.

#include "link_candidates.hpp"

#include "allocation_counter.hpp"
#include "locking.hpp"
#include "parameter_table.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

namespace ln = anoesis::test::link;

namespace
{

constexpr int block = 64;
const ln::Settings defaults;
const std::function<void(std::size_t)> noActions;

std::size_t row(std::string_view id)
{
    return brutalis::rowIndex(id).value_or(0);
}

bool sameBits(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

bool sameRender(const std::vector<float>& a, const std::vector<float>& b)
{
    return a.size() == b.size() && std::ranges::equal(a, b, [](float x, float y) { return sameBits(x, y); });
}

float value(ln::Front& f, std::size_t r)
{
    return f.plugin().parameter(r).getValue();
}

juce::MidiBuffer chord()
{
    juce::MidiBuffer m;
    for (const int key : {48, 55, 60, 64})
    {
        m.addEvent(juce::MidiMessage::noteOn(1, key, std::uint8_t{100}), 0);
    }
    return m;
}

/// Part B sounding as part A does (B1 one voice), set before the link.
void soundBothParts(ln::Front& f)
{
    f.hostSet(row("osc.b1.voices"), value(f, row("osc.a1.voices")));
}

/// A sustain lane that steps while a chord holds: audible on both parts.
std::vector<std::pair<std::int64_t, float>> sustainSteps()
{
    return {{0, 0.8f}, {1000, 0.3f}, {2500, 0.6f}, {4000, 0.1f}, {5300, 0.9f}};
}

} // namespace

TEST_CASE("Link: the eight rows and their partners", "[plugin][link]")
{
    const auto a = ln::envelopeRows(0);
    const auto b = ln::envelopeRows(1);
    for (std::size_t k = 0; k < ln::knobs; ++k)
    {
        CHECK(ln::partner(a[k]) == b[k]);
        CHECK(ln::partner(b[k]) == a[k]);
        CHECK(brutalis::counterpart(a[k]) == b[k]);
    }
    CHECK_FALSE(ln::partner(row("mix.a")).has_value());
}

TEST_CASE("Link: turning it on copies the part shown, with a gesture per knob or a notification", "[plugin][link]")
{
    for (const auto mode : {ln::SwitchOn::gestures, ln::SwitchOn::notification})
    {
        ln::Front f{{.switchOn = mode}};
        const ln::Host host{f, ln::Recorder::read};
        f.hostSet(row("amp_env.b.attack"), 0.4f);
        f.hostSet(row("amp_env.b.release"), 0.7f);
        f.plugin().selectPart(1); // B shown: A takes B's
        f.setLink(true);
        f.tick();
        for (std::size_t k = 0; k < ln::knobs; ++k)
        {
            CHECK(sameBits(value(f, ln::envelopeRows(0)[k]), value(f, ln::envelopeRows(1)[k])));
        }
        CHECK(sameBits(value(f, row("amp_env.a.attack")), 0.4f));
        // Two knobs differed: the host hears of each, once.
        if (mode == ln::SwitchOn::gestures)
        {
            CHECK(host.counts().begins == 2);
            CHECK(host.counts().ends == 2);
            CHECK(host.counts().changesOutsideGesture == 0);
        }
        else
        {
            CHECK(host.counts().begins == 0);
            CHECK(host.counts().changesOutsideGesture == 2);
        }
        CHECK(host.counts().changes == 2);
    }
}

TEST_CASE("Link: a drag mirrors inside both gestures, or the partner outside one", "[plugin][link]")
{
    for (const auto g : {ln::Gesture::both, ln::Gesture::editedOnly})
    {
        ln::Front f{{.gesture = g}};
        ln::Host host{f, ln::Recorder::touch};
        f.setLink(true);
        const auto a = row("amp_env.a.decay");
        const auto b = row("amp_env.b.decay");
        host.play(20, block,
                  [&](std::size_t blk)
                  {
                      if (blk == 2)
                      {
                          f.beginDrag(a);
                      }
                      if (blk >= 2 && blk < 12)
                      {
                          f.drag(a, 0.1f + (0.05f * static_cast<float>(blk)));
                      }
                      if (blk == 12)
                      {
                          f.endDrag(a);
                      }
                  });
        CHECK(sameBits(value(f, a), value(f, b)));
        // Touch records what comes inside a gesture.
        CHECK(host.lanes().contains(a));
        CHECK(host.lanes().contains(b) == (g == ln::Gesture::both));
        CHECK(host.counts().changesOutsideGesture == (g == ln::Gesture::both ? 0U : 10U));
    }
}

TEST_CASE("Link: the host's automation mirrored plays as both lanes do, to the bit", "[plugin][link]")
{
    // The reference: the link off, both rows given the same lane.
    ln::Front ref{defaults};
    soundBothParts(ref);
    ln::Host refHost{ref, ln::Recorder::read};
    refHost.draw(row("amp_env.a.sustain"), sustainSteps());
    refHost.draw(row("amp_env.b.sustain"), sustainSteps());
    const auto expected = refHost.play(100, block, noActions, chord());

    for (const auto path : {ln::HostPath::mirrorNotify, ln::HostPath::mirrorSilent, ln::HostPath::notMirrored})
    {
        ln::Front f{{.host = path}};
        soundBothParts(f);
        f.setLink(true);
        ln::Host host{f, ln::Recorder::read};
        host.draw(row("amp_env.a.sustain"), sustainSteps());
        const auto out = host.play(100, block, noActions, chord());
        CHECK(sameRender(out, expected) == (path != ln::HostPath::notMirrored));
        // Told of B's moves from the timer, a notification each, or never.
        if (path == ln::HostPath::mirrorNotify)
        {
            CHECK(host.counts().changesOutsideGesture == sustainSteps().size());
        }
        else
        {
            CHECK(host.counts().changes == 0);
        }
    }
}

TEST_CASE("Link: a CC on one part's knob plays as the two parts' CCs do, to the bit", "[plugin][link]")
{
    const auto ccs = [](bool both)
    {
        juce::MidiBuffer m = chord();
        for (const auto& [at, v] : {std::pair{0, 100}, {900, 20}, {2300, 70}})
        {
            m.addEvent(juce::MidiMessage::controllerEvent(1, 78, v), at); // AmpEnv A Sustain
            if (both)
            {
                m.addEvent(juce::MidiMessage::controllerEvent(1, 82, v), at); // AmpEnv B Sustain
            }
        }
        return m;
    };
    const auto render = [&](ln::Front& f, const juce::MidiBuffer& midi)
    {
        // One block holding everything: the CCs at their samples.
        juce::AudioBuffer<float> buffer{2, 4096};
        buffer.clear();
        auto m = midi;
        f.process(buffer, m);
        return std::vector<float>(buffer.getReadPointer(0), buffer.getReadPointer(0) + 4096);
    };
    ln::Front ref{defaults, 7, 4096};
    soundBothParts(ref);
    const auto expected = render(ref, ccs(true));

    ln::Front f{defaults, 7, 4096};
    const ln::Host host{f, ln::Recorder::read};
    soundBothParts(f);
    f.setLink(true);
    CHECK(sameRender(render(f, ccs(false)), expected));
    f.tick();
    // The host hears of both rows once, from the timer.
    CHECK(host.counts().changesOutsideGesture == 2);
}

TEST_CASE("Link: a load is no edit: mirrored at the source a locked partner stays, by diff it is overwritten",
          "[plugin][link]")
{
    for (const auto d : {ln::Detect::atSource, ln::Detect::byDiff})
    {
        ln::Front f{{.detect = d}};
        f.setLink(true);
        // B's Attack locked; the preset moves A's alone.
        auto locks = f.plugin().locks();
        locks.setRow(row("amp_env.b.attack"), true);
        f.plugin().setLocks(locks);
        auto p = f.plugin().patch();
        p.rows[row("amp_env.a.attack")] = 0.25f;
        p.rows[row("amp_env.b.attack")] = 0.75f;
        f.load(p);
        juce::AudioBuffer<float> buffer{2, block};
        for (int b = 0; b < 4; ++b)
        {
            juce::MidiBuffer midi;
            f.process(buffer, midi);
            f.tick();
        }
        CHECK(sameBits(value(f, row("amp_env.a.attack")), 0.25f));
        // The lock kept B at its own value (the default); by diff, the load's
        // move of A reaches it a block later.
        CHECK(sameBits(value(f, row("amp_env.b.attack")), 0.0f) == (d == ln::Detect::atSource));
    }
}

TEST_CASE("Link: after an unequal load an edit equalises its knob, or its part's four", "[plugin][link]")
{
    for (const auto e : {ln::Equalise::editedKnob, ln::Equalise::allFour})
    {
        ln::Front f{{.equalise = e}};
        f.setLink(true);
        auto p = f.plugin().patch();
        p.rows[row("amp_env.b.attack")] = 0.75f;
        p.rows[row("amp_env.b.release")] = 0.5f;
        f.load(p);
        juce::AudioBuffer<float> buffer{2, block};
        juce::MidiBuffer midi;
        f.process(buffer, midi);
        f.beginDrag(row("amp_env.a.decay"));
        f.drag(row("amp_env.a.decay"), 0.3f);
        f.endDrag(row("amp_env.a.decay"));
        CHECK(sameBits(value(f, row("amp_env.b.decay")), 0.3f));
        const bool all = e == ln::Equalise::allFour;
        CHECK(sameBits(value(f, row("amp_env.b.attack")), value(f, row("amp_env.a.attack"))) == all);
        CHECK(sameBits(value(f, row("amp_env.b.release")), value(f, row("amp_env.a.release"))) == all);
    }
}

TEST_CASE("Link: a latching host records the mirrored lane a tick late, the same on every pass", "[plugin][link]")
{
    ln::Front f{defaults};
    soundBothParts(f);
    f.setLink(true);
    ln::Host host{f, ln::Recorder::latch};
    host.draw(row("amp_env.a.sustain"), sustainSteps());
    (void)host.play(100, block, noActions, chord());
    // B's moves were told from the timer and latched: A's values, each at
    // the tick after A's step.
    REQUIRE(host.lanes().contains(row("amp_env.b.sustain")));
    const auto lane = host.lanes().at(row("amp_env.b.sustain"));
    REQUIRE(lane.size() == sustainSteps().size());
    for (std::size_t i = 0; i < lane.size(); ++i)
    {
        CHECK(sameBits(lane[i].second, sustainSteps()[i].second));
        CHECK(lane[i].first > sustainSteps()[i].first);
        CHECK(lane[i].first <= sustainSteps()[i].first + block);
    }
    // Played again, A's lane leads B's by up to a tick: the mirror tells the
    // host of B at each of A's steps, and the latch records the same lane.
    (void)host.play(100, block, noActions, chord());
    CHECK(host.counts().changes == sustainSteps().size());
    CHECK(host.lanes().at(row("amp_env.b.sustain")) == lane);
}

TEST_CASE("Link: a host that overrides on a reported value loses the partner's lane when the lanes differ",
          "[plugin][link]")
{
    ln::Front f{defaults};
    soundBothParts(f);
    f.setLink(true);
    ln::Host host{f, ln::Recorder::readOverride};
    host.draw(row("amp_env.a.sustain"), sustainSteps());
    auto other = sustainSteps();
    other[2].second = 0.2f; // B's lane edited by hand
    host.draw(row("amp_env.b.sustain"), other);
    (void)host.play(100, block, noActions, chord());
    CHECK(host.counts().overrides >= 1);
}

TEST_CASE("Link: mirroring allocates nothing on the audio thread", "[plugin][link]")
{
    ln::Front f{{.equalise = ln::Equalise::allFour}};
    soundBothParts(f);
    f.setLink(true);
    juce::AudioBuffer<float> buffer{2, block};
    juce::MidiBuffer midi = chord();
    midi.addEvent(juce::MidiMessage::controllerEvent(1, 76, 40), 10);
    const std::vector<ln::Point> points{
        {.offset = 5, .value = 0.2f, .ramp = 0},
        {.offset = 40, .value = 0.6f, .ramp = 0},
    };
    // Warm up: the first block takes the plugin's first-use allocations.
    {
        juce::MidiBuffer none;
        f.process(buffer, none);
    }
    f.hostPoints(row("amp_env.b.decay"), points);
    std::size_t allocations = 0;
    {
        const anoesis::test::AllocationCounter counter;
        f.process(buffer, midi);
        allocations = counter.count();
    }
    CHECK(allocations == 0);
}
