// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.10 task 5, stage 1 (docs/interop/init-patch.md): the init patch's
// candidates, the six representative patches of tests/render as presets, and
// the factory bank's candidates, on task 4's processor, unchanged.
//
// - **The init patch's candidates:** the table's defaults as built (V9's
//   hypothesis), and the evidence's (Polyphony 3, the chorus in Dual), each a
//   patch built from initPatch() with rows set by ID in their own units.
// - **The representative patches as presets:** each benchmark patch's engine
//   settings (tests/render/bench_patches.cpp) turned back into host values,
//   row by row, through the table's own laws: a row whose law gives the
//   setting to the bit is exact, else the nearest. The processor then plays
//   the preset beside the engine playing the patch, both at seed 1.
// - **The factory bank:** the init patch and the six as one sub-bank of a
//   bank file, the other slots the init preset, written whole or with only
//   the slots that aren't.

#pragma once

#include "bench_patches.hpp"
#include "render_case.hpp"

#include <anoesis/dsp/engine/engine_event.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace anoesis::test::init_patch
{

namespace io = anoesis::interop;
namespace lib = anoesis::dsp::engine;

// ---------------------------------------------------------------------------
// The init patch.

/// A row set by ID in its own units (the panel's, as the table's range).
struct RowValue
{
    std::string_view id;
    float value = 0.0f;
};

struct InitCandidate
{
    std::string_view name;
    std::string_view about;
    std::vector<RowValue> changes; ///< from the table's defaults
};

/// "as built" (no change) and "the evidence" (Polyphony 3, Chorus Mode Dual).
[[nodiscard]] std::vector<InitCandidate> initCandidates();

/// initPatch() with the candidate's rows set.
[[nodiscard]] io::Patch candidatePatch(const InitCandidate& c);

/// What the inventory says of a row's default: its group of rows, the
/// default as the table has it, the verdict and the questions.
struct DefaultCheck
{
    std::string_view rows;    ///< the rows, by ID prefix or a list
    std::string_view verdict; ///< "confirmed", "changed by the evidence", "a placeholder", "ours"
    std::string_view sources;
};

/// The row-by-row check, grouped (each row of the table falls in exactly
/// one group, checked by the test).
[[nodiscard]] std::span<const DefaultCheck> defaultChecks();
/// The group a row falls in: the first whose `rows` matches its ID.
[[nodiscard]] std::size_t checkOf(std::string_view id);

// ---------------------------------------------------------------------------
// Engine settings back to host values.

/// One engine input the inversion couldn't give to the bit, or that another
/// setting moved (a row feeding several outputs).
struct Miss
{
    lib::Param param = lib::Param::cutoff;
    std::uint8_t index = 0;
    float wanted = 0.0f;
    float got = 0.0f;
    std::string why;
};

struct Inversion
{
    io::Patch patch;
    std::size_t settings = 0; ///< engine settings asked for
    std::size_t exact = 0;    ///< given to the bit by a row or a menu
    std::size_t notARow = 0;  ///< no row reaches it (an exclusion, or a fixed source)
    std::vector<Miss> misses; ///< neither: the nearest, or moved by another setting
};

/// What a fresh Synth holds where the table's init patch differs, beyond the
/// oscillators' Voices (which every benchmark patch sets): the LFOs' Sync
/// off, the delay's and the arpeggiator's on, the phaser's LFO at list entry
/// 12, the delay's times at entry 8 (effects_stage.hpp, synth.hpp,
/// arp_clock.hpp); and, since the decision, 16 voices and the chorus in
/// Single. A benchmark patch leans on them where it doesn't set them. The
/// effects' own settings differ too (five mixes, the compressor's threshold,
/// ratio and attack: the init-patch benchmark patch), but each is heard only
/// with its effect on, and every benchmark patch that turns one on sets them.
[[nodiscard]] std::vector<render::Setting> freshContext();

/// A benchmark patch as a preset's patch: the fresh context, then its
/// settings, inverted over the init patch as built.
[[nodiscard]] Inversion benchAsPreset(const render::BenchPatch& patch);

/// `settings` (the engine's own units, in order, later ones winning) as a
/// patch over `base`: each through the row its output reads, the
/// modulation's sources and destinations through the cells.
[[nodiscard]] Inversion invert(std::span<const render::Setting> settings, const io::Patch& base);

// ---------------------------------------------------------------------------
// Rendering.

struct Rendered
{
    std::vector<float> left;
    std::vector<float> right;
};

struct Play
{
    std::vector<int> keys; ///< pressed at the start, velocity 100, channel 0
    double heldSeconds = 1.0;
    double tailSeconds = 0.5;
    double bpm = 120.0;
    double sampleRate = 48000.0;
    int block = 512;
};

/// The engine alone, as BenchRun sets it up: a fresh Synth at `seed`, the
/// settings set before prepare(), drift 0, 1x.
[[nodiscard]] Rendered renderEngine(std::span<const render::Setting> settings, std::uint64_t seed, const Play& play);
/// The processor at `seed`, earlier settings (drift 0, 1x), the patch loaded
/// before its first block, a host at `play.bpm`.
/// With `blockMicros`, each processBlock()'s time in microseconds.
[[nodiscard]] Rendered renderProcessor(const io::Patch& patch, std::uint64_t seed, const Play& play,
                                       std::vector<double>* blockMicros = nullptr);

struct Difference
{
    std::size_t samples = 0;   ///< per channel
    std::size_t differing = 0; ///< samples (either channel) whose bits differ
    float maxAbs = 0.0f;
    double peakDb = -200.0;       ///< of `b`, dBFS
    double rmsDb = -200.0;        ///< of `b`, dBFS
    double differenceDb = -200.0; ///< the difference's RMS against `b`'s, dB
};

[[nodiscard]] Difference compare(const Rendered& a, const Rendered& b);
[[nodiscard]] double peakDb(const Rendered& r);
[[nodiscard]] double rmsDb(const Rendered& r);

// ---------------------------------------------------------------------------
// The factory content.

/// A factory example: its preset's metadata and the benchmark patch it
/// comes from (none: the init patch).
struct Example
{
    std::string_view benchName; ///< empty for the init patch
    std::string_view name;
    std::string_view category;
    std::string_view comment;
};

/// The init patch, then five of the benchmark patches, in its order.
[[nodiscard]] std::span<const Example> examples();

/// The examples as presets: the init patch's, then each benchmark patch as
/// benchAsPreset() gives it.
[[nodiscard]] std::vector<io::Preset> examplePresets(std::span<const render::BenchPatch> patches);

/// A bank: sub-bank 1 "Examples" holding the presets from slot 1, every
/// other slot the init preset.
[[nodiscard]] io::Bank factoryBank(std::span<const io::Preset> presets);

/// The bank file's text whole (every slot), or with only the slots that
/// aren't the init preset.
[[nodiscard]] std::string bankText(const io::Bank& bank, bool onlyNotInit);

} // namespace anoesis::test::init_patch
