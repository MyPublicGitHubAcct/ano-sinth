// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The plugin's contract with the host measured in process (M1.12 task 1,
// stage 1; docs/plugin/host-contract.md): what measuring its own CPU would
// cost a block (JUCE's AudioProcessLoadMeasurer around processBlock, as a CPU
// readout needs), and how long prepareToPlay() takes at each factor (an AU
// host that switches to offline after initialising waits that long under
// the callback lock). Hidden: run in relwithdebinfo with
//   build/relwithdebinfo/tests/plugin/brutalis_plugin_tests_artefacts/RelWithDebInfo/brutalis_plugin_tests
//   "[contract-report]"

#include "plugin_processor.hpp"

#include <catch2/catch_test_macros.hpp>

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <vector>

namespace
{

constexpr double reportRate = 48000.0;
constexpr int reportBlock = 512;

/// The median µs of `blocks` blocks of a held chord, with or without the
/// load measurer around each.
double medianBlockMicros(bool measured, int blocks)
{
    brutalis::PluginProcessor p;
    p.setRateAndBufferSizeDetails(reportRate, reportBlock);
    p.prepareToPlay(reportRate, reportBlock);
    juce::AudioProcessLoadMeasurer load;
    load.reset(reportRate, reportBlock);
    juce::AudioBuffer<float> buffer(2, reportBlock);
    juce::MidiBuffer midi;
    for (const int key : {48, 55, 60, 64, 67, 72})
    {
        midi.addEvent(juce::MidiMessage::noteOn(1, key, 0.8f), 0);
    }
    std::vector<double> times;
    times.reserve(static_cast<std::size_t>(blocks));
    for (int b = 0; b < blocks; ++b)
    {
        const auto start = std::chrono::steady_clock::now();
        if (measured)
        {
            const juce::AudioProcessLoadMeasurer::ScopedTimer timer{load, reportBlock};
            p.processBlock(buffer, midi);
        }
        else
        {
            p.processBlock(buffer, midi);
        }
        times.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count());
        midi.clear();
    }
    std::ranges::sort(times);
    return times[times.size() / 2];
}

} // namespace

TEST_CASE("The plugin's contract report: a CPU readout's cost and prepareToPlay's time", "[.][contract-report]")
{
    std::cout << "| block of 512, 6 keys held, 2x | median µs |\n|---|---|\n" << std::fixed << std::setprecision(2);
    for (const bool measured : {false, true, false, true})
    {
        std::cout << "| " << (measured ? "with AudioProcessLoadMeasurer" : "without") << " | "
                  << medianBlockMicros(measured, 2000) << " |\n";
    }
    std::cout << "\n| prepareToPlay at | factor | median ms of 20 |\n|---|---|---|\n" << std::setprecision(3);
    for (const double rate : {44100.0, 48000.0, 96000.0})
    {
        for (const bool offline : {false, true})
        {
            brutalis::PluginProcessor p;
            p.setNonRealtime(offline);
            std::vector<double> times;
            for (int i = 0; i < 20; ++i)
            {
                const auto start = std::chrono::steady_clock::now();
                p.prepareToPlay(rate, reportBlock);
                times.push_back(
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            }
            std::ranges::sort(times);
            std::cout << "| " << static_cast<int>(rate) << " Hz | " << (offline ? "render (4x)" : "real-time (2x)")
                      << " | " << times[times.size() / 2] << " |\n";
        }
    }
    SUCCEED();
}
