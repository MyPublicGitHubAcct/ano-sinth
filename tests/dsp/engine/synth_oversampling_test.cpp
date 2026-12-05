// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The oversampling options as built (M1.8 task 5, stage 2; docs/dsp/
// engine-oversampling.md, "As built"). Bit for bit the stage-1 prototype, then
// each decided rule. The prototype wraps the same Synth at 1x, so a comparison
// also requires that something is heard.

#include "oversampling_support.hpp"

#include <anoesis/dsp/engine/synth.hpp>
#include <anoesis/dsp/output/peak_meter.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::os;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinULP;
using engine::energy;
using engine::sameBits;
using lib::Param;

namespace
{

fx::SynthRender renderAt(std::size_t factor, const Setup& s, const std::vector<fx::FxIn>& script)
{
    return fx::renderSynth(
        s, midi::arpOff(), script, [&](lib::Synth& e) { e.setOversampling(factor); }, [](lib::Synth&, std::size_t) {});
}

struct Case
{
    std::size_t factor = 2;
    float sampleRate = 48000.0f;
    std::size_t length = 24000;
};

std::unique_ptr<lib::Synth> synthAt(std::size_t factor, float sampleRate = 48000.0f)
{
    auto e = std::make_unique<lib::Synth>(engine::table());
    e->setOversampling(factor);
    e->prepare({.sampleRate = sampleRate, .maxBlockSize = 512, .numChannels = 2});
    return e;
}

/// One block with a key pressed at its start.
Buffer pressed(lib::Synth& e, std::size_t length = 512)
{
    Buffer out{2, length};
    e.process(out.block(), fx::toLibrary({fx::press(0, 57)}));
    return out;
}

} // namespace

TEST_CASE("Synth oversampling: bit for bit the decided prototype", "[engine][synth][oversampling]")
{
    const auto c = GENERATE(Case{.factor = 2, .sampleRate = 44100.0f}, Case{.factor = 2, .sampleRate = 96000.0f},
                            Case{.factor = 4}, Case{.factor = 8, .length = 16000},
                            Case{.factor = 16, .sampleRate = 44100.0f, .length = 14000});
    CAPTURE(c.factor, c.sampleRate);
    Setup s{.patch = engine::pad, .polyphony = 4, .length = c.length, .hostBlock = 4096, .sampleRate = c.sampleRate};
    auto script = fx::busyFx(51, s.length, 6000);
    script.push_back(fx::param(1501, Param::mainVolume, 0.3f));
    script.push_back(fx::param(3001, Param::mainVolume, 0.9f));
    const auto reference = renderOversampled({.ratio = c.factor}, s, script);
    REQUIRE(energy(reference.out) > 1.0);
    for (const std::size_t block : {1U, 37U, 4096U})
    {
        CAPTURE(block);
        s.hostBlock = block;
        const auto r = renderAt(c.factor, s, script);
        CHECK(sameBits(r.out, reference.out));
        CHECK(r.allocations == 0);
        CHECK(r.dropped == 0);
        CHECK(r.guard == 0);
    }
}

TEST_CASE("Synth oversampling: a block longer than prepare()'s", "[engine][synth][oversampling]")
{
    Setup s{.patch = engine::pad, .polyphony = 4, .length = 16000, .hostBlock = 4096};
    const auto script = fx::busyFx(52, s.length, 4000);
    const auto reference = renderAt(4, s, script);
    REQUIRE(energy(reference.out) > 1.0);
    s.maxBlock = 100;
    const auto r = renderAt(4, s, script);
    CHECK(sameBits(r.out, reference.out));
    CHECK(r.allocations == 0);
}

TEST_CASE("Synth oversampling: the factor is prepare()'s", "[engine][synth][oversampling]")
{
    const auto plain = synthAt(1);
    const auto reference = pressed(*plain);
    REQUIRE(energy(reference) > 0.0);

    auto e = synthAt(1);
    e->setOversampling(4);
    CHECK(e->oversampling() == 1);
    CHECK(sameBits(pressed(*e), reference)); // not yet
    e->prepare({.sampleRate = 48000.0f, .maxBlockSize = 512, .numChannels = 2});
    CHECK(e->oversampling() == 4);
    const auto four = pressed(*e);
    CHECK(energy(four) > 0.0);
    CHECK_FALSE(sameBits(four, reference));
    // reset() keeps it, and starts the decimator from rest.
    (*e).reset();
    CHECK(sameBits(pressed(*e), four));
    // prepare() again while the note rings is a fresh engine.
    e->prepare({.sampleRate = 48000.0f, .maxBlockSize = 512, .numChannels = 2});
    CHECK(sameBits(pressed(*e), four));
    // Back at 1x, as if it had never left; the note that rang is silenced.
    e->setOversampling(1);
    e->prepare({.sampleRate = 48000.0f, .maxBlockSize = 512, .numChannels = 2});
    CHECK(sameBits(pressed(*e), reference));
}

TEST_CASE("Synth oversampling: a factor it doesn't have is the one below", "[engine][synth][oversampling]")
{
    constexpr std::array<std::array<std::size_t, 2>, 6> cases{{{0, 1}, {1, 1}, {3, 2}, {7, 4}, {16, 16}, {1000, 16}}};
    for (const auto& [asked, given] : cases)
    {
        CAPTURE(asked);
        CHECK(synthAt(asked)->oversampling() == given);
    }
}

TEST_CASE("Synth oversampling: at rest is exact silence, the decimator included", "[engine][synth][oversampling]")
{
    const auto factor = GENERATE(std::size_t{2}, std::size_t{16});
    CAPTURE(factor);
    auto e = synthAt(factor);
    CHECK(e->isAtRest());
    CHECK(energy(pressed(*e)) > 0.0);
    Buffer out{2, 1}; // one sample at a time, so that nothing rings unseen
    e->process(out.block(), fx::toLibrary({fx::lift(0, 57)}));
    std::size_t samples = 0;
    for (; samples < 96000 && !e->isAtRest(); ++samples)
    {
        e->process(out.block(), {});
    }
    REQUIRE(e->isAtRest());
    double after = 0.0;
    for (std::size_t i = 0; i < 1000; ++i)
    {
        e->process(out.block(), {});
        after += energy(out);
    }
    CHECK(after <= 0.0);
}

TEST_CASE("Synth oversampling: the meter reads what the host gets", "[engine][synth][oversampling]")
{
    auto e = synthAt(4);
    dsp::StereoPeakMeter reference;
    reference.prepare({.sampleRate = 48000.0f, .maxBlockSize = 512, .numChannels = 2});
    auto out = pressed(*e);
    reference.process(out.block());
    REQUIRE(reference.channel(0).reading() > 0.0f);
    CHECK_THAT(e->meter().channel(0).reading(), WithinULP(reference.channel(0).reading(), 0));
    // After the hold (0.5 s), the fall: both at the host's rate.
    e->process(out.block(), fx::toLibrary({fx::lift(0, 57)}));
    reference.process(out.block());
    for (int i = 0; i < 80; ++i)
    {
        e->process(out.block(), {});
        reference.process(out.block());
    }
    CHECK(e->meter().channel(0).reading() > 0.0f);
    CHECK_THAT(e->meter().channel(0).reading(), WithinULP(reference.channel(0).reading(), 0));
}

TEST_CASE("Synth oversampling: a wheel moved while its removed route fades, at its sample",
          "[engine][synth][oversampling]")
{
    Setup s{.patch = engine::pad, .length = 12000, .hostBlock = 4096};
    // The removal waits for another change's crossfade.
    std::vector<fx::FxIn> script{
        fx::route(0, 0, fx::Source::modWheel, fx::Dest::mixA, -8.0f),
        fx::press(0, 57),
        fx::route(6001, 1, fx::Source::velocity, fx::Dest::panA, 2.0f),
        fx::route(6041, 0, fx::Source::none, fx::Dest::none, 0.0f),
    };
    for (std::size_t t = 7; t < s.length; t += 53)
    {
        script.push_back(fx::in(state::wheel(t, static_cast<int>((t * 7) % 128))));
    }
    const auto reference = renderAt(4, s, script);
    REQUIRE(energy(reference.out) > 1.0);
    s.hostBlock = 1;
    CHECK(sameBits(renderAt(4, s, script).out, reference.out));
}

TEST_CASE("Synth oversampling: the highest rate and factor", "[engine][synth][oversampling]")
{
    auto e = synthAt(16, 192000.0f);
    const auto out = pressed(*e, 4096);
    CHECK(energy(out) > 0.0);
    CHECK(e->guardCount() == 0);
}

TEST_CASE("Synth oversampling: noise is as loud at every factor and rate", "[engine][synth][oversampling]")
{
    Setup s{.patch = engine::initPatch, .length = 48000};
    s.patch.waves.fill(dsp::Waveform::noise);
    // Through a lowpass at 1 kHz: holding softens the top octave (decided).
    s.patch.cutoff = 2.8f;
    const std::vector<fx::FxIn> script{fx::param(0, Param::controlCutoff, 5.0f), fx::press(0, 57)};
    const auto level = [&](std::size_t factor, float rate)
    {
        s.sampleRate = rate;
        s.length = static_cast<std::size_t>(rate);
        const auto r = renderAt(factor, s, script);
        return 10.0 * std::log10(energy(r.out) / static_cast<double>(rate));
    };
    const double reference = level(1, 48000.0f);
    REQUIRE(reference > -60.0);
    CHECK_THAT(level(2, 48000.0f), WithinAbs(reference, 0.1));
    CHECK_THAT(level(4, 48000.0f), WithinAbs(reference, 0.1));
    CHECK_THAT(level(1, 96000.0f), WithinAbs(reference, 0.1));
}
