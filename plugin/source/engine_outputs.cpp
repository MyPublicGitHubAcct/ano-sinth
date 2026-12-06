// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "engine_outputs.hpp"

#include <anoesis/dsp/modulation/routing.hpp>

namespace brutalis
{

EngineOutputs::EngineOutputs(const Table& t) : table(&t)
{
    values.reserve(t.rows.size());
    for (const auto& r : t.rows)
    {
        values.push_back(r.defaultValue);
    }
    sent.reserve(t.outputs.size());
    for (const auto& o : t.outputs)
    {
        sent.push_back(outputValue(o, values));
    }
    dirty.assign(t.outputs.size(), 0);
    // Each row's readers, in output order.
    readersStart.assign(t.rows.size() + 1, 0);
    for (const auto& o : t.outputs)
    {
        ++readersStart[static_cast<std::size_t>(o.a) + 1];
        if (o.b >= 0)
        {
            ++readersStart[static_cast<std::size_t>(o.b) + 1];
        }
    }
    for (std::size_t r = 0; r < t.rows.size(); ++r)
    {
        readersStart[r + 1] += readersStart[r];
    }
    readers.assign(readersStart.back(), 0);
    auto next = readersStart;
    for (std::size_t i = 0; i < t.outputs.size(); ++i)
    {
        const auto& o = t.outputs[i];
        readers[next[static_cast<std::size_t>(o.a)]++] = static_cast<std::uint32_t>(i);
        if (o.b >= 0)
        {
            readers[next[static_cast<std::size_t>(o.b)]++] = static_cast<std::uint32_t>(i);
        }
    }
}

void EngineOutputs::applyDefaults(anoesis::dsp::engine::Synth& synth) const
{
    for (std::size_t i = 0; i < table->outputs.size(); ++i)
    {
        synth.setImmediately(table->outputs[i].param, sent[i], table->outputs[i].index);
    }
    namespace mod = anoesis::dsp::modulation;
    for (std::size_t slot = 0; slot < mod::slotCount; ++slot)
    {
        synth.setImmediately(Param::routeSource, static_cast<float>(mod::slotOwners[slot]),
                             static_cast<std::uint8_t>(slot));
    }
}

void EngineOutputs::receive(std::size_t row, float value) noexcept
{
    values[row] = value;
    for (auto i = readersStart[row]; i < readersStart[row + 1]; ++i)
    {
        dirty[readers[i]] = 1;
    }
    marked = true;
}

} // namespace brutalis
