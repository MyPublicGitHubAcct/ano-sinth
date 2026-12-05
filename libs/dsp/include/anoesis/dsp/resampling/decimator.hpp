// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/resampling/halfband.hpp>

#include <cstddef>
#include <span>

namespace anoesis::dsp
{

/// One channel from 2, 4, 8 or 16 times the host's rate down to it, one
/// halfband per halving: 0 to 20 kHz passed and what would fold onto it
/// rejected by at least 100 dB, at a 44.1 kHz host. For something that makes
/// its signal at the high rate (the engine's voices); an effect needs
/// Oversampler. The states are flushed every flushGridSamples host samples
/// counted from reset(), so the output doesn't depend on the host's blocks
/// and the filter comes to exact rest.
///
/// Doc: docs/dsp/engine-oversampling.md
class Decimator
{
public:
    static constexpr std::size_t maxRatio = 16;

    /// 1 (a copy) or a power of two up to maxRatio. Outside process(); reset()
    /// must follow.
    void setRatio(std::size_t newRatio) noexcept;
    void reset() noexcept;

    /// `in` is ratio times `out`'s length, and is overwritten.
    void process(std::span<float> in, std::span<float> out) noexcept;

    /// True when the output stays exactly 0 for a zero input.
    [[nodiscard]] bool isAtRest() const noexcept;

private:
    void halve(std::span<float> x, std::size_t rate) noexcept;

    HalfbandDownsampler<halfband::stage1.size()> s1{halfband::stage1};
    HalfbandDownsampler<halfband::stage2.size()> s2{halfband::stage2};
    HalfbandDownsampler<halfband::stage3.size()> s3{halfband::stage3};
    HalfbandDownsampler<halfband::stage4.size()> s4{halfband::stage4};
    std::size_t ratio = 1;
    std::size_t count = 0; ///< host samples since the last flush
};

} // namespace anoesis::dsp
