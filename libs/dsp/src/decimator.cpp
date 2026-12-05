// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include <anoesis/dsp/resampling/decimator.hpp>

#include <anoesis/dsp/core/denormals.hpp>
#include <anoesis/dsp/resampling/halfband.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <span>

namespace anoesis::dsp
{

namespace
{

/// In place: the first half of `x` is the result.
template <typename Stage>
void run(Stage& s, std::span<float> x) noexcept
{
    for (std::size_t i = 0; i < x.size() / 2; ++i)
    {
        x[i] = s.process(x[2 * i], x[(2 * i) + 1]);
    }
}

} // namespace

void Decimator::setRatio(std::size_t newRatio) noexcept
{
    ratio = std::bit_floor(std::clamp<std::size_t>(newRatio, 1, maxRatio));
}

void Decimator::reset() noexcept
{
    s1.reset();
    s2.reset();
    s3.reset();
    s4.reset();
    count = 0;
}

void Decimator::process(std::span<float> in, std::span<float> out) noexcept
{
    std::size_t from = 0;
    while (from < out.size())
    {
        const auto n = std::min(out.size() - from, flushGridSamples - count);
        auto high = in.subspan(from * ratio, n * ratio);
        for (auto rate = ratio; rate > 1; rate /= 2)
        {
            halve(high, rate);
            high = high.first(high.size() / 2);
        }
        std::ranges::copy(high, out.subspan(from).begin());
        from += n;
        count += n;
        if (count == flushGridSamples)
        {
            count = 0;
            s1.flushStates();
            s2.flushStates();
            s3.flushStates();
            s4.flushStates();
        }
    }
}

bool Decimator::isAtRest() const noexcept
{
    return s1.isAtRest() && s2.isAtRest() && s3.isAtRest() && s4.isAtRest();
}

void Decimator::halve(std::span<float> x, std::size_t rate) noexcept
{
    switch (rate)
    {
    case 2:
        run(s1, x);
        break;
    case 4:
        run(s2, x);
        break;
    case 8:
        run(s3, x);
        break;
    default:
        run(s4, x);
        break;
    }
}

} // namespace anoesis::dsp
