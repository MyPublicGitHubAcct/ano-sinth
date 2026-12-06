// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/engine/synth.hpp>

#include <cstddef>
#include <vector>

namespace brutalis
{

/// A reset crossfaded (docs/interop/host-bridge.md#as-built): before the
/// engine is reset, what it was sounding is rendered ahead with no events and
/// faded out over the next samples, on top of the reset engine's output. The
/// cut a reset makes loses its edge, and once the fade is over the output is
/// the hard reset's, to the bit. A fade that starts while one is running takes
/// the rest of it along. Allocates only in prepare().
class ResetFade
{
public:
    /// Fades over `samples` (0: a hard reset).
    void prepare(std::size_t samples);

    /// Before `engine` is reset: renders it ahead, starting a fade.
    void capture(anoesis::dsp::engine::Synth& engine) noexcept;

    /// Adds the fade's next samples to a block's two channels.
    void mix(float* outLeft, float* outRight, std::size_t n) noexcept;

    /// Drops a fade that is running.
    void clear() noexcept
    {
        at = left.size();
        carried = 0;
    }

    [[nodiscard]] std::size_t length() const noexcept
    {
        return left.size();
    }
    [[nodiscard]] bool running() const noexcept
    {
        return at < left.size();
    }

private:
    [[nodiscard]] float gain(std::size_t i) const noexcept
    {
        return 1.0f - ((static_cast<float>(i) + 0.5f) / static_cast<float>(left.size()));
    }

    std::vector<float> left;   ///< the engine rendered ahead
    std::vector<float> right;  ///<
    std::vector<float> carryL; ///< the rest of an earlier fade, its gain applied
    std::vector<float> carryR; ///<
    std::size_t at = 0;        ///< the next sample to mix; left.size(): none
    std::size_t carried = 0;   ///< samples of carry, from at
};

} // namespace brutalis
