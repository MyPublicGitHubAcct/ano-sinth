// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "parameter_table.hpp"

#include <anoesis/dsp/engine/engine_event.hpp>
#include <anoesis/dsp/engine/synth.hpp>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace brutalis
{

/// The engine's side of the parameter table (docs/interop/parameter-table.md#as-built):
/// each row's value as the audio thread last received it, and each output's
/// value as last sent. A received row marks the outputs that read it; send()
/// computes each marked output, in the table's order, and passes it on as an
/// event only when its value changed (bitwise). Allocates only at
/// construction.
class EngineOutputs
{
public:
    /// Every row at its default, every output at its law of the defaults.
    explicit EngineOutputs(const Table& table);

    /// The engine at the table's defaults (the init patch): every output, and
    /// the fixed sources of the modulation slots (preset state, not host
    /// parameters).
    void applyDefaults(anoesis::dsp::engine::Synth& synth) const;

    /// A row's new value, in its own range.
    void receive(std::size_t row, float value) noexcept;

    /// f(event) for each marked output whose value changed, as a parameter
    /// event at offset 0; clears the marks. Returns the events sent.
    template <typename F>
    std::size_t send(const F& f)
    {
        if (!marked)
        {
            return 0;
        }
        marked = false;
        std::size_t count = 0;
        for (std::size_t i = 0; i < dirty.size(); ++i)
        {
            if (dirty[i] == 0)
            {
                continue;
            }
            dirty[i] = 0;
            const auto& o = table->outputs[i];
            const float v = outputValue(o, values);
            if (std::bit_cast<std::uint32_t>(v) == std::bit_cast<std::uint32_t>(sent[i]))
            {
                continue;
            }
            sent[i] = v;
            anoesis::dsp::engine::EngineEvent e;
            e.kind = anoesis::dsp::engine::EventKind::parameter;
            e.param = o.param;
            e.index = o.index;
            e.value = v;
            f(e);
            ++count;
        }
        return count;
    }

    [[nodiscard]] float rowValue(std::size_t row) const noexcept
    {
        return values[row];
    }
    [[nodiscard]] float sentValue(std::size_t output) const noexcept
    {
        return sent[output];
    }

private:
    const Table* table;
    std::vector<float> values;               ///< each row's value
    std::vector<float> sent;                 ///< each output's value last sent
    std::vector<std::uint32_t> readersStart; ///< row r's outputs: readers[readersStart[r] ...]
    std::vector<std::uint32_t> readers;
    std::vector<std::uint8_t> dirty; ///< per output
    bool marked = false;
};

} // namespace brutalis
