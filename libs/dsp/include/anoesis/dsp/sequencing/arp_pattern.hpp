// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/math/random.hpp>
#include <anoesis/dsp/sequencing/arp_modes.hpp>
#include <anoesis/dsp/sequencing/held_notes.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

/// The arpeggiator's pattern (M1.6 task 2, decided 2026-11-27;
/// docs/dsp/arpeggiator-pattern.md): given the keys held at a step, the
/// notes that step plays. The clock (task 3) calls next() once per step and
/// start() at a sequence's start; an external clock and reset (R1's Rack
/// module) can drive it the same way.
///
/// - **Octave** (1-4) expands the set note-major: every key, then every key
///   an octave up (C3 E3 G3 C4 E4 G4). Up/Down turns at the top of the top
///   octave, and Ordered repeats the press order in each octave. The step
///   modes ignore it.
/// - **Wrap** (0-16) restarts the pattern at position 0 every N steps
///   played, whatever the pattern's length. 0 is off: each mode's own
///   length, 16 steps in the step modes. Random has no position, so Wrap
///   doesn't apply to it.
/// - **Random** is an independent uniform draw over the expanded set at each
///   step (Lemire's multiply-shift of 32 random bits), from the pattern's
///   own generator: reset() restarts it from its seed, start() doesn't.
/// - **Step** plays the newest key held plus the step's transpose; **Chord**
///   plays every held key plus the transpose, lowest first.
/// - **A changing set continues by index**: the next position of the old
///   cycle, modulo the new cycle's length (continued(), the one function M1.13
///   would replace to continue by pitch).
/// - **A note outside 0-127 is skipped**: that step is a rest, and in Chord
///   only that note is dropped. Each note carries its key's velocity.
///
/// The settings are read at every step. No allocation; real-time safe.
/// Doc: docs/dsp/arpeggiator-pattern.md
namespace anoesis::dsp::sequencing
{

/// The step sequencer's steps.
inline constexpr std::size_t stepCount = 16;
/// Octave's largest value.
inline constexpr std::size_t maxOctaves = 4;
/// Wrap's largest value.
inline constexpr std::size_t maxWrap = 16;

/// The controls the pattern reads (task 4 owns their parameters).
struct PatternSettings
{
    ArpMode mode = ArpMode::up;
    std::size_t octaves = 1; ///< 1-4 (held to that range)
    std::size_t wrap = 0;    ///< 0 (off) to 16 (above 16 is 16)
    /// Each step's transpose, in semitones (the step modes).
    std::array<int, stepCount> transpose{};
};

/// One note of a step.
struct StepNote
{
    int key = 0;
    int velocity = 127;
};

/// One step's notes: none (a rest), one, or a chord of up to every key.
struct StepNotes
{
    std::array<StepNote, keyCount> notes{};
    std::size_t count = 0;

    [[nodiscard]] std::span<const StepNote> view() const noexcept
    {
        return std::span{notes}.first(count);
    }

    /// Adds `key` unless it is outside 0-127 (a skipped note).
    void add(int key, int velocity) noexcept
    {
        if (key >= 0 && std::cmp_less(key, keyCount) && count < notes.size())
        {
            notes[count] = {.key = key, .velocity = velocity};
            ++count;
        }
    }
};

class Pattern
{
public:
    explicit Pattern(std::uint64_t seed = 0) noexcept : random(seed) {}

    /// As prepared: a new sequence, and Random's stream from its seed.
    void reset() noexcept
    {
        random.reset();
        start();
    }

    /// A new sequence: position 0 and Wrap's count next. Random's stream
    /// goes on, so the draws don't repeat from one sequence to the next.
    void start() noexcept
    {
        played = 0;
        nextPosition = 0;
        sinceWrap = 0;
    }

    /// Steps played since start() (rests included).
    [[nodiscard]] std::uint64_t steps() const noexcept
    {
        return played;
    }

    /// The notes of the next step from `held`, into `out`. An empty set plays
    /// nothing and leaves the pattern where it was (the clock ends a
    /// sequence before that happens).
    void next(const HeldNotes& held, const PatternSettings& s, StepNotes& out) noexcept
    {
        out.count = 0;
        if (held.empty())
        {
            return;
        }
        const auto& row = modeRow(s.mode);
        switch (row.kind)
        {
        case ModeKind::pitchWalk:
        case ModeKind::pressWalk:
            walk(held, s, row, out);
            break;
        case ModeKind::random:
            draw(held, s, out);
            break;
        case ModeKind::step:
        case ModeKind::chord:
            sequence(held, s, row, out);
            break;
        }
        ++played;
    }

private:
    [[nodiscard]] static std::size_t octavesOf(const PatternSettings& s) noexcept
    {
        if (s.octaves < 1)
        {
            return 1;
        }
        return s.octaves > maxOctaves ? maxOctaves : s.octaves;
    }

    [[nodiscard]] static std::size_t wrapOf(const PatternSettings& s) noexcept
    {
        return s.wrap > maxWrap ? maxWrap : s.wrap;
    }

    /// Where the pattern goes on in a cycle of `length`: by index, the old
    /// cycle's next position, modulo the new length. For a set that hasn't
    /// changed, that is simply the next position. (By pitch, M1.13's
    /// alternative, would replace this function: it needs the last note's
    /// place in the cycle's own order and its direction.)
    [[nodiscard]] std::size_t continued(std::size_t length) const noexcept
    {
        return nextPosition % length;
    }

    /// This step's position in a cycle of `length`, under Wrap.
    [[nodiscard]] std::size_t position(const PatternSettings& s, std::size_t length) noexcept
    {
        auto p = continued(length);
        const auto wrap = wrapOf(s);
        if (wrap != 0 && sinceWrap >= wrap)
        {
            p = 0;
            sinceWrap = 0;
        }
        nextPosition = (p + 1) % length;
        ++sinceWrap;
        return p;
    }

    /// Up, Down, the turns and Ordered: the expanded note at this position.
    void walk(const HeldNotes& held, const PatternSettings& s, const ModeRow& row, StepNotes& out) noexcept
    {
        const auto keys = held.size();
        const auto n = keys * octavesOf(s);
        const auto e = row.index(position(s, row.length(n)), n);
        const int base = row.kind == ModeKind::pressWalk ? held.pressed(e % keys) : held.sorted(e % keys);
        out.add(base + (12 * static_cast<int>(e / keys)), held.velocityOf(base));
    }

    /// Random: a uniform draw over the expanded set, in pitch order.
    void draw(const HeldNotes& held, const PatternSettings& s, StepNotes& out) noexcept
    {
        const auto keys = held.size();
        const auto e = uniform(keys * octavesOf(s));
        const int base = held.sorted(e % keys);
        out.add(base + (12 * static_cast<int>(e / keys)), held.velocityOf(base));
    }

    /// Step and Chord: the step's transpose on the newest key, or on every key.
    void sequence(const HeldNotes& held, const PatternSettings& s, const ModeRow& row, StepNotes& out) noexcept
    {
        const int offset = s.transpose[position(s, stepCount)];
        if (row.kind == ModeKind::step)
        {
            const int base = held.newest();
            out.add(base + offset, held.velocityOf(base));
            return;
        }
        held.forEachSorted([&](int base) { out.add(base + offset, held.velocityOf(base)); });
    }

    /// A uniform integer in [0, n), n >= 1: the high 32 bits of 32 random
    /// bits times n (Lemire's multiply-shift, without the rejection step;
    /// its bias is below n / 2^32).
    [[nodiscard]] std::size_t uniform(std::size_t n) noexcept
    {
        return static_cast<std::size_t>((static_cast<std::uint64_t>(random.nextUint32()) * n) >> 32U);
    }

    Random random;
    std::uint64_t played = 0;
    std::size_t nextPosition = 0;
    std::size_t sinceWrap = 0;
};

} // namespace anoesis::dsp::sequencing
