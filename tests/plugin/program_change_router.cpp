// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "program_change_router.hpp"

#include "midi_control.hpp"

#include <atomic>
#include <cstddef>

namespace anoesis::test::program_router
{

Router::Router(brutalis::PluginProcessor& processor, pc::Options options, HandOff handOff)
    : proc(processor), opts(options), hand(handOff), reader(layout, options)
{
}

void Router::audio(const juce::MidiBuffer& midi)
{
    const auto& map = proc.settingsStore().midiMap();
    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        if (m.isProgramChange())
        {
            (void)reader.programChange(m.getChannel(), m.getProgramChangeNumber());
        }
        else if (m.isController())
        {
            if (reader.controller(m.getChannel(), m.getControllerNumber(), m.getControllerValue()))
            {
                continue;
            }
            const auto t = map.target(m.getControllerNumber());
            if (t == brutalis::midi::targetNumber(brutalis::midi::Target::program))
            {
                reader.learnedProgram(m.getControllerValue());
            }
            else if (t == brutalis::midi::targetNumber(brutalis::midi::Target::bank))
            {
                reader.learnedBank(m.getControllerValue());
            }
        }
    }
    const auto r = reader.take();
    if (!r.has_value())
    {
        return;
    }
    if (hand == HandOff::beforeBlock)
    {
        select(*r);
    }
    else
    {
        box.post(*r);
    }
}

void Router::tick()
{
    if (const auto r = box.take())
    {
        select(*r);
    }
}

void Router::select(const pc::Request& r)
{
    const auto slot = pc::slotOf(layout, opts.selects, r, proc.currentProgram());
    if (slot.has_value() && proc.selectProgram(*slot))
    {
        selected.fetch_add(1, std::memory_order_relaxed);
    }
}

} // namespace anoesis::test::program_router
