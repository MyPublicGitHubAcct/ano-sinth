// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// MIDI program change and bank select as decided (M1.10 task 3, stage 2;
// docs/interop/program-change.md#as-built), on the processor: a selection
// at the start of the event's own block; bank select; the program playing;
// several in one block; a host that runs no message thread; the host told;
// held notes; a slot left and selected again; the two switches; bank
// selects taken before the CC map; every channel; the learned CCs; the
// tracked names; a render with and without the message thread's ticks; no
// allocation; and the message thread selecting while program changes arrive.

#include "allocation_counter.hpp"

#include "bank_layout.hpp"
#include "midi_control.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"
#include "preset_layout.hpp"

#include <anoesis/test/golden.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <memory>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace
{

namespace io = anoesis::interop;
namespace banks = brutalis::banks;
namespace presets = brutalis::presets;
namespace midi = brutalis::midi;

constexpr int block = 64;

bool sameBits(const io::Patch& a, const io::Patch& b)
{
    const auto same = [](float x, float y)
    {
        return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y);
    };
    return a.rows.size() == b.rows.size() && a.cells.size() == b.cells.size() &&
           std::ranges::equal(a.rows, b.rows, same) && std::ranges::equal(a.cells, b.cells, same);
}

std::size_t row(std::string_view id)
{
    const auto& rows = brutalis::parameterTable().rows;
    const auto it = std::ranges::find(rows, id, &brutalis::Row::id);
    REQUIRE(it != rows.end());
    return static_cast<std::size_t>(it - rows.begin());
}

/// A bank whose every slot differs: slot s has Filter A's cutoff at a value
/// of its own, and is named "Slot <s>".
io::Bank distinctBank()
{
    auto b = io::initBank(banks::layout(), presets::layout(), "Distinct");
    const auto cutoff = row("filter.a.cutoff");
    for (std::size_t s = 0; s < banks::slots; ++s)
    {
        b.presets[s].meta.name = "Slot " + std::to_string(s);
        b.presets[s].patch.rows[cutoff] = static_cast<float>(s) / static_cast<float>(banks::slots);
    }
    return b;
}

/// A settings file and a bank file in a temporary folder, removed with it;
/// the processor reads the bank.
struct Instance
{
    juce::File root = juce::File::createTempFile("brutalis-program-change");
    std::unique_ptr<brutalis::SettingsStore> store;
    std::unique_ptr<brutalis::PluginProcessor> processor;
    io::Bank bank = distinctBank();

    Instance()
    {
        REQUIRE(root.createDirectory());
        store = std::make_unique<brutalis::SettingsStore>(root.getChildFile("Brutalis.settings"));
        const brutalis::InstanceSettings settings;
        const brutalis::PluginProcessor::Options options{
            .seed = 3,
            .store = store.get(),
            .settings = settings,
        };
        processor = std::make_unique<brutalis::PluginProcessor>(options);
        const auto file = root.getChildFile("Distinct.brutalisbank");
        const auto text = io::encodeBank(banks::layout(), presets::layout(), bank);
        REQUIRE(io::replaceFileAtomically(file, {text.data(), text.size()}));
        REQUIRE(processor->loadBank(file).found);
        processor->setRateAndBufferSizeDetails(48000.0, block);
        processor->prepareToPlay(48000.0, block);
        idle();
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

    [[nodiscard]] brutalis::PluginProcessor& p() const
    {
        return *processor;
    }

    /// A block with no MIDI.
    void idle() const
    {
        run(juce::MidiBuffer{});
    }

    void run(juce::MidiBuffer midi) const
    {
        juce::AudioBuffer<float> buffer{2, block};
        buffer.clear();
        processor->processBlock(buffer, midi);
    }

    /// The slot's preset as a selection loads it.
    [[nodiscard]] io::Patch slotPatch(std::size_t slot) const
    {
        return presets::partAWins(bank.presets[slot].patch);
    }

    /// An edit of slot playing's Filter A cutoff, by the editor.
    [[nodiscard]] io::Patch edit(float value) const
    {
        const auto cutoff = row("filter.a.cutoff");
        processor->beginDrag(cutoff);
        processor->drag(cutoff, value);
        processor->endDrag(cutoff);
        idle();
        return processor->patch();
    }
};

juce::MidiBuffer programChange(int program, int channel = 1)
{
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::programChange(channel, program), 10);
    return m;
}

juce::MidiBuffer controller(int number, int value)
{
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::controllerEvent(1, number, value), 5);
    return m;
}

juce::MidiBuffer bankThenProgram(int bank, int program)
{
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::controllerEvent(1, 0, bank), 5);
    m.addEvent(juce::MidiMessage::programChange(1, program), 6);
    return m;
}

/// Counts the processor's change messages that name a program change.
struct ProgramChanges final : juce::AudioProcessorListener
{
    int count = 0;

    void audioProcessorParameterChanged(juce::AudioProcessor* /*processor*/, int /*index*/, float /*value*/) override {}
    void audioProcessorChanged(juce::AudioProcessor* /*processor*/, const ChangeDetails& details) override
    {
        count += details.programChanged ? 1 : 0;
    }
};

std::int32_t target(midi::Target t)
{
    return midi::targetNumber(t);
}

} // namespace

TEST_CASE("Program change: program n of the sub-bank playing, at the start of its own block",
          "[plugin][program-change]")
{
    const Instance i;
    i.run(programChange(5));
    // No message thread needed: the slot and its patch at once.
    CHECK(i.p().currentProgram() == 5);
    CHECK(i.p().getCurrentProgram() == 5);
    CHECK(sameBits(i.p().patch(), i.slotPatch(5)));
    CHECK(i.p().selectionsByMidi() == 1);
    // In the sub-bank playing.
    REQUIRE(i.p().selectProgram(300));
    i.idle();
    i.run(programChange(4));
    CHECK(i.p().currentProgram() == 260);
    CHECK(sameBits(i.p().patch(), i.slotPatch(260)));
}

TEST_CASE("Program change: bank select by CC 0, or CC 32 while CC 0 is 0; alone it loads nothing",
          "[plugin][program-change]")
{
    const Instance i;
    i.run(controller(0, 2));
    CHECK(i.p().currentProgram() == 0);
    CHECK(sameBits(i.p().patch(), i.slotPatch(0)));
    i.run(programChange(7));
    CHECK(i.p().currentProgram() == 263);
    // The choice stands.
    i.run(programChange(1));
    CHECK(i.p().currentProgram() == 257);
    // In one block, in order.
    i.run(bankThenProgram(1, 9));
    CHECK(i.p().currentProgram() == 137);
    // CC 32 while CC 0 is 0.
    i.run(controller(0, 0));
    i.run(controller(32, 3));
    i.run(programChange(2));
    CHECK(i.p().currentProgram() == 386);
    // Past the last sub-bank: the last choice stands.
    i.run(controller(0, 9));
    i.run(programChange(0));
    CHECK(i.p().currentProgram() == 384);
    CHECK(sameBits(i.p().patch(), i.slotPatch(384)));
}

TEST_CASE("Program change: the program playing does nothing", "[plugin][program-change]")
{
    const Instance i;
    ProgramChanges heard;
    i.p().addListener(&heard);
    i.run(programChange(5));
    i.p().messageTick();
    CHECK(heard.count == 1);
    const auto edited = i.edit(0.9f);
    i.run(programChange(5));
    i.p().messageTick();
    CHECK(heard.count == 1);
    CHECK(i.p().selectionsByMidi() == 1);
    // The edit plays on.
    CHECK(sameBits(i.p().patch(), edited));
    i.p().removeListener(&heard);
}

TEST_CASE("Program change: of several in one block the last selects, no slot between touched",
          "[plugin][program-change]")
{
    const Instance i;
    const auto edited = i.edit(0.9f);
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::programChange(1, 1), 0);
    m.addEvent(juce::MidiMessage::programChange(1, 2), 20);
    m.addEvent(juce::MidiMessage::programChange(1, 3), 40);
    i.run(m);
    CHECK(i.p().selectionsByMidi() == 1);
    CHECK(i.p().currentProgram() == 3);
    CHECK(sameBits(i.p().patch(), i.slotPatch(3)));
    // The edit in the slot it left; the slots between untouched.
    const auto now = i.p().bank();
    CHECK(sameBits(now.presets[0].patch, edited));
    for (const std::size_t s : {1U, 2U, 3U})
    {
        CHECK(sameBits(now.presets[s].patch, i.bank.presets[s].patch));
    }
}

TEST_CASE("Program change: a host that runs no message thread; the bookkeeping at the next tick",
          "[plugin][program-change]")
{
    const Instance i;
    ProgramChanges heard;
    i.p().addListener(&heard);
    const auto edited = i.edit(0.9f);
    i.run(programChange(5));
    for (int b = 0; b < 100; ++b)
    {
        i.idle();
    }
    CHECK(i.p().currentProgram() == 5);
    CHECK(sameBits(i.p().patch(), i.slotPatch(5)));
    CHECK(heard.count == 0);
    i.p().messageTick();
    CHECK(heard.count == 1);
    i.p().removeListener(&heard);

    // A session saved before any tick holds the new program and the edit
    // left in slot 0.
    const Instance j;
    i.run(programChange(6));
    juce::MemoryBlock state;
    i.p().getStateInformation(state);
    j.p().setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    CHECK(j.p().currentProgram() == 6);
    CHECK(sameBits(j.p().bank().presets[0].patch, edited));
}

TEST_CASE("Program change: the host is told once of each selection", "[plugin][program-change]")
{
    const Instance i;
    ProgramChanges heard;
    i.p().addListener(&heard);
    i.run(programChange(5));
    i.p().messageTick();
    CHECK(heard.count == 1);
    i.p().messageTick();
    CHECK(heard.count == 1);
    i.run(programChange(6));
    i.p().messageTick();
    CHECK(heard.count == 2);
    // Several selections before one tick: told once.
    i.run(programChange(7));
    i.run(programChange(8));
    i.p().messageTick();
    CHECK(heard.count == 3);
    CHECK(i.p().getCurrentProgram() == 8);
    i.p().removeListener(&heard);
}

TEST_CASE("Program change: notes held across a selection keep sounding", "[plugin][program-change]")
{
    const Instance i;
    juce::MidiBuffer chord;
    for (const int key : {48, 55, 60})
    {
        chord.addEvent(juce::MidiMessage::noteOn(1, key, std::uint8_t{100}), 0);
    }
    i.run(chord);
    for (int b = 0; b < 20; ++b)
    {
        i.idle();
    }
    const auto before = i.p().readout().activeNotes;
    REQUIRE(before == 3);
    i.run(programChange(1));
    CHECK(i.p().currentProgram() == 1);
    CHECK(i.p().readout().activeNotes == before);
}

TEST_CASE("Program change: a slot left and selected again before the tick plays its edit", "[plugin][program-change]")
{
    const Instance i;
    const auto edited = i.edit(0.9f);
    i.run(programChange(5));
    i.run(programChange(0));
    CHECK(i.p().currentProgram() == 0);
    CHECK(sameBits(i.p().patch(), edited));
    // And a selection from the message thread too.
    i.run(programChange(5));
    REQUIRE(i.p().selectProgram(0));
    i.idle();
    CHECK(sameBits(i.p().patch(), edited));
}

TEST_CASE("Program change: a load the message thread posted lands first", "[plugin][program-change]")
{
    const Instance i;
    // Selected, its load not yet taken: the block takes it, then the
    // program change; slot 7 keeps its own patch.
    REQUIRE(i.p().selectProgram(7));
    i.run(programChange(9));
    CHECK(i.p().currentProgram() == 9);
    CHECK(sameBits(i.p().patch(), i.slotPatch(9)));
    CHECK(sameBits(i.p().bank().presets[7].patch, i.bank.presets[7].patch));
}

TEST_CASE("Program change: the switch off reads nothing; CC 0 and CC 32 are ordinary CCs", "[plugin][program-change]")
{
    const Instance i;
    auto& store = i.p().settingsStore();
    auto& map = store.midiMap();
    const auto cutoff = row("filter_control.cutoff");
    REQUIRE(store.setProgramChanges(false));
    i.run(bankThenProgram(1, 5));
    CHECK(i.p().currentProgram() == 0);
    CHECK(i.p().selectionsByMidi() == 0);
    // CC 0 is learnable again.
    map.arm(static_cast<std::int32_t>(cutoff));
    i.run(controller(0, 64));
    CHECK(map.target(0) == static_cast<std::int32_t>(cutoff));
    // The learned CCs are ignored.
    REQUIRE(map.assign(20, target(midi::Target::program)));
    i.run(controller(20, 9));
    CHECK(i.p().currentProgram() == 0);
    // A host's own selection is never affected.
    i.p().setCurrentProgram(9);
    CHECK(i.p().currentProgram() == 9);
    // On again.
    REQUIRE(store.setProgramChanges(true));
    i.run(programChange(3));
    CHECK(i.p().currentProgram() == 3);
}

TEST_CASE("Program change: bank selects are taken before the CC map", "[plugin][program-change]")
{
    const Instance i;
    auto& store = i.p().settingsStore();
    auto& map = store.midiMap();
    const auto cutoff = row("filter_control.cutoff");
    const auto before = i.p().parameter(cutoff).getValue();
    // Mapped, CC 0 moves nothing while bank select is on.
    REQUIRE(map.assign(0, static_cast<std::int32_t>(cutoff)));
    i.run(controller(0, 100));
    CHECK(std::bit_cast<std::uint32_t>(i.p().parameter(cutoff).getValue()) == std::bit_cast<std::uint32_t>(before));
    i.run(programChange(2));
    // CC 0 = 100 names no sub-bank: program 2 of the one playing.
    CHECK(i.p().currentProgram() == 2);
    // Not learnable.
    map.arm(static_cast<std::int32_t>(row("filter_control.resonance")));
    i.run(controller(32, 1));
    CHECK(map.target(32) == io::CcMap::none);
    map.disarm();

    // Bank select off: CC 0 is an ordinary CC, and a program change is
    // program n of the sub-bank playing.
    REQUIRE(store.setBankSelect(false));
    i.run(controller(0, 100));
    CHECK(std::bit_cast<std::uint32_t>(i.p().parameter(cutoff).getValue()) != std::bit_cast<std::uint32_t>(before));
    REQUIRE(i.p().selectProgram(300));
    i.idle();
    i.run(bankThenProgram(1, 4));
    CHECK(i.p().currentProgram() == 260);
}

TEST_CASE("Program change: every channel", "[plugin][program-change]")
{
    const Instance i;
    i.run(programChange(5, 2));
    CHECK(i.p().currentProgram() == 5);
    i.run(programChange(6, 16));
    CHECK(i.p().currentProgram() == 6);
}

TEST_CASE("Program change: the CCs learned to the program, the bank and the two steps", "[plugin][program-change]")
{
    const Instance i;
    auto& map = i.p().settingsStore().midiMap();
    REQUIRE(map.assign(20, target(midi::Target::program)));
    REQUIRE(map.assign(21, target(midi::Target::bank)));
    REQUIRE(map.assign(22, target(midi::Target::programNext)));
    REQUIRE(map.assign(23, target(midi::Target::programPrevious)));
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::controllerEvent(1, 21, 3), 0);
    m.addEvent(juce::MidiMessage::controllerEvent(1, 20, 17), 1);
    i.run(m);
    CHECK(i.p().currentProgram() == (3 * 128) + 17);
    // The processor keeps their values, as M1.9 task 5 built it.
    CHECK(i.p().learnedBank() == 3);
    CHECK(i.p().learnedProgram() == 17);
    // A step on each rise to 64 or above.
    i.run(controller(22, 127));
    CHECK(i.p().currentProgram() == 402);
    i.run(controller(22, 100));
    CHECK(i.p().currentProgram() == 402);
    i.run(controller(22, 0));
    i.run(controller(22, 127));
    CHECK(i.p().currentProgram() == 403);
    i.run(controller(23, 127));
    CHECK(i.p().currentProgram() == 402);
    // Wrapping the bank.
    REQUIRE(i.p().selectProgram(0));
    i.idle();
    i.run(controller(23, 0));
    i.run(controller(23, 127));
    CHECK(i.p().currentProgram() == 511);
    CHECK(sameBits(i.p().patch(), i.slotPatch(511)));
}

TEST_CASE("Program change: the switches persist; the names are tracked", "[plugin][program-change]")
{
    const auto root = juce::File::createTempFile("brutalis-program-switches");
    REQUIRE(root.createDirectory());
    const auto file = root.getChildFile("Brutalis.settings");
    {
        brutalis::SettingsStore store{file};
        CHECK(store.respondsToProgramChanges());
        CHECK(store.readsBankSelect());
        REQUIRE(store.setProgramChanges(false));
        REQUIRE(store.setBankSelect(false));
    }
    {
        const brutalis::SettingsStore store{file};
        CHECK_FALSE(store.respondsToProgramChanges());
        CHECK_FALSE(store.readsBankSelect());
    }
    // The new targets in the saved map, and back.
    for (const auto t : {midi::Target::programNext, midi::Target::programPrevious})
    {
        CHECK(midi::targetOf(midi::targetName(target(t))) == target(t));
    }
    (void)root.deleteRecursively();

    std::ifstream in{anoesis::test::defaultGoldenDirectory() / "parameters" / "program_change_names.txt"};
    REQUIRE(in.good());
    std::set<std::pair<std::string, std::string>> list;
    std::string line;
    while (std::getline(in, line))
    {
        if (line.empty() || line.front() == '#')
        {
            continue;
        }
        std::istringstream fields{line};
        std::pair<std::string, std::string> e;
        fields >> e.first >> e.second;
        CHECK(list.insert(e).second);
    }
    const std::set<std::pair<std::string, std::string>> names{
        {"setting", std::string{brutalis::SettingsStore::programChangesKey}},
        {"setting", std::string{brutalis::SettingsStore::bankSelectKey}},
        {"target", midi::targetName(target(midi::Target::program))},
        {"target", midi::targetName(target(midi::Target::bank))},
        {"target", midi::targetName(target(midi::Target::programNext))},
        {"target", midi::targetName(target(midi::Target::programPrevious))},
    };
    // A new name: append "<kind> <name>" to
    // tests/golden/parameters/program_change_names.txt; one removed or
    // renamed: names are permanent once released.
    CHECK(list == names);
}

TEST_CASE("Program change: a render with the message thread's ticks after every block and with none",
          "[plugin][program-change]")
{
    // The same MIDI into two instances: one whose message thread ticks after
    // every block (a live performance), one whose never does (an offline
    // render far faster than real time). The same to the bit.
    const Instance live;
    const Instance render;
    std::array<std::vector<float>, 2> outputs;
    for (int b = 0; b < 300; ++b)
    {
        juce::MidiBuffer m;
        if (b % 40 == 0)
        {
            m.addEvent(juce::MidiMessage::noteOn(1, 48 + (b % 12), std::uint8_t{100}), 3);
        }
        if (b % 40 == 30)
        {
            m.addEvent(juce::MidiMessage::noteOff(1, 48 + ((b - 30) % 12)), 7);
        }
        if (b % 25 == 10)
        {
            m.addEvent(juce::MidiMessage::controllerEvent(1, 74, (b * 7) % 128), 20); // an edit to keep
        }
        if (b % 50 == 17)
        {
            m.addEvent(juce::MidiMessage::controllerEvent(1, 0, (b / 50) % 4), 30);
            m.addEvent(juce::MidiMessage::programChange(1, (b * 3) % 128), 31);
        }
        if (b % 50 == 42)
        {
            m.addEvent(juce::MidiMessage::programChange(1, 0), 50); // back to a slot left, its edit
        }
        std::size_t k = 0;
        for (const auto* inst : {&live, &render})
        {
            juce::AudioBuffer<float> buffer{2, block};
            buffer.clear();
            auto copy = m;
            inst->p().processBlock(buffer, copy);
            for (int ch = 0; ch < 2; ++ch)
            {
                outputs[k].insert(outputs[k].end(), buffer.getReadPointer(ch), buffer.getReadPointer(ch) + block);
            }
            ++k;
        }
        live.p().messageTick();
    }
    REQUIRE(live.p().selectionsByMidi() > 4);
    CHECK(live.p().selectionsByMidi() == render.p().selectionsByMidi());
    CHECK(live.p().currentProgram() == render.p().currentProgram());
    CHECK(std::ranges::equal(outputs[0], outputs[1], [](float x, float y)
                             { return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y); }));
}

TEST_CASE("Program change: nothing allocates on the audio thread at a program change", "[plugin][program-change]")
{
    const Instance i;
    auto& map = i.p().settingsStore().midiMap();
    REQUIRE(map.assign(22, target(midi::Target::programNext)));
    (void)i.edit(0.9f); // an edit to keep
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::controllerEvent(1, 0, 2), 0);
    m.addEvent(juce::MidiMessage::controllerEvent(1, 32, 1), 1);
    m.addEvent(juce::MidiMessage::programChange(1, 7), 2);
    juce::MidiBuffer step;
    step.addEvent(juce::MidiMessage::controllerEvent(1, 22, 127), 0);
    juce::AudioBuffer<float> buffer{2, block};
    std::size_t allocations = 0;
    {
        const anoesis::test::AllocationCounter counter;
        i.p().processBlock(buffer, m);
        i.p().processBlock(buffer, step);
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(i.p().currentProgram() == 264);
}

TEST_CASE("Program change: the message thread selecting while program changes arrive", "[plugin][program-change]")
{
    const Instance i;
    std::atomic<bool> done{false};
    std::thread audio{
        [&]
        {
            std::mt19937 random{7}; // NOLINT(bugprone-random-generator-seed): a fixed seed, so a failure repeats
            for (int b = 0; b < 3000; ++b)
            {
                juce::MidiBuffer m;
                if (b % 3 == 0)
                {
                    m.addEvent(juce::MidiMessage::controllerEvent(1, 0, static_cast<int>(random() % 4)), 0);
                    m.addEvent(juce::MidiMessage::programChange(1, static_cast<int>(random() % 128)), 1);
                }
                if (b % 11 == 0)
                {
                    m.addEvent(juce::MidiMessage::noteOn(1, 60, std::uint8_t{90}), 3);
                }
                if (b % 11 == 5)
                {
                    m.addEvent(juce::MidiMessage::noteOff(1, 60), 3);
                }
                i.run(m);
            }
            done.store(true, std::memory_order_release);
        }};
    std::mt19937 random{5}; // NOLINT(bugprone-random-generator-seed): a fixed seed, so a failure repeats
    std::size_t round = 0;
    while (!done.load(std::memory_order_acquire))
    {
        (void)i.p().selectProgram(random() % banks::slots);
        i.p().messageTick();
        if (round % 5 == 0)
        {
            juce::MemoryBlock state;
            i.p().getStateInformation(state);
            (void)i.p().bank();
        }
        ++round;
        std::this_thread::yield();
    }
    audio.join();
    i.p().messageTick();
    i.idle();
    // Nothing was edited: every slot as its file holds it, and the patch
    // playing the slot playing's.
    const auto now = i.p().bank();
    std::size_t changed = 0;
    for (std::size_t s = 0; s < banks::slots; ++s)
    {
        changed += sameBits(now.presets[s].patch, i.bank.presets[s].patch) ? 0U : 1U;
    }
    CHECK(changed == 0);
    CHECK(sameBits(i.p().patch(), i.slotPatch(i.p().currentProgram())));
    CHECK(i.p().selectionsByMidi() > 100); // both threads selected
    CHECK(round > 1);
}
