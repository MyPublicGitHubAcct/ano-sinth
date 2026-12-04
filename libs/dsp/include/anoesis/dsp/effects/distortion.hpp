// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/resampling/oversampler.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

/// The master distortion (M1.7 task 1, decided 2026-11-28;
/// docs/dsp/distortion.md): five types, Amount, Dry/Wet, 4x oversampling,
/// stereo, an on/off switch.
namespace anoesis::dsp::effects
{

/// The Type menu, in Sylenth1's order (DS1), which is also the parameter's
/// value order (M1.9). Presets save a row's key, never its position.
enum class DistortionType : std::uint8_t
{
    overdrive,
    foldback,
    clip,
    decimate,
    bitcrush,
};

inline constexpr std::size_t distortionTypeCount = 5;

/// How Distortion runs a type.
enum class DistortionKind : std::uint8_t
{
    shaper,        ///< a curve of the driven sample (waveshapers.hpp)
    sampleAndHold, ///< Decimate: a hold in seconds, the clock shared by the channels
    quantiser,     ///< Bitcrush: mid-tread, continuous bits
};

struct DistortionTypeRow
{
    const char* key = "";
    DistortionKind kind = DistortionKind::shaper;
};

/// A row with the type it describes, for the list below.
struct DistortionTypeEntry
{
    DistortionType id = DistortionType::overdrive;
    DistortionTypeRow row{};
};

namespace detail
{

[[nodiscard]] constexpr DistortionTypeEntry entry(DistortionType id, const char* key, DistortionKind kind) noexcept
{
    return {.id = id, .row = {.key = key, .kind = kind}};
}

} // namespace detail

/// Every type's row, with its enum value. Phase 2 adds a type as an enum
/// value appended after these, a row, and a case in Distortion's dispatch
/// (distortion.cpp).
inline constexpr std::array<DistortionTypeEntry, distortionTypeCount> distortionTypeEntries{
    detail::entry(DistortionType::overdrive, "overdrive", DistortionKind::shaper),
    detail::entry(DistortionType::foldback, "foldback", DistortionKind::shaper),
    detail::entry(DistortionType::clip, "clip", DistortionKind::shaper),
    detail::entry(DistortionType::decimate, "decimate", DistortionKind::sampleAndHold),
    detail::entry(DistortionType::bitcrush, "bitcrush", DistortionKind::quantiser),
};

namespace detail
{

/// True if every type has exactly one entry.
[[nodiscard]] constexpr bool eachDistortionTypeOnce() noexcept
{
    for (std::size_t i = 0; i < distortionTypeCount; ++i)
    {
        std::size_t found = 0;
        for (const auto& e : distortionTypeEntries)
        {
            found += static_cast<std::size_t>(e.id) == i ? 1U : 0U;
        }
        if (found != 1)
        {
            return false;
        }
    }
    return true;
}

/// Each entry's row at its enum value's index.
[[nodiscard]] constexpr std::array<DistortionTypeRow, distortionTypeCount> placedDistortionRows() noexcept
{
    std::array<DistortionTypeRow, distortionTypeCount> rows{};
    for (const auto& e : distortionTypeEntries)
    {
        rows[static_cast<std::size_t>(e.id)] = e.row;
    }
    return rows;
}

} // namespace detail

static_assert(detail::eachDistortionTypeOnce(), "every DistortionType needs exactly one row");

/// The rows, indexed by DistortionType.
inline constexpr std::array<DistortionTypeRow, distortionTypeCount> distortionTypeRows = detail::placedDistortionRows();

/// t's row; Overdrive's for a value out of range.
[[nodiscard]] constexpr const DistortionTypeRow& distortionTypeRow(DistortionType t) noexcept
{
    const auto i = static_cast<std::size_t>(t);
    return distortionTypeRows[i < distortionTypeCount ? i : 0];
}

/// The distortion, as decided (docs/dsp/distortion.md#the-decision):
///
/// - Every type at 4x, through its own Oversampler (latencySamples(): 4.30
///   base-rate samples).
/// - Amount (0-10) and Dry/Wet (0-1) are 10 ms linear ramps at host samples.
///   Each host sample's values are held over its four oversampled samples,
///   so the output doesn't depend on the host's blocks.
/// - Dry/Wet is mixed inside the oversampled domain, linearly:
///   (1 - w) x + w s, so dry and wet share the halfbands' delay exactly.
/// - Decimate's hold is a 32.32 fixed-point phase in oversampled samples,
///   one clock for both channels.
/// - The switch is a 10 ms linear crossfade between the input and the
///   effect. Faded out, the effect stops (process() returns at once) and
///   is reset; switched on, it starts fresh and fades in.
///
/// prepare() allocates; nothing else does. Satisfies BlockProcessor.
/// Doc: docs/dsp/distortion.md
class Distortion
{
public:
    /// The ramps' and the switch's crossfade time.
    static constexpr float rampSeconds = 0.01f;

    Distortion() noexcept;

    /// The type, from the next sample processed (no ramp).
    void setType(DistortionType type) noexcept;
    [[nodiscard]] DistortionType type() const noexcept;

    /// Amount, 0-10 (clamped): ramped over 10 ms from the next sample.
    void setAmount(float value) noexcept;
    void setAmountImmediately(float value) noexcept;
    /// Amount over `samples` samples in place of the 10 ms ramp: a modulated
    /// Amount, following the engine's grid.
    void rampAmount(float value, std::size_t samples) noexcept;

    /// Dry/Wet as a fraction, 0 (dry) to 1 (wet) (clamped), ramped.
    void setDryWet(float value) noexcept;
    void setDryWetImmediately(float value) noexcept;

    /// The on/off switch, from the next sample processed (the caller splits
    /// its block at the switch's sample): a 10 ms crossfade.
    void setEnabled(bool on) noexcept;
    /// The switch with no crossfade (a preset load, a restored session).
    void setEnabledImmediately(bool on) noexcept;
    [[nodiscard]] bool enabled() const noexcept;

    void prepare(const ProcessSpec& spec);
    void reset() noexcept;
    void process(const AudioBlock& block) noexcept;

    /// The round trip's delay in base-rate samples, for delay compensation.
    [[nodiscard]] float latencySamples() const noexcept;

    /// True when silence in gives exact silence out: switched off and faded
    /// out, or running with the halfbands' states and Decimate's held
    /// samples all exactly zero.
    [[nodiscard]] bool isAtRest() const noexcept;

private:
    template <DistortionType Type>
    void processInner(const AudioBlock& inner, std::size_t numSamples, std::size_t numChannels) noexcept;
    void restart() noexcept;
    /// Decimate's clock, once per oversampled sample: true when it is taken.
    [[nodiscard]] bool nextHold(bool passAll, std::uint64_t holdLength) noexcept;
    [[nodiscard]] float* dryChannel(std::size_t channel) noexcept;

    DistortionType currentType = DistortionType::overdrive;
    Oversampler oversampler{OversamplingFactor::four};
    ProcessSpec hostSpec{};
    float innerRate = 0.0f;
    LinearSmoother amount;
    LinearSmoother dryWet;
    LinearSmoother fade;
    bool isOn = true;
    bool running = false;
    std::vector<float> dry;
    std::vector<float> amounts;
    std::vector<float> wets;
    std::vector<float> gates;
    std::vector<float> held;
    std::uint64_t holdPhase = 0;
};

} // namespace anoesis::dsp::effects
