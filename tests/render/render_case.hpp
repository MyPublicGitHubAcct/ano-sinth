// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The render tool's reference patches and what is played through them
// (M1.8 task 6, stage 1; docs/dsp/golden-renders.md). A patch is a list of
// the engine's own parameters, in library units, set before prepare(); the
// script is events at times in seconds, so a case renders at any rate.
// Patches are defined in code until M1.10's preset format (D7).

#pragma once

#include <anoesis/dsp/engine/engine_event.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace anoesis::test::render
{

namespace lib = anoesis::dsp::engine;

/// One parameter of a patch, set with Synth::setImmediately().
struct Setting
{
    lib::Param param = lib::Param::cutoff;
    std::uint8_t index = 0;
    float value = 0.0f;
};

/// An event at a time in seconds from the start (its offset is ignored).
struct TimedEvent
{
    double seconds = 0.0;
    lib::EngineEvent event{};
};

/// A reference patch and what is played through it.
struct RenderCase
{
    std::string name;
    std::string about;
    double sampleRate = 48000.0;
    std::size_t oversampling = 1;
    double seconds = 1.0;
    std::uint64_t seed = 1;
    float driftCents = 0.0f; ///< a global setting, not a parameter (M1.9)
    double bpm = 120.0;
    /// Checked by its hash alone, where hashes are checked: a last-bit
    /// difference grows in it until no tolerance holds (the Lorenz LFO).
    bool hashOnly = false;
    std::vector<Setting> patch;
    std::vector<TimedEvent> script;
};

/// Builds a script in seconds. Notes and controllers are MIDI, so they go
/// through the arpeggiator's router as a host's would.
class Script
{
public:
    Script& note(double at, int key, double length, int velocity = 100, std::uint8_t channel = 0);
    Script& noteOn(double at, int key, int velocity = 100, std::uint8_t channel = 0);
    Script& noteOff(double at, int key, std::uint8_t channel = 0);
    Script& controller(double at, int number, int value, std::uint8_t channel = 0);
    Script& bend(double at, int value, std::uint8_t channel = 0);
    Script& pressure(double at, int value, std::uint8_t channel = 0);
    Script& param(double at, lib::Param p, float value, std::uint8_t index = 0);
    Script& tempo(double at, double bpm);
    /// `steps` values of `p` from `from` to `to`, evenly over [at, at + length].
    Script& sweep(double at, double length, lib::Param p, float from, float to, std::size_t steps,
                  std::uint8_t index = 0);

    [[nodiscard]] std::vector<TimedEvent> done() const;

private:
    std::vector<TimedEvent> events;
};

/// The reference cases, in a fixed order. Every patch and sound is our own.
[[nodiscard]] std::vector<RenderCase> referenceCases();

/// The case named `name`, or nullptr.
[[nodiscard]] const RenderCase* findCase(std::span<const RenderCase> cases, std::string_view name);

/// The script's events at `rate`, sorted by sample (stable), offsets in
/// samples from the start.
[[nodiscard]] std::vector<lib::EngineEvent> eventsAt(const RenderCase& c, double rate);

} // namespace anoesis::test::render
