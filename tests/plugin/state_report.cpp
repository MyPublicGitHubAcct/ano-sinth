// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The state outside presets' measurements (M1.9 task 4, stage 1;
// docs/interop/session-state.md), printed as the write-up's tables. Hidden:
// run in relwithdebinfo with
//   build/relwithdebinfo/tests/plugin/brutalis_plugin_tests_artefacts/RelWithDebInfo/brutalis_plugin_tests
//   "[state-report]"

#include "state_candidates.hpp"

#include "earlier_settings.hpp"
#include "plugin_processor.hpp"

#include <anoesis/dsp/modulation/registry.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace st = anoesis::test::state;
namespace mod = anoesis::dsp::modulation;

namespace
{

constexpr int runs = 15;
constexpr int block = 512;

using Clock = std::chrono::steady_clock;

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

std::string db(double v)
{
    return std::isinf(v) ? std::string{"to the bit"} : fixed(v, 1);
}

double median(std::vector<double> v)
{
    std::ranges::sort(v);
    return v[v.size() / 2];
}

template <typename F>
double medianMicroseconds(const F& f)
{
    std::vector<double> t;
    t.reserve(runs);
    for (int i = 0; i < runs; ++i)
    {
        const auto start = Clock::now();
        f();
        t.push_back(std::chrono::duration<double, std::micro>(Clock::now() - start).count());
    }
    return median(t);
}

const char* formatName(st::Format f)
{
    switch (f)
    {
    case st::Format::xmlJuce:
        return "XML, JUCE's numbers";
    case st::Format::xmlExact:
        return "XML, shortest exact numbers";
    case st::Format::valueTree:
        return "ValueTree, binary";
    case st::Format::json:
        return "JSON, JUCE's numbers";
    }
    return "";
}

void prepare(st::StateProcessor& p)
{
    p.setRateAndBufferSizeDetails(st::rate, block);
    p.prepareToPlay(st::rate, block);
}

void touchEverything(st::StateProcessor& p)
{
    st::randomiseRows(p, 11);
    p.setDestination(3, mod::Destination::cutoffAB);
    p.setMiscSource(1, mod::Source::velocity);
    p.setSolo(true);
    p.selectPart(1);
}

std::vector<st::Note> chord(int length)
{
    return {
        st::Note{.key = 48, .start = 0, .length = length}, st::Note{.key = 55, .start = 0, .length = length},
        st::Note{.key = 60, .start = 0, .length = length}, st::Note{.key = 64, .start = 0, .length = length},
        st::Note{.key = 67, .start = 0, .length = length}, st::Note{.key = 72, .start = 0, .length = length},
        st::Note{.key = 76, .start = 0, .length = length}, st::Note{.key = 79, .start = 0, .length = length},
    };
}

void formats()
{
    std::cout << "\n### Table 1: the session state, every row moved (median of " << runs << " runs)\n\n"
              << "| Encoding | Bytes | Encode (µs) | Decode (µs) | Rows not exact | Largest error (ULP) |\n"
              << "|---|---|---|---|---|---|\n";
    for (const auto f : {st::Format::xmlExact, st::Format::xmlJuce, st::Format::valueTree, st::Format::json})
    {
        st::Settings s;
        s.format = f;
        st::StateProcessor p(s, nullptr, 1);
        touchEverything(p);
        const auto snap = p.snapshot();
        juce::MemoryBlock data;
        const double enc = medianMicroseconds([&] { data = st::encode(snap, f); });
        std::optional<st::Snapshot> back;
        const double dec = medianMicroseconds([&] { back = st::decode(data.getData(), data.getSize(), f); });
        const auto b = back.value_or(st::Snapshot{});
        std::size_t inexact = 0;
        std::uint32_t worst = 0;
        for (std::size_t i = 0; i < snap.rows.size() && i < b.rows.size(); ++i)
        {
            const auto x = std::bit_cast<std::int32_t>(snap.rows[i].second);
            const auto y = std::bit_cast<std::int32_t>(b.rows[i].second);
            const auto ulp = static_cast<std::uint32_t>(std::abs(x - y));
            inexact += (ulp != 0) ? 1 : 0;
            worst = std::max(worst, ulp);
        }
        std::cout << "| " << formatName(f) << " | " << data.getSize() << " | " << fixed(enc, 0) << " | "
                  << fixed(dec, 0) << " | " << inexact << " of " << snap.rows.size() << " | " << worst << " |\n";
    }
}

void values()
{
    const auto& rows = brutalis::parameterTable().rows;
    std::size_t offGrid = 0;
    std::string names;
    for (const auto& r : rows)
    {
        const float back = brutalis::rowValueOf(r, brutalis::normalisedOf(r, r.defaultValue));
        if (std::bit_cast<std::uint32_t>(back) != std::bit_cast<std::uint32_t>(r.defaultValue))
        {
            ++offGrid;
            names += (names.empty() ? "" : ", ") + std::string{r.id};
        }
    }
    std::cout << "\n### Table 1b: what a row's entry holds (every row moved, saved, restored into a new instance)\n\n"
              << "| Entry | Rows whose host value differs | Rows whose value differs |\n|---|---|---|\n";
    for (const auto v : {st::Values::hostValue, st::Values::rowUnits})
    {
        st::Settings s;
        s.values = v;
        st::StateProcessor a(s, nullptr, 1);
        st::randomiseRows(a, 11);
        juce::MemoryBlock data;
        a.getStateInformation(data);
        st::StateProcessor b(s, nullptr, 1);
        b.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
        std::size_t host = 0;
        std::size_t value = 0;
        for (std::size_t r = 0; r < rows.size(); ++r)
        {
            const auto same = [](float x, float y)
            {
                return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y);
            };
            host += same(a.parameter(r).getValue(), b.parameter(r).getValue()) ? 0U : 1U;
            value += same(a.parameter(r).value(), b.parameter(r).value()) ? 0U : 1U;
        }
        std::cout << "| " << ((v == st::Values::hostValue) ? "the host value" : "the row's value in its units") << " | "
                  << host << " of " << rows.size() << " | " << value << " |\n";
    }
    std::cout << "\nRows whose default doesn't come back from its host value: " << offGrid << " (" << names << ")\n";
}

void restoreCost()
{
    std::cout << "\n### Table 2: a session load into a prepared instance (µs, median of " << runs << ")\n\n"
              << "| Seed | Decode and restore | Of which the engine's rebuild (suspended) |\n|---|---|---|\n";
    for (const auto seed : {st::SeedRestore::ignore, st::SeedRestore::rebuild})
    {
        st::Settings s;
        s.seed = seed;
        st::StateProcessor a(s, nullptr, 1);
        touchEverything(a);
        juce::MemoryBlock data;
        a.getStateInformation(data);
        st::StateProcessor b(s, nullptr, 2);
        prepare(b);
        std::vector<double> suspended;
        const double total = medianMicroseconds(
            [&]
            {
                b.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
                suspended.push_back(b.suspendedMicroseconds());
            });
        std::cout << "| " << ((seed == st::SeedRestore::rebuild) ? "rebuild" : "ignore") << " | " << fixed(total, 0)
                  << " | " << ((seed == st::SeedRestore::rebuild) ? fixed(median(suspended), 0) : std::string{"-"})
                  << " |\n";
    }
}

void store()
{
    const auto file = juce::File::createTempFile("settings");
    {
        st::SettingsStore s(file);
        std::vector<double> reads;
        std::vector<double> writes;
        for (int i = 0; i < runs; ++i)
        {
            st::Globals g;
            g.masterTuneHz = 430.0f + static_cast<float>(i);
            s.set(g);
            writes.push_back(s.writeMicroseconds());
            const st::SettingsStore other(file);
            reads.push_back(other.readMicroseconds());
        }
        std::cout << "\n### Table 3: the settings file (median of " << runs << ")\n\n"
                  << "| Read (µs) | Write (µs) | Bytes |\n|---|---|---|\n"
                  << "| " << fixed(median(reads), 0) << " | " << fixed(median(writes), 0) << " | " << file.getSize()
                  << " |\n";
    }
    file.deleteFile();
}

void rebuilds()
{
    std::cout << "\n### Table 4: a new oversampling factor, rebuilt at once (48 kHz, blocks of 512; median of " << runs
              << ")\n\n"
              << "| Factor | Construct and set (µs) | prepare() (µs) | Audio held off (µs) | Host blocks of silence |\n"
              << "|---|---|---|---|---|\n";
    for (const std::uint32_t factor : {1U, 2U, 4U, 8U, 16U})
    {
        std::vector<double> construct;
        std::vector<double> prep;
        std::vector<double> held;
        for (int i = 0; i < runs; ++i)
        {
            const st::Settings defaults;
            st::StateProcessor p(defaults, nullptr, 1);
            prepare(p);
            auto g = p.globals();
            g.realtime = (factor == 1U) ? 2U : 1U;
            p.setGlobals(g);
            g.realtime = factor;
            p.setGlobals(g);
            construct.push_back(p.constructMicroseconds());
            prep.push_back(p.prepareMicroseconds());
            held.push_back(p.suspendedMicroseconds());
        }
        const double blockUs = 1e6 * block / st::rate;
        std::cout << "| " << factor << "× | " << fixed(median(construct), 0) << " | " << fixed(median(prep), 0) << " | "
                  << fixed(median(held), 0) << " | " << fixed(std::ceil(median(held) / blockUs), 0) << " |\n";
    }
}

void seeds()
{
    std::cout << "\n### Table 5: a passage after a reset, restored into an instance with another seed, against the "
                 "original (dB re the output)\n\n"
              << "| Drift | Seed ignored | Seed restored (rebuild) |\n|---|---|---|\n";
    for (const float drift : {1.5f, 0.0f})
    {
        std::array<double, 2> diff{};
        for (const auto seed : {st::SeedRestore::ignore, st::SeedRestore::rebuild})
        {
            st::Settings s;
            s.seed = seed;
            const auto notes = chord(30000);
            st::StateProcessor a(s, nullptr, 7);
            prepare(a);
            auto g = a.globals();
            g.driftCents = drift;
            a.setGlobals(g);
            st::setRow(a, st::row("fx.chorus.on"), 1.0f);
            st::setRow(a, st::row("osc.a1.voices"), 4.0f);
            (void)st::render(a, 12000, block, notes, {});
            juce::MemoryBlock data;
            a.getStateInformation(data);
            a.reset();
            const auto original = st::render(a, 48000, block, notes, {});
            st::StateProcessor b(s, nullptr, 99);
            prepare(b);
            b.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
            (void)st::render(b, 12000, block, {}, {});
            b.reset();
            const auto restored = st::render(b, 48000, block, notes, {});
            diff[(seed == st::SeedRestore::rebuild) ? 1 : 0] = st::differenceDb(original, restored);
        }
        std::cout << "| " << fixed(drift, 1) << " cents | " << db(diff[0]) << " | " << db(diff[1]) << " |\n";
    }
}

/// The audio thread's µs a block, 8 held notes, median of runs.
double blockCost(juce::AudioProcessor& p, const std::function<void(int)>& between)
{
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer midi;
    for (const auto& n : chord(1'073'741'824))
    {
        midi.addEvent(juce::MidiMessage::noteOn(1, n.key, static_cast<juce::uint8>(100)), 0);
    }
    p.processBlock(buffer, midi);
    midi.clear();
    std::vector<double> t;
    for (int r = 0; r < runs; ++r)
    {
        const auto start = Clock::now();
        for (int b = 0; b < 200; ++b)
        {
            between(b);
            p.processBlock(buffer, midi);
        }
        t.push_back(std::chrono::duration<double, std::micro>(Clock::now() - start).count() / 200.0);
    }
    return median(t);
}

void blockCosts()
{
    std::cout << "\n### Table 6: the audio thread, 8 held notes, blocks of 512 (µs a block, median of " << runs
              << ")\n\n| Processor | Oversampling | Drift 0 | Drift 1.5 cents (on) |\n|---|---|---|---|\n";
    {
        brutalis::PluginProcessor plugin(
            brutalis::PluginProcessor::Options{.seed = 1, .settings = anoesis::test::earlierSettings()});
        plugin.setRateAndBufferSizeDetails(st::rate, block);
        plugin.prepareToPlay(st::rate, block);
        const double us = blockCost(plugin, [](int) {});
        std::cout << "| the plugin as built (never sets drift or oversampling) | 1× (the library's default) | "
                  << fixed(us, 1) << " | - |\n";
    }
    const auto run = [](const char* name, std::uint32_t factor, bool changing)
    {
        std::array<double, 2> us{};
        for (std::size_t d = 0; d < 2; ++d)
        {
            const st::Settings defaults;
            st::StateProcessor p(defaults, nullptr, 1);
            auto g = p.globals();
            g.driftCents = (d == 0) ? 0.0f : 1.5f;
            g.realtime = factor;
            p.setGlobals(g);
            prepare(p);
            us[d] = blockCost(p,
                              [&](int b)
                              {
                                  if (changing)
                                  {
                                      // Changes that leave the sound as it is: the
                                      // step page, and a destination on a slot
                                      // whose amount is 0.
                                      p.showStepPage(static_cast<std::size_t>(b % 2));
                                      p.setDestination(15, ((b % 2) != 0) ? mod::Destination::mixAB
                                                                          : mod::Destination::cutoffAB);
                                  }
                              });
        }
        std::cout << "| " << name << " | " << factor << "× | " << fixed(us[0], 1) << " | " << fixed(us[1], 1) << " |\n";
    };
    run("the prototype, nothing changing", 1, false);
    run("the prototype, the step page and a menu every block", 1, true);
    run("the prototype, nothing changing", 2, false);
}

void readouts()
{
    std::cout << "\n### Table 7: the readouts (10⁶ publishes; a GUI thread reading as fast as it can)\n\n"
              << "| Publish | ns a publish | Reads | Reads mixing two blocks | Seqlock retries |\n"
              << "|---|---|---|---|---|\n";
    for (const auto mode : {st::Publish::atomics, st::Publish::seqlock})
    {
        st::ReadoutPublisher publisher(mode);
        std::atomic<bool> done{false};
        std::size_t mixed = 0;
        std::size_t reads = 0;
        std::thread gui(
            [&]
            {
                while (!done.load(std::memory_order_acquire))
                {
                    const auto r = publisher.read();
                    const auto k = static_cast<std::uint32_t>(r.block);
                    const bool one =
                        r.activeVoices == k && r.activeNotes == k &&
                        std::bit_cast<std::uint32_t>(r.left) == std::bit_cast<std::uint32_t>(static_cast<float>(k));
                    mixed += one ? 0 : 1;
                    ++reads;
                }
            });
        constexpr std::uint32_t publishes = 1000000;
        const auto start = Clock::now();
        for (std::uint32_t k = 1; k <= publishes; ++k)
        {
            publisher.publish(st::Readout{
                .left = static_cast<float>(k),
                .right = static_cast<float>(k),
                .activeVoices = k,
                .maximumVoices = k,
                .activeNotes = k,
                .block = k,
            });
        }
        const double ns = std::chrono::duration<double, std::nano>(Clock::now() - start).count() / publishes;
        done.store(true, std::memory_order_release);
        gui.join();
        std::cout << "| " << ((mode == st::Publish::atomics) ? "atomics" : "seqlock") << " | " << fixed(ns, 1) << " | "
                  << reads << " | " << mixed << " | " << publisher.retries() << " |\n";
    }
}

} // namespace

TEST_CASE("state report", "[.][state-report]")
{
    std::cout << "\n## M1.9 task 4: the state outside presets (" << st::rate << " Hz)\n";
    formats();
    values();
    restoreCost();
    store();
    rebuilds();
    seeds();
    blockCosts();
    readouts();
    SUCCEED();
}
