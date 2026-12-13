// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The representative patches whose CPU cost becomes Phase 3's baselines
// (M1.8 task 7, stage 1; docs/performance/engine-baselines.md), and a runner
// that holds a patch's notes and times one host block at a time.
//
// A patch is a render case's settings (render_case.hpp) plus the keys it
// holds and the automation it receives every block, so a benchmark measures
// a steady state: the notes held past their attacks, the automation running.

#pragma once

#include "render_case.hpp"

#include <anoesis/dsp/engine/synth.hpp>

#include <anoesis/test/buffer.hpp>

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace anoesis::test::render
{

/// A control moved through a sine between `low` and `high` at `hz`, one
/// event every `every` host samples, counted from the run's start.
struct Automation
{
    /// A parameter (its value moved), or a MIDI controller, pressure or bend
    /// (its value moved, rounded).
    lib::EngineEvent event{};
    float low = 0.0f;
    float high = 1.0f;
    std::size_t every = 32;
    double hz = 0.5;
};

/// Appends the automation's events in the host samples [start, start + n) to
/// `out`, sorted by offset, offsets from `start`; `rate` is the host's.
void appendAutomation(std::span<const Automation> automation, std::size_t start, std::size_t n, double rate,
                      std::vector<lib::EngineEvent>& out);

struct BenchPatch
{
    /// The settings, seed, tempo and drift; its script is unused.
    RenderCase base;
    /// Pressed at the run's start, in order, on channel 0 at velocity 100.
    std::vector<int> keys;
    std::vector<Automation> automation;
};

/// The patches, in a fixed order: init, pad, arp-bass, effects, modulation,
/// everything, init-patch (the init patch as decided, M1.10 task 5). Every
/// patch and sound is our own.
[[nodiscard]] std::vector<BenchPatch> benchmarkPatches();

/// The patch named `name`, or nullptr.
[[nodiscard]] const BenchPatch* findPatch(std::span<const BenchPatch> patches, std::string_view name);

/// The variants of the costliest patch that the profile's ablation times
/// (each removes one part of it); their names say what is removed.
[[nodiscard]] std::vector<BenchPatch> ablations(const BenchPatch& costliest);

/// One timed row: a patch (its index in benchmarkPatches()), a factor, and
/// how many of its keys are held.
struct BenchRow
{
    std::size_t patch = 0;
    std::size_t factor = 1;
    std::size_t notes = 0;
};

/// The tracked baselines (the project owner, 2026-12-05;
/// docs/performance/engine-baselines.md#the-decision): every patch at 1x and
/// 2x, with no keys held and all of them, and `init` and `pad` with one key
/// too (the first voice, against the average of 16).
[[nodiscard]] std::vector<BenchRow> baselineRows(std::span<const BenchPatch> patches);

/// The same rows at 4x, 8x and 16x: timed for a profile, not tracked.
[[nodiscard]] std::vector<BenchRow> otherFactorRows(std::span<const BenchPatch> patches);

/// A benchmark's name, the table's row: "init, 16 keys, 2x x512". The keys
/// are those held, at most the patch's.
[[nodiscard]] std::string benchName(const BenchPatch& patch, std::size_t factor, std::size_t notes, std::size_t block);

struct BenchSettings
{
    std::size_t factor = 1;
    /// The first `notes` keys are held; more than the patch has, all of them.
    std::size_t notes = 0;
    double sampleRate = 48000.0;
    std::size_t block = 512;
    /// Rendered before the first timed block, so every envelope has reached
    /// its sustain.
    double warmSeconds = 2.0;
};

/// A patch prepared and played to its steady state; each block() renders the
/// next host block with its automation.
class BenchRun
{
public:
    BenchRun(const BenchPatch& patch, const BenchSettings& settings);

    /// One host block; returns a sample so the work can't be optimised away.
    float block();

    [[nodiscard]] const lib::Synth& synth() const noexcept
    {
        return *engine;
    }
    [[nodiscard]] std::size_t activeNotes() const noexcept
    {
        return engine->voices().activeNotes();
    }
    [[nodiscard]] std::size_t activeVoices() const noexcept
    {
        return engine->voices().activeVoices();
    }
    /// The last block's output.
    [[nodiscard]] const Buffer& output() const noexcept
    {
        return out;
    }

private:
    std::unique_ptr<lib::Synth> engine;
    std::vector<Automation> automation;
    std::vector<lib::EngineEvent> events; ///< one block's, reserved
    Buffer out;
    double rate = 48000.0;
    std::size_t blockSize = 512;
    std::size_t time = 0; ///< host samples since the run began
};

} // namespace anoesis::test::render
