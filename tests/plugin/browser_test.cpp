// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The browser, the menus and the settings page as decided (M1.11 task 5,
// stage 2; docs/gui/browser.md#as-built): B. the page, the settings as a
// page, a padlock, long reports cut with the whole in the tooltip. Every
// menu's entries, each one a processor call; the line and the page driven by
// clicks; what a file action reports; the worker; drops; the rename box;
// locking and MIDI learn from the menus; MENU; the settings page; the marks.

#include "bank_layout.hpp"
#include "browser.hpp"
#include "brutalis_theme.hpp"
#include "editor_menus.hpp"
#include "locking.hpp"
#include "parameter_table.hpp"
#include "plugin_editor.hpp"
#include "plugin_processor.hpp"
#include "preset_layout.hpp"
#include "settings_page.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace
{

namespace gui = anoesis::gui;
namespace headless = anoesis::gui::headless;
using Catch::Matchers::WithinAbs;

struct Fixture
{
    juce::ScopedJuceInitialiser_GUI juce;
    juce::File root = juce::File::createTempFile("brutalis-browser-built");
    std::unique_ptr<brutalis::SettingsStore> store;
    anoesis::interop::MemoryClipboard clipboard;
    std::unique_ptr<brutalis::PluginProcessor> processor;
    headless::ScriptedAsker asker;
    gui::Worker worker;

    Fixture()
    {
        (void)root.createDirectory();
        store = std::make_unique<brutalis::SettingsStore>(root.getChildFile("Brutalis.settings"));
        (void)store->setContentFolder(root.getChildFile("Content").getFullPathName().toStdString());
        (void)brutalis::banks::banksFolder(*store).createDirectory();
        (void)brutalis::banks::presetsFolder(*store).createDirectory();
        const brutalis::InstanceSettings settings;
        processor = std::make_unique<brutalis::PluginProcessor>(brutalis::PluginProcessor::Options{
            .seed = 5,
            .store = store.get(),
            .settings = settings,
            .clipboard = &clipboard,
        });
        processor->setRateAndBufferSizeDetails(48000.0, 256);
        processor->prepareToPlay(48000.0, 256);
    }
    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;
    Fixture(Fixture&&) = delete;
    Fixture& operator=(Fixture&&) = delete;
    ~Fixture()
    {
        (void)worker.finish();
        processor = nullptr;
        (void)root.deleteRecursively();
    }

    /// One block with these MIDI messages, then the timer's work.
    void block(const std::vector<juce::MidiMessage>& messages) const
    {
        juce::AudioBuffer<float> buffer(2, 256);
        buffer.clear();
        juce::MidiBuffer midi;
        for (const auto& m : messages)
        {
            midi.addEvent(m, 0);
        }
        processor->processBlock(buffer, midi);
        processor->messageTick();
    }
};

/// The editor over the fixture's processor, its menus caught rather than
/// shown.
struct Opened
{
    std::unique_ptr<brutalis::PluginEditor> editor;
    gui::Menu menu;
    int columns = 0;

    explicit Opened(Fixture& f) : editor(std::make_unique<brutalis::PluginEditor>(*f.processor, &f.asker))
    {
        editor->setMenuSink(
            [this](gui::Menu m, juce::Component& /*at*/, int c)
            {
                menu = std::move(m);
                columns = c;
            });
    }
};

std::size_t row(std::string_view id)
{
    return brutalis::rowIndex(id).value_or(0);
}

juce::String nameOf(std::string_view id)
{
    const auto n = brutalis::parameterTable().rows[row(id)].name;
    return juce::String::fromUTF8(n.data(), static_cast<int>(n.size()));
}

std::vector<juce::String> strings(std::initializer_list<const char*> list)
{
    std::vector<juce::String> out;
    out.reserve(list.size());
    for (const auto* s : list)
    {
        out.emplace_back(s);
    }
    return out;
}

/// The browser's notice, or an empty one.
brutalis::Notice noticeOf(const brutalis::Browser& b)
{
    return b.notice().value_or(brutalis::Notice{});
}

/// A drag of a row through the processor, as the editor's knob does.
void edit(brutalis::PluginProcessor& p, std::string_view id, float value)
{
    p.beginDrag(row(id));
    p.drag(row(id), value);
    p.endDrag(row(id));
}

juce::Point<float> middle(const juce::Component& c)
{
    return c.getLocalBounds().getCentre().toFloat();
}

const juce::ModifierKeys rightClick{juce::ModifierKeys::rightButtonModifier};

} // namespace

TEST_CASE("Browser: the line shows 137: name, the edited mark and the sub-bank", "[plugin][browser]")
{
    Fixture f;
    const brutalis::Browser b(*f.processor, f.asker, f.worker);
    REQUIRE(f.processor->selectProgram(136));
    auto s = b.read();
    CHECK(s.slot == 136);
    CHECK(s.subBank == 1);
    CHECK(s.title == brutalis::programTitle(136, f.processor->programName(136)));
    CHECK(s.title.startsWith("137: "));
    CHECK_FALSE(s.edited);
    CHECK(s.bank == "Factory");

    edit(*f.processor, "filter.a.cutoff", 0.25f);
    CHECK(b.read().edited);
    f.processor->resetPreset();
    f.block({}); // the load lands before the next block
    CHECK_FALSE(b.read().edited);
}

TEST_CASE("Browser: the popup of 128 is a sub-bank, the current ticked, categories at the right", "[plugin][browser]")
{
    Fixture f;
    const brutalis::Browser b(*f.processor, f.asker, f.worker);
    REQUIRE(f.processor->selectProgram(130));
    const auto m = b.programs(1);
    REQUIRE(m.size() == 128);
    CHECK(m.front().text.startsWith("129: "));
    CHECK(m.back().text.startsWith("256: "));
    for (std::size_t i = 0; i < m.size(); ++i)
    {
        CHECK(m[i].ticked == (i == 2));
    }
    // The factory bank's presets carry categories, read without a copy of
    // the bank.
    const auto first = b.programs(0);
    CHECK(first[1].right == juce::String(f.processor->programMeta(1).category));
    CHECK(first[1].right.isNotEmpty());
    CHECK(f.processor->programMeta(1).name == f.processor->programName(1));
    CHECK(f.processor->programMeta(600).name.empty());

    REQUIRE(gui::choose(b.programs(3), {m.front().text.replace("129", "385")}));
    CHECK(f.processor->currentProgram() == 384);
}

TEST_CASE("Browser: the preset menu's entries are the processor's calls", "[plugin][browser]")
{
    Fixture f;
    brutalis::Browser b(*f.processor, f.asker, f.worker);
    CHECK(gui::texts(b.presetMenu()) == strings({"Load...", "Save As...", "-", "Copy", "Paste", "Insert", "Delete", "-",
                                                 "Rename...", "Init", "Randomize", "( ) Reset"}));

    // Copy in slot 2, Paste in slot 10: the same patch.
    REQUIRE(f.processor->selectProgram(1));
    edit(*f.processor, "osc.a1.volume", 0.3f);
    const auto copied = f.processor->patch();
    REQUIRE(gui::choose(b.presetMenu(), {"Copy"}));
    REQUIRE(f.processor->selectProgram(9));
    REQUIRE(gui::choose(b.presetMenu(), {"Paste"}));
    f.block({});
    CHECK(f.processor->patch().rows == copied.rows);

    // Reset is enabled once edited.
    edit(*f.processor, "osc.a1.volume", 0.9f);
    CHECK(gui::texts(b.presetMenu()).back() == "Reset");

    // Init names the slot "Init".
    REQUIRE(gui::choose(b.presetMenu(), {"Init"}));
    CHECK(f.processor->programName(9) == "Init");

    // Rename... asks the editor's box.
    int renames = 0;
    b.onRename = [&renames]
    {
        ++renames;
    };
    REQUIRE(gui::choose(b.presetMenu(), {"Rename..."}));
    CHECK(renames == 1);

    // Save As... (the processor's savePresetFile()), then Load... into
    // another slot, on the worker: the same patch back.
    edit(*f.processor, "filter.a.cutoff", 0.2f);
    f.asker.file = f.root.getChildFile("Saved.brutalis");
    REQUIRE(gui::choose(b.presetMenu(), {"Save As..."}));
    REQUIRE(f.asker.file.existsAsFile());
    CHECK(noticeOf(b).text == "Saved Saved.brutalis");
    const auto saved = f.processor->patch();
    REQUIRE(f.processor->selectProgram(20));
    f.asker.files = {f.asker.file};
    REQUIRE(gui::choose(b.presetMenu(), {"Load..."}));
    CHECK(noticeOf(b).text == "Loading Saved.brutalis...");
    REQUIRE(f.worker.finish());
    f.block({});
    CHECK(f.processor->patch().rows == saved.rows);
    CHECK(noticeOf(b).text == "Loaded Saved.brutalis into 21");
    CHECK(f.asker.patterns[f.asker.patterns.size() - 1] == "*.brutalis");
}

TEST_CASE("Browser: the bank menu lists the folder in natural order, the loaded one ticked, Factory on its own",
          "[plugin][browser]")
{
    Fixture f;
    brutalis::Browser b(*f.processor, f.asker, f.worker);
    // A new instance: the factory bank, no file.
    CHECK(gui::texts(b.bankMenu()) ==
          strings({"Load...", "Save As...", "-", "( ) (no banks in the folder)", "-", "[x] Factory", "-",
                   "[x] Set as Default", "Export Presets...", "Import Presets..."}));

    const auto folder = brutalis::banks::banksFolder(*f.store);
    for (const auto* name : {"Bank 10", "Bank 2", "bank 1"})
    {
        f.asker.file = folder.getChildFile(juce::String(name) + ".brutalisbank");
        REQUIRE(gui::choose(b.bankMenu(), {"Save As..."}));
        CHECK(noticeOf(b).text == "Saving " + f.asker.file.getFileName() + "...");
        CHECK(f.worker.busy());
        REQUIRE(f.worker.finish());
        CHECK(noticeOf(b).text == "Saved " + f.asker.file.getFileName());
    }
    // The last save is the bank's file.
    CHECK(gui::texts(b.bankMenu()) ==
          strings({"Load...", "Save As...", "-", "[x] bank 1", "Bank 2", "Bank 10", "-", "Factory", "-",
                   "Set as Default", "Export Presets...", "Import Presets..."}));
    REQUIRE(gui::choose(b.bankMenu(), {"Bank 2"}));
    CHECK(noticeOf(b).text == "Loading bank Bank 2...");
    REQUIRE(f.worker.finish());
    CHECK(f.processor->bankFile().getFileNameWithoutExtension() == "Bank 2");
    CHECK(noticeOf(b).text == "Loaded bank Bank 2");
    REQUIRE(gui::choose(b.bankMenu(), {"Set as Default"}));
    CHECK(juce::String(f.store->defaultBank()) == folder.getChildFile("Bank 2.brutalisbank").getFullPathName());
    CHECK(gui::find(b.bankMenu(), {"Set as Default"})->ticked);
    CHECK(b.read().bank == "Bank 2");

    // Factory: the factory bank again, no file.
    REQUIRE(gui::choose(b.bankMenu(), {"Factory"}));
    CHECK(f.processor->bankFile() == juce::File{});
    CHECK(f.processor->factoryBankVersion() == brutalis::banks::factoryVersion);
    CHECK(b.read().bank == "Factory");
    CHECK(noticeOf(b).text == "Loaded bank Factory");
    CHECK(gui::find(b.bankMenu(), {"Factory"})->ticked);

    // One job at a time: a second while the first runs is refused, said so.
    f.asker.file = folder.getChildFile("Busy.brutalisbank");
    REQUIRE(gui::choose(b.bankMenu(), {"Save As..."}));
    REQUIRE(gui::choose(b.bankMenu(), {"Bank 10"}));
    CHECK(noticeOf(b).text == "Busy: the last file action hasn't finished");
    CHECK(noticeOf(b).warning);
    REQUIRE(f.worker.finish());
    CHECK(f.processor->bankFile().getFileName() == "Busy.brutalisbank");
}

TEST_CASE("Browser: export and import a folder of presets, on the worker", "[plugin][browser]")
{
    Fixture f;
    brutalis::Browser b(*f.processor, f.asker, f.worker);
    REQUIRE(f.processor->selectProgram(4));
    edit(*f.processor, "osc.a1.volume", 0.123f);
    REQUIRE(f.processor->renameProgram(4, "Five"));
    REQUIRE(f.processor->selectProgram(0));
    const auto folder = f.root.getChildFile("Export");
    f.asker.file = folder;
    REQUIRE(gui::choose(b.bankMenu(), {"Export Presets..."}));
    REQUIRE(f.worker.finish());
    // The factory bank's named slots and slot 5.
    CHECK(folder.getChildFile("005 Five.brutalis").existsAsFile());
    const auto written = folder.findChildFiles(juce::File::findFiles, false, "*.brutalis").size();
    CHECK(noticeOf(b).text == "Exported " + juce::String(written) + " presets to Export");

    REQUIRE(f.processor->selectProgram(300));
    REQUIRE(gui::choose(b.bankMenu(), {"Import Presets..."}));
    REQUIRE(f.worker.finish());
    CHECK(noticeOf(b).text.startsWith("Loaded " + juce::String(written) + " presets into 301"));
    // In the files' natural order, "005 Five" after the factory's 001-004.
    const auto files = brutalis::PluginProcessor::presetFilesIn(folder);
    const auto five = std::ranges::find(files, folder.getChildFile("005 Five.brutalis"));
    REQUIRE(five != files.end());
    CHECK(f.processor->programName(300 + static_cast<std::size_t>(five - files.begin())) == "Five");

    // An empty folder.
    f.asker.file = f.root.getChildFile("Empty");
    (void)f.asker.file.createDirectory();
    REQUIRE(gui::choose(b.bankMenu(), {"Import Presets..."}));
    CHECK(noticeOf(b).text == "No presets in Empty");
}

TEST_CASE("Browser: what a file action reports, as text", "[plugin][browser]")
{
    CHECK(brutalis::slotList(std::vector<std::size_t>{72}) == "73");
    CHECK(brutalis::slotList(std::vector<std::size_t>{72, 89}) == "73 and 90");
    CHECK(brutalis::slotList(std::vector<std::size_t>{72, 89, 100}) == "73, 90 and 101");
    CHECK(brutalis::slotList(std::vector<std::size_t>{1, 2, 3, 4, 5}) == "2, 3, 4 and 2 more");

    brutalis::PluginProcessor::BankReport missing;
    missing.error = "missing";
    CHECK(brutalis::bankNotice(missing, "Leads").text == "Bank not loaded: Leads (not found)");
    CHECK(brutalis::bankNotice(missing, "Leads").warning);
    brutalis::PluginProcessor::BankReport damaged;
    damaged.found = true;
    damaged.refusedSlots = {72};
    CHECK(brutalis::bankNotice(damaged, "Leads").text == "Loaded bank Leads; slot 73 was damaged and is Init");
    damaged.refusedSlots = {72, 89};
    CHECK(brutalis::bankNotice(damaged, "Leads").text ==
          "Loaded bank Leads; slots 73 and 90 were damaged and are Init");
    brutalis::PluginProcessor::BankReport newerBank;
    newerBank.found = true;
    newerBank.newerPresets = 2;
    newerBank.skipped = 3;
    CHECK(brutalis::bankNotice(newerBank, "Leads").text ==
          "Loaded bank Leads; saved by a newer Brutalis; 3 settings skipped");
    CHECK(brutalis::bankNotice(newerBank, "Leads").warning);

    anoesis::interop::PresetLoad refused;
    refused.report.error = "not a preset";
    CHECK(brutalis::presetNotice(refused, "a.txt", 0).text == "Not loaded: a.txt (not a Brutalis preset)");
    anoesis::interop::PresetLoad newer;
    newer.preset = anoesis::interop::initPreset(brutalis::presets::layout());
    newer.report.newer = true;
    newer.report.unknown = 3;
    CHECK(brutalis::presetNotice(newer, "Pad.brutalis", 136).text ==
          "Loaded Pad.brutalis into 137; saved by a newer Brutalis; 3 settings skipped");
    CHECK(brutalis::presetNotice(newer, "Pad.brutalis", 136).warning);

    // A set of files names the first it refused.
    anoesis::interop::FilesLoad files;
    files.loaded = 3;
    files.refused.push_back(refused);
    files.refusedFiles = {1};
    files.dropped = 2;
    const std::vector<juce::String> names{
        "A.brutalis", "notes.brutalis", "B.brutalis", "C.brutalis", "D.brutalis", "E.brutalis",
    };
    CHECK(brutalis::filesNotice(files, 508, names).text ==
          juce::String::fromUTF8("Loaded 3 presets into 509\xe2\x80\x93"
                                 "512; 1 refused, notes.brutalis (not a Brutalis preset); 2 past slot 512 not loaded"));
    CHECK(brutalis::savedNotice(false, "x.brutalis").text == "Not saved: x.brutalis couldn't be written");
}

TEST_CASE("Browser: dropped files", "[plugin][browser]")
{
    Fixture f;
    brutalis::Browser b(*f.processor, f.asker, f.worker);
    CHECK(brutalis::Browser::wants({"/x/a.brutalis"}));
    CHECK(brutalis::Browser::wants({"/x/a.txt", "/x/B.BRUTALISBANK"}));
    CHECK_FALSE(brutalis::Browser::wants({"/x/a.fxp", "/x/b.txt"}));

    // Three presets in natural order into 11, 12, 13.
    const auto folder = f.root.getChildFile("Drop");
    (void)folder.createDirectory();
    juce::StringArray dropped;
    for (const auto* name : {"Pad 10", "Pad 2", "Pad 1"})
    {
        REQUIRE(f.processor->renameProgram(f.processor->currentProgram(), name));
        const auto file = folder.getChildFile(juce::String(name) + ".brutalis");
        REQUIRE(f.processor->savePresetFile(file));
        dropped.add(file.getFullPathName());
    }
    REQUIRE(f.processor->selectProgram(10));
    b.drop(dropped);
    REQUIRE(f.worker.finish());
    CHECK(f.processor->programName(10) == "Pad 1");
    CHECK(f.processor->programName(11) == "Pad 2");
    CHECK(f.processor->programName(12) == "Pad 10");
    CHECK(noticeOf(b).text == juce::String::fromUTF8("Loaded 3 presets into 11\xe2\x80\x93"
                                                     "13"));

    // A bank with a preset: the bank, and the preset said not loaded.
    const auto bank = f.root.getChildFile("Dropped.brutalisbank");
    REQUIRE(f.processor->saveBank(bank));
    b.drop({dropped[0], bank.getFullPathName()});
    REQUIRE(f.worker.finish());
    CHECK(noticeOf(b).text == "Loaded bank Dropped; the presets dropped with it were not loaded");
    CHECK(noticeOf(b).warning);

    // The editor takes a drop anywhere on its design.
    const Opened o(f);
    CHECK(o.editor->wantsFiles({dropped[1]}));
    CHECK_FALSE(o.editor->wantsFiles({"/x/a.wav"}));
    REQUIRE(f.processor->selectProgram(40));
    o.editor->dropFiles({dropped[1]});
    (void)o.editor->finishFileWork();
    CHECK(f.processor->programName(40) == "Pad 2");
    CHECK(o.editor->displayLine().notice() == "Loaded Pad 2.brutalis into 41");
}

TEST_CASE("Browser: the rename box, Enter applying, Esc and a click elsewhere cancelling", "[plugin][browser]")
{
    Fixture f;
    brutalis::Browser b(*f.processor, f.asker, f.worker);
    const auto before = f.processor->programName(0);
    brutalis::RenameBox box(b);
    box.setBounds(0, 0, 200, 24);
    CHECK_FALSE(box.isVisible());

    box.open();
    CHECK(box.isVisible());
    REQUIRE(box.getCurrentTextEditor() != nullptr);
    CHECK(box.getCurrentTextEditor()->getText() == juce::String(before));
    box.getCurrentTextEditor()->setText("Brass", false);
    box.escape();
    CHECK(box.getCurrentTextEditor() == nullptr);
    CHECK_FALSE(box.isVisible());
    CHECK(f.processor->programName(0) == before);

    box.open();
    box.getCurrentTextEditor()->setText("Brass", false);
    box.clickElsewhere();
    CHECK(f.processor->programName(0) == before);

    box.open();
    box.getCurrentTextEditor()->setText("Brass", false);
    box.enter();
    CHECK(f.processor->programName(0) == "Brass");
    CHECK_FALSE(box.isVisible());
}

TEST_CASE("Browser: a control's menu locks, unlocks, and names the group that holds it", "[plugin][browser]")
{
    Fixture f;
    brutalis::ControlMenus c(*f.processor);
    const auto cutoff = row("filter.a.cutoff");
    CHECK(gui::texts(c.row(cutoff)) ==
          std::vector<juce::String>{"# " + nameOf("filter.a.cutoff"), "Lock", "-", "MIDI Learn", "Forget CC 72"});
    REQUIRE(gui::choose(c.row(cutoff), {"Lock"}));
    CHECK(f.processor->locks().row(cutoff));
    REQUIRE(gui::choose(c.row(cutoff), {"Unlock"}));
    CHECK_FALSE(f.processor->locks().row(cutoff));

    // The panel's lock holds it.
    REQUIRE(gui::choose(c.panel("filter.a"), {"Lock Panel"}));
    CHECK(gui::texts(c.row(cutoff))[1] == "( ) Locked with Filter A");
    REQUIRE(gui::choose(c.panel("filter.a"), {"Unlock Panel"}));

    // A part's lock, from Part select's menu.
    CHECK(gui::texts(c.part()) == strings({"Lock Part A", "Lock Part B", "-", "Copy to Part A", "Copy to Part B"}));
    REQUIRE(gui::choose(c.part(), {"Lock Part A"}));
    CHECK(f.processor->locks().row(row("osc.a1.volume")));
    CHECK(gui::find(c.part(), {"Lock Part A"})->ticked);
    CHECK(gui::texts(c.row(row("osc.a1.volume")))[1] == "( ) Locked with Part A");

    // A modulation menu: Lock alone.
    CHECK(gui::texts(c.cell(0)).size() == 2);
    REQUIRE(gui::choose(c.cell(0), {"Lock"}));
    CHECK(f.processor->locks().cell(0));

    // Unlock All, Save Locks as Default.
    REQUIRE(gui::choose(c.locksMenu(), {"Unlock All"}));
    CHECK(f.processor->locks().lockedRows() == 0);
    CHECK(f.processor->locks().lockedCells() == 0);
    REQUIRE(gui::choose(c.locksMenu(), {"Lock Part B"}));
    REQUIRE(gui::choose(c.locksMenu(), {"Save Locks as Default"}));
    CHECK(f.store->defaultLocks() == "part.b");
}

TEST_CASE("Browser: MIDI learn from a control's menu, and a learn that takes another knob's default",
          "[plugin][browser]")
{
    Fixture f;
    brutalis::ControlMenus c(*f.processor);
    const auto cutoff = row("filter.a.cutoff");
    const auto control = row("filter_control.cutoff");
    REQUIRE(gui::choose(c.row(cutoff), {"MIDI Learn"}));
    CHECK(c.armed() == static_cast<std::int32_t>(cutoff));
    CHECK(gui::find(c.row(cutoff), {"Cancel Learn"}) != nullptr);
    CHECK_FALSE(c.poll().has_value());

    // Moving CC 74, Filter Control Cutoff's default: the map's own record
    // says what it took.
    f.block({juce::MidiMessage::controllerEvent(1, 74, 100)});
    CHECK(c.armed() == anoesis::interop::CcMap::none);
    const auto n = c.poll();
    REQUIRE(n.has_value());
    CHECK(n.value_or(brutalis::Notice{}).text == "CC 74 now moves " + nameOf("filter.a.cutoff") + "; " +
                                                     nameOf("filter_control.cutoff") +
                                                     " no longer follows it (its default CC)");
    CHECK(n.value_or(brutalis::Notice{}).warning);
    CHECK_FALSE(c.poll().has_value());
    CHECK(f.store->midiMap().ccOf(static_cast<std::int32_t>(control)) == -1);
    CHECK(gui::find(c.row(cutoff), {"Forget CC 74"}) != nullptr);

    // Another editor's menus see the learn but say nothing of it.
    brutalis::ControlMenus other(*f.processor);
    REQUIRE(gui::choose(c.row(control), {"MIDI Learn"}));
    f.block({juce::MidiMessage::controllerEvent(1, 20, 1)});
    CHECK_FALSE(other.poll().has_value());
    REQUIRE(c.poll().has_value());
    CHECK(c.poll() == std::nullopt);

    // Cancelled: nothing said.
    REQUIRE(gui::choose(c.row(control), {"MIDI Learn"}));
    REQUIRE(gui::choose(c.row(control), {"Cancel Learn"}));
    CHECK_FALSE(c.poll().has_value());

    // Forget, then the learnable program name.
    REQUIRE(gui::choose(c.row(cutoff), {"Forget CC 74"}));
    CHECK(f.store->midiMap().ccOf(static_cast<std::int32_t>(cutoff)) == -1);
    CHECK(gui::texts(c.learnable(brutalis::midi::Target::program)) == strings({"# Program", "MIDI Learn"}));
    CHECK(gui::texts(c.learnable(brutalis::midi::Target::bank)) == strings({"# Sub-bank", "MIDI Learn"}));
    REQUIRE(f.store->setRespondToCcs(false));
    CHECK(gui::texts(c.row(cutoff)).back() == "( ) MIDI Learn (CCs are off)");
}

TEST_CASE("Browser: every panel's menu", "[plugin][browser]")
{
    Fixture f;
    brutalis::ControlMenus c(*f.processor);
    const auto panels = brutalis::lockPanels();
    CHECK(panels.size() == 33);
    for (const auto& p : panels)
    {
        CHECK(gui::find(c.panel(p), {"Lock Panel"}) != nullptr);
    }
    CHECK(gui::texts(c.panel("fx.delay")) == strings({"# Delay", "Copy", "Paste", "Init", "-", "Lock Panel"}));
    CHECK(gui::texts(c.panel("arp")) == strings({"# Arpeggiator", "Copy", "Paste", "Init", "-", "Lock Panel"}));
    CHECK(gui::texts(c.panel("osc.a1")) == strings({"# Osc A1", "Copy To", "-", "Lock Panel"}));
    CHECK(gui::texts(gui::find(c.panel("osc.a1"), {"Copy To"})->submenu()) == strings({"Osc A2", "Osc B1", "Osc B2"}));
    CHECK(gui::texts(gui::find(c.panel("lfo.2"), {"Copy To"})->submenu()) == strings({"LFO 1"}));

    // Copy To: Osc A1 onto Osc B2.
    edit(*f.processor, "osc.a1.volume", 0.123f);
    REQUIRE(gui::choose(c.panel("osc.a1"), {"Copy To", "Osc B2"}));
    f.block({});
    CHECK_THAT(f.processor->parameter(row("osc.b2.volume")).getValue(), WithinAbs(0.123, 1e-6));

    // The delay's Copy, Init and Paste.
    edit(*f.processor, "fx.delay.feedback", 0.7f);
    REQUIRE(gui::choose(c.panel("fx.delay"), {"Copy"}));
    REQUIRE(gui::choose(c.panel("fx.delay"), {"Init"}));
    f.block({});
    CHECK_THAT(f.processor->parameter(row("fx.delay.feedback")).getValue(),
               WithinAbs(f.processor->parameter(row("fx.delay.feedback")).getDefaultValue(), 1e-6));
    REQUIRE(gui::choose(c.panel("fx.delay"), {"Paste"}));
    f.block({});
    CHECK_THAT(f.processor->parameter(row("fx.delay.feedback")).getValue(), WithinAbs(0.7, 1e-6));
}

TEST_CASE("Browser: the settings page's controls, a factor rebuilding once per drag", "[plugin][browser]")
{
    Fixture f;
    const auto theme = brutalis::brutalisTheme();
    brutalis::SettingsPage page(*f.processor, f.asker, theme);

    const auto& t = page.table();
    CHECK(t.text(static_cast<std::size_t>(brutalis::Setting::tuning), t.value(0)) == "440.0 Hz");
    CHECK(t.text(static_cast<std::size_t>(brutalis::Setting::drift), t.value(1)) == "1.50 cents");
    CHECK(t.text(static_cast<std::size_t>(brutalis::Setting::realtime), t.value(2)) == "2x");
    CHECK(t.text(static_cast<std::size_t>(brutalis::Setting::render), t.value(3)) == "4x");

    auto& tune = page.control(brutalis::Setting::tuning);
    headless::dragBy(tune, middle(tune), 50.0f);
    CHECK(f.processor->settings().masterTuneHz < 440.0f);

    const auto rebuilds = f.processor->rebuilds();
    auto& rt = page.control(brutalis::Setting::realtime);
    headless::dragBy(rt, middle(rt), -60.0f, 12);
    CHECK(f.processor->settings().realtime > 2);
    CHECK(f.processor->rebuilds() == rebuilds + 1);
    CHECK(t.applied() == 1);

    auto& respond = page.control(brutalis::Setting::respondToCcs);
    headless::click(respond, middle(respond));
    CHECK_FALSE(f.store->respondsToCcs());
    auto& hz = page.control(brutalis::Setting::cutoffInHz);
    headless::click(hz, middle(hz));
    CHECK(f.processor->cutoffInHz());

    // A click's onClick, called as the button calls it (triggerClick() posts).
    page.button("Save as Default")->onClick();
    CHECK(juce::exactlyEqual(f.store->defaults().masterTuneHz, f.processor->settings().masterTuneHz));
    f.asker.file = f.root.getChildFile("Elsewhere");
    page.button("Choose Folder...")->onClick();
    CHECK(juce::String(f.store->contentFolder()) == f.asker.file.getFullPathName());
    page.button("Default Folder")->onClick();
    CHECK(f.store->contentFolder().empty());
}

TEST_CASE("Browser: MENU, and Size and Show Keyboard moved into it", "[plugin][browser]")
{
    Fixture f;
    Opened o(f);
    auto& editor = *o.editor;
    headless::click(editor.menuButton(), middle(editor.menuButton()));
    CHECK(gui::texts(o.menu) ==
          strings({"Preset", "Bank", "-", "Locks", "-", "Size", "[x] Show Keyboard", "-", "Settings..."}));
    const auto m = editor.mainMenu();
    REQUIRE(gui::choose(m, {"Size", "150 %"}));
    CHECK_THAT(editor.scale(), WithinAbs(1.5, 1e-6));
    CHECK(juce::exactlyEqual(f.processor->editorScale(), 1.5f));
    REQUIRE(gui::choose(editor.mainMenu(), {"Show Keyboard"}));
    CHECK_FALSE(f.processor->keyboardShown());
    CHECK_FALSE(editor.keyboardVisible());
    CHECK(gui::texts(editor.mainMenu())[6] == "Show Keyboard");

    // Settings... opens the page over the panels; Browse closes it and opens
    // the browser's; Done and Close close each.
    CHECK(editor.settingsPage() == nullptr);
    REQUIRE(gui::choose(editor.mainMenu(), {"Settings..."}));
    REQUIRE(editor.settingsPage() != nullptr);
    CHECK(editor.settingsPage()->isVisible());
    auto& browse = editor.browserLine().tile(brutalis::BrowserLine::Part::browse);
    headless::click(browse, middle(browse));
    CHECK(editor.settingsPage() == nullptr);
    REQUIRE(editor.browserPage() != nullptr);
    editor.browserPage()->button("Close")->onClick();
    CHECK(editor.browserPage() == nullptr);
    REQUIRE(gui::choose(editor.mainMenu(), {"Settings..."}));
    editor.settingsPage()->button("Done")->onClick();
    CHECK(editor.settingsPage() == nullptr);
}

TEST_CASE("Browser: the header's line, driven by clicks", "[plugin][browser]")
{
    Fixture f;
    Opened o(f);
    auto& line = o.editor->browserLine();
    using Part = brutalis::BrowserLine::Part;
    const auto click = [&line](Part p, juce::ModifierKeys mods = {})
    {
        auto& t = line.tile(p);
        headless::click(t, middle(t), mods);
    };
    click(Part::next);
    CHECK(f.processor->currentProgram() == 1);
    click(Part::previous);
    click(Part::previous);
    CHECK(f.processor->currentProgram() == 511);
    (void)o.editor->tick();
    CHECK(line.shown().title.startsWith("512: "));

    // The name: its sub-bank's popup of 128, four columns asked.
    click(Part::name);
    REQUIRE(o.menu.size() == 128);
    CHECK(o.menu.front().text.startsWith("385: "));
    CHECK(o.columns == 4);
    // A right-click on the name or an arrow: learn.
    click(Part::name, rightClick);
    CHECK(gui::texts(o.menu).front() == "# Program");
    click(Part::next, rightClick);
    CHECK(gui::texts(o.menu).front() == "# Next program");
    // The dot: the rename box over the name.
    click(Part::dot);
    CHECK(o.editor->renameBox().isVisible());
    CHECK(o.editor->renameBox().getBounds().intersects(line.tile(Part::name).getBounds() + line.getPosition()));
    o.editor->renameBox().escape();
    // The edited mark at the tick.
    edit(*f.processor, "filter.a.cutoff", 0.25f);
    (void)o.editor->tick();
    CHECK(line.shown().edited);
    const auto handler = line.tile(Part::name).createAccessibilityHandler();
    CHECK(handler->getDescription().endsWith(", edited"));
}

TEST_CASE("Browser: the page of 128, driven by clicks", "[plugin][browser]")
{
    Fixture f;
    Opened o(f);
    auto& editor = *o.editor;
    editor.openBrowser(true);
    REQUIRE(editor.browserPage() != nullptr);
    const auto& page = *editor.browserPage();
    CHECK(page.isVisible());
    CHECK(editor.browserLine().tile(brutalis::BrowserLine::Part::browse).isVisible());
    CHECK(page.subBankShown() == 0);
    headless::click(page.tab(2), middle(page.tab(2)));
    CHECK(page.subBankShown() == 2);
    headless::click(page.row(40), middle(page.row(40)));
    CHECK(f.processor->currentProgram() == 296);
    CHECK(editor.browserPage() != nullptr); // left open
    // Every row inside the page, none over the buttons; each a screen
    // reader's button named by its program.
    for (std::size_t i = 0; i < 128; ++i)
    {
        const auto r = page.row(i).getBounds();
        CHECK(page.getLocalBounds().contains(r));
        CHECK_FALSE(r.intersects(page.button("Init")->getBounds()));
    }
    CHECK(page.row(40).createAccessibilityHandler()->getTitle() ==
          brutalis::programTitle(296, f.processor->programName(296)));
    page.button("Init")->onClick();
    CHECK(f.processor->programName(296) == "Init");
    CHECK(brutalis::BrowserPage::buttonTexts().size() == 11);
    // A right-click on a tab: learn of bank select.
    headless::click(page.tab(1), middle(page.tab(1)), rightClick);
    CHECK(gui::texts(o.menu).front() == "# Sub-bank");
    // The page shows a rename at the next tick.
    REQUIRE(f.processor->renameProgram(296, "Renamed"));
    (void)editor.tick();
    CHECK(page.row(40).getTitle() == "297: Renamed");
}

TEST_CASE("Browser: the editor's menus on every control, panel and Part select", "[plugin][browser]")
{
    Fixture f;
    Opened o(f);
    auto& editor = *o.editor;
    const auto cutoff = row("filter.a.cutoff");
    auto& knob = editor.control(cutoff);
    headless::click(knob, middle(knob), rightClick);
    CHECK(gui::texts(o.menu).front() == "# " + nameOf("filter.a.cutoff"));
    // A modulation menu: Lock alone.
    auto* slot = editor.find(brutalis::session::destinationName(0));
    REQUIRE(slot != nullptr);
    headless::click(*slot, middle(*slot), rightClick);
    CHECK(gui::texts(o.menu).size() == 2);
    // Part select.
    auto* part = editor.find(brutalis::session::partName);
    REQUIRE(part != nullptr);
    headless::click(*part, middle(*part), rightClick);
    CHECK(gui::texts(o.menu).front() == "Lock Part A");
    // Each panel's ▼: its panel's menu; the deck's is the shown page's.
    auto* filter = editor.panelFor("filter.a");
    REQUIRE(filter != nullptr);
    headless::click(*filter, filter->menuArea().getCentre().toFloat());
    CHECK(gui::texts(o.menu).front() == "# Filter A");
    auto* deck = editor.panelFor("arp");
    REQUIRE(deck != nullptr);
    headless::click(*deck, deck->menuArea().getCentre().toFloat());
    CHECK(gui::texts(o.menu).front() == "# Arpeggiator");
    f.processor->showDeckPage(6);
    (void)editor.tick();
    CHECK(editor.panelFor("fx.delay") == deck);
    headless::click(*deck, deck->menuArea().getCentre().toFloat());
    CHECK(gui::texts(o.menu).front() == "# Delay");
    // Every lock panel the editor shows has a frame with its menu, but
    // Sync's: one toggle in the header, its row's lock the panel's.
    for (const auto& p : brutalis::lockPanels())
    {
        CAPTURE(p);
        CHECK((editor.panelFor(p) != nullptr) == (p != "tempo"));
    }
}

TEST_CASE("Browser: a locked control shows its padlock and an armed learn its ring, at the tick", "[plugin][browser]")
{
    Fixture f;
    Opened o(f);
    auto& editor = *o.editor;
    const auto cutoff = row("filter.a.cutoff");
    auto& knob = editor.control(cutoff);
    CHECK_FALSE(knob.locked());
    brutalis::ControlMenus c(*f.processor);
    REQUIRE(gui::choose(c.row(cutoff), {"Lock"}));
    (void)editor.tick();
    CHECK(knob.locked());
    // A panel's lock marks each control it holds; a part's too.
    REQUIRE(gui::choose(c.panel("filter.a"), {"Lock Panel"}));
    (void)editor.tick();
    CHECK(editor.control(row("filter.a.resonance")).locked());
    REQUIRE(gui::choose(c.locksMenu(), {"Unlock All"}));
    (void)editor.tick();
    CHECK_FALSE(knob.locked());
    REQUIRE(gui::choose(c.part(), {"Lock Part B"}));
    (void)editor.tick();
    CHECK(editor.control(row("osc.b1.volume")).locked());
    CHECK_FALSE(editor.control(row("osc.a1.volume")).locked());

    // A learn armed in another instance's editor shows here: one map.
    REQUIRE(gui::choose(c.row(cutoff), {"MIDI Learn"}));
    (void)editor.tick();
    CHECK(knob.learning());
    f.block({juce::MidiMessage::controllerEvent(1, 74, 100)});
    (void)editor.tick();
    CHECK_FALSE(knob.learning());

    // Armed from this editor's own menu: the notice on the display line.
    headless::click(knob, middle(knob), rightClick);
    REQUIRE(gui::choose(o.menu, {"MIDI Learn"}));
    (void)editor.tick();
    CHECK(knob.learning());
    // A CC no default holds (from MIDI's undefined 102-119, clear of bank
    // select): no one displaced, no warning.
    const auto& map = f.store->midiMap();
    int free = 102;
    while (free < 128 && (map.target(free) != anoesis::interop::CcMap::none || map.isReserved(free)))
    {
        ++free;
    }
    REQUIRE(free < 128);
    f.block({juce::MidiMessage::controllerEvent(1, free, 100)});
    (void)editor.tick();
    CHECK(editor.displayLine().notice() == "CC " + juce::String(free) + " now moves " + nameOf("filter.a.cutoff"));
    CHECK_FALSE(editor.displayLine().warning());
}

TEST_CASE("Browser: a long notice is cut on the display line, the whole in its tooltip", "[plugin][browser]")
{
    Fixture f;
    Opened o(f);
    auto& editor = *o.editor;
    // A bank whose slots were damaged: the report is longer than the line.
    const auto folder = brutalis::banks::banksFolder(*f.store);
    const auto file = folder.getChildFile("Leads and Basses 2026.brutalisbank");
    REQUIRE(f.processor->saveBank(file));
    auto text = file.loadFileAsString();
    // Four presets of the first sub-bank given a value that isn't a number.
    for (const auto* slot : {"slot=\"73\"", "slot=\"90\"", "slot=\"101\"", "slot=\"120\""})
    {
        const auto at = text.indexOf(slot);
        REQUIRE(at > 0);
        const juce::String attribute{"osc.a1.voices=\""};
        const auto value = text.indexOf(at, attribute);
        REQUIRE(value > at);
        text = text.replaceSection(value + attribute.length(), 1, "x");
    }
    REQUIRE(file.replaceWithText(text));
    REQUIRE(gui::choose(editor.mainMenu(), {"Bank", "Leads and Basses 2026"}));
    REQUIRE(editor.finishFileWork());
    auto& line = editor.displayLine();
    CHECK(line.notice() == "Loaded bank Leads and Basses 2026; slots 73, 90, 101 and 1 more were damaged and are Init");
    CHECK(line.warning());
    CHECK(line.getTooltip() == line.notice());
    // Shown by the editor's own tooltip window, as a plugin's must be, in the
    // design, so the zoom scales it.
    const auto children = editor.design().getChildren();
    CHECK(std::ranges::any_of(children, [](const juce::Component* c)
                              { return dynamic_cast<const juce::TooltipWindow*>(c) != nullptr; }));
    const auto font = editor.theme().lcdFont();
    CHECK(juce::GlyphArrangement::getStringWidth(font, line.notice()) > static_cast<float>(line.getWidth()));
    // A touch puts the control back.
    auto& knob = editor.control(row("filter.a.cutoff"));
    headless::click(knob, middle(knob));
    (void)editor.tick();
    CHECK(line.notice().isEmpty());
    CHECK(line.name() == nameOf("filter.a.cutoff"));
}

// ---------------------------------------------------------------------------
// A bank the instance couldn't open without the editor asking (M1.12 task 4,
// docs/plugin/host-checks.md#found-while-writing-the-procedure): a session's
// bank file gone, or a new instance's default bank, told once by the editor.

namespace
{

juce::MemoryBlock browserSessionOf(brutalis::PluginProcessor& p)
{
    juce::MemoryBlock block;
    p.getStateInformation(block);
    return block;
}

void browserRestore(brutalis::PluginProcessor& p, const juce::MemoryBlock& block)
{
    p.setStateInformation(block.getData(), static_cast<int>(block.getSize()));
}

} // namespace

TEST_CASE("Browser: what a bank opened without the editor reports, as text", "[plugin][browser]")
{
    using News = brutalis::PluginProcessor::BankNews;
    brutalis::PluginProcessor::BankReport missing;
    missing.error = "missing";
    const auto gone = brutalis::bankNewsNotice(News{.report = missing, .bank = "Gone", .restored = true});
    REQUIRE(gone.has_value());
    CHECK(gone.value_or(brutalis::Notice{}).text ==
          "Bank not loaded: Gone (not found); the project's own slots are kept, the others are Init");
    CHECK(gone.value_or(brutalis::Notice{}).warning);

    const auto fallback = brutalis::bankNewsNotice(News{.report = missing, .bank = "Mine", .restored = false});
    REQUIRE(fallback.has_value());
    CHECK(fallback.value_or(brutalis::Notice{}).text ==
          "Default bank not loaded: Mine (not found); the factory bank is open instead");
    CHECK(fallback.value_or(brutalis::Notice{}).warning);

    // Read as it should be: nothing to say.
    brutalis::PluginProcessor::BankReport read;
    read.found = true;
    CHECK_FALSE(brutalis::bankNewsNotice(News{.report = read, .bank = "Fine", .restored = true}).has_value());
    // No file named (the factory bank): nothing either.
    CHECK_FALSE(brutalis::bankNewsNotice(News{.report = {}, .bank = {}, .restored = true}).has_value());

    // Read with damage: a load's own report.
    read.refusedSlots = {72};
    const auto damaged = brutalis::bankNewsNotice(News{.report = read, .bank = "Fine", .restored = true});
    REQUIRE(damaged.has_value());
    CHECK(damaged.value_or(brutalis::Notice{}).text == "Loaded bank Fine; slot 73 was damaged and is Init");
}

TEST_CASE("Browser: a session whose bank file is gone is told by the editor, once", "[plugin][browser]")
{
    Fixture f;
    // A bank outside the banks folder, so a restore can't find it by name.
    const auto file = f.root.getChildFile("Gone.brutalisbank");
    REQUIRE(f.processor->saveBank(file));
    REQUIRE(f.processor->loadBank(file).found);
    REQUIRE(f.processor->renameProgram(4, "Kept"));
    const auto saved = browserSessionOf(*f.processor);
    const auto expected =
        juce::String{"Bank not loaded: Gone (not found); the project's own slots are kept, the others are Init"};

    SECTION("the editor opened after the restore")
    {
        REQUIRE(file.deleteFile());
        browserRestore(*f.processor, saved);
        REQUIRE_FALSE(f.processor->lastBankLoad().found);
        {
            Opened o(f);
            (void)o.editor->tick();
            CHECK(o.editor->displayLine().notice() == expected);
            CHECK(o.editor->displayLine().warning());
        }
        // Told: an editor opened again says nothing.
        Opened again(f);
        (void)again.editor->tick();
        CHECK(again.editor->displayLine().notice().isEmpty());
        CHECK(f.processor->programName(4) == "Kept");
    }

    SECTION("a restore behind an open editor")
    {
        Opened o(f);
        (void)o.editor->tick();
        CHECK(o.editor->displayLine().notice().isEmpty());
        REQUIRE(file.deleteFile());
        browserRestore(*f.processor, saved);
        (void)o.editor->tick();
        CHECK(o.editor->displayLine().notice() == expected);
    }

    SECTION("a restore that found its file says nothing")
    {
        browserRestore(*f.processor, saved);
        REQUIRE(f.processor->lastBankLoad().found);
        Opened o(f);
        (void)o.editor->tick();
        CHECK(o.editor->displayLine().notice().isEmpty());
    }

    SECTION("a bank loaded since the restore: the restore's news is stale")
    {
        REQUIRE(file.deleteFile());
        browserRestore(*f.processor, saved);
        f.processor->loadFactoryBank();
        Opened o(f);
        (void)o.editor->tick();
        CHECK(o.editor->displayLine().notice().isEmpty());
    }
}

TEST_CASE("Browser: a new instance whose default bank is gone is told by the editor", "[plugin][browser]")
{
    Fixture f;
    const auto file = f.root.getChildFile("Mine.brutalisbank");
    REQUIRE(f.processor->saveBank(file));
    REQUIRE(f.store->setDefaultBank(file.getFullPathName().toStdString()));
    REQUIRE(file.deleteFile());
    const brutalis::InstanceSettings settings;
    brutalis::PluginProcessor fresh{brutalis::PluginProcessor::Options{
        .seed = 6,
        .store = f.store.get(),
        .settings = settings,
        .clipboard = &f.clipboard,
    }};
    REQUIRE_FALSE(fresh.lastBankLoad().found);
    brutalis::PluginEditor editor{fresh, &f.asker};
    (void)editor.tick();
    CHECK(editor.displayLine().notice() ==
          "Default bank not loaded: Mine (not found); the factory bank is open instead");
}

// ---------------------------------------------------------------------------
// The processor's calls the editor needed (docs/gui/browser.md#as-built)

TEST_CASE("Processor: a slot's metadata without a copy of the bank", "[plugin][browser]")
{
    Fixture f;
    const auto bank = f.processor->bank();
    for (std::size_t slot = 0; slot < bank.presets.size(); slot += 37)
    {
        const auto meta = f.processor->programMeta(slot);
        CHECK(meta.name == bank.presets[slot].meta.name);
        CHECK(meta.category == bank.presets[slot].meta.category);
        CHECK(meta.author == bank.presets[slot].meta.author);
    }
    REQUIRE(f.processor->renameProgram(3, "Renamed"));
    CHECK(f.processor->programMeta(3).name == "Renamed");
    CHECK(f.processor->programMeta(brutalis::banks::slots).name.empty());
}

TEST_CASE("Processor: one preset saved to a file, the patch playing with its slot's metadata", "[plugin][browser]")
{
    Fixture f;
    REQUIRE(f.processor->selectProgram(2));
    edit(*f.processor, "filter.a.cutoff", 0.31f);
    const auto file = f.root.getChildFile("One.brutalis");
    REQUIRE(f.processor->savePresetFile(file));
    juce::MemoryBlock bytes;
    REQUIRE(file.loadFileAsData(bytes));
    const auto load = anoesis::interop::decodePreset(brutalis::presets::layout(),
                                                     {static_cast<const char*>(bytes.getData()), bytes.getSize()},
                                                     brutalis::presets::migrations());
    REQUIRE(load.preset.has_value());
    const auto preset = load.preset.value_or(anoesis::interop::Preset{});
    CHECK(preset.patch.rows == f.processor->patch().rows);
    CHECK(preset.meta.name == f.processor->programName(2));
    CHECK(preset.meta.category == f.processor->programMeta(2).category);
    // A folder that can't be written: false.
    CHECK_FALSE(f.processor->savePresetFile(f.root.getChildFile("One.brutalis").getChildFile("x.brutalis")));
}

TEST_CASE("Processor: preset files read apart and placed after, as one load places them", "[plugin][browser]")
{
    Fixture f;
    const auto folder = f.root.getChildFile("Read");
    (void)folder.createDirectory();
    std::vector<juce::File> files;
    for (const auto* name : {"b", "a"})
    {
        REQUIRE(f.processor->renameProgram(f.processor->currentProgram(), name));
        files.push_back(folder.getChildFile(juce::String(name) + ".brutalis"));
        REQUIRE(f.processor->savePresetFile(files.back()));
    }
    files.push_back(folder.getChildFile("broken.brutalis"));
    REQUIRE(files.back().replaceWithText("not a preset"));
    CHECK(brutalis::PluginProcessor::presetFilesIn(folder) ==
          std::vector<juce::File>{folder.getChildFile("a.brutalis"), folder.getChildFile("b.brutalis"),
                                  folder.getChildFile("broken.brutalis")});

    REQUIRE(f.processor->selectProgram(510));
    auto loads = brutalis::PluginProcessor::readPresetFiles(files);
    REQUIRE(loads.size() == 3);
    const auto r = f.processor->placePresets(std::move(loads));
    CHECK(r.loaded == 2);
    CHECK(r.refused.empty()); // the third file was past slot 512
    CHECK(r.dropped == 1);
    CHECK(f.processor->programName(510) == "b");
    CHECK(f.processor->programName(511) == "a");

    REQUIRE(f.processor->selectProgram(100));
    const auto viaLoad = f.processor->loadPresetFiles(files);
    CHECK(viaLoad.loaded == 2);
    CHECK(viaLoad.refusedFiles == std::vector<std::size_t>{2});
    const auto imported = f.processor->importPresets(folder);
    CHECK(imported.loaded == 2);
    CHECK(imported.refusedFiles == std::vector<std::size_t>{2});
    CHECK(f.processor->programName(100) == "a");
}

TEST_CASE("Processor: export writes each slot that isn't the init preset, numbered", "[plugin][browser]")
{
    Fixture f;
    const auto folder = f.root.getChildFile("Exported");
    auto bank = f.processor->bank();
    const auto init = anoesis::interop::initPreset(brutalis::presets::layout());
    std::size_t named = 0;
    for (const auto& p : bank.presets)
    {
        named += anoesis::interop::samePreset(p, init) ? 0U : 1U;
    }
    CHECK(brutalis::PluginProcessor::exportPresets(bank, folder) == named);
    CHECK(static_cast<std::size_t>(folder.getNumberOfChildFiles(juce::File::findFiles, "*.brutalis")) == named);
    CHECK(folder.getChildFile("002 " + juce::String(brutalis::presets::fileName(bank.presets[1].meta.name)))
              .existsAsFile());
}

TEST_CASE("Processor: the factory bank on its own, after another bank", "[plugin][browser]")
{
    Fixture f;
    const auto factoryName = f.processor->programName(1);
    const auto file = f.root.getChildFile("Other.brutalisbank");
    REQUIRE(f.processor->renameProgram(1, "Other"));
    REQUIRE(f.processor->saveBank(file));
    REQUIRE(f.processor->loadBank(file).found);
    CHECK(f.processor->factoryBankVersion() == 0);
    REQUIRE(f.processor->selectProgram(1));
    f.processor->loadFactoryBank();
    CHECK(f.processor->bankFile() == juce::File{});
    CHECK(f.processor->factoryBankVersion() == brutalis::banks::factoryVersion);
    CHECK(f.processor->programName(1) == factoryName);
    CHECK(f.processor->currentProgram() == 1);
}

TEST_CASE("Processor: a bank's report counts presets from a newer Brutalis and settings skipped", "[plugin][browser]")
{
    Fixture f;
    const auto file = f.root.getChildFile("Newer.brutalisbank");
    REQUIRE(f.processor->saveBank(file));
    auto text = file.loadFileAsString();
    // Slot 1's preset from a newer format, with a row this build doesn't know.
    const auto at = text.indexOf("slot=\"1\"");
    const juce::String tag{"<brutalis_preset format=\"1\""};
    const auto preset = text.substring(0, at).lastIndexOf(tag);
    REQUIRE(preset > 0);
    text = text.replaceSection(preset, tag.length(), "<brutalis_preset format=\"9\"");
    const auto rows = text.indexOf(preset, "<rows ");
    text = text.replaceSection(rows, 6, "<rows osc.a9.future=\"0.5\" ");
    REQUIRE(file.replaceWithText(text));
    const auto report = f.processor->loadBank(file);
    REQUIRE(report.found);
    CHECK(report.newerPresets == 1);
    CHECK_FALSE(report.newer);
    CHECK(report.skipped >= 1);
}

TEST_CASE("Processor: a bank saved in parts, its file written off the message thread", "[plugin][browser]")
{
    Fixture f;
    const auto file = f.root.getChildFile("Parts.brutalisbank");
    edit(*f.processor, "filter.a.cutoff", 0.4f); // kept in its slot by the save
    const auto saved = f.processor->bankToSave();
    REQUIRE(saved.bank != nullptr);
    bool written = false;
    std::thread writer([&] { written = brutalis::PluginProcessor::writeBank(file, *saved.bank); });
    writer.join();
    REQUIRE(written);
    REQUIRE(f.processor->bankWritten(file, saved));
    CHECK(f.processor->bankFile() == file);
    CHECK_FALSE(f.processor->edited()); // the slot's reference is what was saved
    CHECK(f.processor->lastBankLoad().found);

    // Another bank loaded while the file was written: the instance keeps it.
    const auto other = f.root.getChildFile("Other.brutalisbank");
    const auto late = f.processor->bankToSave();
    REQUIRE(f.processor->saveBank(other));
    REQUIRE(f.processor->loadBank(file).found);
    REQUIRE(brutalis::PluginProcessor::writeBank(f.root.getChildFile("Late.brutalisbank"), *late.bank));
    CHECK_FALSE(f.processor->bankWritten(f.root.getChildFile("Late.brutalisbank"), late));
    CHECK(f.processor->bankFile() == file);

    // A bank load alone overtakes a save in flight, and so does the factory
    // bank.
    const auto third = f.root.getChildFile("Third.brutalisbank");
    const auto beforeLoad = f.processor->bankToSave();
    REQUIRE(f.processor->loadBank(other).found);
    REQUIRE(brutalis::PluginProcessor::writeBank(third, *beforeLoad.bank));
    CHECK_FALSE(f.processor->bankWritten(third, beforeLoad));
    CHECK(f.processor->bankFile() == other);
    const auto beforeFactory = f.processor->bankToSave();
    f.processor->loadFactoryBank();
    REQUIRE(brutalis::PluginProcessor::writeBank(third, *beforeFactory.bank));
    CHECK_FALSE(f.processor->bankWritten(third, beforeFactory));
    CHECK(f.processor->bankFile() == juce::File{});
}

TEST_CASE("Browser: an editor opened on an edited patch says so to a screen reader", "[plugin][browser]")
{
    // A project reopened: the patch is edited before the editor exists.
    Fixture f;
    REQUIRE(f.processor->selectProgram(1));
    f.block({});
    edit(*f.processor, "filter.a.cutoff", 0.3f);
    f.block({});
    const auto saved = browserSessionOf(*f.processor);
    Fixture g;
    browserRestore(*g.processor, saved);
    g.block({});
    REQUIRE(g.processor->edited());

    Opened o(g);
    const auto& line = o.editor->browserLine();
    using Part = brutalis::BrowserLine::Part;
    CHECK(line.shown().edited);
    CHECK(line.tile(Part::name).createAccessibilityHandler()->getDescription() == "2: Pad, edited");
    (void)o.editor->tick(); // nothing changes at the tick
    CHECK(line.tile(Part::name).createAccessibilityHandler()->getDescription() == "2: Pad, edited");
}
