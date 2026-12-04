// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The modulation state as built (M1.8 task 3, stage 2; docs/dsp/
// engine-modulation.md, "As built"): dsp::engine::Synth's patch, controllers,
// LFOs and envelopes. Bit for bit the stage-1 prototype (state_candidates.hpp)
// in its decided settings at host blocks 1/37/4096 and 44.1/48/96 kHz, with no
// allocation; then each decided rule on its own case. The prototype calls none
// of the Synth's code, so a stubbed Synth can't silence the reference.

#include "state_events.hpp"
#include "state_support.hpp"

#include <anoesis/dsp/engine/synth.hpp>
#include <anoesis/dsp/modulation/controller_ramp.hpp>
#include <anoesis/dsp/modulation/source_context.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::state;
using Catch::Matchers::WithinULP;
using lib::EngineEvent;
using lib::Param;

namespace
{

const Settings defaults;

constexpr std::array<std::size_t, 3> hostBlocks{1, 37, 4096};

Setup setupFor(std::size_t length, std::size_t hostBlock = 4096, const engine::Patch& patch = engine::initPatch)
{
    Setup s;
    s.patch = patch;
    s.length = length;
    s.hostBlock = hostBlock;
    return s;
}

// --- Renders ---

template <typename F, typename G>
StateRender renderSynth(const Setup& s, const std::vector<EngineEvent>& events, const F& configure, const G& atEnd)
{
    auto unit = std::make_unique<lib::Synth>(engine::table());
    unit->voices().forEachVoice([&](lib::Synth::Voice& v) { engine::apply(v, s.patch); });
    unit->voices().setPolyphony(s.polyphony);
    for (std::uint8_t k = 0; k < 2; ++k)
    {
        unit->setImmediately(Param::cutoff, s.patch.cutoff, k);
        unit->setImmediately(Param::resonance, s.patch.resonance, k);
    }
    const auto arp = midi::arpOff();
    unit->configureArp(arp.pattern, arp.steps, arp.clock);
    configure(*unit);
    unit->prepare({.sampleRate = s.sampleRate, .maxBlockSize = s.maxBlock, .numChannels = 2});
    const auto blocks = engine::intoBlocks(std::span<const EngineEvent>{events}, s.length, s.hostBlock);
    StateRender r;
    r.out = Buffer{2, s.length};
    const auto out = r.out.block();
    {
        const AllocationCounter counter;
        for (std::size_t b = 0; b < blocks.size(); ++b)
        {
            const auto start = b * s.hostBlock;
            unit->process(out.subBlock(start, std::min(s.hostBlock, s.length - start)), blocks[b]);
        }
        r.allocations = counter.count();
    }
    r.dropped = unit->dropped();
    r.guard = unit->guardCount();
    atEnd(*unit);
    return r;
}

StateRender renderSynth(const Setup& s, const std::vector<StateIn>& script)
{
    return renderSynth(s, toLibrary(script), [](lib::Synth&) {}, [](lib::Synth&) {});
}

/// The prototype's script, its tempo first (renderState sends 120 BPM).
std::vector<StateIn> withTempo(std::vector<StateIn> script)
{
    script.insert(script.begin(), input(midi::tempo(0, midi::arpOff().bpm)));
    return script;
}

} // namespace

TEST_CASE("Synth modulation: bit for bit the decided prototype", "[engine][synth][modulation]")
{
    for (const auto rate : {44100.0f, 48000.0f, 96000.0f})
    {
        for (const std::uint64_t seed : {11U, 13U, 15U})
        {
            auto s = setupFor(72000, 4096, seed == 13 ? engine::initPatch : engine::pad);
            s.sampleRate = rate;
            const auto script = busyState(seed, s.length, 24000);
            const auto reference = renderState(defaults, s, script);
            REQUIRE(engine::energy(reference.out) > 1.0);
            const auto events = toLibrary(withTempo(script));
            for (const auto block : hostBlocks)
            {
                CAPTURE(rate, seed, block);
                s.hostBlock = block;
                const auto r = renderSynth(s, events, [](lib::Synth&) {}, [](lib::Synth&) {});
                CHECK(engine::sameBits(r.out, reference.out));
                CHECK(r.allocations == 0);
                CHECK(r.dropped == 0);
                CHECK(r.guard == 0);
            }
        }
    }
}

namespace
{

/// The library against the prototype on `script`, at every host block.
void checkAgainstPrototype(Setup s, const std::vector<StateIn>& script)
{
    const auto reference = renderState(defaults, s, script);
    REQUIRE(engine::energy(reference.out) > 1.0);
    for (const auto block : hostBlocks)
    {
        CAPTURE(block);
        s.hostBlock = block;
        const auto r = renderSynth(s, withTempo(script));
        CHECK(engine::sameBits(r.out, reference.out));
        CHECK(r.allocations == 0);
        CHECK(r.dropped == 0);
        CHECK(r.guard == 0);
    }
}

Setup at44100(std::size_t length, const engine::Patch& patch = engine::initPatch)
{
    auto s = setupFor(length, 512, patch);
    s.sampleRate = 44100.0f;
    return s;
}

/// The arpeggiator on and Velocity Step, each step's velocity different.
std::vector<StateIn> steppingArp(float milliseconds = 40.0f)
{
    const auto control = [](midi::Ctl c, float value, std::uint8_t index = 0)
    {
        return input({.kind = midi::InKind::control, .ctl = c, .index = index, .value = value});
    };
    std::vector<StateIn> e{
        control(midi::Ctl::arpSwitch, 1.0f),
        control(midi::Ctl::arpTimeMilliseconds, milliseconds),
        control(midi::Ctl::arpSync, 0.0f),
        control(midi::Ctl::arpGate, 0.5f),
    };
    for (std::uint8_t i = 0; i < 16; ++i)
    {
        e.push_back(control(midi::Ctl::stepVelocity, static_cast<float>((i * 37) % 128), i));
    }
    return e;
}

} // namespace

TEST_CASE("Synth modulation: a channel's wheel and pressure reach its own notes only", "[engine][synth][modulation]")
{
    const auto source = GENERATE(Source::modWheel, Source::aftertouch);
    const auto s = at44100(22050);
    // Notes on channels 9 and 10, so moving one's controller shows on the other.
    const auto render = [&](std::uint8_t moved, int value)
    {
        return renderSynth(s, {
                                  route(0, 3, source, Dest::mixA, -8.0f),
                                  press(0, 57, 100, 9),
                                  source == Source::modWheel ? wheel(9000, value, moved) : pressure(9000, value, moved),
                              });
    };
    const auto still = render(9, 0);
    CHECK(engine::sameBits(render(10, 127).out, still.out));
    CHECK(engine::sameBits(render(0, 127).out, still.out));
    CHECK_FALSE(engine::sameBits(render(9, 127).out, still.out));
}

TEST_CASE("Synth modulation: CC 121 resets its own channel's wheel and pressure", "[engine][synth][modulation]")
{
    const auto s = at44100(22050);
    const auto render = [&](const std::vector<StateIn>& more)
    {
        std::vector<StateIn> e{
            route(0, 0, Source::modWheel, Dest::mixA, -5.0f),
            route(0, 1, Source::aftertouch, Dest::mixA, -3.0f),
            press(0, 57, 100, 9),
            press(0, 64, 100, 10),
        };
        for (const std::uint8_t c : {std::uint8_t{9}, std::uint8_t{10}})
        {
            e.push_back(wheel(0, 100, c));
            e.push_back(pressure(0, 90, c));
        }
        e.insert(e.end(), more.begin(), more.end());
        return renderSynth(s, e);
    };
    const auto reset = render({input(midi::cc(9000, 121, 0, 9))});
    CHECK(engine::sameBits(reset.out, render({wheel(9000, 0, 9), pressure(9000, 0, 9)}).out));
    CHECK_FALSE(engine::sameBits(reset.out, render({}).out));
    CHECK_FALSE(engine::sameBits(reset.out, render({wheel(9000, 0, 9)}).out));
    CHECK_FALSE(engine::sameBits(reset.out, render({pressure(9000, 0, 9)}).out));
}

TEST_CASE("Synth modulation: Step Velocity is read per channel, at its samples", "[engine][synth][modulation]")
{
    auto script = steppingArp();
    script.push_back(route(0, 5, Source::stepVelocity, Dest::mixA, -8.0f));
    script.push_back(press(0, 50, 100, 3));
    script.push_back(press(2117, 57, 100, 7)); // its arpeggiator runs apart from channel 3's
    script.push_back(route(30011, 5, Source::none, Dest::none, 0.0f));
    script.push_back(route(33013, 6, Source::stepVelocity, Dest::cutoffA, -4.0f));
    checkAgainstPrototype(at44100(44100, engine::pad), script);
}

TEST_CASE("Synth modulation: a controller nothing reads changes nothing", "[engine][synth][modulation]")
{
    const auto s = at44100(22050);
    const std::vector<StateIn> held{press(0, 57, 100, 4)};
    auto moved = held;
    for (std::size_t i = 0; i < 100; ++i)
    {
        moved.push_back(wheel(1000 + (i * 101), static_cast<int>(i), 4));
        moved.push_back(pressure(1003 + (i * 101), static_cast<int>(i), 4));
    }
    const auto still = renderSynth(s, held);
    CHECK(engine::energy(still.out) > 1.0);
    CHECK(engine::sameBits(renderSynth(s, moved).out, still.out));
    // Set while unread, then read: the latest value, at any block.
    moved.push_back(route(15007, 0, Source::modWheel, Dest::mixA, -8.0f));
    moved.push_back(route(15007, 1, Source::aftertouch, Dest::cutoffA, 3.0f));
    checkAgainstPrototype(s, moved);
}

TEST_CASE("Synth modulation: a note taken to another channel glides to its controllers", "[engine][synth][modulation]")
{
    const bool legato = GENERATE(true, false);
    auto s = at44100(44100);
    s.polyphony = 1;
    const std::vector<StateIn> script{
        input({.kind = midi::InKind::control, .ctl = midi::Ctl::monoLegato, .value = legato ? 1.0f : 0.0f}),
        route(0, 0, Source::modWheel, Dest::mixA, -5.0f),
        route(0, 1, Source::aftertouch, Dest::pitchAB, 0.1f),
        wheel(0, 127, 5),
        pressure(0, 100, 5),
        press(960, 57, 100, 5),
        press(15001, 60, 100, 6), // channel 6: the wheel and pressure at 0
        press(15101, 62, 100, 5), // back, while it still glides
        lift(21003, 62, 5),       // Mono Legato returns to channel 6's key
        wheel(21050, 60, 6),
    };
    checkAgainstPrototype(s, script);
}

TEST_CASE("Synth modulation: free LFOs stay in step, but not a voice with a rate of its own",
          "[engine][synth][modulation]")
{
    auto s = at44100(66150, engine::pad);
    for (const bool ownRate : {false, true})
    {
        CAPTURE(ownRate);
        std::vector<StateIn> script{
            knob(0, StateKnob::free, 1.0f, 1),
            route(0, 0, Source::lfo2, Dest::mixAB, -5.0f),
        };
        if (ownRate)
        {
            script.push_back(route(0, 1, Source::keytrack, Dest::lfo2Rate, 4.0f));
            script.push_back(route(30000, 1, Source::none, Dest::none, 0.0f)); // its phase stays its own
        }
        for (std::size_t i = 0; i < 4; ++i)
        {
            script.push_back(press(i * 1013, 45 + static_cast<int>(i * 5), 100, static_cast<std::uint8_t>(i)));
        }
        for (std::size_t i = 0; i < 200; ++i)
        {
            script.push_back(knob(12007 + (i * 211), StateKnob::rate, i % 2 == 0 ? 7.0f : 4.0f, 1));
        }
        script.push_back(knob(56001, StateKnob::waveform, 3.0f, 1));
        checkAgainstPrototype(s, script);
    }
}

TEST_CASE("Synth modulation: synced LFOs take the tempo, the note value and their Rate modulation",
          "[engine][synth][modulation]")
{
    auto s = at44100(66150, engine::pad);
    const std::vector<StateIn> script{
        knob(0, StateKnob::sync, 1.0f),
        knob(0, StateKnob::syncValue, 14.0f, 0),
        knob(0, StateKnob::syncValue, 20.0f, 1),
        route(0, 0, Source::lfo1, Dest::mixA, -5.0f),
        route(0, 1, Source::lfo2, Dest::cutoffAB, 3.0f),
        press(0, 50, 100, 2),
        press(1013, 57, 100, 3),
        input(midi::tempo(8011, 93.7)),
        knob(16001, StateKnob::syncValue, 17.0f, 0),
        route(20011, 2, Source::velocity, Dest::lfo1Rate, 1.7f),
        input(midi::tempo(30003, 151.0)),
        knob(40007, StateKnob::free, 1.0f, 0), // Free ignores Sync
        knob(50001, StateKnob::sync, 0.0f),
        input(midi::tempo(52003, 60.0)),    // nothing is synced
        knob(58001, StateKnob::sync, 1.0f), // the latest tempo
    };
    checkAgainstPrototype(s, script);
}

TEST_CASE("Synth modulation: a preset's slots at one sample are one change", "[engine][synth][modulation]")
{
    mod::Slots all{};
    constexpr std::array from{Source::lfo1, Source::modEnv1, Source::velocity, Source::lfo2};
    constexpr std::array to{Dest::pitchA, Dest::mixA, Dest::panA, Dest::volumeA};
    for (std::size_t i = 0; i < all.size(); ++i)
    {
        all[i] = {
            .source = from[i % 4],
            .destination = to[(i / 4) % 4],
            .amount = i < 4 ? 0.05f : -0.2f * static_cast<float>(i),
        };
    }
    std::vector<StateIn> script{route(0, 0, Source::lfo2, Dest::mixA, 5.0f), press(0, 57, 100, 8)};
    script.push_back({.offset = 13013, .kind = StateKind::patch, .all = &all});
    checkAgainstPrototype(at44100(44100), script);
}

TEST_CASE("Synth modulation: setImmediately() and reset()", "[engine][synth][modulation]")
{
    const auto s = at44100(44100);
    // A restored session: the prototype's knobs and patch before it starts.
    const std::array knobs{
        StateKnob::attack, StateKnob::decay,  StateKnob::sustain,  StateKnob::release,   StateKnob::rate,
        StateKnob::gain,   StateKnob::offset, StateKnob::waveform, StateKnob::syncValue, StateKnob::free,
    };
    constexpr std::array values{0.05f, 0.2f, 0.4f, 0.3f, 6.5f, 7.0f, 2.5f, 2.0f, 15.0f, 1.0f};
    mod::Slots all{};
    all[2] = {.source = Source::lfo2, .destination = Dest::mixA, .amount = -6.0f};
    all[9] = {.source = Source::modEnv2, .destination = Dest::cutoffAB, .amount = 3.0f};
    all[10] = {.source = Source::modWheel, .destination = Dest::mixA, .amount = -2.0f};
    all[11] = {.source = Source::aftertouch, .destination = Dest::mixA, .amount = -2.0f};
    all[12] = {.source = Source::lfo1, .destination = Dest::panA, .amount = 5.0f};
    const std::vector<StateIn> notes{press(1000, 57, 100, 6), lift(20011, 57, 6), press(30011, 45, 90, 2)};
    const auto reference = renderState(
        defaults, s, midi::arpOff(), notes,
        [&](StateEngine& e)
        {
            for (std::size_t i = 0; i < knobs.size(); ++i)
            {
                e.knobImmediately(knobs[i], 1, values[i]);
            }
            e.knobImmediately(StateKnob::sync, 0, 1.0f);
            e.setPatch(all);
        },
        [](StateEngine&) {});
    const auto configure = [&](lib::Synth& unit)
    {
        unit.setImmediately(Param::lfoSync, 1.0f); // LFO 1 only: LFO 2 is Free
        for (std::size_t i = 0; i < knobs.size(); ++i)
        {
            unit.setImmediately(paramOf(knobs[i]), values[i], 1);
        }
        unit.setPatch(all);
    };
    const auto events = toLibrary(withTempo(notes));
    const auto r = renderSynth(s, events, configure, [](lib::Synth&) {});
    CHECK(engine::sameBits(r.out, reference.out));
    CHECK(engine::energy(r.out) > 1.0);
    // reset(): the wheel, the LFOs and the held routes as fresh, the knobs kept.
    auto unit = std::make_unique<lib::Synth>(engine::table());
    unit->voices().forEachVoice([&](lib::Synth::Voice& v) { engine::apply(v, s.patch); });
    configure(*unit);
    unit->prepare({.sampleRate = s.sampleRate, .maxBlockSize = 4096, .numChannels = 2});
    Buffer dirty{2, 9000};
    auto mess = toLibrary({press(0, 60, 100, 4), bend(200, 9999, 4), input(midi::tempo(300, 77.0))});
    for (const std::uint8_t c : {std::uint8_t{2}, std::uint8_t{6}})
    {
        mess.push_back(toLibrary({wheel(400, 99, c)}).front());
        mess.push_back(toLibrary({pressure(400, 99, c)}).front());
    }
    unit->process(dirty.block(), mess);
    (*unit).reset();
    Buffer again{2, s.length};
    const auto untimed = toLibrary(notes); // no tempo: 120 BPM again
    unit->process(again.block(), untimed);
    auto fresh = setupFor(s.length, s.length);
    fresh.sampleRate = s.sampleRate;
    CHECK(engine::sameBits(again, renderSynth(fresh, untimed, configure, [](lib::Synth&) {}).out));
}

TEST_CASE("Synth modulation: setImmediately() after prepare() has no ramp", "[engine][synth][modulation]")
{
    const auto p = GENERATE(Param::lfoGain, Param::lfoOffset);
    const auto script = toLibrary({route(0, 0, Source::lfo2, Dest::mixA, -8.0f), press(0, 57, 100, 5)});
    const auto render = [&](bool immediately)
    {
        auto unit = std::make_unique<lib::Synth>(engine::table());
        unit->prepare({.sampleRate = 44100.0f, .maxBlockSize = 4096, .numChannels = 2});
        auto events = script;
        if (immediately)
        {
            unit->setImmediately(p, 3.0f, 1);
        }
        else
        {
            events.insert(events.begin(), parameter(0, p, 3.0f, 1));
        }
        Buffer out{2, 4096};
        unit->process(out.block(), events);
        return out;
    };
    const auto at = render(true);
    CHECK(engine::energy(at) > 0.0);
    CHECK_FALSE(engine::sameBits(at, render(false))); // an event ramps
    auto unit = std::make_unique<lib::Synth>(engine::table());
    unit->setImmediately(p, 3.0f, 1);
    unit->prepare({.sampleRate = 44100.0f, .maxBlockSize = 4096, .numChannels = 2});
    Buffer before{2, 4096};
    unit->process(before.block(), script);
    CHECK(engine::sameBits(at, before));
}

TEST_CASE("Synth modulation: an empty block's modulation events take effect", "[engine][synth][modulation]")
{
    const auto render = [](const std::vector<StateIn>& inEmptyBlock)
    {
        auto unit = std::make_unique<lib::Synth>(engine::table());
        unit->prepare({.sampleRate = 44100.0f, .maxBlockSize = 512, .numChannels = 2});
        Buffer out{2, 8192};
        unit->process(out.block().subBlock(0, 0), toLibrary(inEmptyBlock));
        unit->process(out.block(), toLibrary({press(0, 57, 100, 3)}));
        return out;
    };
    const auto toWheel = route(0, 0, Source::modWheel, Dest::mixA, -8.0f);
    const auto atZero = engine::energy(render({toWheel}));
    const auto up = engine::energy(render({toWheel, wheel(0, 127, 3)}));
    CHECK(up > 0.0);
    CHECK(up < 0.5 * atZero);
}

TEST_CASE("Synth modulation: CC 121 ends a moving pressure at its sample", "[engine][synth][modulation]")
{
    // Only pressure is read, and it still ramps when the reset comes.
    std::vector<StateIn> script{route(0, 0, Source::aftertouch, Dest::mixA, -8.0f), press(0, 57, 100, 11)};
    for (std::size_t t = 2003; t < 18000; t += 1511)
    {
        script.push_back(pressure(t, 127, 11));
        script.push_back(input(midi::cc(t + 97, 121, 0, 11)));
    }
    checkAgainstPrototype(at44100(22050), script);
}

TEST_CASE("Synth modulation: a removed route is read until every voice has left it", "[engine][synth][modulation]")
{
    // 96 kHz, where the crossfade is longer in samples. The route's removal
    // comes just after another change, so it waits for that crossfade.
    auto s = setupFor(48000);
    s.sampleRate = 96000.0f;
    std::vector<StateIn> script{route(0, 0, Source::modWheel, Dest::mixA, -8.0f), press(0, 57, 100, 12)};
    for (const std::size_t t : {std::size_t{9001}, std::size_t{25013}})
    {
        script.push_back(route(t, 1, Source::velocity, Dest::panA, 2.0f));
        script.push_back(route(t + 40, 0, Source::none, Dest::none, 0.0f));
        script.push_back(route(t + 9000, 0, Source::modWheel, Dest::mixA, -8.0f));
        script.push_back(route(t + 9000, 1, Source::none, Dest::none, 0.0f));
    }
    for (std::size_t t = 7; t < 48000; t += 211)
    {
        script.push_back(wheel(t, static_cast<int>((t * 7) % 128), 12));
    }
    checkAgainstPrototype(s, sorted(script));
}

TEST_CASE("Synth modulation: Step Velocity at a fast step, its route coming and going", "[engine][synth][modulation]")
{
    // A value every 66 samples, so its 2 ms ramp never rests.
    auto script = steppingArp(1.5f);
    script.push_back(press(0, 50, 100, 3));
    for (std::size_t i = 0; i < 30; ++i)
    {
        const bool on = i % 2 == 0;
        script.push_back(route(1009 + (i * 1301), 5, on ? Source::stepVelocity : Source::none,
                               on ? Dest::mixA : Dest::none, on ? -8.0f : 0.0f));
    }
    checkAgainstPrototype(at44100(44100, engine::pad), sorted(script));
}

TEST_CASE("Synth modulation: 16 arpeggiators' Step Velocities at one sample", "[engine][synth][modulation]")
{
    auto script = steppingArp();
    script.push_back(route(0, 5, Source::stepVelocity, Dest::mixA, -8.0f));
    for (std::uint8_t c = 0; c < 16; ++c)
    {
        script.push_back(press(0, 40 + c, 100, c));
    }
    checkAgainstPrototype(at44100(22050), script);
}

TEST_CASE("Synth modulation: a free LFO that ran on its own stays on its own", "[engine][synth][modulation]")
{
    auto s = at44100(44100);
    s.polyphony = 1;
    std::vector<StateIn> script{
        knob(0, StateKnob::free, 1.0f, 0),
        knob(0, StateKnob::sync, 1.0f),
        route(0, 0, Source::lfo1, Dest::mixA, -5.0f),
        press(0, 57, 100, 7),
    };
    if (GENERATE(true, false))
    {
        script.push_back(knob(8003, StateKnob::free, 0.0f, 0)); // synced meanwhile
        script.push_back(knob(16007, StateKnob::free, 1.0f, 0));
    }
    else
    {
        // Retriggered inside a voice's segment, Free off only for that.
        script.push_back(knob(8003, StateKnob::free, 0.0f, 0));
        script.push_back(press(8005, 50, 100, 7));
        script.push_back(knob(8007, StateKnob::free, 1.0f, 0));
    }
    script.push_back(knob(24001, StateKnob::rate, 7.0f, 0));
    checkAgainstPrototype(s, script);
}

TEST_CASE("Synth modulation: a part an LFO's Offset brings in is heard from its first sample",
          "[engine][synth][modulation]")
{
    // A pulse that stays at +1: with Offset at +10 the LFO takes Mix A to 0,
    // and the Offset's ramp lifts it. The ramps start on the note's grid
    // points, where a bound taken from the segment's start alone is still 0.
    std::vector<StateIn> script{
        knob(0, StateKnob::waveform, 4.0f),
        knob(0, StateKnob::rate, 0.0f),
        knob(0, StateKnob::offset, 10.0f),
        route(0, 0, Source::lfo1, Dest::mixA, -10.0f),
        press(1000, 57, 100, 9),
    };
    for (std::size_t i = 0; i < 12; ++i)
    {
        script.push_back(knob(1000 + (32 * (94 + (i * 47))), StateKnob::offset, i % 2 == 0 ? -10.0f : 10.0f));
    }
    // Not against the prototype: it renders a moving Offset a sample at a time,
    // so it sees the first sample's bound alone and starts the part a sample late.
    auto s = at44100(22050);
    const auto whole = renderSynth(s, script);
    CHECK(engine::energy(whole.out) > 1.0);
    const auto isZero = [](float x)
    {
        return std::fpclassify(x) == FP_ZERO;
    };
    constexpr std::size_t lifted = 1000 + (32 * 94); // the first ramp's start
    CHECK(std::ranges::all_of(whole.out.channel(0).subspan(lifted - 64, 64), isZero));
    CHECK_FALSE(std::ranges::all_of(whole.out.channel(0).subspan(lifted, 32), isZero));
    for (const auto block : hostBlocks)
    {
        CAPTURE(block);
        s.hostBlock = block;
        CHECK(engine::sameBits(renderSynth(s, script).out, whole.out));
    }
}

TEST_CASE("A synced LFO's increment is exact, and scales by the Rate law", "[modulation][source-context]")
{
    constexpr std::uint64_t increment = 0x0000'1234'5678'9ABCU;
    CHECK(mod::syncedLfoIncrement(increment, 0.0f) == increment);
    CHECK(mod::syncedLfoIncrement(increment, std::nanf("")) == increment);
    CHECK(mod::syncedLfoIncrement(increment, -0.0f) == increment);
    const auto ratio = [&](float sum)
    {
        return static_cast<double>(mod::syncedLfoIncrement(increment, sum)) / static_cast<double>(increment);
    };
    // The free rate's law: x1000 over the knob's 10 units.
    CHECK_THAT(ratio(10.0f), Catch::Matchers::WithinRel(1000.0, 1e-6));
    CHECK_THAT(ratio(-5.0f), Catch::Matchers::WithinRel(std::pow(1000.0, -0.5), 1e-6));
    CHECK_THAT(ratio(30.0f), Catch::Matchers::WithinRel(1000.0, 1e-6)); // held to +-10
    CHECK(mod::syncedLfoIncrement(std::uint64_t{1} << 62U, 10.0f) == std::uint64_t{1} << 63U);
}

TEST_CASE("ControllerRamp: a glide runs from one value to another", "[modulation][controller-ramp]")
{
    mod::ControllerRamp r;
    r.prepare(44100.0);
    const auto length = r.rampSamples();
    r.set(0, 0.9f);
    r.glide(5000, 0.25f, 0.75f);
    CHECK_THAT(r.valueAt(5000), WithinULP(0.25f, 0));
    CHECK_THAT(r.valueAt(5000 + (length / 2)), Catch::Matchers::WithinAbs(0.5, 0.01));
    CHECK_THAT(r.valueAt(5000 + length), WithinULP(0.75f, 0));
    CHECK_THAT(r.valueAt(9999), WithinULP(0.75f, 0));
}
