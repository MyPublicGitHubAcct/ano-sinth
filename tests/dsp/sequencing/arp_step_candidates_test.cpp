// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The step sequencer's stage-1 candidates (M1.6 task 4; docs/dsp/
// arpeggiator-steps.md), each pinned against what it is meant to do: the
// prototype with neutral steps is the library's arpeggiator to the bit; the
// step index, the velocity modes and mixes, rests and where they apply,
// ties (the legato order, a tied key played again, into a rest, at Gate 0,
// under a tempo step); Step Velocity's shapes and clocks, its edges on the
// notes' with the arpeggiator on, through dsp::Voice as the manual's gater;
// and no dependence on the host's block size, with no allocation.

#include "arp_step_candidates.hpp"

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <vector>

namespace
{

using namespace anoesis::test::arp_step;
using anoesis::test::Buffer;
using Catch::Matchers::WithinAbs;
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

/// Up/Down over a changing chord, with gaps: every rule of task 2 and 3.
std::vector<ScriptKey> busyScript()
{
    std::vector<ScriptKey> s{
        press(0, 48, 90),     press(0, 52, 70), press(1500, 55, 110), lift(20000, 52),
        press(26000, 59, 40), lift(30000, 48),  lift(30000, 55),      press(30000, 50, 127),
        lift(52000, 50),      lift(52000, 59),  press(60000, 60, 64), press(60010, 64, 30),
        press(60020, 67, 99), lift(80000, 60),  lift(81000, 64),      lift(90000, 67),
    };
    std::ranges::stable_sort(s, {}, &ScriptKey::at);
    return s;
}

Spec specFor(ArpMode mode, std::size_t length = 48000)
{
    Spec s;
    s.pattern.mode = mode;
    s.length = length;
    s.audio = false;
    return s;
}

/// The note-ons of a render, in order.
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

double rms(const Buffer& b, std::size_t from, std::size_t to)
{
    double e = 0.0;
    for (std::size_t i = from; i < to; ++i)
    {
        const double x = b.channel(0)[i];
        e += x * x;
    }
    return std::sqrt(e / static_cast<double>(to - from));
}

} // namespace

TEST_CASE("Arp steps: with neutral steps the prototype is the library's arpeggiator to the bit",
          "[dsp][sequencing][arp-steps]")
{
    for (const auto mode : {ArpMode::upDown, ArpMode::random, ArpMode::step, ArpMode::chord})
    {
        for (const auto use : {StepUse::whenUsed, StepUse::always})
        {
            for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
            {
                auto spec = specFor(mode, 96000);
                spec.pattern.octaves = 2;
                spec.pattern.wrap = 5;
                spec.hostBlock = block;
                spec.clock.gate = 0.8;
                spec.clock.swing = 60.0;
                spec.tempoAt = 41000;
                spec.tempoTo = 97.0;
                spec.steps.use = use;
                spec.steps.steps[3].transpose = 7;
                spec.steps.steps[4].transpose = -12;
                const auto r = render(spec, busyScript());
                CHECK(sameEvents(r.events, libraryEvents(spec, busyScript())));
                CHECK(r.dropped == 0);
            }
        }
    }
}

TEST_CASE("Arp steps: the step a clock step reads is the step modes' position under wrapCount, not under sixteen",
          "[dsp][sequencing][arp-steps]")
{
    auto spec = specFor(ArpMode::step);
    spec.pattern.wrap = 5;
    for (std::size_t i = 0; i < seq::stepCount; ++i)
    {
        spec.steps.steps[i].transpose = static_cast<int>(i);
        spec.steps.steps[i].velocity = static_cast<int>(10 + i);
    }
    spec.steps.velocity = VelocityMode::step;
    const auto script = holdKeys({48}, 0, 40000);
    // wrapCount: step k plays transpose k mod 5 with that step's velocity.
    {
        const auto r = ons(render(spec, script));
        REQUIRE(r.size() >= 6);
        for (std::size_t k = 0; k < r.size(); ++k)
        {
            const auto i = static_cast<int>(k % 5);
            CHECK(r[k].event.value == 48 + i);
            CHECK(r[k].event.velocity == 10 + i);
        }
    }
    // sixteen: the velocity runs on to step 5 while the transpose restarts.
    spec.steps.index = StepIndex::sixteen;
    const auto r = ons(render(spec, script));
    REQUIRE(r.size() >= 6);
    CHECK(r[5].event.value == 48 + 0);
    CHECK(r[5].event.velocity == 10 + 5);
}

TEST_CASE("Arp steps: the five velocity modes and the three mixes", "[dsp][sequencing][arp-steps]")
{
    STATIC_REQUIRE(mixVelocities(VelocityMix::product, 64, 127) == 64);
    STATIC_REQUIRE(mixVelocities(VelocityMix::product, 64, 64) == 32);
    STATIC_REQUIRE(mixVelocities(VelocityMix::product, 64, 32) == 16);
    STATIC_REQUIRE(mixVelocities(VelocityMix::product, 1, 1) == 1);
    STATIC_REQUIRE(mixVelocities(VelocityMix::product, 100, 96) == 76); // 75.59, rounded
    STATIC_REQUIRE(mixVelocities(VelocityMix::product, 127, 1) == 1);
    STATIC_REQUIRE(mixVelocities(VelocityMix::mean, 64, 127) == 96);
    STATIC_REQUIRE(mixVelocities(VelocityMix::mean, 64, 32) == 48);
    STATIC_REQUIRE(mixVelocities(VelocityMix::minimum, 64, 127) == 64);
    STATIC_REQUIRE(mixVelocities(VelocityMix::minimum, 64, 32) == 32);
    for (int a = 1; a <= 127; ++a)
    {
        CHECK(mixVelocities(VelocityMix::product, a, 127) == a);
        CHECK(mixVelocities(VelocityMix::minimum, a, 127) == a);
    }

    // Up over C3 at 30, E3 at 90, G3 at 127 (pressed in that order); steps 127, 64, 32.
    auto spec = specFor(ArpMode::up);
    spec.steps.steps[0].velocity = 127;
    spec.steps.steps[1].velocity = 64;
    spec.steps.steps[2].velocity = 32;
    spec.pattern.wrap = 3;
    std::vector<ScriptKey> script{press(0, 48, 30), press(0, 52, 90), press(0, 55, 127)};
    script.push_back(lift(17000, 48));
    script.push_back(lift(17000, 52));
    script.push_back(lift(17000, 55));
    const auto velocities = [&](VelocityMode v, VelocityMix m = VelocityMix::product)
    {
        spec.steps.velocity = v;
        spec.steps.mix = m;
        std::vector<int> out;
        for (const auto& e : ons(render(spec, script)))
        {
            out.push_back(e.event.velocity);
        }
        return out;
    };
    CHECK(velocities(VelocityMode::key) == std::vector<int>{30, 90, 127});
    CHECK(velocities(VelocityMode::hold) == std::vector<int>{127, 127, 127});
    CHECK(velocities(VelocityMode::step) == std::vector<int>{127, 64, 32});
    CHECK(velocities(VelocityMode::stepKey) == std::vector<int>{30, 45, 32});
    CHECK(velocities(VelocityMode::stepKey, VelocityMix::mean) == std::vector<int>{79, 77, 80});
    CHECK(velocities(VelocityMode::stepKey, VelocityMix::minimum) == std::vector<int>{30, 64, 32});
    CHECK(velocities(VelocityMode::stepHold) == std::vector<int>{127, 64, 32});

    // Hold: the newest key held, or the last pressed. C3 at 100 held, E3 at 40
    // pressed and released at once: the last pressed is E3, the newest held C3.
    auto hold = specFor(ArpMode::up);
    hold.steps.velocity = VelocityMode::hold;
    const std::vector<ScriptKey> s{press(0, 48, 100), press(1000, 52, 40), lift(2000, 52), lift(20000, 48)};
    hold.steps.holdVelocity = HoldVelocity::newestHeld;
    CHECK(ons(render(hold, s)).at(1).event.velocity == 100);
    hold.steps.holdVelocity = HoldVelocity::lastPressed;
    CHECK(ons(render(hold, s)).at(1).event.velocity == 40);
}

TEST_CASE("Arp steps: a rest consumes the pattern's note or keeps it; in the step modes it takes its step",
          "[dsp][sequencing][arp-steps]")
{
    auto spec = specFor(ArpMode::up);
    spec.steps.velocity = VelocityMode::step;
    spec.steps.steps[1].velocity = 0;
    const auto script = holdKeys({48, 52, 55}, 0, (6 * step16) - 1);
    const auto keys = [&](Rest rule)
    {
        spec.steps.rest = rule;
        std::vector<std::pair<std::uint64_t, int>> out;
        for (const auto& e : ons(render(spec, script)))
        {
            out.emplace_back(e.at, e.event.value);
        }
        return out;
    };
    using P = std::vector<std::pair<std::uint64_t, int>>;
    CHECK(keys(Rest::consume) == P{{0, 48}, {12000, 55}, {18000, 48}, {24000, 52}, {30000, 55}});
    CHECK(keys(Rest::keep) == P{{0, 48}, {12000, 52}, {18000, 55}, {24000, 48}, {30000, 52}});

    auto stepMode = specFor(ArpMode::step);
    stepMode.steps.steps[1].velocity = 0;
    stepMode.steps.steps[2].transpose = 2;
    for (const auto rule : {Rest::consume, Rest::keep})
    {
        stepMode.steps.rest = rule;
        const auto r = ons(render(stepMode, holdKeys({48}, 0, (3 * step16) - 1)));
        REQUIRE(r.size() == 2);
        CHECK(r[1].at == 12000);
        CHECK(r[1].event.value == 50);
    }
}

TEST_CASE("Arp steps: where a rest and a hold apply", "[dsp][sequencing][arp-steps]")
{
    const auto count = [](ArpMode mode, VelocityMode v, StepUse use)
    {
        auto spec = specFor(mode);
        spec.steps.velocity = v;
        spec.steps.use = use;
        spec.steps.steps[1].velocity = 0;
        return ons(render(spec, holdKeys({48}, 0, (4 * step16) - 1))).size();
    };
    // Up with Key: the step sequencer isn't used, so "-" plays, unless always.
    CHECK(count(ArpMode::up, VelocityMode::key, StepUse::whenUsed) == 4);
    CHECK(count(ArpMode::up, VelocityMode::key, StepUse::always) == 3);
    CHECK(count(ArpMode::up, VelocityMode::step, StepUse::whenUsed) == 3);
    CHECK(count(ArpMode::up, VelocityMode::step, StepUse::stepModesOnly) == 4);
    CHECK(count(ArpMode::step, VelocityMode::key, StepUse::whenUsed) == 3);
    CHECK(count(ArpMode::step, VelocityMode::key, StepUse::velocityModesOnly) == 4);
}

TEST_CASE("Arp steps: a tie sends the next note's on, then the tied note's off, at the next onset",
          "[dsp][sequencing][arp-steps]")
{
    auto spec = specFor(ArpMode::step);
    spec.steps.steps[1].transpose = 12;
    spec.steps.steps[0].hold = true;
    spec.pattern.wrap = 2;
    const auto r = render(spec, holdKeys({48}, 0, (2 * step16) - 1));
    std::vector<Timed> at6000;
    for (const auto& e : r.events)
    {
        if (e.at == step16)
        {
            at6000.push_back(e);
        }
    }
    REQUIRE(at6000.size() == 2);
    CHECK(at6000[0].event.kind == dsp::VoiceEventKind::noteOn);
    CHECK(at6000[0].event.value == 60);
    CHECK(at6000[1].event.kind == dsp::VoiceEventKind::noteOff);
    CHECK(at6000[1].event.value == 48);
    // The tied note's own gate end (3000) sent nothing.
    for (const auto& e : r.events)
    {
        CHECK(e.at != 3000);
    }
    // overlapStep: the tied note sounds on to the next step's gate end.
    spec.steps.tie = Tie::overlapStep;
    const auto notes = notesOf(render(spec, holdKeys({48}, 0, (2 * step16) - 1)).events);
    REQUIRE(notes.size() >= 2);
    CHECK(notes[0].off == 9000);
    CHECK(notes[1].on == 6000);
    CHECK(notes[1].off == 9000);
}

TEST_CASE("Arp steps: a tied key played again continues as one note; without the merge the allocator ends it",
          "[dsp][sequencing][arp-steps]")
{
    auto spec = specFor(ArpMode::step);
    spec.audio = true;
    spec.length = 12000;
    spec.steps.steps[0].hold = true;
    spec.pattern.wrap = 2;
    const auto script = holdKeys({48}, 0, (2 * step16) - 1);
    const auto merged = render(spec, script);
    // One note from 0 to step 1's gate end, nothing at 6000.
    const auto notes = notesOf(merged.events);
    REQUIRE(notes.size() == 1);
    CHECK(notes[0].on == 0);
    CHECK(notes[0].off == 9000);
    // The same as the key itself held from 0 to 9000, the arpeggiator off.
    auto direct = spec;
    direct.steps.enabled = false;
    const auto played = render(direct, {press(0, 48, 100), lift(9000, 48)});
    CHECK(anoesis::test::bitIdentical(merged.out, played.out));

    // Without the merge: an on and an off for C3 at 6000; the off releases
    // both voices, so step 2 is silent after the 5 ms release.
    spec.steps.tie = Tie::legatoNoMerge;
    const auto broken = render(spec, script);
    CHECK(rms(broken.out, 6500, 9000) < 1e-6);
    CHECK(rms(merged.out, 6500, 9000) > 0.5);
}

TEST_CASE("Arp steps: a tie into a rest ends at the rest, at its gate, or across it", "[dsp][sequencing][arp-steps]")
{
    auto spec = specFor(ArpMode::step);
    spec.steps.steps[0].hold = true;
    spec.steps.steps[1].velocity = 0;
    spec.steps.steps[2].transpose = 7;
    spec.pattern.wrap = 3;
    const auto script = holdKeys({48}, 0, (3 * step16) - 1);
    const auto ends = [&](TieIntoRest rule)
    {
        spec.steps.intoRest = rule;
        return notesOf(render(spec, script).events);
    };
    const auto atRest = ends(TieIntoRest::endAtRest);
    REQUIRE(atRest.size() == 2);
    CHECK(atRest[0].off == 6000);
    const auto restGate = ends(TieIntoRest::restGate);
    REQUIRE(restGate.size() == 2);
    CHECK(restGate[0].off == 9000);
    const auto across = ends(TieIntoRest::throughRest);
    REQUIRE(across.size() == 2);
    CHECK(across[0].off == 12000);
    CHECK(across[1].on == 12000);
}

TEST_CASE("Arp steps: a held step plays at Gate 0, and its end moves with a tempo step", "[dsp][sequencing][arp-steps]")
{
    auto spec = specFor(ArpMode::step);
    spec.clock.gate = 0.0;
    spec.steps.steps[0].hold = true;
    spec.pattern.wrap = 2;
    const auto notes = notesOf(render(spec, holdKeys({48}, 0, (2 * step16) - 1)).events);
    REQUIRE(notes.size() == 1);
    CHECK(notes[0].on == 0);
    CHECK(notes[0].off == 6000); // tied into step 2, which plays nothing at Gate 0
    // 120 -> 60 BPM at 3000: the rest of the step takes twice as long.
    spec.clock.gate = 0.5;
    spec.steps.steps[1].transpose = 12;
    spec.tempoAt = 3000;
    spec.tempoTo = 60.0;
    const auto slowed = notesOf(render(spec, holdKeys({48}, 0, 20000)).events);
    REQUIRE(slowed.size() >= 2);
    CHECK(slowed[0].off == 9000);
    CHECK(slowed[1].on == 9000);
}

TEST_CASE("Arp steps: Step Velocity's three shapes", "[dsp][sequencing][arp-steps]")
{
    auto spec = specFor(ArpMode::up);
    spec.steps.enabled = false;
    spec.pattern.wrap = 4;
    spec.steps.steps[0].velocity = 127;
    spec.steps.steps[1].velocity = 0;
    spec.steps.steps[2].velocity = 254 / 4;
    spec.steps.steps[3].hold = true;
    const auto script = holdKeys({48}, 0, 40000);
    const auto at = [&](Shape s, std::uint64_t t)
    {
        spec.steps.shape = s;
        return levelAt(render(spec, script).levels, t);
    };
    const float half = 63.0f / 127.0f;
    // gate: the step's velocity until its gate (3000), a held step to the next onset.
    CHECK_THAT(at(Shape::gate, 0), WithinULP(1.0f, 0));
    CHECK_THAT(at(Shape::gate, 3000), WithinULP(0.0f, 0));
    CHECK_THAT(at(Shape::gate, 7000), WithinULP(0.0f, 0));
    CHECK_THAT(at(Shape::gate, 12000), WithinULP(half, 0));
    CHECK_THAT(at(Shape::gate, 15000), WithinULP(0.0f, 0));
    CHECK_THAT(at(Shape::gate, 21000), WithinULP(1.0f, 0));
    CHECK_THAT(at(Shape::gate, 23999), WithinULP(1.0f, 0));
    // steps: the whole step, a rest 0, the hold changing nothing.
    CHECK_THAT(at(Shape::steps, 3000), WithinULP(1.0f, 0));
    CHECK_THAT(at(Shape::steps, 7000), WithinULP(0.0f, 0));
    CHECK_THAT(at(Shape::steps, 15000), WithinULP(half, 0));
    // stepsRestHolds: the rest keeps the last value.
    CHECK_THAT(at(Shape::stepsRestHolds, 7000), WithinULP(1.0f, 0));
}

TEST_CASE("Arp steps: Step Velocity sends one value per sample, and only a change", "[dsp][sequencing][arp-steps]")
{
    auto spec = specFor(ArpMode::up, 48000);
    spec.steps.enabled = false;
    spec.clock.gate = 1.0; // each gate end on the next onset
    spec.pattern.wrap = 2;
    spec.steps.steps[1].velocity = 64;
    const auto alternating = render(spec, holdKeys({48}, 0, 60000)).levels; // up after the render
    REQUIRE(alternating.size() == 8);
    for (std::size_t i = 0; i < alternating.size(); ++i)
    {
        CHECK(alternating[i].at == i * step16);
        CHECK_THAT(alternating[i].level, WithinULP(i % 2 == 0 ? 1.0f : 64.0f / 127.0f, 0));
    }
    // Every step the same at Gate 100%: one value, at the press.
    spec.steps.steps[1].velocity = 127;
    const auto flat = render(spec, holdKeys({48}, 0, 60000)).levels;
    REQUIRE(flat.size() == 1);
    CHECK(flat[0].at == 0);
}

TEST_CASE("Arp steps: what clocks Step Velocity with the arpeggiator off", "[dsp][sequencing][arp-steps]")
{
    auto spec = specFor(ArpMode::up, 60000);
    spec.steps.enabled = false;
    spec.steps.shape = Shape::steps;
    spec.pattern.wrap = 2;
    spec.steps.steps[1].velocity = 0;
    // A key 1000 to 15000, then one at 31000 (after silence), one at 33000 (legato).
    const std::vector<ScriptKey> script{
        press(1000, 48), lift(15000, 48), press(31000, 50), press(33000, 52), lift(50000, 50), lift(50000, 52),
    };
    const auto levels = [&](SourceClock c, Stopped stopped = Stopped::zero)
    {
        spec.steps.sourceClock = c;
        spec.steps.stopped = stopped;
        return render(spec, script).levels;
    };
    // sequence: from the press, 0 after the keys go up.
    const auto sequence = levels(SourceClock::sequence);
    CHECK_THAT(levelAt(sequence, 500), WithinULP(0.0f, 0));
    CHECK_THAT(levelAt(sequence, 1000), WithinULP(1.0f, 0));
    CHECK_THAT(levelAt(sequence, 7000), WithinULP(0.0f, 0));
    CHECK_THAT(levelAt(sequence, 13000), WithinULP(1.0f, 0));
    CHECK_THAT(levelAt(sequence, 15000), WithinULP(0.0f, 0));
    CHECK_THAT(levelAt(sequence, 25000), WithinULP(0.0f, 0));
    CHECK_THAT(levelAt(sequence, 37000), WithinULP(0.0f, 0)); // 31000 + 6000: step 1, not restarted at 33000
    // ... or holding the last value.
    CHECK_THAT(levelAt(levels(SourceClock::sequence, Stopped::hold), 25000), WithinULP(1.0f, 0));
    // runOn: on after the keys go up (step 2 of the run at 19000 + 6000), restarted at 31000.
    const auto runOn = levels(SourceClock::runOn);
    CHECK_THAT(levelAt(runOn, 25000), WithinULP(1.0f, 0));
    CHECK_THAT(levelAt(runOn, 31000), WithinULP(1.0f, 0));
    CHECK_THAT(levelAt(runOn, 37000), WithinULP(0.0f, 0));
    // everyNote: restarted at 33000, so step 0 again until 39000.
    const auto every = levels(SourceClock::everyNote);
    CHECK_THAT(levelAt(every, 37000), WithinULP(1.0f, 0));
    CHECK_THAT(levelAt(every, 39000), WithinULP(0.0f, 0));
    // free: from sample 0, whatever the keys.
    const auto free = levels(SourceClock::free);
    CHECK_THAT(levelAt(free, 500), WithinULP(1.0f, 0));
    CHECK_THAT(levelAt(free, 6000), WithinULP(0.0f, 0));
    CHECK_THAT(levelAt(free, 31000), WithinULP(0.0f, 0)); // step 5 of the free run
}

TEST_CASE("Arp steps: with the arpeggiator on, Step Velocity's edges are the notes' onsets and gate ends",
          "[dsp][sequencing][arp-steps]")
{
    for (const auto c : {SourceClock::sequence, SourceClock::runOn})
    {
        auto spec = specFor(ArpMode::up, 96000);
        spec.steps.sourceClock = c;
        spec.clock.gate = 0.6;
        spec.clock.swing = 80.0;
        spec.tempoAt = 30011;
        spec.tempoTo = 133.0;
        for (std::size_t i = 0; i < seq::stepCount; ++i)
        {
            spec.steps.steps[i].velocity = 40 + static_cast<int>(5 * i);
        }
        const auto r = render(spec, busyScript());
        std::vector<std::uint64_t> noteEdges;
        for (const auto& n : notesOf(r.events))
        {
            noteEdges.push_back(n.on);
            noteEdges.push_back(n.off);
        }
        std::size_t checked = 0;
        for (const auto& l : r.levels)
        {
            // While keys are held, every change is at a note's onset or end.
            if (l.at < 52000 || (l.at >= 60000 && l.at < 90000))
            {
                CHECK(std::ranges::find(noteEdges, l.at) != noteEdges.end());
                ++checked;
            }
        }
        CHECK(checked > 20);
    }
}

TEST_CASE("Arp steps: through dsp::Voice, the gater's level is Step Velocity; a ramp lands on it",
          "[dsp][sequencing][arp-steps]")
{
    auto spec = specFor(ArpMode::up, 30000);
    spec.audio = true;
    spec.gater = true;
    spec.steps.enabled = false;
    spec.pattern.wrap = 2;
    spec.steps.steps[0].velocity = 127;
    spec.steps.steps[1].velocity = 254 / 4;
    spec.steps.shape = Shape::steps;
    spec.pad = {.wave = dsp::Waveform::sine, .attack = 0.0f, .release = 0.005f};
    const auto script = holdKeys({69}, 0, 29999); // A4: 440 Hz
    const auto hard = render(spec, script);
    // Windows 6000 samples (55 cycles) apart: the same phase.
    const double full = rms(hard.out, 1240, 5240);
    const double half = rms(hard.out, 7240, 11240);
    CHECK_THAT(half / full, WithinAbs(63.0 / 127.0, 1e-3));
    // A 5 ms ramp reaches the new level after 240 samples and not before.
    spec.rampMs = 5.0;
    const auto ramped = render(spec, script);
    CHECK_THAT(rms(ramped.out, 7240, 11240) / rms(ramped.out, 1240, 5240), WithinAbs(63.0 / 127.0, 1e-3));
    CHECK(rms(ramped.out, 6000, 6120) > rms(hard.out, 6000, 6120) * 1.2);
}

TEST_CASE("Arp steps: every candidate renders the same at host blocks 1/37/4096, and nothing allocates",
          "[dsp][sequencing][arp-steps]")
{
    struct Case
    {
        ArpMode mode;
        StepSettings steps;
    };
    std::vector<Case> cases;
    StepSettings base;
    base.velocity = VelocityMode::stepKey;
    for (std::size_t i = 0; i < seq::stepCount; ++i)
    {
        base.steps[i] = {
            .transpose = static_cast<int>((i * 5) % 13) - 6,
            .velocity = (i % 5 == 3) ? 0 : 30 + static_cast<int>(6 * i),
            .hold = (i % 4) == 1,
        };
    }
    for (const auto tie : {Tie::legato, Tie::overlapStep})
    {
        for (const auto intoRest : {TieIntoRest::endAtRest, TieIntoRest::restGate, TieIntoRest::throughRest})
        {
            for (const auto rest : {Rest::consume, Rest::keep})
            {
                auto s = base;
                s.tie = tie;
                s.intoRest = intoRest;
                s.rest = rest;
                cases.push_back({.mode = ArpMode::upDown, .steps = s});
                cases.push_back({.mode = ArpMode::chord, .steps = s});
            }
        }
    }
    for (const auto c : {SourceClock::sequence, SourceClock::runOn, SourceClock::everyNote, SourceClock::free})
    {
        for (const auto shape : {Shape::gate, Shape::steps, Shape::stepsRestHolds})
        {
            auto s = base;
            s.enabled = false;
            s.sourceClock = c;
            s.shape = shape;
            cases.push_back({.mode = ArpMode::up, .steps = s});
        }
    }
    for (const auto& c : cases)
    {
        auto spec = specFor(c.mode, 40000);
        spec.audio = true;
        spec.gater = !c.steps.enabled;
        spec.steps = c.steps;
        spec.pattern.wrap = 7;
        spec.clock.gate = 0.7;
        spec.clock.swing = 120.0;
        spec.tempoAt = 17777;
        spec.tempoTo = 141.0;
        spec.rampMs = c.steps.enabled ? 0.0 : 2.0;
        spec.hostBlock = 4096;
        const auto reference = render(spec, busyScript());
        CHECK(reference.allocations == 0);
        for (const std::size_t block : {std::size_t{1}, std::size_t{37}})
        {
            spec.hostBlock = block;
            const auto r = render(spec, busyScript());
            CHECK(sameEvents(r.events, reference.events));
            CHECK(sameLevels(r.levels, reference.levels));
            CHECK(anoesis::test::bitIdentical(r.out, reference.out));
            CHECK(r.allocations == 0);
        }
    }
}
