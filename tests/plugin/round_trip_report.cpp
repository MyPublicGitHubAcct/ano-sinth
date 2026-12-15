// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The state round trips measured in process (M1.12 task 2, stage 1;
// docs/plugin/validators-and-state.md): what a restore costs if a host calls it
// on the audio thread (its allocations and time), a restore with the editor
// open, a save between a program selection and the block that loads it, the
// Standalone's way of keeping the state (base64 in its settings file), and a
// learned CC across a restore. A hidden report:
// brutalis_plugin_tests "[round-trip-report]".

#include "instance_settings.hpp"
#include "plugin_editor.hpp"
#include "plugin_processor.hpp"

#include "allocation_counter.hpp"
#include "parameter_table.hpp"
#include "render_script.hpp"

#include <anoesis/test/golden.hpp>

#include <catch2/catch_test_macros.hpp>

#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <bit>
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
#include <string_view>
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
    std::uniform_real_distribution<float> u{0.0f, 1.0f};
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

std::string section(const juce::MemoryBlock& m, const std::string& from, const std::string& to)
{
    const std::string s(static_cast<const char*>(m.getData()), m.getSize());
    const auto start = s.find(from);
    if (start == std::string::npos)
    {
        return {};
    }
    const auto end = s.find(to, start);
    return s.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

/// The patch's rows and menus: the preset's own, without its slot's name,
/// and any exact rows after it.
std::string patchOf(const juce::MemoryBlock& m)
{
    const auto preset = section(m, "<brutalis_preset", "<interface");
    const auto rows = preset.find("<rows");
    return rows == std::string::npos ? preset : preset.substr(rows);
}

} // namespace

TEST_CASE("Round trips: the report: a restore's cost, the editor open, a pending program, the Standalone, a learn",
          "[.][round-trip-report]")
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

    std::cout << "### Table 7: a restore with the editor open\n\n| what | value |\n|---|---|\n";
    {
        juce::MemoryBlock saved;
        {
            const Instance source{3};
            edit(source, 9);
            source.plugin().showDeckPage(3);
            source.plugin().selectPart(1);
            source.plugin().setEditorScale(1.5f);
            saved = source.save();
        }
        juce::MemoryBlock closedEditor;
        {
            const Instance closed{12};
            closed.restore(saved);
            closedEditor = closed.save();
        }

        const Instance inst{4};
        brutalis::PluginEditor editor(inst.plugin());
        (void)editor.tick();
        inst.restore(saved);
        const auto r = editor.tick();
        std::size_t shownExact = 0;
        for (std::size_t i = 0; i < editor.controlCount(); ++i)
        {
            const bool exact = std::bit_cast<std::uint32_t>(editor.control(i).shown()) ==
                               std::bit_cast<std::uint32_t>(inst.plugin().parameter(i).getValue());
            shownExact += exact ? 1 : 0;
        }
        std::cout << "| changes at the next tick (controls, menus and cells) | " << r.changed << ", for "
                  << editor.controlCount() << " controls |\n";
        std::cout << "| controls showing the restored value, to the bit | " << shownExact << " of "
                  << editor.controlCount() << " |\n";
        std::cout << "| the view: part, deck page | " << editor.view().part << ", " << editor.view().page
                  << " (saved 1, 3) |\n";
        std::cout << "| the scale | " << std::setprecision(2) << editor.scale() << " (saved 1.50) |\n";
        std::cout << "| saved again with the editor open, against restored and saved with none | "
                  << (inst.save() == closedEditor ? "the same bytes" : "different") << " |\n\n";
    }

    std::cout << "### Table 8: a save between a program selection and the block that loads it\n\n"
                 "| what | value |\n|---|---|\n";
    {
        const auto program3 = []
        {
            const Instance ref{5};
            ref.plugin().setCurrentProgram(3);
            ref.processOne();
            return ref.save();
        }();
        const Instance a{6};
        edit(a, 11);
        const auto before = a.save();
        a.plugin().setCurrentProgram(3);
        const auto pending = a.save();
        a.processOne();
        const auto loaded = a.save();
        const auto whose = [&](const juce::MemoryBlock& m) -> std::string_view
        {
            if (patchOf(m) == patchOf(before))
            {
                return "the edits' (the previous program's)";
            }
            return patchOf(m) == patchOf(program3) ? "program 3's" : "neither";
        };
        std::cout << "| saved before the block: the patch is | " << whose(pending) << " |\n";
        std::cout << "| saved after it: the patch is | " << whose(loaded) << " |\n";
        const Instance b{7};
        b.restore(pending);
        b.processOne();
        std::cout << "| the pending save restored, a block processed: the patch is | " << whose(b.save()) << " |\n\n";
    }

    std::cout << "### Table 9: the Standalone's way: the state as base64 in its settings file\n\n"
                 "| what | value |\n|---|---|\n";
    {
        juce::MemoryBlock saved;
        {
            const Instance a{8};
            edit(a, 13);
            saved = a.save();
        }
        const auto text = saved.toBase64Encoding();
        juce::MemoryBlock back;
        const bool decoded = back.fromBase64Encoding(text);
        const Instance b{9};
        b.restore(back);
        std::cout << "| the session / its text | " << saved.getSize() << " / " << text.length() << " bytes |\n";
        std::cout << "| decoded to the same bytes | " << (decoded && back == saved ? "yes" : "no") << " |\n";
        std::cout << "| restored into a new instance and saved again | "
                  << (b.save() == saved ? "the same bytes" : "different") << " |\n\n";
    }

    std::cout << "### Table 10: a learned CC across a restore\n\n| what | value |\n|---|---|\n";
    {
        const Instance a{10};
        const Instance b{11};
        const auto target = static_cast<std::int32_t>(0);
        a.store->midiMap().arm(target);
        juce::AudioBuffer<float> buffer(2, block);
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::controllerEvent(1, 30, 100), 0);
        a.plugin().processBlock(buffer, midi);
        const auto learned = a.store->midiMap().target(30);
        a.restore(b.save());
        std::cout << "| CC 30 learned to row 0, then another instance's session restored: CC 30's target | "
                  << a.store->midiMap().target(30) << " (learned " << learned << ") |\n\n";
    }
    SUCCEED();
}
