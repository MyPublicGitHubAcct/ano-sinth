// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The step sequencer's candidates, measured (M1.6 task 4, stage 1; docs/dsp/
// arpeggiator-steps.md). Hidden: run with
//   build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[arp-steps-report]"
// Prints Markdown tables:
//
// 1. velocity: the three mixes over keys and steps, their properties over
//    every pair, the demo protocol's predictions, and Hold's two readings;
// 2. rests: consumed or kept, a key never heard and the output's period
//    over random patterns;
// 3. ties: the events at the next onset, Mono Legato and poly through the
//    allocator (the click, the level), a tied key played again, into a rest,
//    chains, and where holds apply;
// 4. the step a clock step reads: the Wrap count or modulo 16;
// 5. Step Velocity's shape through dsp::Voice as the manual's gater;
// 6. its edges: the click of a hard step and of 1, 2 and 5 ms ramps, and
//    what a ramp does to a short gate;
// 7. its clock with the arpeggiator off: a release tail, a loose chord,
//    unquantised legato, a free clock's first gate, and its edges against the
//    notes' with the arpeggiator on;
// 8. renders: host blocks, allocations, the library's arpeggiator.

#include "arp_step_candidates.hpp"

#include "../filters/filter_control_support.hpp"

#include <anoesis/dsp/math/random.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numeric>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace
{

using namespace anoesis::test::arp_step;
using anoesis::test::bitIdentical;
using anoesis::test::Buffer;
using seq::ArpMode;

constexpr double rate = 48000.0;

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

std::string dbText(double db)
{
    if (!std::isfinite(db))
    {
        return "−∞";
    }
    std::ostringstream s;
    s << std::fixed << std::setprecision(1) << db;
    auto t = s.str();
    if (!t.empty() && t[0] == '-')
    {
        t = "−" + t.substr(1);
    }
    return t + " dB";
}

std::string noteName(int key)
{
    if (key < 0)
    {
        return "–";
    }
    static constexpr std::array<const char*, 12> names{"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    return std::string{names[static_cast<std::size_t>(key % 12)]} + std::to_string((key / 12) - 1);
}

double rms(const Buffer& b, std::size_t from, std::size_t to)
{
    double e = 0.0;
    for (std::size_t c = 0; c < 2; ++c)
    {
        for (std::size_t i = from; i < to; ++i)
        {
            const double x = b.channel(c)[i];
            e += x * x;
        }
    }
    return std::sqrt(e / (2.0 * static_cast<double>(to - from)));
}

double toDb(double ratio)
{
    return ratio > 0.0 ? 20.0 * std::log10(ratio) : -std::numeric_limits<double>::infinity();
}

/// filters.md's click: the energy above 1 kHz in a Hann 4096 centred 32
/// samples after each of `at`, re an instant unit step's, in dB.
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
        press(0, 48, 90),     press(0, 52, 70), press(1500, 55, 110), lift(20000, 52),
        press(26000, 59, 40), lift(30000, 48),  lift(30000, 55),      press(30000, 50, 127),
        lift(52000, 50),      lift(52000, 59),  press(60000, 60, 64), press(60010, 64, 30),
        press(60020, 67, 99), lift(80000, 60),  lift(81000, 64),      lift(90000, 67),
    };
    std::ranges::stable_sort(s, {}, &ScriptKey::at);
    return s;
}

std::vector<Timed> onsOf(const Render& r)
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

std::string_view mixName(VelocityMix m)
{
    switch (m)
    {
    case VelocityMix::product:
        return "product";
    case VelocityMix::mean:
        return "mean";
    case VelocityMix::minimum:
        return "minimum";
    }
    return "?";
}

// --- 1. Velocity ---------------------------------------------------------------------------------

void velocitySection()
{
    std::cout << "\n## 1. Velocity\n\n### The mixes (Step+Key, Step+Hold)\n\n"
                 "Each cell is product / mean / minimum.\n\n| key \\ step | 127 | 96 | 64 | 32 | 1 |\n"
                 "|---|---|---|---|---|---|\n";
    for (const int a : {127, 100, 64, 32, 1})
    {
        std::cout << "| " << a << " |";
        for (const int s : {127, 96, 64, 32, 1})
        {
            std::cout << ' ' << mixVelocities(VelocityMix::product, a, s) << " / "
                      << mixVelocities(VelocityMix::mean, a, s) << " / " << mixVelocities(VelocityMix::minimum, a, s)
                      << " |";
        }
        std::cout << '\n';
    }

    std::cout << "\n### Their properties over all 127 × 127 pairs\n\n"
                 "| Mix | step 127 leaves the key (of 127) | key 127 gives the step (of 127) | monotonic in both | "
                 "keys 1–127 at step 64: range | distinct values | keys 65–127 at step 64: distinct values |\n"
                 "|---|---:|---:|---|---|---:|---:|\n";
    for (const auto m : {VelocityMix::product, VelocityMix::mean, VelocityMix::minimum})
    {
        int neutral = 0;
        int top = 0;
        bool monotonic = true;
        for (int a = 1; a <= 127; ++a)
        {
            neutral += mixVelocities(m, a, 127) == a ? 1 : 0;
            top += mixVelocities(m, 127, a) == a ? 1 : 0;
            for (int s = 1; s <= 127; ++s)
            {
                if ((a > 1 && mixVelocities(m, a, s) < mixVelocities(m, a - 1, s)) ||
                    (s > 1 && mixVelocities(m, a, s) < mixVelocities(m, a, s - 1)))
                {
                    monotonic = false;
                }
            }
        }
        std::set<int> distinct;
        int lo = 127;
        int hi = 1;
        std::set<int> above;
        for (int a = 1; a <= 127; ++a)
        {
            const int v = mixVelocities(m, a, 64);
            distinct.insert(v);
            lo = std::min(lo, v);
            hi = std::max(hi, v);
            if (a > 64)
            {
                above.insert(v);
            }
        }
        std::cout << "| " << mixName(m) << " | " << neutral << " | " << top << " | " << (monotonic ? "yes" : "no")
                  << " | " << lo << "–" << hi << " | " << distinct.size() << " | " << above.size() << " |\n";
    }

    // The protocol's predictions, through the prototype.
    std::cout << "\n### The demo protocol's cases, through the prototype (Up, one key)\n\n"
                 "| Case | product | mean | minimum |\n|---|---|---|---|\n";
    const auto play = [](VelocityMode v, VelocityMix m, const std::vector<ScriptKey>& script,
                         std::initializer_list<int> stepVelocities)
    {
        Spec spec;
        spec.audio = false;
        spec.pattern.wrap = stepVelocities.size();
        std::size_t i = 0;
        for (const int s : stepVelocities)
        {
            spec.steps.steps[i++].velocity = s;
        }
        spec.steps.velocity = v;
        spec.steps.mix = m;
        spec.length = std::size_t{4} * 6000;
        std::string out;
        for (const auto& e : onsOf(render(spec, script)))
        {
            out += (out.empty() ? "" : ", ") + std::to_string(e.event.velocity);
        }
        return out;
    };
    const auto oneKey = holdKeys({48}, 0, 17999, 64);
    std::cout << "| Step+Key, key 64, steps 127, 64, 32 |";
    for (const auto m : {VelocityMix::product, VelocityMix::mean, VelocityMix::minimum})
    {
        std::cout << ' ' << play(VelocityMode::stepKey, m, oneKey, {127, 64, 32}) << " |";
    }
    const std::vector<ScriptKey> twoKeys{press(0, 48, 100), press(100, 52, 50), lift(17999, 48), lift(17999, 52)};
    std::cout << "\n| Step+Hold, keys 100 then 50, steps 127, 64, 32 |";
    for (const auto m : {VelocityMix::product, VelocityMix::mean, VelocityMix::minimum})
    {
        std::cout << ' ' << play(VelocityMode::stepHold, m, twoKeys, {127, 64, 32}) << " |";
    }
    std::cout << "\n| The demo's second preset: Step+Key, every step 127, keys 30, 64, 100 |";
    const std::vector<ScriptKey> chord{
        press(0, 48, 30), press(0, 52, 64), press(0, 55, 100), lift(17999, 48), lift(17999, 52), lift(17999, 55),
    };
    for (const auto m : {VelocityMix::product, VelocityMix::mean, VelocityMix::minimum})
    {
        std::cout << ' ' << play(VelocityMode::stepKey, m, chord, {127, 127, 127}) << " |";
    }
    std::cout << '\n';

    std::cout << "\n### Hold: the newest key held, or the last pressed\n\n"
                 "| Keys | newest held | last pressed |\n|---|---:|---:|\n";
    const auto hold = [](HoldVelocity h, const std::vector<ScriptKey>& s)
    {
        Spec spec;
        spec.audio = false;
        spec.length = 12000;
        spec.steps.velocity = VelocityMode::hold;
        spec.steps.holdVelocity = h;
        const auto o = onsOf(render(spec, s));
        return o.size() > 1 ? o[1].event.velocity : -1;
    };
    const std::vector<std::pair<std::string, std::vector<ScriptKey>>> cases{
        {"C3 at 100, then E3 at 40, both held", {press(0, 48, 100), press(1000, 52, 40), lift(11999, 48)}},
        {
            "C3 at 100, then E3 at 40 released before the step",
            {press(0, 48, 100), press(1000, 52, 40), lift(2000, 52), lift(11999, 48)},
        },
        {
            "C3 at 100 and E3 at 40 held, C3 pressed again at 70",
            {press(0, 48, 100), press(1000, 52, 40), lift(2000, 48), press(3000, 48, 70), lift(11999, 48)},
        },
    };
    for (const auto& [name, s] : cases)
    {
        auto sorted = s;
        std::ranges::stable_sort(sorted, {}, &ScriptKey::at);
        std::cout << "| " << name << " | " << hold(HoldVelocity::newestHeld, sorted) << " | "
                  << hold(HoldVelocity::lastPressed, sorted) << " |\n";
    }
}

// --- 2. Rests ------------------------------------------------------------------------------------

/// The pattern alone: the first key of each of `n` steps (-1 a rest), each
/// step reading the Wrap-counted step's velocity.
std::vector<int> simulate(ArpMode mode, std::size_t octaves, std::size_t wrap, const std::vector<int>& keys,
                          const std::array<bool, 16>& rests, Rest rule, std::size_t n)
{
    seq::HeldNotes held;
    for (const int k : keys)
    {
        held.press(k, 100);
    }
    seq::Pattern pattern{1};
    pattern.reset();
    seq::PatternSettings ps;
    ps.mode = mode;
    ps.octaves = octaves;
    ps.wrap = wrap;
    StepCounter counter;
    counter.start();
    seq::StepNotes notes;
    std::vector<int> out;
    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i)
    {
        const auto idx = counter.advance(StepIndex::wrapCount, wrap);
        if (rests[idx])
        {
            if (rule == Rest::consume)
            {
                pattern.next(held, ps, notes);
            }
            out.push_back(-1);
            continue;
        }
        pattern.next(held, ps, notes);
        out.push_back(notes.count == 0 ? -1 : notes.notes[0].key);
    }
    return out;
}

std::size_t periodOf(const std::vector<int>& x, std::size_t skip)
{
    const std::size_t n = x.size();
    for (std::size_t p = 1; p < (n - skip) / 2; ++p)
    {
        bool ok = true;
        for (std::size_t i = skip; i + p < n && ok; ++i)
        {
            ok = x[i] == x[i + p];
        }
        if (ok)
        {
            return p;
        }
    }
    return n;
}

void restSection()
{
    std::cout << "\n## 2. Rests\n\n### Up over C3 E3 G3, Velocity Step, step 2 a rest\n\n"
                 "| Rule | steps 1–8 |\n|---|---|\n";
    std::array<bool, 16> rests{};
    rests[1] = true;
    for (const auto rule : {Rest::consume, Rest::keep})
    {
        const auto x = simulate(ArpMode::up, 1, 0, {48, 52, 55}, rests, rule, 8);
        std::string line;
        for (const int k : x)
        {
            line += (line.empty() ? "" : " ") + noteName(k);
        }
        std::cout << "| " << (rule == Rest::consume ? "consumed" : "kept") << " | " << line << " |\n";
    }
    std::cout << "\n### A rest every third step at Wrap 12 (steps 3, 6, 9, 12), Up over C3 E3 G3\n\n"
                 "| Rule | steps 1–12 | G3 plays |\n|---|---|---:|\n";
    std::array<bool, 16> thirds{};
    for (const std::size_t i : {2U, 5U, 8U, 11U})
    {
        thirds[i] = true;
    }
    for (const auto rule : {Rest::consume, Rest::keep})
    {
        const auto x = simulate(ArpMode::up, 1, 12, {48, 52, 55}, thirds, rule, 48);
        std::string line;
        for (std::size_t i = 0; i < 12; ++i)
        {
            line += (line.empty() ? "" : " ") + noteName(x[i]);
        }
        const auto g = std::ranges::count(x, 55);
        std::cout << "| " << (rule == Rest::consume ? "consumed" : "kept") << " | " << line << " | " << g
                  << " times in 48 steps |\n";
    }

    std::cout << "\n### Over 4000 random patterns\n\n"
                 "Up, Down, Up/Down, Up/Down2, Down/Up and Ordered; 2–6 keys in C2–C6; Octave 1–2; Wrap 0–16; each "
                 "step a rest with probability 1/4. Over 512 steps: a key that plays without the rests (Wrap can cut "
                 "keys out on its own) never heard with them, and the output's period (after the first 64 steps).\n\n"
                 "| Rule | a key never heard | period ≤ 16 | period = Wrap (Wrap ≥ 1) | median period | longest |\n"
                 "|---|---:|---:|---:|---:|---:|\n";
    for (const auto rule : {Rest::consume, Rest::keep})
    {
        dsp::Random random{0x51EB};
        std::size_t unheard = 0;
        std::size_t short16 = 0;
        std::size_t isWrap = 0;
        std::size_t wrapped = 0;
        std::vector<std::size_t> periods;
        constexpr std::size_t total = 4000;
        for (std::size_t c = 0; c < total; ++c)
        {
            static constexpr std::array modes{
                ArpMode::up, ArpMode::down, ArpMode::upDown, ArpMode::upDown2, ArpMode::downUp, ArpMode::ordered,
            };
            const auto mode = modes[random.nextUint32() % modes.size()];
            const std::size_t count = 2 + (random.nextUint32() % 5);
            std::vector<int> keys;
            while (keys.size() < count)
            {
                const int k = 36 + static_cast<int>(random.nextUint32() % 49);
                if (std::ranges::find(keys, k) == keys.end())
                {
                    keys.push_back(k);
                }
            }
            const std::size_t octaves = 1 + (random.nextUint32() % 2);
            const std::size_t wrap = random.nextUint32() % 17;
            std::array<bool, 16> r{};
            for (auto& x : r)
            {
                x = (random.nextUint32() % 4) == 0;
            }
            r[0] = false;
            const auto x = simulate(mode, octaves, wrap, keys, r, rule, 512);
            const auto plain = simulate(mode, octaves, wrap, keys, {}, rule, 512);
            bool missing = false;
            for (const int k : keys)
            {
                // A key Wrap lets play that the rests silence.
                if (std::ranges::find(plain, k) != plain.end() && std::ranges::find(x, k) == x.end())
                {
                    missing = true;
                }
            }
            unheard += missing ? 1 : 0;
            const auto p = periodOf(x, 64);
            periods.push_back(p);
            short16 += p <= 16 ? 1 : 0;
            if (wrap != 0)
            {
                ++wrapped;
                isWrap += (wrap % p == 0) ? 1U : 0U;
            }
        }
        std::ranges::sort(periods);
        std::cout << "| " << (rule == Rest::consume ? "consumed" : "kept") << " | "
                  << fixed(100.0 * static_cast<double>(unheard) / total, 1) << "% | "
                  << fixed(100.0 * static_cast<double>(short16) / total, 1) << "% | "
                  << fixed(100.0 * static_cast<double>(isWrap) / static_cast<double>(wrapped), 1) << "% | "
                  << periods[total / 2] << " | " << (periods.back() >= 512 ? "> 224" : std::to_string(periods.back()))
                  << " |\n";
    }
}

// --- 3. Ties -------------------------------------------------------------------------------------

std::string_view tieName(Tie t)
{
    switch (t)
    {
    case Tie::legato:
        return "legato (on, then off; a tied key continues)";
    case Tie::legatoNoMerge:
        return "legato without the merge (break)";
    case Tie::overlapStep:
        return "on to the next step's gate end";
    }
    return "?";
}

std::string eventText(const Timed& e)
{
    return std::string{e.event.kind == dsp::VoiceEventKind::noteOn ? "on " : "off "} + noteName(e.event.value);
}

/// Step mode over one key, 1/8 at 120 BPM (12000 samples), Wrap 2 with
/// transposes 0 and `second`; Hold on step 1 unless `held` is false.
Spec tieSpec(int second, bool held, Tie tie)
{
    Spec spec;
    spec.pattern.mode = ArpMode::step;
    spec.pattern.wrap = 2;
    spec.clock.value = dsp::NoteValue::straight(1, 8);
    spec.clock.gate = held ? 0.5 : 1.0;
    spec.steps.steps[1].transpose = second;
    spec.steps.steps[0].hold = held;
    spec.steps.tie = tie;
    spec.length = 48000;
    spec.hostBlock = 512;
    spec.pad = {.wave = dsp::Waveform::sine, .attack = 0.0f, .release = 0.005f};
    return spec;
}

Render renderVoicing(const Spec& spec, const std::vector<ScriptKey>& script, bool monoLegato, float portamento)
{
    // render() with the allocator's Mono Legato and portamento set: rebuild it here.
    auto arp = std::make_unique<StepArp>(spec.seed);
    arp->setPattern(spec.pattern);
    arp->setSteps(spec.steps);
    arp->setClock(spec.clock);
    arp->prepare(spec.sampleRate);
    StepEngine engine{spec.seed, spec.gater, spec.pad, rampSamples(spec)};
    engine.prepare(spec.sampleRate, spec.hostBlock);
    engine.voices().setMonoLegato(monoLegato);
    engine.voices().setPortamento(portamento);
    Render r;
    r.out = Buffer{2, spec.length};
    std::vector<dsp::VoiceEvent> events(4096);
    std::vector<LevelEvent> levels(4096);
    std::size_t next = 0;
    for (std::size_t start = 0; start < spec.length; start += spec.hostBlock)
    {
        const auto n = std::min(spec.hostBlock, spec.length - start);
        std::vector<seq::ArpKey> keys;
        while (next < script.size() && script[next].at < start + n)
        {
            const auto& k = script[next];
            keys.push_back(
                {.offset = static_cast<std::size_t>(k.at - start), .on = k.on, .key = k.key, .velocity = k.velocity});
            ++next;
        }
        std::vector<seq::ArpTempo> tempo;
        if (start == 0)
        {
            tempo.push_back({.offset = 0, .bpm = spec.bpm});
        }
        const auto w = arp->process(n, keys, {.tempo = tempo}, events, levels);
        for (std::size_t i = 0; i < w.notes; ++i)
        {
            r.events.push_back({.at = start + events[i].offset, .event = events[i]});
        }
        engine.process(r.out.block().subBlock(start, n), std::span{events}.first(w.notes),
                       std::span{levels}.first(w.levels));
    }
    return r;
}

void tieSection()
{
    std::cout << "\n## 3. Ties\n\n### The events at the next onset\n\n"
                 "Step, one key (C3), 1/8 at 120 BPM (12000 samples), Gate 50%, transposes 0 and +12 (Wrap 2), Hold "
                 "on step 1.\n\n| Rule | at 6000 (step 1's gate) | at 12000 (step 2) | at 18000 (step 2's gate) |\n"
                 "|---|---|---|---|\n";
    const auto script = holdKeys({48}, 0, 23999);
    for (const auto t : {Tie::legato, Tie::legatoNoMerge, Tie::overlapStep})
    {
        const auto r = render(tieSpec(12, true, t), script);
        std::array<std::string, 3> cells;
        for (const auto& e : r.events)
        {
            for (std::size_t i = 0; i < 3; ++i)
            {
                if (e.at == 6000 + (6000 * i))
                {
                    cells[i] += (cells[i].empty() ? "" : ", ") + eventText(e);
                }
            }
        }
        std::cout << "| " << tieName(t) << " |";
        for (auto const& c : cells)
        {
            std::cout << ' ' << (c.empty() ? "nothing" : c) << " |";
        }
        std::cout << '\n';
    }

    std::cout << "\n### Through the allocator: C3 to C4 at step 2\n\n"
                 "A sine on A1 with Retrig on (a new note restarts its phase), attack 0, release 5 ms; the click at "
                 "12000 (energy above 1 kHz re a unit step).\n\n"
                 "| Step 1 | Mono Legato, Portamento 50 ms: click | Mono Legato, no portamento: click | poly: click |\n"
                 "|---|---:|---:|---:|\n";
    const std::vector<std::size_t> at12{12000};
    const std::vector<std::pair<std::string, Spec>> rows{
        {"Gate 100%, no Hold (a retrigger)", tieSpec(12, false, Tie::legato)},
        {"Hold, legato", tieSpec(12, true, Tie::legato)},
        {"Hold, on to the next gate end", tieSpec(12, true, Tie::overlapStep)},
    };
    for (const auto& [name, spec] : rows)
    {
        const auto glide = renderVoicing(spec, script, true, 0.05f);
        const auto mono = renderVoicing(spec, script, true, 0.0f);
        const auto poly = renderVoicing(spec, script, false, 0.0f);
        std::cout << "| " << name << " | " << dbText(clickDb(glide.out, at12)) << " | "
                  << dbText(clickDb(mono.out, at12)) << " | " << dbText(clickDb(poly.out, at12)) << " |\n";
    }

    std::cout << "\n### A tied key played again (transposes 0 and 0)\n\n"
                 "Step 2's level (12500–17500) re step 1's (500–5500); and whether the render is the key itself "
                 "held from 0 to 18000, the arpeggiator off.\n\n"
                 "| Rule | poly: step 2 | Mono Legato: step 2 | poly: one held note, to the bit |\n"
                 "|---|---:|---:|---|\n";
    for (const auto t : {Tie::legato, Tie::legatoNoMerge, Tie::overlapStep})
    {
        const auto spec = tieSpec(0, true, t);
        const auto poly = renderVoicing(spec, script, false, 0.0f);
        const auto mono = renderVoicing(spec, script, true, 0.0f);
        auto direct = spec;
        direct.steps.enabled = false;
        const auto held = render(direct, {press(0, 48, 100), lift(18000, 48)});
        std::cout << "| " << tieName(t) << " | " << dbText(toDb(rms(poly.out, 12500, 17500) / rms(poly.out, 500, 5500)))
                  << " | " << dbText(toDb(rms(mono.out, 12500, 17500) / rms(mono.out, 500, 5500))) << " | "
                  << (bitIdentical(poly.out, held.out) ? "yes" : "no") << " |\n";
    }
    {
        const auto spec = tieSpec(0, false, Tie::legato);
        const auto poly = renderVoicing(spec, script, false, 0.0f);
        std::cout << "| (Gate 100%, no Hold: a retrigger) | "
                  << dbText(toDb(rms(poly.out, 12500, 17500) / rms(poly.out, 500, 5500))) << " | – | – |\n";
    }

    std::cout << "\n### Into a rest, and chains\n\n"
                 "Step at 1/16 (6000 samples), Gate 50%. Each note as on–off in samples.\n\n"
                 "| Steps | ends at the rest | at the rest's gate | across the rest |\n|---|---|---|---|\n";
    struct Pattern
    {
        std::string name;
        std::vector<Step> steps;
    };
    const std::vector<Pattern> patterns{
        {
            .name = "Hold 1, 2 \"-\", 3 +7",
            .steps =
                {
                    {.transpose = 0, .velocity = 127, .hold = true},
                    {.transpose = 0, .velocity = 0, .hold = false},
                    {.transpose = 7, .velocity = 127, .hold = false},
                },
        },
        {
            .name = "Hold 1–3, all 0 (a chain)",
            .steps =
                {
                    {.transpose = 0, .velocity = 127, .hold = true},
                    {.transpose = 0, .velocity = 127, .hold = true},
                    {.transpose = 0, .velocity = 127, .hold = true},
                    {.transpose = 0, .velocity = 127, .hold = false},
                },
        },
        {
            .name = "Hold 1–3, 0 +7 +12 +7",
            .steps =
                {
                    {.transpose = 0, .velocity = 127, .hold = true},
                    {.transpose = 7, .velocity = 127, .hold = true},
                    {.transpose = 12, .velocity = 127, .hold = true},
                    {.transpose = 7, .velocity = 127, .hold = false},
                },
        },
        {
            .name = "Hold 2, 3 \"-\" held, 4 +5",
            .steps =
                {
                    {.transpose = 0, .velocity = 127, .hold = false},
                    {.transpose = 0, .velocity = 127, .hold = true},
                    {.transpose = 0, .velocity = 0, .hold = true},
                    {.transpose = 5, .velocity = 127, .hold = false},
                },
        },
    };
    for (const auto& p : patterns)
    {
        std::cout << "| " << p.name << " |";
        for (const auto rule : {TieIntoRest::endAtRest, TieIntoRest::restGate, TieIntoRest::throughRest})
        {
            Spec spec;
            spec.audio = false;
            spec.pattern.mode = ArpMode::step;
            spec.pattern.wrap = p.steps.size();
            spec.length = 30000;
            for (std::size_t i = 0; i < p.steps.size(); ++i)
            {
                spec.steps.steps[i] = p.steps[i];
            }
            spec.steps.intoRest = rule;
            std::string cell;
            for (const auto& n : notesOf(render(spec, holdKeys({48}, 0, (6000 * p.steps.size()) - 1)).events))
            {
                cell += (cell.empty() ? "" : ", ") + noteName(n.key) + " " + std::to_string(n.on) + "–" +
                        std::to_string(n.off);
            }
            std::cout << ' ' << cell << " |";
        }
        std::cout << '\n';
    }

    std::cout << "\n### Where holds apply: Hold on step 1, one key, Gate 50%\n\n"
                 "| Mode, Velocity | wherever the sequencer is used | always | the step modes only | the Step velocity "
                 "modes only |\n|---|---|---|---|---|\n";
    for (const auto& [mode, v, name] : std::vector<std::tuple<ArpMode, VelocityMode, std::string>>{
             {ArpMode::up, VelocityMode::key, "Up, Key"},
             {ArpMode::up, VelocityMode::step, "Up, Step"},
             {ArpMode::step, VelocityMode::key, "Step, Key"},
         })
    {
        std::cout << "| " << name << " |";
        for (const auto use : {StepUse::whenUsed, StepUse::always, StepUse::stepModesOnly, StepUse::velocityModesOnly})
        {
            Spec spec;
            spec.audio = false;
            spec.pattern.mode = mode;
            spec.pattern.wrap = 2;
            spec.steps.velocity = v;
            spec.steps.use = use;
            spec.steps.steps[0].hold = true;
            spec.length = 12000;
            const auto n = notesOf(render(spec, holdKeys({48}, 0, 11999)).events);
            std::cout << ' ' << (!n.empty() && n[0].off >= 6000 ? "tied" : "not tied") << " |";
        }
        std::cout << '\n';
    }
}

// --- 4. The step a clock step reads --------------------------------------------------------------

void indexSection()
{
    std::cout << "\n## 4. The step a clock step reads\n\n"
                 "| Case | the Wrap count | modulo 16 |\n|---|---|---|\n";
    // Step, Wrap 5: does each note's velocity come from its transpose's step?
    std::array<std::size_t, 2> mismatches{};
    std::array<std::string, 2> holds;
    std::array<std::size_t, 2> periods{};
    std::size_t c = 0;
    for (const auto rule : {StepIndex::wrapCount, StepIndex::sixteen})
    {
        Spec spec;
        spec.audio = false;
        spec.pattern.mode = ArpMode::step;
        spec.pattern.wrap = 5;
        spec.steps.index = rule;
        spec.steps.velocity = VelocityMode::step;
        for (std::size_t i = 0; i < seq::stepCount; ++i)
        {
            spec.steps.steps[i].transpose = static_cast<int>(i);
            spec.steps.steps[i].velocity = 10 + static_cast<int>(i);
        }
        spec.length = std::size_t{64} * 6000;
        for (const auto& e : onsOf(render(spec, holdKeys({48}, 0, spec.length - 1))))
        {
            mismatches[c] += (e.event.velocity - 10) != (e.event.value - 48) ? 1 : 0;
        }
        // Up, Step+Key, Wrap 8, holds on 4 and 8 (the demo's second preset; steps 9-16 left off).
        Spec up;
        up.audio = false;
        up.pattern.wrap = 8;
        up.steps.index = rule;
        up.steps.velocity = VelocityMode::stepKey;
        up.steps.steps[3].hold = true;
        up.steps.steps[7].hold = true;
        up.length = std::size_t{32} * 6000;
        struct Log final : StepLog
        {
            std::vector<StepRecord> steps;
            void stepPlayed(const StepRecord& r) override
            {
                steps.push_back(r);
            }
        };
        StepArp arp{7};
        Log log;
        arp.setLog(&log);
        arp.setPattern(up.pattern);
        arp.setSteps(up.steps);
        arp.setClock(up.clock);
        arp.prepare(rate);
        std::vector<dsp::VoiceEvent> out(4096);
        std::vector<LevelEvent> lv(4096);
        const std::array<seq::ArpKey, 2> keys{
            seq::ArpKey{.offset = 0, .on = true, .key = 48, .velocity = 100},
            seq::ArpKey{.offset = 0, .on = true, .key = 52, .velocity = 100},
        };
        const std::array<seq::ArpTempo, 1> tempo{seq::ArpTempo{.offset = 0, .bpm = 120.0}};
        arp.process(up.length, keys, {.tempo = tempo}, out, lv);
        std::vector<int> row;
        for (const auto& s : log.steps)
        {
            row.push_back(s.tied ? 1 : 0);
            if (s.tied)
            {
                holds[c] += (holds[c].empty() ? "" : ", ") + std::to_string(s.k + 1);
            }
        }
        periods[c] = periodOf(row, 0);
        ++c;
    }
    std::cout << "| Step, Wrap 5, 64 steps: a note's velocity from another step than its transpose | " << mismatches[0]
              << " | " << mismatches[1] << " |\n";
    std::cout << "| Up, Step+Key, Wrap 8, Hold on 4 and 8 (the second preset): steps tied in 32 | " << holds[0] << " | "
              << holds[1] << " |\n";
    std::cout << "| ... the tie pattern's period | " << periods[0] << " steps | " << periods[1] << " steps |\n";
}

// --- 5. Step Velocity's shape --------------------------------------------------------------------

std::string_view shapeName(Shape s)
{
    switch (s)
    {
    case Shape::gate:
        return "a gate (the step's Gate; Hold to the next onset)";
    case Shape::steps:
        return "the whole step";
    case Shape::stepsRestHolds:
        return "the whole step, \"-\" keeps the last";
    }
    return "?";
}

Spec gaterSpec(Shape shape)
{
    Spec spec;
    spec.steps.enabled = false;
    spec.gater = true;
    spec.steps.shape = shape;
    spec.clock.value = dsp::NoteValue::straight(1, 8);
    spec.pattern.wrap = 4;
    spec.steps.steps[0].velocity = 100;
    spec.steps.steps[1].velocity = 0;
    spec.steps.steps[2].velocity = 50;
    spec.steps.steps[3] = {.transpose = 0, .velocity = 100, .hold = true};
    spec.pad = {.wave = dsp::Waveform::sine, .attack = 0.0f, .release = 0.005f};
    spec.length = 48000;
    return spec;
}

void shapeSection()
{
    std::cout
        << "\n## 5. Step Velocity's shape, through dsp::Voice\n\n"
           "The arpeggiator off; Step Vlcty to Mix AB at +10, both Mix knobs at 0 (the manual's gater); a sine at "
           "A3 held; 1/8 at 120 BPM, Gate 50%; steps 100, \"-\", 50, 100 with Hold (Wrap 4). Each half step's "
           "level, in velocity units (127 × the gain), from its RMS re the ungated note's.\n\n"
           "| Shape | 1a | 1b | 2a | 2b | 3a | 3b | 4a | 4b |\n|---|---:|---:|---:|---:|---:|---:|---:|---:|\n";
    const auto script = holdKeys({57}, 0, 47999);
    auto ungated = gaterSpec(Shape::steps);
    ungated.gater = false;
    const auto reference = render(ungated, script);
    const double full = rms(reference.out, 1000, 5000);
    for (const auto shape : {Shape::gate, Shape::steps, Shape::stepsRestHolds})
    {
        const auto r = render(gaterSpec(shape), script);
        std::cout << "| " << shapeName(shape) << " |";
        for (std::size_t h = 0; h < 8; ++h)
        {
            const std::size_t from = (h * 6000) + 1000;
            std::cout << ' ' << fixed(127.0 * rms(r.out, from, from + 4000) / full, 1) << " |";
        }
        std::cout << '\n';
    }

    std::cout << "\n### What the 16 Hold buttons can do to the signal\n\n"
                 "256 random Hold patterns over 16 steps, every velocity 127: how many different signals they make.\n\n"
                 "| Shape | different signals (of 256) |\n|---|---:|\n";
    for (const auto shape : {Shape::gate, Shape::steps, Shape::stepsRestHolds})
    {
        dsp::Random random{0xC0FFEE};
        std::set<std::vector<std::pair<std::uint64_t, float>>> signals;
        for (int i = 0; i < 256; ++i)
        {
            Spec spec;
            spec.audio = false;
            spec.steps.enabled = false;
            spec.steps.shape = shape;
            const auto bits = random.nextUint32();
            for (std::size_t s = 0; s < 16; ++s)
            {
                spec.steps.steps[s].hold = ((bits >> s) & 1U) != 0;
            }
            spec.length = std::size_t{16} * 6000;
            std::vector<std::pair<std::uint64_t, float>> sig;
            for (const auto& l : render(spec, holdKeys({48}, 0, spec.length - 1)).levels)
            {
                sig.emplace_back(l.at, l.level);
            }
            signals.insert(sig);
        }
        std::cout << "| " << shapeName(shape) << " | " << signals.size() << " |\n";
    }
}

// --- 6. Edges --------------------------------------------------------------------------------------

void edgeSection()
{
    std::cout << "\n## 6. Step Velocity's edges\n\n### The click of each edge\n\n"
                 "The gater (as above), every step 127 with Gate 50% at 1/8, 120 BPM: an edge every 6000 samples "
                 "(0 → 1 and 1 → 0). The click averaged over 8 edges from 12000 on, filters.md's measure.\n\n"
                 "| Edges | sine 110 Hz | sine 440 Hz | 90% reached after |\n|---|---:|---:|---:|\n";
    std::vector<std::size_t> edges;
    for (std::size_t i = 2; i < 10; ++i)
    {
        edges.push_back(i * 6000);
    }
    for (const double ms : {0.0, 1.0, 2.0, 5.0})
    {
        std::cout << "| " << (ms <= 0.0 ? std::string{"hard"} : fixed(ms, 0) + " ms ramp") << " |";
        for (const int key : {45, 69})
        {
            auto spec = gaterSpec(Shape::gate);
            for (auto& s : spec.steps.steps)
            {
                s = {};
            }
            spec.rampMs = ms;
            spec.length = 72000;
            const auto r = render(spec, holdKeys({key}, 0, 71999));
            std::cout << ' ' << dbText(clickDb(r.out, edges)) << " |";
        }
        std::cout << ' ' << (ms <= 0.0 ? std::string{"0"} : fixed(0.9 * ms, 1) + " ms") << " |\n";
    }

    std::cout << "\n### A ramp on a short gate\n\n"
                 "Every step 127, Gate 50%, a sine at A3: the notes' energy re the hard gate's. A ramp reaches the "
                 "full level whenever the gate is at least as long as the ramp.\n\n"
                 "| Time | gate length | 1 ms | 2 ms | 5 ms |\n|---|---:|---:|---:|---:|\n";
    for (const auto& [name, value, bpm] : std::vector<std::tuple<std::string, dsp::NoteValue, double>>{
             {"1/16 at 120 BPM", dsp::NoteValue::straight(1, 16), 120.0},
             {"1/32 at 174 BPM", dsp::NoteValue::straight(1, 32), 174.0},
             {"1/64 at 174 BPM", dsp::NoteValue::straight(1, 64), 174.0},
         })
    {
        auto spec = gaterSpec(Shape::gate);
        for (auto& s : spec.steps.steps)
        {
            s = {};
        }
        spec.clock.value = value;
        spec.bpm = bpm;
        spec.length = 48000;
        const double stepMs = 60000.0 * value.quarterNotes().toDouble() / bpm;
        const auto hard = render(spec, holdKeys({57}, 0, 47999));
        const double e0 = rms(hard.out, 9600, 38400);
        std::cout << "| " << name << " | " << fixed(stepMs / 2.0, 1) << " ms |";
        for (const double ms : {1.0, 2.0, 5.0})
        {
            spec.rampMs = ms;
            const auto r = render(spec, holdKeys({57}, 0, 47999));
            std::cout << ' ' << dbText(toDb(rms(r.out, 9600, 38400) / e0)) << " |";
        }
        std::cout << '\n';
    }
}

// --- 7. The clock with the arpeggiator off -------------------------------------------------------

std::string_view clockName(SourceClock c, Stopped s)
{
    switch (c)
    {
    case SourceClock::sequence:
        return s == Stopped::zero ? "the sequence, 0 when stopped" : "the sequence, the last value when stopped";
    case SourceClock::runOn:
        return "the sequence, running on";
    case SourceClock::everyNote:
        return "restarted at every key";
    case SourceClock::free:
        return "free from reset";
    }
    return "?";
}

void clockSection()
{
    const std::vector<std::pair<SourceClock, Stopped>> rules{
        {SourceClock::sequence, Stopped::zero}, {SourceClock::sequence, Stopped::hold},
        {SourceClock::runOn, Stopped::zero},    {SourceClock::everyNote, Stopped::zero},
        {SourceClock::free, Stopped::zero},
    };

    std::cout << "\n## 7. What clocks Step Velocity, the arpeggiator off\n\n### A release tail\n\n"
                 "The gater, every step 127 at 1/16, Gate 50%; a sine at A3 with a 0.5 s release; the key released in "
                 "step 3's gate (15000) or after it (16500). The tail's level over 0.25 s after the release, re the "
                 "ungated tail's.\n\n"
                 "| Clock | released in the gate | after the gate | the tail gated |\n|---|---:|---:|---|\n";
    for (const auto& [c, s] : rules)
    {
        std::cout << "| " << clockName(c, s) << " |";
        bool gated = false;
        for (const std::uint64_t up : {15000U, 16500U})
        {
            Spec spec;
            spec.steps.enabled = false;
            spec.gater = true;
            spec.steps.sourceClock = c;
            spec.steps.stopped = s;
            spec.pad = {.wave = dsp::Waveform::sine, .attack = 0.0f, .release = 0.5f};
            spec.length = 48000;
            const auto script = holdKeys({57}, 0, up);
            const auto r = render(spec, script);
            auto open = spec;
            open.gater = false;
            const auto u = render(open, script);
            const auto from = static_cast<std::size_t>(up) + 200;
            std::cout << ' ' << dbText(toDb(rms(r.out, from, from + 12000) / rms(u.out, from, from + 12000))) << " |";
            // Gated: the level within the tail moves step by step.
            double lo = 1e9;
            double hi = 0.0;
            for (std::size_t i = from + 1000; i + 1000 < from + 12000; i += 3000)
            {
                const double x = rms(r.out, i, i + 1000) / rms(u.out, i, i + 1000);
                lo = std::min(lo, x);
                hi = std::max(hi, x);
            }
            gated = gated || (hi > 0.5 && lo < 0.1);
        }
        std::cout << ' ' << (gated ? "yes" : "no") << " |\n";
    }

    std::cout
        << "\n### A loose chord, and legato playing off the grid\n\n"
           "1/16 at 120 BPM (6000 samples), the shape \"the whole step\", steps alternating 127 and 1. A loose "
           "chord: C3, E3 and G3 pressed 2 ms (96 samples) apart; step 2's onset. Legato: 16 keys an eighth apart "
           "(12000) with ±30 ms of random timing, each held 20 ms into the next; the clock's starts, and the "
           "steps cut short (shorter than 90% of a step) while keys are held.\n\n"
           "| Clock | chord: starts | chord: step 2 at | legato: starts | legato: steps cut short |\n"
           "|---|---:|---:|---:|---:|\n";
    for (const auto& [c, s] : rules)
    {
        if (s == Stopped::hold)
        {
            continue;
        }
        const auto run = [&](const std::vector<ScriptKey>& script, std::size_t length)
        {
            Spec spec;
            spec.audio = false;
            spec.steps.enabled = false;
            spec.steps.sourceClock = c;
            spec.steps.shape = Shape::steps;
            spec.length = length;
            for (std::size_t i = 0; i < 16; ++i)
            {
                spec.steps.steps[i].velocity = (i % 2) == 0 ? 127 : 1;
            }
            return render(spec, script);
        };
        const std::vector<ScriptKey> chord{
            press(0, 48), press(96, 52), press(192, 55), lift(30000, 48), lift(30000, 52), lift(30000, 55),
        };
        const auto cr = run(chord, 30000);
        std::uint64_t second = 0;
        for (const auto& l : cr.levels)
        {
            if (l.at > 0 && l.level < 0.5f && second == 0)
            {
                second = l.at;
            }
        }
        dsp::Random random{99};
        std::vector<ScriptKey> legato;
        std::vector<std::uint64_t> pressAt;
        for (std::size_t i = 0; i < 16; ++i)
        {
            const auto jitter = static_cast<std::int64_t>(random.nextUint32() % 2881) - 1440;
            pressAt.push_back(static_cast<std::uint64_t>(static_cast<std::int64_t>(5000 + (i * 12000)) + jitter));
        }
        const std::uint64_t lastUp = pressAt[15] + 12000;
        for (std::size_t i = 0; i < 16; ++i)
        {
            legato.push_back(press(pressAt[i], 48 + static_cast<int>(i)));
            legato.push_back(lift(i + 1 < 16 ? pressAt[i + 1] + 960 : lastUp, 48 + static_cast<int>(i)));
        }
        std::ranges::stable_sort(legato, {}, &ScriptKey::at);
        const auto lr = run(legato, 210000);
        std::size_t cut = 0;
        for (std::size_t i = 1; i < lr.levels.size(); ++i)
        {
            if (lr.levels[i].at < lastUp && lr.levels[i - 1].at >= pressAt[0])
            {
                cut += lr.levels[i].at - lr.levels[i - 1].at < 5400 ? 1U : 0U;
            }
        }
        std::cout << "| " << clockName(c, s) << " | " << cr.sourceStarts << " | " << second << " | " << lr.sourceStarts
                  << " | " << cut << " |\n";
    }

    std::cout
        << "\n### A free clock's first gate\n\n"
           "1000 presses at random samples, Gate 50%, 1/16 at 120 BPM, every step 127: how long after the press "
           "the gate first opens.\n\n| Clock | at the press | median wait | longest wait |\n|---|---:|---:|---:|\n";
    for (const auto c : {SourceClock::sequence, SourceClock::free})
    {
        dsp::Random random{1234};
        std::vector<std::uint64_t> waits;
        std::size_t atPress = 0;
        for (int i = 0; i < 1000; ++i)
        {
            const std::uint64_t t = 1 + (random.nextUint32() % 60000);
            Spec spec;
            spec.audio = false;
            spec.steps.enabled = false;
            spec.steps.sourceClock = c;
            spec.length = static_cast<std::size_t>(t) + 12000;
            std::uint64_t open = std::numeric_limits<std::uint64_t>::max();
            const auto r = render(spec, holdKeys({48}, t, t + 11000));
            float before = 0.0f;
            for (const auto& l : r.levels)
            {
                if (l.at < t)
                {
                    before = l.level;
                }
            }
            if (before > 0.0f)
            {
                open = t;
            }
            for (const auto& l : r.levels)
            {
                if (l.at >= t && l.level > 0.0f && open == std::numeric_limits<std::uint64_t>::max())
                {
                    open = l.at;
                }
            }
            waits.push_back(open - t);
            atPress += open == t ? 1 : 0;
        }
        std::ranges::sort(waits);
        std::cout << "| " << clockName(c, Stopped::zero) << " | " << atPress / 10 << "." << atPress % 10 << "% | "
                  << fixed(static_cast<double>(waits[500]) / 48.0, 1) << " ms | "
                  << fixed(static_cast<double>(waits.back()) / 48.0, 1) << " ms |\n";
    }

    std::cout << "\n### With the arpeggiator on: Step Velocity's edges and the notes'\n\n"
                 "Up over the busy script (a changing chord, two gaps), Gate 60%, Swing 80, a tempo step; every "
                 "step a different velocity. The share of Step Velocity's changes while keys are held that fall on a "
                 "note's onset or end.\n\n| Clock | on a note's edge |\n|---|---:|\n";
    for (const auto& [c, s] : rules)
    {
        if (s == Stopped::hold)
        {
            continue;
        }
        Spec spec;
        spec.audio = false;
        spec.length = 96000;
        spec.steps.sourceClock = c;
        spec.clock.gate = 0.6;
        spec.clock.swing = 80.0;
        spec.tempoAt = 30011;
        spec.tempoTo = 133.0;
        for (std::size_t i = 0; i < 16; ++i)
        {
            spec.steps.steps[i].velocity = 40 + static_cast<int>(5 * i);
        }
        const auto r = render(spec, busyScript());
        std::set<std::uint64_t> noteEdges;
        for (const auto& n : notesOf(r.events))
        {
            noteEdges.insert(n.on);
            noteEdges.insert(n.off);
        }
        std::size_t on = 0;
        std::size_t all = 0;
        for (const auto& l : r.levels)
        {
            if (l.at < 52000 || (l.at >= 60000 && l.at < 90000))
            {
                ++all;
                on += noteEdges.contains(l.at) ? 1U : 0U;
            }
        }
        std::cout << "| " << clockName(c, s) << " | "
                  << fixed(100.0 * static_cast<double>(on) / static_cast<double>(all), 1) << "% (" << on << " of "
                  << all << ") |\n";
    }
}

// --- 8. Renders ----------------------------------------------------------------------------------

void renderSection()
{
    std::cout << "\n## 8. Renders\n\n";
    // Every rule, through audio, at host blocks 1, 37 and 4096.
    std::size_t settings = 0;
    std::size_t same = 0;
    std::size_t allocations = 0;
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
    std::vector<std::pair<ArpMode, StepSettings>> cases;
    for (const auto tie : {Tie::legato, Tie::legatoNoMerge, Tie::overlapStep})
    {
        for (const auto into : {TieIntoRest::endAtRest, TieIntoRest::restGate, TieIntoRest::throughRest})
        {
            for (const auto rest : {Rest::consume, Rest::keep})
            {
                for (const auto index : {StepIndex::wrapCount, StepIndex::sixteen})
                {
                    auto s = base;
                    s.tie = tie;
                    s.intoRest = into;
                    s.rest = rest;
                    s.index = index;
                    for (const auto mode : {ArpMode::upDown, ArpMode::random, ArpMode::step, ArpMode::chord})
                    {
                        cases.emplace_back(mode, s);
                    }
                }
            }
        }
    }
    for (const auto c : {SourceClock::sequence, SourceClock::runOn, SourceClock::everyNote, SourceClock::free})
    {
        for (const auto shape : {Shape::gate, Shape::steps, Shape::stepsRestHolds})
        {
            for (const auto stopped : {Stopped::zero, Stopped::hold})
            {
                for (const bool on : {false, true})
                {
                    auto s = base;
                    s.enabled = on;
                    s.sourceClock = c;
                    s.shape = shape;
                    s.stopped = stopped;
                    cases.emplace_back(ArpMode::up, s);
                }
            }
        }
    }
    for (const auto& [mode, s] : cases)
    {
        Spec spec;
        spec.pattern.mode = mode;
        spec.pattern.wrap = 7;
        spec.pattern.octaves = 2;
        spec.steps = s;
        spec.gater = true;
        spec.rampMs = 2.0;
        spec.clock.gate = 0.7;
        spec.clock.swing = 120.0;
        spec.tempoAt = 17777;
        spec.tempoTo = 141.0;
        spec.length = 96000;
        spec.hostBlock = 4096;
        const auto reference = render(spec, busyScript());
        allocations += reference.allocations;
        bool ok = true;
        for (const std::size_t block : {std::size_t{1}, std::size_t{37}})
        {
            spec.hostBlock = block;
            const auto r = render(spec, busyScript());
            allocations += r.allocations;
            ok = ok && sameEvents(r.events, reference.events) && sameLevels(r.levels, reference.levels) &&
                 bitIdentical(r.out, reference.out);
        }
        ++settings;
        same += ok ? 1 : 0;
    }
    std::cout << "- **Host blocks:** " << same << " of " << settings
              << " settings (every rule, with the gater and 2 ms edges) render the same events, Step Velocity values "
                 "and audio to the bit at host blocks of 1, 37 and 4096.\n";
    std::cout << "- **Allocation:** " << allocations << " over those " << (3 * settings) << " renders.\n";

    // Neutral steps against the library.
    std::size_t neutral = 0;
    std::size_t neutralSame = 0;
    for (const auto mode : {
             ArpMode::up,
             ArpMode::down,
             ArpMode::upDown,
             ArpMode::upDown2,
             ArpMode::downUp,
             ArpMode::downUp2,
             ArpMode::random,
             ArpMode::ordered,
             ArpMode::step,
             ArpMode::chord,
         })
    {
        for (const auto use : {StepUse::whenUsed, StepUse::always, StepUse::stepModesOnly, StepUse::velocityModesOnly})
        {
            for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
            {
                Spec spec;
                spec.audio = false;
                spec.pattern.mode = mode;
                spec.pattern.octaves = 2;
                spec.pattern.wrap = 5;
                spec.hostBlock = block;
                spec.clock.gate = 0.8;
                spec.clock.swing = 60.0;
                spec.tempoAt = 41000;
                spec.tempoTo = 97.0;
                spec.length = 96000;
                spec.steps.use = use;
                spec.steps.steps[3].transpose = 7;
                const auto r = render(spec, busyScript());
                ++neutral;
                neutralSame += sameEvents(r.events, libraryEvents(spec, busyScript())) ? 1U : 0U;
            }
        }
    }
    std::cout << "- **Neutral steps** (Velocity Key, no \"-\", no Hold): " << neutralSame << " of " << neutral
              << " renders (10 modes × 4 rules of where steps apply × 3 host blocks) are the library's arpeggiator's "
                 "events to the bit.\n";
}

} // namespace

TEST_CASE("Arp steps: the candidates, measured", "[.][arp-steps-report]")
{
    std::cout << "# M1.6 task 4: the step sequencer, velocity and Step Velocity (stage 1)\n";
    velocitySection();
    restSection();
    tieSection();
    indexSection();
    shapeSection();
    edgeSection();
    clockSection();
    renderSection();
    SUCCEED();
}
