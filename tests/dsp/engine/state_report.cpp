// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The modulation state, stage 1 (M1.8 task 3): the measurements behind
// docs/dsp/engine-modulation.md, printed as its Markdown tables. Hidden; run
// in relwithdebinfo:
//
//   build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[engine-state-report]"
//
// CPU is in benchmarks/state_benchmark.cpp.

#include "state_support.hpp"

#include "../filters/filter_control_support.hpp"

#include <anoesis/dsp/control/lfo.hpp>
#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/modulation/controller_ramp.hpp>
#include <anoesis/dsp/modulation/source_context.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::state;

namespace
{

const Settings defaults;
constexpr float rate = 48000.0f;

std::string fixed(double x, int places)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(places) << x;
    return s.str();
}
std::string db(double x)
{
    return std::isfinite(x) ? fixed(x, 1) : std::string{"none"};
}

/// source_report.cpp's click: energy above 1 kHz around each of `at`, re an
/// instant unit step's, in dB.
double clickDb(const Buffer& b, const std::vector<std::size_t>& at)
{
    namespace fc = anoesis::test::filter_control;
    static const double unit = []
    {
        std::vector<float> x(8192, 0.0f);
        std::fill(x.begin() + 4096, x.end(), 1.0f);
        return fc::energyAbove1k(x, 4096 + 32, rate);
    }();
    double e = 0.0;
    for (const auto t : at)
    {
        e += (fc::energyAbove1k(b.channel(0), t + 32, rate) + fc::energyAbove1k(b.channel(1), t + 32, rate)) /
             (2.0 * unit);
    }
    e /= static_cast<double>(at.size());
    return e > 0.0 ? 10.0 * std::log10(e) : -std::numeric_limits<double>::infinity();
}

double rmsDifferenceDb(const Buffer& a, const Buffer& b, std::size_t from, std::size_t to)
{
    double d = 0.0;
    double s = 0.0;
    for (std::size_t c = 0; c < 2; ++c)
    {
        for (std::size_t i = from; i < to; ++i)
        {
            const double x = static_cast<double>(a.channel(c)[i]) - static_cast<double>(b.channel(c)[i]);
            d += x * x;
            s += static_cast<double>(b.channel(c)[i]) * static_cast<double>(b.channel(c)[i]);
        }
    }
    return d > 0.0 ? 10.0 * std::log10(d / s) : -std::numeric_limits<double>::infinity();
}

/// A1 a sine, filters bypassed: clicks read cleanly.
void sineVoices(StateEngine& e)
{
    proto::Voicing v;
    v.waves[0] = dsp::Waveform::sine;
    v.bypass = true;
    v.release = {0.3f, 0.3f};
    e.voices().forEachVoice([&](StateVoice& voice) { proto::configure(voice, v); });
}

Setup setupFor(std::size_t length)
{
    Setup s;
    s.length = length;
    return s;
}

template <typename F>
StateRender renderSine(const Settings& settings, const Setup& s, const std::vector<StateIn>& script, const F& configure)
{
    return renderState(
        settings, s, midi::arpOff(), script,
        [&](StateEngine& e)
        {
            sineVoices(e);
            configure(e);
        },
        [](StateEngine&) {});
}

// --- 1. Blocks ---

struct Named
{
    const char* name;
    Settings settings;
};

std::vector<Named> candidates()
{
    std::vector<Named> c{{.name = "default", .settings = defaults}};
    const auto add = [&](const char* name, auto&& change)
    {
        auto s = defaults;
        change(s);
        c.push_back({.name = name, .settings = s});
    };
    add("envelope knobs ramp", [](Settings& s) { s.envelopes = Knob::ramp; });
    add("LFO Rate ramps", [](Settings& s) { s.rate = Knob::ramp; });
    add("LFO Gain steps", [](Settings& s) { s.gain = Knob::step; });
    add("LFO Offset steps", [](Settings& s) { s.offset = Knob::step; });
    add("global controllers", [](Settings& s) { s.controllers = Controllers::global; });
    add("controllers step across channels", [](Settings& s) { s.crossing = Crossing::step; });
    add("splits while patched", [](Settings& s) { s.splits = Splits::whilePatched; });
    add("splits always", [](Settings& s) { s.splits = Splits::always; });
    add("patch at the block's start", [](Settings& s) { s.patchAt = PatchAt::blockStart; });
    add("synced Rate listed", [](Settings& s) { s.syncedRate = SyncedRate::listed; });
    add("free LFOs their own", [](Settings& s) { s.freeRate = FreeRate::own; });
    return c;
}

void printBlocks()
{
    std::cout
        << "\n## 1. Host blocks\n\nBusy scripts, six seeds, 2 s with a 0.5 s silence; scripts of six whose output "
           "in blocks of 1 and 37 matches that in 4,096 to the bit; the engine's calls at 4,096, averaged.\n\n"
           "| Candidate | blocks of 1 | of 37 | calls |\n|---|---|---|---|\n";
    for (const auto& c : candidates())
    {
        std::array<int, 2> same{};
        std::size_t calls = 0;
        for (std::uint64_t seed = 11; seed < 17; ++seed)
        {
            auto s = setupFor(96000);
            s.patch = engine::pad;
            s.hostBlock = 4096;
            const auto script = busyState(seed, s.length, 24000);
            const auto reference = renderState(c.settings, s, script);
            calls += reference.calls;
            constexpr std::array<std::size_t, 2> blocks{1, 37};
            for (std::size_t b = 0; b < 2; ++b)
            {
                s.hostBlock = blocks[b];
                same[b] += engine::sameBits(renderState(c.settings, s, script).out, reference.out) ? 1 : 0;
            }
        }
        std::cout << "| " << c.name << " | " << same[0] << "/6 | " << same[1] << "/6 | " << calls / 6 << " |\n";
    }
}

// --- 2. The knobs ---

struct KnobCase
{
    const char* name;
    StateKnob knob;
    Source source;
    float from;
    float to;
    Knob Settings::* setting;
};

void printKnobs()
{
    std::cout
        << "\n## 2. Step against ramp\n\n"
           "A1 a sine at A3, filters bypassed, the source on Mix A (+5). Click: one jump of the whole range at "
           "0.5 s. Zipper: a 7-bit sweep over it, a step every 960 samples, 16 points. Energy above 1 kHz re an "
           "instant unit step's, dB. Still: the same patch with the knob left alone.\n\n"
           "| Knob | still | click: step | click: ramp | zipper: step | zipper: ramp |\n|---|---|---|---|---|---|\n";
    const std::array cases{
        KnobCase{
            .name = "Mod Env Attack 0.5 s to 5 s (attacking)",
            .knob = StateKnob::attack,
            .source = Source::modEnv1,
            .from = 0.5f,
            .to = 5.0f,
            .setting = &Settings::envelopes,
        },
        KnobCase{
            .name = "Mod Env Decay 1 s to 5 s (decaying)",
            .knob = StateKnob::decay,
            .source = Source::modEnv1,
            .from = 1.0f,
            .to = 5.0f,
            .setting = &Settings::envelopes,
        },
        KnobCase{
            .name = "Mod Env Sustain 0 to 1",
            .knob = StateKnob::sustain,
            .source = Source::modEnv1,
            .from = 0.0f,
            .to = 1.0f,
            .setting = &Settings::envelopes,
        },
        KnobCase{
            .name = "LFO Rate 2 to 6",
            .knob = StateKnob::rate,
            .source = Source::lfo1,
            .from = 2.0f,
            .to = 6.0f,
            .setting = &Settings::rate,
        },
        KnobCase{
            .name = "LFO Gain 0 to 10",
            .knob = StateKnob::gain,
            .source = Source::lfo1,
            .from = 0.0f,
            .to = 10.0f,
            .setting = &Settings::gain,
        },
        KnobCase{
            .name = "LFO Offset -10 to 10",
            .knob = StateKnob::offset,
            .source = Source::lfo1,
            .from = -10.0f,
            .to = 10.0f,
            .setting = &Settings::offset,
        },
    };
    for (const auto& c : cases)
    {
        const auto configure = [&](StateEngine& e)
        {
            e.knobImmediately(StateKnob::rate, 0, 3.0f);
            if (c.knob == StateKnob::attack)
            {
                e.knobImmediately(StateKnob::attack, 0, c.from);
            }
            if (c.knob == StateKnob::decay)
            {
                e.knobImmediately(StateKnob::sustain, 0, 0.0f);
            }
            e.knobImmediately(c.knob, 0, c.from);
        };
        const auto s = setupFor(160000);
        const std::vector<StateIn> held{route(0, 0, c.source, Dest::mixA, 5.0f), press(0, 57)};
        auto jump = held;
        jump.push_back(knob(24000, c.knob, c.to));
        auto sweep = held;
        std::vector<std::size_t> points;
        for (std::size_t i = 0; i < 128; ++i)
        {
            const auto at = 4813 + (i * 960);
            const float t = static_cast<float>(i) / 127.0f;
            sweep.push_back(knob(at, c.knob, c.from + ((c.to - c.from) * t)));
            if (i >= 8 && i % 8 == 0)
            {
                points.push_back(at);
            }
        }
        std::cout << "| " << c.name << " | " << db(clickDb(renderSine(defaults, s, held, configure).out, {24000}))
                  << " |";
        for (const auto* script : {&jump, &sweep})
        {
            for (const auto k : {Knob::step, Knob::ramp})
            {
                auto settings = defaults;
                settings.*c.setting = k;
                const auto r = renderSine(settings, s, *script, configure);
                std::cout << ' ' << db(clickDb(r.out, script == &jump ? std::vector<std::size_t>{24000} : points))
                          << " |";
            }
        }
        std::cout << '\n';
    }
}

// --- 3. The patch ---

void printPatch()
{
    std::cout << "\n## 3. A patch change\n\n"
                 "A route (LFO 1 on Pitch A, +0.1) made at sample 24,013 of a held sine; the first sample that differs "
                 "from the render without it, by host block.\n\n"
                 "| Candidate | blocks of 64 | 512 | 4,096 |\n|---|---|---|---|\n";
    const auto none = [](StateEngine&) {};
    for (const auto at : {PatchAt::atSample, PatchAt::blockStart})
    {
        std::cout << "| " << (at == PatchAt::atSample ? "at its sample" : "at the block's start") << " |";
        for (const std::size_t block : {std::size_t{64}, std::size_t{512}, std::size_t{4096}})
        {
            auto s = setupFor(36000);
            s.hostBlock = block;
            auto settings = defaults;
            settings.patchAt = at;
            const std::vector<StateIn> held{press(0, 57)};
            auto routed = held;
            routed.push_back(route(24013, 0, Source::lfo1, Dest::pitchA, 0.1f));
            const auto a = renderSine(settings, s, held, none);
            const auto b = renderSine(settings, s, routed, none);
            std::size_t first = 0;
            while (first < s.length && std::bit_cast<std::uint32_t>(a.out.channel(0)[first]) ==
                                           std::bit_cast<std::uint32_t>(b.out.channel(0)[first]))
            {
                ++first;
            }
            std::cout << ' ' << first << " |";
        }
        std::cout << '\n';
    }

    // A preset's 16 slots at one sample: one patch, or a slot at a time (a
    // host's 48 parameters), or spread a parameter a sample.
    mod::Slots all{};
    const std::array destinations{Dest::pitchA, Dest::mixA, Dest::panA, Dest::volumeA};
    const std::array from{Source::lfo1, Source::modEnv1, Source::velocity, Source::lfo2};
    for (std::size_t i = 0; i < all.size(); ++i)
    {
        all[i] = {
            .source = from[i % 4],
            .destination = destinations[(i / 4) % 4],
            .amount = i < 4 ? 0.05f : -0.2f * static_cast<float>(i),
        };
    }
    const auto s = setupFor(48000);
    const std::vector<StateIn> held{route(0, 0, Source::lfo2, Dest::mixA, 5.0f), press(0, 57)};
    auto once = held;
    once.push_back({.offset = 24013, .kind = StateKind::patch, .all = &all});
    auto slots = held;
    auto spread = held;
    for (std::size_t i = 0; i < all.size(); ++i)
    {
        slots.push_back(route(24013, static_cast<std::uint8_t>(i), all[i].source, all[i].destination, all[i].amount));
        spread.push_back(
            route(24013 + (i * 3), static_cast<std::uint8_t>(i), all[i].source, all[i].destination, all[i].amount));
    }
    const auto reference = renderSine(defaults, s, once, none);
    std::cout << "\nA preset's 16 slots at sample 24,013:\n\n| Sent as | re one Patch::set(all), RMS dB | calls |\n"
                 "|---|---|---|\n";
    for (const auto& [name, script] : {
             std::pair{"one set", &once},
             std::pair{"16 slots at the sample", &slots},
             std::pair{"a slot every 3 samples", &spread},
         })
    {
        const auto r = renderSine(defaults, s, *script, none);
        const auto d = rmsDifferenceDb(r.out, reference.out, 24000, 48000);
        std::cout << "| " << name << " | " << (std::isfinite(d) ? fixed(d, 1) : "to the bit") << " | " << r.calls
                  << " |\n";
    }
}

// --- 4. Tempo sync ---

/// A held note's LFO 1 phase, in cycles, at the render's end.
double phaseOf(StateEngine& e)
{
    double phase = 0.0;
    e.voices().forEachVoice(
        [&](StateVoice& v)
        {
            if (v.isActive())
            {
                phase = phaseNow(e, v, 0);
            }
        });
    return phase;
}

void printSync()
{
    std::cout << "\n## 4. Tempo sync\n\n"
                 "LFO 1 (sine, on Mix A) synced to 1/4 at 173 BPM; the voice's phase after the time, against the "
                 "transport's beats.\n\n| After | synced increment, cycles off | the Rate knob in Hz (float), cycles "
                 "off |\n|---|---|---|\n";
    std::size_t quarter = 0;
    for (std::size_t i = 0; i < dsp::syncNoteValues.size(); ++i)
    {
        const auto inc = static_cast<double>(dsp::notePhaseIncrement(dsp::syncNoteValues[i], 120.0, 48000.0));
        if (std::abs((std::ldexp(inc, -64) * 48000.0) - 2.0) < 1e-6)
        {
            quarter = i;
        }
    }
    const double beatsPerSample = 173.0 / 60.0 / 48000.0;
    const auto hz = 173.0 / 60.0;
    dsp::Lfo fresh;
    fresh.prepare({.sampleRate = rate, .maxBlockSize = 32, .numChannels = 1});
    fresh.restart();
    const double start = std::ldexp(static_cast<double>(fresh.phase()), -64);
    const auto off = [&](double phase, double ideal)
    {
        const double d = phase - start - ideal;
        return d - std::round(d);
    };
    for (const std::size_t seconds : {std::size_t{10}, std::size_t{60}})
    {
        const auto s = setupFor(seconds * 48000);
        std::array<double, 2> error{};
        for (const bool synced : {true, false})
        {
            auto arp = midi::arpOff();
            arp.bpm = 173.0;
            double phase = 0.0;
            renderState(
                defaults, s, arp, {route(0, 0, Source::lfo1, Dest::mixA, 5.0f), press(0, 57)},
                [&](StateEngine& e)
                {
                    sineVoices(e);
                    e.knobImmediately(StateKnob::syncValue, 0, static_cast<float>(quarter));
                    e.knobImmediately(StateKnob::sync, 0, synced ? 1.0f : 0.0f);
                    e.knobImmediately(StateKnob::rate, 0,
                                      static_cast<float>(10.0 * std::log2(hz / 0.1) / std::log2(1000.0)));
                },
                [&](StateEngine& e) { phase = phaseOf(e); });
            error[synced ? 0 : 1] = off(phase, beatsPerSample * static_cast<double>(s.length));
        }
        std::cout << "| " << seconds << " s | " << std::scientific << std::setprecision(1) << error[0] << " | "
                  << error[1] << " |\n"
                  << std::defaultfloat;
    }
    // A tempo ramp, 120 to 173 BPM over 2 s, a tempo every 64 samples.
    {
        const auto s = setupFor(144000);
        std::vector<StateIn> script{route(0, 0, Source::lfo1, Dest::mixA, 5.0f), press(0, 57)};
        double beats = 0.0;
        double bpm = 120.0;
        for (std::size_t t = 0; t < s.length; ++t)
        {
            if (t >= 24000 && t < 120000 && t % 64 == 13)
            {
                bpm = 120.0 + (53.0 * static_cast<double>(t - 24000) / 96000.0);
                script.push_back(input(midi::tempo(t, bpm)));
            }
            beats += bpm / 60.0 / 48000.0;
        }
        double phase = 0.0;
        renderState(
            defaults, s, midi::arpOff(), script,
            [&](StateEngine& e)
            {
                sineVoices(e);
                e.knobImmediately(StateKnob::syncValue, 0, static_cast<float>(quarter));
                e.knobImmediately(StateKnob::sync, 0, 1.0f);
            },
            [&](StateEngine& e) { phase = phaseOf(e); });
        std::cout << "\nThrough a tempo ramp (120 to 173 BPM over 2 s, a tempo every 64 samples), the synced LFO is "
                  << std::scientific << std::setprecision(1) << off(phase, beats) << std::defaultfloat
                  << " cycles from the beats at its end.\n";
    }
    std::cout << "\nLFO Rate's modulation (a sum in knob units) on an LFO synced to 1/4, at 120 BPM: the rate it "
                 "runs at, as a multiple of 1/4's.\n\n| Sum | scaled | listed |\n|---|---|---|\n";
    StateContext c;
    c.syncValues[0] = quarter;
    c.bpm = 120.0;
    const auto base = dsp::notePhaseIncrement(dsp::syncNoteValues[quarter], 120.0, 48000.0);
    for (const float sum : {-2.0f, -1.0f, -0.1f, 0.1f, 0.5f, 1.0f, 2.0f})
    {
        std::cout << "| " << fixed(static_cast<double>(sum), 1) << " | "
                  << fixed(static_cast<double>(StateVoice::scaledIncrement(base, sum)) / static_cast<double>(base), 3)
                  << " | "
                  << fixed(static_cast<double>(StateVoice::listedIncrement(c, 0, sum)) / static_cast<double>(base), 3)
                  << " |\n";
    }
}

// --- 5. The controllers ---

void printControllers()
{
    std::cout << "\n## 5. The wheel and pressure: per channel or global\n\n"
                 "A sine held on channel 2 and the wheel (Mix A +10) moved 0 to 127 on channel 3 at 0.5 s: the output "
                 "against the wheel left alone, dB. Then mono legato: a note on channel 2 (wheel 127), a legato note "
                 "on channel 3 (wheel 0) at 0.5 s, and a steal (Polyphony 1, no legato).\n\n"
                 "| Controllers | another channel's wheel | legato across channels: click | steal across channels: "
                 "click |\n|---|---|---|---|\n";
    struct Case
    {
        const char* name;
        Controllers controllers;
        Crossing crossing;
    };
    for (const auto& c : {
             Case{.name = "per channel, gliding", .controllers = Controllers::perChannel, .crossing = Crossing::glide},
             Case{.name = "per channel, stepping", .controllers = Controllers::perChannel, .crossing = Crossing::step},
             Case{.name = "global", .controllers = Controllers::global, .crossing = Crossing::step},
         })
    {
        auto settings = defaults;
        settings.controllers = c.controllers;
        settings.crossing = c.crossing;
        const auto s = setupFor(48000);
        const auto none = [](StateEngine&) {};
        const std::vector<StateIn> held{route(0, 0, Source::modWheel, Dest::mixA, 10.0f), press(0, 57, 100, 1)};
        auto moved = held;
        moved.push_back(wheel(24000, 127, 2));
        const auto d = rmsDifferenceDb(renderSine(settings, s, moved, none).out,
                                       renderSine(settings, s, held, none).out, 24000, 48000);
        std::cout << "| " << c.name << " | " << (std::isfinite(d) ? fixed(d, 1) : "to the bit") << " |";
        for (const bool legato : {true, false})
        {
            auto two = setupFor(48000);
            two.polyphony = 1;
            const std::vector<StateIn> script{
                route(0, 0, Source::modWheel, Dest::mixA, 5.0f),
                wheel(0, 127, 1),
                press(960, 57, 100, 1),
                press(24000, 59, 100, 2),
            };
            const auto r = renderSine(settings, two, script, [&](StateEngine& e) { e.voices().setMonoLegato(legato); });
            std::cout << ' ' << db(clickDb(r.out, {24000})) << " |";
        }
        std::cout << '\n';
    }
    std::cout << "\nMemory: a ControllerRamp is " << sizeof(mod::ControllerRamp) << " bytes; 16 wheels and 16 "
              << "pressures are " << 32 * sizeof(mod::ControllerRamp) << ", against " << 2 * sizeof(mod::ControllerRamp)
              << " for two global ones. A SourceContext is " << sizeof(mod::SourceContext) << " bytes, a Patch "
              << sizeof(mod::Patch) << ", an Lfo " << sizeof(dsp::Lfo) << ".\n";
}

// --- 6. The free LFOs ---

void printFree()
{
    std::cout << "\n## 6. The free LFOs\n\n"
                 "Four notes started 1,013 samples apart, LFO 1 free on Mix A; then its Rate changes. The voices' "
                 "phases against the global instance's at 2 s, the largest distance in cycles.\n\n"
                 "| Rate's changes | recopied | their own |\n|---|---|---|\n";
    for (const std::size_t changes : {std::size_t{0}, std::size_t{1}, std::size_t{100}, std::size_t{1000}})
    {
        std::cout << "| " << changes << " |";
        for (const auto f : {FreeRate::recopied, FreeRate::own})
        {
            auto settings = defaults;
            settings.freeRate = f;
            std::vector<StateIn> script{route(0, 0, Source::lfo1, Dest::mixA, 5.0f)};
            for (std::size_t i = 0; i < 4; ++i)
            {
                script.push_back(press(i * 1013, 50 + static_cast<int>(i)));
            }
            for (std::size_t i = 0; i < changes; ++i)
            {
                script.push_back(knob(12007 + (i * 71), StateKnob::rate, i % 2 == 0 ? 8.0f : 5.0f));
            }
            double worst = 0.0;
            renderState(
                settings, setupFor(96000), midi::arpOff(), script,
                [&](StateEngine& e)
                {
                    sineVoices(e);
                    e.knobImmediately(StateKnob::free, 0, 1.0f);
                },
                [&](StateEngine& e)
                {
                    const auto& global = e.globalLfos()[0];
                    auto ahead = global;
                    e.voices().forEachVoice(
                        [&](StateVoice& v)
                        {
                            if (!v.isActive())
                            {
                                return;
                            }
                            ahead = global;
                            std::array<float, 32> scratch{};
                            const auto remaining = (32 - (internalsOf(v).gridPosition % 32)) % 32;
                            ahead.process(std::span{scratch}.first(remaining));
                            const double d = std::ldexp(static_cast<double>(v.lfoPhase(0) - ahead.phase()), -64);
                            worst = std::max(worst, std::abs(d - std::round(d)));
                        });
                });
            std::cout << ' ' << std::scientific << std::setprecision(1) << worst << std::defaultfloat << " |";
        }
        std::cout << '\n';
    }
}

} // namespace

TEST_CASE("Modulation state report", "[.][engine-state-report]")
{
    printKnobs();
    printPatch();
    printSync();
    printControllers();
    printFree();
    printBlocks();
}
