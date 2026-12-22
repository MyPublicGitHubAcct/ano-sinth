// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "browser.hpp"

#include "bank_layout.hpp"
#include "preset_layout.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace brutalis
{

namespace
{

juce::String textOf(std::string_view s)
{
    return juce::String::fromUTF8(s.data(), static_cast<int>(s.size()));
}

/// One-based slot text, as the LCD shows it ("137").
juce::String slotNumber(std::size_t slot)
{
    return juce::String(static_cast<int>(slot + 1));
}

juce::String plural(std::size_t n, const char* one, const char* many)
{
    return juce::String(static_cast<int>(n)) + " " + (n == 1 ? one : many);
}

/// The name tile's description: what a screen reader reads ("2: Pad, edited").
/// The same from the line's first state as from every change after it.
juce::String spokenTitle(const Shown& s)
{
    return s.title + (s.edited ? ", edited" : "");
}

} // namespace

// ---------------------------------------------------------------------------
// What a file action reports

juce::String programTitle(std::size_t slot, const std::string& name)
{
    return slotNumber(slot) + ": " + textOf(name);
}

juce::String reasonText(const std::string& error)
{
    if (error == "missing")
    {
        return "not found";
    }
    if (error == "not a bank")
    {
        return "not a Brutalis bank";
    }
    if (error == "not a preset")
    {
        return "not a Brutalis preset";
    }
    return textOf(error);
}

juce::String slotList(std::span<const std::size_t> slots)
{
    constexpr std::size_t shownSlots = 3;
    juce::StringArray parts;
    for (std::size_t i = 0; i < slots.size() && i < shownSlots; ++i)
    {
        parts.add(slotNumber(slots[i]));
    }
    if (slots.size() > shownSlots)
    {
        return parts.joinIntoString(", ") + " and " + juce::String(static_cast<int>(slots.size() - shownSlots)) +
               " more";
    }
    if (parts.size() <= 1)
    {
        return parts.joinIntoString({});
    }
    const auto lastPart = parts[parts.size() - 1];
    parts.remove(parts.size() - 1);
    return parts.joinIntoString(", ") + " and " + lastPart;
}

Notice presetNotice(const anoesis::interop::PresetLoad& load, const juce::String& file, std::size_t slot)
{
    if (!load.preset.has_value())
    {
        return {
            .text = "Not loaded: " + file + " (" + reasonText(load.report.error) + ")",
            .warning = true,
        };
    }
    Notice n{.text = "Loaded " + file + " into " + slotNumber(slot), .warning = false};
    if (load.report.newer)
    {
        n.text << "; saved by a newer Brutalis";
        n.warning = true;
    }
    const auto skipped = load.report.unknown + load.report.unknownKeys;
    if (skipped > 0)
    {
        n.text << "; " << plural(skipped, "setting", "settings") << " skipped";
        n.warning = true;
    }
    if (load.report.missing > 0)
    {
        n.text << "; " << plural(load.report.missing, "setting", "settings") << " at the default";
    }
    return n;
}

Notice filesNotice(const anoesis::interop::FilesLoad& load, std::size_t first, std::span<const juce::String> names)
{
    Notice n;
    if (load.loaded == 0)
    {
        n.text = "No preset loaded";
        n.warning = true;
    }
    else
    {
        const auto lastSlot = std::min(first + names.size(), banks::slots) - 1;
        n.text << "Loaded " << plural(load.loaded, "preset", "presets") << " into " << slotNumber(first);
        if (lastSlot > first)
        {
            n.text << juce::String::fromUTF8("\xe2\x80\x93") << slotNumber(lastSlot);
        }
    }
    if (!load.refused.empty())
    {
        n.text << "; " << static_cast<int>(load.refused.size()) << " refused";
        if (!load.refusedFiles.empty() && load.refusedFiles.front() < names.size())
        {
            n.text << ", " << names[load.refusedFiles.front()];
            if (load.refused.size() > 1)
            {
                n.text << " first";
            }
        }
        n.text << " (" << reasonText(load.refused.front().report.error) << ")";
        n.warning = true;
    }
    if (load.dropped > 0)
    {
        n.text << "; " << static_cast<int>(load.dropped) << " past slot 512 not loaded";
        n.warning = true;
    }
    return n;
}

Notice bankNotice(const PluginProcessor::BankReport& report, const juce::String& bank)
{
    if (!report.found)
    {
        return {
            .text = "Bank not loaded: " + bank + " (" + reasonText(report.error) + ")",
            .warning = true,
        };
    }
    Notice n{.text = "Loaded bank " + bank, .warning = false};
    if (!report.refusedSlots.empty())
    {
        const bool one = report.refusedSlots.size() == 1;
        n.text << (one ? "; slot " : "; slots ") << slotList(report.refusedSlots)
               << (one ? " was damaged and is Init" : " were damaged and are Init");
        n.warning = true;
    }
    if (report.newer || report.newerPresets > 0)
    {
        n.text << "; saved by a newer Brutalis";
        n.warning = true;
    }
    if (report.skipped > 0)
    {
        n.text << "; " << plural(report.skipped, "setting", "settings") << " skipped";
        n.warning = true;
    }
    return n;
}

std::optional<Notice> bankNewsNotice(const PluginProcessor::BankNews& news)
{
    const auto& report = news.report;
    const auto bank = textOf(news.bank);
    if (!report.found)
    {
        // None named (the factory bank): nothing went wrong.
        if (report.error.empty())
        {
            return std::nullopt;
        }
        if (news.restored)
        {
            return Notice{
                .text = "Bank not loaded: " + bank + " (" + reasonText(report.error) +
                        "); the project's own slots are kept, the others are Init",
                .warning = true,
            };
        }
        return Notice{
            .text = "Default bank not loaded: " + bank + " (" + reasonText(report.error) +
                    "); the factory bank is open instead",
            .warning = true,
        };
    }
    // Read: worth saying only if something in it wasn't.
    auto n = bankNotice(report, bank);
    if (!n.warning)
    {
        return std::nullopt;
    }
    return n;
}

Notice savedNotice(bool written, const juce::String& file)
{
    if (written)
    {
        return {.text = "Saved " + file, .warning = false};
    }
    return {
        .text = "Not saved: " + file + " couldn't be written",
        .warning = true,
    };
}

// ---------------------------------------------------------------------------
// The browser

Browser::Browser(PluginProcessor& p, anoesis::gui::Asker& asker, anoesis::gui::Worker& jobs)
    : processor(&p), ask(&asker), worker(&jobs)
{
}

Shown Browser::read() const
{
    const auto slot = processor->currentProgram();
    Shown s{
        .slot = slot,
        .title = programTitle(slot, processor->programName(slot)),
        .edited = processor->edited(),
        .subBank = slot / banks::perSubBank,
        .bank = {},
    };
    const auto file = processor->bankFile();
    if (file != juce::File{})
    {
        s.bank = file.getFileNameWithoutExtension();
    }
    else
    {
        s.bank = processor->factoryBankVersion() != 0 ? "Factory" : textOf(banks::initName);
    }
    return s;
}

anoesis::gui::Menu Browser::programs(std::size_t subBank) const
{
    const auto current = processor->currentProgram();
    anoesis::gui::Menu m;
    m.reserve(banks::perSubBank);
    const auto first = subBank * banks::perSubBank;
    auto* proc = processor;
    for (std::size_t slot = first; slot < first + banks::perSubBank && slot < banks::slots; ++slot)
    {
        const auto meta = processor->programMeta(slot);
        auto e = anoesis::gui::ticked(programTitle(slot, meta.name), slot == current,
                                      [proc, slot] { (void)proc->selectProgram(slot); });
        e.right = textOf(meta.category);
        m.push_back(std::move(e));
    }
    return m;
}

std::vector<anoesis::interop::PresetMetadata> Browser::metas(std::size_t first, std::size_t count) const
{
    std::vector<anoesis::interop::PresetMetadata> out;
    out.reserve(count);
    for (std::size_t slot = first; slot < first + count && slot < banks::slots; ++slot)
    {
        out.push_back(processor->programMeta(slot));
    }
    return out;
}

anoesis::gui::Menu Browser::presetMenu()
{
    using anoesis::gui::action;
    auto* self = this;
    anoesis::gui::Menu m;
    m.push_back(action("Load...",
                       [self]
                       {
                           self->ask->openFiles("Load presets into this slot and the next",
                                                "*" + textOf(presets::extension), true,
                                                [self](const juce::Array<juce::File>& files)
                                                {
                                                    if (!files.isEmpty())
                                                    {
                                                        self->loadPresets(files);
                                                    }
                                                });
                       }));
    m.push_back(action(
        "Save As...",
        [self]
        {
            const auto name = self->processor->programName(self->processor->currentProgram());
            const auto suggested =
                banks::presetsFolder(self->processor->settingsStore()).getChildFile(textOf(presets::fileName(name)));
            self->ask->saveFile("Save the preset", "*" + textOf(presets::extension), suggested,
                                [self](const juce::File& f)
                                {
                                    if (f != juce::File{})
                                    {
                                        self->say(savedNotice(self->processor->savePresetFile(f), f.getFileName()));
                                    }
                                });
        }));
    m.push_back(anoesis::gui::separator());
    m.push_back(action("Copy", [self] { self->processor->copyPreset(); }));
    m.push_back(action("Paste",
                       [self]
                       {
                           if (!self->processor->pastePreset())
                           {
                               self->say({.text = "Nothing pasted: the clipboard holds no preset", .warning = true});
                           }
                       }));
    m.push_back(action("Insert",
                       [self]
                       {
                           if (!self->processor->insertPreset())
                           {
                               self->say({.text = "Nothing inserted: the clipboard holds no preset", .warning = true});
                           }
                       }));
    m.push_back(action("Delete", [self] { self->processor->deletePreset(); }));
    m.push_back(anoesis::gui::separator());
    m.push_back(action("Rename...",
                       [self]
                       {
                           if (self->onRename)
                           {
                               self->onRename();
                           }
                       }));
    m.push_back(action("Init", [self] { self->processor->clear(); }));
    m.push_back(action("Randomize", [self] { self->processor->randomize(); }));
    auto reset = action("Reset", [self] { self->processor->resetPreset(); });
    reset.enabled = processor->edited();
    m.push_back(std::move(reset));
    return m;
}

anoesis::gui::Menu Browser::bankMenu()
{
    using anoesis::gui::action;
    using anoesis::gui::ticked;
    auto* self = this;
    const auto& store = processor->settingsStore();
    anoesis::gui::Menu m;
    m.push_back(action("Load...",
                       [self]
                       {
                           self->ask->openFiles("Load a bank", "*" + textOf(banks::extension), false,
                                                [self](const juce::Array<juce::File>& files)
                                                {
                                                    if (!files.isEmpty())
                                                    {
                                                        self->loadBank(files.getFirst());
                                                    }
                                                });
                       }));
    m.push_back(action(
        "Save As...",
        [self]
        {
            const auto name = self->read().bank;
            const auto suggested =
                banks::banksFolder(self->processor->settingsStore()).getChildFile(name + textOf(banks::extension));
            self->ask->saveFile("Save the bank", "*" + textOf(banks::extension), suggested,
                                [self](const juce::File& f)
                                {
                                    if (f != juce::File{})
                                    {
                                        self->saveBank(f);
                                    }
                                });
        }));
    m.push_back(anoesis::gui::separator());
    const auto files = processor->bankFiles();
    const auto current = processor->bankFile();
    if (files.empty())
    {
        m.push_back(anoesis::gui::inactive("(no banks in the folder)"));
    }
    for (const auto& f : files)
    {
        m.push_back(ticked(f.getFileNameWithoutExtension(), f == current, [self, f] { self->loadBank(f); }));
    }
    m.push_back(anoesis::gui::separator());
    m.push_back(ticked("Factory", processor->factoryBankVersion() != 0,
                       [self]
                       {
                           self->processor->loadFactoryBank();
                           self->say({.text = "Loaded bank Factory", .warning = false});
                       }));
    m.push_back(anoesis::gui::separator());
    const auto defaultPath = textOf(store.defaultBank());
    const bool isDefault = current == juce::File{} ? defaultPath.isEmpty() : defaultPath == current.getFullPathName();
    m.push_back(ticked("Set as Default", isDefault,
                       [self]
                       {
                           const auto f = self->processor->bankFile();
                           (void)self->processor->settingsStore().setDefaultBank(
                               f == juce::File{} ? std::string{} : f.getFullPathName().toStdString());
                       }));
    m.push_back(action("Export Presets...",
                       [self]
                       {
                           self->ask->chooseFolder("Export the bank's presets to a folder",
                                                   banks::presetsFolder(self->processor->settingsStore()),
                                                   [self](const juce::File& folder)
                                                   {
                                                       if (folder != juce::File{})
                                                       {
                                                           self->exportPresets(folder);
                                                       }
                                                   });
                       }));
    m.push_back(action("Import Presets...",
                       [self]
                       {
                           self->ask->chooseFolder(
                               "Import a folder of presets into this slot and the next",
                               banks::presetsFolder(self->processor->settingsStore()),
                               [self](const juce::File& folder)
                               {
                                   if (folder == juce::File{})
                                   {
                                       return;
                                   }
                                   const auto found = PluginProcessor::presetFilesIn(folder);
                                   if (found.empty())
                                   {
                                       self->say({.text = "No presets in " + folder.getFileName(), .warning = true});
                                       return;
                                   }
                                   juce::Array<juce::File> list;
                                   for (const auto& f : found)
                                   {
                                       list.add(f);
                                   }
                                   self->loadPresets(list);
                               });
                       }));
    return m;
}

bool Browser::select(std::size_t slot)
{
    return processor->selectProgram(slot);
}

void Browser::next()
{
    (void)processor->nextProgram();
}

void Browser::previous()
{
    (void)processor->previousProgram();
}

bool Browser::rename(const juce::String& name)
{
    return processor->renameProgram(processor->currentProgram(), name.toStdString());
}

juce::String Browser::currentName() const
{
    return textOf(processor->programName(processor->currentProgram()));
}

bool Browser::wants(const juce::StringArray& files)
{
    return std::ranges::any_of(
        files, [](const juce::String& f)
        { return f.endsWithIgnoreCase(textOf(presets::extension)) || f.endsWithIgnoreCase(textOf(banks::extension)); });
}

void Browser::drop(const juce::StringArray& files)
{
    std::vector<juce::File> presetFiles;
    std::optional<juce::File> bankFile;
    for (const auto& f : files)
    {
        if (f.endsWithIgnoreCase(textOf(banks::extension)))
        {
            if (!bankFile.has_value())
            {
                bankFile = juce::File(f);
            }
        }
        else if (f.endsWithIgnoreCase(textOf(presets::extension)))
        {
            presetFiles.emplace_back(f);
        }
    }
    if (bankFile.has_value())
    {
        const auto file = bankFile.value_or(juce::File{});
        if (presetFiles.empty())
        {
            loadBank(file);
            return;
        }
        // One rule for one drop: the bank wins.
        auto* self = this;
        const auto* proc = processor;
        work("Loading bank " + file.getFileNameWithoutExtension() + "...",
             [self, proc, file]
             {
                 proc->readBank(file);
                 return [self, file]
                 {
                     auto n = bankNotice(self->processor->loadBank(file), file.getFileNameWithoutExtension());
                     n.text << "; the presets dropped with it were not loaded";
                     n.warning = true;
                     self->say(n);
                 };
             });
        return;
    }
    std::ranges::sort(
        presetFiles, [](const juce::File& a, const juce::File& b)
        { return anoesis::interop::naturalLess(a.getFileName().toStdString(), b.getFileName().toStdString()); });
    if (!presetFiles.empty())
    {
        juce::Array<juce::File> list;
        for (const auto& f : presetFiles)
        {
            list.add(f);
        }
        loadPresets(list);
    }
}

void Browser::say(const Notice& n)
{
    last = n;
    if (onNotice)
    {
        onNotice(n);
    }
}

void Browser::work(const juce::String& doing, anoesis::gui::Worker::Job job)
{
    if (!worker->start(std::move(job)))
    {
        say({.text = "Busy: the last file action hasn't finished", .warning = true});
        return;
    }
    say({.text = doing, .warning = false});
}

void Browser::loadBank(const juce::File& file)
{
    auto* self = this;
    const auto* proc = processor;
    work("Loading bank " + file.getFileNameWithoutExtension() + "...",
         [self, proc, file]
         {
             // The file read and decoded into the process's cache here; the
             // load then takes it at once on the message thread.
             proc->readBank(file);
             return [self, file]
             {
                 self->say(bankNotice(self->processor->loadBank(file), file.getFileNameWithoutExtension()));
             };
         });
}

void Browser::saveBank(const juce::File& file)
{
    auto* self = this;
    const auto saved = processor->bankToSave();
    work("Saving " + file.getFileName() + "...",
         [self, file, saved]
         {
             const bool written = PluginProcessor::writeBank(file, *saved.bank);
             return [self, file, saved, written]
             {
                 if (written)
                 {
                     (void)self->processor->bankWritten(file, saved);
                 }
                 self->say(savedNotice(written, file.getFileName()));
             };
         });
}

void Browser::exportPresets(const juce::File& folder)
{
    auto* self = this;
    const auto bank = std::make_shared<const anoesis::interop::Bank>(processor->bank());
    work("Exporting presets to " + folder.getFileName() + "...",
         [self, folder, bank]
         {
             const auto n = PluginProcessor::exportPresets(*bank, folder);
             return [self, folder, n]
             {
                 self->say({
                     .text = "Exported " + plural(n, "preset", "presets") + " to " + folder.getFileName(),
                     .warning = false,
                 });
             };
         });
}

void Browser::loadPresets(const juce::Array<juce::File>& files)
{
    auto* self = this;
    // Shared, so each closure's copy can't throw.
    const auto list = std::make_shared<const std::vector<juce::File>>(files.begin(), files.end());
    work(files.size() == 1 ? "Loading " + files.getFirst().getFileName() + "..."
                           : "Loading " + plural(static_cast<std::size_t>(files.size()), "preset", "presets") + "...",
         [self, list]
         {
             const auto loads =
                 std::make_shared<std::vector<anoesis::interop::PresetLoad>>(PluginProcessor::readPresetFiles(*list));
             return [self, list, loads]
             {
                 const auto first = self->processor->currentProgram();
                 // One file: its own report (the place moves the preset out).
                 std::optional<anoesis::interop::PresetLoad> one;
                 if (list->size() == 1 && !loads->empty())
                 {
                     one = loads->front();
                 }
                 const auto r = self->processor->placePresets(std::move(*loads));
                 if (one.has_value() && r.dropped == 0)
                 {
                     self->say(presetNotice(one.value_or(anoesis::interop::PresetLoad{}), list->front().getFileName(),
                                            first));
                     return;
                 }
                 std::vector<juce::String> names;
                 names.reserve(list->size());
                 for (const auto& f : *list)
                 {
                     names.push_back(f.getFileName());
                 }
                 self->say(filesNotice(r, first, names));
             };
         });
}

// ---------------------------------------------------------------------------
// The line

BrowserLine::BrowserLine(Browser& b, const anoesis::gui::Theme& theme) : browser(&b), look(&theme), showing(b.read())
{
    const std::array<juce::String, 5> titles{"Previous program", "Next program", "Rename", "Program", "Browse"};
    for (std::size_t i = 0; i < titles.size(); ++i)
    {
        const auto part = static_cast<Part>(i);
        auto t = std::make_unique<anoesis::gui::Tile>(titles.at(i));
        t->draw = [this, part](juce::Graphics& g, juce::Rectangle<float> area)
        {
            paintPart(g, part, area);
        };
        t->onMenu = [this, part, tileRef = t.get()]
        {
            if (menuFor && onMenu)
            {
                auto m = menuFor(part);
                if (!m.empty())
                {
                    onMenu(std::move(m), *tileRef, 1);
                }
            }
        };
        addAndMakeVisible(*t);
        tiles.push_back(std::move(t));
    }
    tile(Part::previous).onPress = [this]
    {
        browser->previous();
        (void)update();
    };
    tile(Part::next).onPress = [this]
    {
        browser->next();
        (void)update();
    };
    tile(Part::dot).onPress = [this]
    {
        if (onRename)
        {
            onRename();
        }
    };
    tile(Part::name).onPress = [this]
    {
        if (onMenu)
        {
            // Four columns of 32: the popup fits every display tested at
            // 100 % (docs/gui/browser.md, table 2).
            onMenu(browser->programs(showing.subBank), tile(Part::name), 4);
        }
    };
    tile(Part::browse).onPress = [this]
    {
        if (onBrowse)
        {
            onBrowse();
        }
    };
    tile(Part::dot).onMenu = nullptr; // nothing to learn
    tile(Part::browse).onMenu = nullptr;
    tile(Part::name).setDescription(spokenTitle(showing));
    setSize(440, 28);
}

anoesis::gui::Tile& BrowserLine::tile(Part p) const
{
    return *tiles.at(static_cast<std::size_t>(p));
}

bool BrowserLine::update()
{
    const auto s = browser->read();
    const bool changed = s.slot != showing.slot || s.title != showing.title || s.edited != showing.edited ||
                         s.subBank != showing.subBank || s.bank != showing.bank;
    if (changed)
    {
        showing = s;
        tile(Part::name).setDescription(spokenTitle(s));
        tile(Part::name).repaint();
        tile(Part::dot).repaint();
    }
    return changed;
}

void BrowserLine::setBrowsing(bool open)
{
    if (open != browsing)
    {
        browsing = open;
        tile(Part::browse).repaint();
    }
}

std::unique_ptr<juce::AccessibilityHandler> BrowserLine::createAccessibilityHandler()
{
    return createIgnoredAccessibilityHandler(*this);
}

void BrowserLine::resized()
{
    const int h = getHeight();
    const int y = (h - 24) / 2;
    int x = 0;
    tile(Part::previous).setBounds(x, y, 22, 24);
    x += 24;
    tile(Part::next).setBounds(x, y, 22, 24);
    x += 28;
    tile(Part::dot).setBounds(x, y, 14, 24);
    x += 14;
    const int browseW = 70;
    tile(Part::name).setBounds(x, y, getWidth() - x - browseW - 6, 24);
    tile(Part::browse).setBounds(getWidth() - browseW, y, browseW, 24);
}

void BrowserLine::paintPart(juce::Graphics& g, Part p, juce::Rectangle<float> area) const
{
    const auto& t = *look;
    const auto frame = [&](bool lit)
    {
        g.setColour(lit ? t.colour.accent : t.colour.panel);
        g.fillRect(area);
        g.setColour(t.colour.panelEdge);
        g.drawRect(area, 1.0f);
    };
    switch (p)
    {
    case Part::previous:
    case Part::next:
    {
        frame(false);
        juce::Path tri;
        const auto c = area.getCentre();
        const float d = p == Part::previous ? -1.0f : 1.0f;
        tri.addTriangle(c.x - (3.5f * d), c.y - 5.0f, c.x - (3.5f * d), c.y + 5.0f, c.x + (4.0f * d), c.y);
        g.setColour(t.colour.label);
        g.fillPath(tri);
        break;
    }
    case Part::dot:
        g.setColour(t.colour.lcdBack);
        g.fillRect(area);
        g.setColour(t.colour.lcdDim);
        g.fillEllipse(juce::Rectangle<float>{5.0f, 5.0f}.withCentre({area.getCentreX() + 2.0f, area.getCentreY()}));
        break;
    case Part::name:
    {
        g.setColour(t.colour.lcdBack);
        g.fillRect(area);
        g.setColour(t.colour.panelEdge);
        g.drawLine(area.getRight() - 0.5f, area.getY(), area.getRight() - 0.5f, area.getBottom());
        g.drawLine(area.getX(), area.getY() + 0.5f, area.getRight(), area.getY() + 0.5f);
        g.drawLine(area.getX(), area.getBottom() - 0.5f, area.getRight(), area.getBottom() - 0.5f);
        auto text = area.reduced(4.0f, 0.0f);
        g.setFont(t.lcdFont());
        if (showing.edited)
        {
            g.setColour(t.colour.accent);
            g.drawText("edited", text.removeFromRight(46.0f), juce::Justification::centredRight, false);
        }
        g.setColour(t.colour.lcdText);
        // A name past the room is cut, the end shown as an ellipsis.
        g.drawText(showing.title, text, juce::Justification::centredLeft, true);
        break;
    }
    case Part::browse:
        frame(browsing);
        g.setColour(browsing ? t.colour.onAccent : t.colour.label);
        g.setFont(t.captionFont());
        g.drawText("Browse", area, juce::Justification::centred, false);
        break;
    }
}

// ---------------------------------------------------------------------------
// The rename box

RenameBox::RenameBox(Browser& b) : browser(&b)
{
    // Esc and a click elsewhere cancel (the manual's p. 12): focus leaving
    // discards the text, unlike JUCE's default.
    setEditable(false, false, true);
    onTextChange = [this]
    {
        (void)browser->rename(getText());
    };
    setVisible(false);
}

void RenameBox::open()
{
    setText(browser->currentName(), juce::dontSendNotification);
    setVisible(true);
    showEditor();
}

void RenameBox::enter()
{
    if (auto* e = getCurrentTextEditor())
    {
        textEditorReturnKeyPressed(*e);
    }
}

void RenameBox::escape()
{
    if (auto* e = getCurrentTextEditor())
    {
        textEditorEscapeKeyPressed(*e);
    }
}

void RenameBox::clickElsewhere()
{
    inputAttemptWhenModal();
}

void RenameBox::editorAboutToBeHidden(juce::TextEditor* box)
{
    juce::Label::editorAboutToBeHidden(box);
    setVisible(false);
}

// ---------------------------------------------------------------------------
// The page

namespace
{

constexpr int pageTabH = 22;
constexpr int pageRowH = 14;
constexpr int pageRows = 32;
constexpr int pageButtonH = 24;

constexpr std::array<std::string_view, 11> pageButtons{
    "Load...", "Save As...", "Copy", "Paste", "Insert", "Delete", "Rename...", "Init", "Randomize", "Reset", "Close",
};

} // namespace

std::span<const std::string_view> BrowserPage::buttonTexts()
{
    return pageButtons;
}

BrowserPage::BrowserPage(Browser& b, const anoesis::gui::Theme& theme) : browser(&b), look(&theme)
{
    setOpaque(true);
    setTitle("Programs"); // a screen reader reads it before its rows
    for (std::size_t s = 0; s < banks::subBanks; ++s)
    {
        auto t = std::make_unique<anoesis::gui::Tile>("Sub-bank " + juce::String(static_cast<int>(s + 1)));
        t->draw = [this, s](juce::Graphics& g, juce::Rectangle<float> area)
        {
            const auto& c = look->colour;
            g.setColour(c.label);
            g.setFont(look->captionFont());
            g.drawText("Sub-bank " + juce::String(static_cast<int>(s + 1)), area, juce::Justification::centred, false);
            if (s == sub)
            {
                g.setColour(c.accent);
                g.fillRect(area.removeFromBottom(2.0f));
            }
        };
        t->onPress = [this, s]
        {
            showSubBank(s);
        };
        t->onMenu = [this, tileRef = t.get()]
        {
            if (tabMenu && onMenu)
            {
                onMenu(tabMenu(), *tileRef, 1);
            }
        };
        addAndMakeVisible(*t);
        tabs.push_back(std::move(t));
    }
    for (std::size_t i = 0; i < banks::perSubBank; ++i)
    {
        auto t = std::make_unique<anoesis::gui::Tile>(juce::String{});
        t->draw = [this, i](juce::Graphics& g, juce::Rectangle<float> area)
        {
            paintRow(g, i, area);
        };
        t->onPress = [this, i]
        {
            (void)browser->select((sub * banks::perSubBank) + i);
            (void)update();
        };
        addAndMakeVisible(*t);
        rows.push_back(std::move(t));
    }
    for (const auto& text : pageButtons)
    {
        auto button = std::make_unique<juce::TextButton>(juce::String{std::string{text}});
        if (text == "Close")
        {
            button->onClick = [this]
            {
                if (onClose)
                {
                    onClose();
                }
            };
        }
        else
        {
            // Each a preset menu's entry, built at the click (Reset's
            // enabled state is the moment's).
            button->onClick = [this, entry = juce::String{std::string{text}}]
            {
                const auto m = browser->presetMenu();
                (void)anoesis::gui::choose(m, {entry});
                (void)update();
            };
        }
        addAndMakeVisible(*button);
        buttons.push_back(std::move(button));
    }
    showSubBank(browser->read().subBank);
}

anoesis::gui::Tile& BrowserPage::row(std::size_t slotInSubBank) const
{
    return *rows.at(slotInSubBank);
}

anoesis::gui::Tile& BrowserPage::tab(std::size_t subBank) const
{
    return *tabs.at(subBank);
}

juce::TextButton* BrowserPage::button(const juce::String& text) const
{
    for (const auto& b : buttons)
    {
        if (b->getButtonText() == text)
        {
            return b.get();
        }
    }
    return nullptr;
}

void BrowserPage::showSubBank(std::size_t subBank)
{
    sub = std::min(subBank, banks::subBanks - 1);
    metas = browser->metas(sub * banks::perSubBank, banks::perSubBank);
    current = browser->read().slot;
    for (std::size_t i = 0; i < rows.size(); ++i)
    {
        const auto slot = (sub * banks::perSubBank) + i;
        const auto& m = i < metas.size() ? metas[i] : anoesis::interop::PresetMetadata{};
        rows[i]->setTitle(programTitle(slot, m.name));
        rows[i]->setDescription(textOf(m.category) + (m.author.empty() ? juce::String{} : ", " + textOf(m.author)));
    }
    repaint();
}

bool BrowserPage::update()
{
    const auto now = browser->metas(sub * banks::perSubBank, banks::perSubBank);
    const auto slot = browser->read().slot;
    const auto same = [](const anoesis::interop::PresetMetadata& a, const anoesis::interop::PresetMetadata& b)
    {
        return a.name == b.name && a.category == b.category && a.author == b.author;
    };
    const bool changed = slot != current || now.size() != metas.size() || !std::ranges::equal(now, metas, same);
    if (changed)
    {
        showSubBank(sub);
    }
    return changed;
}

void BrowserPage::resized()
{
    for (std::size_t s = 0; s < tabs.size(); ++s)
    {
        tabs[s]->setBounds(6 + (static_cast<int>(s) * 92), 4, 90, pageTabH);
    }
    const int columnW = (getWidth() - 12) / 4;
    for (std::size_t i = 0; i < rows.size(); ++i)
    {
        const int column = static_cast<int>(i) / pageRows;
        const int r = static_cast<int>(i) % pageRows;
        rows[i]->setBounds(6 + (column * columnW), 4 + pageTabH + 6 + (r * pageRowH), columnW - 4, pageRowH);
    }
    const int w = (getWidth() - 12) / static_cast<int>(buttons.size());
    for (std::size_t i = 0; i < buttons.size(); ++i)
    {
        buttons[i]->setBounds(6 + (static_cast<int>(i) * w), getHeight() - pageButtonH - 6, w - 4, pageButtonH);
    }
}

void BrowserPage::paint(juce::Graphics& g)
{
    const auto& t = *look;
    g.fillAll(t.colour.panel);
    g.setColour(t.colour.panelEdge);
    g.drawRect(getLocalBounds(), 1);
}

void BrowserPage::paintRow(juce::Graphics& g, std::size_t i, juce::Rectangle<float> area) const
{
    if (i >= metas.size())
    {
        return;
    }
    const auto& t = *look;
    const auto slot = (sub * banks::perSubBank) + i;
    const bool isCurrent = slot == current;
    if (isCurrent)
    {
        g.setColour(t.colour.lcdSelect);
        g.fillRect(area);
    }
    const auto text = isCurrent ? t.colour.lcdSelectText : t.colour.value;
    g.setFont(t.valueFont());
    g.setColour(text);
    g.drawText(slotNumber(slot), area.removeFromLeft(30.0f), juce::Justification::centredRight, false);
    area.removeFromLeft(6.0f);
    const float w = area.getWidth();
    g.drawText(textOf(metas[i].name), area.removeFromLeft(w * 0.5f), juce::Justification::centredLeft, true);
    g.setColour(isCurrent ? text : t.colour.label);
    g.drawText(textOf(metas[i].category), area.removeFromLeft(w * 0.25f), juce::Justification::centredLeft, true);
    g.drawText(textOf(metas[i].author), area, juce::Justification::centredLeft, true);
}

} // namespace brutalis
