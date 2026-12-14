// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The browser, the menus and the settings page (M1.11 task 5, stage 1;
// docs/gui/browser.md): every menu's entries, each one a processor call; the
// browser's line; what a load reports; drops; the rename box; locking and
// MIDI learn from the menus; the two settings candidates; the two browser
// views driven by clicks.

#include "browser_candidates.hpp"

#include "bank_layout.hpp"
#include "brutalis_theme.hpp"
#include "locking.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"
#include "preset_layout.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <memory>
#include <string>
#include <vector>

namespace
{

namespace bc = brutalis::browser_candidates;
namespace headless = anoesis::gui::headless;
using Catch::Matchers::WithinAbs;

struct Fixture
{
    juce::ScopedJuceInitialiser_GUI juce;
    juce::File root = juce::File::createTempFile("brutalis-browser");
    std::unique_ptr<brutalis::SettingsStore> store;
    anoesis::interop::MemoryClipboard clipboard;
    std::unique_ptr<brutalis::PluginProcessor> processor;
    bc::ScriptedAsker asker;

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
    for (const auto* s : list)
    {
        out.emplace_back(s);
    }
    return out;
}

/// The browser's notice, or an empty one.
bc::Notice noticeOf(const bc::Browser& b)
{
    return b.notice().value_or(bc::Notice{});
}

/// A drag of a row through the processor, as the editor's knob does.
void edit(brutalis::PluginProcessor& p, std::string_view id, float value)
{
    p.beginDrag(row(id));
    p.drag(row(id), value);
    p.endDrag(row(id));
}

} // namespace

TEST_CASE("browser candidates: the line shows 137: name, the edited mark and the sub-bank",
          "[plugin][browser-candidates]")
{
    Fixture f;
    const bc::Browser b(*f.processor, f.asker);
    REQUIRE(f.processor->selectProgram(136));
    auto s = b.read();
    CHECK(s.slot == 136);
    CHECK(s.subBank == 1);
    CHECK(s.title == bc::programTitle(136, f.processor->programName(136)));
    CHECK(s.title.startsWith("137: "));
    CHECK_FALSE(s.edited);
    CHECK(s.bank == "Factory");

    edit(*f.processor, "filter.a.cutoff", 0.25f);
    CHECK(b.read().edited);
    f.processor->resetPreset();
    f.block({}); // the load lands before the next block
    CHECK_FALSE(b.read().edited);
}

TEST_CASE("browser candidates: the popup of 128 is a sub-bank, the current ticked, categories at the right",
          "[plugin][browser-candidates]")
{
    Fixture f;
    const bc::Browser b(*f.processor, f.asker);
    REQUIRE(f.processor->selectProgram(130));
    const auto m = b.programs(1);
    REQUIRE(m.size() == 128);
    CHECK(m.front().text.startsWith("129: "));
    CHECK(m.back().text.startsWith("256: "));
    for (std::size_t i = 0; i < m.size(); ++i)
    {
        CHECK(m[i].ticked == (i == 2));
    }
    // The factory bank's first presets carry categories.
    const auto first = b.programs(0);
    const auto meta = b.meta(1);
    CHECK(first[1].right == juce::String(meta.category));

    REQUIRE(bc::choose(b.programs(3), {m.front().text.replace("129", "385")}));
    CHECK(f.processor->currentProgram() == 384);
}

TEST_CASE("browser candidates: the preset menu's entries are the processor's calls", "[plugin][browser-candidates]")
{
    Fixture f;
    bc::Browser b(*f.processor, f.asker);
    CHECK(bc::texts(b.presetMenu()) == strings({"Load...", "Save As...", "-", "Copy", "Paste", "Insert", "Delete", "-",
                                                "Rename...", "Init", "Randomize", "( ) Reset"}));

    // Copy in slot 2, Paste in slot 10: the same patch and name.
    REQUIRE(f.processor->selectProgram(1));
    edit(*f.processor, "osc.a1.volume", 0.3f);
    const auto copied = f.processor->patch();
    REQUIRE(bc::choose(b.presetMenu(), {"Copy"}));
    REQUIRE(f.processor->selectProgram(9));
    REQUIRE(bc::choose(b.presetMenu(), {"Paste"}));
    f.block({});
    CHECK(f.processor->patch().rows == copied.rows);

    // Reset is enabled once edited.
    edit(*f.processor, "osc.a1.volume", 0.9f);
    CHECK(bc::texts(b.presetMenu()).back() == "Reset");

    // Init names the slot "Init".
    REQUIRE(bc::choose(b.presetMenu(), {"Init"}));
    CHECK(f.processor->programName(9) == "Init");

    // Rename... asks the editor's box.
    int renames = 0;
    b.onRename = [&renames]
    {
        ++renames;
    };
    REQUIRE(bc::choose(b.presetMenu(), {"Rename..."}));
    CHECK(renames == 1);

    // Save As... then Load... into another slot: the same patch back.
    edit(*f.processor, "filter.a.cutoff", 0.2f);
    f.asker.file = f.root.getChildFile("Saved.brutalis");
    REQUIRE(bc::choose(b.presetMenu(), {"Save As..."}));
    REQUIRE(f.asker.file.existsAsFile());
    REQUIRE(b.notice().has_value());
    CHECK(noticeOf(b).text == "Saved Saved.brutalis");
    const auto saved = f.processor->patch();
    REQUIRE(f.processor->selectProgram(20));
    f.asker.files = {f.asker.file};
    REQUIRE(bc::choose(b.presetMenu(), {"Load..."}));
    f.block({});
    CHECK(f.processor->patch().rows == saved.rows);
    CHECK(noticeOf(b).text == "Loaded Saved.brutalis into 21");
    CHECK(f.asker.patterns[f.asker.patterns.size() - 1] == "*.brutalis");
}

TEST_CASE("browser candidates: the bank menu lists the folder in natural order, the loaded one ticked",
          "[plugin][browser-candidates]")
{
    Fixture f;
    bc::Browser b(*f.processor, f.asker);
    // A new instance: the factory bank, no file.
    CHECK(bc::texts(b.bankMenu()) ==
          strings({"Load...", "Save As...", "-", "( ) (no banks in the folder)", "-", "( ) Factory", "-",
                   "[x] Set as Default", "Export Presets...", "Import Presets..."}));
    CHECK(bc::find(b.bankMenu(), {"Factory"})->ticked);

    const auto folder = brutalis::banks::banksFolder(*f.store);
    for (const auto* name : {"Bank 10", "Bank 2", "bank 1"})
    {
        REQUIRE(f.processor->saveBank(folder.getChildFile(juce::String(name) + ".brutalisbank")));
    }
    // The last save is the bank's file.
    CHECK(bc::texts(b.bankMenu()) ==
          strings({"Load...", "Save As...", "-", "[x] bank 1", "Bank 2", "Bank 10", "-", "( ) Factory", "-",
                   "Set as Default", "Export Presets...", "Import Presets..."}));
    REQUIRE(bc::choose(b.bankMenu(), {"Bank 2"}));
    CHECK(f.processor->bankFile().getFileNameWithoutExtension() == "Bank 2");
    CHECK(noticeOf(b).text == "Loaded bank Bank 2");
    REQUIRE(bc::choose(b.bankMenu(), {"Set as Default"}));
    CHECK(juce::String(f.store->defaultBank()) == folder.getChildFile("Bank 2.brutalisbank").getFullPathName());
    CHECK(bc::find(b.bankMenu(), {"Set as Default"})->ticked);
    CHECK(b.read().bank == "Bank 2");
}

TEST_CASE("browser candidates: export and import a folder of presets", "[plugin][browser-candidates]")
{
    Fixture f;
    bc::Browser b(*f.processor, f.asker);
    REQUIRE(f.processor->selectProgram(4));
    edit(*f.processor, "osc.a1.volume", 0.123f);
    REQUIRE(f.processor->renameProgram(4, "Five"));
    REQUIRE(f.processor->selectProgram(0));
    const auto folder = f.root.getChildFile("Export");
    f.asker.file = folder;
    REQUIRE(bc::choose(b.bankMenu(), {"Export Presets..."}));
    // The factory bank's named slots and slot 5.
    CHECK(folder.getChildFile("005 Five.brutalis").existsAsFile());
    const auto written = folder.findChildFiles(juce::File::findFiles, false, "*.brutalis").size();
    CHECK(noticeOf(b).text == "Exported " + juce::String(written) + " presets to Export");

    REQUIRE(f.processor->selectProgram(300));
    REQUIRE(bc::choose(b.bankMenu(), {"Import Presets..."}));
    CHECK(noticeOf(b).text.startsWith("Loaded " + juce::String(written) + " presets into 301"));
}

TEST_CASE("browser candidates: what a load reports, as text", "[plugin][browser-candidates]")
{
    CHECK(bc::slotList(std::vector<std::size_t>{72}) == "73");
    CHECK(bc::slotList(std::vector<std::size_t>{72, 89}) == "73 and 90");
    CHECK(bc::slotList(std::vector<std::size_t>{72, 89, 100}) == "73, 90 and 101");
    CHECK(bc::slotList(std::vector<std::size_t>{1, 2, 3, 4, 5}) == "2, 3, 4 and 2 more");

    const brutalis::PluginProcessor::BankReport missing{
        .found = false,
        .refusedSlots = {},
        .error = "missing",
        .newerPresets = 0,
        .newer = false,
        .skipped = 0,
    };
    CHECK(bc::bankNotice(missing, "Leads").text == "Bank not loaded: Leads (not found)");
    CHECK(bc::bankNotice(missing, "Leads").warning);
    const brutalis::PluginProcessor::BankReport damaged{
        .found = true,
        .refusedSlots = {72},
        .error = {},
        .newerPresets = 0,
        .newer = false,
        .skipped = 0,
    };
    CHECK(bc::bankNotice(damaged, "Leads").text == "Loaded bank Leads; slot 73 was damaged and is Init");
    const brutalis::PluginProcessor::BankReport two{
        .found = true,
        .refusedSlots = {72, 89},
        .error = {},
        .newerPresets = 0,
        .newer = false,
        .skipped = 0,
    };
    CHECK(bc::bankNotice(two, "Leads").text == "Loaded bank Leads; slots 73 and 90 were damaged and are Init");

    anoesis::interop::PresetLoad refused;
    refused.report.error = "not a preset";
    CHECK(bc::presetNotice(refused, "a.txt", 0).text == "Not loaded: a.txt (not a Brutalis preset)");
    anoesis::interop::PresetLoad newer;
    newer.preset = anoesis::interop::initPreset(brutalis::presets::layout());
    newer.report.newer = true;
    newer.report.unknown = 3;
    CHECK(bc::presetNotice(newer, "Pad.brutalis", 136).text ==
          "Loaded Pad.brutalis into 137; saved by a newer Brutalis; 3 settings skipped");
    CHECK(bc::presetNotice(newer, "Pad.brutalis", 136).warning);

    anoesis::interop::FilesLoad files;
    files.loaded = 3;
    files.refused.push_back(refused);
    files.dropped = 2;
    CHECK(bc::filesNotice(files, 508, 6).text ==
          juce::String::fromUTF8("Loaded 3 presets into 509\xe2\x80\x93"
                                 "512; 1 refused (not a Brutalis preset); 2 past slot 512 not loaded"));
}

TEST_CASE("browser candidates: dropped files", "[plugin][browser-candidates]")
{
    Fixture f;
    bc::Browser b(*f.processor, f.asker);
    CHECK(bc::Browser::wants({"/x/a.brutalis"}));
    CHECK(bc::Browser::wants({"/x/a.txt", "/x/B.BRUTALISBANK"}));
    CHECK_FALSE(bc::Browser::wants({"/x/a.fxp", "/x/b.txt"}));

    // Three presets in natural order into 11, 12, 13.
    const auto folder = f.root.getChildFile("Drop");
    (void)folder.createDirectory();
    juce::StringArray dropped;
    for (const auto* name : {"Pad 10", "Pad 2", "Pad 1"})
    {
        REQUIRE(f.processor->renameProgram(f.processor->currentProgram(), name));
        const auto file = folder.getChildFile(juce::String(name) + ".brutalis");
        REQUIRE(b.savePresetFile(file));
        dropped.add(file.getFullPathName());
    }
    REQUIRE(f.processor->selectProgram(10));
    b.drop(dropped);
    CHECK(f.processor->programName(10) == "Pad 1");
    CHECK(f.processor->programName(11) == "Pad 2");
    CHECK(f.processor->programName(12) == "Pad 10");
    CHECK(noticeOf(b).text == juce::String::fromUTF8("Loaded 3 presets into 11\xe2\x80\x93"
                                                     "13"));

    // A bank with a preset: the bank, and the preset said not loaded.
    const auto bank = f.root.getChildFile("Dropped.brutalisbank");
    REQUIRE(f.processor->saveBank(bank));
    b.drop({dropped[0], bank.getFullPathName()});
    CHECK(noticeOf(b).text == "Loaded bank Dropped; the presets dropped with it were not loaded");
    CHECK(noticeOf(b).warning);
}

TEST_CASE("browser candidates: the rename box, Enter applying, Esc and a click elsewhere cancelling",
          "[plugin][browser-candidates]")
{
    Fixture f;
    bc::Browser b(*f.processor, f.asker);
    const auto before = f.processor->programName(0);
    bc::RenameBox box(b, true);
    box.setBounds(0, 0, 200, 24);

    box.open();
    REQUIRE(box.getCurrentTextEditor() != nullptr);
    CHECK(box.getCurrentTextEditor()->getText() == juce::String(before));
    box.getCurrentTextEditor()->setText("Brass", false);
    box.escape();
    CHECK(box.getCurrentTextEditor() == nullptr);
    CHECK(f.processor->programName(0) == before);

    box.open();
    box.getCurrentTextEditor()->setText("Brass", false);
    box.clickElsewhere();
    CHECK(f.processor->programName(0) == before);

    box.open();
    box.getCurrentTextEditor()->setText("Brass", false);
    box.enter();
    CHECK(f.processor->programName(0) == "Brass");

    // JUCE's default applies the text on a click elsewhere.
    bc::RenameBox juceDefault(b, false);
    juceDefault.setBounds(0, 0, 200, 24);
    juceDefault.open();
    juceDefault.getCurrentTextEditor()->setText("Strings", false);
    juceDefault.clickElsewhere();
    CHECK(f.processor->programName(0) == "Strings");
}

TEST_CASE("browser candidates: a control's menu locks, unlocks, and names the group that holds it",
          "[plugin][browser-candidates]")
{
    Fixture f;
    bc::ControlMenus c(*f.processor);
    const auto cutoff = row("filter.a.cutoff");
    CHECK(bc::texts(c.row(cutoff)) ==
          std::vector<juce::String>{"# " + nameOf("filter.a.cutoff"), "Lock", "-", "MIDI Learn", "Forget CC 72"});
    REQUIRE(bc::choose(c.row(cutoff), {"Lock"}));
    CHECK(f.processor->locks().row(cutoff));
    REQUIRE(bc::choose(c.row(cutoff), {"Unlock"}));
    CHECK_FALSE(f.processor->locks().row(cutoff));

    // The panel's lock holds it.
    CHECK(bc::panelOfRow(cutoff) == "filter.a");
    REQUIRE(bc::choose(c.panel("filter.a"), {"Lock Panel"}));
    CHECK(bc::texts(c.row(cutoff))[1] == "( ) Locked with Filter A");
    REQUIRE(bc::choose(c.panel("filter.a"), {"Unlock Panel"}));

    // A part's lock, from Part select's menu.
    CHECK(bc::texts(c.part()) == strings({"Lock Part A", "Lock Part B", "-", "Copy to Part A", "Copy to Part B"}));
    REQUIRE(bc::choose(c.part(), {"Lock Part A"}));
    CHECK(f.processor->locks().row(row("osc.a1.volume")));
    CHECK(bc::find(c.part(), {"Lock Part A"})->ticked);
    CHECK(bc::texts(c.row(row("osc.a1.volume")))[1] == "( ) Locked with Part A");

    // A modulation menu: Lock alone.
    CHECK(bc::texts(c.cell(0)).size() == 2);
    REQUIRE(bc::choose(c.cell(0), {"Lock"}));
    CHECK(f.processor->locks().cell(0));

    // Unlock All, Save Locks as Default.
    REQUIRE(bc::choose(c.locksMenu(), {"Unlock All"}));
    CHECK(f.processor->locks().lockedRows() == 0);
    CHECK(f.processor->locks().lockedCells() == 0);
    REQUIRE(bc::choose(c.locksMenu(), {"Lock Part B"}));
    REQUIRE(bc::choose(c.locksMenu(), {"Save Locks as Default"}));
    CHECK(f.store->defaultLocks() == "part.b");
}

TEST_CASE("browser candidates: MIDI learn from a control's menu, and a learn that takes another knob's default",
          "[plugin][browser-candidates]")
{
    Fixture f;
    bc::ControlMenus c(*f.processor);
    const auto cutoff = row("filter.a.cutoff");
    const auto control = row("filter_control.cutoff");
    REQUIRE(bc::choose(c.row(cutoff), {"MIDI Learn"}));
    CHECK(c.armed() == static_cast<std::int32_t>(cutoff));
    CHECK(bc::find(c.row(cutoff), {"Cancel Learn"}) != nullptr);
    CHECK_FALSE(c.poll().has_value());

    // Moving CC 74, Filter Control Cutoff's default.
    f.block({juce::MidiMessage::controllerEvent(1, 74, 100)});
    CHECK(c.armed() == anoesis::interop::CcMap::none);
    const auto n = c.poll();
    REQUIRE(n.has_value());
    CHECK(n.value_or(bc::Notice{}).text == "CC 74 now moves " + nameOf("filter.a.cutoff") + "; " +
                                               nameOf("filter_control.cutoff") +
                                               " no longer follows it (its default CC)");
    CHECK(n.value_or(bc::Notice{}).warning);
    CHECK_FALSE(c.poll().has_value());
    CHECK(f.store->midiMap().ccOf(static_cast<std::int32_t>(control)) == -1);
    CHECK(bc::find(c.row(cutoff), {"Forget CC 74"}) != nullptr);

    // Cancelled: nothing said.
    REQUIRE(bc::choose(c.row(control), {"MIDI Learn"}));
    REQUIRE(bc::choose(c.row(control), {"Cancel Learn"}));
    CHECK_FALSE(c.poll().has_value());

    // Forget, then the learnable program name.
    REQUIRE(bc::choose(c.row(cutoff), {"Forget CC 74"}));
    CHECK(f.store->midiMap().ccOf(static_cast<std::int32_t>(cutoff)) == -1);
    CHECK(bc::texts(c.learnable(brutalis::midi::Target::program)) == strings({"# Program", "MIDI Learn"}));
    REQUIRE(f.store->setRespondToCcs(false));
    CHECK(bc::texts(c.row(cutoff)).back() == "( ) MIDI Learn (CCs are off)");
}

TEST_CASE("browser candidates: every panel's menu", "[plugin][browser-candidates]")
{
    Fixture f;
    bc::ControlMenus c(*f.processor);
    const auto panels = bc::lockPanels();
    CHECK(panels.size() == 33);
    for (const auto& p : panels)
    {
        const auto m = c.panel(p);
        CHECK(bc::find(m, {"Lock Panel"}) != nullptr);
    }
    CHECK(bc::texts(c.panel("fx.delay")) == strings({"# Delay", "Copy", "Paste", "Init", "-", "Lock Panel"}));
    CHECK(bc::texts(c.panel("arp")) == strings({"# Arpeggiator", "Copy", "Paste", "Init", "-", "Lock Panel"}));
    CHECK(bc::texts(c.panel("osc.a1")) == strings({"# Osc A1", "Copy To", "-", "Lock Panel"}));
    CHECK(bc::texts(bc::find(c.panel("osc.a1"), {"Copy To"})->submenu()) == strings({"Osc A2", "Osc B1", "Osc B2"}));
    CHECK(bc::texts(bc::find(c.panel("lfo.2"), {"Copy To"})->submenu()) == strings({"LFO 1"}));

    // Copy To: Osc A1 onto Osc B2.
    edit(*f.processor, "osc.a1.volume", 0.123f);
    REQUIRE(bc::choose(c.panel("osc.a1"), {"Copy To", "Osc B2"}));
    f.block({});
    CHECK_THAT(f.processor->parameter(row("osc.b2.volume")).getValue(), WithinAbs(0.123, 1e-6));

    // The delay's Copy, Init and Paste.
    edit(*f.processor, "fx.delay.feedback", 0.7f);
    REQUIRE(bc::choose(c.panel("fx.delay"), {"Copy"}));
    REQUIRE(bc::choose(c.panel("fx.delay"), {"Init"}));
    f.block({});
    CHECK_THAT(f.processor->parameter(row("fx.delay.feedback")).getValue(),
               WithinAbs(f.processor->parameter(row("fx.delay.feedback")).getDefaultValue(), 1e-6));
    REQUIRE(bc::choose(c.panel("fx.delay"), {"Paste"}));
    f.block({});
    CHECK_THAT(f.processor->parameter(row("fx.delay.feedback")).getValue(), WithinAbs(0.7, 1e-6));
}

TEST_CASE("browser candidates: the settings page's controls, a factor rebuilding once per drag",
          "[plugin][browser-candidates]")
{
    Fixture f;
    const auto theme = brutalis::brutalisTheme();
    bc::SettingsPage page(*f.processor, f.asker, theme);
    page.setBounds(bc::pageArea());

    // The table's texts.
    const auto& t = page.table();
    CHECK(t.text(static_cast<std::size_t>(bc::Setting::tuning), t.value(0)) == "440.0 Hz");
    CHECK(t.text(static_cast<std::size_t>(bc::Setting::drift), t.value(1)) == "1.50 cents");
    CHECK(t.text(static_cast<std::size_t>(bc::Setting::realtime), t.value(2)) == "2x");
    CHECK(t.text(static_cast<std::size_t>(bc::Setting::render), t.value(3)) == "4x");

    // Tuning dragged down: the instance's.
    auto& tune = page.control(bc::Setting::tuning);
    headless::dragBy(tune, tune.getLocalBounds().getCentre().toFloat(), 50.0f);
    CHECK(f.processor->settings().masterTuneHz < 440.0f);

    // The real-time stepper dragged up through three steps: one rebuild.
    const auto rebuilds = f.processor->rebuilds();
    auto& rt = page.control(bc::Setting::realtime);
    headless::dragBy(rt, rt.getLocalBounds().getCentre().toFloat(), -60.0f, 12);
    CHECK(f.processor->settings().realtime > 2);
    CHECK(f.processor->rebuilds() == rebuilds + 1);
    CHECK(t.applied() == 1);

    // The switches are the store's.
    auto& respond = page.control(bc::Setting::respondToCcs);
    headless::click(respond, respond.getLocalBounds().getCentre().toFloat());
    CHECK_FALSE(f.store->respondsToCcs());
    auto& hz = page.control(bc::Setting::cutoffInHz);
    headless::click(hz, hz.getLocalBounds().getCentre().toFloat());
    CHECK(f.processor->cutoffInHz());

    // The buttons.
    // A click's onClick, called as the button calls it (triggerClick() posts).
    page.button("Save as Default")->onClick();
    CHECK(juce::exactlyEqual(f.store->defaults().masterTuneHz, f.processor->settings().masterTuneHz));
    f.asker.file = f.root.getChildFile("Elsewhere");
    page.button("Choose Folder...")->onClick();
    CHECK(juce::String(f.store->contentFolder()) == f.asker.file.getFullPathName());
}

TEST_CASE("browser candidates: the settings as menus, and the main menu in each form", "[plugin][browser-candidates]")
{
    Fixture f;
    bc::Browser b(*f.processor, f.asker);
    bc::ControlMenus c(*f.processor);
    int opened = 0;
    const auto page = bc::mainMenu(b, c, *f.processor, f.asker, bc::SettingsForm::page, [&opened] { ++opened; });
    CHECK(bc::texts(page) ==
          strings({"Preset", "Bank", "-", "Locks", "-", "Size", "[x] Show Keyboard", "-", "Settings..."}));
    REQUIRE(bc::choose(page, {"Settings..."}));
    CHECK(opened == 1);
    REQUIRE(bc::choose(page, {"Size", "150 %"}));
    CHECK(juce::exactlyEqual(f.processor->editorScale(), 1.5f));
    REQUIRE(bc::choose(page, {"Show Keyboard"}));
    CHECK_FALSE(f.processor->keyboardShown());

    const auto menus = bc::mainMenu(b, c, *f.processor, f.asker, bc::SettingsForm::menus, [] {});
    CHECK(bc::texts(menus).back() == "Settings");
    CHECK(
        bc::texts(bc::find(menus, {"Settings"})->submenu()) ==
        strings({"# This Instance", "Master Tuning", "Oscillator Drift", "Real-Time Oversampling",
                 "Render Oversampling", "Save as Default", "-", "# Every Instance", "MIDI", "Files", "Cutoff in Hz"}));
    REQUIRE(bc::choose(menus, {"Settings", "Master Tuning", "432 Hz"}));
    CHECK(juce::exactlyEqual(f.processor->settings().masterTuneHz, 432.0f));
    REQUIRE(bc::choose(menus, {"Settings", "MIDI", "Program Changes"}));
    CHECK_FALSE(f.store->respondsToProgramChanges());
}

TEST_CASE("browser candidates: the header's line, driven by clicks", "[plugin][browser-candidates]")
{
    Fixture f;
    bc::Browser b(*f.processor, f.asker);
    bc::ControlMenus c(*f.processor);
    const auto theme = brutalis::brutalisTheme();
    bc::BrowserStrip strip(b, theme, bc::BrowserForm::line);
    strip.setBounds(bc::stripArea().withZeroOrigin());
    bc::Menu opened;
    strip.onMenu = [&opened](bc::Menu m, juce::Rectangle<int> /*at*/)
    {
        opened = std::move(m);
    };
    strip.menuFor = [&c](bc::BrowserStrip::Part p)
    {
        return p == bc::BrowserStrip::Part::name ? c.learnable(brutalis::midi::Target::program) : bc::Menu{};
    };
    strip.mainMenuFor = [&]
    {
        return bc::mainMenu(b, c, *f.processor, f.asker, bc::SettingsForm::page, [] {});
    };

    const auto at = [&strip](bc::BrowserStrip::Part p)
    {
        return strip.area(p).getCentre().toFloat();
    };
    headless::click(strip, at(bc::BrowserStrip::Part::next));
    CHECK(f.processor->currentProgram() == 1);
    headless::click(strip, at(bc::BrowserStrip::Part::previous));
    headless::click(strip, at(bc::BrowserStrip::Part::previous));
    CHECK(f.processor->currentProgram() == 511);

    headless::click(strip, at(bc::BrowserStrip::Part::name));
    REQUIRE(opened.size() == 128);
    CHECK(opened.front().text.startsWith("385: "));
    headless::click(strip, at(bc::BrowserStrip::Part::subBank2));
    CHECK(opened.front().text.startsWith("129: "));
    headless::click(strip, at(bc::BrowserStrip::Part::name), juce::ModifierKeys::rightButtonModifier);
    CHECK(bc::texts(opened).front() == "# Program");
    headless::click(strip, at(bc::BrowserStrip::Part::menu));
    CHECK(bc::texts(opened).front() == "Preset");
    CHECK_FALSE(strip.has(bc::BrowserStrip::Part::browse));

    bc::BrowserStrip page(b, theme, bc::BrowserForm::page);
    page.setBounds(bc::stripArea().withZeroOrigin());
    CHECK(page.has(bc::BrowserStrip::Part::browse));
    CHECK_FALSE(page.has(bc::BrowserStrip::Part::subBank1));
}

TEST_CASE("browser candidates: the page of 128, driven by clicks", "[plugin][browser-candidates]")
{
    Fixture f;
    bc::Browser b(*f.processor, f.asker);
    const auto theme = brutalis::brutalisTheme();
    bc::BrowserPage page(b, theme);
    page.setBounds(bc::pageArea());
    CHECK(page.subBankShown() == 0);
    headless::click(page, page.tabArea(2).getCentre().toFloat());
    CHECK(page.subBankShown() == 2);
    headless::click(page, page.cellArea(40).getCentre().toFloat());
    CHECK(f.processor->currentProgram() == 296);
    // Every cell inside the page, none overlapping the buttons.
    for (std::size_t i = 0; i < 128; ++i)
    {
        CHECK(page.getLocalBounds().contains(page.cellArea(i)));
        CHECK_FALSE(page.cellArea(i).intersects(page.buttonArea("Init")));
    }
    headless::click(page, page.buttonArea("Init").getCentre().toFloat());
    CHECK(f.processor->programName(296) == "Init");
    CHECK(bc::texts(page.buttons()).size() == 11);
}
