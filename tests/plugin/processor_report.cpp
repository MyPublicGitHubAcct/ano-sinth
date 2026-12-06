// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The processor prototype's measurements (M1.9 task 1, stage 1;
// docs/interop/parameters.md), printed as the write-up's tables. Hidden: run
// in relwithdebinfo with
//   build/relwithdebinfo/tests/plugin/brutalis_plugin_tests "[processor-report]"

#include "processor_candidates.hpp"

#include "allocation_counter.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace pc = anoesis::test::processor;
namespace lib = anoesis::dsp::engine;

namespace
{

constexpr double rate = 48000.0;
constexpr int block = 512;
constexpr int runs = 15;

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

template <typename F>
double medianMs(const F& f)
{
    std::vector<double> results;
    for (int r = 0; r < runs; ++r)
    {
        const auto t0 = std::chrono::steady_clock::now();
        f();
        results.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    std::ranges::sort(results);
    return results[results.size() / 2];
}

/// Eight notes held from the first block.
juce::MidiBuffer chord()
{
    juce::MidiBuffer midi;
    for (int k = 0; k < 8; ++k)
    {
        midi.addEvent(juce::MidiMessage::noteOn(1, 48 + (k * 3), static_cast<juce::uint8>(100)), k);
    }
    return midi;
}

/// Mean µs per block of `blocks` blocks through the processor, after the chord.
double processorUs(pc::CandidateProcessor& p, int blocks)
{
    p.setRateAndBufferSizeDetails(rate, block);
    p.prepareToPlay(rate, block);
    juce::AudioBuffer<float> buffer(2, block);
    auto midi = chord();
    p.processBlock(buffer, midi);
    juce::MidiBuffer empty;
    return medianMs(
               [&]
               {
                   for (int b = 0; b < blocks; ++b)
                   {
                       p.processBlock(buffer, empty);
                   }
               }) *
           1000.0 / blocks;
}

/// The same through the Synth alone.
double synthUs(int blocks)
{
    auto synth = std::make_unique<lib::Synth>(pc::sharedTable(), 1);
    for (const auto& r : pc::smallTable())
    {
        synth->setImmediately(r.param, r.row.defaultValue * r.scale, r.index);
    }
    synth->prepare({.sampleRate = static_cast<float>(rate), .maxBlockSize = block, .numChannels = 2});
    juce::AudioBuffer<float> buffer(2, block);
    std::array<float*, 2> channels{buffer.getWritePointer(0), buffer.getWritePointer(1)};
    const anoesis::dsp::AudioBlock out{channels.data(), 2, block};
    std::vector<lib::EngineEvent> events;
    for (int k = 0; k < 8; ++k)
    {
        lib::EngineEvent e;
        e.offset = static_cast<std::size_t>(k);
        e.kind = lib::EventKind::midi;
        e.midi = {.kind = lib::MidiKind::noteOn, .channel = 0, .number = 48 + (k * 3), .value = 100};
        events.push_back(e);
    }
    synth->process(out, events);
    return medianMs(
               [&]
               {
                   for (int b = 0; b < blocks; ++b)
                   {
                       synth->process(out, {});
                   }
               }) *
           1000.0 / blocks;
}

/// RMS of the difference between two instances' output over a second, with
/// drift on, in dB re the first's RMS.
double instanceDifferenceDb(pc::Settings settings)
{
    pc::CandidateProcessor a{settings};
    pc::CandidateProcessor b{settings};
    std::array<pc::CandidateProcessor*, 2> both{&a, &b};
    std::array<std::vector<float>, 2> outs;
    for (std::size_t i = 0; i < 2; ++i)
    {
        auto& p = *both.at(i);
        p.engine().voices().forEachVoice([](lib::Synth::Voice& v) { v.drift().setDepthCents(1.5f); });
        p.setRateAndBufferSizeDetails(rate, block);
        p.prepareToPlay(rate, block);
        juce::AudioBuffer<float> buffer(2, block);
        auto midi = chord();
        for (int n = 0; n < 94; ++n)
        {
            p.processBlock(buffer, midi);
            midi.clear();
            for (int s = 0; s < block; ++s)
            {
                outs.at(i).push_back(buffer.getSample(0, s));
            }
        }
    }
    double diff = 0.0;
    double ref = 0.0;
    for (std::size_t s = 0; s < outs[0].size(); ++s)
    {
        const double d = static_cast<double>(outs[0][s]) - static_cast<double>(outs[1][s]);
        diff += d * d;
        ref += static_cast<double>(outs[0][s]) * static_cast<double>(outs[0][s]);
    }
    return diff > 0.0 ? 10.0 * std::log10(diff / ref) : -999.0;
}

} // namespace

TEST_CASE("processor report", "[.][processor-report]")
{
    std::size_t tableAllocations = 0;
    const double tableMs = medianMs(
        [&]
        {
            const anoesis::test::AllocationCounter counter;
            const anoesis::dsp::MinBlepTable t{anoesis::dsp::minBlepTaps};
            tableAllocations = counter.count();
        });
    std::size_t synthAllocations = 0;
    const double synthMs = medianMs(
        [&]
        {
            const anoesis::test::AllocationCounter counter;
            const auto s = std::make_unique<lib::Synth>(pc::sharedTable(), 1);
            synthAllocations = counter.count();
        });
    std::cout << "\n### Table 4: what an instance costs to make\n\n"
              << "| Part | Construction (ms) | Allocations | Size (bytes) |\n|---|---|---|---|\n"
              << "| `MinBlepTable` (64 taps) | " << fixed(tableMs, 2) << " | " << tableAllocations << " | "
              << sizeof(anoesis::dsp::MinBlepTable) << " (object) |\n"
              << "| `Synth` (shared table) | " << fixed(synthMs, 2) << " | " << synthAllocations << " | "
              << sizeof(lib::Synth) << " (object) |\n";

    pc::CandidateProcessor processor;
    const double viaProcessor = processorUs(processor, 200);
    const double direct = synthUs(200);
    std::cout << "\n### Table 5: a block of " << block << " with 8 notes held (µs)\n\n"
              << "| Path | µs a block |\n|---|---|\n"
              << "| `Synth::process()` alone | " << fixed(direct, 1) << " |\n"
              << "| the processor (binding drained, MIDI parsed, `Synth::process()`) | " << fixed(viaProcessor, 1)
              << " |\n";

    std::cout << "\n### Table 6: two instances given the same notes, drift on (difference re the output, dB)\n\n"
              << "| Seed | Difference |\n|---|---|\n"
              << "| fixed (1) | " << fixed(instanceDifferenceDb(pc::Settings{}), 1) << " |\n"
              << "| counted | " << fixed(instanceDifferenceDb(pc::Settings{.seed = pc::Seed::count}), 1) << " |\n";
    CHECK(viaProcessor > 0.0);
}
