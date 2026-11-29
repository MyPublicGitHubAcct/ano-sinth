// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <limits>
#include <vector>

/// A fractional delay line and its interpolators (M1.7 task 3, decided
/// 2026-11-29; docs/dsp/chorus.md): the chorus's lines and the reverb's
/// (task 5, docs/dsp/reverb.md), and the delay's to come.
namespace anoesis::dsp::effects
{

/// What an interpolator provides: how many taps it reads before and after
/// the sample at or before the read position, and its value from those taps
/// at a fraction f in [0, 1] past that sample. taps[tapsBefore] is the
/// sample itself. A Phase 2 interpolator is a type meeting this.
template <typename I>
concept DelayInterpolator = requires {
    { I::tapsBefore } -> std::convertible_to<std::size_t>;
    { I::tapsAfter } -> std::convertible_to<std::size_t>;
} && requires(const std::array<float, I::tapsBefore + 1 + I::tapsAfter>& taps, float f) {
    { I::interpolate(taps, f) } noexcept -> std::same_as<float>;
};

/// Two taps, a straight line: at half a sample a lowpass, cos(w / 2).
struct LinearInterpolator
{
    static constexpr std::size_t tapsBefore = 0;
    static constexpr std::size_t tapsAfter = 1;

    [[nodiscard]] static float interpolate(const std::array<float, 2>& taps, float f) noexcept
    {
        return taps[0] + (f * (taps[1] - taps[0]));
    }
};

/// Four taps, cubic Hermite (Catmull-Rom): through the middle two, with
/// slopes from their neighbours. At half a sample (9 cos(w / 2) -
/// cos(3w / 2)) / 8, which never boosts.
struct HermiteInterpolator
{
    static constexpr std::size_t tapsBefore = 1;
    static constexpr std::size_t tapsAfter = 2;

    [[nodiscard]] static float interpolate(const std::array<float, 4>& taps, float f) noexcept
    {
        const float c1 = 0.5f * (taps[2] - taps[0]);
        const float c2 = taps[0] - (2.5f * taps[1]) + (2.0f * taps[2]) - (0.5f * taps[3]);
        const float c3 = (0.5f * (taps[3] - taps[0])) + (1.5f * (taps[1] - taps[2]));
        return (((((c3 * f) + c2) * f) + c1) * f) + taps[1];
    }
};

static_assert(DelayInterpolator<LinearInterpolator>);
static_assert(DelayInterpolator<HermiteInterpolator>);

/// A delay line read at a fractional delay behind its next write.
///
/// - prepare() sizes it for delays up to maxDelaySamples (and an
///   interpolator's taps past that): a power of two, so a read wraps by a
///   mask. It allocates; nothing else does.
/// - write() stores a sample, 0 if its magnitude is below the flush
///   threshold, and advances. The threshold is FLT_MIN unless set (a
///   feedback loop would otherwise hold the smallest subnormal for good:
///   chorus.md, table 10); the reverb raises it to 2^-30, so a long tail
///   reaches 0 sooner (reverb.md, table 10); 0 flushes nothing.
/// - read<I>(d) is the input d samples before the next write: read(1) is
///   the last sample written. d must lie in [I::tapsAfter, maxDelaySamples].
/// - tap(n) is the same at a whole n in [1, maxDelaySamples], to the bit and
///   in one read (an interpolator at a whole delay is only near the sample).
/// - isSilent() is true when every sample a read can reach is zero: counted
///   from the writes, so it costs nothing to ask.
///
/// Doc: docs/dsp/chorus.md
class DelayLine
{
public:
    /// The taps an interpolator may read beyond the longest delay.
    static constexpr std::size_t guardSamples = 4;

    void prepare(std::size_t maxDelaySamples)
    {
        maxDelay = maxDelaySamples;
        buffer.assign(std::bit_ceil(maxDelay + guardSamples + 1), 0.0f);
        mask = buffer.size() - 1;
        reset();
    }

    /// Empty: every sample zero, silent.
    void reset() noexcept
    {
        std::ranges::fill(buffer, 0.0f);
        writeAt = 0;
        quiet = reach();
    }

    /// Writes whose magnitude is below `threshold` store 0; 0 stores all.
    /// Kept by prepare() and reset().
    void setFlushThreshold(float threshold) noexcept
    {
        flushBelow = threshold;
    }

    [[nodiscard]] float flushThreshold() const noexcept
    {
        return flushBelow;
    }

    [[nodiscard]] std::size_t maxDelaySamples() const noexcept
    {
        return maxDelay;
    }

    /// The samples it holds (a power of two).
    [[nodiscard]] std::size_t capacity() const noexcept
    {
        return buffer.size();
    }

    template <DelayInterpolator I>
        requires(I::tapsBefore <= guardSamples && I::tapsAfter <= guardSamples)
    [[nodiscard]] float read(float delaySamples) const noexcept
    {
        const auto whole = static_cast<std::size_t>(delaySamples);
        const float d = delaySamples - static_cast<float>(whole);
        // The position w - delay = (w - whole - 1) + (1 - d).
        const std::size_t at = writeAt - whole - 1;
        std::array<float, I::tapsBefore + 1 + I::tapsAfter> taps{};
        for (std::size_t k = 0; k < taps.size(); ++k)
        {
            taps[k] = buffer[(at - I::tapsBefore + k) & mask];
        }
        return I::interpolate(taps, 1.0f - d);
    }

    /// The sample written n writes ago: tap(1) is the last.
    [[nodiscard]] float tap(std::size_t n) const noexcept
    {
        return buffer[(writeAt - n) & mask];
    }

    void write(float x) noexcept
    {
        const float v = std::fabs(x) < flushBelow ? 0.0f : x;
        buffer[writeAt & mask] = v;
        ++writeAt;
        quiet = v > 0.0f || v < 0.0f ? 0 : std::min(quiet + 1, reach());
    }

    [[nodiscard]] bool isSilent() const noexcept
    {
        return quiet >= reach();
    }

private:
    /// How far back a read can reach: the longest delay, a sample, the taps.
    [[nodiscard]] std::size_t reach() const noexcept
    {
        return maxDelay + guardSamples + 1;
    }

    std::vector<float> buffer;
    std::size_t mask = 0;
    std::size_t maxDelay = 0;
    std::size_t writeAt = 0;
    std::size_t quiet = 0;
    float flushBelow = std::numeric_limits<float>::min();
};

} // namespace anoesis::dsp::effects
