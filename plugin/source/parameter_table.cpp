// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "parameter_table.hpp"

namespace brutalis
{

namespace
{

using anoesis::dsp::engine::Param;
using anoesis::interop::ParameterKind;
using anoesis::interop::ParameterSpec;

ParameterSpec knob(const char* id, const char* name, float defaultValue)
{
    return {.id = id, .name = name, .kind = ParameterKind::continuous, .maximum = 10.0f, .defaultValue = defaultValue};
}

std::vector<EngineRow> makeTable()
{
    const ParameterSpec filterType{
        .id = "filter.a.type",
        .name = "Filter A Type",
        .kind = ParameterKind::choice,
        .maximum = 5.0f,
        .steps = 6,
    };
    const ParameterSpec oscWave{
        .id = "osc.a1.wave",
        .name = "Osc A1 Wave",
        .kind = ParameterKind::choice,
        .maximum = 7.0f,
        .steps = 8,
    };
    const ParameterSpec arpOn{.id = "arp.on", .name = "Arp On", .kind = ParameterKind::toggle, .maximum = 1.0f};
    return {
        {.spec = knob("filter.a.cutoff", "Cutoff A", 5.0f), .param = Param::cutoff},
        {.spec = knob("filter.a.resonance", "Resonance A", 0.0f), .param = Param::resonance},
        {.spec = filterType, .param = Param::filterResponse},
        {.spec = oscWave, .param = Param::slotWaveform},
        // Placeholder laws: knob / 10 to a linear gain (task 2).
        {.spec = knob("osc.a1.volume", "Osc A1 Volume", 10.0f), .param = Param::slotVolume, .scale = 0.1f},
        {.spec = knob("lfo.1.gain", "LFO 1 Gain", 10.0f), .param = Param::lfoGain},
        {.spec = knob("main.volume", "Main Volume", 10.0f), .param = Param::mainVolume, .scale = 0.1f},
        {.spec = arpOn, .param = Param::arpSwitch},
    };
}

} // namespace

std::span<const EngineRow> parameterTable()
{
    static const auto table = makeTable();
    return table;
}

std::vector<ParameterSpec> parameterSpecs()
{
    std::vector<ParameterSpec> specs;
    for (const auto& row : parameterTable())
    {
        specs.push_back(row.spec);
    }
    return specs;
}

} // namespace brutalis
