// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "parameter.hpp"

#include <cstddef>

namespace anoesis::interop
{

Parameter::Parameter(const ParameterSpec& spec, std::uint32_t rowIndex, DirtyBits& dirty, const RowValues& rows)
    : juce::AudioProcessorParameterWithID(juce::ParameterID{spec.id, spec.versionHint}, spec.name),
      row(&spec),
      index(rowIndex),
      changes(&dirty),
      others(&rows),
      normalised(normalise(spec, spec.defaultValue))
{
}

float Parameter::value() const noexcept
{
    return valueAt(*row, normalised.load(std::memory_order_relaxed));
}

void Parameter::notifyHost()
{
    sendValueChangedMessageToListeners(getValue());
}

float Parameter::getValue() const
{
    return normalised.load(std::memory_order_relaxed);
}

void Parameter::setValue(float newValue)
{
    // The value first, then the mark: the mark's release publishes it.
    normalised.store(newValue, std::memory_order_relaxed);
    changes->mark(index);
}

float Parameter::getDefaultValue() const
{
    return normalise(*row, row->defaultValue);
}

int Parameter::getNumSteps() const
{
    switch (row->kind)
    {
    case ParameterKind::continuous:
        return juce::AudioProcessor::getDefaultNumParameterSteps();
    case ParameterKind::toggle:
        return 2;
    case ParameterKind::stepped:
    case ParameterKind::choice:
        return row->steps;
    }
    return juce::AudioProcessor::getDefaultNumParameterSteps();
}

bool Parameter::isDiscrete() const
{
    return row->kind != ParameterKind::continuous;
}

bool Parameter::isBoolean() const
{
    return row->kind == ParameterKind::toggle;
}

juce::String Parameter::getText(float normalisedValue, int maximumStringLength) const
{
    const float v = denormalise(*row, normalisedValue);
    juce::String text;
    if (row->text)
    {
        text = juce::String{row->text(v, *others)};
        return maximumStringLength > 0 ? text.substring(0, maximumStringLength) : text;
    }
    switch (row->kind)
    {
    case ParameterKind::toggle:
        text = v > 0.5f ? "On" : "Off";
        break;
    case ParameterKind::choice:
    {
        const auto entry = static_cast<std::size_t>(v);
        text = entry < row->labels.size() ? juce::String{row->labels[entry]} : juce::String{static_cast<int>(entry)};
        break;
    }
    case ParameterKind::continuous:
    case ParameterKind::stepped:
        text = juce::String{v, 2};
        break;
    }
    return maximumStringLength > 0 ? text.substring(0, maximumStringLength) : text;
}

float Parameter::getValueForText(const juce::String& text) const
{
    return valueForText(text).value_or(getValue());
}

std::optional<float> Parameter::valueForText(const juce::String& text) const
{
    const auto t = text.trim();
    if (row->parse)
    {
        const auto v = row->parse(t.toStdString(), *others);
        if (!v.has_value())
        {
            return std::nullopt;
        }
        return normalise(*row, *v);
    }
    switch (row->kind)
    {
    case ParameterKind::toggle:
        return t.equalsIgnoreCase("on") || t.getIntValue() != 0 ? 1.0f : 0.0f;
    case ParameterKind::choice:
        for (std::size_t i = 0; i < row->labels.size(); ++i)
        {
            if (t.equalsIgnoreCase(juce::String{row->labels[i]}))
            {
                return normalise(*row, static_cast<float>(i));
            }
        }
        return normalise(*row, static_cast<float>(t.getIntValue()));
    case ParameterKind::continuous:
    case ParameterKind::stepped:
        break;
    }
    return normalise(*row, t.getFloatValue());
}

} // namespace anoesis::interop
