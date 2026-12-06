// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "dirty_bits.hpp"
#include "parameter.hpp"
#include "parameter_spec.hpp"

#include <juce_audio_processors/juce_audio_processors.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace anoesis::interop
{

/// A change as the audio thread receives it.
struct ParameterChange
{
    std::uint32_t row = 0;
    float value = 0.0f; ///< in the row's range, snapped to its steps
};

/// A processor's host parameters, one per row of the plugin's table, and the
/// dirty bits that tell the audio thread which rows changed
/// (docs/interop/parameters.md). It knows rows by index, never what a row
/// means: the plugin maps a row to its engine. It is the RowValues its rows'
/// text and parse functions read.
class ParameterBinding final : public RowValues
{
public:
    /// Adds one Parameter per row to `processor`, which owns them. Every
    /// row starts at its default, which counts as already delivered.
    ParameterBinding(juce::AudioProcessor& processor, std::span<const ParameterSpec> rows);

    ParameterBinding(const ParameterBinding&) = delete;
    ParameterBinding& operator=(const ParameterBinding&) = delete;
    ParameterBinding(ParameterBinding&&) = delete;
    ParameterBinding& operator=(ParameterBinding&&) = delete;
    ~ParameterBinding() override = default;

    [[nodiscard]] Parameter& parameter(std::size_t row) const noexcept
    {
        return *parameters[row];
    }
    [[nodiscard]] std::size_t size() const noexcept
    {
        return parameters.size();
    }
    [[nodiscard]] std::span<const ParameterSpec> specs() const noexcept
    {
        return table;
    }
    /// A row's value now, in its own range. Any thread.
    [[nodiscard]] float rowValue(std::size_t row) const noexcept override
    {
        return parameters[row]->value();
    }

    /// The audio thread, once a block: f(ParameterChange) for every row
    /// changed since the last call, in row order, with the row's value now.
    /// Several changes to a row since the last call arrive as its last.
    /// Allocates nothing.
    template <typename F>
    void drain(const F& f)
    {
        changes.drain([&](std::uint32_t row) { f(ParameterChange{.row = row, .value = parameters[row]->value()}); });
    }

private:
    std::vector<ParameterSpec> table;
    DirtyBits changes;
    std::vector<Parameter*> parameters; ///< owned by the processor
};

} // namespace anoesis::interop
