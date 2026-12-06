// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/engine/engine_event.hpp>

#include <juce_audio_basics/juce_audio_basics.h>

#include <optional>

namespace brutalis
{

/// JUCE's parsed MIDI message as the engine's, if it is one the engine takes
/// (notes, controllers, the bend, both pressures, program change). The engine
/// interprets it (M1.8 task 2): parsing is the plugin's, meaning the
/// engine's.
[[nodiscard]] std::optional<anoesis::dsp::engine::MidiMessage> toEngineMidi(const juce::MidiMessage& m) noexcept;

} // namespace brutalis
