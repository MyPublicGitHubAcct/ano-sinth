// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The preset and panel actions as decided (M1.10 task 4, stage 2;
// docs/interop/preset-actions.md#as-built), on the processor: Clear;
// Randomize's balanced scope; Reset to the preset last loaded into the slot;
// edited by the rows no lock holds; Copy, Paste, Insert and Delete within
// the sub-bank, a MIDI program change then selecting what the slot holds;
// the panel menus; Copy to Part and Copy To; the rename rule; the
// references in the session; the tracked names; and the bank's edits on
// the message thread while program changes arrive.

#include "locking.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"
#include "preset_actions.hpp"
#include "preset_layout.hpp"
#include "session_layout.hpp"
#include "system_clipboard.hpp"

#include <anoesis/test/golden.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <memory>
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
namespace actions = brutalis::actions;

constexpr int block = 64;

bool sameFloat(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

bool sameBits(const io::Patch& a, const io::Patch& b)
{
    return a.rows.size() == b.rows.size() && a.cells.size() == b.cells.size() &&
           std::ranges::equal(a.rows, b.rows, sameFloat) && std::ranges::equal(a.cells, b.cells, sameFloat);
}

std::size_t row(std::string_view id)
{
    const auto r = brutalis::rowIndex(id);
    REQUIRE(r.has_value());
    return r.value_or(0);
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
/// the processor reads the bank, and its clipboard is in memory.
struct Instance
{
    juce::File root = juce::File::createTempFile("brutalis-preset-actions");
    std::unique_ptr<brutalis::SettingsStore> store;
    io::MemoryClipboard clipboard;
    std::unique_ptr<brutalis::PluginProcessor> processor;
    io::Bank bank = distinctBank();
    juce::File bankFile;

    explicit Instance(std::uint64_t seed = 3)
    {
        REQUIRE(root.createDirectory());
        store = std::make_unique<brutalis::SettingsStore>(root.getChildFile("Brutalis.settings"));
        processor = make(seed);
        bankFile = root.getChildFile("Distinct.brutalisbank");
        const auto text = io::encodeBank(banks::layout(), presets::layout(), bank);
        REQUIRE(io::replaceFileAtomically(bankFile, {text.data(), text.size()}));
        REQUIRE(processor->loadBank(bankFile).found);
        prepare(*processor);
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

    [[nodiscard]] std::unique_ptr<brutalis::PluginProcessor> make(std::uint64_t seed)
    {
        const brutalis::InstanceSettings settings;
        const brutalis::PluginProcessor::Options options{
            .seed = seed,
            .store = store.get(),
            .settings = settings,
            .clipboard = &clipboard,
        };
        return std::make_unique<brutalis::PluginProcessor>(options);
    }

    static void prepare(brutalis::PluginProcessor& p)
    {
        p.setRateAndBufferSizeDetails(48000.0, block);
        p.prepareToPlay(48000.0, block);
        run(p, juce::MidiBuffer{});
    }

    static void run(brutalis::PluginProcessor& p, juce::MidiBuffer midi)
    {
        juce::AudioBuffer<float> buffer{2, block};
        buffer.clear();
        p.processBlock(buffer, midi);
    }

    [[nodiscard]] brutalis::PluginProcessor& p() const
    {
        return *processor;
    }

    /// A block with no MIDI: a load posted is taken.
    void idle() const
    {
        run(*processor, juce::MidiBuffer{});
    }

    /// The slot's preset as a selection loads it.
    [[nodiscard]] io::Patch slotPatch(std::size_t slot) const
    {
        return presets::partAWins(bank.presets[slot].patch);
    }

    /// An edit of a row by the editor, taken by a block.
    void edit(std::string_view id, float value) const
    {
        const auto r = row(id);
        processor->beginDrag(r);
        processor->drag(r, value);
        processor->endDrag(r);
        idle();
    }
};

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

/// A row's value in its own units.
float valueOf(const io::Patch& p, std::string_view id)
{
    const auto r = row(id);
    return brutalis::rowValueOf(brutalis::parameterTable().rows[r], p.rows[r]);
}

} // namespace

TEST_CASE("Preset actions: Clear loads the init patch over the locks and names the slot Init", "[plugin][actions]")
{
    const Instance in;
    auto& p = in.p();
    REQUIRE(p.selectProgram(5));
    in.idle();
    auto locks = p.locks();
    locks.setRow(row("filter.a.cutoff"), true);
    p.setLocks(locks);
    CHECK_FALSE(p.edited());

    p.clear();
    in.idle();
    auto expected = brutalis::initPatch();
    expected.rows[row("filter.a.cutoff")] = in.slotPatch(5).rows[row("filter.a.cutoff")];
    CHECK(sameBits(p.patch(), expected));
    CHECK(p.programName(5) == "Init");
    // The slot's preset differs from the init patch only in the locked row,
    // which Clear kept: nothing is edited. Unlocked, Clear takes it too.
    CHECK_FALSE(p.edited());
    locks.setRow(row("filter.a.cutoff"), false);
    p.setLocks(locks);
    p.clear();
    in.idle();
    CHECK(sameBits(p.patch(), brutalis::initPatch()));
    CHECK(p.edited());

    // Reset gives the slot back, its name included.
    p.resetPreset();
    in.idle();
    CHECK(sameBits(p.patch(), in.slotPatch(5)));
    CHECK(p.programName(5) == "Slot 5");
    CHECK_FALSE(p.edited());
}

TEST_CASE("Preset actions: Randomize, the balanced scope, from the instance's seed", "[plugin][actions]")
{
    const Instance in{11};
    const Instance same{11};
    const Instance other{12};
    auto& p = in.p();
    const auto before = p.patch();
    std::vector<io::Patch> drawn;
    for (int i = 0; i < 40; ++i)
    {
        p.randomize();
        in.idle();
        drawn.push_back(p.patch());
        const auto& now = drawn.back();
        // Every value one a preset holds exactly.
        io::Preset preset;
        preset.patch = now;
        const auto text = io::encodePreset(presets::layout(), preset);
        const auto back =
            io::decodePreset(presets::layout(), std::span<const char>{text.data(), text.size()}, presets::migrations());
        REQUIRE(back.preset.has_value());
        REQUIRE(sameBits(back.preset.value_or(io::Preset{}).patch, now));
        // The setup rows and the link kept.
        for (const auto* const id : {"main.volume", "voice.polyphony", "voice.bend_range", "tempo.sync"})
        {
            CAPTURE(id);
            REQUIRE(sameFloat(now.rows[row(id)], before.rows[row(id)]));
        }
        REQUIRE(sameFloat(now.cells[brutalis::linkCell], before.cells[brutalis::linkCell]));
        // Guarded: both filters have an input, the attacks are short.
        REQUIRE(now.rows[row("filter.a.input")] <= 0.5f);
        REQUIRE(now.rows[row("filter.b.input")] <= 0.5f);
        REQUIRE(now.rows[row("amp_env.a.attack")] <= 0.3f);
        // Balanced: the oscillators sounding total at most one at full Volume.
        float total = 0.0f;
        for (const auto* const osc : {"osc.a1", "osc.a2", "osc.b1", "osc.b2"})
        {
            if (valueOf(now, std::string{osc} + ".voices") >= 1.0f)
            {
                total += now.rows[row(std::string{osc} + ".volume")];
            }
        }
        REQUIRE(total <= 1.0f + 1e-6f);
        // The name kept.
        REQUIRE(p.programName(0) == "Slot 0");
    }
    // A new draw each time; the same seed, the same draws.
    CHECK_FALSE(sameBits(drawn[0], drawn[1]));
    same.p().randomize();
    same.idle();
    CHECK(sameBits(same.p().patch(), drawn[0]));
    other.p().randomize();
    other.idle();
    CHECK_FALSE(sameBits(other.p().patch(), drawn[0]));

    SECTION("with the link on, part B's amp envelope is part A's")
    {
        p.setAmpLink(true);
        in.idle();
        for (int i = 0; i < 10; ++i)
        {
            p.randomize();
            in.idle();
            const auto now = p.patch();
            CHECK(now.cells[brutalis::linkCell] >= 0.5f);
            for (const auto* const k : {"attack", "decay", "sustain", "release"})
            {
                CHECK(sameFloat(now.rows[row(std::string{"amp_env.a."} + k)],
                                now.rows[row(std::string{"amp_env.b."} + k)]));
            }
        }
    }
    SECTION("a locked panel is kept")
    {
        auto locks = p.locks();
        REQUIRE(locks.setGroup("panel.arp", true));
        p.setLocks(locks);
        const auto held = p.patch();
        p.randomize();
        in.idle();
        const auto now = p.patch();
        for (std::size_t r = 0; r < now.rows.size(); ++r)
        {
            if (std::string_view{brutalis::parameterTable().rows[r].id}.starts_with("arp."))
            {
                REQUIRE(sameFloat(now.rows[r], held.rows[r]));
            }
        }
    }
}

TEST_CASE("Preset actions: Reset to the preset last loaded into the slot", "[plugin][actions]")
{
    Instance in;
    auto& p = in.p();

    SECTION("the bank's preset, after edits, a selection away and back")
    {
        REQUIRE(p.selectProgram(9));
        in.idle();
        in.edit("filter.a.cutoff", 0.123f);
        REQUIRE(p.selectProgram(10));
        in.idle();
        REQUIRE(p.selectProgram(9));
        in.idle();
        CHECK(p.edited());
        p.resetPreset();
        in.idle();
        CHECK(sameBits(p.patch(), in.slotPatch(9)));
        CHECK_FALSE(p.edited());
    }
    SECTION("a preset file loaded into the slot")
    {
        io::Preset dropped;
        dropped.meta.name = "Dropped";
        dropped.patch = brutalis::initPatch();
        dropped.patch.rows[row("filter.b.cutoff")] = 0.25f;
        const auto file = in.root.getChildFile("Dropped.brutalispreset");
        const auto text = io::encodePreset(presets::layout(), dropped);
        REQUIRE(file.replaceWithText(juce::String::fromUTF8(text.data(), static_cast<int>(text.size()))));
        const std::vector files{file};
        (void)p.loadPresetFiles(files);
        in.idle();
        in.edit("filter.a.cutoff", 0.9f);
        p.resetPreset();
        in.idle();
        CHECK(sameBits(p.patch(), presets::partAWins(dropped.patch)));
        CHECK(p.programName(0) == "Dropped");
        CHECK(p.reference(0).meta.name == "Dropped");
    }
    SECTION("a preset's bytes loaded")
    {
        io::Preset loaded;
        loaded.meta.name = "Loaded";
        loaded.patch = brutalis::initPatch();
        loaded.patch.rows[row("filter.b.cutoff")] = 0.75f;
        const auto text = io::encodePreset(presets::layout(), loaded);
        REQUIRE(p.loadPreset(std::span<const char>{text.data(), text.size()}).preset.has_value());
        in.idle();
        CHECK(p.programName(0) == "Loaded");
        CHECK_FALSE(p.edited());
        in.edit("filter.a.cutoff", 0.9f);
        CHECK(p.edited());
        p.resetPreset();
        in.idle();
        CHECK(sameBits(p.patch(), presets::partAWins(loaded.patch)));
    }
    SECTION("a bank saved: every slot's reference what was saved")
    {
        in.edit("filter.a.cutoff", 0.4f);
        REQUIRE(p.saveBank(in.root.getChildFile("Saved.brutalisbank")));
        CHECK_FALSE(p.edited());
        in.edit("filter.a.cutoff", 0.6f);
        p.resetPreset();
        in.idle();
        CHECK(sameFloat(p.patch().rows[row("filter.a.cutoff")], 0.4f));
    }
    SECTION("a bank loaded: the references are its presets")
    {
        const auto file = in.root.getChildFile("Saved.brutalisbank");
        in.edit("filter.a.cutoff", 0.4f);
        REQUIRE(p.saveBank(file));
        REQUIRE(p.loadBank(in.bankFile).found);
        in.idle();
        CHECK(sameBits(p.reference(0).patch, in.bank.presets[0].patch));
    }
}

TEST_CASE("Preset actions: edited by the rows and menus no lock holds", "[plugin][actions]")
{
    const Instance in;
    auto& p = in.p();
    REQUIRE(p.selectProgram(3));
    in.idle();
    CHECK_FALSE(p.edited());

    // A locked row the preset doesn't set: no edit.
    auto locks = p.locks();
    locks.setRow(row("main.volume"), true);
    p.setLocks(locks);
    in.edit("main.volume", 0.5f);
    REQUIRE(p.selectProgram(4));
    in.idle();
    CHECK_FALSE(sameFloat(p.patch().rows[row("main.volume")], in.slotPatch(4).rows[row("main.volume")]));
    CHECK_FALSE(p.edited());

    // An unlocked row, and a menu.
    in.edit("filter.a.cutoff", 0.9f);
    CHECK(p.edited());
    p.resetPreset();
    in.idle();
    CHECK_FALSE(p.edited());
    p.setDestination(0, anoesis::dsp::modulation::Destination{1});
    in.idle();
    CHECK(p.edited());
}

TEST_CASE("Preset actions: Copy, Paste, Insert and Delete within the sub-bank", "[plugin][actions]")
{
    Instance in;
    auto& p = in.p();
    ProgramChanges told;
    p.addListener(&told);

    REQUIRE(p.selectProgram(130));
    in.idle();
    in.edit("filter.b.cutoff", 0.31f);
    p.copyPreset();
    const auto copied = in.clipboard.get();
    {
        const auto read = io::decodePreset(presets::layout(), std::span<const char>{copied.data(), copied.size()},
                                           presets::migrations());
        REQUIRE(read.preset.has_value());
        CHECK(read.preset.value_or(io::Preset{}).meta.name == "Slot 130");
        CHECK(sameBits(read.preset.value_or(io::Preset{}).patch, p.patch()));
    }
    const auto edited = p.patch();

    SECTION("Paste overwrites the current slot, which plays it")
    {
        REQUIRE(p.selectProgram(140));
        in.idle();
        told.count = 0;
        CHECK(p.pastePreset());
        in.idle();
        CHECK(told.count == 1);
        CHECK(p.programName(140) == "Slot 130");
        CHECK(sameBits(p.patch(), edited));
        CHECK_FALSE(p.edited());
        CHECK(p.reference(140).meta.name == "Slot 130");
        // The neighbours stay.
        CHECK(p.programName(141) == "Slot 141");
    }
    SECTION("Insert shifts the sub-bank one later, its last preset dropped")
    {
        REQUIRE(p.selectProgram(200));
        in.idle();
        CHECK(p.insertPreset());
        in.idle();
        CHECK(p.programName(200) == "Slot 130");
        CHECK(p.programName(201) == "Slot 200");
        CHECK(p.programName(255) == "Slot 254");
        CHECK(p.programName(256) == "Slot 256");
        CHECK(p.programName(199) == "Slot 199");
        CHECK(sameBits(p.patch(), edited));
        // The references move with their presets: Reset at 201 is slot 200's.
        CHECK(p.reference(201).meta.name == "Slot 200");
        REQUIRE(p.selectProgram(201));
        in.idle();
        CHECK(sameBits(p.patch(), in.slotPatch(200)));
        CHECK_FALSE(p.edited());
    }
    SECTION("an edit of the slot an insert moves goes with it")
    {
        REQUIRE(p.selectProgram(200));
        in.idle();
        in.edit("filter.b.cutoff", 0.77f);
        CHECK(p.insertPreset());
        in.idle();
        REQUIRE(p.selectProgram(201));
        in.idle();
        CHECK(sameFloat(p.patch().rows[row("filter.b.cutoff")], 0.77f));
        CHECK(p.edited());
    }
    SECTION("Delete shifts the sub-bank one earlier, the init preset at its end")
    {
        REQUIRE(p.selectProgram(300));
        in.idle();
        told.count = 0;
        p.deletePreset();
        in.idle();
        CHECK(told.count == 1);
        CHECK(p.programName(300) == "Slot 301");
        CHECK(p.programName(382) == "Slot 383");
        CHECK(p.programName(383) == "Init");
        CHECK(p.programName(384) == "Slot 384");
        CHECK(sameBits(p.patch(), in.slotPatch(301)));
        CHECK_FALSE(p.edited());
        CHECK(p.reference(383).meta.name == "Init");
    }
    SECTION("a MIDI program change selects what the slot holds after the edit")
    {
        REQUIRE(p.selectProgram(256));
        in.idle();
        p.deletePreset();
        in.idle();
        juce::MidiBuffer m;
        m.addEvent(juce::MidiMessage::programChange(1, 1), 10);
        Instance::run(p, m);
        CHECK(p.currentProgram() == 257);
        CHECK(sameBits(p.patch(), in.slotPatch(258)));
    }
    SECTION("text that isn't a preset pastes nothing")
    {
        REQUIRE(p.selectProgram(140));
        in.idle();
        const auto bank = p.bank();
        for (const auto& text : {std::string{}, std::string{"hello"}, copied.substr(0, copied.size() / 2)})
        {
            in.clipboard.put(text);
            CHECK_FALSE(p.pastePreset());
            CHECK_FALSE(p.insertPreset());
        }
        p.copyPanel(actions::Panel::delay);
        CHECK_FALSE(p.pastePreset());
        in.idle();
        CHECK(io::changedSlots(p.bank(), bank) == std::vector<std::uint8_t>(banks::slots, 0));
        CHECK(sameBits(p.patch(), in.slotPatch(140)));
    }
    p.removeListener(&told);
}

TEST_CASE("Preset actions: the panel menus' Copy, Paste and Init", "[plugin][actions]")
{
    Instance in;
    auto& p = in.p();

    // Each panel carries its rows less its switch.
    const std::vector<std::pair<actions::Panel, std::size_t>> counts{
        {actions::Panel::arp, 55},   {actions::Panel::distortion, 3}, {actions::Panel::phaser, 8},
        {actions::Panel::chorus, 7}, {actions::Panel::eq, 5},         {actions::Panel::reverb, 5},
        {actions::Panel::delay, 10}, {actions::Panel::comp, 4},
    };
    for (const auto& [panel, n] : counts)
    {
        const auto& layout = actions::panelLayout(panel);
        CAPTURE(actions::panelName(panel));
        CHECK(layout.name == actions::panelName(panel));
        CHECK(layout.rows.size() == n);
        CHECK(layout.cells.empty());
        for (const auto r : layout.rows)
        {
            CHECK_FALSE(std::string_view{brutalis::parameterTable().rows[r].id}.ends_with(".on"));
        }
    }

    // Copy from one patch, paste onto another: the panel's rows only.
    in.edit("fx.delay.on", 1.0f);
    in.edit("fx.delay.feedback", 0.42f);
    in.edit("fx.delay.mix", 0.66f);
    p.copyPanel(actions::Panel::delay);
    const auto text = in.clipboard.get();
    CHECK(text.find("<brutalis_panel") != std::string::npos);
    REQUIRE(p.selectProgram(7));
    in.idle();
    const auto before = p.patch();
    CHECK(p.pastePanel(actions::Panel::delay));
    in.idle();
    // Slot 7's delay settings are the init patch's, so the copied ones are
    // the edits and the rest the same.
    auto expected = before;
    expected.rows[row("fx.delay.feedback")] = 0.42f;
    expected.rows[row("fx.delay.mix")] = 0.66f;
    CHECK(sameBits(p.patch(), expected));
    CHECK(sameFloat(p.patch().rows[row("fx.delay.on")], before.rows[row("fx.delay.on")]));

    // Another panel's text, or none, is refused whole.
    CHECK_FALSE(p.pastePanel(actions::Panel::reverb));
    in.clipboard.put("not a panel");
    CHECK_FALSE(p.pastePanel(actions::Panel::delay));
    in.idle();
    CHECK(sameBits(p.patch(), expected));

    // A locked panel takes nothing.
    in.clipboard.put(text);
    auto locks = p.locks();
    REQUIRE(locks.setGroup("panel.fx.delay", true));
    p.setLocks(locks);
    p.initPanel(actions::Panel::delay);
    in.idle();
    CHECK(sameBits(p.patch(), expected));
    locks.clear();
    p.setLocks(locks);

    // Init: the init patch's values, the switch left.
    in.edit("arp.on", 1.0f);
    in.edit("arp.gate", 0.1f);
    p.initPanel(actions::Panel::arp);
    in.idle();
    const auto init = brutalis::initPatch();
    for (const auto r : actions::panelLayout(actions::Panel::arp).rows)
    {
        CAPTURE(brutalis::parameterTable().rows[r].id);
        CHECK(sameFloat(p.patch().rows[r], init.rows[r]));
    }
    CHECK(sameFloat(p.patch().rows[row("arp.on")], 1.0f));
}

TEST_CASE("Preset actions: Copy to Part and Copy To between twins", "[plugin][actions]")
{
    const Instance in;
    auto& p = in.p();
    in.edit("osc.a1.volume", 0.21f);
    in.edit("filter.a.cutoff", 0.37f);
    p.setDestination(0, anoesis::dsp::modulation::Destination{2});
    in.idle();
    const auto before = p.patch();

    p.copyToPart(brutalis::Part::b);
    in.idle();
    CHECK(sameBits(p.patch(), brutalis::copyToPart(before, brutalis::Part::b)));
    CHECK(sameFloat(p.patch().rows[row("osc.b1.volume")], 0.21f));
    CHECK(sameFloat(p.patch().cells[0], before.cells[0]));

    const auto now = p.patch();
    CHECK(p.copyTo("osc.a1", "osc.b2"));
    in.idle();
    CHECK(sameFloat(p.patch().rows[row("osc.b2.volume")], 0.21f));
    auto expected = now;
    for (const auto& [from, to] : actions::twinPairs("osc.a1", "osc.b2"))
    {
        expected.rows[to] = now.rows[from];
    }
    CHECK(sameBits(p.patch(), expected));

    // Not twins: nothing.
    CHECK_FALSE(p.copyTo("osc.a1", "filter.b"));
    CHECK_FALSE(p.copyTo("lfo.1", "lfo.1"));
    CHECK_FALSE(p.copyTo("lfo.1", "lfo.3"));
    for (const auto& t : actions::twins)
    {
        CHECK_FALSE(actions::twinPairs(t[0], t[1]).empty());
    }
}

TEST_CASE("Preset actions: a rename keeps to the rule", "[plugin][actions]")
{
    const Instance in;
    auto& p = in.p();
    CHECK(p.renameProgram(2, "  Wide\tPad  "));
    CHECK(p.programName(2) == "Wide Pad");
    CHECK_FALSE(p.renameProgram(2, "   "));
    CHECK(p.programName(2) == "Wide Pad");
    CHECK(p.renameProgram(2, std::string(80, 'z')));
    CHECK(p.programName(2) == std::string(64, 'z'));
    p.changeProgramName(2, " Host ");
    CHECK(p.programName(2) == "Host");
}

TEST_CASE("Preset actions: the references in the session, saved and restored to the bit", "[plugin][actions]")
{
    Instance in;
    auto& p = in.p();
    // References that differ from the bank file: a paste, an insert, a
    // delete, a preset loaded.
    REQUIRE(p.selectProgram(20));
    in.idle();
    in.edit("filter.b.cutoff", 0.55f);
    p.copyPreset();
    REQUIRE(p.selectProgram(30));
    in.idle();
    REQUIRE(p.insertPreset());
    in.idle();
    REQUIRE(p.selectProgram(140));
    in.idle();
    p.deletePreset();
    in.idle();
    in.edit("filter.a.cutoff", 0.15f);

    juce::MemoryBlock state;
    p.getStateInformation(state);
    const auto decoded = io::decodeSession(state.getData(), state.getSize(), brutalis::session::root);
    REQUIRE(decoded.has_value());
    CHECK(decoded.value_or(io::SessionState{}).find(brutalis::session::referencesSection) != nullptr);

    const auto restored = in.make(3);
    restored->setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    Instance::prepare(*restored);
    for (std::size_t s = 0; s < banks::slots; ++s)
    {
        CAPTURE(s);
        REQUIRE(io::samePreset(restored->reference(s), p.reference(s)));
    }
    CHECK(restored->edited());
    restored->resetPreset();
    Instance::run(*restored, juce::MidiBuffer{});
    CHECK(sameBits(restored->patch(), presets::partAWins(p.reference(140).patch)));
    CHECK(p.reference(31).meta.name == "Slot 30");

    // Both reset: the same session, byte for byte.
    p.resetPreset();
    in.idle();
    juce::MemoryBlock again;
    restored->getStateInformation(again);
    juce::MemoryBlock mine;
    p.getStateInformation(mine);
    CHECK(again == mine);

    SECTION("a session with no references: the bank file's presets")
    {
        const auto fresh = in.make(3);
        (void)fresh->loadBank(in.bankFile);
        juce::MemoryBlock plain;
        fresh->getStateInformation(plain);
        CHECK_FALSE(plain.toString().contains("<" + juce::String{std::string{brutalis::session::referencesSection}}));
        const auto back = in.make(3);
        back->setStateInformation(plain.getData(), static_cast<int>(plain.getSize()));
        CHECK(io::samePreset(back->reference(31), in.bank.presets[31]));
    }
}

TEST_CASE("Preset actions: the names a clipboard and a session hold are in the tracked list", "[plugin][actions]")
{
    std::ifstream in{anoesis::test::defaultGoldenDirectory() / "parameters" / "action_names.txt"};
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
    std::set<std::pair<std::string, std::string>> names{
        {"root", std::string{actions::panelRoot}},
        {"section", std::string{io::panel_names::panel}},
        {"entry", std::string{io::panel_names::name}},
        {"session", std::string{brutalis::session::referencesSection}},
    };
    for (const auto panel : actions::panels)
    {
        names.emplace("panel", std::string{actions::panelName(panel)});
    }
    // A new name: append "<kind> <name>" to
    // tests/golden/parameters/action_names.txt; one removed or renamed:
    // names are permanent once released.
    CHECK(list == names);
}

TEST_CASE("Preset actions: the bank's edits on the message thread while program changes arrive",
          "[plugin][actions][concurrency]")
{
    const Instance in;
    auto& p = in.p();
    p.copyPreset();
    std::atomic<bool> done{false};
    std::atomic<int> blocks{0};
    std::thread audio{[&]
                      {
                          int program = 0;
                          while (!done.load())
                          {
                              juce::MidiBuffer m;
                              m.addEvent(juce::MidiMessage::programChange(1, program), 3);
                              program = (program + 37) % 128;
                              Instance::run(p, m);
                              blocks.fetch_add(1);
                          }
                      }};
    // Each Insert and Paste takes the clipboard's preset: the work happens,
    // not only the race.
    int taken = 0;
    for (int i = 0; i < 200; ++i)
    {
        switch (i % 4)
        {
        case 0:
            taken += p.insertPreset() ? 1 : 0;
            break;
        case 1:
            p.deletePreset();
            break;
        case 2:
            taken += p.pastePreset() ? 1 : 0;
            break;
        default:
            p.randomize();
            p.messageTick();
            break;
        }
    }
    // At least one block ran alongside.
    while (blocks.load() == 0)
    {
        std::this_thread::yield();
    }
    done.store(true);
    audio.join();
    p.messageTick();
    CHECK(taken == 100);
    // The bank is whole and every slot a preset.
    const auto bank = p.bank();
    CHECK(bank.presets.size() == banks::slots);
    for (const auto& preset : bank.presets)
    {
        REQUIRE(preset.patch.rows.size() == brutalis::parameterTable().rows.size());
    }
}

// Hidden: it writes the user's own clipboard (putting its text back after),
// so a gate never runs it. Run it by its tag on a desktop:
// brutalis_plugin_tests "[system-clipboard]".
TEST_CASE("Preset actions: the system clipboard holds a preset's text", "[.system-clipboard]")
{
    const auto saved = juce::SystemClipboard::getTextFromClipboard();
    brutalis::SystemClipboard system;
    io::Preset preset;
    preset.meta.name = "Clipboard \xc3\xa9";
    preset.patch = brutalis::initPatch();
    const auto text = io::encodePreset(presets::layout(), preset);
    system.put(text);
    const auto back = system.get();
    juce::SystemClipboard::copyTextToClipboard(saved);
    CHECK(back == text);
}
