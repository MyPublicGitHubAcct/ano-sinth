// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The host bridge prototype's measurements (M1.9 task 3, stage 1;
// docs/interop/host-bridge.md), printed as the write-up's tables. Hidden: run
// in relwithdebinfo with
//   build/relwithdebinfo/tests/plugin/brutalis_plugin_tests_artefacts/RelWithDebInfo/brutalis_plugin_tests
//   "[bridge-report]"

#include "bridge_candidates.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace br = anoesis::test::bridge;

namespace
{

constexpr int runs = 15;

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

struct Candidate
{
    const char* name;
    br::Settings settings;
};

std::vector<Candidate> deliveries()
{
    const auto make = [](br::Delivery d, int grid)
    {
        br::Settings s;
        s.delivery = d;
        s.rampGrid = grid;
        return s;
    };
    return {
        {.name = "blockStart (JUCE 9.0.5)", .settings = make(br::Delivery::blockStart, 32)},
        {.name = "points", .settings = make(br::Delivery::points, 32)},
        {.name = "ramps, grid 32", .settings = make(br::Delivery::ramps, 32)},
        {.name = "ramps, grid 1", .settings = make(br::Delivery::ramps, 1)},
    };
}

std::vector<float> renderWith(const br::Settings& s, const br::Session& session, int block)
{
    br::BridgeProcessor p{s};
    return br::render(p, session, block);
}

float largestDifference(const std::vector<float>& a, const std::vector<float>& b)
{
    float d = 0.0f;
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i)
    {
        d = std::max(d, std::abs(a[i] - b[i]));
    }
    return d;
}

float peakBetween(const std::vector<float>& out, int from, int to)
{
    float peak = 0.0f;
    const auto end = std::min(out.size(), 2 * static_cast<std::size_t>(to));
    for (auto i = 2 * static_cast<std::size_t>(from); i < end; ++i)
    {
        peak = std::max(peak, std::abs(out[i]));
    }
    return peak;
}

/// A peak in dBFS, "silence" for 0.
std::string level(float v)
{
    return v > 0.0f ? fixed(20.0 * std::log10(static_cast<double>(v)), 1) : std::string{"silence"};
}

/// The largest step between neighbouring samples of either channel in
/// [from, to).
float largestStep(const std::vector<float>& out, int from, int to)
{
    float step = 0.0f;
    for (int t = std::max(from, 1); t < to; ++t)
    {
        for (int c = 0; c < 2; ++c)
        {
            const auto i = (2 * static_cast<std::size_t>(t)) + static_cast<std::size_t>(c);
            step = std::max(step, std::abs(out[i] - out[i - 2]));
        }
    }
    return step;
}

/// The median µs per block of 512 through a candidate, and the mean
/// parameter events per block.
std::pair<double, double> cost(const br::Settings& s, const br::Session& session)
{
    constexpr int block = 512;
    std::vector<double> results;
    double events = 0.0;
    for (int r = 0; r < runs; ++r)
    {
        br::BridgeProcessor p{s};
        p.setRateAndBufferSizeDetails(br::rate, block);
        p.prepareToPlay(br::rate, block);
        juce::AudioBuffer<float> buffer(2, block);
        juce::MidiBuffer midi;
        std::vector<br::Point> queue;
        queue.reserve(4096);
        double us = 0.0;
        std::size_t sent = 0;
        int blocks = 0;
        for (int start = 0; start + block <= session.length; start += block)
        {
            queue.clear();
            for (const auto& lane : session.lanes)
            {
                br::queuePoints(lane, start, block, queue);
            }
            midi.clear();
            midi.addEvents(session.midi, start, block, -start);
            const auto t0 = std::chrono::steady_clock::now();
            for (const auto& q : queue)
            {
                p.automationPoint(static_cast<int>(q.row), q.offset, q.value, q.ramp);
                p.parameter(q.row).setValueNotifyingHost(q.value);
            }
            p.processBlock(buffer, midi);
            us += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            sent += p.parameterEvents();
            ++blocks;
        }
        results.push_back(us / blocks);
        events = static_cast<double>(sent) / blocks;
    }
    std::ranges::sort(results);
    return {results[results.size() / 2], events};
}

void deliveryAgainstExact()
{
    std::cout << "\n### Table 1: the output against exact delivery (dB re the output), 48 kHz, 1 s\n\n";
    std::cout << "| Automation | Delivery | Host block 64 | 256 | 512 | 4096 |\n|---|---|---|---|---|---|\n";
    for (const auto& [name, session] :
         {std::pair{"sparse", br::sparseSession()}, std::pair{"dense", br::denseSession()}})
    {
        const auto exact = br::renderExact(session);
        for (const auto& c : deliveries())
        {
            std::cout << "| " << name << " | " << c.name;
            for (const int block : {64, 256, 512, 4096})
            {
                std::cout << " | " << db(br::differenceDb(renderWith(c.settings, session, block), exact));
            }
            std::cout << " |\n";
        }
    }
}

void blockIndependence()
{
    std::cout << "\n### Table 2: the output against the same session in host blocks of 1 (dense): the largest "
                 "sample difference\n\n";
    std::cout << "| Delivery | Host block 37 | 512 | 4096 |\n|---|---|---|---|\n";
    const auto session = br::denseSession();
    for (const auto& c : deliveries())
    {
        const auto one = renderWith(c.settings, session, 1);
        std::cout << "| " << c.name;
        for (const int block : {37, 512, 4096})
        {
            const float d = largestDifference(renderWith(c.settings, session, block), one);
            std::cout << " | " << (d > 0.0f ? fixed(d, 6) : std::string{"0"});
        }
        std::cout << " |\n";
    }
}

void cpu()
{
    std::cout << "\n### Table 3: the audio thread's cost, blocks of 512 (median of " << runs << " runs)\n\n";
    std::cout << "| Automation | Delivery | µs a block | Parameter events a block |\n|---|---|---|---|\n";
    for (const auto& [name, session] : {
             std::pair{"none", br::heldChord()},
             std::pair{"sparse", br::sparseSession()},
             std::pair{"dense", br::denseSession()},
         })
    {
        for (const auto& c : deliveries())
        {
            const auto [us, events] = cost(c.settings, session);
            std::cout << "| " << name << " | " << c.name << " | " << fixed(us, 1) << " | " << fixed(events, 1)
                      << " |\n";
        }
    }
}

br::Session syncedArp(double from, double to, int length)
{
    auto s = br::heldChord(length);
    s.setup = {{br::row("tempo.sync"), 1.0f}, {br::row("arp.on"), 1.0f}};
    s.tempo.nodes = {{.sample = 0, .bpm = from}, {.sample = length, .bpm = to}};
    return s;
}

/// The arpeggiator's onsets in a render: where the output rises above
/// -60 dBFS after at least 64 samples below it (the init patch's release is
/// 0 and the gate 50%, so the steps are separated by silence).
std::vector<int> onsets(const std::vector<float>& out)
{
    std::vector<int> found;
    int quiet = 64;
    for (std::size_t t = 0; (2 * t) + 1 < out.size(); ++t)
    {
        const bool loud = std::max(std::abs(out[2 * t]), std::abs(out[(2 * t) + 1])) > 1e-3f;
        if (loud && quiet >= 64)
        {
            found.push_back(static_cast<int>(t));
        }
        quiet = loud ? 0 : quiet + 1;
    }
    return found;
}

void tempo()
{
    const br::Settings onChange;
    br::Settings everyBlock;
    everyBlock.tempo = br::Tempo::everyBlock;
    br::Settings none;
    none.tempo = br::Tempo::none;

    std::cout << "\n### Table 4: the tempo (the arpeggiator synced at its default Time, the held chord)\n\n";
    std::cout << "| Host tempo | Candidate | Host block | Tempo events a second | Against the tempo at every "
                 "sample (dB) |\n|---|---|---|---|---|\n";
    constexpr int length = 96000;
    for (const auto& [name, from, to] : {
             std::tuple{"steady 90 BPM", 90.0, 90.0},
             std::tuple{"a ramp 120 -> 160 BPM over 2 s", 120.0, 160.0},
         })
    {
        const auto session = syncedArp(from, to, length);
        const auto exact = br::renderExact(session);
        for (const auto& [candidate, s] : {
                 std::pair{"none (today)", none},
                 std::pair{"onChange", onChange},
                 std::pair{"everyBlock", everyBlock},
             })
        {
            for (const int block : {64, 512, 4096})
            {
                br::BridgeProcessor p{s};
                const auto out = br::render(p, session, block);
                const auto sent = p.allTempoEvents();
                std::cout << "| " << name << " | " << candidate << " | " << block << " | "
                          << fixed(static_cast<double>(sent) * br::rate / length, 1) << " | "
                          << db(br::differenceDb(out, exact)) << " |\n";
            }
        }
    }

    std::cout << "\n### Table 4b: the arpeggiator's onsets through a ramp 120 -> 160 BPM over 6 s, against the "
                 "tempo at every sample (onChange; host blocks of 1)\n\n";
    std::cout << "| Host block | Onsets (at block 1) | Late, mean (ms) | Largest (ms) |\n|---|---|---|---|\n";
    constexpr int longLength = 6 * 48000;
    const auto ramp = syncedArp(120.0, 160.0, longLength);
    const auto exact = onsets(renderWith(onChange, ramp, 1));
    for (const int block : {64, 512, 4096})
    {
        const auto got = onsets(renderWith(onChange, ramp, block));
        const auto count = std::min(got.size(), exact.size());
        double sum = 0.0;
        double largest = 0.0;
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto late = static_cast<double>(got[i] - exact[i]);
            sum += late;
            largest = std::max(largest, std::abs(late));
        }
        constexpr double perMs = br::rate / 1000.0;
        std::cout << "| " << block << " | " << got.size() << " (" << exact.size() << ") | "
                  << fixed(sum / static_cast<double>(std::max<std::size_t>(count, 1)) / perMs, 3) << " | "
                  << fixed(largest / perMs, 3) << " |\n";
    }
}

void transport()
{
    const br::Settings ignore;
    br::Settings notesOff;
    notesOff.transport = br::Transport::notesOffAtStop;
    br::Settings reset;
    reset.transport = br::Transport::resetAtJump;

    const std::vector<std::pair<std::size_t, float>> effects{
        {br::row("fx.chorus.on"), 1.0f},
        {br::row("fx.delay.on"), 1.0f},
        {br::row("fx.delay.feedback"), 0.6f},
    };

    std::cout << "\n### Table 5: the transport, host blocks of 512\n\n";
    std::cout << "| Case | Measure | ignore | notesOffAtStop | resetAtJump |\n|---|---|---|---|---|\n";

    // (a) A passage rendered from a start: in a fresh instance, and after
    // 1.5 s of other notes with the transport stopped.
    {
        constexpr int history = 72000;
        constexpr int passage = 48000;
        br::Session fresh;
        fresh.length = passage;
        fresh.setup = effects;
        fresh.midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 1000);
        fresh.midi.addEvent(juce::MidiMessage::noteOff(1, 60), 12000);
        fresh.transport = {{.sample = 0, .playing = true, .position = 0}};
        br::Session later = fresh;
        later.length = history + passage;
        later.midi.clear();
        later.midi.addEvent(juce::MidiMessage::noteOn(1, 48, static_cast<juce::uint8>(100)), 2000);
        later.midi.addEvent(juce::MidiMessage::noteOff(1, 48), 50000);
        later.midi.addEvents(fresh.midi, 0, passage, history);
        later.transport = {
            {.sample = 0, .playing = false, .position = 0},
            {.sample = history, .playing = true, .position = 0},
        };
        std::cout << "| A passage from a start, after 1.5 s of other notes, against a fresh instance | dB re the "
                     "output";
        for (const auto& s : {ignore, notesOff, reset})
        {
            const auto a = renderWith(s, fresh, 512);
            const auto b = renderWith(s, later, 512);
            const std::vector<float> tail(b.begin() + (std::ptrdiff_t{2} * history), b.end());
            std::cout << " | " << db(br::differenceDb(tail, a));
        }
        std::cout << " |\n";
    }

    // (b) A loop back to the start at 0.75 s while the delay rings.
    {
        constexpr int loop = 36000;
        br::Session s;
        s.length = 2 * loop;
        s.setup = effects;
        // The note ends 0.1 s before the loop point, so the delay rings
        // across it; after the loop the same note comes again.
        for (const int at : {loop - 14400, (2 * loop) - 14400})
        {
            s.midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), at);
            s.midi.addEvent(juce::MidiMessage::noteOff(1, 60), at + 9600);
        }
        s.transport = {{.sample = 0, .playing = true, .position = 0}, {.sample = loop, .playing = true, .position = 0}};
        std::cout << "| A loop while the delay rings | the largest step at the loop point (dBFS)";
        std::vector<std::vector<float>> outs;
        for (const auto& c : {ignore, notesOff, reset})
        {
            outs.push_back(renderWith(c, s, 512));
            std::cout << " | " << level(largestStep(outs.back(), loop, loop + 1));
        }
        std::cout << " |\n| | the largest step in the tail before it (dBFS)";
        for (const auto& out : outs)
        {
            std::cout << " | " << level(largestStep(out, loop - 4800, loop));
        }
        std::cout << " |\n| | peak of the 0.1 s after it, before the note (dBFS)";
        for (const auto& out : outs)
        {
            std::cout << " | " << level(peakBetween(out, loop + 1, loop + 4800));
        }
        std::cout << " |\n";
    }

    // (c) A stop with notes the host leaves held.
    {
        br::Session s;
        s.length = 96000;
        s.midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 100);
        s.midi.addEvent(juce::MidiMessage::noteOn(1, 67, static_cast<juce::uint8>(100)), 100);
        s.transport = {
            {.sample = 0, .playing = true, .position = 0},
            {.sample = 24000, .playing = false, .position = 24000},
        };
        std::cout << "| A stop with notes left held | peak of the last 0.25 s (dBFS)";
        for (const auto& c : {ignore, notesOff, reset})
        {
            std::cout << " | " << level(peakBetween(renderWith(c, s, 512), 84000, 96000));
        }
        std::cout << " |\n";
    }

    // (d) The host's reset() (VST3's setProcessing(false)) with notes held.
    {
        br::Session s;
        s.length = 96000;
        s.setup = effects;
        s.midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 100);
        s.midi.addEvent(juce::MidiMessage::noteOff(1, 60), 20000);
        s.hostResets = {24000};
        br::Settings ignored;
        ignored.hostReset = br::HostReset::ignore;
        const br::Settings deferred;
        std::cout << "| The host's reset() at 0.5 s, the delay ringing | peak after it (dBFS): ignore "
                  << level(peakBetween(renderWith(ignored, s, 512), 24000, 96000)) << ", deferred "
                  << level(peakBetween(renderWith(deferred, s, 512), 24000, 96000)) << " | | | |\n";
    }
}

} // namespace

TEST_CASE("host bridge report", "[.][bridge-report]")
{
    deliveryAgainstExact();
    blockIndependence();
    cpu();
    tempo();
    transport();
    SUCCEED();
}
