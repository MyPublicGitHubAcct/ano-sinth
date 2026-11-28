// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/sequencing/arp_modes.hpp>
#include <anoesis/dsp/sequencing/arp_pattern.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

/// The step sequencer's settings and pure rules (M1.6 task 4, decided
/// 2026-11-28; docs/dsp/arpeggiator-steps.md). The arpeggiator
/// (arpeggiator.hpp) reads them at each step:
///
/// - **Each step** has a velocity (0-127; 0 is "-", a rest) and a Hold (a
///   tie). Its transpose is the pattern's (PatternSettings::transpose).
/// - **The step a clock step reads** is the pattern's own count, restarted
///   by Wrap (Wrap 0: 16 steps), in every mode (StepCounter), so a step's
///   transpose, velocity and Hold stay together.
/// - **Rests and holds apply wherever the step sequencer is used**: Mode
///   Step or Chord, or a Step velocity mode (stepsApply(); the developer:
///   "it will only use the step sequencer if the Arp Mode is set to step
///   and/or the Arp Velocity is set to Step (+ Key/Hold)").
/// - **Velocity:** Key, each note its key's; Hold, the last key pressed's,
///   held or not; Step, the step's; Step+Key and Step+Hold, the product
///   (mixVelocities(): a x s / 127, rounded, at least 1).
///
/// Plain values and constexpr functions: no allocation, real-time safe.
/// Doc: docs/dsp/arpeggiator-steps.md
namespace anoesis::dsp::sequencing
{

/// The Velocity menu, in the demo's order (AR13).
enum class VelocityMode : std::uint8_t
{
    key,      ///< each note its key's velocity
    hold,     ///< every note the last key pressed's velocity
    step,     ///< the step's velocity
    stepKey,  ///< the key's velocity times the step's / 127
    stepHold, ///< the last key pressed's velocity times the step's / 127
};

inline constexpr std::size_t velocityModeCount = 5;

/// One step's velocity (0-127; 0 is "-") and Hold.
struct ArpStep
{
    int velocity = 127;
    bool hold = false;
};

/// The step sequencer: the 16 steps, the velocity mode, and the
/// arpeggiator on or off (off: no notes, Step Velocity alone).
struct ArpSteps
{
    std::array<ArpStep, stepCount> steps{};
    VelocityMode velocity = VelocityMode::key;
    bool enabled = true;
};

[[nodiscard]] constexpr bool isStepVelocity(VelocityMode v) noexcept
{
    return v == VelocityMode::step || v == VelocityMode::stepKey || v == VelocityMode::stepHold;
}

/// Whether "-" is a rest and a Hold a tie: Mode Step or Chord, or a Step
/// velocity mode.
[[nodiscard]] constexpr bool stepsApply(ArpMode mode, VelocityMode v) noexcept
{
    const auto kind = modeRow(mode).kind;
    return kind == ModeKind::step || kind == ModeKind::chord || isStepVelocity(v);
}

/// A step's velocity held to 0-127.
[[nodiscard]] constexpr int stepVelocityOf(const ArpStep& s) noexcept
{
    if (s.velocity < 0)
    {
        return 0;
    }
    return s.velocity > 127 ? 127 : s.velocity;
}

/// Step+Key and Step+Hold: a x s / 127 rounded half up, held to 1-127 (a
/// and s are 1-127).
[[nodiscard]] constexpr int mixVelocities(int a, int s) noexcept
{
    const int v = ((a * s * 2) + 127) / 254;
    if (v < 1)
    {
        return 1;
    }
    return v > 127 ? 127 : v;
}

/// The step a clock step reads: Pattern's position over 16 steps, restarted
/// every `wrap` steps (0: never).
class StepCounter
{
public:
    void start() noexcept
    {
        nextPosition = 0;
        sinceWrap = 0;
    }

    [[nodiscard]] std::size_t advance(std::size_t wrapSetting) noexcept
    {
        const std::size_t wrap = wrapSetting > maxWrap ? maxWrap : wrapSetting;
        std::size_t p = nextPosition % stepCount;
        if (wrap != 0 && sinceWrap >= wrap)
        {
            p = 0;
            sinceWrap = 0;
        }
        nextPosition = (p + 1) % stepCount;
        ++sinceWrap;
        return p;
    }

private:
    std::size_t nextPosition = 0;
    std::size_t sinceWrap = 0;
};

} // namespace anoesis::dsp::sequencing
