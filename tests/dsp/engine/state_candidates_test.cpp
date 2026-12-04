// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The modulation state's prototype (M1.8 task 3, stage 1): its wiring against
// what exists, its independence of the host's blocks, and each rule.

#include "state_support.hpp"

#include <anoesis/dsp/engine/synth.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::state;

namespace
{

const Settings defaults;

Setup setupFor(std::size_t length, std::size_t hostBlock = 4096, const engine::Patch& patch = engine::initPatch)
{
    Setup s;
    s.patch = patch;
    s.length = length;
    s.hostBlock = hostBlock;
    return s;
}

} // namespace

TEST_CASE("State prototype: with no modulation it is the library's Synth", "[engine-state]")
{
    const auto block = GENERATE(std::size_t{1}, std::size_t{37}, std::size_t{4096});
    const auto rate = GENERATE(44100.0f, 48000.0f, 96000.0f);
    CAPTURE(block, rate);
    auto s = setupFor(72000, block, engine::pad);
    s.sampleRate = rate;
    const auto script = midi::busyScript(5, s.length, 24000, true);
    // Task 2's prototype on the library's Synth, its router seeded as the Synth's.
    const midi::Settings midiDefaults;
    const auto reference =
        midi::renderMidi(midiDefaults, s, midi::arpOff(), script, [](midi::MidiEngine&) {}, 1, dsp::voiceSeed(1, 16));
    std::vector<StateIn> in;
    in.reserve(script.size());
    for (const auto& i : script)
    {
        in.push_back(input(i));
    }
    const auto r = renderState(defaults, s, in);
    CHECK(engine::sameBits(r.out, reference.out));
    CHECK(engine::energy(r.out) > 1.0);
}

TEST_CASE("State prototype: it is LibraryEngine, M1.5's assembly", "[engine-state]")
{
    const auto block = GENERATE(std::size_t{1}, std::size_t{37}, std::size_t{4096});
    CAPTURE(block);
    auto voicing = assembly::busyVoicing;
    const auto settings = assembly::busySettings();
    const auto events = withoutStepVelocity(assembly::busyEvents());
    const std::size_t length = 36000;
    const auto reference =
        assembly::renderLibrary(settings, voicing, events, length, {.blockSize = block, .prime = false});
    const auto r = renderAsLibraryEngine(defaults, settings, voicing, events, length, block);
    CHECK(engine::sameBits(r.out, reference));
    CHECK(engine::energy(r.out) > 1.0);
}

TEST_CASE("State prototype: the output doesn't depend on the host's blocks", "[engine-state]")
{
    auto s = setupFor(96000, 4096, engine::pad);
    const auto script = busyState(11, s.length, 24000);
    const auto reference = renderState(defaults, s, script);
    CHECK(engine::energy(reference.out) > 1.0);
    for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{512}})
    {
        CAPTURE(block);
        s.hostBlock = block;
        const auto r = renderState(defaults, s, script);
        CHECK(engine::sameBits(r.out, reference.out));
        CHECK(r.allocations == 0);
        CHECK(r.dropped == 0);
        CHECK(r.guard == 0);
    }
}

TEST_CASE("State prototype: a channel's wheel and pressure reach its own notes only", "[engine-state]")
{
    auto s = setupFor(24000);
    s.hostBlock = 512;
    const auto dest = GENERATE(Source::modWheel, Source::aftertouch);
    const auto move = [&](std::uint8_t channel)
    {
        std::vector<StateIn> e{route(0, 0, dest, Dest::mixA, 8.0f), press(0, 57, 100, 2)};
        e.push_back(dest == Source::modWheel ? wheel(8000, 127, channel) : pressure(8000, 127, channel));
        return renderState(defaults, s, e);
    };
    const auto still = renderState(defaults, s, {route(0, 0, dest, Dest::mixA, 8.0f), press(0, 57, 100, 2)});
    // Channel 3's (and channel 0's) controller isn't the note's: to the bit as if nothing moved.
    CHECK(engine::sameBits(move(3).out, still.out));
    CHECK(engine::sameBits(move(0).out, still.out));
    CHECK_FALSE(engine::sameBits(move(2).out, still.out));
    auto global = defaults;
    global.controllers = Controllers::global;
    const auto moved = dest == Source::modWheel ? wheel(8000, 127, 3) : pressure(8000, 127, 3);
    const auto other =
        renderState(global, s, std::vector{route(0, 0, dest, Dest::mixA, 8.0f), press(0, 57, 100, 2), moved});
    CHECK_FALSE(engine::sameBits(other.out, still.out));
}

TEST_CASE("State prototype: CC 121 resets its channel's wheel and pressure", "[engine-state]")
{
    auto s = setupFor(24000);
    const std::vector<StateIn> routes{
        route(0, 0, Source::modWheel, Dest::mixA, 8.0f),
        route(0, 1, Source::aftertouch, Dest::mixB, 8.0f),
        press(0, 57, 100, 2),
        wheel(0, 100, 2),
        pressure(0, 100, 2),
    };
    const auto reset = [&](std::uint8_t channel)
    {
        auto e = routes;
        e.push_back(input(midi::cc(8000, 121, 0, channel)));
        return renderState(defaults, s, e);
    };
    const auto still = renderState(defaults, s, routes);
    auto zeroed = routes;
    zeroed.push_back(wheel(8000, 0, 2));
    zeroed.push_back(pressure(8000, 0, 2));
    const auto byHand = renderState(defaults, s, zeroed);
    CHECK(engine::sameBits(reset(2).out, byHand.out));
    CHECK_FALSE(engine::sameBits(reset(2).out, still.out));
    CHECK(engine::sameBits(reset(5).out, still.out));
}

TEST_CASE("State prototype: a route's change splits where a voice may still read the source", "[engine-state]")
{
    auto s = setupFor(24000, 4096);
    // Voices crossfading off a removed route read the wheel ahead of its events.
    const std::vector<StateIn> script{
        route(0, 0, Source::modWheel, Dest::mixA, 8.0f), press(0, 57),    wheel(8000, 127),
        route(8100, 0, Source::none, Dest::none, 0.0f),  wheel(8120, 10), wheel(8200, 100),
    };
    const auto reference = renderState(defaults, s, script);
    auto patched = defaults;
    patched.splits = Splits::whilePatched;
    s.hostBlock = 1;
    CHECK(engine::sameBits(renderState(defaults, s, script).out, reference.out));
    CHECK_FALSE(
        engine::sameBits(renderState(patched, s, script).out, renderState(patched, setupFor(24000, 4096), script).out));
}

TEST_CASE("State prototype: a synced LFO keeps its exact phase", "[engine-state]")
{
    auto s = setupFor(480000);
    double phase = 0.0;
    auto arp = midi::arpOff();
    arp.bpm = 173.0;
    renderState(
        defaults, s, arp, {route(0, 0, Source::lfo1, Dest::mixA, 5.0f), press(0, 57)},
        [](StateEngine& e)
        {
            e.knobImmediately(StateKnob::syncValue, 0, 12.0f);
            e.knobImmediately(StateKnob::sync, 0, 1.0f);
        },
        [&](StateEngine& e)
        { e.voices().forEachVoice([&](StateVoice& v) { phase = v.isActive() ? phaseNow(e, v, 0) : phase; }); });
    const auto step =
        std::ldexp(static_cast<double>(dsp::notePhaseIncrement(dsp::syncNoteValues[12], 173.0, 48000.0)), -64);
    const double off = phase - 0.25 - (step * 480000.0); // a sine starts at its peak
    CHECK(std::abs(off - std::round(off)) < 1e-9);
}

TEST_CASE("State prototype: free LFOs follow their global instance through Rate changes", "[engine-state]")
{
    const auto f = GENERATE(FreeRate::recopied, FreeRate::own);
    auto settings = defaults;
    settings.freeRate = f;
    std::vector<StateIn> script{route(0, 0, Source::lfo1, Dest::mixA, 5.0f)};
    for (std::size_t i = 0; i < 4; ++i)
    {
        script.push_back(press(i * 1013, 50 + static_cast<int>(i)));
    }
    for (std::size_t i = 0; i < 100; ++i)
    {
        script.push_back(knob(12007 + (i * 71), StateKnob::rate, i % 2 == 0 ? 8.0f : 5.0f));
    }
    double worst = 0.0;
    renderState(
        settings, setupFor(48000), midi::arpOff(), script,
        [](StateEngine& e) { e.knobImmediately(StateKnob::free, 0, 1.0f); },
        [&](StateEngine& e)
        {
            const auto& global = e.globalLfos()[0];
            e.voices().forEachVoice(
                [&](StateVoice& v)
                {
                    if (!v.isActive())
                    {
                        return;
                    }
                    auto ahead = global;
                    std::array<float, 32> scratch{};
                    const auto remaining = (32 - (internalsOf(v).gridPosition % 32)) % 32;
                    ahead.process(std::span{scratch}.first(remaining));
                    const double d = std::ldexp(static_cast<double>(v.lfoPhase(0) - ahead.phase()), -64);
                    worst = std::max(worst, std::abs(d - std::round(d)));
                });
        });
    if (f == FreeRate::recopied)
    {
        CHECK(worst < 1e-12);
    }
    else
    {
        CHECK(worst > 1e-3); // the finding
    }
}
