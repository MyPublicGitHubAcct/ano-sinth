// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The browser, the menus and the settings page measured (M1.11 task 5, stage
// 1; docs/gui/browser.md): what the browser's line costs the editor's tick;
// the popups' sizes as JUCE 9.0.5 lays them out on common displays; the
// names and notices against their room; the clicks to each action in each
// candidate; the file actions' time on the message thread; the lock marks'
// contrast; with the views the owner compares written as images outside the
// repo. Hidden: run in relwithdebinfo with
//   ANOESIS_BROWSER_OUT=<folder for the images>
//   build/relwithdebinfo/tests/plugin/brutalis_plugin_tests_artefacts/RelWithDebInfo/brutalis_plugin_tests
//   "[browser-report]"

#include "browser_candidates.hpp"

#include "bank_layout.hpp"
#include "brutalis_theme.hpp"
#include "parameter_table.hpp"
#include "plugin_editor.hpp"
#include "plugin_processor.hpp"
#include "preset_layout.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace
{

namespace bc = brutalis::browser_candidates;
namespace headless = anoesis::gui::headless;

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

/// The median of `runs` timings of `f`, in microseconds.
double medianMicros(const std::function<void()>& f, int runs)
{
    std::vector<double> t;
    t.reserve(static_cast<std::size_t>(runs));
    for (int i = 0; i < runs; ++i)
    {
        const auto start = std::chrono::steady_clock::now();
        f();
        const auto stop = std::chrono::steady_clock::now();
        t.push_back(std::chrono::duration<double, std::micro>(stop - start).count());
    }
    std::ranges::nth_element(t, t.begin() + (runs / 2));
    return t[static_cast<std::size_t>(runs / 2)];
}

void writePng(const juce::Image& image, const juce::File& folder, const juce::String& name)
{
    if (folder == juce::File())
    {
        return;
    }
    const auto file = folder.getChildFile(name + ".png");
    (void)file.deleteFile();
    juce::FileOutputStream out(file);
    juce::PNGImageFormat png;
    (void)png.writeImageToStream(image, out);
}

/// Original names for a sub-bank of 128: two word lists crossed, with a
/// category each (no product's preset names).
struct Named
{
    std::string name;
    std::string category;
};
std::vector<Named> sampleNames()
{
    const std::array<std::string, 16> first{
        "Glass", "Night",  "Copper", "Low",  "Wide",  "Soft",  "Iron",   "Pale",
        "Drift", "Hollow", "Bright", "Dust", "Tidal", "Amber", "Static", "Velvet",
    };
    const std::array<std::pair<std::string, std::string>, 8> second{
        std::pair{"Pluck", "Pluck"},   std::pair{"Drive Lead", "Lead"}, std::pair{"Sub Bass", "Bass"},
        std::pair{"Choir Pad", "Pad"}, std::pair{"Stab", "Chord"},      std::pair{"Arp Sequence", "Arp"},
        std::pair{"Keys", "Keys"},     std::pair{"Riser", "FX"},
    };
    std::vector<Named> out;
    for (const auto& a : first)
    {
        for (const auto& [b, category] : second)
        {
            std::string name = a;
            name += ' ';
            name += b;
            out.push_back({.name = name, .category = category});
        }
    }
    return out;
}

/// The processor's bank with sub-bank 1 named from sampleNames(), slot 2
/// named as long as a name can be (64 characters), loaded from a file.
void loadNamedBank(brutalis::PluginProcessor& p, const juce::File& folder)
{
    auto b = p.bank();
    const auto names = sampleNames();
    for (std::size_t i = 0; i < names.size() && i < 128; ++i)
    {
        b.presets[i].meta.name = names[i].name;
        b.presets[i].meta.category = names[i].category;
        b.presets[i].meta.author = "Anoesis Audio";
    }
    b.presets[1].meta.name = "Wide Detuned Supersaw Lead with a Slow Filter Sweep and Long Tail";
    b.presets[1].meta.name.resize(64);
    const auto text = anoesis::interop::encodeBank(brutalis::banks::layout(), brutalis::presets::layout(), b);
    const auto file = folder.getChildFile("Leads and Basses 2026.brutalisbank");
    REQUIRE(anoesis::interop::replaceFileAtomically(file, {text.data(), text.size()}));
    REQUIRE(p.loadBank(file).found);
}

/// The editor's design drawn with a candidate's views over it.
juce::Image composite(brutalis::PluginEditor& editor, const anoesis::gui::Theme& theme,
                      const std::vector<std::pair<juce::Component*, juce::Rectangle<int>>>& over, float scale)
{
    const auto image = headless::render(editor, scale);
    juce::Graphics g(image);
    g.addTransform(juce::AffineTransform::scale(scale));
    for (const auto& [c, at] : over)
    {
        g.setColour(theme.colour.background);
        g.fillRect(at);
        const auto drawn = headless::render(*c, scale);
        g.drawImage(drawn, at.toFloat());
    }
    return image;
}

struct ClickRow
{
    std::string what;
    std::vector<juce::String> menuPath; ///< under MENU; empty for a click on the line
    int line = 0;                       ///< clicks on the line (A)
    int page = 0;                       ///< clicks with the page (B), the page closed
};

} // namespace

TEST_CASE("The browser, menus and settings candidates report", "[.][browser-report]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto root = juce::File::createTempFile("brutalis-browser-report");
    REQUIRE(root.createDirectory());
    const auto outDir = juce::SystemStats::getEnvironmentVariable("ANOESIS_BROWSER_OUT", {});
    const juce::File out = outDir.isEmpty() ? juce::File() : juce::File(outDir);
    if (out != juce::File())
    {
        (void)out.createDirectory();
    }
    {
        brutalis::SettingsStore store(root.getChildFile("Brutalis.settings"));
        (void)store.setContentFolder(root.getChildFile("Content").getFullPathName().toStdString());
        (void)brutalis::banks::banksFolder(store).createDirectory();
        (void)brutalis::banks::presetsFolder(store).createDirectory();
        anoesis::interop::MemoryClipboard clipboard;
        const brutalis::InstanceSettings settings;
        brutalis::PluginProcessor processor(
            {.seed = 3, .store = &store, .settings = settings, .clipboard = &clipboard});
        processor.setRateAndBufferSizeDetails(48000.0, 512);
        processor.prepareToPlay(48000.0, 512);
        const auto theme = brutalis::brutalisTheme();
        anoesis::gui::ThemeLook lnf(theme);
        bc::ScriptedAsker asker;
        bc::Browser browser(processor, asker);
        bc::ControlMenus controls(processor);

        // ------------------------------------------------------------------
        // Table 1: the tick.
        const auto cutoff = brutalis::rowIndex("filter.a.cutoff").value_or(0);
        const auto lockSome = [&]
        {
            auto l = processor.locks();
            l.setRow(cutoff, true);
            (void)l.setGroup("panel.fx.delay", true);
            processor.setLocks(l);
        };
        std::cout << "\n### Table 1: what the browser's line and the marks cost the message thread "
                     "(relwithdebinfo; us, median of 201)\n\n"
                  << "| Read | Unedited, no locks | Edited, two locks |\n|---|---|---|\n";
        struct Probe
        {
            std::string name;
            std::function<void()> f;
        };
        const std::vector<Probe> probes{
            {
                .name = "currentProgram() and programName()",
                .f = [&] { (void)processor.programName(processor.currentProgram()); },
            },
            {
                .name = "edited()",
                .f = [&] { (void)processor.edited(); },
            },
            {
                .name = "bankFile() and factoryBankVersion()",
                .f =
                    [&]
                {
                    (void)processor.bankFile();
                    (void)processor.factoryBankVersion();
                },
            },
            {
                .name = "Browser::read(): the whole line",
                .f = [&] { (void)browser.read(); },
            },
            {
                .name = "locks(): a copy, for the lock marks",
                .f = [&] { (void)processor.locks(); },
            },
            {
                .name = "the 252 controls' locks from that copy",
                .f =
                    [&]
                {
                    const auto l = processor.locks();
                    std::size_t n = 0;
                    for (std::size_t r = 0; r < brutalis::parameterTable().rows.size(); ++r)
                    {
                        n += l.row(r) ? 1U : 0U;
                    }
                    for (std::size_t c = 0; c < brutalis::patchCells; ++c)
                    {
                        n += l.cell(c) ? 1U : 0U;
                    }
                    REQUIRE(n < 1000);
                },
            },
            {
                .name = "the armed learn (one atomic)",
                .f = [&] { (void)controls.armed(); },
            },
        };
        std::vector<double> clean;
        clean.reserve(probes.size());
        for (const auto& p : probes)
        {
            clean.push_back(medianMicros(p.f, 201));
        }
        lockSome();
        processor.beginDrag(cutoff);
        processor.drag(cutoff, 0.3f);
        processor.endDrag(cutoff);
        for (std::size_t i = 0; i < probes.size(); ++i)
        {
            std::cout << "| " << probes[i].name << " | " << fixed(clean[i], 2) << " | "
                      << fixed(medianMicros(probes[i].f, 201), 2) << " |\n";
        }
        {
            auto l = processor.locks();
            l.clear();
            processor.setLocks(l);
        }

        // ------------------------------------------------------------------
        // The named bank for the popups, the page and the images.
        loadNamedBank(processor, root);
        (void)processor.selectProgram(4);
        processor.messageTick();

        std::cout
            << "\n### Table 1b: building what a click opens (us, median of 51)\n\n"
            << "| Built | us |\n|---|---|\n"
            << "| bank(): a copy of the 512 presets | " << fixed(medianMicros([&] { (void)processor.bank(); }, 51), 0)
            << " |\n"
            << "| the popup of 128 as data (one bank() inside) | "
            << fixed(medianMicros([&] { (void)browser.programs(0); }, 51), 0) << " |\n"
            << "| programName() x 128 instead | "
            << fixed(medianMicros(
                         [&]
                         {
                             for (std::size_t s = 0; s < 128; ++s)
                             {
                                 (void)processor.programName(s);
                             }
                         },
                         51),
                     0)
            << " |\n"
            << "| the popup of 128 as JUCE's PopupMenu | "
            << fixed(medianMicros([&] { (void)bc::popup(browser.programs(0)); }, 51), 0) << " |\n"
            << "| MENU with its submenus | "
            << fixed(medianMicros(
                         [&]
                         { (void)bc::mainMenu(browser, controls, processor, asker, bc::SettingsForm::page, [] {}); },
                         51),
                     0)
            << " |\n"
            << "| a control's right-click menu | " << fixed(medianMicros([&] { (void)controls.row(cutoff); }, 51), 0)
            << " |\n";

        // ------------------------------------------------------------------
        // Table 2: the popups' sizes.
        struct Screen
        {
            std::string name;
            juce::Point<int> logical;
        };
        const std::vector<Screen> screens{
            {.name = "1280 x 800 (13\" laptop), menu bar 25", .logical = {1280, 775}},
            {.name = "1440 x 900, menu bar 25", .logical = {1440, 875}},
            {.name = "1920 x 1080 at 150 % (1280 x 720), taskbar 32", .logical = {1280, 688}},
            {.name = "1920 x 1080 at 100 %, taskbar 48", .logical = {1920, 1032}},
        };
        const auto programs = browser.programs(0);
        auto plainPrograms = programs;
        for (auto& e : plainPrograms)
        {
            e.right.clear();
        }
        const auto mainB = bc::mainMenu(browser, controls, processor, asker, bc::SettingsForm::menus, [] {});
        const auto* settingsSub = bc::find(mainB, {"Settings"});
        REQUIRE(settingsSub != nullptr);
        struct Measured
        {
            std::string name;
            const bc::Menu* menu;
            int minColumns = 1;
        };
        const std::vector<Measured> menus{
            {.name = "the popup of 128 (names and categories)", .menu = &programs, .minColumns = 1},
            {.name = "the same, four columns asked", .menu = &programs, .minColumns = 4},
            {.name = "the popup of 128, names alone, four columns asked", .menu = &plainPrograms, .minColumns = 4},
            {.name = "MENU", .menu = &mainB, .minColumns = 1},
            {.name = "MENU > Settings (B)", .menu = &settingsSub->submenu(), .minColumns = 1},
        };
        std::cout << "\n### Table 2: the popups as JUCE 9.0.5 lays them out (columns, size on the screen in logical "
                     "pixels, scrolls)\n\n"
                  << "| Menu | Items | Item height at 100 % | Display | 100 % | 150 % | 200 % "
                     "|\n|---|---|---|---|---|---|---|\n";
        for (const auto& m : menus)
        {
            for (const auto& s : screens)
            {
                std::cout << "| " << m.name << " | " << m.menu->size() << " | "
                          << bc::popupSize(*m.menu, s.logical, 1.0f, lnf).itemHeight << " | " << s.name;
                for (const float scale : {1.0f, 1.5f, 2.0f})
                {
                    const auto p = bc::popupSize(*m.menu, s.logical, scale, lnf, m.minColumns);
                    std::cout << " | " << p.columns << " col, " << p.size.x << " x " << p.size.y
                              << (p.scrolls ? ", scrolls" : "");
                }
                std::cout << " |\n";
            }
        }

        // ------------------------------------------------------------------
        // Table 3: text against its room.
        bc::BrowserStrip strip(browser, theme, bc::BrowserForm::line);
        strip.setBounds(bc::stripArea().withZeroOrigin());
        const auto nameRoom = static_cast<float>(strip.area(bc::BrowserStrip::Part::name).reduced(4, 0).getWidth());
        const auto noticeRoom = static_cast<float>(strip.area(bc::BrowserStrip::Part::notice).reduced(4, 0).getWidth());
        const auto lcd = theme.lcdFont();
        const auto width = [&lcd](const juce::String& s)
        {
            return juce::GlyphArrangement::getStringWidth(lcd, s);
        };
        std::cout
            << "\n### Table 3: text against its room (the LCD font, " << fixed(lcd.getHeight(), 0)
            << " px)\n\n| Text | Width (px) | Room (px) | Fits | Fits squeezed to 90 % |\n|---|---|---|---|---|\n";
        const auto edited = nameRoom - 46.0f;
        const auto line = [&](const juce::String& label, const juce::String& text, float room)
        {
            const auto w = width(text);
            std::cout << "| " << label << " | " << fixed(w, 0) << " | " << fixed(room, 0) << " | "
                      << (w <= room ? "yes" : "no") << " | " << (w * 0.9f <= room ? "yes" : "no") << " |\n";
        };
        float longestSample = 0.0f;
        juce::String longestText;
        for (const auto& n : sampleNames())
        {
            const auto t = bc::programTitle(511, n.name);
            if (width(t) > longestSample)
            {
                longestSample = width(t);
                longestText = t;
            }
        }
        line("the longest sample name, \"" + longestText + "\", edited", longestText, edited);
        line("a 24-character name, edited", bc::programTitle(511, "Wide Detuned Supersaw Ld"), edited);
        line("a 32-character name, edited", bc::programTitle(511, "Wide Detuned Supersaw Lead Sweep"), edited);
        line("a 64-character name (the limit), edited", bc::programTitle(1, processor.programName(1)), edited);
        // How many characters of an average name fit.
        int fits = 0;
        const juce::String sample = "Wide Detuned Supersaw Lead with a Slow Filter Sweep and Long Tail";
        while (fits < sample.length() &&
               width(bc::programTitle(511, sample.substring(0, fits + 1).toStdString())) <= edited)
        {
            ++fits;
        }
        std::cout << "\nOf a long name, " << fits << " characters fit beside \"512: \" and the edited mark.\n\n";
        std::cout << "| Notice | Width (px) | Room (px) | Fits | Fits squeezed to 80 % |\n|---|---|---|---|---|\n";
        const brutalis::PluginProcessor::BankReport damaged{
            .found = true,
            .refusedSlots = {72, 89, 100, 101},
            .error = {},
            .newerPresets = 0,
            .newer = false,
            .skipped = 0,
        };
        anoesis::interop::PresetLoad newer;
        newer.preset = anoesis::interop::initPreset(brutalis::presets::layout());
        newer.report.newer = true;
        newer.report.unknown = 3;
        anoesis::interop::FilesLoad files;
        files.loaded = 3;
        files.refused.push_back({});
        files.refused.back().report.error = "not a preset";
        files.dropped = 2;
        const std::vector<juce::String> notices{
            bc::bankNotice(damaged, "Leads and Basses 2026").text,
            bc::bankNotice(
                {
                    .found = false,
                    .refusedSlots = {},
                    .error = "missing",
                    .newerPresets = 0,
                    .newer = false,
                    .skipped = 0,
                },
                "Leads and Basses 2026")
                .text,
            bc::presetNotice(newer, "Glass Pluck.brutalis", 136).text,
            bc::filesNotice(files, 508, 6).text,
            "CC 74 now moves Filter A Cutoff; Filter Control Cutoff no longer follows it (its default CC)",
        };
        for (const auto& n : notices)
        {
            const auto w = width("! " + n);
            std::cout << "| " << n << " | " << fixed(w, 0) << " | " << fixed(noticeRoom, 0) << " | "
                      << (w <= noticeRoom ? "yes" : "no") << " | " << (w * 0.8f <= noticeRoom ? "yes" : "no") << " |\n";
        }

        // ------------------------------------------------------------------
        // Table 4: the clicks.
        const auto mainA = bc::mainMenu(browser, controls, processor, asker, bc::SettingsForm::page, [] {});
        const auto depth = [](const bc::Menu& m, const std::vector<juce::String>& path)
        {
            return bc::find(m, path) != nullptr ? static_cast<int>(path.size()) + 1 : -1;
        };
        std::cout << "\n### Table 4: clicks to each action from the editor as it opens (MENU counts one; a drag or "
                     "a typed name not counted)\n\n"
                  << "| Action | A. The line | B. The page | Settings A. A page | Settings B. Menus |\n"
                  << "|---|---|---|---|---|\n";
        const auto row = [](const std::string& what, const std::string& a, const std::string& b, const std::string& sa,
                            const std::string& sb)
        {
            std::cout << "| " << what << " | " << a << " | " << b << " | " << sa << " | " << sb << " |\n";
        };
        row("Next or previous program", "1", "1", "", "");
        row("A program of the current sub-bank", "2 (the name, the entry)", "2 (Browse, the row)", "", "");
        row("A program of another sub-bank", "2 (its button, the entry)", "3 (Browse, the tab, the row)", "", "");
        row("Rename", "1 (the dot)", "1 (the dot)", "", "");
        for (const auto* a : {"Save As...", "Load...", "Copy", "Paste", "Init", "Randomize", "Reset"})
        {
            row(std::string("Preset: ") + a, std::to_string(depth(mainA, {"Preset", a})), "2 (Browse, the button)", "",
                "");
        }
        for (const auto* a : {"Load...", "Save As...", "Set as Default", "Export Presets..."})
        {
            row(std::string("Bank: ") + a, std::to_string(depth(mainA, {"Bank", a})),
                std::to_string(depth(mainA, {"Bank", a})), "", "");
        }
        row("A bank of the folder", "3", "3", "", "");
        row("Master tuning to 432 Hz", "", "", "2 and a drag (MENU, Settings...)",
            std::to_string(depth(mainB, {"Settings", "Master Tuning", "432 Hz"})));
        row("Real-time oversampling to 4x", "", "", "2 and a drag",
            std::to_string(depth(mainB, {"Settings", "Real-Time Oversampling", "4x"})));
        row("Respond to CCs off", "", "", "3 (MENU, Settings..., the switch)",
            std::to_string(depth(mainB, {"Settings", "MIDI", "Respond to CCs"})));
        row("Cutoff in Hz", "", "", "3", std::to_string(depth(mainB, {"Settings", "Cutoff in Hz"})));
        row("The content folder", "", "", "3 and the chooser",
            std::to_string(depth(mainB, {"Settings", "Files", "Choose..."})) + " and the chooser");
        row("Lock a control", "2 (right-click, Lock)", "2", "", "");
        row("MIDI Learn a control", "2 and a controller", "2 and a controller", "", "");
        row("Unlock all", std::to_string(depth(mainA, {"Locks", "Unlock All"})), "3", "", "");
        std::cout << "\nEntries reachable from MENU: A " << bc::actions(mainA).size() << ", B "
                  << bc::actions(mainB).size() << ".\n";

        // ------------------------------------------------------------------
        // Table 5: the file actions on the message thread.
        const auto folder = brutalis::banks::banksFolder(store);
        const auto bankFile = folder.getChildFile("Timed.brutalisbank");
        REQUIRE(processor.saveBank(bankFile));
        juce::Array<juce::File> sixteen;
        for (int i = 0; i < 16; ++i)
        {
            const auto f = root.getChildFile("p" + juce::String(i) + ".brutalis");
            REQUIRE(browser.savePresetFile(f));
            sixteen.add(f);
        }
        const auto ms = [](double us)
        {
            return fixed(us / 1000.0, 1);
        };
        std::cout << "\n### Table 5: the file actions on the message thread (ms, median of 5)\n\n"
                  << "| Action | ms |\n|---|---|\n"
                  << "| Bank: Save As (512 presets, through a temporary file) | "
                  << ms(medianMicros([&] { (void)processor.saveBank(bankFile); }, 5)) << " |\n"
                  << "| Bank: Load, the file read and decoded (just written) | "
                  << ms(medianMicros(
                            [&]
                            {
                                (void)processor.saveBank(bankFile); // the cache forgets it
                                (void)processor.loadBank(bankFile);
                            },
                            5) -
                        medianMicros([&] { (void)processor.saveBank(bankFile); }, 5))
                  << " |\n"
                  << "| Bank: Load, the same file again (the process's cache) | "
                  << ms(medianMicros([&] { (void)processor.loadBank(bankFile); }, 5)) << " |\n"
                  << "| Preset: Save As | " << ms(medianMicros([&] { (void)browser.savePresetFile(sixteen[0]); }, 5))
                  << " |\n"
                  << "| Preset: Load, one file | "
                  << ms(medianMicros([&] { (void)processor.loadPresetFiles(std::vector<juce::File>{sixteen[0]}); }, 5))
                  << " |\n"
                  << "| Preset: Load, 16 files | "
                  << ms(medianMicros(
                         [&]
                         {
                             const std::vector<juce::File> list(sixteen.begin(), sixteen.end());
                             (void)processor.loadPresetFiles(list);
                         },
                         5))
                  << " |\n"
                  << "| Export Presets (the named bank's non-init slots) | "
                  << ms(medianMicros([&] { (void)browser.exportPresets(root.getChildFile("Export")); }, 5)) << " |\n";
        {
            auto s = processor.settings();
            std::vector<double> t;
            for (const std::uint32_t f : {4U, 2U, 8U, 2U, 16U, 2U})
            {
                s.realtime = f;
                const auto start = std::chrono::steady_clock::now();
                processor.setSettings(s);
                const auto stop = std::chrono::steady_clock::now();
                t.push_back(std::chrono::duration<double, std::milli>(stop - start).count());
            }
            std::ranges::sort(t);
            std::cout << "| Settings: a new real-time factor (the engine rebuilt), median of 6 (min to max) | "
                      << fixed(t[3], 1) << " (" << fixed(t.front(), 1) << " to " << fixed(t.back(), 1) << ") |\n";
        }

        // ------------------------------------------------------------------
        // Table 6: the marks.
        std::cout << "\n### Table 6: the lock marks and the learn ring (Drafting)\n\n"
                  << "| Mark | Colour on | Contrast (WCAG; 3:1 for a graphic) | Pixels changed on a 46 x 64 knob at "
                     "100 % | at 75 % |\n|---|---|---|---|---|\n";
        brutalis::PluginEditor editor(processor);
        (void)editor.tick();
        auto& knob = editor.control(cutoff);
        const auto plain1 = headless::render(knob, 1.0f);
        const auto plain75 = headless::render(knob, 0.75f);
        const auto marked = [&](bc::LockMark m, float scale)
        {
            const auto image = headless::render(knob, scale);
            juce::Graphics g(image);
            g.addTransform(juce::AffineTransform::scale(scale));
            bc::paintLockMark(g, knob.getLocalBounds().toFloat(), m, theme);
            return image;
        };
        for (const auto m : bc::lockMarks)
        {
            const auto [fore, back] = bc::markColours(m, theme);
            std::cout << "| " << bc::markName(m) << " | " << fore.toDisplayString(false) << " on "
                      << back.toDisplayString(false) << " | " << fixed(anoesis::gui::contrast(fore, back), 2) << " | "
                      << headless::differingPixels(plain1, marked(m, 1.0f)) << " | "
                      << headless::differingPixels(plain75, marked(m, 0.75f)) << " |\n";
        }
        {
            const auto ring = headless::render(knob, 1.0f);
            juce::Graphics g(ring);
            bc::paintLearnRing(g, knob.getLocalBounds().toFloat(), theme);
            std::cout << "| the learn ring (dashed) | " << theme.colour.meterOver.toDisplayString(false) << " on "
                      << theme.colour.panel.toDisplayString(false) << " | "
                      << fixed(anoesis::gui::contrast(theme.colour.meterOver, theme.colour.panel), 2) << " | "
                      << headless::differingPixels(plain1, ring) << " | |\n";
            std::cout << "| the focus ring, for comparison | " << theme.colour.focus.toDisplayString(false) << " on "
                      << theme.colour.panel.toDisplayString(false) << " | "
                      << fixed(anoesis::gui::contrast(theme.colour.focus, theme.colour.panel), 2) << " | | |\n";
        }

        // ------------------------------------------------------------------
        // The images, from the named bank again: Table 5's preset loads wrote over slots 5 to 20.
        if (out != juce::File())
        {
            loadNamedBank(processor, brutalis::banks::banksFolder(store));
            (void)processor.selectProgram(4);
            processor.messageTick();
            const float scale = 1.0f;
            bc::BrowserStrip lineStrip(browser, theme, bc::BrowserForm::line);
            lineStrip.setBounds(bc::stripArea());
            bc::BrowserStrip pageStrip(browser, theme, bc::BrowserForm::page);
            pageStrip.setBounds(bc::stripArea());
            processor.beginDrag(cutoff);
            processor.drag(cutoff, 0.35f);
            processor.endDrag(cutoff);
            (void)lineStrip.update();
            (void)pageStrip.update();
            (void)editor.tick();
            writePng(composite(editor, theme, {{&lineStrip, bc::stripArea()}}, scale), out, "a-line-home");
            writePng(composite(editor, theme, {{&lineStrip, bc::stripArea()}}, 2.0f)
                         .getClippedImage({0, 0, 2 * editor.getWidth(), 2 * 44}),
                     out, "a-line-header-2x");
            writePng(bc::drawMenu(programs, {1280, 775}, lnf), out, "a-popup-of-128");
            writePng(bc::drawMenu(programs, {1280, 775}, lnf, 4), out, "a-popup-of-128-four-columns");
            bc::BrowserPage page(browser, theme);
            page.setBounds(bc::pageArea());
            writePng(composite(editor, theme, {{&pageStrip, bc::stripArea()}, {&page, bc::pageArea()}}, scale), out,
                     "b-page");
            bc::SettingsPage settingsPage(processor, asker, theme);
            settingsPage.setBounds(bc::pageArea());
            writePng(composite(editor, theme, {{&lineStrip, bc::stripArea()}, {&settingsPage, bc::pageArea()}}, scale),
                     out, "settings-a-page");
            writePng(bc::drawMenu(mainB, {1280, 775}, lnf), out, "menu-main-b");
            writePng(bc::drawMenu(mainA, {1280, 775}, lnf), out, "menu-main-a");
            writePng(bc::drawMenu(settingsSub->submenu(), {1280, 775}, lnf), out, "settings-b-menu");
            writePng(bc::drawMenu(bc::find(mainB, {"Settings", "Master Tuning"})->submenu(), {1280, 775}, lnf), out,
                     "settings-b-tuning");
            writePng(bc::drawMenu(bc::find(mainA, {"Preset"})->submenu(), {1280, 775}, lnf), out, "menu-preset");
            writePng(bc::drawMenu(browser.bankMenu(), {1280, 775}, lnf), out, "menu-bank");
            writePng(bc::drawMenu(controls.row(cutoff), {1280, 775}, lnf), out, "menu-control");
            writePng(bc::drawMenu(controls.panel("fx.delay"), {1280, 775}, lnf), out, "menu-panel-delay");
            writePng(bc::drawMenu(controls.panel("osc.a1"), {1280, 775}, lnf), out, "menu-panel-osc");
            writePng(bc::drawMenu(controls.part(), {1280, 775}, lnf), out, "menu-part");
            // The marks: the filter panel's knobs, one mark each, at 2x.
            for (const auto m : bc::lockMarks)
            {
                const std::vector<std::string> locked{"filter.a.cutoff", "filter.a.resonance", "filter.a.drive"};
                const auto image = headless::render(editor, 2.0f);
                {
                    juce::Graphics g(image);
                    g.addTransform(juce::AffineTransform::scale(2.0f));
                    for (const auto& id : locked)
                    {
                        const auto& c = editor.control(brutalis::rowIndex(id).value_or(0));
                        const auto at = c.getBounds().toFloat();
                        bc::paintLockMark(g, at, m, theme);
                    }
                    const auto& armed = editor.control(brutalis::rowIndex("filter_control.cutoff").value_or(0));
                    bc::paintLearnRing(g, armed.getBounds().toFloat(), theme);
                }
                const auto& first = editor.control(cutoff);
                const auto crop = first.getBounds().expanded(200, 60).getIntersection(editor.getLocalBounds()) * 2;
                writePng(image.getClippedImage(crop), out, "marks-" + juce::String(std::string(bc::markName(m))));
            }
            {
                // The learn ring on Filter Control's cutoff, at 2x.
                const auto image = headless::render(editor, 2.0f);
                const auto& armed = editor.control(brutalis::rowIndex("filter_control.cutoff").value_or(0));
                {
                    juce::Graphics g(image);
                    g.addTransform(juce::AffineTransform::scale(2.0f));
                    bc::paintLearnRing(g, armed.getBounds().toFloat(), theme);
                }
                const auto crop = armed.getBounds().expanded(120, 40).getIntersection(editor.getLocalBounds()) * 2;
                writePng(image.getClippedImage(crop), out, "learn-ring");
            }
            // A warning on the line.
            browser.drop({root.getChildFile("Pads 2025.brutalisbank").getFullPathName()});
            (void)lineStrip.update();
            lineStrip.repaint();
            writePng(composite(editor, theme, {{&lineStrip, bc::stripArea()}}, 2.0f)
                         .getClippedImage({0, 0, 2 * editor.getWidth(), 2 * 44}),
                     out, "a-line-notice-2x");
        }
    }
    (void)root.deleteRecursively();
}
