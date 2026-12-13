// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "refresher.hpp"

namespace anoesis::gui
{

Refresher::Refresher(juce::Component& p, std::size_t eachUpTo) : parent(&p), limit(eachUpTo)
{
    changed.reserve(limit);
}

void Refresher::add(LiveComponent& c)
{
    components.push_back(&c);
}

Refreshed Refresher::tick()
{
    Refreshed out;
    changed.clear();
    for (LiveComponent* c : components)
    {
        if (!c->update())
        {
            continue;
        }
        if (auto* cached = c->getCachedComponentImage(); cached != nullptr)
        {
            (void)cached->invalidateAll();
        }
        ++out.changed;
        out.area = out.area.getUnion(parent->getLocalArea(c, c->getLocalBounds()));
        if (changed.size() < limit)
        {
            changed.push_back(c);
        }
    }
    if (out.changed == 0)
    {
        return out;
    }
    if (out.changed <= limit)
    {
        for (LiveComponent* c : changed)
        {
            c->repaint();
        }
        out.repainted = out.changed;
        out.area = {};
        return out;
    }
    parent->repaint(out.area);
    return out;
}

} // namespace anoesis::gui
