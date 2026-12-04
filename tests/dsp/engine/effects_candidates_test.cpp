// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The prototype of the master effects in the engine (M1.8 task 4, stage 1;
// docs/dsp/engine-effects.md).

#include "effects_support.hpp"

#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/filters/keytrack.hpp>
#include <anoesis/dsp/modulation/registry.hpp>
#include <anoesis/dsp/modulation/routing.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::fx;
using anoesis::test::engine::energy;
using anoesis::test::engine::sameBits;

TEST_CASE("EffectsEngine: every effect off is the engine without them, to the bit", "[engine-effects]")
{
    const Setup s{.patch = engine::pad, .length = 96000, .hostBlock = 441};
    const auto script = state::busyState(3, s.length, 9600);
    std::vector<FxIn> e;
    e.reserve(script.size());
    for (const auto& ev : script)
    {
        e.push_back(in(ev));
    }
    const auto without = state::renderState(state::defaultSettings, s, script);
    const auto with = renderFx(recommended, s, e);
    REQUIRE(energy(without.out) > 1.0);
    CHECK(sameBits(with.out, without.out));
    CHECK(with.guard == 0);
}

TEST_CASE("EffectsEngine: the output doesn't depend on the host's blocks", "[engine-effects]")
{
    const auto seed = GENERATE(std::uint64_t{1}, std::uint64_t{2}, std::uint64_t{3});
    const auto sampleRate = seed == 2 ? 44100.0f : 48000.0f;
    Setup s{.patch = engine::pad, .length = 72000, .sampleRate = sampleRate};
    const auto script = busyFx(seed, s.length, 24000);
    const auto arp = midi::arpOff();
    Settings settings;
    settings.skip = seed == 3 ? Skip::grid : Skip::none;
    s.hostBlock = 4096;
    const auto reference = renderFx(settings, s, script, arp);
    REQUIRE(energy(reference.out) > 1.0);
    CHECK(reference.guard == 0);
    CHECK(reference.dropped == 0);
    for (const auto block : std::vector<std::size_t>{1, 37, 64, 512})
    {
        s.hostBlock = block;
        CAPTURE(seed, block);
        CHECK(sameBits(renderFx(settings, s, script, arp).out, reference.out));
    }
}

TEST_CASE("EffectsEngine: splitting one effect is splitting the chain, to the bit", "[engine-effects]")
{
    const Setup s{.patch = engine::pad, .length = 96000, .hostBlock = 512};
    const auto script = busyFx(5, s.length, 9600);
    Settings chain;
    chain.split = Split::chain;
    const auto one = renderFx(recommended, s, script);
    REQUIRE(energy(one.out) > 1.0);
    CHECK(sameBits(one.out, renderFx(chain, s, script).out));
}

namespace
{

/// The sources alone, one of them routed to Distortion Amount at 10, moved by
/// the notes as the allocator gets them.
class Played
{
public:
    explicit Played(Source s, const SourceRules& rules = {}) : sources(rules, 1)
    {
        mod::Slots slots{};
        slots[8] = {.source = s, .destination = Dest::distortionAmount, .amount = 10.0f};
        sources.setSlots(slots);
        sources.prepare({.sampleRate = 48000.0f, .maxBlockSize = 512, .numChannels = 2});
        at(0);
    }
    void note(dsp::VoiceEventKind kind, int value, int velocity = 100, int channel = 0)
    {
        sources.onNote({.kind = kind, .value = value, .velocity = velocity, .channel = channel});
    }
    void press(int key, int velocity = 100, int channel = 0)
    {
        note(dsp::VoiceEventKind::noteOn, key, velocity, channel);
    }
    void lift(int key, int channel = 0)
    {
        note(dsp::VoiceEventKind::noteOff, key, 0, channel);
    }
    /// On by `samples` (whole segments), evaluating each grid point: the
    /// source's value, 0-1.
    float run(std::size_t samples)
    {
        float value = 0.0f;
        for (std::size_t i = 0; i < samples; i += gridSamples)
        {
            value = at(now + gridSamples);
        }
        return value;
    }
    [[nodiscard]] GlobalSources& operator*() noexcept
    {
        return sources;
    }

private:
    float at(std::uint64_t t)
    {
        now = t;
        sources.advance(t);
        return sources.evaluate().sums[0] / 10.0f;
    }

    GlobalSources sources;
    std::uint64_t now = 0;
};

} // namespace

using Catch::Matchers::WithinAbs;

TEST_CASE("GlobalSources: one envelope for the phrase", "[engine-effects]")
{
    Played p{Source::modEnv1};
    (*p).knobImmediately(StateKnob::attack, 0, 0.0f);
    (*p).knobImmediately(StateKnob::decay, 0, 0.1f);
    (*p).knobImmediately(StateKnob::sustain, 0, 0.5f);
    (*p).knobImmediately(StateKnob::release, 0, 0.05f);
    p.run(320);
    p.press(60);
    CHECK(p.run(320) > 0.8f);
    CHECK_THAT(p.run(48000), WithinAbs(0.5, 0.01));
    p.press(64); // the second key doesn't start it again
    CHECK_THAT(p.run(320), WithinAbs(0.5, 0.01));
    p.lift(60);
    CHECK_THAT(p.run(9600), WithinAbs(0.5, 0.01));
    p.note(dsp::VoiceEventKind::pedal, 127);
    p.lift(64); // the pedal holds it
    CHECK_THAT(p.run(9600), WithinAbs(0.5, 0.01));
    p.note(dsp::VoiceEventKind::pedal, 0);
    CHECK_THAT(p.run(9600), WithinAbs(0.0, 0.01));
}

TEST_CASE("GlobalSources: the last note's velocity and keytrack", "[engine-effects]")
{
    Played velocity{Source::velocity};
    velocity.press(60, 127);
    CHECK_THAT(velocity.run(960), WithinAbs(1.0, 1e-5));
    velocity.press(64, 64);
    CHECK_THAT(velocity.run(960), WithinAbs(64.0 / 127.0, 1e-5));
    velocity.lift(64); // the last one played, held or not
    CHECK_THAT(velocity.run(960), WithinAbs(64.0 / 127.0, 1e-5));

    Played keytrack{Source::keytrack};
    const auto of = [](float note)
    {
        return static_cast<double>(dsp::keytrackSource(note));
    };
    keytrack.note(dsp::VoiceEventKind::monoLegato, 1);
    keytrack.press(48);
    CHECK_THAT(keytrack.run(960), WithinAbs(of(48.0f), 1e-5));
    keytrack.press(72);
    CHECK_THAT(keytrack.run(960), WithinAbs(of(72.0f), 1e-5));
    keytrack.lift(72); // Mono Legato goes back to the key held
    CHECK_THAT(keytrack.run(960), WithinAbs(of(48.0f), 1e-5));
    keytrack.note(dsp::VoiceEventKind::pitchBend, 0); // down 2 semitones
    CHECK_THAT(keytrack.run(960), WithinAbs(of(46.0f), 1e-5));
}

TEST_CASE("GlobalSources: the mod wheel of the last note's channel", "[engine-effects]")
{
    const auto wheel = [](Played& p, int value, std::uint8_t channel)
    {
        (*p).onState(state::wheel(0, value, channel));
    };
    Played p{Source::modWheel};
    p.press(60, 100, 3);
    wheel(p, 127, 3);
    CHECK_THAT(p.run(960), WithinAbs(1.0, 1e-5));
    wheel(p, 64, 5); // another channel's
    CHECK_THAT(p.run(960), WithinAbs(1.0, 1e-5));
    p.press(62, 100, 5);
    CHECK_THAT(p.run(96), WithinAbs(1.0 - ((63.0 / 127.0) * 96.0 / 240.0), 1e-4)); // over 5 ms
    CHECK_THAT(p.run(960), WithinAbs(64.0 / 127.0, 1e-5));
}

TEST_CASE("GlobalSources: a synced LFO starts with the phrase and keeps the beat", "[engine-effects]")
{
    Played p{Source::lfo1};
    (*p).knobImmediately(StateKnob::sync, 0, 1.0f);
    p.run(96000); // at its rate, anywhere in its cycle
    p.press(60);
    const auto start = (*p).lfoCopy(0).phase();
    p.run(4800000);
    const auto increment = dsp::notePhaseIncrement(dsp::syncNoteValues[12], 120.0, 48000.0);
    CHECK((*p).lfoCopy(0).phase() == start + (increment * 4800000U));
}
