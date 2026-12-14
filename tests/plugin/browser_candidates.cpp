// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "browser_candidates.hpp"

#include "bank_layout.hpp"
#include "editor_layout.hpp"
#include "locking.hpp"
#include "parameter_table.hpp"
#include "preset_layout.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace brutalis::browser_candidates
{

namespace
{

juce::String fromStd(std::string_view s)
{
    return juce::String::fromUTF8(s.data(), static_cast<int>(s.size()));
}

/// One-based slot text, as the LCD shows it ("137").
juce::String slotText(std::size_t slot)
{
    return juce::String(static_cast<int>(slot + 1));
}

/// A panel's lock name ("osc.a1") as a reader sees it ("Osc A1").
juce::String panelTitle(const std::string& panel)
{
    auto words = juce::StringArray::fromTokens(fromStd(panel).replaceCharacters("._", "  "), " ", "");
    words.removeString("fx");
    for (auto& w : words)
    {
        if (w == "lfo")
        {
            w = "LFO";
        }
        else if (w == "arp")
        {
            w = "Arpeggiator";
        }
        else if (w == "env")
        {
            w = "Env";
        }
        else if (w.isNotEmpty())
        {
            w = w.substring(0, 1).toUpperCase() + w.substring(1);
        }
    }
    return words.joinIntoString(" ");
}

juce::String groupTitle(const std::string& group)
{
    if (group == locking::partA)
    {
        return "Part A";
    }
    if (group == locking::partB)
    {
        return "Part B";
    }
    if (group.starts_with(locking::panelPrefix))
    {
        return panelTitle(group.substr(locking::panelPrefix.size()));
    }
    return fromStd(group);
}

std::optional<std::size_t> groupIndex(const std::string& name)
{
    const auto& groups = lockLayout().groups;
    for (std::size_t g = 0; g < groups.size(); ++g)
    {
        if (groups[g].name == name)
        {
            return g;
        }
    }
    return std::nullopt;
}

/// The groups that are locked and hold a row (or a cell).
std::vector<std::string> lockingGroups(const anoesis::interop::LockSet& locks, std::size_t index, bool cell)
{
    std::vector<std::string> out;
    const auto& groups = lockLayout().groups;
    for (std::size_t g = 0; g < groups.size(); ++g)
    {
        if (!locks.group(g))
        {
            continue;
        }
        const auto& members = cell ? groups[g].cells : groups[g].rows;
        if (std::ranges::find(members, static_cast<std::uint32_t>(index)) != members.end())
        {
            out.push_back(groups[g].name);
        }
    }
    return out;
}

constexpr std::array<std::uint32_t, 5> factors{1, 2, 4, 8, 16};
constexpr float tuneLow = 400.0f;
constexpr float tuneHigh = 480.0f;
constexpr float driftHigh = 10.0f;

std::size_t factorIndex(std::uint32_t f) noexcept
{
    std::size_t i = 0;
    for (const auto factor : factors)
    {
        if (factor == f)
        {
            return i;
        }
        ++i;
    }
    return 0;
}

juce::String factorText(std::uint32_t f)
{
    return juce::String(static_cast<int>(f)) + "x";
}

} // namespace

// ---------------------------------------------------------------------------
// Menus as data

Entry action(const juce::String& text, std::function<void()> act)
{
    Entry e;
    e.text = text;
    e.act = std::move(act);
    return e;
}

Entry ticked(const juce::String& text, bool on, std::function<void()> act)
{
    auto e = action(text, std::move(act));
    e.ticked = on;
    return e;
}

Entry inactive(const juce::String& text)
{
    Entry e;
    e.text = text;
    e.enabled = false;
    return e;
}

Entry separator()
{
    Entry e;
    e.separator = true;
    return e;
}

Entry heading(const juce::String& text)
{
    Entry e;
    e.text = text;
    e.heading = true;
    return e;
}

Entry submenu(const juce::String& text, Menu entries)
{
    Entry e;
    e.text = text;
    e.sub = std::make_shared<const Menu>(std::move(entries));
    return e;
}

const std::vector<Entry>& Entry::submenu() const
{
    static const Menu none;
    return sub != nullptr ? *sub : none;
}

namespace
{

// A menu's submenus nest two or three deep.
void addTo(juce::PopupMenu& out, const Menu& m, int& id) // NOLINT(misc-no-recursion)
{
    for (const auto& e : m)
    {
        if (e.separator)
        {
            out.addSeparator();
            continue;
        }
        if (e.heading)
        {
            out.addSectionHeader(e.text);
            continue;
        }
        if (e.hasSub())
        {
            juce::PopupMenu sub;
            addTo(sub, e.submenu(), id);
            out.addSubMenu(e.text, sub, e.enabled);
            continue;
        }
        juce::PopupMenu::Item item(e.text);
        item.itemID = id++;
        item.isEnabled = e.enabled;
        item.isTicked = e.ticked;
        item.shortcutKeyDescription = e.right;
        out.addItem(item);
    }
}

void collect(const Menu& m, std::vector<juce::String>& path, // NOLINT(misc-no-recursion): as addTo()
             std::vector<std::vector<juce::String>>& out)
{
    for (const auto& e : m)
    {
        if (e.separator || e.heading || !e.enabled)
        {
            continue;
        }
        path.push_back(e.text);
        if (e.hasSub())
        {
            collect(e.submenu(), path, out);
        }
        else if (e.act)
        {
            out.push_back(path);
        }
        path.pop_back();
    }
}

} // namespace

juce::PopupMenu popup(const Menu& m)
{
    juce::PopupMenu out;
    int id = 1;
    addTo(out, m, id);
    return out;
}

const Entry* find(const Menu& m, const std::vector<juce::String>& path)
{
    const Menu* level = &m;
    const Entry* found = nullptr;
    for (const auto& text : path)
    {
        found = nullptr;
        for (const auto& e : *level)
        {
            if (!e.separator && !e.heading && e.text == text)
            {
                found = &e;
                break;
            }
        }
        if (found == nullptr)
        {
            return nullptr;
        }
        level = &found->submenu();
    }
    return found;
}

bool choose(const Menu& m, const std::vector<juce::String>& path)
{
    const auto* e = find(m, path);
    if (e == nullptr || !e->enabled || !e->act)
    {
        return false;
    }
    e->act();
    return true;
}

std::vector<juce::String> texts(const Menu& m)
{
    std::vector<juce::String> out;
    out.reserve(m.size());
    for (const auto& e : m)
    {
        if (e.separator)
        {
            out.emplace_back("-");
        }
        else if (e.heading)
        {
            out.push_back("# " + e.text);
        }
        else if (!e.enabled)
        {
            out.push_back("( ) " + e.text);
        }
        else if (e.ticked)
        {
            out.push_back("[x] " + e.text);
        }
        else
        {
            out.push_back(e.text);
        }
    }
    return out;
}

std::vector<std::vector<juce::String>> actions(const Menu& m)
{
    std::vector<std::vector<juce::String>> out;
    std::vector<juce::String> path;
    collect(m, path, out);
    return out;
}

// ---------------------------------------------------------------------------
// Questions to the user

void ScriptedAsker::openFiles(const juce::String& title, const juce::String& pattern, bool /*several*/, Files done)
{
    asked.add(title);
    patterns.add(pattern);
    done(files);
}

void ScriptedAsker::saveFile(const juce::String& title, const juce::String& pattern, const juce::File& /*suggested*/,
                             OneFile done)
{
    asked.add(title);
    patterns.add(pattern);
    done(file);
}

void ScriptedAsker::chooseFolder(const juce::String& title, const juce::File& /*start*/, OneFile done)
{
    asked.add(title);
    patterns.add({});
    done(file);
}

namespace
{

/// FileBrowserComponent's flags combined without signed bitwise operators.
int chooserFlags(std::initializer_list<juce::FileBrowserComponent::FileChooserFlags> parts) noexcept
{
    unsigned flags = 0;
    for (const auto part : parts)
    {
        flags |= static_cast<unsigned>(part);
    }
    return static_cast<int>(flags);
}

} // namespace

void ChooserAsker::openFiles(const juce::String& title, const juce::String& pattern, bool several, Files done)
{
    chooser = std::make_unique<juce::FileChooser>(title, juce::File{}, pattern);
    using F = juce::FileBrowserComponent;
    const auto flags = several ? chooserFlags({F::openMode, F::canSelectFiles, F::canSelectMultipleItems})
                               : chooserFlags({F::openMode, F::canSelectFiles});
    chooser->launchAsync(flags, [answer = std::move(done)](const juce::FileChooser& c) { answer(c.getResults()); });
}

void ChooserAsker::saveFile(const juce::String& title, const juce::String& pattern, const juce::File& suggested,
                            OneFile done)
{
    chooser = std::make_unique<juce::FileChooser>(title, suggested, pattern);
    using F = juce::FileBrowserComponent;
    const auto flags = chooserFlags({F::saveMode, F::canSelectFiles, F::warnAboutOverwriting});
    chooser->launchAsync(flags, [answer = std::move(done)](const juce::FileChooser& c) { answer(c.getResult()); });
}

void ChooserAsker::chooseFolder(const juce::String& title, const juce::File& start, OneFile done)
{
    chooser = std::make_unique<juce::FileChooser>(title, start);
    using F = juce::FileBrowserComponent;
    const auto flags = chooserFlags({F::openMode, F::canSelectDirectories});
    chooser->launchAsync(flags, [answer = std::move(done)](const juce::FileChooser& c) { answer(c.getResult()); });
}

// ---------------------------------------------------------------------------
// What a load reports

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
    return fromStd(error);
}

juce::String slotList(std::span<const std::size_t> slots)
{
    constexpr std::size_t shown = 3;
    juce::StringArray parts;
    for (std::size_t i = 0; i < slots.size() && i < shown; ++i)
    {
        parts.add(slotText(slots[i]));
    }
    if (slots.size() > shown)
    {
        return parts.joinIntoString(", ") + " and " + juce::String(static_cast<int>(slots.size() - shown)) + " more";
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
        return {.text = "Not loaded: " + file + " (" + reasonText(load.report.error) + ")", .warning = true};
    }
    Notice n{.text = "Loaded " + file + " into " + slotText(slot), .warning = false};
    if (load.report.newer)
    {
        n.text << "; saved by a newer Brutalis";
        n.warning = true;
    }
    const auto skipped = load.report.unknown + load.report.unknownKeys;
    if (skipped > 0)
    {
        n.text << "; " << static_cast<int>(skipped) << (skipped == 1 ? " setting" : " settings") << " skipped";
        n.warning = true;
    }
    if (load.report.missing > 0)
    {
        n.text << "; " << static_cast<int>(load.report.missing) << (load.report.missing == 1 ? " setting" : " settings")
               << " at the default";
    }
    return n;
}

Notice filesNotice(const anoesis::interop::FilesLoad& load, std::size_t first, std::size_t files)
{
    Notice n;
    if (load.loaded == 0)
    {
        n.text = "No preset loaded";
        n.warning = true;
    }
    else
    {
        const auto lastSlot = std::min(first + files, banks::slots) - 1;
        n.text << "Loaded " << static_cast<int>(load.loaded) << (load.loaded == 1 ? " preset" : " presets") << " into "
               << slotText(first);
        if (lastSlot > first)
        {
            n.text << juce::String::fromUTF8("\xe2\x80\x93") << slotText(lastSlot);
        }
    }
    if (!load.refused.empty())
    {
        n.text << "; " << static_cast<int>(load.refused.size()) << " refused ("
               << reasonText(load.refused.front().report.error) << ")";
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
        return {.text = "Bank not loaded: " + bank + " (" + reasonText(report.error) + ")", .warning = true};
    }
    if (report.refusedSlots.empty())
    {
        return {.text = "Loaded bank " + bank, .warning = false};
    }
    const bool one = report.refusedSlots.size() == 1;
    return {
        .text = "Loaded bank " + bank + (one ? "; slot " : "; slots ") + slotList(report.refusedSlots) +
                (one ? " was damaged and is Init" : " were damaged and are Init"),
        .warning = true,
    };
}

Notice savedNotice(bool written, const juce::String& file)
{
    if (written)
    {
        return {.text = "Saved " + file, .warning = false};
    }
    return {.text = "Not saved: " + file + " couldn't be written", .warning = true};
}

// ---------------------------------------------------------------------------
// The browser

juce::String programTitle(std::size_t slot, const std::string& name)
{
    return slotText(slot) + ": " + fromStd(name);
}

Browser::Browser(PluginProcessor& p, Asker& asker) : processor(&p), ask(&asker) {}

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
        s.bank = processor->factoryBankVersion() != 0 ? "Factory" : "Init";
    }
    return s;
}

Menu Browser::programs(std::size_t subBank) const
{
    const auto b = processor->bank();
    const auto current = processor->currentProgram();
    Menu m;
    m.reserve(banks::perSubBank);
    const auto first = subBank * banks::perSubBank;
    for (std::size_t slot = first; slot < first + banks::perSubBank && slot < b.presets.size(); ++slot)
    {
        auto e = ticked(programTitle(slot, b.presets[slot].meta.name), slot == current,
                        [this, slot] { (void)processor->selectProgram(slot); });
        e.right = fromStd(b.presets[slot].meta.category);
        m.push_back(std::move(e));
    }
    return m;
}

Menu Browser::presetMenu()
{
    auto* self = this;
    Menu m;
    m.push_back(action("Load...",
                       [self]
                       {
                           self->ask->openFiles("Load presets into this slot and the next",
                                                "*" + fromStd(presets::extension), true,
                                                [self](const juce::Array<juce::File>& files)
                                                {
                                                    if (!files.isEmpty())
                                                    {
                                                        self->loadFiles(files);
                                                    }
                                                });
                       }));
    m.push_back(action(
        "Save As...",
        [self]
        {
            const auto name = self->processor->programName(self->processor->currentProgram());
            const auto suggested =
                banks::presetsFolder(self->processor->settingsStore()).getChildFile(fromStd(presets::fileName(name)));
            self->ask->saveFile("Save the preset", "*" + fromStd(presets::extension), suggested,
                                [self](const juce::File& f)
                                {
                                    if (f != juce::File{})
                                    {
                                        self->last = savedNotice(self->savePresetFile(f), f.getFileName());
                                    }
                                });
        }));
    m.push_back(separator());
    m.push_back(action("Copy", [self] { self->processor->copyPreset(); }));
    m.push_back(action("Paste",
                       [self]
                       {
                           if (!self->processor->pastePreset())
                           {
                               self->last =
                                   Notice{.text = "Nothing pasted: the clipboard holds no preset", .warning = true};
                           }
                       }));
    m.push_back(action("Insert",
                       [self]
                       {
                           if (!self->processor->insertPreset())
                           {
                               self->last =
                                   Notice{.text = "Nothing inserted: the clipboard holds no preset", .warning = true};
                           }
                       }));
    m.push_back(action("Delete", [self] { self->processor->deletePreset(); }));
    m.push_back(separator());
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

Menu Browser::bankMenu()
{
    auto* self = this;
    const auto& store = processor->settingsStore();
    Menu m;
    m.push_back(action("Load...",
                       [self]
                       {
                           self->ask->openFiles("Load a bank", "*" + fromStd(banks::extension), false,
                                                [self](const juce::Array<juce::File>& files)
                                                {
                                                    if (!files.isEmpty())
                                                    {
                                                        self->loadBankFile(files.getFirst());
                                                    }
                                                });
                       }));
    m.push_back(action(
        "Save As...",
        [self]
        {
            const auto name = self->read().bank;
            const auto suggested =
                banks::banksFolder(self->processor->settingsStore()).getChildFile(name + fromStd(banks::extension));
            self->ask->saveFile("Save the bank", "*" + fromStd(banks::extension), suggested,
                                [self](const juce::File& f)
                                {
                                    if (f != juce::File{})
                                    {
                                        self->last = savedNotice(self->processor->saveBank(f), f.getFileName());
                                    }
                                });
        }));
    m.push_back(separator());
    const auto files = processor->bankFiles();
    const auto current = processor->bankFile();
    if (files.empty())
    {
        m.push_back(inactive("(no banks in the folder)"));
    }
    for (const auto& f : files)
    {
        m.push_back(ticked(f.getFileNameWithoutExtension(), f == current, [self, f] { self->loadBankFile(f); }));
    }
    m.push_back(separator());
    // Stage 2: PluginProcessor::loadFactoryBank(); the prototype has no way
    // to open the factory bank once another is loaded.
    auto factory = inactive("Factory");
    factory.ticked = processor->factoryBankVersion() != 0;
    m.push_back(std::move(factory));
    m.push_back(separator());
    const auto defaultPath = fromStd(store.defaultBank());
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
                                                           const auto n = self->exportPresets(folder);
                                                           self->last = Notice{
                                                               .text = "Exported " + juce::String(static_cast<int>(n)) +
                                                                       " presets to " + folder.getFileName(),
                                                               .warning = false,
                                                           };
                                                       }
                                                   });
                       }));
    m.push_back(action("Import Presets...",
                       [self]
                       {
                           self->ask->chooseFolder("Import a folder of presets into this slot and the next",
                                                   banks::presetsFolder(self->processor->settingsStore()),
                                                   [self](const juce::File& folder)
                                                   {
                                                       if (folder != juce::File{})
                                                       {
                                                           self->importPresets(folder);
                                                       }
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
    return fromStd(processor->programName(processor->currentProgram()));
}

bool Browser::wants(const juce::StringArray& files)
{
    return std::ranges::any_of(files,
                               [](const juce::String& f)
                               {
                                   return f.endsWithIgnoreCase(fromStd(presets::extension)) ||
                                          f.endsWithIgnoreCase(fromStd(banks::extension));
                               });
}

void Browser::drop(const juce::StringArray& files)
{
    juce::Array<juce::File> presetFiles;
    std::optional<juce::File> bankFile;
    for (const auto& f : files)
    {
        if (f.endsWithIgnoreCase(fromStd(banks::extension)))
        {
            if (!bankFile.has_value())
            {
                bankFile = juce::File(f);
            }
        }
        else if (f.endsWithIgnoreCase(fromStd(presets::extension)))
        {
            presetFiles.add(juce::File(f));
        }
    }
    if (bankFile.has_value())
    {
        loadBankFile(bankFile.value());
        if (!presetFiles.isEmpty() && last.has_value())
        {
            auto n = last.value();
            n.text << "; the presets dropped with it were not loaded";
            n.warning = true;
            last = n;
        }
        return;
    }
    std::ranges::sort(
        presetFiles, [](const juce::File& a, const juce::File& b)
        { return anoesis::interop::naturalLess(a.getFileName().toStdString(), b.getFileName().toStdString()); });
    if (!presetFiles.isEmpty())
    {
        loadFiles(presetFiles);
    }
}

bool Browser::savePresetFile(const juce::File& file)
{
    const auto m = meta(processor->currentProgram());
    const auto text = processor->savePreset(m);
    return anoesis::interop::replaceFileAtomically(file, {text.data(), text.size()});
}

std::size_t Browser::exportPresets(const juce::File& folder)
{
    if (!folder.isDirectory() && !folder.createDirectory())
    {
        return 0;
    }
    const auto b = processor->bank();
    const auto init = anoesis::interop::initPreset(presets::layout());
    std::size_t written = 0;
    for (std::size_t slot = 0; slot < b.presets.size(); ++slot)
    {
        const auto& p = b.presets[slot];
        const bool isInit =
            p.meta.name == init.meta.name && p.patch.rows == init.patch.rows && p.patch.cells == init.patch.cells;
        if (isInit)
        {
            continue;
        }
        const auto name = slotText(slot).paddedLeft('0', 3) + " " + fromStd(presets::fileName(p.meta.name));
        const auto text = anoesis::interop::encodePreset(presets::layout(), p);
        if (anoesis::interop::replaceFileAtomically(folder.getChildFile(name), {text.data(), text.size()}))
        {
            ++written;
        }
    }
    return written;
}

void Browser::importPresets(const juce::File& folder)
{
    auto files = folder.findChildFiles(juce::File::findFiles, false, "*" + fromStd(presets::extension));
    std::ranges::sort(
        files, [](const juce::File& a, const juce::File& b)
        { return anoesis::interop::naturalLess(a.getFileName().toStdString(), b.getFileName().toStdString()); });
    if (files.isEmpty())
    {
        last = Notice{.text = "No presets in " + folder.getFileName(), .warning = true};
        return;
    }
    loadFiles(files);
}

anoesis::interop::PresetMetadata Browser::meta(std::size_t slot) const
{
    const auto b = processor->bank();
    return slot < b.presets.size() ? b.presets[slot].meta : anoesis::interop::PresetMetadata{};
}

std::vector<anoesis::interop::PresetMetadata> Browser::metas(std::size_t first, std::size_t count) const
{
    // One copy of the bank, not one per slot.
    const auto b = processor->bank();
    std::vector<anoesis::interop::PresetMetadata> out;
    out.reserve(count);
    for (std::size_t slot = first; slot < first + count && slot < b.presets.size(); ++slot)
    {
        out.push_back(b.presets[slot].meta);
    }
    return out;
}

void Browser::loadBankFile(const juce::File& file)
{
    last = browser_candidates::bankNotice(processor->loadBank(file), file.getFileNameWithoutExtension());
}

void Browser::loadFiles(const juce::Array<juce::File>& files)
{
    const auto first = processor->currentProgram();
    const std::vector<juce::File> list(files.begin(), files.end());
    // One file: its own report too (stage 2: FilesLoad keeps each file's
    // report, and which file was refused).
    std::optional<anoesis::interop::PresetLoad> one;
    if (list.size() == 1)
    {
        juce::MemoryBlock bytes;
        if (list.front().loadFileAsData(bytes))
        {
            one = anoesis::interop::decodePreset(
                presets::layout(), {static_cast<const char*>(bytes.getData()), bytes.getSize()}, presets::migrations());
        }
    }
    const auto r = processor->loadPresetFiles(list);
    if (one.has_value() && r.loaded == 1)
    {
        last = presetNotice(one.value(), list.front().getFileName(), first);
        return;
    }
    if (one.has_value() && !r.refused.empty())
    {
        last = presetNotice(r.refused.front(), list.front().getFileName(), first);
        return;
    }
    last = filesNotice(r, first, list.size());
}

// ---------------------------------------------------------------------------
// The control, part and panel menus

std::vector<std::string> lockPanels()
{
    std::vector<std::string> out;
    for (const auto& g : lockLayout().groups)
    {
        if (g.name.starts_with(locking::panelPrefix))
        {
            out.push_back(g.name.substr(locking::panelPrefix.size()));
        }
    }
    return out;
}

std::string panelOfRow(std::size_t row)
{
    return panelOf(parameterTable().rows[row].id);
}

juce::String targetText(std::int32_t target)
{
    if (target >= 0 && std::cmp_less(target, parameterTable().rows.size()))
    {
        return fromStd(parameterTable().rows[static_cast<std::size_t>(target)].name);
    }
    switch (static_cast<midi::Target>(target))
    {
    case midi::Target::bend:
        return "the pitch bend";
    case midi::Target::program:
        return "the program";
    case midi::Target::bank:
        return "the sub-bank";
    case midi::Target::programNext:
        return "the next program";
    case midi::Target::programPrevious:
        return "the previous program";
    case midi::Target::none:
        break;
    }
    return "nothing";
}

ControlMenus::ControlMenus(PluginProcessor& p) : processor(&p)
{
    before.fill(anoesis::interop::CcMap::none);
}

std::int32_t ControlMenus::armed() const noexcept
{
    return processor->settingsStore().midiMap().armedTarget();
}

void ControlMenus::cancelLearn()
{
    processor->settingsStore().midiMap().disarm();
}

void ControlMenus::arm(std::int32_t target)
{
    auto& map = processor->settingsStore().midiMap();
    for (int cc = 0; cc < anoesis::interop::CcMap::ccCount; ++cc)
    {
        before.at(static_cast<std::size_t>(cc)) = map.target(cc);
    }
    watched = target;
    map.arm(target);
}

std::optional<Notice> ControlMenus::poll()
{
    if (watched == anoesis::interop::CcMap::none)
    {
        return std::nullopt;
    }
    const auto& map = processor->settingsStore().midiMap();
    if (map.armedTarget() == watched)
    {
        return std::nullopt;
    }
    const auto target = std::exchange(watched, anoesis::interop::CcMap::none);
    const int cc = map.ccOf(target);
    if (cc < 0 || before.at(static_cast<std::size_t>(cc)) == target)
    {
        return std::nullopt; // cancelled, or another target armed
    }
    const auto taken = before.at(static_cast<std::size_t>(cc));
    Notice n{.text = "CC " + juce::String(cc) + " now moves " + targetText(target), .warning = false};
    if (taken != anoesis::interop::CcMap::none)
    {
        bool wasDefault = false;
        for (const auto& d : midi::defaultCcs())
        {
            wasDefault = wasDefault || (d.cc == cc && taken >= 0 &&
                                        parameterTable().rows[static_cast<std::size_t>(taken)].id == d.id);
        }
        n.text << "; " << targetText(taken) << " no longer follows it";
        if (wasDefault)
        {
            n.text << " (its default CC)";
        }
        n.warning = true;
    }
    return n;
}

Menu ControlMenus::learnEntries(std::int32_t target)
{
    auto& store = processor->settingsStore();
    const auto& map = store.midiMap();
    const bool special = target < 0;
    const bool on = special ? store.respondsToProgramChanges() : store.respondsToCcs();
    Menu m;
    if (map.armedTarget() == target)
    {
        m.push_back(action("Cancel Learn", [this] { cancelLearn(); }));
    }
    else if (!on)
    {
        m.push_back(inactive(special ? "MIDI Learn (program changes are off)" : "MIDI Learn (CCs are off)"));
    }
    else
    {
        m.push_back(action("MIDI Learn", [this, target] { arm(target); }));
    }
    const int cc = map.ccOf(target);
    if (cc >= 0)
    {
        m.push_back(action("Forget CC " + juce::String(cc),
                           [this, target] { (void)processor->settingsStore().forget(target); }));
    }
    return m;
}

void ControlMenus::setRowLock(std::size_t row, bool on)
{
    auto l = processor->locks();
    l.setRow(row, on);
    processor->setLocks(l);
}

void ControlMenus::setCellLock(std::size_t cell, bool on)
{
    auto l = processor->locks();
    l.setCell(cell, on);
    processor->setLocks(l);
}

void ControlMenus::setGroupLock(const std::string& group, bool on)
{
    auto l = processor->locks();
    (void)l.setGroup(group, on);
    processor->setLocks(l);
}

Menu ControlMenus::row(std::size_t row)
{
    const auto locks = processor->locks();
    Menu m;
    m.push_back(heading(fromStd(parameterTable().rows[row].name)));
    if (locks.ownRow(row))
    {
        m.push_back(action("Unlock", [this, row] { setRowLock(row, false); }));
    }
    else if (const auto groups = lockingGroups(locks, row, false); !groups.empty())
    {
        m.push_back(inactive("Locked with " + groupTitle(groups.front())));
    }
    else
    {
        m.push_back(action("Lock", [this, row] { setRowLock(row, true); }));
    }
    m.push_back(separator());
    for (auto& e : learnEntries(static_cast<std::int32_t>(row)))
    {
        m.push_back(std::move(e));
    }
    return m;
}

Menu ControlMenus::cell(std::size_t cell)
{
    const auto locks = processor->locks();
    Menu m;
    m.push_back(heading(fromStd(cellName(cell))));
    if (locks.ownCell(cell))
    {
        m.push_back(action("Unlock", [this, cell] { setCellLock(cell, false); }));
    }
    else if (const auto groups = lockingGroups(locks, cell, true); !groups.empty())
    {
        m.push_back(inactive("Locked with " + groupTitle(groups.front())));
    }
    else
    {
        m.push_back(action("Lock", [this, cell] { setCellLock(cell, true); }));
    }
    return m;
}

Menu ControlMenus::part()
{
    const auto locks = processor->locks();
    Menu m;
    for (const auto& [group, text] : {
             std::pair{std::string(locking::partA), juce::String("Part A")},
             std::pair{std::string(locking::partB), juce::String("Part B")},
         })
    {
        const auto g = groupIndex(group);
        const bool on = g.has_value() && locks.group(g.value());
        m.push_back(ticked("Lock " + text, on, [this, owned = std::string(group), on] { setGroupLock(owned, !on); }));
    }
    m.push_back(separator());
    m.push_back(action("Copy to Part A", [this] { processor->copyToPart(Part::a); }));
    m.push_back(action("Copy to Part B", [this] { processor->copyToPart(Part::b); }));
    return m;
}

Menu ControlMenus::panel(const std::string& name)
{
    Menu m;
    m.push_back(heading(panelTitle(name)));
    for (const auto p : actions::panels)
    {
        if (actions::panelName(p) == name)
        {
            m.push_back(action("Copy", [this, p] { processor->copyPanel(p); }));
            m.push_back(action("Paste", [this, p] { (void)processor->pastePanel(p); }));
            m.push_back(action("Init", [this, p] { processor->initPanel(p); }));
            m.push_back(separator());
        }
    }
    for (const auto& twinSet : actions::twins)
    {
        if (std::ranges::find(twinSet, name) == twinSet.end())
        {
            continue;
        }
        Menu to;
        for (const auto other : twinSet)
        {
            if (!other.empty() && other != name)
            {
                const auto target = std::string(other);
                to.push_back(action(panelTitle(target), [this, source = std::string(name), dest = std::string(target)]
                                    { (void)processor->copyTo(source, dest); }));
            }
        }
        m.push_back(submenu("Copy To", std::move(to)));
        m.push_back(separator());
    }
    const auto group = std::string(locking::panelPrefix) + name;
    const auto g = groupIndex(group);
    const bool on = g.has_value() && processor->locks().group(g.value());
    m.push_back(action(on ? "Unlock Panel" : "Lock Panel",
                       [this, owned = std::string(group), on] { setGroupLock(owned, !on); }));
    return m;
}

Menu ControlMenus::learnable(midi::Target target)
{
    Menu m;
    const auto text = targetText(midi::targetNumber(target)).fromFirstOccurrenceOf("the ", false, false);
    m.push_back(heading(text.substring(0, 1).toUpperCase() + text.substring(1)));
    for (auto& e : learnEntries(midi::targetNumber(target)))
    {
        m.push_back(std::move(e));
    }
    return m;
}

Menu ControlMenus::locksMenu()
{
    Menu m = part();
    m.resize(2); // the two parts' locks, not Copy to Part
    m.push_back(separator());
    m.push_back(action("Unlock All",
                       [this]
                       {
                           auto l = processor->locks();
                           l.clear();
                           processor->setLocks(l);
                       }));
    m.push_back(action("Save Locks as Default", [this] { (void)processor->saveLocksAsDefault(); }));
    return m;
}

Menu ControlMenus::midiMenu()
{
    auto& store = processor->settingsStore();
    auto* s = &store;
    Menu m;
    m.push_back(
        ticked("Respond to CCs", store.respondsToCcs(), [s] { (void)s->setRespondToCcs(!s->respondsToCcs()); }));
    m.push_back(ticked("Pick Up Knobs", store.picksUp(), [s] { (void)s->setPickup(!s->picksUp()); }));
    m.push_back(ticked("Program Changes", store.respondsToProgramChanges(),
                       [s] { (void)s->setProgramChanges(!s->respondsToProgramChanges()); }));
    m.push_back(
        ticked("Bank Select (CC 0)", store.readsBankSelect(), [s] { (void)s->setBankSelect(!s->readsBankSelect()); }));
    m.push_back(separator());
    m.push_back(action("Reset Learned CCs to Defaults", [s] { (void)s->resetMidiMap(); }));
    return m;
}

// ---------------------------------------------------------------------------
// The settings

float SettingsTable::value(std::size_t i) const noexcept
{
    const auto s = processor->settings();
    const auto& store = processor->settingsStore();
    switch (static_cast<Setting>(i))
    {
    case Setting::tuning:
        return std::clamp((s.masterTuneHz - tuneLow) / (tuneHigh - tuneLow), 0.0f, 1.0f);
    case Setting::drift:
        return std::clamp(s.driftCents / driftHigh, 0.0f, 1.0f);
    case Setting::realtime:
        return pending.value_or(static_cast<float>(factorIndex(s.realtime)) / 4.0f);
    case Setting::render:
        return pending.value_or(static_cast<float>(factorIndex(s.render)) / 4.0f);
    case Setting::respondToCcs:
        return store.respondsToCcs() ? 1.0f : 0.0f;
    case Setting::pickup:
        return store.picksUp() ? 1.0f : 0.0f;
    case Setting::programChanges:
        return store.respondsToProgramChanges() ? 1.0f : 0.0f;
    case Setting::bankSelect:
        return store.readsBankSelect() ? 1.0f : 0.0f;
    case Setting::cutoffInHz:
        try
        {
            return processor->cutoffInHz() ? 1.0f : 0.0f;
        }
        catch (...)
        {
            return 0.0f;
        }
    }
    return 0.0f;
}

float SettingsTable::defaultValue(std::size_t i) const noexcept
{
    const InstanceSettings d;
    switch (static_cast<Setting>(i))
    {
    case Setting::tuning:
        return (d.masterTuneHz - tuneLow) / (tuneHigh - tuneLow);
    case Setting::drift:
        return d.driftCents / driftHigh;
    case Setting::realtime:
        return static_cast<float>(factorIndex(d.realtime)) / 4.0f;
    case Setting::render:
        return static_cast<float>(factorIndex(d.render)) / 4.0f;
    case Setting::respondToCcs:
    case Setting::programChanges:
    case Setting::bankSelect:
        return 1.0f;
    case Setting::pickup:
    case Setting::cutoffInHz:
        return 0.0f;
    }
    return 0.0f;
}

int SettingsTable::steps(std::size_t i) const noexcept
{
    switch (static_cast<Setting>(i))
    {
    case Setting::tuning:
    case Setting::drift:
        return 0;
    case Setting::realtime:
    case Setting::render:
        return static_cast<int>(factors.size());
    case Setting::respondToCcs:
    case Setting::pickup:
    case Setting::programChanges:
    case Setting::bankSelect:
    case Setting::cutoffInHz:
        return 2;
    }
    return 0;
}

juce::String SettingsTable::text(std::size_t i, float value) const
{
    switch (static_cast<Setting>(i))
    {
    case Setting::tuning:
        return juce::String(tuneLow + (value * (tuneHigh - tuneLow)), 1) + " Hz";
    case Setting::drift:
        return juce::String(value * driftHigh, 2) + " cents";
    case Setting::realtime:
    case Setting::render:
        return factorText(factors.at(static_cast<std::size_t>(std::lround(value * 4.0f))));
    case Setting::respondToCcs:
    case Setting::pickup:
    case Setting::programChanges:
    case Setting::bankSelect:
    case Setting::cutoffInHz:
        return value >= 0.5f ? "On" : "Off";
    }
    return {};
}

juce::String SettingsTable::name(std::size_t i) const
{
    static const std::array<juce::String, settingCount> names{
        "Master Tuning", "Oscillator Drift", "Real-Time Oversampling", "Render Oversampling", "Respond to CCs",
        "Pick Up Knobs", "Program Changes",  "Bank Select (CC 0)",     "Cutoff in Hz",
    };
    return names.at(i);
}

std::optional<float> SettingsTable::parse(std::size_t i, const juce::String& text) const
{
    const auto v = text.getFloatValue();
    switch (static_cast<Setting>(i))
    {
    case Setting::tuning:
        return std::clamp((v - tuneLow) / (tuneHigh - tuneLow), 0.0f, 1.0f);
    case Setting::drift:
        return std::clamp(v / driftHigh, 0.0f, 1.0f);
    case Setting::realtime:
    case Setting::render:
    case Setting::respondToCcs:
    case Setting::pickup:
    case Setting::programChanges:
    case Setting::bankSelect:
    case Setting::cutoffInHz:
        return std::nullopt;
    }
    return std::nullopt;
}

void SettingsTable::begin(std::size_t /*i*/)
{
    pending.reset();
}

void SettingsTable::set(std::size_t i, float value)
{
    const auto s = static_cast<Setting>(i);
    if (s == Setting::realtime || s == Setting::render)
    {
        pending = value;
        return;
    }
    apply(i, value);
}

void SettingsTable::end(std::size_t i)
{
    if (pending.has_value())
    {
        const auto v = pending.value();
        pending.reset();
        apply(i, v);
    }
}

void SettingsTable::apply(std::size_t i, float value)
{
    auto s = processor->settings();
    auto& store = processor->settingsStore();
    const bool on = value >= 0.5f;
    const auto factor = factors.at(static_cast<std::size_t>(std::clamp(std::lround(value * 4.0f), 0L, 4L)));
    switch (static_cast<Setting>(i))
    {
    case Setting::tuning:
        s.masterTuneHz = tuneLow + (value * (tuneHigh - tuneLow));
        processor->setSettings(s);
        break;
    case Setting::drift:
        s.driftCents = value * driftHigh;
        processor->setSettings(s);
        break;
    case Setting::realtime:
        if (s.realtime != factor)
        {
            s.realtime = factor;
            ++factorChanges;
            processor->setSettings(s);
        }
        break;
    case Setting::render:
        if (s.render != factor)
        {
            s.render = factor;
            ++factorChanges;
            processor->setSettings(s);
        }
        break;
    case Setting::respondToCcs:
        (void)store.setRespondToCcs(on);
        break;
    case Setting::pickup:
        (void)store.setPickup(on);
        break;
    case Setting::programChanges:
        (void)store.setProgramChanges(on);
        break;
    case Setting::bankSelect:
        (void)store.setBankSelect(on);
        break;
    case Setting::cutoffInHz:
        (void)processor->setCutoffInHz(on);
        break;
    }
}

Menu filesMenu(const PluginProcessor& p, Asker& asker)
{
    const auto* const proc = &p;
    auto* a = &asker;
    const auto folder = banks::contentFolder(p.settingsStore());
    Menu m;
    m.push_back(heading("Content Folder: " + folder.getFileName()));
    m.push_back(action("Choose...",
                       [proc, a, folder]
                       {
                           a->chooseFolder("Choose the folder for banks and presets", folder,
                                           [proc](const juce::File& f)
                                           {
                                               if (f != juce::File{})
                                               {
                                                   (void)proc->settingsStore().setContentFolder(
                                                       f.getFullPathName().toStdString());
                                               }
                                           });
                       }));
    m.push_back(ticked("Default (Documents)", p.settingsStore().contentFolder().empty(),
                       [proc] { (void)proc->settingsStore().setContentFolder({}); }));
    m.push_back(separator());
    const auto defaultBank = fromStd(p.settingsStore().defaultBank());
    m.push_back(
        heading("Default Bank: " + (defaultBank.isEmpty() ? juce::String("Factory")
                                                          : juce::File(defaultBank).getFileNameWithoutExtension())));
    m.push_back(action("Set the Current Bank",
                       [proc]
                       {
                           const auto f = proc->bankFile();
                           (void)proc->settingsStore().setDefaultBank(
                               f == juce::File{} ? std::string{} : f.getFullPathName().toStdString());
                       }));
    m.push_back(ticked("Factory", defaultBank.isEmpty(), [proc] { (void)proc->settingsStore().setDefaultBank({}); }));
    return m;
}

Menu settingsMenu(PluginProcessor& p, Asker& asker)
{
    auto* proc = &p;
    const auto s = p.settings();
    Menu tuning;
    for (const float hz : {415.0f, 430.0f, 432.0f, 435.0f, 440.0f, 442.0f, 443.0f, 444.0f, 446.0f})
    {
        tuning.push_back(ticked(juce::String(hz, 0) + " Hz", juce::exactlyEqual(s.masterTuneHz, hz),
                                [proc, hz]
                                {
                                    auto t = proc->settings();
                                    t.masterTuneHz = hz;
                                    proc->setSettings(t);
                                }));
    }
    Menu drift;
    for (const auto& [cents, text] : {
             std::pair{0.0f, juce::String("Off")},
             std::pair{0.5f, juce::String("0.5 cents")},
             std::pair{1.5f, juce::String("1.5 cents (default)")},
             std::pair{3.0f, juce::String("3 cents")},
             std::pair{6.0f, juce::String("6 cents")},
             std::pair{10.0f, juce::String("10 cents")},
         })
    {
        drift.push_back(ticked(text, juce::exactlyEqual(s.driftCents, cents),
                               [proc, c = cents]
                               {
                                   auto t = proc->settings();
                                   t.driftCents = c;
                                   proc->setSettings(t);
                               }));
    }
    Menu realtime;
    Menu render;
    for (const auto f : factors)
    {
        realtime.push_back(ticked(factorText(f), s.realtime == f,
                                  [proc, f]
                                  {
                                      auto t = proc->settings();
                                      t.realtime = f;
                                      proc->setSettings(t);
                                  }));
        render.push_back(ticked(factorText(f), s.render == f,
                                [proc, f]
                                {
                                    auto t = proc->settings();
                                    t.render = f;
                                    proc->setSettings(t);
                                }));
    }
    Menu m;
    m.push_back(heading("This Instance"));
    m.push_back(submenu("Master Tuning", std::move(tuning)));
    m.push_back(submenu("Oscillator Drift", std::move(drift)));
    m.push_back(submenu("Real-Time Oversampling", std::move(realtime)));
    m.push_back(submenu("Render Oversampling", std::move(render)));
    m.push_back(action("Save as Default", [proc] { (void)proc->saveSettingsAsDefault(); }));
    m.push_back(separator());
    m.push_back(heading("Every Instance"));
    ControlMenus c(p);
    m.push_back(submenu("MIDI", c.midiMenu()));
    m.push_back(submenu("Files", filesMenu(p, asker)));
    m.push_back(ticked("Cutoff in Hz", p.cutoffInHz(), [proc] { (void)proc->setCutoffInHz(!proc->cutoffInHz()); }));
    return m;
}

Menu mainMenu(Browser& browser, ControlMenus& controls, PluginProcessor& p, Asker& asker, SettingsForm form,
              const std::function<void()>& openSettings)
{
    auto* proc = &p;
    Menu m;
    m.push_back(submenu("Preset", browser.presetMenu()));
    m.push_back(submenu("Bank", browser.bankMenu()));
    m.push_back(separator());
    m.push_back(submenu("Locks", controls.locksMenu()));
    m.push_back(separator());
    Menu size;
    for (const auto step : editorScales().steps)
    {
        size.push_back(ticked(anoesis::gui::scaleText(step), juce::exactlyEqual(p.editorScale(), step),
                              [proc, step] { proc->setEditorScale(step); }));
    }
    size.push_back(separator());
    size.push_back(action("Set as Default", [proc] { (void)proc->saveScaleAsDefault(); }));
    m.push_back(submenu("Size", std::move(size)));
    m.push_back(ticked("Show Keyboard", p.keyboardShown(), [proc] { proc->showKeyboard(!proc->keyboardShown()); }));
    m.push_back(separator());
    if (form == SettingsForm::page)
    {
        m.push_back(action("Settings...", openSettings));
    }
    else
    {
        m.push_back(submenu("Settings", settingsMenu(p, asker)));
    }
    return m;
}

// ---------------------------------------------------------------------------
// Where the views sit

juce::Rectangle<int> stripArea()
{
    const auto& l = layout::editorLayout();
    const auto* sync = layout::find(l, "tempo.sync");
    const int x = sync != nullptr ? sync->bounds.getRight() + 6 : 342;
    return {x, 6, l.size.x - 6 - x, 32};
}

juce::Rectangle<int> pageArea()
{
    const auto& l = layout::editorLayout();
    return {6, 44, l.size.x - 12, l.size.y - 44 - l.keysHeight - 6};
}

// ---------------------------------------------------------------------------
// The browser strip

BrowserStrip::BrowserStrip(Browser& b, const anoesis::gui::Theme& theme, BrowserForm form)
    : browser(&b), look(&theme), shape(form), shown(b.read())
{
    setSize(stripArea().getWidth(), stripArea().getHeight());
}

bool BrowserStrip::update()
{
    const auto s = browser->read();
    const bool changed =
        s.slot != shown.slot || s.title != shown.title || s.edited != shown.edited || s.bank != shown.bank;
    shown = s;
    if (changed)
    {
        repaint();
    }
    return changed;
}

void BrowserStrip::resized()
{
    parts.clear();
    const int h = getHeight();
    const int y = (h - 24) / 2;
    int x = 0;
    parts.emplace_back(Part::previous, juce::Rectangle<int>{x, y, 22, 24});
    x += 24;
    parts.emplace_back(Part::next, juce::Rectangle<int>{x, y, 22, 24});
    x += 28;
    parts.emplace_back(Part::dot, juce::Rectangle<int>{x, y, 14, 24});
    x += 14;
    parts.emplace_back(Part::name, juce::Rectangle<int>{x, y, 300, 24});
    x += 306;
    if (shape == BrowserForm::line)
    {
        for (const auto p : {Part::subBank1, Part::subBank2, Part::subBank3, Part::subBank4})
        {
            parts.emplace_back(p, juce::Rectangle<int>{x, y, 22, 24});
            x += 24;
        }
    }
    else
    {
        parts.emplace_back(Part::browse, juce::Rectangle<int>{x, y, 70, 24});
        x += 72;
    }
    x += 6;
    const int menuW = 56;
    parts.emplace_back(Part::notice, juce::Rectangle<int>{x, y, getWidth() - menuW - 6 - x, 24});
    parts.emplace_back(Part::menu, juce::Rectangle<int>{getWidth() - menuW, y, menuW, 24});
}

juce::Rectangle<int> BrowserStrip::area(Part p) const
{
    for (const auto& [part, r] : parts)
    {
        if (part == p)
        {
            return r;
        }
    }
    return {};
}

bool BrowserStrip::has(Part p) const
{
    return !area(p).isEmpty();
}

std::optional<BrowserStrip::Part> BrowserStrip::hit(juce::Point<int> at) const
{
    for (const auto& [part, r] : parts)
    {
        if (r.contains(at))
        {
            return part;
        }
    }
    return std::nullopt;
}

void BrowserStrip::paint(juce::Graphics& g)
{
    const auto& t = *look;
    const auto frame = [&](juce::Rectangle<int> r, bool lit)
    {
        g.setColour(lit ? t.colour.accent : t.colour.panel);
        g.fillRect(r);
        g.setColour(t.colour.panelEdge);
        g.drawRect(r, 1);
    };
    const auto label = [&](juce::Rectangle<int> r, const juce::String& text, bool lit)
    {
        g.setColour(lit ? t.colour.onAccent : t.colour.label);
        g.setFont(t.captionFont());
        g.drawText(text, r, juce::Justification::centred);
    };
    // The arrows.
    for (const auto p : {Part::previous, Part::next})
    {
        const auto r = area(p);
        frame(r, false);
        juce::Path tri;
        const auto c = r.toFloat().getCentre();
        const float d = p == Part::previous ? -1.0f : 1.0f;
        tri.addTriangle(c.x - (3.5f * d), c.y - 5.0f, c.x - (3.5f * d), c.y + 5.0f, c.x + (4.0f * d), c.y);
        g.setColour(t.colour.label);
        g.fillPath(tri);
    }
    // The name: the LCD's colours, the rename dot at its left.
    const auto nameBox = area(Part::dot).getUnion(area(Part::name));
    g.setColour(t.colour.lcdBack);
    g.fillRect(nameBox);
    g.setColour(t.colour.panelEdge);
    g.drawRect(nameBox, 1);
    const auto dot = area(Part::dot).toFloat();
    g.setColour(t.colour.lcdDim);
    g.fillEllipse(juce::Rectangle<float>{5.0f, 5.0f}.withCentre({dot.getCentreX() + 2.0f, dot.getCentreY()}));
    auto nameArea = area(Part::name).reduced(4, 0);
    g.setFont(t.lcdFont());
    if (shown.edited)
    {
        g.setColour(t.colour.accent);
        g.drawText("edited", nameArea.removeFromRight(46), juce::Justification::centredRight);
    }
    g.setColour(t.colour.lcdText);
    g.drawFittedText(shown.title, nameArea, juce::Justification::centredLeft, 1, 0.9f);
    // The sub-bank buttons, or Browse.
    if (shape == BrowserForm::line)
    {
        int i = 0;
        for (const auto p : {Part::subBank1, Part::subBank2, Part::subBank3, Part::subBank4})
        {
            const bool lit = std::cmp_equal(shown.subBank, i);
            frame(area(p), lit);
            label(area(p), juce::String(i + 1), lit);
            ++i;
        }
    }
    else
    {
        frame(area(Part::browse), false);
        label(area(Part::browse), "Browse", false);
    }
    // The display line's room: a notice, else the touched control.
    const auto n = area(Part::notice);
    g.setColour(t.colour.lcdBack);
    g.fillRect(n);
    g.setColour(t.colour.panelEdge);
    g.drawRect(n, 1);
    const auto& notice = browser->notice();
    g.setFont(t.lcdFont());
    if (notice.has_value())
    {
        g.setColour(notice->warning ? t.colour.meterOver : t.colour.lcdText);
        g.drawFittedText((notice->warning ? juce::String("! ") : juce::String()) + notice->text, n.reduced(4, 0),
                         juce::Justification::centredLeft, 1, 0.8f);
    }
    else
    {
        g.setColour(t.colour.lcdDim);
        g.drawText("Filter A Cutoff", n.reduced(4, 0), juce::Justification::centredLeft);
        g.setColour(t.colour.lcdText);
        g.drawText("146.2 Hz", n.reduced(4, 0), juce::Justification::centredRight);
    }
    frame(area(Part::menu), false);
    label(area(Part::menu), "MENU", false);
}

void BrowserStrip::mouseDown(const juce::MouseEvent& e)
{
    menuPress = e.mods.isPopupMenu();
}

void BrowserStrip::mouseUp(const juce::MouseEvent& e)
{
    const auto p = hit(e.getPosition());
    if (!p.has_value())
    {
        return;
    }
    const auto r = area(p.value());
    if (std::exchange(menuPress, false))
    {
        if (menuFor && onMenu)
        {
            auto m = menuFor(p.value());
            if (!m.empty())
            {
                onMenu(std::move(m), r);
            }
        }
        return;
    }
    switch (p.value())
    {
    case Part::previous:
        browser->previous();
        break;
    case Part::next:
        browser->next();
        break;
    case Part::dot:
        if (onRename)
        {
            onRename();
        }
        break;
    case Part::name:
        if (onMenu)
        {
            onMenu(browser->programs(shown.subBank), r);
        }
        break;
    case Part::subBank1:
    case Part::subBank2:
    case Part::subBank3:
    case Part::subBank4:
        if (onMenu)
        {
            const auto sub = static_cast<std::size_t>(p.value()) - static_cast<std::size_t>(Part::subBank1);
            onMenu(browser->programs(sub), r);
        }
        break;
    case Part::browse:
        if (onBrowse)
        {
            onBrowse();
        }
        break;
    case Part::notice:
        browser->clearNotice();
        repaint();
        break;
    case Part::menu:
        if (onMenu && mainMenuFor)
        {
            onMenu(mainMenuFor(), r);
        }
        break;
    }
    (void)update();
}

// ---------------------------------------------------------------------------
// The rename box

RenameBox::RenameBox(Browser& b, bool discardOnFocusLoss) : browser(&b)
{
    setEditable(false, false, discardOnFocusLoss);
    onTextChange = [this]
    {
        (void)browser->rename(getText());
    };
}

void RenameBox::open()
{
    setText(browser->currentName(), juce::dontSendNotification);
    showEditor();
}

// ---------------------------------------------------------------------------
// The browser page

namespace
{

constexpr int pageTabH = 22;
constexpr int pageRowH = 14;
constexpr int pageRows = 32;
constexpr int pageButtonH = 24;

const std::array<juce::String, 11> pageButtons{
    "Load...", "Save As...", "Copy", "Paste", "Insert", "Delete", "Rename...", "Init", "Randomize", "Reset", "Close",
};

} // namespace

BrowserPage::BrowserPage(Browser& b, const anoesis::gui::Theme& theme) : browser(&b), look(&theme)
{
    setSize(pageArea().getWidth(), pageArea().getHeight());
    showSubBank(b.read().subBank);
}

void BrowserPage::showSubBank(std::size_t subBank)
{
    sub = std::min(subBank, banks::subBanks - 1);
    metas = browser->metas(sub * banks::perSubBank, banks::perSubBank);
    repaint();
}

juce::Rectangle<int> BrowserPage::tabArea(std::size_t subBank) const
{
    return {6 + (static_cast<int>(subBank) * 92), 4, 90, pageTabH};
}

juce::Rectangle<int> BrowserPage::cellArea(std::size_t slotInSubBank) const
{
    const int columnW = (getWidth() - 12) / 4;
    const int column = static_cast<int>(slotInSubBank) / pageRows;
    const int r = static_cast<int>(slotInSubBank) % pageRows;
    return {6 + (column * columnW), 4 + pageTabH + 6 + (r * pageRowH), columnW - 4, pageRowH};
}

juce::Rectangle<int> BrowserPage::buttonArea(const juce::String& text) const
{
    const int w = (getWidth() - 12) / static_cast<int>(pageButtons.size());
    for (std::size_t i = 0; i < pageButtons.size(); ++i)
    {
        if (pageButtons.at(i) == text)
        {
            return {6 + (static_cast<int>(i) * w), getHeight() - pageButtonH - 6, w - 4, pageButtonH};
        }
    }
    return {};
}

Menu BrowserPage::buttons() const
{
    const auto preset = browser->presetMenu();
    Menu m;
    for (const auto& text : pageButtons)
    {
        if (const auto* e = find(preset, {text}); e != nullptr)
        {
            m.push_back(*e);
        }
        else
        {
            m.push_back(action(text, [] {}));
        }
    }
    return m;
}

void BrowserPage::paint(juce::Graphics& g)
{
    const auto& t = *look;
    g.setColour(t.colour.panel);
    g.fillRect(getLocalBounds());
    g.setColour(t.colour.panelEdge);
    g.drawRect(getLocalBounds(), 1);
    g.setFont(t.captionFont());
    for (std::size_t s = 0; s < banks::subBanks; ++s)
    {
        auto r = tabArea(s);
        g.setColour(t.colour.label);
        g.drawText("Sub-bank " + juce::String(static_cast<int>(s + 1)), r, juce::Justification::centred);
        if (s == sub)
        {
            g.setColour(t.colour.accent);
            g.fillRect(r.removeFromBottom(2));
        }
    }
    const auto current = browser->read().slot;
    const auto first = sub * banks::perSubBank;
    for (std::size_t i = 0; i < metas.size(); ++i)
    {
        auto r = cellArea(i);
        const bool isCurrent = first + i == current;
        if (isCurrent)
        {
            g.setColour(t.colour.lcdSelect);
            g.fillRect(r);
        }
        const auto text = isCurrent ? t.colour.lcdSelectText : t.colour.value;
        g.setFont(t.valueFont());
        g.setColour(text);
        g.drawText(slotText(first + i), r.removeFromLeft(30), juce::Justification::centredRight);
        r.removeFromLeft(6);
        const int w = r.getWidth();
        g.drawFittedText(fromStd(metas[i].name), r.removeFromLeft((w * 50) / 100), juce::Justification::centredLeft, 1,
                         0.9f);
        g.setColour(isCurrent ? text : t.colour.label);
        g.drawFittedText(fromStd(metas[i].category), r.removeFromLeft((w * 25) / 100), juce::Justification::centredLeft,
                         1, 0.9f);
        g.drawFittedText(fromStd(metas[i].author), r, juce::Justification::centredLeft, 1, 0.9f);
    }
    for (const auto& text : pageButtons)
    {
        const auto r = buttonArea(text);
        g.setColour(t.colour.panelEdge);
        g.drawRect(r, 1);
        g.setColour(t.colour.label);
        g.drawText(text, r, juce::Justification::centred);
    }
}

void BrowserPage::mouseUp(const juce::MouseEvent& e)
{
    const auto at = e.getPosition();
    for (std::size_t s = 0; s < banks::subBanks; ++s)
    {
        if (tabArea(s).contains(at))
        {
            showSubBank(s);
            return;
        }
    }
    for (std::size_t i = 0; i < banks::perSubBank; ++i)
    {
        if (cellArea(i).contains(at))
        {
            (void)browser->select((sub * banks::perSubBank) + i);
            repaint();
            return;
        }
    }
    const auto m = buttons();
    for (const auto& text : pageButtons)
    {
        if (buttonArea(text).contains(at))
        {
            (void)choose(m, {text});
            if (text != "Close")
            {
                showSubBank(sub);
            }
            return;
        }
    }
}

// ---------------------------------------------------------------------------
// The settings page

namespace
{

const std::array<juce::String, 7> settingsButtons{
    "Save as Default", "Reset Learned CCs", "Choose Folder...", "Default Folder", "Set Current Bank", "Factory", "Done",
};

} // namespace

SettingsPage::SettingsPage(PluginProcessor& p, Asker& asker, const anoesis::gui::Theme& theme)
    : processor(&p), ask(&asker), look(&theme), settings(p)
{
    const anoesis::gui::Interaction interaction;
    for (std::size_t i = 0; i < settingCount; ++i)
    {
        const auto s = static_cast<Setting>(i);
        std::unique_ptr<anoesis::gui::Control> c;
        if (s == Setting::tuning || s == Setting::drift)
        {
            c = std::make_unique<anoesis::gui::Knob>(settings, i, theme, interaction);
        }
        else if (s == Setting::realtime || s == Setting::render)
        {
            c = std::make_unique<anoesis::gui::Stepper>(settings, i, theme, interaction);
        }
        else
        {
            c = std::make_unique<anoesis::gui::Toggle>(settings, i, theme, interaction);
        }
        addAndMakeVisible(*c);
        controls.push_back(std::move(c));
    }
    controls.at(static_cast<std::size_t>(Setting::tuning))->setCaption("Tuning");
    controls.at(static_cast<std::size_t>(Setting::drift))->setCaption("Drift");
    controls.at(static_cast<std::size_t>(Setting::realtime))->setCaption("Real Time");
    controls.at(static_cast<std::size_t>(Setting::render))->setCaption("Render");
    for (const auto& text : settingsButtons)
    {
        auto b = std::make_unique<juce::TextButton>(text);
        addAndMakeVisible(*b);
        buttons.push_back(std::move(b));
    }
    button("Save as Default")->onClick = [this]
    {
        (void)processor->saveSettingsAsDefault();
    };
    button("Reset Learned CCs")->onClick = [this]
    {
        (void)processor->settingsStore().resetMidiMap();
    };
    button("Choose Folder...")->onClick = [this]
    {
        ask->chooseFolder("Choose the folder for banks and presets", banks::contentFolder(processor->settingsStore()),
                          [this](const juce::File& f)
                          {
                              if (f != juce::File{})
                              {
                                  (void)processor->settingsStore().setContentFolder(f.getFullPathName().toStdString());
                                  repaint();
                              }
                          });
    };
    button("Default Folder")->onClick = [this]
    {
        (void)processor->settingsStore().setContentFolder({});
    };
    button("Set Current Bank")->onClick = [this]
    {
        const auto f = processor->bankFile();
        (void)processor->settingsStore().setDefaultBank(f == juce::File{} ? std::string{}
                                                                          : f.getFullPathName().toStdString());
    };
    button("Factory")->onClick = [this]
    {
        (void)processor->settingsStore().setDefaultBank({});
    };
    button("Done")->onClick = [this]
    {
        if (onDone)
        {
            onDone();
        }
    };
    setSize(pageArea().getWidth(), pageArea().getHeight());
    (void)update();
}

anoesis::gui::Control& SettingsPage::control(Setting s) const
{
    return *controls.at(static_cast<std::size_t>(s));
}

juce::TextButton* SettingsPage::button(const juce::String& text) const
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

bool SettingsPage::update()
{
    bool changed = false;
    for (auto& c : controls)
    {
        changed = c->update() || changed;
    }
    return changed;
}

void SettingsPage::resized()
{
    // Four columns: this instance, MIDI, files, display.
    const int colW = (getWidth() - 12) / 4;
    const auto column = [&](int i)
    {
        return juce::Rectangle<int>{6 + (i * colW), 34, colW - 12, getHeight() - 40};
    };
    auto c0 = column(0);
    auto knobs = c0.removeFromTop(64);
    control(Setting::tuning).setBounds(knobs.removeFromLeft(56));
    knobs.removeFromLeft(8);
    control(Setting::drift).setBounds(knobs.removeFromLeft(56));
    c0.removeFromTop(8);
    auto steppers = c0.removeFromTop(44);
    control(Setting::realtime).setBounds(steppers.removeFromLeft(70));
    steppers.removeFromLeft(8);
    control(Setting::render).setBounds(steppers.removeFromLeft(70));
    c0.removeFromTop(10);
    button("Save as Default")->setBounds(c0.removeFromTop(24).removeFromLeft(140));

    auto c1 = column(1);
    for (const auto s : {Setting::respondToCcs, Setting::pickup, Setting::programChanges, Setting::bankSelect})
    {
        control(s).setBounds(c1.removeFromTop(22).removeFromLeft(170));
        c1.removeFromTop(6);
    }
    c1.removeFromTop(6);
    button("Reset Learned CCs")->setBounds(c1.removeFromTop(24).removeFromLeft(160));

    auto c2 = column(2);
    c2.removeFromTop(18); // the folder's path
    auto row = c2.removeFromTop(24);
    button("Choose Folder...")->setBounds(row.removeFromLeft(120));
    row.removeFromLeft(6);
    button("Default Folder")->setBounds(row.removeFromLeft(110));
    c2.removeFromTop(30); // the default bank's name
    row = c2.removeFromTop(24);
    button("Set Current Bank")->setBounds(row.removeFromLeft(120));
    row.removeFromLeft(6);
    button("Factory")->setBounds(row.removeFromLeft(80));

    auto c3 = column(3);
    control(Setting::cutoffInHz).setBounds(c3.removeFromTop(22).removeFromLeft(150));
    button("Done")->setBounds(getWidth() - 96, getHeight() - 34, 84, 26);
}

void SettingsPage::paint(juce::Graphics& g)
{
    const auto& t = *look;
    g.setColour(t.colour.panel);
    g.fillRect(getLocalBounds());
    g.setColour(t.colour.panelEdge);
    g.drawRect(getLocalBounds(), 1);
    const int colW = (getWidth() - 12) / 4;
    g.setFont(t.headingFont());
    const std::array<juce::String, 4> titles{
        "This instance",
        "MIDI (every instance)",
        "Files (every instance)",
        "Display (every instance)",
    };
    for (int i = 0; i < 4; ++i)
    {
        g.setColour(t.colour.heading);
        g.drawText(t.caption(titles.at(static_cast<std::size_t>(i))), 6 + (i * colW), 8, colW - 12, 20,
                   juce::Justification::centredLeft);
        if (i > 0)
        {
            g.setColour(t.colour.panelEdge);
            g.drawVerticalLine(i * colW, 8.0f, static_cast<float>(getHeight() - 8));
        }
    }
    g.setFont(t.valueFont());
    g.setColour(t.colour.value);
    const auto folder = banks::contentFolder(processor->settingsStore());
    g.drawFittedText("Folder: " + folder.getFullPathName(), 6 + (2 * colW), 34, colW - 12, 16,
                     juce::Justification::centredLeft, 1, 0.8f);
    const auto def = fromStd(processor->settingsStore().defaultBank());
    g.drawFittedText("Default bank: " +
                         (def.isEmpty() ? juce::String("Factory") : juce::File(def).getFileNameWithoutExtension()),
                     6 + (2 * colW), 34 + 18 + 24 + 10, colW - 12, 16, juce::Justification::centredLeft, 1, 0.8f);
}

// ---------------------------------------------------------------------------
// The marks

std::string_view markName(LockMark m)
{
    switch (m)
    {
    case LockMark::padlock:
        return "padlock";
    case LockMark::tint:
        return "tint";
    case LockMark::bar:
        return "bar";
    }
    return {};
}

std::pair<juce::Colour, juce::Colour> markColours(LockMark mark, const anoesis::gui::Theme& theme)
{
    switch (mark)
    {
    case LockMark::padlock:
        return {theme.colour.heading, theme.colour.panel};
    case LockMark::tint:
        return {theme.colour.accent, theme.colour.panel.interpolatedWith(theme.colour.accent, 0.12f)};
    case LockMark::bar:
        return {theme.colour.accent, theme.colour.panel};
    }
    return {};
}

void paintLockMark(juce::Graphics& g, juce::Rectangle<float> control, LockMark mark, const anoesis::gui::Theme& theme)
{
    const auto [fore, back] = markColours(mark, theme);
    switch (mark)
    {
    case LockMark::padlock:
    {
        const auto r =
            juce::Rectangle<float>{8.0f, 10.0f}.withPosition(control.getRight() - 9.0f, control.getY() + 1.0f);
        g.setColour(fore);
        g.fillRoundedRectangle(r.withTrimmedTop(4.0f), 1.0f);
        juce::Path shackle;
        shackle.addCentredArc(r.getCentreX(), r.getY() + 4.0f, 2.5f, 3.0f, 0.0f, -juce::MathConstants<float>::halfPi,
                              juce::MathConstants<float>::halfPi, true);
        g.strokePath(shackle, juce::PathStrokeType(1.4f));
        break;
    }
    case LockMark::tint:
        g.setColour(back.withAlpha(0.9f));
        g.fillRect(control);
        g.setColour(fore);
        g.drawRect(control, 1.0f);
        break;
    case LockMark::bar:
        g.setColour(fore);
        g.fillRect(control.withWidth(3.0f));
        break;
    }
}

void paintLearnRing(juce::Graphics& g, juce::Rectangle<float> control, const anoesis::gui::Theme& theme)
{
    g.setColour(theme.colour.meterOver);
    const std::array<float, 2> dashes{4.0f, 3.0f};
    juce::Path ring;
    ring.addRoundedRectangle(control.reduced(1.0f), 3.0f);
    juce::Path dashed;
    juce::PathStrokeType(2.0f).createDashedStroke(dashed, ring, dashes.data(), static_cast<int>(dashes.size()));
    g.fillPath(dashed);
}

// ---------------------------------------------------------------------------
// The popup's size, as JUCE works it out

namespace
{

struct MeasuredItem
{
    int w = 0;
    int h = 0;
};

std::vector<MeasuredItem> measure(const Menu& m, juce::LookAndFeel& lnf)
{
    const juce::PopupMenu::Options options;
    std::vector<MeasuredItem> out;
    out.reserve(m.size());
    for (const auto& e : m)
    {
        MeasuredItem item;
        if (e.heading)
        {
            lnf.getIdealPopupMenuSectionHeaderSizeWithOptions(e.text, 0, item.w, item.h, options);
        }
        else
        {
            const auto text = e.right.isNotEmpty() ? e.text + "   " + e.right : e.text;
            lnf.getIdealPopupMenuItemSizeWithOptions(text, e.separator, 0, item.w, item.h, options);
        }
        out.push_back(item);
    }
    return out;
}

struct Columns
{
    std::vector<int> widths;
    int contentHeight = 0;
    int perColumn = 0;
};

/// JUCE's workOutBestSize() for `n` columns.
Columns bestSize(const std::vector<MeasuredItem>& items, int n, int maxW, int border)
{
    Columns c;
    const int count = static_cast<int>(items.size());
    c.perColumn = (count + n - 1) / n;
    int child = 0;
    for (int col = 0; col < n; ++col)
    {
        int colW = 0;
        int colH = 0;
        const int children = std::min(count - child, c.perColumn);
        for (int i = 0; i < children; ++i)
        {
            const auto& it = items[static_cast<std::size_t>(child) + static_cast<std::size_t>(i)];
            colW = std::max(colW, it.w);
            colH += it.h;
        }
        colW = std::min(maxW / std::max(1, n - 2), colW + (border * 2));
        c.widths.push_back(colW);
        c.contentHeight = std::max(c.contentHeight, colH);
        child += children;
    }
    return c;
}

} // namespace

PopupSize popupSize(const Menu& m, juce::Point<int> screen, float scale, juce::LookAndFeel& lnf, int minColumns)
{
    const juce::PopupMenu::Options options;
    const auto items = measure(m, lnf);
    const int border = lnf.getPopupMenuBorderSizeWithOptions(options);
    const int separatorW = lnf.getPopupMenuColumnSeparatorWidthWithOptions(options);
    // The parent area divided by the menu's scale (PopupMenu.cpp, getParentArea() / scaleFactor).
    const int maxW = static_cast<int>(static_cast<float>(screen.x) / scale) - 24;
    const int maxH = static_cast<int>(static_cast<float>(screen.y) / scale) - 24;
    int n = std::max(1, minColumns);
    Columns c;
    for (;;)
    {
        c = bestSize(items, n, maxW, border);
        int total = 0;
        for (const auto w : c.widths)
        {
            total += w;
        }
        if (total > maxW)
        {
            n = std::max(1, n - 1);
            c = bestSize(items, n, maxW, border);
            break;
        }
        if (total > maxW / 2 || c.contentHeight < maxH || n >= 7)
        {
            break;
        }
        ++n;
    }
    // workOutManualSize(): the columns as broken, with the border.
    const int content = c.contentHeight + (border * 2);
    int width = 0;
    for (const auto w : c.widths)
    {
        width += w;
    }
    width += separatorW * (n - 1);
    const int height = std::min(content, maxH);
    return {
        .columns = n,
        .itemHeight = items.empty() ? 0 : items.front().h,
        .size =
            {
                juce::roundToInt(static_cast<float>(width) * scale),
                juce::roundToInt(static_cast<float>(height) * scale),
            },
        .scrolls = content > maxH,
    };
}

juce::Image drawMenu(const Menu& m, juce::Point<int> screen, juce::LookAndFeel& lnf, int minColumns)
{
    const juce::PopupMenu::Options options;
    const auto size = popupSize(m, screen, 1.0f, lnf, minColumns);
    const auto items = measure(m, lnf);
    const int border = lnf.getPopupMenuBorderSizeWithOptions(options);
    const auto columns = bestSize(items, size.columns, screen.x - 24, border);
    const juce::Image image(juce::Image::ARGB, size.size.x, size.size.y, true, juce::SoftwareImageType());
    juce::Graphics g(image);
    lnf.drawPopupMenuBackground(g, size.size.x, size.size.y);
    int x = 0;
    std::size_t i = 0;
    for (const auto w : columns.widths)
    {
        int y = border;
        for (int k = 0; k < columns.perColumn && i < m.size(); ++k, ++i)
        {
            const auto& e = m[i];
            const juce::Rectangle<int> r{x + border, y, w - (2 * border), items[i].h};
            if (e.heading)
            {
                lnf.drawPopupMenuSectionHeader(g, r, e.text);
            }
            else
            {
                lnf.drawPopupMenuItem(g, r, e.separator, e.enabled, false, e.ticked, e.hasSub(), e.text, e.right,
                                      nullptr, nullptr);
            }
            y += items[i].h;
        }
        x += w;
    }
    return image;
}

} // namespace brutalis::browser_candidates
