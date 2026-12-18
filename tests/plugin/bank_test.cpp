// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Banks, the host's programs and the session as decided (M1.10 task 2,
// stage 2; docs/interop/banks.md#as-built): 512 programs, the slots of one
// bank file; a selection keeping the edit in the slot it leaves and playing
// the slot's preset as its file would; a restore dropping a load not yet
// taken; the session holding the bank file, the program and the slots this
// instance changed, the patch as a preset; the bank file read once per
// process, saved whole, found again if moved; preset files into slots; the
// bank files in natural order; a new instance's default bank.

#include "program_candidates.hpp"

#include "bank_layout.hpp"
#include "brutalis_info.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"
#include "preset_layout.hpp"
#include "session_layout.hpp"

#include <anoesis/test/golden.hpp>
#include <anoesis/test/uniform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <memory>
#include <random>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{

namespace io = anoesis::interop;
namespace pg = anoesis::test::programs;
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

/// A preset of random host values on each row's steps, named "<name>".
io::Preset randomPreset(std::uint64_t seed, std::string name)
{
    std::mt19937_64 random{seed};
    const anoesis::test::UniformReal<float> unit{.a = 0.0f, .b = 1.0f};
    io::Preset p;
    p.meta.name = std::move(name);
    p.meta.author = "Tests";
    const auto& layout = presets::layout();
    p.patch = io::presetDefaults(layout);
    for (std::size_t r = 0; r < layout.rows.size(); ++r)
    {
        // Through a save and load, so each value is one a preset holds.
        p.patch.rows[r] = unit(random);
    }
    for (std::size_t c = 0; c + 1 < layout.cells.size(); ++c)
    {
        p.patch.cells[c] = static_cast<float>(random() % layout.cells[c].keys.size());
    }
    const auto text = io::encodePreset(layout, p);
    auto back = io::decodePreset(layout, {text.data(), text.size()}, presets::migrations());
    REQUIRE(back.preset.has_value());
    return std::move(back.preset).value_or(io::Preset{});
}

/// A bank of random presets named "Slot <n>", sub-banks named.
io::Bank randomBank(std::uint64_t seed)
{
    auto b = io::initBank(banks::layout(), presets::layout(), "Random " + std::to_string(seed));
    b.author = "Tests";
    b.subBankNames = {"Leads", "Pads", "", "Ünïcode"};
    for (std::size_t s = 0; s < banks::slots; ++s)
    {
        b.presets[s] = randomPreset((seed * 1000) + s, "Slot " + std::to_string(s + 1));
    }
    return b;
}

/// A temporary content folder and a settings file whose content folder it
/// is, removed with it.
struct Folder
{
    juce::File root = juce::File::createTempFile("brutalis-banks");
    std::unique_ptr<brutalis::SettingsStore> store;

    Folder()
    {
        REQUIRE(root.createDirectory());
        store = std::make_unique<brutalis::SettingsStore>(root.getChildFile("Brutalis.settings"));
        REQUIRE(store->setContentFolder(root.getChildFile("Content").getFullPathName().toStdString()));
    }
    ~Folder()
    {
        store.reset();
        (void)root.deleteRecursively();
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    Folder(Folder&&) = delete;
    Folder& operator=(Folder&&) = delete;

    [[nodiscard]] brutalis::PluginProcessor::Options options(std::uint64_t seed) const
    {
        return {.seed = seed, .store = store.get(), .settings = brutalis::InstanceSettings{}};
    }
    /// A bank file in the banks folder.
    [[nodiscard]] juce::File bankFile(std::string_view name) const
    {
        return banks::banksFolder(*store).getChildFile(juce::String{std::string{name}} +
                                                       juce::String{std::string{banks::extension}});
    }
    /// `bank` written to bankFile(name).
    [[nodiscard]] juce::File write(std::string_view name, const io::Bank& bank) const
    {
        const auto file = bankFile(name);
        const auto text = io::encodeBank(banks::layout(), presets::layout(), bank);
        REQUIRE(io::replaceFileAtomically(file, {text.data(), text.size()}));
        return file;
    }
};

void run(brutalis::PluginProcessor& p)
{
    juce::AudioBuffer<float> buffer{2, block};
    juce::MidiBuffer midi;
    p.processBlock(buffer, midi);
}

void prepare(brutalis::PluginProcessor& p)
{
    p.setRateAndBufferSizeDetails(48000.0, block);
    p.prepareToPlay(48000.0, block);
}

juce::MemoryBlock stateOf(brutalis::PluginProcessor& p)
{
    juce::MemoryBlock data;
    p.getStateInformation(data);
    return data;
}

void restore(brutalis::PluginProcessor& p, const juce::MemoryBlock& data)
{
    p.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
}

std::size_t row(std::string_view id)
{
    const auto& rows = brutalis::parameterTable().rows;
    const auto it = std::ranges::find(rows, id, &brutalis::Row::id);
    REQUIRE(it != rows.end());
    return static_cast<std::size_t>(it - rows.begin());
}

/// A bank file as it reads now.
io::BankLoad readBank(const juce::File& f)
{
    const auto text = f.loadFileAsString().toStdString();
    return io::decodeBank(banks::layout(), presets::layout(), {text.data(), text.size()}, presets::migrations());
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

/// Moves `r` to `host` as the editor's drag would.
void edit(brutalis::PluginProcessor& p, std::size_t r, float host)
{
    p.beginDrag(r);
    p.drag(r, host);
    p.endDrag(r);
}

} // namespace

TEST_CASE("Banks: the host sees 512 programs, the bank's slots, named by their presets", "[plugin][bank]")
{
    const Folder folder;
    brutalis::PluginProcessor p{folder.options(1)};
    CHECK(p.getNumPrograms() == 512);
    CHECK(p.getCurrentProgram() == 0);
    CHECK(p.getProgramName(0) == "Init");
    CHECK(p.getProgramName(511) == "Init");
    CHECK(p.getProgramName(512).isEmpty());
    CHECK(p.getProgramName(-1).isEmpty());
    CHECK(p.bank().name == "Factory"); // the factory bank (M1.10 task 5)
    CHECK_FALSE(p.lastBankLoad().found);
    CHECK(p.lastBankLoad().error.empty());

    const auto bank = randomBank(1);
    const auto file = folder.write("Random", bank);
    const auto report = p.loadBank(file);
    CHECK(report.found);
    CHECK(report.refusedSlots.empty());
    CHECK(p.getNumPrograms() == 512);
    CHECK(p.getProgramName(136) == "Slot 137");
    CHECK(p.bankFile() == file);
    CHECK(p.bank().subBankNames == bank.subBankNames);
}

TEST_CASE("Banks: a program selected plays its preset, as its file loaded into another instance, to the bit",
          "[plugin][bank]")
{
    const Folder folder;
    const auto bank = randomBank(2);
    const auto file = folder.write("Random", bank);
    brutalis::PluginProcessor p{folder.options(2)};
    prepare(p);
    REQUIRE(p.loadBank(file).found);
    run(p);
    // Slot 0 plays at once: the bank's current program.
    CHECK(sameBits(p.patch(), presets::partAWins(bank.presets[0].patch)));

    p.setCurrentProgram(136);
    CHECK(p.getCurrentProgram() == 136);
    run(p);
    brutalis::PluginProcessor other{folder.options(3)};
    prepare(other);
    const auto text = io::encodePreset(presets::layout(), bank.presets[136]);
    REQUIRE(other.loadPreset({text.data(), text.size()}).preset.has_value());
    run(other);
    CHECK(sameBits(p.patch(), other.patch()));
    // The engine too: the same outputs.
    for (std::size_t o = 0; o < brutalis::parameterTable().outputs.size(); ++o)
    {
        CHECK(std::bit_cast<std::uint32_t>(p.sentOutput(o)) == std::bit_cast<std::uint32_t>(other.sentOutput(o)));
    }

    // The prototype's browser, selecting the same slot, to the bit.
    brutalis::PluginProcessor proto{folder.options(4)};
    prepare(proto);
    pg::Browser browser; // no slot selected, edits kept in their slot
    browser.bank.presets = bank.presets;
    pg::select(proto, browser, 136);
    run(proto);
    CHECK(sameBits(p.patch(), proto.patch()));
}

TEST_CASE("Banks: an edit stays in its slot; the current slot again changes nothing", "[plugin][bank]")
{
    const Folder folder;
    const auto bank = randomBank(3);
    const auto file = folder.write("Random", bank);
    brutalis::PluginProcessor p{folder.options(5)};
    prepare(p);
    REQUIRE(p.loadBank(file).found);
    run(p);
    CHECK(p.selectProgram(3));
    run(p);
    const auto cutoff = row("filter.a.cutoff");
    edit(p, cutoff, 0.3f);
    run(p);
    const auto edited = p.patch();
    CHECK_FALSE(p.selectProgram(3));
    CHECK(sameBits(p.patch(), edited));
    CHECK(p.selectProgram(4));
    run(p);
    CHECK(sameBits(p.bank().presets[3].patch, edited));
    CHECK(sameBits(p.patch(), presets::partAWins(bank.presets[4].patch)));
    CHECK(p.selectProgram(3));
    run(p);
    CHECK(sameBits(p.patch(), presets::partAWins(edited)));
    // The file's bank is unchanged.
    CHECK(io::samePreset(readBank(file).bank.value_or(io::Bank{}).presets[3], bank.presets[3]));
}

TEST_CASE("Banks: two selections before a block: the first slot keeps its own preset", "[plugin][bank]")
{
    // pluginval changes programs five times in a row with no block between.
    const Folder folder;
    const auto bank = randomBank(4);
    const auto file = folder.write("Random", bank);
    brutalis::PluginProcessor p{folder.options(6)};
    prepare(p);
    REQUIRE(p.loadBank(file).found);
    run(p);
    CHECK(p.selectProgram(10));
    CHECK(p.selectProgram(11)); // slot 10's load never taken: nothing of slot 10's to keep
    CHECK(p.selectProgram(12));
    run(p);
    CHECK(io::samePreset(p.bank().presets[10], bank.presets[10]));
    CHECK(io::samePreset(p.bank().presets[11], bank.presets[11]));
    CHECK(sameBits(p.patch(), presets::partAWins(bank.presets[12].patch)));
}

TEST_CASE("Banks: a program selected just before a restore doesn't overwrite it", "[plugin][bank]")
{
    const Folder folder;
    const auto bank = randomBank(5);
    const auto file = folder.write("Random", bank);
    brutalis::PluginProcessor p{folder.options(7)};
    prepare(p);
    REQUIRE(p.loadBank(file).found);
    run(p);
    const auto saved = stateOf(p);
    const auto savedPatch = p.patch();
    // The host selects a program, then restores the project, with no block
    // between (pluginval's state tests).
    p.setCurrentProgram(200);
    restore(p, saved);
    run(p);
    run(p);
    CHECK(sameBits(p.patch(), savedPatch));
    CHECK(p.getCurrentProgram() == 0);
    // The timer finds nothing either.
    p.messageTick();
    p.messageTick();
    p.messageTick();
    CHECK(sameBits(p.patch(), savedPatch));
}

TEST_CASE("Banks: next and previous wrap across the bank; a program by name; a rename", "[plugin][bank]")
{
    const Folder folder;
    const auto file = folder.write("Random", randomBank(6));
    brutalis::PluginProcessor p{folder.options(8)};
    REQUIRE(p.loadBank(file).found);
    CHECK(p.previousProgram());
    CHECK(p.currentProgram() == 511);
    CHECK(p.nextProgram());
    CHECK(p.currentProgram() == 0);
    CHECK(p.selectProgram(127));
    CHECK(p.nextProgram());
    CHECK(p.currentProgram() == 128);
    CHECK(p.findProgram("slot 300") == std::optional<std::size_t>{299});
    CHECK_FALSE(p.findProgram("No such").has_value());
    CHECK_FALSE(p.selectProgram(512));
    CHECK(p.currentProgram() == 128);

    p.changeProgramName(5, "Renamed");
    CHECK(p.getProgramName(5) == "Renamed");
    CHECK(p.renameProgram(511, "Last"));
    CHECK(p.programName(511) == "Last");
    CHECK_FALSE(p.renameProgram(512, "None"));
}

TEST_CASE("Banks: the session holds the bank file, the program and the changed slots, and reopens as left",
          "[plugin][bank]")
{
    const Folder folder;
    const auto bank = randomBank(7);
    const auto file = folder.write("Random", bank);
    brutalis::PluginProcessor p{folder.options(9)};
    prepare(p);
    REQUIRE(p.loadBank(file).found);
    run(p);
    CHECK(p.selectProgram(5));
    run(p);
    edit(p, row("filter.a.cutoff"), 0.25f);
    run(p);
    CHECK(p.selectProgram(7)); // slot 5's edit kept
    run(p);
    CHECK(p.renameProgram(9, "Renamed"));
    edit(p, row("filter.a.resonance"), 0.75f); // slot 7's edit, live
    run(p);
    const auto saved = stateOf(p);
    const auto live = p.patch();
    const auto kept = p.bank();

    const auto check = [&](brutalis::PluginProcessor& q)
    {
        restore(q, saved);
        run(q);
        CHECK(q.lastBankLoad().found);
        CHECK(q.bankFile() == file);
        CHECK(q.getCurrentProgram() == 7);
        CHECK(sameBits(q.patch(), live));
        const auto b = q.bank();
        std::size_t same = 0;
        for (std::size_t s = 0; s < banks::slots; ++s)
        {
            same += io::samePreset(b.presets[s], kept.presets[s]) ? 1U : 0U;
        }
        CHECK(same == banks::slots);
        CHECK(b.name == bank.name);
        CHECK(b.subBankNames == bank.subBankNames);
    };
    SECTION("a reopened project")
    {
        brutalis::PluginProcessor reopened{folder.options(10)};
        prepare(reopened);
        check(reopened);
    }
    SECTION("a duplicated track: the same")
    {
        brutalis::PluginProcessor duplicate{folder.options(11)};
        prepare(duplicate);
        check(duplicate);
        CHECK(duplicate.seed() == 11); // its own seed, as before
    }
    SECTION("the session's size: two changed slots and the patch")
    {
        CHECK(saved.getSize() < 30'000);
        brutalis::PluginProcessor plain{folder.options(12)};
        CHECK(stateOf(plain).getSize() < 9'000);
    }
}

TEST_CASE("Banks: the bank file gone: the session's slots over the init bank, under its name, reported",
          "[plugin][bank]")
{
    const Folder folder;
    const auto bank = randomBank(8);
    const auto file = folder.write("Gone", bank);
    brutalis::PluginProcessor p{folder.options(13)};
    prepare(p);
    REQUIRE(p.loadBank(file).found);
    CHECK(p.selectProgram(5));
    run(p);
    edit(p, row("filter.a.cutoff"), 0.25f);
    run(p);
    CHECK(p.selectProgram(6));
    run(p);
    const auto slot5 = p.bank().presets[5];
    const auto live = p.patch();
    const auto saved = stateOf(p);
    REQUIRE(file.deleteFile());

    brutalis::PluginProcessor reopened{folder.options(14)};
    prepare(reopened);
    restore(reopened, saved);
    run(reopened);
    CHECK_FALSE(reopened.lastBankLoad().found);
    CHECK(reopened.lastBankLoad().error == "missing");
    CHECK(reopened.getCurrentProgram() == 6);
    CHECK(sameBits(reopened.patch(), live));
    const auto b = reopened.bank();
    CHECK(b.name == bank.name);
    CHECK(io::samePreset(b.presets[5], slot5));
    CHECK(io::samePreset(b.presets[6], io::initPreset(presets::layout())));
    // Saved again, the session still names the file: back, it is found.
    const auto again = stateOf(reopened);
    (void)folder.write("Gone", bank);
    brutalis::PluginProcessor later{folder.options(15)};
    restore(later, again);
    CHECK(later.lastBankLoad().found);
    CHECK(io::samePreset(later.bank().presets[5], slot5));
    CHECK(io::samePreset(later.bank().presets[6], bank.presets[6]));
}

TEST_CASE("Banks: the bank file moved, or saved on another system: found by its name in the banks folder",
          "[plugin][bank]")
{
    const Folder folder;
    const auto bank = randomBank(9);
    const auto elsewhere = folder.root.getChildFile("Elsewhere").getChildFile("Moved.brutalisbank");
    const auto text = io::encodeBank(banks::layout(), presets::layout(), bank);
    REQUIRE(io::replaceFileAtomically(elsewhere, {text.data(), text.size()}));
    brutalis::PluginProcessor p{folder.options(16)};
    REQUIRE(p.loadBank(elsewhere).found);
    CHECK(p.selectProgram(2));
    const auto saved = stateOf(p);
    REQUIRE(banks::banksFolder(*folder.store).createDirectory());
    REQUIRE(elsewhere.moveFileTo(folder.bankFile("Moved")));

    brutalis::PluginProcessor reopened{folder.options(17)};
    restore(reopened, saved);
    CHECK(reopened.lastBankLoad().found);
    CHECK(reopened.bankFile() == folder.bankFile("Moved"));
    CHECK(io::samePreset(reopened.bank().presets[100], bank.presets[100]));

    // A Windows path on this system: not a path here, found by its name.
    const auto decoded = io::decodeSession(saved.getData(), saved.getSize(), brutalis::session::root);
    REQUIRE(decoded.has_value());
    auto state = decoded.value_or(io::SessionState{});
    for (auto& section : state.sections)
    {
        if (section.name == brutalis::session::programSection)
        {
            for (auto& e : section.entries)
            {
                if (e.name == brutalis::session::bankFileName)
                {
                    e.text = R"(C:\Users\someone\Documents\Anoesis Audio\Brutalis\Banks\Moved.brutalisbank)";
                }
            }
        }
    }
    brutalis::PluginProcessor windows{folder.options(18)};
    restore(windows, io::encodeSession(state, brutalis::session::root));
    CHECK(windows.lastBankLoad().found);
    CHECK(io::samePreset(windows.bank().presets[100], bank.presets[100]));
}

TEST_CASE("Banks: the state read back after programs selected at random is the state set, byte for byte",
          "[plugin][bank]")
{
    // pluginval's state restoration test at strictness 8 and above.
    const Folder folder;
    brutalis::PluginProcessor p{folder.options(19)};
    prepare(p);
    std::mt19937_64 random{20261208}; // NOLINT(bugprone-random-generator-seed): repeatable
    const anoesis::test::UniformReal<float> unit{.a = 0.0f, .b = 1.0f};
    for (std::size_t r = 0; r < brutalis::parameterTable().rows.size(); ++r)
    {
        p.parameter(r).setValueNotifyingHost(unit(random));
    }
    run(p);
    const auto before = stateOf(p);
    for (int i = 0; i < 5; ++i)
    {
        p.setCurrentProgram(static_cast<int>(random() % 512));
        for (std::size_t r = 0; r < brutalis::parameterTable().rows.size(); ++r)
        {
            p.parameter(r).setValueNotifyingHost(unit(random));
        }
    }
    restore(p, before);
    const auto after = stateOf(p);
    CHECK(after == before);
    run(p);
    CHECK(stateOf(p) == before);
}

TEST_CASE("Banks: loading a bank: a refused file changes nothing; the program number kept, its new preset playing",
          "[plugin][bank]")
{
    const Folder folder;
    const auto first = randomBank(10);
    const auto second = randomBank(11);
    const auto a = folder.write("First", first);
    const auto b = folder.write("Second", second);
    brutalis::PluginProcessor p{folder.options(20)};
    prepare(p);
    REQUIRE(p.loadBank(a).found);
    CHECK(p.selectProgram(40));
    run(p);
    const auto broken = folder.bankFile("Broken");
    REQUIRE(broken.replaceWithText("<brutalis_bank format=\"1\">"));
    const auto refused = p.loadBank(broken);
    CHECK_FALSE(refused.found);
    CHECK(refused.error == "not a bank");
    CHECK(p.bankFile() == a);
    CHECK(p.lastBankLoad().found);
    CHECK(p.loadBank(folder.bankFile("None")).error == "missing");
    run(p);
    CHECK(sameBits(p.patch(), presets::partAWins(first.presets[40].patch)));

    CHECK(p.loadBank(b).found);
    CHECK(p.getCurrentProgram() == 40);
    run(p);
    CHECK(sameBits(p.patch(), presets::partAWins(second.presets[40].patch)));
    CHECK(p.bank().name == second.name);
}

TEST_CASE("Banks: a bank file damaged inside: the refused presets at the init preset, reported", "[plugin][bank]")
{
    const Folder folder;
    const auto bank = randomBank(12);
    auto section = io::bankSection(banks::layout(), presets::layout(), bank);
    // Slot 73's preset's cutoff isn't a number (a menu's unknown key would
    // only be reported).
    auto& rows = section.children.at(1).children.at(72).children.at(1);
    REQUIRE(rows.name == io::preset_names::rows);
    const auto cutoff = std::ranges::find(rows.entries, "filter.a.cutoff", &io::SessionEntry::name);
    REQUIRE(cutoff != rows.entries.end());
    cutoff->text = "abc";
    juce::XmlElement::TextFormat format;
    format.lineWrapLength = 0;
    format.newLineChars = "\n";
    const auto file = folder.bankFile("Damaged");
    REQUIRE(file.getParentDirectory().createDirectory());
    REQUIRE(file.replaceWithText(io::sectionElement(section)->toString(format)));
    brutalis::PluginProcessor p{folder.options(21)};
    const auto report = p.loadBank(file);
    CHECK(report.found);
    CHECK(report.refusedSlots == std::vector<std::size_t>{72});
    CHECK(p.getProgramName(72) == "Init");
    CHECK(p.getProgramName(73) == "Slot 74");
}

TEST_CASE("Banks: saving a bank writes it whole, with the edits kept; then nothing is changed", "[plugin][bank]")
{
    const Folder folder;
    const auto bank = randomBank(13);
    const auto original = folder.write("Original", bank);
    brutalis::PluginProcessor p{folder.options(22)};
    prepare(p);
    REQUIRE(p.loadBank(original).found);
    CHECK(p.selectProgram(1));
    run(p);
    edit(p, row("filter.a.cutoff"), 0.2f);
    run(p);
    CHECK(p.selectProgram(2));
    run(p);
    edit(p, row("filter.a.cutoff"), 0.4f); // the current slot's edit, saved with it
    run(p);
    const auto live = p.patch();
    const auto copy = folder.bankFile("Copy");
    REQUIRE(p.saveBank(copy));
    CHECK(p.bankFile() == copy);
    const auto text = copy.loadFileAsString().toStdString();
    const auto read = io::decodeBank(banks::layout(), presets::layout(), {text.data(), text.size()});
    REQUIRE(read.bank.has_value());
    const auto& saved = read.bank.value_or(io::Bank{});
    CHECK(sameBits(saved.presets[2].patch, live));
    CHECK(saved.presets[1].patch.rows[row("filter.a.cutoff")] > 0.19f);
    CHECK(io::samePreset(saved.presets[3], bank.presets[3]));
    CHECK(text == io::encodeBank(banks::layout(), presets::layout(), p.bank()));
    // The original is untouched; nothing is left beside the copy.
    CHECK(io::samePreset(readBank(original).bank.value_or(io::Bank{}).presets[2], bank.presets[2]));
    CHECK(banks::banksFolder(*folder.store).getNumberOfChildFiles(juce::File::findFiles) == 2);
    // Saved: the session holds no changed slot.
    const auto session = stateOf(p);
    const auto decoded = io::decodeSession(session.getData(), session.getSize(), brutalis::session::root);
    REQUIRE(decoded.has_value());
    // Named: find() points into it.
    const auto state = decoded.value_or(io::SessionState{});
    const auto* held = state.find(banks::root);
    REQUIRE(held != nullptr);
    CHECK(std::ranges::all_of(held->children, [](const io::SessionSection& sub) { return sub.children.empty(); }));
}

TEST_CASE("Banks: preset files into consecutive slots from the current one, the current one playing", "[plugin][bank]")
{
    const Folder folder;
    brutalis::PluginProcessor p{folder.options(24)};
    prepare(p);
    CHECK(p.selectProgram(510));
    run(p);
    const auto dir = folder.root.getChildFile("Files");
    REQUIRE(dir.createDirectory());
    const auto one = randomPreset(1, "One");
    const auto two = randomPreset(2, "Two");
    const auto write = [&](std::string_view name, const std::string& text)
    {
        const auto f = dir.getChildFile(juce::String{std::string{name}});
        REQUIRE(f.replaceWithText(text));
        return f;
    };
    const std::vector<juce::File> files{
        write("a.brutalis", io::encodePreset(presets::layout(), one)),
        write("b.brutalis", "not a preset"),
        write("c.brutalis", io::encodePreset(presets::layout(), two)),
    };
    const auto done = p.loadPresetFiles(files);
    CHECK(done.loaded == 1);
    CHECK(done.refused.size() == 1);
    CHECK(done.dropped == 1);
    CHECK(p.getProgramName(510) == "One");
    CHECK(p.getProgramName(511) == "Init");
    run(p);
    CHECK(sameBits(p.patch(), presets::partAWins(one.patch)));
}

TEST_CASE("Banks: the bank files in the user's folder, in natural order", "[plugin][bank]")
{
    const Folder folder;
    const auto init = io::initBank(banks::layout(), presets::layout(), "Init");
    for (const auto* name : {"bank 9", "Bank 10", "Arp", "Bank 2"})
    {
        (void)folder.write(name, init);
    }
    REQUIRE(banks::banksFolder(*folder.store).getChildFile("notes.txt").replaceWithText("not a bank"));
    const brutalis::PluginProcessor p{folder.options(25)};
    std::vector<std::string> names;
    for (const auto& f : p.bankFiles())
    {
        names.push_back(f.getFileNameWithoutExtension().toStdString());
    }
    CHECK(names == std::vector<std::string>{"Arp", "Bank 2", "bank 9", "Bank 10"});
}

TEST_CASE("Banks: the user's folder is in their documents unless the settings name another", "[plugin][bank]")
{
    const Folder folder;
    CHECK(banks::contentFolder(*folder.store) == folder.root.getChildFile("Content"));
    CHECK(banks::banksFolder(*folder.store) == folder.root.getChildFile("Content").getChildFile("Banks"));
    CHECK(banks::presetsFolder(*folder.store) == folder.root.getChildFile("Content").getChildFile("Presets"));
    const brutalis::SettingsStore plain{folder.root.getChildFile("Other.settings")};
    CHECK(banks::contentFolder(plain) == juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                                             .getChildFile("Anoesis Audio")
                                             .getChildFile("Brutalis"));
}

TEST_CASE("Banks: a new instance opens the user's default bank, slot 1 playing; else the factory bank",
          "[plugin][bank]")
{
    const Folder folder;
    const auto bank = randomBank(14);
    const auto file = folder.write("Default", bank);
    REQUIRE(folder.store->setDefaultBank(file.getFullPathName().toStdString()));
    brutalis::PluginProcessor p{folder.options(26)};
    prepare(p);
    CHECK(p.lastBankLoad().found);
    CHECK(p.bankFile() == file);
    CHECK(p.getProgramName(0) == "Slot 1");
    run(p);
    CHECK(sameBits(p.patch(), presets::partAWins(bank.presets[0].patch)));
    // Read once for every instance.
    const juce::SharedResourcePointer<banks::SharedCache> cache;
    const auto reads = cache->reads();
    brutalis::PluginProcessor second{folder.options(27)};
    CHECK(second.getProgramName(0) == "Slot 1");
    CHECK(cache->reads() == reads);

    REQUIRE(file.deleteFile());
    const brutalis::PluginProcessor missing{folder.options(28)};
    CHECK_FALSE(missing.lastBankLoad().found);
    CHECK(missing.lastBankLoad().error == "missing");
    CHECK(missing.bank().name == "Factory");
}

TEST_CASE("Banks: the host is told of the processor's own selections, never of its own", "[plugin][bank]")
{
    // JUCE's VST3 controller reports a program change it is told of, when
    // the program differs from its parameter's, as an edit of that
    // parameter: a host's own selection told back would be a gesture the
    // host never made (docs/interop/banks.md#what-the-build-found).
    const Folder folder;
    const auto file = folder.write("Random", randomBank(15));
    brutalis::PluginProcessor p{folder.options(29)};
    ProgramChanges changes;
    p.addListener(&changes);
    p.setCurrentProgram(3); // the host's
    CHECK(p.getCurrentProgram() == 3);
    CHECK(changes.count == 0);
    CHECK(p.selectProgram(4));
    CHECK(changes.count == 1);
    CHECK(p.nextProgram());
    CHECK(p.previousProgram());
    CHECK(changes.count == 3);
    CHECK(p.renameProgram(4, "Current")); // the current slot: AU's present preset carries its name
    CHECK(changes.count == 4);
    CHECK(p.renameProgram(6, "Other"));
    CHECK(changes.count == 4);
    CHECK(p.loadBank(file).found);
    CHECK(changes.count == 5);
    p.removeListener(&changes);
}

TEST_CASE("Banks: every name of the bank format is in the tracked list", "[plugin][bank]")
{
    std::ifstream file{anoesis::test::defaultGoldenDirectory() / "parameters" / "bank_names.txt"};
    REQUIRE(file.good());
    std::set<std::pair<std::string, std::string>> list;
    std::string line;
    while (std::getline(file, line))
    {
        if (line.empty() || line.front() == '#')
        {
            continue;
        }
        // "<kind> <name>", the name the rest of the line ("Anoesis Audio").
        std::istringstream fields{line};
        std::pair<std::string, std::string> e;
        fields >> e.first;
        std::getline(fields >> std::ws, e.second);
        CHECK(list.insert(e).second);
    }
    namespace n = io::preset_names;
    namespace b = io::bank_names;
    const std::set<std::pair<std::string, std::string>> names{
        {"root", std::string{banks::root}},
        {"extension", std::string{banks::extension}},
        {"attribute", std::string{n::format}},
        {"section", std::string{n::meta}},
        {"meta", std::string{n::name}},
        {"meta", std::string{n::author}},
        {"meta", std::string{n::comment}},
        {"section", std::string{b::subBank}},
        {"attribute", std::string{b::index}},
        {"attribute", std::string{n::name}},
        {"attribute", std::string{b::slot}},
        {"folder", std::string{banks::companyFolder}},
        {"folder", std::string{banks::productFolder}},
        {"folder", std::string{banks::banksFolderName}},
        {"folder", std::string{banks::presetsFolderName}},
        {"setting", std::string{brutalis::SettingsStore::contentFolderKey}},
        {"setting", std::string{brutalis::SettingsStore::defaultBankKey}},
    };
    // A new name: append "<kind> <name>" to tests/golden/parameters/bank_names.txt;
    // one removed or renamed: names are permanent once released.
    CHECK(list == names);
}
