// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The master effects in the engine, stage 1 (M1.8 task 4): the measurements
// behind docs/dsp/engine-effects.md, printed as its Markdown tables. Hidden;
// run in relwithdebinfo:
//
//   build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[engine-effects-report]"
//
// CPU is in benchmarks/engine_effects_benchmark.cpp.

#include "effects_support.hpp"

#include "../filters/filter_control_support.hpp"

#include <anoesis/dsp/modulation/source_context.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <memory>
#include <span>
#include <sstream>
#include <string>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::fx;

namespace
{

constexpr float rate = 48000.0f;

std::string fixed(double x, int places)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(places) << x;
    return s.str();
}

struct Named
{
    const char* name;
    Settings settings;
};

std::vector<Named> candidates()
{
    std::vector<Named> c{{.name = "recommended", .settings = {}}};
    const auto add = [&](const char* name, auto&& change)
    {
        Settings s;
        change(s);
        c.push_back({.name = name, .settings = s});
    };
    add("events split the whole chain", [](Settings& s) { s.split = Split::chain; });
    add("the effect's 10 ms ramp, aimed again", [](Settings& s) { s.reach = Reach::retarget; });
    add("the played keys gate", [](Settings& s) { s.sources.gate = Gate::keys; });
    add("the latest wheel", [](Settings& s) { s.sources.wheel = Wheel::latest; });
    add("the highest wheel", [](Settings& s) { s.sources.wheel = Wheel::highest; });
    add("the chain sleeps on the grid", [](Settings& s) { s.skip = Skip::grid; });
    add("the chain skips silent host blocks", [](Settings& s) { s.skip = Skip::block; });
    return c;
}

/// Effects switched on alone: their parameters in everyEffect(), and the
/// switch.
std::vector<FxIn> only(std::size_t effect)
{
    auto e = everyEffect();
    std::erase_if(e, [&](const FxIn& x) { return effectOf(x.param) != effect; });
    return e;
}

std::vector<FxIn> effectsOn(const std::vector<std::size_t>& which)
{
    std::vector<FxIn> e;
    for (const auto w : which)
    {
        const auto o = only(w);
        e.insert(e.end(), o.begin(), o.end());
    }
    return e;
}

Setup setupFor(std::size_t length, std::size_t hostBlock = 512)
{
    Setup s;
    s.length = length;
    s.hostBlock = hostBlock;
    return s;
}

// --- 1. Blocks ---

void printBlocks()
{
    std::cout << "\n## 1. Host blocks\n\nBusy scripts, four seeds, 4 s with a 2 s silence: those whose output in "
                 "blocks of 1 and 37 matches that in 4,096 to the bit; the RMS difference from the recommended "
                 "settings, dB re the output.\n\n| Candidate | blocks of 1 | of 37 | difference |\n|---|---|---|---|\n";
    for (const auto& c : candidates())
    {
        std::array<int, 2> same{};
        double worst = -999.0;
        for (std::uint64_t seed = 21; seed < 25; ++seed)
        {
            auto s = setupFor(192000, 4096);
            s.patch = engine::pad;
            const auto script = busyFx(seed, s.length, 96000);
            const auto reference = renderFx(c.settings, s, script);
            worst = std::max(worst, engine::differenceDb(reference.out, renderFx(recommended, s, script).out));
            constexpr std::array<std::size_t, 2> blocks{1, 37};
            for (std::size_t b = 0; b < 2; ++b)
            {
                s.hostBlock = blocks[b];
                same[b] += engine::sameBits(renderFx(c.settings, s, script).out, reference.out) ? 1 : 0;
            }
        }
        std::cout << "| " << c.name << " | " << same[0] << "/4 | " << same[1] << "/4 | "
                  << (worst < -900.0 ? std::string{"none"} : fixed(worst, 1)) << " |\n";
    }
}

// --- 2. How far a modulated knob follows an LFO ---

void printReach()
{
    std::cout << "\n## 2. An LFO on the phaser's CenterFreq\n\nLFO 1, a free sine, amount 4: how much of its +-2 "
                 "units the centre makes.\n\n| LFO | 32-sample ramp | the effect's 10 ms ramp |\n|---|---|---|\n";
    for (const auto hz : {1.0f, 5.0f, 10.0f, 20.0f, 50.0f, 100.0f})
    {
        std::cout << "| " << fixed(static_cast<double>(hz), 0) << " Hz";
        for (const auto reach : {Reach::ramp, Reach::retarget})
        {
            Settings settings;
            settings.reach = reach;
            const float units = 10.0f * std::log2(hz / 0.1f) / 9.965784285f;
            auto script = only(1);
            script.push_back(set(0, FxParam::phaserCenter, 5.0f));
            script.push_back(in(state::knob(0, StateKnob::free, 1.0f)));
            script.push_back(in(state::knob(0, StateKnob::rate, units)));
            script.push_back(route(0, 0, Source::lfo1, Dest::phaserFrequency, 4.0f));
            float low = 100.0f;
            float high = -100.0f;
            renderFx(
                settings, setupFor(144000, 16), midi::arpOff(), script, [](EffectsEngine&) {},
                [&](EffectsEngine& e, std::size_t at)
                {
                    if (at > 48000)
                    {
                        low = std::min(low, e.centerNow());
                        high = std::max(high, e.centerNow());
                    }
                });
            std::cout << " | " << fixed(100.0 * static_cast<double>(high - low) / 4.0, 0) << "%";
        }
        std::cout << " |\n";
    }
}

// --- 3. A note's step ---

void printSteps()
{
    namespace fc = anoesis::test::filter_control;
    std::cout << "\n## 3. A new note's velocity\n\nMono Legato, a sine: a second key at velocity 127 over one at 1, "
                 "Velocity on the phaser's CenterFreq at 6. Energy above 1 kHz around it, dB re an instant unit "
                 "step's.\n\n| | click |\n|---|---|\n";
    const auto click = [](const Settings& settings, bool routed)
    {
        std::vector<FxIn> script = only(1);
        script.push_back(set(0, FxParam::phaserCenter, 2.0f));
        script.push_back(set(0, FxParam::phaserLfoGain, 0.0f));
        script.push_back(
            in(state::input({.kind = midi::InKind::control, .ctl = midi::Ctl::monoLegato, .value = 1.0f})));
        if (routed)
        {
            script.push_back(route(0, 8, Source::velocity, Dest::phaserFrequency, 6.0f));
        }
        script.push_back(press(10, 36, 1));
        script.push_back(press(24010, 37, 127));
        Setup s = setupFor(48000);
        const auto r = renderFx(
            settings, s, midi::arpOff(), script,
            [](EffectsEngine& e)
            {
                state::proto::Voicing v;
                v.waves[0] = anoesis::dsp::Waveform::sine;
                v.bypass = true;
                e.voices().voices().forEachVoice([&](state::StateVoice& voice) { state::proto::configure(voice, v); });
            },
            [](EffectsEngine&, std::size_t) {});
        std::vector<float> step(8192, 0.0f);
        std::fill(step.begin() + 4096, step.end(), 1.0f);
        const double unit = fc::energyAbove1k(step, 4096 + 32, rate);
        return 10.0 * std::log10(fc::energyAbove1k(r.out.channel(0), 24010 + 100, rate) / unit);
    };
    Settings segment;
    segment.sources.step = NoteStep::segment;
    std::cout << "| no route | " << fixed(click(recommended, false), 1) << " |\n| over 5 ms | "
              << fixed(click(recommended, true), 1) << " |\n| over one segment | " << fixed(click(segment, true), 1)
              << " |\n";
}

// --- 4. Which channel's wheel ---

void printWheels()
{
    std::cout << "\n## 4. One value out of 16 channels\n\nMod wheel on Distortion Amount at 10, the knob at 0: the "
                 "Amount after each event, in its order.\n\n| Event | last note's channel | latest moved | highest "
                 "|\n|---|---|---|---|\n";
    struct Step
    {
        const char* name = "";
        FxIn event;
    };
    const std::array steps{
        Step{.name = "channel 1's wheel to 127", .event = in(state::wheel(1000, 127, 0))},
        Step{.name = "a note on channel 1", .event = press(6000, 60, 100, 0)},
        Step{.name = "a note on channel 2, whose wheel is at 0", .event = press(11000, 64, 100, 1)},
        Step{.name = "channel 2's wheel to 32", .event = in(state::wheel(16000, 32, 1))},
        Step{.name = "another note on channel 1", .event = press(21000, 67, 100, 0)},
        Step{.name = "channel 1's wheel to 0", .event = in(state::wheel(26000, 0, 0))},
    };
    std::vector<FxIn> script = only(0);
    script.push_back(set(0, FxParam::distortionAmount, 0.0f));
    script.push_back(route(0, 8, Source::modWheel, Dest::distortionAmount, 10.0f));
    for (const auto& s : steps)
    {
        script.push_back(s.event);
    }
    std::array<std::vector<float>, 3> values;
    constexpr std::array rules{Wheel::lastNote, Wheel::latest, Wheel::highest};
    for (std::size_t r = 0; r < rules.size(); ++r)
    {
        Settings settings;
        settings.sources.wheel = rules[r];
        renderFx(
            settings, setupFor(31000, 500), midi::arpOff(), script, [](EffectsEngine&) {},
            [&](EffectsEngine& e, std::size_t at)
            {
                if (at >= 5500 && (at - 500) % 5000 == 0)
                {
                    values[r].push_back(e.amountNow());
                }
            });
    }
    for (std::size_t i = 0; i < steps.size(); ++i)
    {
        std::cout << "| " << steps[i].name;
        for (const auto& v : values)
        {
            std::cout << " | " << fixed(static_cast<double>(v.at(i)), 1);
        }
        std::cout << " |\n";
    }
}

// --- 5. The arpeggiator and the gate ---

void printGate()
{
    std::cout << "\n## 5. The arpeggiator and the envelopes\n\nTwo keys held for 2 s, the arpeggiator at 1/16 and 120 "
                 "BPM; Mod Env 1 (decay 0.1 s, sustain 0) on the phaser's CenterFreq: its attacks.\n\n| Arp Gate | the "
                 "notes that sound | the keys played |\n|---|---|---|\n";
    for (const auto gate : {0.5, 0.9, 1.0})
    {
        std::cout << "| " << fixed(100.0 * gate, 0) << "%";
        for (const auto rule : {Gate::notes, Gate::keys})
        {
            Settings settings;
            settings.sources.gate = rule;
            auto arp = midi::arpOff();
            arp.steps.enabled = true;
            arp.clock.gate = gate;
            auto script = only(1);
            script.push_back(set(0, FxParam::phaserCenter, 2.0f));
            script.push_back(in(state::knob(0, StateKnob::decay, 0.1f)));
            script.push_back(in(state::knob(0, StateKnob::sustain, 0.0f)));
            script.push_back(route(0, 0, Source::modEnv1, Dest::phaserFrequency, 6.0f));
            script.push_back(press(100, 48));
            script.push_back(press(100, 55));
            int attacks = 0;
            bool low = true;
            renderFx(
                settings, setupFor(96000, 32), arp, script, [](EffectsEngine&) {},
                [&](EffectsEngine& e, std::size_t)
                {
                    const float c = e.centerNow();
                    attacks += low && c > 6.0f ? 1 : 0;
                    low = c > 6.0f ? false : low || c < 5.0f;
                });
            std::cout << " | " << attacks;
        }
        std::cout << " |\n";
    }
}

// --- 6. To rest ---

struct Rest
{
    double exact = -1.0;
    double below90 = 0.0;
    double below120 = 0.0;
};

/// Seconds from a 0.25 s note's end to exact rest, and to the last sample
/// above -90 and -120 dBFS.
Rest timeToRest(const std::vector<FxIn>& script, double most)
{
    EffectsEngine e(engine::table(), recommended);
    e.voices().voices().forEachVoice([](state::StateVoice& v) { engine::apply(v, engine::initPatch); });
    e.prepare({.sampleRate = rate, .maxBlockSize = 480, .numChannels = 2});
    Buffer b{2, 480};
    auto first = script;
    first.push_back(press(0, 48));
    Rest r;
    const auto blocks = static_cast<std::size_t>(100.0 * most);
    constexpr std::size_t off = 25;
    for (std::size_t i = 0; i < blocks; ++i)
    {
        std::vector<FxIn> events;
        if (i == 0)
        {
            events = first;
        }
        if (i == off)
        {
            events = {lift(0, 48)};
        }
        e.process(b.block(), events);
        const double t = 0.01 * (static_cast<double>(i + 1) - static_cast<double>(off));
        float peak = 0.0f;
        for (std::size_t c = 0; c < 2; ++c)
        {
            for (const float x : b.channel(c))
            {
                peak = std::max(peak, std::abs(x));
            }
        }
        r.below90 = peak > 3.1623e-5f ? t : r.below90;
        r.below120 = peak > 1e-6f ? t : r.below120;
        if (i > off && e.isAtRest())
        {
            r.exact = t;
            break;
        }
    }
    return r;
}

void printRest()
{
    std::cout << "\n## 6. To silence\n\nSeconds from a note's end (release 0) until the output stays below a level, "
                 "and until exact rest.\n\n| On | -90 dBFS | -120 dBFS | exact rest |\n|---|---|---|---|\n";
    struct Case
    {
        const char* name;
        std::vector<FxIn> script;
        double most;
    };
    auto longest = effectsOn({4, 5});
    for (const auto& e : {
             set(0, FxParam::reverbSize, 1.0f),
             set(0, FxParam::reverbDamp, 0.0f),
             set(0, FxParam::delayTime, 4.0f, 0),
             set(0, FxParam::delayTime, 4.0f, 1),
             set(0, FxParam::delayFeedback, 1.0f),
         })
    {
        longest.push_back(e);
    }
    const std::vector<Case> cases{
        {.name = "nothing", .script = {}, .most = 10.0},
        {.name = "distortion", .script = only(0), .most = 60.0},
        {.name = "phaser", .script = only(1), .most = 60.0},
        {.name = "chorus", .script = only(2), .most = 60.0},
        {.name = "EQ", .script = only(3), .most = 60.0},
        {.name = "reverb, Size 4", .script = only(4), .most = 60.0},
        {.name = "delay, 125/188 ms, Feedback 40%", .script = only(5), .most = 60.0},
        {.name = "compressor", .script = only(6), .most = 60.0},
        {.name = "every effect but the phaser", .script = effectsOn({0, 2, 3, 4, 5, 6}), .most = 120.0},
        {.name = "every effect", .script = everyEffect(), .most = 120.0},
        {.name = "the longest reverb and delay", .script = longest, .most = 1500.0},
    };
    for (const auto& c : cases)
    {
        const auto r = timeToRest(c.script, c.most);
        std::cout << "| " << c.name << " | " << fixed(r.below90, 2) << " | " << fixed(r.below120, 2) << " | "
                  << (r.exact < 0.0 ? "not in " + fixed(c.most, 0) : fixed(r.exact, 2)) << " |\n";
    }
}

// --- 7. Asleep at rest ---

void printSleep()
{
    std::cout << "\n## 7. Asleep at rest\n\nEvery effect but the phaser on; a note, 20 s of silence, the same note "
                 "again. The share "
                 "of the render the chain didn't run, the second note's RMS difference from no skip, and whether host "
                 "blocks of 37 "
                 "and 4,096 give the output of 512 to the bit.\n\n| | not run | difference, dB | same in any block "
                 "|\n|---|---|---|---|\n";
    auto script = effectsOn({0, 2, 3, 4, 5, 6}); // the phaser never rests (table 6)
    for (const std::size_t at : {std::size_t{0}, std::size_t{974321}})
    {
        script.push_back(press(at, 48));
        script.push_back(lift(at + 12000, 48));
    }
    const auto s = setupFor(1008000);
    const auto none = renderFx(recommended, s, script);
    for (const auto skip : {Skip::grid, Skip::block})
    {
        Settings settings;
        settings.skip = skip;
        const auto r = renderFx(settings, s, script);
        const auto d = engine::differenceDb(r.out, none.out, 974321);
        std::cout << "| " << (skip == Skip::grid ? "on the grid" : "per host block") << " | "
                  << fixed(100.0 * static_cast<double>(r.skipped) / static_cast<double>(s.length), 0) << "% | "
                  << fixed(d, 1);
        bool same = true;
        for (const std::size_t block : {std::size_t{37}, std::size_t{4096}})
        {
            auto other = s;
            other.hostBlock = block;
            same = same && engine::sameBits(renderFx(settings, other, script).out, r.out);
        }
        std::cout << " | " << (same ? "yes" : "no") << " |\n";
    }
}

// --- 8. Levels ---

void printLevels()
{
    std::cout << "\n## 8. The loudest output\n\n16 notes of the pad, every effect but the EQ and the compressor "
                 "on.\n\n| Main "
                 "Volume | largest sample, dBFS | meter, dBFS | guard |\n|---|---|---|---|\n";
    for (const auto gain : {1.0f, 2.0f})
    {
        auto script = everyEffect();
        script.push_back(set(0, FxParam::eqOn, 0.0f));
        script.push_back(set(0, FxParam::compressorOn, 0.0f));
        script.push_back(param(0, lib::Param::mainVolume, gain));
        for (int k = 0; k < 16; ++k)
        {
            script.push_back(press(0, 36 + (3 * k), 127));
        }
        auto s = setupFor(96000);
        s.patch = engine::pad;
        float meter = 0.0f;
        const auto r = renderFx(
            recommended, s, midi::arpOff(), script, [](EffectsEngine&) {},
            [&](EffectsEngine& e, std::size_t) { meter = std::max(meter, e.meter().channel(0).reading()); });
        float peak = 0.0f;
        for (const float x : r.out.channel(0))
        {
            peak = std::max(peak, std::abs(x));
        }
        std::cout << "| " << fixed(static_cast<double>(gain), 0) << " | "
                  << fixed(20.0 * std::log10(static_cast<double>(peak)), 1) << " | "
                  << fixed(20.0 * std::log10(static_cast<double>(meter)), 1) << " | " << r.guard << " |\n";
    }
}

} // namespace

TEST_CASE("The master effects in the engine: the report's tables", "[.][engine-effects-report]")
{
    printBlocks();
    printReach();
    printSteps();
    printWheels();
    printGate();
    printRest();
    printSleep();
    printLevels();
    SUCCEED();
}
