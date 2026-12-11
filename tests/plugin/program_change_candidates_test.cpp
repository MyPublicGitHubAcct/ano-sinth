// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Program change on Brutalis (M1.10 task 3, stage 1;
// docs/interop/program-change.md): the router of program_change_router.hpp
// on the processor as task 2 built it (stage 2's own selection switched off
// in it: docs/interop/program-change.md#as-built). A program change selecting program n
// of the sub-bank bank select chose; the load landing after the message
// thread's tick, or in the event's own block; several changes in one block;
// a host that runs no message thread; the host told; notes held across a
// change; the switch; the learned CCs; and the two threads at once.

#include "program_change_router.hpp"

#include "bank_layout.hpp"
#include "midi_control.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"
#include "preset_layout.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace
{

namespace io = anoesis::interop;
namespace pc = anoesis::test::program_change;
namespace pr = anoesis::test::program_router;
namespace banks = brutalis::banks;
namespace presets = brutalis::presets;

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
        // The processor as built selects on a program change itself (stage
        // 2, docs/interop/program-change.md#as-built): off, so the router's
        // candidates are measured alone, as stage 1 measured them.
        REQUIRE(store->setProgramChanges(false));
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
    void idle(pr::Router* router = nullptr) const
    {
        run(juce::MidiBuffer{}, router);
    }

    void run(juce::MidiBuffer midi, pr::Router* router = nullptr) const
    {
        juce::AudioBuffer<float> buffer{2, block};
        buffer.clear();
        if (router != nullptr)
        {
            router->audio(midi);
        }
        processor->processBlock(buffer, midi);
    }

    /// The slot's preset as a selection loads it.
    [[nodiscard]] io::Patch slotPatch(std::size_t slot) const
    {
        return presets::partAWins(bank.presets[slot].patch);
    }
};

/// The recommended options.
pc::Options defaults()
{
    return pc::Options{};
}

/// The slot each rule gives program 4 after CC 0 = 1, with slot 300 playing.
std::size_t expectedSlot(pc::Selects rule)
{
    switch (rule)
    {
    case pc::Selects::firstSubBank:
        return 4;
    case pc::Selects::currentSubBank:
        return 260;
    case pc::Selects::bankSelect:
        break;
    }
    return 132;
}

juce::MidiBuffer programChange(int program, int channel = 1)
{
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::programChange(channel, program), 10);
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

} // namespace

TEST_CASE("Program change: with the processor's switch off, a program change does nothing", "[plugin][program-change]")
{
    const Instance i;
    i.run(programChange(5));
    i.p().messageTick();
    i.idle();
    CHECK(i.p().currentProgram() == 0);
    CHECK(sameBits(i.p().patch(), i.slotPatch(0)));
}

TEST_CASE("Program change: program n of the sub-bank bank select chose, through the timer", "[plugin][program-change]")
{
    const Instance i;
    pr::Router router{i.p(), defaults(), pr::HandOff::timer};
    i.run(programChange(5), &router);
    // Nothing until the message thread's tick.
    CHECK(i.p().currentProgram() == 0);
    i.idle(&router);
    CHECK(i.p().currentProgram() == 0);
    router.tick();
    CHECK(i.p().currentProgram() == 5);
    // The load lands at the next block.
    CHECK_FALSE(sameBits(i.p().patch(), i.slotPatch(5)));
    i.idle(&router);
    CHECK(sameBits(i.p().patch(), i.slotPatch(5)));

    // CC 0 = 2, then program 7: slot 2 x 128 + 7.
    i.run(bankThenProgram(2, 7), &router);
    router.tick();
    i.idle(&router);
    CHECK(i.p().currentProgram() == 263);
    CHECK(sameBits(i.p().patch(), i.slotPatch(263)));
    // The choice stands.
    i.run(programChange(1), &router);
    router.tick();
    CHECK(i.p().currentProgram() == 257);
    CHECK(router.selections() == 3);
}

TEST_CASE("Program change: the three rules on Brutalis's bank", "[plugin][program-change]")
{
    for (const auto rule : {pc::Selects::firstSubBank, pc::Selects::currentSubBank, pc::Selects::bankSelect})
    {
        const Instance i;
        REQUIRE(i.p().selectProgram(300)); // sub-bank 2
        i.idle();
        pr::Router router{i.p(), {.selects = rule}, pr::HandOff::timer};
        i.run(bankThenProgram(1, 4), &router);
        router.tick();
        CHECK(i.p().currentProgram() == expectedSlot(rule));
    }
}

TEST_CASE("Program change: before the block, the load lands in the event's own block", "[plugin][program-change]")
{
    const Instance i;
    pr::Router router{i.p(), defaults(), pr::HandOff::beforeBlock};
    const auto loads = i.p().loadsByAudio();
    i.run(programChange(9), &router);
    CHECK(i.p().loadsByAudio() == loads + 1);
    CHECK(i.p().currentProgram() == 9);
    CHECK(sameBits(i.p().patch(), i.slotPatch(9)));
}

TEST_CASE("Program change: several in one block, the last; no slot between is touched", "[plugin][program-change]")
{
    const Instance i;
    // An edit in slot 0, kept there when the program changes.
    const auto cutoff = row("filter.a.cutoff");
    i.p().beginDrag(cutoff);
    i.p().drag(cutoff, 0.9f);
    i.p().endDrag(cutoff);
    i.idle();
    const auto edited = i.p().patch();

    pr::Router router{i.p(), defaults(), pr::HandOff::timer};
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::programChange(1, 1), 0);
    m.addEvent(juce::MidiMessage::programChange(1, 2), 20);
    m.addEvent(juce::MidiMessage::programChange(1, 3), 40);
    i.run(m, &router);
    // And two more blocks' worth before the tick.
    i.run(programChange(4), &router);
    i.run(programChange(6), &router);
    router.tick();
    i.idle(&router);
    CHECK(router.selections() == 1);
    CHECK(router.replaced() == 4);
    CHECK(i.p().currentProgram() == 6);
    CHECK(sameBits(i.p().patch(), i.slotPatch(6)));
    const auto now = i.p().bank();
    CHECK(sameBits(now.presets[0].patch, edited));
    for (const std::size_t s : {1U, 2U, 3U, 4U})
    {
        CHECK(sameBits(now.presets[s].patch, i.bank.presets[s].patch));
    }
}

TEST_CASE("Program change: a host that runs no message thread", "[plugin][program-change]")
{
    const Instance timer;
    pr::Router viaTimer{timer.p(), defaults(), pr::HandOff::timer};
    timer.run(programChange(5), &viaTimer);
    for (int b = 0; b < 100; ++b)
    {
        timer.idle(&viaTimer);
    }
    CHECK(timer.p().currentProgram() == 0);

    const Instance inBlock;
    pr::Router viaBlock{inBlock.p(), defaults(), pr::HandOff::beforeBlock};
    inBlock.run(programChange(5), &viaBlock);
    CHECK(inBlock.p().currentProgram() == 5);
}

TEST_CASE("Program change: the host is told of each selection, once", "[plugin][program-change]")
{
    const Instance i;
    ProgramChanges heard;
    i.p().addListener(&heard);
    pr::Router router{i.p(), defaults(), pr::HandOff::timer};
    i.run(programChange(5), &router);
    router.tick();
    CHECK(heard.count == 1);
    i.run(programChange(5), &router); // the program playing: nothing
    router.tick();
    CHECK(heard.count == 1);
    i.run(programChange(6), &router);
    router.tick();
    CHECK(heard.count == 2);
    CHECK(i.p().getCurrentProgram() == 6);
    i.p().removeListener(&heard);
}

TEST_CASE("Program change: notes held across a change keep sounding", "[plugin][program-change]")
{
    const Instance i;
    pr::Router router{i.p(), defaults(), pr::HandOff::timer};
    juce::MidiBuffer chord;
    for (const int key : {48, 55, 60})
    {
        chord.addEvent(juce::MidiMessage::noteOn(1, key, std::uint8_t{100}), 0);
    }
    i.run(chord, &router);
    for (int b = 0; b < 20; ++b)
    {
        i.idle(&router);
    }
    const auto before = i.p().readout().activeNotes;
    REQUIRE(before == 3);
    i.run(programChange(1), &router);
    router.tick();
    i.idle(&router);
    CHECK(i.p().currentProgram() == 1);
    CHECK(i.p().readout().activeNotes == before);
}

TEST_CASE("Program change: the switch off reads nothing", "[plugin][program-change]")
{
    const Instance i;
    pr::Router router{i.p(), {.respond = false}, pr::HandOff::timer};
    i.run(bankThenProgram(1, 5), &router);
    router.tick();
    CHECK(i.p().currentProgram() == 0);
    CHECK(router.selections() == 0);
}

TEST_CASE("Program change: a channel of its own", "[plugin][program-change]")
{
    const Instance i;
    pr::Router router{i.p(), {.channel = 2}, pr::HandOff::timer};
    i.run(programChange(5, 1), &router);
    router.tick();
    CHECK(i.p().currentProgram() == 0);
    i.run(programChange(5, 2), &router);
    router.tick();
    CHECK(i.p().currentProgram() == 5);
}

TEST_CASE("Program change: the CCs learned to the program and the bank", "[plugin][program-change]")
{
    const Instance i;
    auto& map = i.p().settingsStore().midiMap();
    REQUIRE(map.assign(20, brutalis::midi::targetNumber(brutalis::midi::Target::program)));
    REQUIRE(map.assign(21, brutalis::midi::targetNumber(brutalis::midi::Target::bank)));
    pr::Router router{i.p(), defaults(), pr::HandOff::timer};
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::controllerEvent(1, 21, 3), 0);
    m.addEvent(juce::MidiMessage::controllerEvent(1, 20, 17), 1);
    i.run(m, &router);
    router.tick();
    CHECK(i.p().currentProgram() == (3 * 128) + 17);
    // The processor keeps their values, as M1.9 task 5 built it.
    CHECK(i.p().learnedBank() == 3);
    CHECK(i.p().learnedProgram() == 17);
}

TEST_CASE("Program change: the audio and message threads at once", "[plugin][program-change]")
{
    const Instance i;
    pr::Router router{i.p(), defaults(), pr::HandOff::timer};
    std::atomic<bool> done{false};
    std::atomic<int> lastSlot{0};
    std::thread audio{
        [&]
        {
            std::mt19937 random{7}; // NOLINT(bugprone-random-generator-seed): a fixed seed, so a failure repeats
            for (int b = 0; b < 3000; ++b)
            {
                juce::MidiBuffer m;
                if (b % 7 == 0)
                {
                    const auto bank = static_cast<int>(random() % 4);
                    const auto program = static_cast<int>(random() % 128);
                    m.addEvent(juce::MidiMessage::controllerEvent(1, 0, bank), 0);
                    m.addEvent(juce::MidiMessage::programChange(1, program), 1);
                    lastSlot.store((bank * 128) + program, std::memory_order_relaxed);
                }
                if (b % 11 == 0)
                {
                    m.addEvent(juce::MidiMessage::noteOn(1, 60, std::uint8_t{90}), 3);
                }
                if (b % 11 == 5)
                {
                    m.addEvent(juce::MidiMessage::noteOff(1, 60), 3);
                }
                i.run(m, &router);
            }
            done.store(true, std::memory_order_release);
        }};
    while (!done.load(std::memory_order_acquire))
    {
        router.tick();
        i.p().messageTick();
        std::this_thread::yield();
    }
    audio.join();
    router.tick();
    i.idle();
    CHECK(i.p().currentProgram() == static_cast<std::size_t>(lastSlot.load()));
    CHECK(sameBits(i.p().patch(), i.slotPatch(i.p().currentProgram())));
}
