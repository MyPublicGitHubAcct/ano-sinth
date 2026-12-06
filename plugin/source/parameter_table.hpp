// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/engine/engine_event.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace brutalis
{

/// A row of Brutalis's parameter table: the host parameter, and where its
/// value goes in the engine (docs/interop/parameters.md#as-built).
struct EngineRow
{
    anoesis::interop::ParameterSpec spec;
    anoesis::dsp::engine::Param param = anoesis::dsp::engine::Param::cutoff;
    std::uint8_t index = 0;
    /// The law, a placeholder until task 2: library value = row value × scale.
    float scale = 1.0f;

    /// The row's value in library units.
    [[nodiscard]] float toEngine(float rowValue) const noexcept
    {
        return rowValue * scale;
    }
};

/// The table. M1.9 task 1 holds the stage-1 prototype's eight rows; task 2
/// completes it. Every ID is in tests/golden/parameters/ids.txt.
[[nodiscard]] std::span<const EngineRow> parameterTable();

/// The table's specs, in its order, for anoesis::interop::ParameterBinding.
[[nodiscard]] std::vector<anoesis::interop::ParameterSpec> parameterSpecs();

} // namespace brutalis
