// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/control/host_tempo.hpp>
#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/effects/effects_chain.hpp>
#include <anoesis/dsp/engine/engine_event.hpp>
#include <anoesis/dsp/engine/global_sources.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

/// The master effects in the engine (M1.8 task 4, decided 2026-12-04;
/// docs/dsp/engine-effects.md).
namespace anoesis::dsp::engine
{

/// effects::MasterEffects driven by the engine's events and the global
/// routes:
///
/// - An effect's parameter takes effect at its sample and splits only that
///   effect's block; the tempo splits the phaser's (its LFO is always synced)
///   and the delay's.
/// - While a route reaches Distortion Amount or the phaser's CenterFreq, that
///   effect's block is also split at the absolute 32-sample grid points, and
///   its knob runs in a 32-sample ramp to the knob as it stands at the
///   segment's end plus the sum as it stands at the point, clamped to 0-10.
///   The knob's own 10 ms ramp is this class's then. The effect takes its knob
///   back once no route reaches it and the knob has arrived.
/// - Every effect that is on runs through silence (decided: no skip).
///
/// prepare() allocates (the effects'); nothing else does.
class EffectsStage
{
public:
    static constexpr float rampSeconds = 0.01f;

    EffectsStage() noexcept;

    void prepare(const ProcessSpec& spec);
    void reset() noexcept;

    /// A parameter with no ramp, outside process().
    void setImmediately(Param p, float value, std::uint8_t index) noexcept;

    /// The events of the chunk that starts at `base` in the host's block and
    /// at the absolute sample `time`; `grid` holds its grid points' sums.
    /// `out` has `ratio` samples per host sample.
    void process(const AudioBlock& out, std::span<const EngineEvent> events, std::size_t base, std::uint64_t time,
                 std::span<const GlobalSums> grid, std::size_t ratio = 1) noexcept;

    [[nodiscard]] effects::MasterEffects& effects() noexcept
    {
        return chain;
    }
    [[nodiscard]] const effects::MasterEffects& effects() const noexcept
    {
        return chain;
    }

private:
    static constexpr std::size_t targetCount = globalTargets.size();

    /// One call's chunk.
    struct Chunk
    {
        AudioBlock out;
        std::span<const EngineEvent> events;
        std::size_t base;
        std::uint64_t time;
        std::span<const GlobalSums> grid;
        std::size_t ratio;
    };

    template <std::size_t I>
    [[nodiscard]] bool followsGrid(const Chunk& c) const noexcept;
    template <std::size_t I>
    void run(const Chunk& c) noexcept;
    template <std::size_t I>
    void follow(const GlobalSums& g) noexcept;
    void apply(const EngineEvent& e, std::size_t effect) noexcept;
    void set(Param p, float value, std::uint8_t index, bool now) noexcept;
    void setDistortion(Param p, float v, bool now) noexcept;
    void setPhaser(Param p, float v, bool now) noexcept;
    void setChorus(Param p, float v, bool now) noexcept;
    void setEq(Param p, float v, bool now) noexcept;
    void setReverb(Param p, float v, bool now) noexcept;
    void setDelay(Param p, float v, std::uint8_t index, bool now) noexcept;
    void setCompressor(Param p, float v, bool now) noexcept;
    /// The engine's ramp of a modulated knob; true if the effect sets its own.
    [[nodiscard]] bool setKnob(std::size_t target, float value, bool now) noexcept;
    void updatePhaserRate() noexcept;
    void updateDelayTimes(bool now) noexcept;

    effects::MasterEffects chain;
    std::array<LinearSmoother, targetCount> knobs{}; ///< Distortion Amount, CenterFreq
    std::array<bool, targetCount> following{};
    // Each effect that reads the tempo at its own samples.
    HostTempo phaserTempo;
    HostTempo delayTempo;
    std::size_t phaserTime = 12; ///< an index into syncNoteValues
    std::array<std::size_t, 2> delaySyncTimes{8, 8};
    std::array<float, 2> delaySeconds{0.25f, 0.25f};
    bool delaySync = true;
    double sampleRate = 48000.0;
};

} // namespace anoesis::dsp::engine
