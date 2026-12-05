// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/generators/white_noise.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace anoesis::dsp
{

/// Two independent white noises, whose level in the audible band doesn't
/// depend on the sample rate: each pair of values is held for holdSamples()
/// samples, so new values come at 44.1 to 88.2 kHz whatever the rate. Below
/// 88.2 kHz every sample has its own, as WhiteNoise draws them. (Noise drawn
/// at every sample spreads its power up to Nyquist, and so loses 3 dB in any
/// band with each doubling.) The top octave is up to 1.5 dB softer at high
/// rates.
///
/// Doc: docs/dsp/engine-oversampling.md
class HeldNoise
{
public:
    struct Pair
    {
        float first = 0.0f;
        float second = 0.0f;
    };

    /// The largest power of two that leaves at least 44.1 kHz.
    [[nodiscard]] static constexpr std::size_t holdSamples(float sampleRate) noexcept
    {
        constexpr std::size_t longest = 1024;
        std::size_t hold = 1;
        while (hold < longest && sampleRate >= 2.0f * 44100.0f * static_cast<float>(hold))
        {
            hold *= 2;
        }
        return hold;
    }

    void prepare(const ProcessSpec& spec) noexcept
    {
        hold = holdSamples(spec.sampleRate);
        reset();
    }

    /// Restarts the sequence from the seed.
    void reset() noexcept
    {
        noise.reset();
        left = 0;
    }

    /// Changes the seed and restarts the sequence.
    void setSeed(std::uint64_t seed) noexcept
    {
        noise.setSeed(seed);
        left = 0;
    }

    /// The next sample's two values.
    [[nodiscard]] Pair next() noexcept
    {
        if (left == 0)
        {
            draw();
        }
        --left;
        return pair;
    }

    /// As `numSamples` calls of next().
    void skip(std::size_t numSamples) noexcept
    {
        while (numSamples > 0)
        {
            if (left == 0)
            {
                draw();
            }
            const auto n = std::min(left, numSamples);
            left -= n;
            numSamples -= n;
        }
    }

private:
    void draw() noexcept
    {
        pair.first = noise.next();
        pair.second = noise.next();
        left = hold;
    }

    WhiteNoise noise;
    Pair pair;
    std::size_t hold = 1;
    std::size_t left = 0; ///< samples the pair still has
};

} // namespace anoesis::dsp
