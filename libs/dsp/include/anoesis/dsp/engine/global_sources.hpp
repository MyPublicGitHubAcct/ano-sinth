// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/control/adsr.hpp>
#include <anoesis/dsp/control/lfo.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/modulation/controller_ramp.hpp>
#include <anoesis/dsp/modulation/registry.hpp>
#include <anoesis/dsp/modulation/route_compiler.hpp>
#include <anoesis/dsp/modulation/routing.hpp>
#include <anoesis/dsp/modulation/source_context.hpp>
#include <anoesis/dsp/voice/pitch_bend.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

/// The modulation sources' global copies (M1.8 task 4, decided 2026-12-04;
/// docs/dsp/engine-effects.md): the one value each source has for the master
/// effects' destinations, which belong to no voice.
namespace anoesis::dsp::engine
{

/// The global destinations, in the order of the effects they act on.
inline constexpr std::array globalTargets{
    modulation::Target::distortionAmount,
    modulation::Target::phaserFrequency,
};

/// The global targets' sums at a grid point, in knob units, and which of them
/// a route acts on (or a crossfade still does).
struct GlobalSums
{
    std::array<bool, globalTargets.size()> on{};
    std::array<float, globalTargets.size()> sums{};
};

/// The copies, evaluated at absolute 32-sample grid points from the notes as
/// the allocator gets them:
///
/// - The envelopes (mod and amp) are gated once for the phrase: open while a
///   note is down or a pedal holds one.
/// - Velocity, keytrack, and the channel of the mod wheel, channel pressure
///   and Step Velocity are the last note's; in Mono Legato they follow the
///   note that sounds. A new note moves them over 5 ms, velocity and keytrack
///   over Portamento's time when it glides.
/// - A free LFO is the engine's free instance; another has a copy that
///   restarts with the phrase.
/// - A route to the Rate or Gain of an LFO that a global route reads acts on
///   its copy (modulation::compileGlobal()).
///
/// With no global route no copy runs. No allocation.
class GlobalSources
{
public:
    static constexpr std::size_t gridSamples = 32;
    static constexpr std::size_t channelCount = 16;

    /// What it reads of the engine's, standing at the piece's first sample.
    struct State
    {
        const modulation::SourceContext* context = nullptr;
        std::span<const modulation::ChannelControllers> controllers;
        std::array<const Adsr*, 2> ampEnvelopes{}; ///< for their settings
        std::array<Lfo, modulation::lfoCount>* freeLfos = nullptr;
    };

    explicit GlobalSources(std::uint64_t seed) noexcept;

    void prepare(const ProcessSpec& spec) noexcept;
    void reset() noexcept;

    void setPortamento(float seconds) noexcept;
    void setSlide(bool on) noexcept;
    void setBendRange(float semitones) noexcept;
    void setMasterTune(float referenceHz) noexcept;
    /// Mono Legato; a change releases every note.
    void setMonoLegato(bool on) noexcept;
    /// An LFO that was free no longer is: its copy goes on from there.
    void leaveFree(std::size_t lfo, const Lfo& instance) noexcept;

    /// A piece of `n` samples from the absolute sample `time` with its notes.
    /// Moves the free LFOs on over it, and writes the sums at each grid point
    /// in it; returns how many.
    std::size_t process(const State& state, std::uint64_t time, std::size_t n, std::span<const VoiceEvent> notes,
                        std::span<GlobalSums> out) noexcept;

    [[nodiscard]] static constexpr std::size_t gridPoints(std::uint64_t time, std::size_t n) noexcept
    {
        const auto before = [](std::uint64_t t)
        {
            return (t + gridSamples - 1) / gridSamples;
        };
        return static_cast<std::size_t>(before(time + n) - before(time));
    }

private:
    static constexpr std::size_t keyCount = 128;
    static constexpr std::size_t controllerCount = 3;
    static constexpr std::size_t envelopeCount = 4;

    /// A bit per channel, per key.
    using Keys = std::array<std::uint16_t, keyCount>;

    // The notes.
    void onNote(const State& state, const VoiceEvent& e) noexcept;
    void noteOn(const State& state, int key, std::size_t channel, float newVelocity) noexcept;
    void noteOff(const State& state, int key, std::size_t channel) noexcept;
    void setPedal(std::size_t channel, bool isDown) noexcept;
    void setKey(Keys& keys, std::size_t& count, int key, std::size_t channel, bool on) noexcept;
    void removeFromStack(std::uint16_t id) noexcept;
    void moveTo(const State& state, int key, std::size_t channel, float newVelocity, bool glides) noexcept;
    void gateTo(const State& state, bool isOpen) noexcept;
    [[nodiscard]] float moved(float before, float after, std::uint64_t length) const noexcept;
    [[nodiscard]] float velocityNow() const noexcept;
    [[nodiscard]] float pitchNow() const noexcept;
    [[nodiscard]] float controllerNow(const State& state, std::size_t i) const noexcept;

    // The sources.
    [[nodiscard]] bool wanted(modulation::Source s) const noexcept;
    [[nodiscard]] bool isIdle(const State& state) const noexcept;
    void updateRoutes(const modulation::Patch& patch) noexcept;
    void startAndStop(const State& state) noexcept;
    void advance(const State& state, std::size_t n) noexcept;
    [[nodiscard]] modulation::SourceValues valuesNow(const State& state, std::size_t ahead) const noexcept;
    [[nodiscard]] GlobalSums evaluate(const State& state, std::size_t ahead) noexcept;

    double sampleRate = 48000.0;
    std::uint64_t now = 0;

    modulation::CompiledRoutes routes{};
    modulation::CompiledRoutes fadeFrom{};
    std::uint32_t compiledVersion = 0;
    bool hasCompiled = false;
    bool fading = false;
    std::size_t fadeIndex = 0;
    std::size_t fadeSegments = 15;

    std::array<Adsr, envelopeCount> envelopes{}; ///< amp A and B, mod 1 and 2
    std::array<modulation::ModEnvelopeSettings, envelopeCount> applied{};
    std::array<Lfo, modulation::lfoCount> copies{Lfo{}, Lfo{}};
    std::array<float, modulation::lfoCount> freeLast{};
    std::array<float, modulation::lfoCount> copyLast{};
    std::array<float, modulation::lfoCount> gainSums{};
    std::array<bool, modulation::sourceCount> live{};

    Keys down{};
    Keys kept{}; ///< released, and held by their channel's pedal
    std::size_t downCount = 0;
    std::size_t keptCount = 0;
    std::array<bool, channelCount> pedals{};
    std::array<std::uint16_t, keyCount * channelCount> stack{}; ///< Mono Legato's held notes
    std::size_t stackSize = 0;
    std::array<PitchBend, channelCount> bends{};
    bool open = false;
    bool mono = false;
    bool slide = false;
    bool anyNote = false;
    int monoKey = -1;
    float portamento = 0.0f;
    float tune = 0.0f;

    // The last note, and where its values moved from.
    float note = 69.0f;
    float velocity = 1.0f;
    std::size_t lastChannel = 0;
    std::uint64_t movedAt = 0;
    std::uint64_t pitchLength = 0;
    std::uint64_t controllerLength = 0;
    float fromVelocity = 1.0f;
    float fromPitch = 69.0f;
    std::array<float, controllerCount> fromControllers{};
    std::array<bool, controllerCount> controllerMoves{};
};

} // namespace anoesis::dsp::engine
