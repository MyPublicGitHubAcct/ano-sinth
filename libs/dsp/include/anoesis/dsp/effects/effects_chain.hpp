// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/effects/chorus.hpp>
#include <anoesis/dsp/effects/compressor.hpp>
#include <anoesis/dsp/effects/delay.hpp>
#include <anoesis/dsp/effects/distortion.hpp>
#include <anoesis/dsp/effects/eq.hpp>
#include <anoesis/dsp/effects/phaser.hpp>
#include <anoesis/dsp/effects/reverb.hpp>

#include <concepts>
#include <cstddef>
#include <tuple>

/// The master effects chain (M1.7 task 8, decided 2026-11-30;
/// docs/dsp/effects-chain.md): Sylenth1's seven effects in series.
namespace anoesis::dsp::effects
{

/// What an effect needs to sit in a chain: the lifecycle and an in-place
/// process (BlockProcessor), the on/off switch with and without its
/// crossfade, the latency it adds while on, and whether silence in gives
/// exact silence out.
template <typename E>
concept ChainEffect = BlockProcessor<E> && requires(E& e, const E& c, bool on) {
    { e.setEnabled(on) } noexcept -> std::same_as<void>;
    { e.setEnabledImmediately(on) } noexcept -> std::same_as<void>;
    { c.enabled() } noexcept -> std::same_as<bool>;
    { c.latencySamples() } noexcept -> std::same_as<float>;
    { c.isAtRest() } noexcept -> std::same_as<bool>;
};

/// Effects in series, in the order of the type list: each processes the
/// block in place, the next one sees what the last one left.
///
/// - A fresh chain has every effect switched off, so it is the input to the
///   bit. Each effect's own switch (get<E>().setEnabled(), at the
///   parameter's sample: the caller splits its block there) turns it on,
///   with its 10 ms crossfade; an effect that is off costs nothing.
/// - Every effect that is on processes every block, silence included: a
///   skip at rest would stop the effects' clocks and ramps for a time that
///   depends on the host's blocks (table 7).
/// - latencySamples() is the sum over the effects that are on, for
///   information: the plugin reports none to the host (decided).
/// - No gain staging between the effects: nothing clips.
///
/// Header-only. prepare() allocates (the effects'); nothing else does.
/// Satisfies BlockProcessor. Doc: docs/dsp/effects-chain.md
template <ChainEffect... Effects>
class BasicEffectsChain
{
public:
    /// The number of effects.
    static constexpr std::size_t size = sizeof...(Effects);

    BasicEffectsChain() noexcept
    {
        std::apply([](auto&... e) { (e.setEnabledImmediately(false), ...); }, effects);
    }

    /// The I-th effect in the chain's order.
    template <std::size_t I>
    [[nodiscard]] auto& get() noexcept
    {
        return std::get<I>(effects);
    }
    template <std::size_t I>
    [[nodiscard]] const auto& get() const noexcept
    {
        return std::get<I>(effects);
    }

    /// The effect of type E (each type appears once).
    template <typename E>
    [[nodiscard]] E& get() noexcept
    {
        return std::get<E>(effects);
    }
    template <typename E>
    [[nodiscard]] const E& get() const noexcept
    {
        return std::get<E>(effects);
    }

    void prepare(const ProcessSpec& spec)
    {
        std::apply([&](auto&... e) { (e.prepare(spec), ...); }, effects);
    }

    void reset() noexcept
    {
        std::apply([](auto&... e) { (e.reset(), ...); }, effects);
    }

    void process(const AudioBlock& block) noexcept
    {
        std::apply([&](auto&... e) { (e.process(block), ...); }, effects);
    }

    /// The chain's delay at low frequencies now, in samples: the sum of the
    /// effects that are on.
    [[nodiscard]] float latencySamples() const noexcept
    {
        return std::apply([](const auto&... e) { return (0.0f + ... + (e.enabled() ? e.latencySamples() : 0.0f)); },
                          effects);
    }

    /// True when silence in gives exact silence out: every effect at rest.
    [[nodiscard]] bool isAtRest() const noexcept
    {
        return std::apply([](const auto&... e) { return (e.isAtRest() && ...); }, effects);
    }

private:
    std::tuple<Effects...> effects;
};

/// Sylenth1's seven, in its order: "The first effect applied is distortion,
/// followed by the phaser, chorus, equalizer, reverb, delay and finally the
/// compressor" (manual p. 9).
using MasterEffects = BasicEffectsChain<Distortion, Phaser, Chorus, Equalizer, Reverb, Delay, Compressor>;

} // namespace anoesis::dsp::effects
