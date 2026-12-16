// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The step sequencer as built (M1.6 task 4, stage 2; docs/dsp/
// arpeggiator-steps.md, "As built"): dsp::sequencing's ArpSteps and the
// Arpeggiator's steps, and Step Velocity as the engine's ControllerRamp in
// dsp::Voice. Bit for bit the stage-1 prototype in its decided settings (its
// defaults): the voice events and Step Velocity's values at host blocks
// 1/37/4096, and the audio through the gater; each decided rule on its own
// case; the voice unchanged with no route reading Step Velocity; and no
// allocation.

#include "arp_steps_library.hpp"

#include <anoesis/dsp/modulation/controller_ramp.hpp>
#include <anoesis/dsp/modulation/source_bound.hpp>
#include <anoesis/dsp/modulation/source_context.hpp>
#include <anoesis/dsp/sequencing/arp_steps.hpp>
#include <anoesis/dsp/sequencing/arpeggiator.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <utility>
#include <vector>

namespace
{

using namespace anoesis::test::arp_step;
using anoesis::test::AllocationCounter;
using anoesis::test::bitIdentical;
using anoesis::test::Buffer;
using Catch::Matchers::WithinULP;
using seq::ArpMode;

constexpr std::uint64_t step16 = 6000; // 1/16 at 120 BPM, 48 kHz

std::vector<ScriptKey> holdKeys(std::initializer_list<int> keys, std::uint64_t from, std::uint64_t to,
                                int velocity = 100)
{
    std::vector<ScriptKey> s;
    for (const int k : keys)
    {
        s.push_back(press(from, k, velocity));
    }
    for (const int k : keys)
    {
        s.push_back(lift(to, k));
    }
    std::ranges::stable_sort(s, {}, &ScriptKey::at);
    return s;
}

std::vector<ScriptKey> busyScript()
{
    std::vector<ScriptKey> s{
        press(0, 48, 90),     press(0, 52, 70),     press(1500, 55, 110),  lift(20000, 52),  press(26000, 59, 40),
        lift(30000, 48),      lift(30000, 55),      press(30000, 50, 127), lift(52000, 50),  lift(52000, 59),
        press(60000, 60, 64), press(60010, 64, 30), press(60020, 67, 99),  lift(80000, 60),  lift(81000, 64),
        lift(90000, 67),      press(91000, 62, 80), press(91000, 50, 112), lift(110000, 62), lift(110000, 50),
    };
    std::ranges::stable_sort(s, {}, &ScriptKey::at);
    return s;
}

/// Every rule of the step sequencer at once: rests, holds (into rests and
/// onto the same key), transposes.
Steps busySteps()
{
    Steps s{};
    for (std::size_t i = 0; i < seq::stepCount; ++i)
    {
        s[i] = {
            .transpose = (i % 3) == 0 ? 0 : static_cast<int>((i * 5) % 13) - 6,
            .velocity = (i % 5) == 3 ? 0 : 30 + static_cast<int>(6 * i),
            .hold = (i % 4) == 1 || i == 6,
        };
    }
    return s;
}

Spec specFor(ArpMode mode, std::size_t length = 48000)
{
    Spec s;
    s.pattern.mode = mode;
    s.length = length;
    s.audio = false;
    s.steps.endOverruns = true; // the library ends overruns (task 5)
    return s;
}

std::vector<Timed> ons(const Render& r)
{
    std::vector<Timed> out;
    for (const auto& e : r.events)
    {
        if (e.event.kind == dsp::VoiceEventKind::noteOn)
        {
            out.push_back(e);
        }
    }
    return out;
}

/// Checks a voice's Step Velocity against the ramp at every sample (a
/// mirror given each value at its sample as the samples go by), and against
/// the bound the voice took for it.
class StepObserver final : public mod::SourceObserver
{
public:
    StepObserver()
    {
        mirror.prepare(48000.0);
    }

    /// A value set at absolute sample `at` (in order).
    void expect(std::uint64_t at, float value)
    {
        sets.emplace_back(at, value);
    }

    void observe(const mod::SourceObservation& chunk) noexcept override
    {
        const auto s = static_cast<std::size_t>(mod::Source::stepVelocity);
        if (chunk.rebound)
        {
            bound = chunk.bounds[s];
        }
        for (std::size_t i = 0; i < chunk.length; ++i)
        {
            const auto t = chunk.time + i;
            while (next < sets.size() && sets[next].first <= t)
            {
                mirror.set(sets[next].first, sets[next].second);
                ++next;
            }
            const float v = chunk.values[s][i];
            ++checked;
            mismatched += std::bit_cast<std::uint32_t>(v) == std::bit_cast<std::uint32_t>(mirror.valueAt(t)) ? 0U : 1U;
            outside += bound.contains(v) ? 0U : 1U;
        }
    }

    std::size_t checked = 0;
    std::size_t mismatched = 0;
    std::size_t outside = 0;

private:
    mod::ControllerRamp mirror{mod::stepVelocityRampMilliseconds};
    std::vector<std::pair<std::uint64_t, float>> sets;
    std::size_t next = 0;
    mod::Interval bound{};
};

} // namespace

TEST_CASE("Arp steps library: the pure rules", "[dsp][sequencing][arp-steps-library]")
{
    STATIC_REQUIRE(seq::mixVelocities(64, 127) == 64);
    STATIC_REQUIRE(seq::mixVelocities(64, 64) == 32);
    STATIC_REQUIRE(seq::mixVelocities(100, 96) == 76);
    STATIC_REQUIRE(seq::mixVelocities(1, 1) == 1);
    STATIC_REQUIRE(seq::stepVelocityOf({.velocity = -3}) == 0);
    STATIC_REQUIRE(seq::stepVelocityOf({.velocity = 200}) == 127);
    for (int a = 1; a <= 127; ++a)
    {
        for (int s = 1; s <= 127; ++s)
        {
            CHECK(seq::mixVelocities(a, s) == mixVelocities(VelocityMix::product, a, s));
        }
    }
    for (std::size_t m = 0; m < seq::modeCount; ++m)
    {
        for (std::size_t v = 0; v < seq::velocityModeCount; ++v)
        {
            const auto mode = static_cast<ArpMode>(m);
            CHECK(seq::stepsApply(mode, static_cast<seq::VelocityMode>(v)) ==
                  stepsApply(StepUse::whenUsed, mode, static_cast<VelocityMode>(v)));
        }
    }
    // The counter is the prototype's Wrap count under random Wrap changes.
    dsp::Random random{5};
    seq::StepCounter library;
    StepCounter prototype;
    library.start();
    prototype.start();
    for (int i = 0; i < 20000; ++i)
    {
        const std::size_t wrap = random.nextUint32() % 20;
        CHECK(library.advance(wrap) == prototype.advance(StepIndex::wrapCount, wrap));
        if (random.nextUint32() % 500 == 0)
        {
            library.start();
            prototype.start();
        }
    }
}

TEST_CASE("Arp steps library: ControllerRamp's length, the wheel's unchanged", "[dsp][sequencing][arp-steps-library]")
{
    mod::ControllerRamp wheel;
    wheel.prepare(48000.0);
    CHECK(wheel.rampSamples() == 240);
    wheel.prepare(44100.0);
    CHECK(wheel.rampSamples() == 221);
    mod::ControllerRamp step{mod::stepVelocityRampMilliseconds};
    step.prepare(48000.0);
    CHECK(step.rampSamples() == 96);
    step.prepare(44100.0);
    CHECK(step.rampSamples() == 88);
    mod::ControllerRamp hard{0.0};
    hard.prepare(48000.0);
    hard.set(100, 0.75f);
    CHECK_THAT(hard.valueAt(100), WithinULP(0.75f, 0));
    CHECK(hard.isSteadyFrom(100));
}

TEST_CASE("Arp steps library: bit for bit the prototype's events and values at host blocks 1/37/4096",
          "[dsp][sequencing][arp-steps-library]")
{
    std::size_t renders = 0;
    for (const auto mode :
         {ArpMode::up, ArpMode::upDown2, ArpMode::random, ArpMode::ordered, ArpMode::step, ArpMode::chord})
    {
        for (const auto velocity :
             {VelocityMode::key, VelocityMode::hold, VelocityMode::step, VelocityMode::stepKey, VelocityMode::stepHold})
        {
            for (const bool enabled : {true, false})
            {
                for (const double gate : {0.0, 0.55, 1.0})
                {
                    auto spec = specFor(mode, 120000);
                    spec.pattern.octaves = 2;
                    spec.pattern.wrap = 7;
                    spec.steps.steps = busySteps();
                    spec.steps.velocity = velocity;
                    spec.steps.enabled = enabled;
                    spec.clock.gate = gate;
                    spec.clock.swing = 120.0;
                    spec.tempoAt = 41011;
                    spec.tempoTo = 97.5;
                    const bool everyBlock = mode == ArpMode::upDown2 || mode == ArpMode::chord;
                    for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
                    {
                        if (block == 1 && !everyBlock)
                        {
                            continue;
                        }
                        spec.hostBlock = block;
                        const auto proto = render(spec, busyScript());
                        const auto lib = renderLibrary(spec, busyScript());
                        CHECK(sameEvents(lib.events, proto.events));
                        CHECK(sameLevels(lib.levels, proto.levels));
                        CHECK(lib.dropped == 0);
                        CHECK(lib.allocations == 0);
                        ++renders;
                    }
                }
            }
        }
    }
    // Sync off, in ms; and a busy chord at a fast rate.
    for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
    {
        auto spec = specFor(ArpMode::chord, 60000);
        spec.clock.source = seq::ArpTimeSource::milliseconds;
        spec.clock.milliseconds = 7.3;
        spec.clock.gate = 0.8;
        spec.steps.steps = busySteps();
        spec.steps.velocity = VelocityMode::stepKey;
        spec.hostBlock = block;
        CHECK(sameEvents(renderLibrary(spec, busyScript()).events, render(spec, busyScript()).events));
        CHECK(sameLevels(renderLibrary(spec, busyScript()).levels, render(spec, busyScript()).levels));
        ++renders;
    }
    CHECK(renders > 150);
}

TEST_CASE("Arp steps library: the gater's audio through the voices' ramp is the prototype's",
          "[dsp][sequencing][arp-steps-library]")
{
    const auto gaterSpec = [](double ms, bool enabled, std::size_t block, float mix)
    {
        auto spec = specFor(ArpMode::up, 60000);
        spec.audio = true;
        spec.gater = true;
        spec.rampMs = ms;
        spec.mixKnob = mix;
        spec.steps.steps = busySteps();
        spec.steps.enabled = enabled;
        spec.clock.gate = 0.6;
        spec.clock.swing = 50.0;
        spec.hostBlock = block;
        spec.pad = {.wave = dsp::Waveform::saw, .attack = 0.002f, .release = 0.2f};
        return spec;
    };
    for (const bool enabled : {false, true})
    {
        for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
        {
            // Hard edges (the stand-in's delivery): to the bit, Mix at 0.
            const auto hard = gaterSpec(0.0, enabled, block, 0.0f);
            const auto lib = renderLibrary(hard, busyScript());
            CHECK(bitIdentical(lib.out, render(hard, busyScript()).out));
            CHECK(lib.allocations == 0);
            // Ramps, with the Mix knobs a hair above 0 so no part is ever silent:
            // to the bit. (The prototype delivers a ramp as one-sample calls of a
            // constant; the library's voices read the ramp per sample.)
            for (const double ms : {mod::stepVelocityRampMilliseconds, 5.0})
            {
                const auto open = gaterSpec(ms, enabled, block, 1e-3f);
                CHECK(bitIdentical(renderLibrary(open, busyScript()).out, render(open, busyScript()).out));
            }
        }
    }
    // Ramps with Mix at 0: a part is silent between gates, and the voice
    // re-tests a silent part at every call's start. The prototype's
    // one-sample calls end its skip a sample after a rise from 0 begins,
    // the library's at the rise; so the two differ only in the 64 samples
    // (two of the voice's 32-sample grid segments) after each rise from 0.
    for (const double ms : {mod::stepVelocityRampMilliseconds, 5.0})
    {
        const auto spec = gaterSpec(ms, false, 512, 0.0f);
        const auto lib = renderLibrary(spec, busyScript());
        const auto proto = render(spec, busyScript());
        std::vector<std::uint64_t> rises;
        float before = 0.0f;
        for (const auto& l : lib.levels)
        {
            if (before <= 0.0f && l.level > 0.0f)
            {
                rises.push_back(l.at);
            }
            before = l.level;
        }
        std::size_t differing = 0;
        std::size_t outside = 0;
        for (std::size_t c = 0; c < 2; ++c)
        {
            for (std::size_t i = 0; i < spec.length; ++i)
            {
                if (std::bit_cast<std::uint32_t>(lib.out.channel(c)[i]) !=
                    std::bit_cast<std::uint32_t>(proto.out.channel(c)[i]))
                {
                    ++differing;
                    const bool near = std::ranges::any_of(rises, [&](std::uint64_t r) { return i > r && i <= r + 64; });
                    outside += near ? 0 : 1;
                }
            }
        }
        CHECK(differing > 0);
        CHECK(outside == 0);
    }
}

TEST_CASE("Arp steps library: a tie is on, then off, and a tied key played again is the key held",
          "[dsp][sequencing][arp-steps-library]")
{
    auto spec = specFor(ArpMode::step, 12000);
    spec.steps.steps[0].hold = true;
    spec.steps.steps[1].transpose = 12;
    spec.pattern.wrap = 2;
    const auto r = renderLibrary(spec, holdKeys({48}, 0, 11999));
    std::vector<Timed> at;
    for (const auto& e : r.events)
    {
        if (e.at == step16)
        {
            at.push_back(e);
        }
    }
    REQUIRE(at.size() == 2);
    CHECK(at[0].event.kind == dsp::VoiceEventKind::noteOn);
    CHECK(at[0].event.value == 60);
    CHECK(at[1].event.kind == dsp::VoiceEventKind::noteOff);
    CHECK(at[1].event.value == 48);

    // The same key: one note, and the audio of the key held to 9000.
    spec.steps.steps[1].transpose = 0;
    spec.audio = true;
    const auto merged = renderLibrary(spec, holdKeys({48}, 0, 11999));
    const auto notes = notesOf(merged.events);
    REQUIRE(notes.size() == 1);
    CHECK(notes[0].off == 9000);
    auto direct = spec;
    direct.steps.enabled = false;
    CHECK(bitIdentical(merged.out, renderLibrary(direct, {press(0, 48, 100), lift(9000, 48)}).out));
}

TEST_CASE("Arp steps library: a tie ends at a rest, plays at Gate 0, and moves with the tempo",
          "[dsp][sequencing][arp-steps-library]")
{
    auto spec = specFor(ArpMode::step);
    spec.steps.steps[0].hold = true;
    spec.steps.steps[1].velocity = 0;
    spec.steps.steps[2].transpose = 7;
    spec.pattern.wrap = 3;
    const auto rest = notesOf(renderLibrary(spec, holdKeys({48}, 0, 17999)).events);
    REQUIRE(rest.size() == 2);
    CHECK(rest[0].off == 6000);
    CHECK(rest[1].on == 12000);

    auto zero = specFor(ArpMode::step);
    zero.clock.gate = 0.0;
    zero.steps.steps[0].hold = true;
    zero.pattern.wrap = 2;
    const auto z = notesOf(renderLibrary(zero, holdKeys({48}, 0, 11999)).events);
    REQUIRE(z.size() == 1);
    CHECK(z[0].off == 6000);

    zero.clock.gate = 0.5;
    zero.steps.steps[1].transpose = 12;
    zero.tempoAt = 3000;
    zero.tempoTo = 60.0;
    const auto slowed = notesOf(renderLibrary(zero, holdKeys({48}, 0, 20000)).events);
    REQUIRE(slowed.size() >= 2);
    CHECK(slowed[0].off == 9000);
    CHECK(slowed[1].on == 9000);
}

TEST_CASE("Arp steps library: rests consume, holds apply where the sequencer is used, Hold is the last key pressed",
          "[dsp][sequencing][arp-steps-library]")
{
    auto spec = specFor(ArpMode::up);
    spec.steps.velocity = VelocityMode::step;
    spec.steps.steps[1].velocity = 0;
    std::vector<int> keys;
    for (const auto& e : ons(renderLibrary(spec, holdKeys({48, 52, 55}, 0, (6 * step16) - 1))))
    {
        keys.push_back(e.event.value);
    }
    CHECK(keys == std::vector<int>{48, 55, 48, 52, 55});
    // Up with Key: "-" and Hold don't apply.
    spec.steps.velocity = VelocityMode::key;
    spec.steps.steps[0].hold = true;
    const auto key = renderLibrary(spec, holdKeys({48}, 0, (4 * step16) - 1));
    CHECK(ons(key).size() == 4);
    CHECK(notesOf(key.events)[0].off == 3000);
    // Hold: the last key pressed, though released.
    auto hold = specFor(ArpMode::up);
    hold.steps.velocity = VelocityMode::hold;
    const std::vector<ScriptKey> s{press(0, 48, 100), press(1000, 52, 40), lift(2000, 52), lift(20000, 48)};
    CHECK(ons(renderLibrary(hold, s)).at(1).event.velocity == 40);
    // Step+Key: the product.
    auto mixed = specFor(ArpMode::up);
    mixed.steps.velocity = VelocityMode::stepKey;
    mixed.steps.steps[0].velocity = 96;
    CHECK(ons(renderLibrary(mixed, holdKeys({48}, 0, 5999))).at(0).event.velocity == 76);
}

TEST_CASE("Arp steps library: Step Velocity is a gate on the arpeggiator's clock, running on after the keys",
          "[dsp][sequencing][arp-steps-library]")
{
    auto spec = specFor(ArpMode::up, 60000);
    spec.steps.enabled = false;
    spec.pattern.wrap = 4;
    spec.steps.steps[0].velocity = 127;
    spec.steps.steps[1].velocity = 0;
    spec.steps.steps[2].velocity = 63;
    spec.steps.steps[3].hold = true;
    const auto levels = renderLibrary(spec, holdKeys({48}, 1000, 20000)).levels;
    const float half = 63.0f / 127.0f;
    CHECK_THAT(levelAt(levels, 500), WithinULP(0.0f, 0));
    CHECK_THAT(levelAt(levels, 1000), WithinULP(1.0f, 0));
    CHECK_THAT(levelAt(levels, 4000), WithinULP(0.0f, 0)); // the gate's end
    CHECK_THAT(levelAt(levels, 13000), WithinULP(half, 0));
    CHECK_THAT(levelAt(levels, 16000), WithinULP(0.0f, 0));
    CHECK_THAT(levelAt(levels, 24999), WithinULP(1.0f, 0)); // held to the next onset
    CHECK_THAT(levelAt(levels, 25000), WithinULP(1.0f, 0)); // step 5 (step 1 again), after the key went up
    CHECK_THAT(levelAt(levels, 28000), WithinULP(0.0f, 0));
    // One value per sample, and only changes.
    for (std::size_t i = 1; i < levels.size(); ++i)
    {
        CHECK(levels[i].at > levels[i - 1].at);
        CHECK_FALSE(sameLevel(levels[i].level, levels[i - 1].level));
    }
    // A tempo step mid-gate moves its end: 120 -> 60 BPM at 2500 (a quarter
    // step after the onset at 1000), so the other quarter takes 3000 samples.
    auto slowed = spec;
    slowed.tempoAt = 2500;
    slowed.tempoTo = 60.0;
    const auto moved = renderLibrary(slowed, holdKeys({48}, 1000, 20000)).levels;
    CHECK_THAT(levelAt(moved, 5499), WithinULP(1.0f, 0));
    CHECK_THAT(levelAt(moved, 5500), WithinULP(0.0f, 0));
    // A key after silence restarts it at the press.
    const std::vector<ScriptKey> again{press(1000, 48), lift(5000, 48), press(31000, 50), lift(50000, 50)};
    const auto restarted = renderLibrary(spec, again).levels;
    CHECK_THAT(levelAt(restarted, 30999), WithinULP(0.0f, 0)); // after the first run's step 6 gate end
    CHECK_THAT(levelAt(restarted, 31000), WithinULP(1.0f, 0));
    CHECK_THAT(levelAt(restarted, 34000), WithinULP(0.0f, 0));
}

TEST_CASE("Arp steps library: with the arpeggiator on, Step Velocity's edges are the notes'",
          "[dsp][sequencing][arp-steps-library]")
{
    auto spec = specFor(ArpMode::up, 96000);
    spec.clock.gate = 0.6;
    spec.clock.swing = 80.0;
    spec.tempoAt = 30011;
    spec.tempoTo = 133.0;
    for (std::size_t i = 0; i < seq::stepCount; ++i)
    {
        spec.steps.steps[i].velocity = 40 + static_cast<int>(5 * i);
    }
    const auto r = renderLibrary(spec, busyScript());
    std::vector<std::uint64_t> edges;
    for (const auto& n : notesOf(r.events))
    {
        edges.push_back(n.on);
        edges.push_back(n.off);
    }
    std::size_t checked = 0;
    for (const auto& l : r.levels)
    {
        if (l.at < 52000 || (l.at >= 60000 && l.at < 90000))
        {
            CHECK(std::ranges::find(edges, l.at) != edges.end());
            ++checked;
        }
    }
    CHECK(checked > 20);
}

TEST_CASE("Arp steps library: the voice reads the ramp at every sample, inside its bound; unread, it changes nothing",
          "[dsp][sequencing][arp-steps-library]")
{
    // A voice under the gater, observed.
    LibraryStepEngine engine{7, true, {.wave = dsp::Waveform::saw}, mod::stepVelocityRampMilliseconds};
    engine.prepare(48000.0, 512);
    StepObserver observer;
    engine.voices().forEachVoice([&](Voice& v) { v.setSourceObserver(&observer); });
    Buffer out{2, 512};
    dsp::Random random{11};
    const std::array<dsp::VoiceEvent, 1> on{
        dsp::VoiceEvent{.offset = 0, .kind = dsp::VoiceEventKind::noteOn, .value = 45},
    };
    std::uint64_t time = 0;
    for (int b = 0; b < 200; ++b)
    {
        std::array<seq::StepVelocityEvent, 3> values{};
        std::size_t count = 0;
        std::size_t at = 0;
        while (count < values.size())
        {
            at += 1 + (random.nextUint32() % 300);
            if (at >= 512)
            {
                break;
            }
            values[count] = {.offset = at, .value = static_cast<float>(random.nextUint32() % 128) / 127.0f};
            observer.expect(time + at, values[count].value);
            ++count;
        }
        engine.process(out.block(), b == 0 ? std::span<const dsp::VoiceEvent>{on} : std::span<const dsp::VoiceEvent>{},
                       std::span{values}.first(count));
        time += 512;
    }
    CHECK(observer.checked > 90000);
    CHECK(observer.mismatched == 0);
    CHECK(observer.outside == 0);

    // No route reads it: a moving ramp changes nothing.
    const auto renderWith = [](bool moving)
    {
        auto allocator = std::make_unique<Allocator>(3, anoesis::test::d6::minBlepTable64());
        allocator->forEachVoice([](Voice& v) { padPatch(v, {.wave = dsp::Waveform::saw, .release = 0.1f}); });
        allocator->prepare({.sampleRate = 48000.0f, .maxBlockSize = 512, .numChannels = 2});
        mod::ControllerRamp ramp{mod::stepVelocityRampMilliseconds};
        ramp.prepare(48000.0);
        const mod::Patch patch; // the init patch
        mod::SourceContext context;
        context.patch = &patch;
        context.stepVelocity = moving ? &ramp : nullptr;
        Buffer b{2, 48000};
        for (std::size_t start = 0; start < 48000; start += 100)
        {
            if (moving)
            {
                ramp.set(start, (start / 100) % 2 == 0 ? 1.0f : 0.0f);
            }
            std::array<dsp::VoiceEvent, 1> e{
                dsp::VoiceEvent{
                    .offset = 0,
                    .kind = dsp::VoiceEventKind::noteOn,
                    .value = 40 + static_cast<int>(start / 6000),
                },
            };
            dsp::VoiceKnobs k;
            k.time = start;
            k.sources = &context;
            allocator->process(
                b.block().subBlock(start, 100),
                start % 6000 == 0 ? std::span<const dsp::VoiceEvent>{e} : std::span<const dsp::VoiceEvent>{}, k);
        }
        return b;
    };
    CHECK(bitIdentical(renderWith(true), renderWith(false)));
}

TEST_CASE("Arp steps library: no allocation; a full value buffer drops and counts",
          "[dsp][sequencing][arp-steps-library]")
{
    seq::Arpeggiator arp{1};
    seq::ArpSteps steps;
    steps.steps[1].velocity = 64;
    arp.setSteps(steps);
    seq::ArpClockSettings clock;
    clock.source = seq::ArpTimeSource::milliseconds;
    clock.milliseconds = 1.0; // 48 samples a step
    arp.setClock(clock);
    arp.prepare(48000.0);
    std::vector<dsp::VoiceEvent> out(4096);
    std::vector<seq::StepVelocityEvent> values(3);
    const std::array<seq::ArpKey, 1> on{seq::ArpKey{.offset = 0, .on = true, .key = 48, .velocity = 100}};
    const seq::ArpInput none{};
    std::size_t allocations = 0;
    seq::ArpWritten w;
    {
        const AllocationCounter counter;
        w = arp.process(512, on, none, out, values);
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(w.values == 3);
    CHECK(w.valuesDropped > 10);
    CHECK(w.count > 10);
    CHECK(w.dropped == 0);
    // The four-argument process() is the same notes, with no values.
    seq::Arpeggiator plain{1};
    plain.setSteps(steps);
    plain.setClock(clock);
    plain.prepare(48000.0);
    std::vector<dsp::VoiceEvent> out2(4096);
    const auto w2 = plain.process(512, on, none, out2);
    REQUIRE(w2.count == w.count);
    for (std::size_t i = 0; i < w.count; ++i)
    {
        CHECK(out[i].offset == out2[i].offset);
        CHECK(out[i].value == out2[i].value);
        CHECK(out[i].kind == out2[i].kind);
        CHECK(out[i].velocity == out2[i].velocity);
    }
    CHECK(w2.values == 0);
    // Off: no notes, and Step Velocity still runs from the keys.
    seq::Arpeggiator off{1};
    steps.enabled = false;
    off.setSteps(steps);
    off.setClock(clock);
    off.prepare(48000.0);
    std::vector<seq::StepVelocityEvent> many(256);
    const auto w3 = off.process(512, on, none, out, many);
    CHECK(w3.count == 0);
    CHECK(w3.values > 10);
}
