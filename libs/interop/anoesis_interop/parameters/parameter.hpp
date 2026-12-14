// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "dirty_bits.hpp"
#include "parameter_spec.hpp"

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <cstdint>
#include <optional>

namespace anoesis::interop
{

/// A host parameter described by a ParameterSpec (docs/interop/parameters.md).
/// It holds the normalised value in one atomic, and marks its row in a
/// DirtyBits on every change, on whichever thread the change comes (the
/// host's, the message thread, or the audio thread, before the block). It
/// has no listeners of its own and takes no lock; JUCE's
/// setValueNotifyingHost() still takes its own `listenerLock` around the
/// call.
class Parameter final : public juce::AudioProcessorParameterWithID
{
public:
    /// `spec`, `dirty` and `rows` must outlive the parameter; `rowIndex` is
    /// its bit. `rows` is what the spec's text and parse functions read.
    Parameter(const ParameterSpec& spec, std::uint32_t rowIndex, DirtyBits& dirty, const RowValues& rows);

    /// The row's value, in its own range and snapped to its steps; the
    /// default itself at the default's host value (valueAt()).
    [[nodiscard]] float value() const noexcept;
    [[nodiscard]] const ParameterSpec& spec() const noexcept
    {
        return *row;
    }

    /// Tells the host and the other listeners the value the parameter holds,
    /// as a change, without setting it again (no dirty mark, no gesture): for
    /// a value the audio thread set with setValue() (a CC's move). The
    /// message thread (docs/interop/midi-control.md#as-built).
    void notifyHost();

    float getValue() const override;
    void setValue(float newValue) override;
    float getDefaultValue() const override;
    int getNumSteps() const override;
    bool isDiscrete() const override;
    bool isBoolean() const override;
    juce::String getText(float normalisedValue, int maximumStringLength) const override;
    /// The host value a text means; none for text the row's own parsing
    /// can't read (a kind's own parsing reads anything). getValueForText()
    /// is this, or the value it holds (M1.11 task 2: a screen reader's typed
    /// text, docs/gui/design.md#as-built).
    [[nodiscard]] std::optional<float> valueForText(const juce::String& text) const;
    float getValueForText(const juce::String& text) const override;

private:
    const ParameterSpec* row;
    std::uint32_t index;
    DirtyBits* changes;
    const RowValues* others;
    std::atomic<float> normalised;
};

} // namespace anoesis::interop
