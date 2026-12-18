// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// What a restore costs, measured in process (M1.12 task 2;
// docs/plugin/validators-and-state.md, table 6): its allocations and time,
// what a host that restores on the audio thread would spend there. Stage 1's
// other in-process rows are now cases in round_trip_test.cpp. A hidden
// report: brutalis_plugin_tests "[round-trip-report]".

#include "instance_settings.hpp"
#include "plugin_processor.hpp"

#include "allocation_counter.hpp"
#include "parameter_table.hpp"
#include "render_script.hpp"

#include <anoesis/test/golden.hpp>
#include <anoesis/test/uniform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace
{

namespace sc = anoesis::test::script;
namespace fs = std::filesystem;

constexpr int block = 512;

/// A processor of its own: a settings file in a temporary folder.
struct Instance
{
    juce::File root = juce::File::createTempFile("brutalis-round-trip");
    std::unique_ptr<brutalis::SettingsStore> store;
    std::unique_ptr<brutalis::PluginProcessor> processor;
    explicit Instance(std::uint64_t seed)
    {
        REQUIRE(root.createDirectory());
        store = std::make_unique<brutalis::SettingsStore>(root.getChildFile("Brutalis.settings"));
        const brutalis::InstanceSettings settings;
        const brutalis::PluginProcessor::Options options{
            .seed = seed,
            .store = store.get(),
            .settings = settings,
        };
        processor = std::make_unique<brutalis::PluginProcessor>(options);
        processor->setRateAndBufferSizeDetails(sc::rate, block);
        processor->prepareToPlay(sc::rate, block);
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

    [[nodiscard]] brutalis::PluginProcessor& plugin() const
    {
        return *processor;
    }
    [[nodiscard]] juce::MemoryBlock save() const
    {
        juce::MemoryBlock m;
        processor->getStateInformation(m);
        return m;
    }
    void restore(const juce::MemoryBlock& m) const
    {
        processor->setStateInformation(m.getData(), static_cast<int>(m.getSize()));
    }
    void processOne() const
    {
        juce::AudioBuffer<float> buffer(2, block);
        juce::MidiBuffer midi;
        processor->processBlock(buffer, midi);
    }
};

juce::MemoryBlock readFile(const fs::path& path)
{
    std::ifstream in{path, std::ios::binary};
    const std::string bytes{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
    return {bytes.data(), bytes.size()};
}

/// Every row at a random value, as a host's automation leaves them.
void edit(const Instance& inst, std::uint32_t seed)
{
    std::mt19937 rng{seed};
    const anoesis::test::UniformReal<float> u{.a = 0.0f, .b = 1.0f};
    for (std::size_t r = 0; r < brutalis::parameterTable().rows.size(); ++r)
    {
        inst.plugin().parameter(r).setValueNotifyingHost(u(rng));
    }
    inst.processOne();
}

double medianOf(std::vector<double> v)
{
    std::ranges::sort(v);
    return v[v.size() / 2];
}

} // namespace

TEST_CASE("Round trips: the report: a restore's allocations and time", "[.][round-trip-report]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    std::cout << "## In process\n\n### Table 6: a restore (setStateInformation) in a prepared instance, "
                 "48 kHz, blocks of 512\n\n| session | bytes | allocations | time, median of 15 (µs) |\n"
                 "|---|---|---|---|\n"
              << std::fixed;
    {
        std::vector<std::pair<std::string, juce::MemoryBlock>> sessions;
        {
            const Instance fresh{1};
            sessions.emplace_back("a new instance's", fresh.save());
            edit(fresh, 5);
            sessions.emplace_back("every row edited", fresh.save());
        }
        sessions.emplace_back("corpus version-2/programs", readFile(anoesis::test::defaultGoldenDirectory() /
                                                                    "sessions" / "version-2" / "programs.session"));
        for (const auto& [name, bytes] : sessions)
        {
            const Instance inst{2};
            std::size_t allocations = 0;
            {
                const anoesis::test::AllocationCounter counter;
                inst.restore(bytes);
                allocations = counter.count();
            }
            std::vector<double> times;
            for (int i = 0; i < 15; ++i)
            {
                const auto start = std::chrono::steady_clock::now();
                inst.restore(bytes);
                times.push_back(
                    std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count());
            }
            std::cout << "| " << name << " | " << bytes.getSize() << " | " << allocations << " | "
                      << std::setprecision(0) << medianOf(times) << " |\n";
        }
        std::cout << "\n";
    }

    SUCCEED();
}
