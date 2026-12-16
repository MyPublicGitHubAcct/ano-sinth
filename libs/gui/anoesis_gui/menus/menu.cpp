// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "menu.hpp"

#include <utility>

namespace anoesis::gui
{

MenuEntry action(const juce::String& text, std::function<void()> act)
{
    MenuEntry e;
    e.text = text;
    e.act = std::move(act);
    return e;
}

MenuEntry ticked(const juce::String& text, bool on, std::function<void()> act)
{
    auto e = action(text, std::move(act));
    e.ticked = on;
    return e;
}

MenuEntry inactive(const juce::String& text)
{
    MenuEntry e;
    e.text = text;
    e.enabled = false;
    return e;
}

MenuEntry separator()
{
    MenuEntry e;
    e.separator = true;
    return e;
}

MenuEntry heading(const juce::String& text)
{
    MenuEntry e;
    e.text = text;
    e.heading = true;
    return e;
}

MenuEntry submenu(const juce::String& text, Menu entries)
{
    MenuEntry e;
    e.text = text;
    e.sub = std::make_shared<const Menu>(std::move(entries));
    return e;
}

const std::vector<MenuEntry>& MenuEntry::submenu() const
{
    static const Menu none;
    return sub != nullptr ? *sub : none;
}

namespace
{

// A menu's submenus nest two or three deep.
void addTo(juce::PopupMenu& out, const Menu& m, int& id, // NOLINT(misc-no-recursion)
           std::vector<const MenuEntry*>* byId)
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
            addTo(sub, e.submenu(), id, byId);
            out.addSubMenu(e.text, sub, e.enabled);
            continue;
        }
        juce::PopupMenu::Item item(e.text);
        item.itemID = id++;
        item.isEnabled = e.enabled;
        item.isTicked = e.ticked;
        item.shortcutKeyDescription = e.right;
        out.addItem(item);
        if (byId != nullptr)
        {
            byId->push_back(&e);
        }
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

juce::PopupMenu popup(const Menu& m, std::vector<const MenuEntry*>* byId)
{
    juce::PopupMenu out;
    int id = 1;
    addTo(out, m, id, byId);
    return out;
}

const MenuEntry* find(const Menu& m, const std::vector<juce::String>& path)
{
    const Menu* level = &m;
    const MenuEntry* found = nullptr;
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

void showMenu(Menu m, juce::Component& target, int minColumns)
{
    // The entries live as long as the popup: its callback holds them.
    const auto held = std::make_shared<const Menu>(std::move(m));
    const auto byId = std::make_shared<std::vector<const MenuEntry*>>();
    auto menu = popup(*held, byId.get());
    // A popup on the desktop takes JUCE's default look, not its target's.
    menu.setLookAndFeel(&target.getLookAndFeel());
    const auto options = juce::PopupMenu::Options()
                             .withTargetComponent(&target)
                             .withMinimumNumColumns(minColumns)
                             .withDeletionCheck(target);
    menu.showMenuAsync(options,
                       [held, byId, at = juce::Component::SafePointer(&target)](int id)
                       {
                           // The choice arrives with the message loop: the
                           // target may have gone since the click.
                           if (at == nullptr || id <= 0 || std::cmp_greater(id, byId->size()))
                           {
                               return;
                           }
                           const auto* e = byId->at(static_cast<std::size_t>(id - 1));
                           if (e->enabled && e->act)
                           {
                               e->act();
                           }
                       });
}

} // namespace anoesis::gui
