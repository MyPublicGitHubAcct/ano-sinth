// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The state round trips in process as decided (M1.12 task 2, stage 2;
// docs/plugin/validators-and-state.md#as-built): a save while a program's
// load waits for its block holds that program's patch, over the locks; a
// restore with the editor open; the Standalone's base64; a learned CC across
// a restore. The formats' own paths are the state:VST3 and state:AU tests.

#include "instance_settings.hpp"
#include "plugin_editor.hpp"
#include "plugin_processor.hpp"

#include "parameter_table.hpp"
#include "render_script.hpp"

#include <anoesis/test/uniform.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <juce_audio_processors/juce_audio_processors.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <random>
#include <string>

namespace
{

namespace sc = anoesis::test::script;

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

/// Every row at a random value, as a host's automation leaves them, and a
/// block that takes them.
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

/// A new instance's session with program `program` selected and loaded.
juce::MemoryBlock programSession(int program)
{
    const Instance ref{5};
    ref.plugin().setCurrentProgram(program);
    ref.processOne();
    return ref.save();
}

} // namespace

TEST_CASE("Round trips: a save while a program's load waits for its block holds that program's patch",
          "[plugin][state]")
{
    // Decision 4: before the fix, the rows the session read were still the
    // patch before the selection, under the new program's number and name.
    const auto program3 = programSession(3);
    REQUIRE_FALSE(patchOf(program3).empty());

    const Instance a{6};
    edit(a, 11);
    const auto before = a.save();
    REQUIRE(patchOf(before) != patchOf(program3));
    a.plugin().setCurrentProgram(3);
    const auto pending = a.save();
    CHECK(patchOf(pending) == patchOf(program3));
    a.processOne();
    const auto loaded = a.save();
    CHECK(patchOf(loaded) == patchOf(program3));
    CHECK(section(pending, "<brutalis_preset", "<interface") == section(loaded, "<brutalis_preset", "<interface"));

    // Reopened and played, it is program 3.
    const Instance b{7};
    b.restore(pending);
    b.processOne();
    CHECK(patchOf(b.save()) == patchOf(program3));
}

TEST_CASE("Round trips: a pending program's save keeps the locked rows as its load will", "[plugin][state]")
{
    const Instance a{8};
    edit(a, 13);
    auto locks = a.plugin().locks();
    locks.setRow(0, true);
    a.plugin().setLocks(locks);
    const float kept = a.plugin().parameter(0).getValue();
    a.plugin().setCurrentProgram(3);
    const auto pending = a.save();
    a.processOne();
    CHECK(std::bit_cast<std::uint32_t>(a.plugin().parameter(0).getValue()) == std::bit_cast<std::uint32_t>(kept));
    CHECK(patchOf(pending) == patchOf(a.save()));
    CHECK(patchOf(pending) != patchOf(programSession(3)));
}

TEST_CASE("Round trips: a save while no load waits holds the rows as they are", "[plugin][state]")
{
    // The same program selected again loads nothing; a save after an edit
    // following a load holds the edit.
    const Instance a{9};
    a.plugin().setCurrentProgram(3);
    a.processOne();
    a.plugin().parameter(0).setValueNotifyingHost(0.123f);
    a.plugin().setCurrentProgram(3);
    const auto saved = a.save();
    const Instance b{10};
    b.restore(saved);
    CHECK(std::bit_cast<std::uint32_t>(b.plugin().parameter(0).getValue()) ==
          std::bit_cast<std::uint32_t>(a.plugin().parameter(0).getValue()));
}

TEST_CASE("Round trips: a restore with the editor open: its next tick shows it, and the session is a closed editor's",
          "[plugin][state][editor]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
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
    CHECK(r.changed > 0);
    std::size_t shownExact = 0;
    for (std::size_t i = 0; i < editor.controlCount(); ++i)
    {
        const bool exact = std::bit_cast<std::uint32_t>(editor.control(i).shown()) ==
                           std::bit_cast<std::uint32_t>(inst.plugin().parameter(i).getValue());
        shownExact += exact ? 1 : 0;
    }
    CHECK(shownExact == editor.controlCount());
    CHECK(editor.view().part == 1);
    CHECK(editor.view().page == 3);
    CHECK_THAT(editor.scale(), Catch::Matchers::WithinULP(1.5f, 0));
    CHECK(inst.save() == closedEditor);
}

TEST_CASE("Round trips: the Standalone's base64 gives back the session's bytes", "[plugin][state]")
{
    juce::MemoryBlock saved;
    {
        const Instance a{14};
        edit(a, 15);
        saved = a.save();
    }
    const auto text = saved.toBase64Encoding();
    juce::MemoryBlock back;
    REQUIRE(back.fromBase64Encoding(text));
    CHECK(back == saved);
    const Instance b{16};
    b.restore(back);
    CHECK(b.save() == saved);
}

TEST_CASE("Round trips: a learned CC stays learned across a restore (the map is the user's, not the session's)",
          "[plugin][state]")
{
    const Instance a{17};
    const Instance b{18};
    a.store->midiMap().arm(0);
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::controllerEvent(1, 30, 100), 0);
    a.plugin().processBlock(buffer, midi);
    REQUIRE(a.store->midiMap().target(30) == 0);
    a.restore(b.save());
    CHECK(a.store->midiMap().target(30) == 0);
}
