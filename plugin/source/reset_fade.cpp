// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "reset_fade.hpp"

#include <array>

namespace brutalis
{

void ResetFade::prepare(std::size_t samples)
{
    left.assign(samples, 0.0f);
    right.assign(samples, 0.0f);
    carryL.assign(samples, 0.0f);
    carryR.assign(samples, 0.0f);
    clear();
}

void ResetFade::capture(anoesis::dsp::engine::Synth& engine) noexcept
{
    const auto size = left.size();
    if (size == 0)
    {
        return;
    }
    // A fade still running goes on beside the new one, its gain applied (with
    // what it carried itself). Reading at + i >= i, so in place.
    const auto rest = running() ? size - at : 0;
    for (std::size_t i = 0; i < rest; ++i)
    {
        const bool more = i + at < carried;
        carryL[i] = (gain(at + i) * left[at + i]) + (more ? carryL[at + i] : 0.0f);
        carryR[i] = (gain(at + i) * right[at + i]) + (more ? carryR[at + i] : 0.0f);
    }
    carried = rest;
    const std::array<float*, 2> ahead{left.data(), right.data()};
    engine.process(anoesis::dsp::AudioBlock{ahead.data(), ahead.size(), size}, {});
    at = 0;
}

void ResetFade::mix(float* outLeft, float* outRight, std::size_t n) noexcept
{
    for (std::size_t i = 0; i < n && at < left.size(); ++i, ++at)
    {
        const float g = gain(at);
        outLeft[i] += g * left[at];
        outRight[i] += g * right[at];
        if (at < carried)
        {
            outLeft[i] += carryL[at];
            outRight[i] += carryR[at];
        }
    }
}

} // namespace brutalis
