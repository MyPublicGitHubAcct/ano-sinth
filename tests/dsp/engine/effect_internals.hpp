// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/effects/distortion.hpp>
#include <anoesis/dsp/effects/phaser.hpp>

namespace anoesis::test::fx
{

// The two modulated knobs' ramps, which the effects don't expose: the stage-1
// prototype (effects_candidates.hpp) drives them with a length of its own.
[[nodiscard]] dsp::LinearSmoother& amountRamp(dsp::effects::Distortion& effect) noexcept;
[[nodiscard]] dsp::LinearSmoother& centerRamp(dsp::effects::Phaser& effect) noexcept;

} // namespace anoesis::test::fx
