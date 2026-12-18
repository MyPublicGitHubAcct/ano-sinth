// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Program change's measurements (M1.10 task 3, stage 1;
// docs/interop/program-change.md), printed as the write-up's tables. Hidden:
// run in relwithdebinfo with
//   build/relwithdebinfo/tests/plugin/brutalis_plugin_tests_artefacts/RelWithDebInfo/brutalis_plugin_tests
//   "[program-change-report]"

#include "program_change_router.hpp"

#include "locking.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"

#include <anoesis/test/uniform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <memory>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace
{

namespace pc = anoesis::test::program_change;
namespace pr = anoesis::test::program_router;

constexpr double rate = 48000.0;
constexpr double tickHz = 30.0; // the processor's timer

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

std::size_t row(std::string_view id)
{
    const auto& rows = brutalis::parameterTable().rows;
    const auto it = std::ranges::find(rows, id, &brutalis::Row::id);
    REQUIRE(it != rows.end());
    return static_cast<std::size_t>(it - rows.begin());
}

/// A processor on a settings file of its own (the init bank), prepared.
struct Instance
{
    juce::File root = juce::File::createTempFile("program-change-report");
    std::unique_ptr<brutalis::SettingsStore> store;
    std::unique_ptr<brutalis::PluginProcessor> processor;

    explicit Instance(int block)
    {
        REQUIRE(root.createDirectory());
        store = std::make_unique<brutalis::SettingsStore>(root.getChildFile("Brutalis.settings"));
        const brutalis::InstanceSettings settings;
        const brutalis::PluginProcessor::Options options{
            .seed = 5,
            .store = store.get(),
            .settings = settings,
        };
        processor = std::make_unique<brutalis::PluginProcessor>(options);
        // The processor as built selects on a program change itself (stage
        // 2, docs/interop/program-change.md#as-built): off, so the router's
        // candidates are measured alone, as stage 1 measured them.
        REQUIRE(store->setProgramChanges(false));
        processor->setRateAndBufferSizeDetails(rate, block);
        processor->prepareToPlay(rate, block);
    }
    ~Instance()
    {
        processor = nullptr;
        store = nullptr;
        (void)root.deleteRecursively();
    }
    Instance(const Instance&) = delete;
    Instance& operator=(const Instance&) = delete;
    Instance(Instance&&) = delete;
    Instance& operator=(Instance&&) = delete;
};

struct Delays
{
    double minimum = 0.0; ///< ms from the event to the block that played the new patch
    double median = 0.0;
    double maximum = 0.0;
    std::size_t events = 0;
    std::size_t landed = 0;
};

/// Program changes at random samples, the host's blocks of `block` samples
/// at `speed` times real time (1: playing; more: an offline render), the
/// message thread ticking at 30 Hz of wall time.
Delays measureDelays(pr::HandOff handOff, int block, double speed)
{
    const Instance inst{block};
    auto& p = *inst.processor;
    const pc::Options defaults;
    pr::Router router{p, defaults, handOff};
    std::mt19937_64 random{11}; // NOLINT(bugprone-random-generator-seed): a fixed seed, so the table repeats
    constexpr std::size_t events = 40;
    // Far enough apart that a change lands before the next is sent.
    const auto spacing = static_cast<std::int64_t>(rate * std::max(0.25, 3.0 * speed / tickHz));
    std::vector<std::int64_t> at;
    at.reserve(events);
    for (std::size_t e = 0; e < events; ++e)
    {
        at.push_back((static_cast<std::int64_t>(e + 1) * spacing) +
                     static_cast<std::int64_t>(random() % static_cast<std::uint64_t>(spacing / 2)));
    }
    const double tickPeriod = 1.0 / tickHz;
    double nextTick = anoesis::test::UniformReal<double>{.a = 0.0, .b = tickPeriod}(random);
    std::vector<double> delays;
    std::size_t next = 0;
    std::optional<std::int64_t> waiting;
    juce::AudioBuffer<float> buffer{2, block};
    const auto end = at.back() + (2 * spacing);
    for (std::int64_t start = 0; start < end; start += block)
    {
        const double wall = static_cast<double>(start) / (rate * speed);
        while (nextTick <= wall)
        {
            router.tick();
            p.messageTick();
            nextTick += tickPeriod;
        }
        juce::MidiBuffer midi;
        while (next < at.size() && at[next] < start + block)
        {
            midi.addEvent(juce::MidiMessage::programChange(1, 1 + static_cast<int>(next % 2)),
                          static_cast<int>(at[next] - start));
            waiting = at[next];
            ++next;
        }
        router.audio(midi);
        const auto before = p.loadsByAudio();
        buffer.clear();
        p.processBlock(buffer, midi);
        if (waiting.has_value() && p.loadsByAudio() > before)
        {
            delays.push_back(1000.0 * static_cast<double>(start - *waiting) / rate);
            waiting.reset();
        }
    }
    Delays d;
    d.events = events;
    d.landed = delays.size();
    if (!delays.empty())
    {
        std::ranges::sort(delays);
        d.minimum = delays.front();
        d.median = delays[delays.size() / 2];
        d.maximum = delays.back();
    }
    return d;
}

struct Click
{
    double stepBefore = 0.0; ///< the largest sample-to-sample step in the 50 ms before the change
    double stepAfter = 0.0;  ///< in the 2 ms after it
    double stepLater = 0.0;  ///< in the 50-100 ms after it (the new patch's own edges)
    double rmsAfter = 0.0;   ///< the level 50-100 ms after it
    std::uint32_t notesAfter = 0;
};

/// A chord held at slot 1 (the init patch) when a program change selects
/// slot 0 (the init patch with Osc A1 an octave up and Filter A's cutoff
/// lower). `release`: the notes are ended at the change (CC 123), as a
/// plugin that releases its notes at a program change would.
Click measureClick(bool change, bool release)
{
    constexpr int block = 64;
    const Instance inst{block};
    auto& p = *inst.processor;
    for (const auto& [id, value] : {std::pair{"osc.a1.octave", 0.8f}, std::pair{"filter.a.cutoff", 0.3f}})
    {
        const auto r = row(id);
        p.beginDrag(r);
        p.drag(r, value);
        p.endDrag(r);
    }
    juce::AudioBuffer<float> buffer{2, block};
    std::vector<float> out;
    const auto run = [&](juce::MidiBuffer midi)
    {
        buffer.clear();
        p.processBlock(buffer, midi);
        for (int i = 0; i < block; ++i)
        {
            out.push_back(buffer.getSample(0, i));
        }
    };
    const juce::MidiBuffer none;
    run(none);
    REQUIRE(p.selectProgram(1)); // slot 0 keeps the edit
    run(none);
    const pc::Options defaults;
    pr::Router router{p, defaults, pr::HandOff::timer};
    juce::MidiBuffer chord;
    for (const int key : {48, 55, 60, 64})
    {
        chord.addEvent(juce::MidiMessage::noteOn(1, key, std::uint8_t{100}), 0);
    }
    router.audio(chord);
    run(chord);
    for (int b = 0; b < 150; ++b)
    {
        run(none);
    }
    juce::MidiBuffer pcBlock;
    pcBlock.addEvent(juce::MidiMessage::programChange(1, change ? 0 : 1), 0);
    router.audio(pcBlock);
    run(pcBlock);
    router.tick();
    // The load lands at this block's start.
    const auto changeAt = out.size();
    juce::MidiBuffer landing;
    if (release)
    {
        landing.addEvent(juce::MidiMessage::allNotesOff(1), 0);
    }
    run(landing);
    for (int b = 0; b < 80; ++b)
    {
        run(none);
    }
    const auto step = [&](std::size_t from, std::size_t to)
    {
        double m = 0.0;
        for (std::size_t n = from + 1; n < to; ++n)
        {
            m = std::max(m, static_cast<double>(std::abs(out[n] - out[n - 1])));
        }
        return m;
    };
    const auto ms = [](double v)
    {
        return static_cast<std::size_t>(v * rate / 1000.0);
    };
    Click c;
    c.stepBefore = step(changeAt - ms(50), changeAt);
    c.stepAfter = step(changeAt - 1, changeAt + ms(2));
    c.stepLater = step(changeAt + ms(50), changeAt + ms(100));
    double sum = 0.0;
    for (std::size_t n = changeAt + ms(50); n < changeAt + ms(100); ++n)
    {
        sum += static_cast<double>(out[n]) * static_cast<double>(out[n]);
    }
    c.rmsAfter = std::sqrt(sum / static_cast<double>(ms(50)));
    c.notesAfter = p.readout().activeNotes;
    return c;
}

std::string decibels(double v)
{
    return v <= 0.0 ? "-inf" : fixed(20.0 * std::log10(v), 1);
}

} // namespace

TEST_CASE("program change report", "[.program-change-report]")
{
    std::cout << "\n### Table 1: from a program change to the block that plays the new patch (ms)\n\n";
    std::cout << "| Hand-off | Block | Speed | Changes landed | Earliest | Median | Latest |\n";
    std::cout << "|---|---|---|---|---|---|---|\n";
    for (const auto handOff : {pr::HandOff::timer, pr::HandOff::beforeBlock})
    {
        for (const int block : {64, 512})
        {
            for (const double speed : {1.0, 10.0, 100.0})
            {
                const auto d = measureDelays(handOff, block, speed);
                std::cout << "| " << (handOff == pr::HandOff::timer ? "timer (30 Hz)" : "before the block") << " | "
                          << block << " | "
                          << (std::fpclassify(speed - 1.0) == FP_ZERO ? std::string{"real time"}
                                                                      : fixed(speed, 0) + "x")
                          << " | " << d.landed << " of " << d.events << " | " << fixed(d.minimum, 2) << " | "
                          << fixed(d.median, 2) << " | " << fixed(d.maximum, 2) << " |\n";
            }
        }
    }

    std::cout << "\n### Table 2: a chord held across a program change (one block of 64 at 48 kHz)\n\n";
    std::cout << "| Case | Largest step, 50 ms before (dBFS) | Largest step, 2 ms after (dBFS) | Largest step, 50-100 "
                 "ms after (dBFS) | Level 50-100 ms after (dBFS RMS) | Notes held after |\n";
    std::cout << "|---|---|---|---|---|---|\n";
    const std::array cases{
        std::tuple{std::string_view{"no change (the program playing)"}, false, false},
        std::tuple{std::string_view{"the notes kept (as built)"}, true, false},
        std::tuple{std::string_view{"the notes released at the change"}, true, true},
    };
    for (const auto& [name, change, release] : cases)
    {
        const auto c = measureClick(change, release);
        std::cout << "| " << name << " | " << decibels(c.stepBefore) << " | " << decibels(c.stepAfter) << " | "
                  << decibels(c.stepLater) << " | " << decibels(c.rmsAfter) << " | " << c.notesAfter << " |\n";
    }

    std::cout << "\n### Table 3: the sub-bank each reading of bank select chooses (none: the last choice stands)\n\n";
    std::cout << "| Messages | CC 0 only | CC 0, else CC 32 | 14-bit |\n";
    std::cout << "|---|---|---|---|\n";
    const std::vector<std::pair<std::string, std::vector<std::pair<int, int>>>> sequences{
        {"CC 0 = 1", {{0, 1}}},
        {"CC 32 = 2", {{32, 2}}},
        {"CC 0 = 0, CC 32 = 2", {{0, 0}, {32, 2}}},
        {"CC 0 = 2, CC 32 = 0", {{0, 2}, {32, 0}}},
        {"CC 0 = 3, CC 32 = 3", {{0, 3}, {32, 3}}},
        {"CC 32 = 2, CC 0 = 0", {{32, 2}, {0, 0}}},
        {"CC 0 = 4", {{0, 4}}},
        {"CC 0 = 127", {{0, 127}}},
    };
    for (const auto& [name, messages] : sequences)
    {
        std::cout << "| " << name;
        for (const auto ccs : {pc::BankCcs::msb, pc::BankCcs::msbOrLsb, pc::BankCcs::fourteenBit})
        {
            pc::Reader r{pr::layout, {.bankCcs = ccs}};
            for (const auto& [number, value] : messages)
            {
                (void)r.controller(1, number, value);
            }
            std::cout << " | " << (r.chosenSubBank() < 0 ? std::string{"none"} : std::to_string(r.chosenSubBank() + 1));
        }
        std::cout << " |\n";
    }

    std::cout << "\n### Table 4: what selecting on the audio thread would add to it (median of 2001)\n\n";
    {
        const Instance inst{64};
        const auto& p = *inst.processor;
        auto locks = p.locks();
        // A part locked, as a user might.
        (void)locks.setGroup(std::string_view{"part.a"}, true);
        const auto bank = p.bank();
        anoesis::interop::ResolvedLoad out;
        anoesis::interop::resolve(bank.presets[0].patch, locks, out);
        std::vector<double> t;
        for (std::size_t k = 0; k < 2001; ++k)
        {
            const auto start = std::chrono::steady_clock::now();
            anoesis::interop::resolve(bank.presets[k % bank.presets.size()].patch, locks, out);
            t.push_back(std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count());
        }
        std::ranges::sort(t);
        const auto values = bank.presets[0].patch.rows.size() + bank.presets[0].patch.cells.size();
        std::cout << "| What | Value |\n|---|---|\n";
        std::cout << "| one slot resolved over the locks into a load's storage (ns) | " << fixed(t[t.size() / 2], 0)
                  << " |\n";
        std::cout << "| values per patch | " << values << " |\n";
        std::cout << "| the bank's patches as floats (bytes) | " << (values * bank.presets.size() * sizeof(float))
                  << " |\n";
    }
    SUCCEED();
}
