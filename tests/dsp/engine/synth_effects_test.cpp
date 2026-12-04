// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The master effects as built (M1.8 task 4, stage 2; docs/dsp/
// engine-effects.md, "As built"): dsp::engine::Synth's chain, the global
// destinations and the at-rest check. Bit for bit the stage-1 prototype
// (effects_candidates.hpp) in its decided settings at host blocks 1/37/4096
// and 44.1/48/96 kHz, with no allocation; then each decided rule on its own
// case. The prototype calls none of the Synth's code, so a stubbed Synth can't
// silence the reference.

#include "effects_events.hpp"

#include <anoesis/dsp/engine/synth.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::fx;
using anoesis::test::engine::energy;
using anoesis::test::engine::sameBits;
using lib::Param;

namespace
{

constexpr std::array<std::size_t, 3> hostBlocks{1, 37, 4096};

/// The library against the prototype on `script`, at every host block.
void checkAgainstPrototype(Setup s, const std::vector<FxIn>& script, const midi::Arp& arp = midi::arpOff())
{
    s.hostBlock = 4096;
    const auto reference = renderFx(recommended, s, script, arp);
    REQUIRE(energy(reference.out) > 1.0);
    for (const auto block : hostBlocks)
    {
        CAPTURE(block);
        s.hostBlock = block;
        const auto r = renderSynth(s, script, arp);
        CHECK(sameBits(r.out, reference.out));
        CHECK(r.allocations == 0);
        CHECK(r.dropped == 0);
        CHECK(r.guard == 0);
    }
}

Setup at44100(std::size_t length, const engine::Patch& patch = engine::pad)
{
    Setup s;
    s.patch = patch;
    s.length = length;
    s.sampleRate = 44100.0f;
    return s;
}

/// The two modulated effects, heard.
std::vector<FxIn> targetsOn()
{
    return {
        set(0, FxParam::distortionAmount, 3.0f), set(0, FxParam::distortionMix, 1.0f),
        set(0, FxParam::phaserCenter, 5.0f),     set(0, FxParam::phaserFeedback, 0.5f),
        set(0, FxParam::phaserMix, 0.5f),        set(0, FxParam::distortionOn, 1.0f),
        set(0, FxParam::phaserOn, 1.0f),
    };
}

FxIn modKnob(std::size_t at, StateKnob k, float value, std::uint8_t which = 0)
{
    return in(state::knob(at, k, value, which));
}

FxIn allocatorKnob(std::size_t at, midi::Ctl c, float value)
{
    return in(state::input({.offset = at, .kind = midi::InKind::control, .ctl = c, .value = value}));
}

FxIn pedal(std::size_t at, int value, std::uint8_t channel = 0)
{
    return in(state::input(midi::cc(at, 64, value, channel)));
}

} // namespace

TEST_CASE("Synth effects: bit for bit the decided prototype", "[engine][synth][effects]")
{
    for (const auto rate : {44100.0f, 48000.0f, 96000.0f})
    {
        for (const std::uint64_t seed : {21U, 22U, 23U})
        {
            CAPTURE(rate, seed);
            Setup s{.patch = engine::pad, .length = 60000, .sampleRate = rate};
            checkAgainstPrototype(s, busyFx(seed, s.length, 16000));
        }
    }
}

TEST_CASE("Synth effects: with every effect off, a global route changes nothing", "[engine][synth][effects]")
{
    const auto s = at44100(22050);
    const std::vector<FxIn> played{press(0, 50), press(3001, 57), lift(15000, 50)};
    const auto routed = both(played, {
                                         route(0, 0, Source::lfo1, Dest::phaserFrequency, 5.0f),
                                         route(0, 1, Source::modWheel, Dest::distortionAmount, 5.0f),
                                         in(state::wheel(5003, 90)),
                                     });
    const auto plain = renderSynth(s, played);
    REQUIRE(energy(plain.out) > 1.0);
    CHECK(sameBits(renderSynth(s, routed).out, plain.out));
}

TEST_CASE("Synth effects: each source drives a global destination as decided", "[engine][synth][effects]")
{
    const auto source = GENERATE(Source::velocity, Source::modWheel, Source::keytrack, Source::ampEnvA, Source::ampEnvB,
                                 Source::modEnv1, Source::modEnv2, Source::lfo1, Source::lfo2, Source::aftertouch);
    CAPTURE(static_cast<int>(source));
    const auto script = both(targetsOn(), {
                                              route(0, 9, source, Dest::phaserFrequency, 6.0f),
                                              param(0, Param::portamento, 0.08f),
                                              param(0, Param::masterTune, 452.0f),
                                              param(0, Param::ampRelease, 0.3f, 0),
                                              modKnob(0, StateKnob::decay, 0.1f, 0),
                                              modKnob(0, StateKnob::sustain, 0.4f, 1),
                                              press(101, 50, 30, 2),
                                              in(state::wheel(1507, 100, 2)),
                                              in(state::pressure(1601, 80, 5)),
                                              press(4003, 62, 120, 5), // another channel: the last note's, glided to
                                              in(state::bend(7001, 12000, 5)),
                                              param(8003, Param::bendRange, 12.0f),
                                              in(state::bend(8100, 4000, 5)),
                                              pedal(9001, 127, 2),
                                              lift(9501, 50, 2),
                                              lift(9999, 62, 5),
                                              pedal(16001, 0, 2), // the last note ends here
                                              param(17000, Param::portamentoMode, 1.0f),
                                              press(20011, 40, 90, 2),
                                              lift(24001, 40, 2),
                                              param(25001, Param::ampAttack, 0.2f, 1),
                                              press(26003, 70, 10, 2),
                                          });
    checkAgainstPrototype(at44100(33075), script);
}

TEST_CASE("Synth effects: Mono Legato's global values follow the key that sounds", "[engine][synth][effects]")
{
    const bool before = GENERATE(true, false); // set before prepare(), or as an event
    const auto s = at44100(33075);
    auto script = both(targetsOn(), {
                                        route(0, 0, Source::keytrack, Dest::phaserFrequency, 9.0f),
                                        route(0, 1, Source::velocity, Dest::distortionAmount, 6.0f),
                                        route(0, 2, Source::modWheel, Dest::distortionAmount, -3.0f),
                                        in(state::wheel(0, 110, 4)),
                                        press(307, 45, 60, 3),
                                        press(6007, 69, 127, 4),
                                        press(9001, 57, 20, 3),
                                        press(10001, 57, 99, 3),
                                        lift(13001, 57, 3),
                                        lift(17003, 69, 4),
                                        press(20001, 45, 99, 4),
                                        lift(24001, 45, 4),
                                        allocatorKnob(28001, midi::Ctl::monoLegato, 0.0f),
                                        press(29001, 60, 80, 4),
                                    });
    if (!before)
    {
        script.insert(script.begin(), allocatorKnob(0, midi::Ctl::monoLegato, 1.0f));
        checkAgainstPrototype(s, script);
        return;
    }
    auto events = script;
    events.insert(events.begin(), allocatorKnob(0, midi::Ctl::monoLegato, 1.0f));
    const auto asEvent = renderSynth(s, events);
    const auto restored = renderSynth(
        s, midi::arpOff(), script, [](lib::Synth& unit) { unit.setImmediately(Param::monoLegato, 1.0f); },
        [](lib::Synth&, std::size_t) {});
    CHECK(sameBits(restored.out, asEvent.out));
}

TEST_CASE("Synth effects: the arpeggiator's notes gate the global envelopes", "[engine][synth][effects]")
{
    auto arp = midi::arpOff();
    arp.steps.enabled = true;
    const auto script = both(targetsOn(), {
                                              allocatorKnob(0, midi::Ctl::arpGate, 0.5f),
                                              route(0, 0, Source::modEnv1, Dest::phaserFrequency, 5.0f),
                                              route(0, 1, Source::stepVelocity, Dest::distortionAmount, 5.0f),
                                              modKnob(0, StateKnob::sustain, 0.0f),
                                              press(0, 50, 100, 3),
                                              press(0, 57, 100, 3),
                                              press(9001, 45, 100, 6),
                                              lift(30001, 50, 3),
                                          });
    checkAgainstPrototype(at44100(44100), script, arp);
}

TEST_CASE("Synth effects: the global LFOs, free, synced, and modulated themselves", "[engine][synth][effects]")
{
    const auto script = both(targetsOn(), {
                                              route(0, 0, Source::lfo1, Dest::phaserFrequency, 5.0f),
                                              route(0, 1, Source::lfo2, Dest::lfo1Rate, 3.0f),
                                              route(0, 2, Source::modWheel, Dest::lfo2Rate, 4.0f),
                                              route(0, 3, Source::aftertouch, Dest::lfo1Gain, -6.0f),
                                              press(0, 50),
                                              in(state::wheel(5001, 100)),
                                              in(state::pressure(7001, 100)),
                                              modKnob(9001, StateKnob::free, 1.0f, 0),
                                              modKnob(14003, StateKnob::free, 0.0f, 0),
                                              modKnob(17001, StateKnob::sync, 1.0f),
                                              in(state::input(midi::tempo(20001, 97.0))),
                                              modKnob(22001, StateKnob::waveform, 2.0f, 0),
                                              modKnob(23001, StateKnob::offset, 4.0f, 0),
                                              press(26001, 57),
                                          });
    checkAgainstPrototype(at44100(33075), script);
}

TEST_CASE("Synth effects: a global route alone makes its controllers exact", "[engine][synth][effects]")
{
    // The wheel moves all the time, on the last note's channel, as its only
    // reader comes and goes.
    std::vector<FxIn> moves{press(0, 50, 100, 7), press(15001, 62, 100, 8)};
    for (std::size_t t = 3; t < 33000; t += 97)
    {
        moves.push_back(in(state::wheel(t, static_cast<int>((t * 11) % 128), 7)));
        moves.push_back(in(state::wheel(t + 40, static_cast<int>((t * 5) % 128), 8)));
    }
    for (const std::size_t t : {std::size_t{2001}, std::size_t{14001}})
    {
        moves.push_back(route(t, 0, Source::modWheel, Dest::phaserFrequency, 7.0f));
        moves.push_back(route(t + 8000, 0, Source::none, Dest::none, 0.0f));
        moves.push_back(route(t + 8040, 1, Source::velocity, Dest::distortionAmount, 1.0f));
    }
    checkAgainstPrototype(at44100(33075), both(targetsOn(), moves));
}

TEST_CASE("Synth effects: setImmediately() is the prototype's, and reset() starts afresh", "[engine][synth][effects]")
{
    const auto s = at44100(22050);
    const std::vector<FxIn> played{press(0, 50), press(5001, 57, 60, 2)};
    mod::Slots slots{};
    slots[3] = {.source = Source::lfo2, .destination = Dest::phaserFrequency, .amount = 5.0f};
    slots[4] = {.source = Source::velocity, .destination = Dest::distortionAmount, .amount = 5.0f};
    const auto reference = renderFx(
        recommended, s, midi::arpOff(), played,
        [&](EffectsEngine& e)
        {
            for (const auto& p : everyEffect())
            {
                e.setImmediately(p.param, p.value, p.index);
            }
            e.setPatch(slots);
        },
        [](EffectsEngine&, std::size_t) {});
    const auto configure = [&](lib::Synth& unit)
    {
        for (const auto& p : everyEffect())
        {
            unit.setImmediately(fx::paramOf(p.param), p.value, p.index);
        }
        unit.setPatch(slots);
    };
    const auto r = renderSynth(s, midi::arpOff(), played, configure, [](lib::Synth&, std::size_t) {});
    REQUIRE(energy(r.out) > 1.0);
    CHECK(sameBits(r.out, reference.out));

    auto unit = std::make_unique<lib::Synth>(engine::table());
    unit->voices().forEachVoice([&](lib::Synth::Voice& v) { engine::apply(v, s.patch); });
    for (std::uint8_t k = 0; k < 2; ++k)
    {
        unit->setImmediately(Param::cutoff, s.patch.cutoff, k);
        unit->setImmediately(Param::resonance, s.patch.resonance, k);
    }
    configure(*unit);
    unit->prepare({.sampleRate = s.sampleRate, .maxBlockSize = 4096, .numChannels = 2});
    Buffer dirty{2, 9000};
    unit->process(dirty.block(), fx::toLibrary({
                                     press(0, 70, 100, 4),
                                     pedal(50, 127, 4),
                                     in(state::bend(60, 9999, 4)),
                                     in(state::input(midi::tempo(100, 77.0))),
                                 }));
    (*unit).reset();
    Buffer again{2, s.length};
    unit->process(again.block(), fx::toLibrary(played));
    CHECK(sameBits(again, reference.out));
}

TEST_CASE("Synth effects: at rest is exact silence, with nothing to come", "[engine][synth][effects]")
{
    auto unit = std::make_unique<lib::Synth>(engine::table());
    unit->prepare({.sampleRate = 48000.0f, .maxBlockSize = 512, .numChannels = 2});
    CHECK(unit->isAtRest());
    Buffer out{2, 512};
    unit->process(out.block(), fx::toLibrary({press(0, 57)}));
    CHECK_FALSE(unit->isAtRest()); // a voice alone, every effect off
    unit->process(out.block(), fx::toLibrary({lift(0, 57)}));
    const auto run = [&](const std::vector<FxIn>& e, std::size_t blocks = 1)
    {
        unit->process(out.block(), fx::toLibrary(e));
        for (std::size_t b = 1; b < blocks; ++b)
        {
            unit->process(out.block(), {});
        }
    };
    // Every effect on, the phaser included, with a short delay and reverb.
    run(everyEffect());
    run({set(0, FxParam::delayFeedback, 0.1f), set(0, FxParam::reverbSize, 0.0f)}, 10);
    run({press(0, 57)});
    CHECK_FALSE(unit->isAtRest());
    run({lift(0, 57)}, 40);
    CHECK_FALSE(unit->isAtRest()); // the note is over, its echoes aren't
    std::size_t blocks = 0;
    for (; blocks < 2000 && !unit->isAtRest(); ++blocks)
    {
        run({});
    }
    CAPTURE(blocks);
    REQUIRE(unit->isAtRest());
    for (int b = 0; b < 200; ++b)
    {
        run({});
        REQUIRE(energy(out) <= 0.0);
        REQUIRE(unit->isAtRest());
    }
}

TEST_CASE("Synth effects: keys the arpeggiator holds, or an empty block's, are not rest", "[engine][synth][effects]")
{
    auto unit = std::make_unique<lib::Synth>(engine::table());
    unit->prepare({.sampleRate = 48000.0f, .maxBlockSize = 512, .numChannels = 2});
    Buffer out{2, 512};
    unit->process(out.block().subBlock(0, 0), fx::toLibrary({press(0, 57)}));
    CHECK_FALSE(unit->isAtRest()); // it plays in the next block
    unit->process(out.block(), fx::toLibrary({lift(1, 57)}));
    for (int b = 0; b < 100; ++b)
    {
        unit->process(out.block(), {});
    }
    REQUIRE(unit->isAtRest());
    // A slow arpeggiator with a short gate: silent between its notes.
    unit->process(out.block(), fx::toLibrary({
                                   allocatorKnob(0, midi::Ctl::arpSwitch, 1.0f),
                                   allocatorKnob(0, midi::Ctl::arpSync, 0.0f),
                                   allocatorKnob(0, midi::Ctl::arpTimeMilliseconds, 900.0f),
                                   allocatorKnob(0, midi::Ctl::arpGate, 0.01f),
                                   press(0, 57),
                               }));
    bool silent = false;
    for (int b = 0; b < 70; ++b)
    {
        unit->process(out.block(), {});
        silent = silent || energy(out) <= 0.0;
        CHECK_FALSE(unit->isAtRest());
    }
    CHECK(silent);
    unit->process(out.block(), fx::toLibrary({lift(0, 57)}));
    for (int b = 0; b < 100; ++b)
    {
        unit->process(out.block(), {});
    }
    CHECK(unit->isAtRest());
}
