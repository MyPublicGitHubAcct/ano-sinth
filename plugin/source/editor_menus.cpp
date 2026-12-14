// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "editor_menus.hpp"

#include "locking.hpp"
#include "parameter_table.hpp"
#include "preset_actions.hpp"

#include <algorithm>
#include <utility>

namespace brutalis
{

namespace
{

juce::String menuText(std::string_view s)
{
    return juce::String::fromUTF8(s.data(), static_cast<int>(s.size()));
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
    return menuText(group);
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

/// Whether `cc` is `row`'s own CC in the default map.
bool isDefaultCc(int cc, std::int32_t row)
{
    if (row < 0)
    {
        return false;
    }
    const auto& id = parameterTable().rows[static_cast<std::size_t>(row)].id;
    return std::ranges::any_of(midi::defaultCcs(), [&](const midi::DefaultCc& d) { return d.cc == cc && d.id == id; });
}

} // namespace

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

juce::String panelTitle(const std::string& panel)
{
    auto words = juce::StringArray::fromTokens(menuText(panel).replaceCharacters("._", "  "), " ", "");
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
        else if (w.isNotEmpty())
        {
            w = w.substring(0, 1).toUpperCase() + w.substring(1);
        }
    }
    return words.joinIntoString(" ");
}

juce::String targetText(std::int32_t target)
{
    if (target >= 0 && std::cmp_less(target, parameterTable().rows.size()))
    {
        return menuText(parameterTable().rows[static_cast<std::size_t>(target)].name);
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

ControlMenus::ControlMenus(PluginProcessor& p) : processor(&p), seen(p.settingsStore().midiMap().lastLearn().count) {}

std::int32_t ControlMenus::armed() const noexcept
{
    return processor->settingsStore().midiMap().armedTarget();
}

void ControlMenus::cancelLearn()
{
    processor->settingsStore().midiMap().disarm();
    watched = anoesis::interop::CcMap::none;
}

void ControlMenus::arm(std::int32_t target)
{
    watched = target;
    processor->settingsStore().midiMap().arm(target);
}

std::optional<Notice> ControlMenus::poll()
{
    const auto learn = processor->settingsStore().midiMap().lastLearn();
    if (learn.count == seen)
    {
        return std::nullopt;
    }
    seen = learn.count;
    // Only the learn this editor armed: every editor sees the one map.
    if (watched == anoesis::interop::CcMap::none || learn.target != watched)
    {
        return std::nullopt;
    }
    watched = anoesis::interop::CcMap::none;
    Notice n{.text = "CC " + juce::String(learn.cc) + " now moves " + targetText(learn.target), .warning = false};
    if (learn.displaced != anoesis::interop::CcMap::none)
    {
        n.text << "; " << targetText(learn.displaced) << " no longer follows it";
        if (isDefaultCc(learn.cc, learn.displaced))
        {
            n.text << " (its default CC)";
        }
        n.warning = true;
    }
    return n;
}

anoesis::gui::Menu ControlMenus::learnEntries(std::int32_t target)
{
    using anoesis::gui::action;
    auto& store = processor->settingsStore();
    const auto& map = store.midiMap();
    const bool special = target < 0;
    const bool on = special ? store.respondsToProgramChanges() : store.respondsToCcs();
    anoesis::gui::Menu m;
    if (map.armedTarget() == target)
    {
        m.push_back(action("Cancel Learn", [this] { cancelLearn(); }));
    }
    else if (!on)
    {
        m.push_back(
            anoesis::gui::inactive(special ? "MIDI Learn (program changes are off)" : "MIDI Learn (CCs are off)"));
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

anoesis::gui::Menu ControlMenus::row(std::size_t row)
{
    using anoesis::gui::action;
    const auto locks = processor->locks();
    anoesis::gui::Menu m;
    m.push_back(anoesis::gui::heading(menuText(parameterTable().rows[row].name)));
    if (locks.ownRow(row))
    {
        m.push_back(action("Unlock", [this, row] { setRowLock(row, false); }));
    }
    else if (const auto groups = lockingGroups(locks, row, false); !groups.empty())
    {
        m.push_back(anoesis::gui::inactive("Locked with " + groupTitle(groups.front())));
    }
    else
    {
        m.push_back(action("Lock", [this, row] { setRowLock(row, true); }));
    }
    m.push_back(anoesis::gui::separator());
    for (auto& e : learnEntries(static_cast<std::int32_t>(row)))
    {
        m.push_back(std::move(e));
    }
    return m;
}

anoesis::gui::Menu ControlMenus::cell(std::size_t cell)
{
    using anoesis::gui::action;
    const auto locks = processor->locks();
    anoesis::gui::Menu m;
    m.push_back(anoesis::gui::heading(menuText(cellName(cell))));
    if (locks.ownCell(cell))
    {
        m.push_back(action("Unlock", [this, cell] { setCellLock(cell, false); }));
    }
    else if (const auto groups = lockingGroups(locks, cell, true); !groups.empty())
    {
        m.push_back(anoesis::gui::inactive("Locked with " + groupTitle(groups.front())));
    }
    else
    {
        m.push_back(action("Lock", [this, cell] { setCellLock(cell, true); }));
    }
    return m;
}

anoesis::gui::Menu ControlMenus::part()
{
    const auto locks = processor->locks();
    anoesis::gui::Menu m;
    for (const auto& [group, text] : {
             std::pair{std::string(locking::partA), juce::String("Part A")},
             std::pair{std::string(locking::partB), juce::String("Part B")},
         })
    {
        const auto g = groupIndex(group);
        const bool on = g.has_value() && locks.group(g.value_or(0));
        m.push_back(anoesis::gui::ticked("Lock " + text, on,
                                         [this, owned = std::string(group), on] { setGroupLock(owned, !on); }));
    }
    m.push_back(anoesis::gui::separator());
    m.push_back(anoesis::gui::action("Copy to Part A", [this] { processor->copyToPart(Part::a); }));
    m.push_back(anoesis::gui::action("Copy to Part B", [this] { processor->copyToPart(Part::b); }));
    return m;
}

anoesis::gui::Menu ControlMenus::panel(const std::string& name)
{
    using anoesis::gui::action;
    anoesis::gui::Menu m;
    m.push_back(anoesis::gui::heading(panelTitle(name)));
    for (const auto p : actions::panels)
    {
        if (actions::panelName(p) == name)
        {
            m.push_back(action("Copy", [this, p] { processor->copyPanel(p); }));
            m.push_back(action("Paste", [this, p] { (void)processor->pastePanel(p); }));
            m.push_back(action("Init", [this, p] { processor->initPanel(p); }));
            m.push_back(anoesis::gui::separator());
        }
    }
    for (const auto& twinSet : actions::twins)
    {
        if (std::ranges::find(twinSet, name) == twinSet.end())
        {
            continue;
        }
        anoesis::gui::Menu to;
        for (const auto other : twinSet)
        {
            if (!other.empty() && other != name)
            {
                const auto target = std::string(other);
                to.push_back(action(panelTitle(target), [this, source = std::string(name), dest = std::string(target)]
                                    { (void)processor->copyTo(source, dest); }));
            }
        }
        m.push_back(anoesis::gui::submenu("Copy To", std::move(to)));
        m.push_back(anoesis::gui::separator());
    }
    const auto group = std::string(locking::panelPrefix) + name;
    const auto g = groupIndex(group);
    const bool on = g.has_value() && processor->locks().group(g.value_or(0));
    m.push_back(action(on ? "Unlock Panel" : "Lock Panel",
                       [this, owned = std::string(group), on] { setGroupLock(owned, !on); }));
    return m;
}

anoesis::gui::Menu ControlMenus::learnable(midi::Target target)
{
    anoesis::gui::Menu m;
    const auto text = targetText(midi::targetNumber(target)).fromFirstOccurrenceOf("the ", false, false);
    m.push_back(anoesis::gui::heading(text.substring(0, 1).toUpperCase() + text.substring(1)));
    for (auto& e : learnEntries(midi::targetNumber(target)))
    {
        m.push_back(std::move(e));
    }
    return m;
}

anoesis::gui::Menu ControlMenus::locksMenu()
{
    anoesis::gui::Menu m = part();
    m.resize(2); // the two parts' locks, not Copy to Part
    m.push_back(anoesis::gui::separator());
    m.push_back(anoesis::gui::action("Unlock All",
                                     [this]
                                     {
                                         auto l = processor->locks();
                                         l.clear();
                                         processor->setLocks(l);
                                     }));
    m.push_back(anoesis::gui::action("Save Locks as Default", [this] { (void)processor->saveLocksAsDefault(); }));
    return m;
}

anoesis::gui::Menu mainMenu(Browser& browser, ControlMenus& controls, anoesis::gui::Menu size,
                            anoesis::gui::MenuEntry keyboard, std::function<void()> openSettings)
{
    anoesis::gui::Menu m;
    m.push_back(anoesis::gui::submenu("Preset", browser.presetMenu()));
    m.push_back(anoesis::gui::submenu("Bank", browser.bankMenu()));
    m.push_back(anoesis::gui::separator());
    m.push_back(anoesis::gui::submenu("Locks", controls.locksMenu()));
    m.push_back(anoesis::gui::separator());
    m.push_back(anoesis::gui::submenu("Size", std::move(size)));
    m.push_back(std::move(keyboard));
    m.push_back(anoesis::gui::separator());
    m.push_back(anoesis::gui::action("Settings...", std::move(openSettings)));
    return m;
}

} // namespace brutalis
