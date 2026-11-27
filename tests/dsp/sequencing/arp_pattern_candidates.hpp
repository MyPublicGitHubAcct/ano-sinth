// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The arpeggiator's pattern, stage 1 (M1.6 task 2; docs/dsp/arpeggiator-pattern.md).
//
// A prototype of the pattern with every candidate as a setting, so each can be
// listed, rendered through the real VoiceAllocator and diffed:
//
// - HeldNotes: the held-note set, fixed capacity (one entry per MIDI key),
//   in pitch order (a 128-bit set) and press order (a list);
// - the 10 modes as rows of a constexpr registry placed by their enum values
//   (as the modulation registries are), each a function of the set and a
//   position in its cycle;
// - Pattern: the position from the step counter (Wrap, and the rule for a
//   changing set), Random's draws, and the step modes' base note;
// - Arp: a stand-in clock (task 3 builds the real one): step k of a sequence
//   at start + k x step, its notes off at the gate, the sequence's start and
//   end, and the events it sends to a VoiceAllocator, at exact samples, so
//   the output doesn't depend on the host's blocks.
//
// Nothing here allocates. The candidates:
//
// - Turns: which Up/Down variant repeats the top and bottom notes;
// - OctaveOrder: note-major (C3 E3 G3 C4 E4 G4) or octave-major (C3 C4 E3 ...);
// - WrapCount: Wrap restarts the pattern every N steps, or only shortens it;
// - RandomDraw: an independent draw, one that never repeats, a shuffle, a walk;
//   and whether Wrap repeats Random's draws;
// - StepBase: the key Step plays from (newest, lowest, highest, oldest), and
//   StepOctaves (Octave ignored in the step modes, or a pass per octave);
// - Continuation: when the set changes, by counter (the position is the step
//   counter modulo the cycle, a pure function), by index (the position goes
//   on from where it was), by pitch (the note after the last one played), or
//   restart;
// - LastNote: the last note ends at its gate, or when the last key goes up;
// - Silence: when an empty set ends a sequence: after each event, after all
//   the events at a sample, or only if it is still empty at the next step;
// - gather: samples a sequence's first step waits for the rest of a chord;
// - OutOfRange: a note past MIDI 0-127 clamped, skipped, or folded by octaves.

#pragma once

#include <anoesis/dsp/math/random.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>

namespace anoesis::test::arp_pattern
{

namespace dsp = anoesis::dsp;

inline constexpr std::size_t keyCount = 128;
inline constexpr std::size_t stepCount = 16;
inline constexpr std::size_t maxOctaves = 4;
inline constexpr std::size_t maxExpanded = keyCount * maxOctaves;

// --- The held-note set ---------------------------------------------------------------------------

/// The keys held now: each at most once, with its velocity, in pitch order
/// and in the order they were pressed. A key pressed again while held moves
/// to the end of the press order and takes the new velocity.
class HeldNotes
{
public:
    void press(int key, int velocity) noexcept
    {
        if (key < 0 || std::cmp_greater_equal(key, keyCount))
        {
            return;
        }
        remove(key);
        const auto k = static_cast<std::size_t>(key);
        bits[k / 64] |= std::uint64_t{1} << (k % 64);
        order[count] = static_cast<std::uint8_t>(key);
        ++count;
        velocities[k] = static_cast<std::uint8_t>(std::clamp(velocity, 1, 127));
    }

    void release(int key) noexcept
    {
        if (key >= 0 && std::cmp_less(key, keyCount))
        {
            remove(key);
        }
    }

    void clear() noexcept
    {
        bits = {};
        count = 0;
    }

    [[nodiscard]] std::size_t size() const noexcept
    {
        return count;
    }
    [[nodiscard]] bool empty() const noexcept
    {
        return count == 0;
    }
    [[nodiscard]] bool contains(int key) const noexcept
    {
        if (key < 0 || std::cmp_greater_equal(key, keyCount))
        {
            return false;
        }
        const auto k = static_cast<std::size_t>(key);
        return ((bits[k / 64] >> (k % 64)) & 1U) != 0;
    }

    /// The i-th lowest key (i < size()).
    [[nodiscard]] int sorted(std::size_t i) const noexcept
    {
        for (std::size_t w = 0; w < bits.size(); ++w)
        {
            auto word = bits[w];
            const auto inWord = static_cast<std::size_t>(std::popcount(word));
            if (i < inWord)
            {
                for (std::size_t j = 0; j < i; ++j)
                {
                    word &= word - 1;
                }
                return static_cast<int>((w * 64) + static_cast<std::size_t>(std::countr_zero(word)));
            }
            i -= inWord;
        }
        return -1;
    }

    /// The i-th key in press order (i < size()).
    [[nodiscard]] int pressed(std::size_t i) const noexcept
    {
        return order[i];
    }

    /// The most recently pressed key still held, or -1.
    [[nodiscard]] int newest() const noexcept
    {
        return count == 0 ? -1 : order[count - 1];
    }

    [[nodiscard]] int velocityOf(int key) const noexcept
    {
        return velocities[static_cast<std::size_t>(key)];
    }

    /// The same keys in the same press order (velocities aside).
    [[nodiscard]] bool sameAs(const HeldNotes& other) const noexcept
    {
        return bits == other.bits && count == other.count &&
               std::equal(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(count), other.order.begin());
    }

private:
    void remove(int key) noexcept
    {
        if (!contains(key))
        {
            return;
        }
        const auto k = static_cast<std::size_t>(key);
        bits[k / 64] &= ~(std::uint64_t{1} << (k % 64));
        const auto held = std::span{order}.first(count);
        const auto it = std::ranges::find(held, static_cast<std::uint8_t>(key));
        std::copy(it + 1, held.end(), it);
        --count;
    }

    std::array<std::uint64_t, 2> bits{};
    std::array<std::uint8_t, keyCount> order{};
    std::array<std::uint8_t, keyCount> velocities{};
    std::size_t count = 0;
};

// --- The settings and the candidates -------------------------------------------------------------

/// The modes, in the demo's menu order (AR1).
enum class Mode : std::uint8_t
{
    up,
    down,
    upDown,
    upDown2,
    downUp,
    downUp2,
    random,
    ordered,
    step,
    chord,
};
inline constexpr std::size_t modeCount = 10;

enum class Turns : std::uint8_t
{
    plainSkipsEnds,   ///< Up/Down: 2n - 2 steps; Up/Down2: 2n (the top and bottom repeated)
    plainRepeatsEnds, ///< the reverse
};
enum class OctaveOrder : std::uint8_t
{
    noteMajor,   ///< every key, then every key an octave up
    octaveMajor, ///< each key in every octave before the next key
};
enum class WrapCount : std::uint8_t
{
    restarts,     ///< the pattern restarts every Wrap steps, whatever its length
    shortensOnly, ///< Wrap only cuts a longer pattern short
};
enum class RandomDraw : std::uint8_t
{
    independent, ///< a uniform draw at each step
    noRepeat,    ///< a uniform draw among the others
    shuffle,     ///< every note once per cycle, in a random order
    walk,        ///< one place up or down
};
enum class StepBase : std::uint8_t
{
    newest,
    lowest,
    highest,
    oldest,
};
enum class StepOctaves : std::uint8_t
{
    ignored,
    passes, ///< the 16 steps once per octave, each pass an octave up
};
enum class Continuation : std::uint8_t
{
    byCounter, ///< position = step counter mod the cycle (a pure function)
    byIndex,   ///< the position goes on from where it was
    byPitch,   ///< the note after the last one played, in its direction
    restart,   ///< the pattern's first note at the first step after a change
};
enum class LastNote : std::uint8_t
{
    atGate,    ///< every note ends at its gate
    atRelease, ///< ... or when the last key goes up, if sooner
};
enum class Silence : std::uint8_t
{
    perEvent,      ///< empty after any event ends the sequence
    perSample,     ///< empty after every event at a sample ends it
    untilNextStep, ///< it ends only if still empty at the next step
};
enum class OutOfRange : std::uint8_t
{
    clamp,
    skip,
    fold,
};

struct Settings
{
    Mode mode = Mode::up;
    std::size_t octaves = 1; ///< 1-4
    std::size_t wrap = 0;    ///< 0 (off) to 16
    std::array<int, stepCount> transpose{};
    Turns turns = Turns::plainSkipsEnds;
    OctaveOrder octaveOrder = OctaveOrder::noteMajor;
    WrapCount wrapCount = WrapCount::restarts;
    RandomDraw randomDraw = RandomDraw::independent;
    bool wrapRepeatsRandom = false;
    StepBase stepBase = StepBase::newest;
    StepOctaves stepOctaves = StepOctaves::ignored;
    Continuation continuation = Continuation::byIndex;
    LastNote lastNote = LastNote::atGate;
    Silence silence = Silence::perSample;
    std::size_t gather = 0; ///< samples the first step waits
    OutOfRange outOfRange = OutOfRange::skip;
};

// --- The mode registry ---------------------------------------------------------------------------

enum class ModeKind : std::uint8_t
{
    sorted,  ///< a walk over the keys in pitch order
    ordered, ///< ... in press order
    random,
    step,  ///< one base key plus each step's transpose
    chord, ///< every key plus each step's transpose
};

/// A mode: its kind, and for the walks, the cycle's length for n expanded
/// notes, the expanded index at position p, and whether position p is on
/// the way up. `repeats`: the turn's top and bottom notes are played twice.
struct ModeRow
{
    Mode mode;
    const char* key;
    ModeKind kind;
    std::size_t (*length)(std::size_t n, bool repeats) noexcept;
    std::size_t (*index)(std::size_t p, std::size_t n, bool repeats) noexcept;
    bool (*ascending)(std::size_t p, std::size_t n) noexcept;
    bool turns; ///< Up/Down or Down/Up: the Turns reading applies
    bool plain; ///< the variant without "2"
};

namespace detail
{

[[nodiscard]] constexpr std::size_t straightLength(std::size_t n, bool /*repeats*/) noexcept
{
    return std::max<std::size_t>(n, 1);
}
[[nodiscard]] constexpr std::size_t turnLength(std::size_t n, bool repeats) noexcept
{
    if (repeats)
    {
        return std::max<std::size_t>(2 * n, 1);
    }
    return n <= 1 ? 1 : (2 * n) - 2;
}
[[nodiscard]] constexpr std::size_t upIndex(std::size_t p, std::size_t /*n*/, bool /*repeats*/) noexcept
{
    return p;
}
[[nodiscard]] constexpr std::size_t downIndex(std::size_t p, std::size_t n, bool /*repeats*/) noexcept
{
    return n - 1 - p;
}
[[nodiscard]] constexpr std::size_t upDownIndex(std::size_t p, std::size_t n, bool repeats) noexcept
{
    if (p < n)
    {
        return p;
    }
    return repeats ? (2 * n) - 1 - p : (2 * n) - 2 - p;
}
[[nodiscard]] constexpr std::size_t downUpIndex(std::size_t p, std::size_t n, bool repeats) noexcept
{
    return n - 1 - upDownIndex(p, n, repeats);
}
[[nodiscard]] constexpr bool alwaysUp(std::size_t /*p*/, std::size_t /*n*/) noexcept
{
    return true;
}
[[nodiscard]] constexpr bool alwaysDown(std::size_t /*p*/, std::size_t /*n*/) noexcept
{
    return false;
}
[[nodiscard]] constexpr bool upFirst(std::size_t p, std::size_t n) noexcept
{
    return p < n;
}
[[nodiscard]] constexpr bool downFirst(std::size_t p, std::size_t n) noexcept
{
    return p >= n;
}

} // namespace detail

inline constexpr std::array<ModeRow, modeCount> modeRows{
    ModeRow{
        .mode = Mode::up,
        .key = "up",
        .kind = ModeKind::sorted,
        .length = detail::straightLength,
        .index = detail::upIndex,
        .ascending = detail::alwaysUp,
        .turns = false,
        .plain = true,
    },
    ModeRow{
        .mode = Mode::down,
        .key = "down",
        .kind = ModeKind::sorted,
        .length = detail::straightLength,
        .index = detail::downIndex,
        .ascending = detail::alwaysDown,
        .turns = false,
        .plain = true,
    },
    ModeRow{
        .mode = Mode::upDown,
        .key = "up_down",
        .kind = ModeKind::sorted,
        .length = detail::turnLength,
        .index = detail::upDownIndex,
        .ascending = detail::upFirst,
        .turns = true,
        .plain = true,
    },
    ModeRow{
        .mode = Mode::upDown2,
        .key = "up_down_2",
        .kind = ModeKind::sorted,
        .length = detail::turnLength,
        .index = detail::upDownIndex,
        .ascending = detail::upFirst,
        .turns = true,
        .plain = false,
    },
    ModeRow{
        .mode = Mode::downUp,
        .key = "down_up",
        .kind = ModeKind::sorted,
        .length = detail::turnLength,
        .index = detail::downUpIndex,
        .ascending = detail::downFirst,
        .turns = true,
        .plain = true,
    },
    ModeRow{
        .mode = Mode::downUp2,
        .key = "down_up_2",
        .kind = ModeKind::sorted,
        .length = detail::turnLength,
        .index = detail::downUpIndex,
        .ascending = detail::downFirst,
        .turns = true,
        .plain = false,
    },
    ModeRow{
        .mode = Mode::random,
        .key = "random",
        .kind = ModeKind::random,
        .length = detail::straightLength,
        .index = detail::upIndex,
        .ascending = detail::alwaysUp,
        .turns = false,
        .plain = true,
    },
    ModeRow{
        .mode = Mode::ordered,
        .key = "ordered",
        .kind = ModeKind::ordered,
        .length = detail::straightLength,
        .index = detail::upIndex,
        .ascending = detail::alwaysUp,
        .turns = false,
        .plain = true,
    },
    ModeRow{
        .mode = Mode::step,
        .key = "step",
        .kind = ModeKind::step,
        .length = detail::straightLength,
        .index = detail::upIndex,
        .ascending = detail::alwaysUp,
        .turns = false,
        .plain = true,
    },
    ModeRow{
        .mode = Mode::chord,
        .key = "chord",
        .kind = ModeKind::chord,
        .length = detail::straightLength,
        .index = detail::upIndex,
        .ascending = detail::alwaysUp,
        .turns = false,
        .plain = true,
    },
};

[[nodiscard]] constexpr bool rowsPlacedByEnum() noexcept
{
    for (std::size_t i = 0; i < modeCount; ++i)
    {
        if (static_cast<std::size_t>(modeRows[i].mode) != i)
        {
            return false;
        }
    }
    return true;
}
static_assert(rowsPlacedByEnum(), "each mode's row sits at its enum value");

[[nodiscard]] constexpr const ModeRow& rowOf(Mode mode) noexcept
{
    return modeRows[static_cast<std::size_t>(mode)];
}

/// Whether a Turns mode's top and bottom notes repeat under a reading.
[[nodiscard]] constexpr bool repeatsEnds(const ModeRow& row, Turns turns) noexcept
{
    if (!row.turns)
    {
        return false;
    }
    return row.plain == (turns == Turns::plainRepeatsEnds);
}

// --- The pattern ---------------------------------------------------------------------------------

struct StepNote
{
    int key = 0;
    int velocity = 127;
};

/// One step's notes: none (a rest, or every note out of range), one, or a
/// chord.
struct StepNotes
{
    std::array<StepNote, keyCount> notes{};
    std::size_t count = 0;

    void add(int key, int velocity) noexcept
    {
        if (count < notes.size())
        {
            notes[count] = {.key = key, .velocity = velocity};
            ++count;
        }
    }
    [[nodiscard]] std::span<const StepNote> view() const noexcept
    {
        return std::span{notes}.first(count);
    }
};

/// The held key an expanded index comes from (n = keys x octaves), and its
/// note there.
struct Expanded
{
    int base = 0;
    int key = 0;
    /// Its place in the cycle's own order: (octave, key) note-major, (key,
    /// octave) octave-major. Pitch order only while the keys span less
    /// than an octave.
    std::size_t place = 0;
};

[[nodiscard]] inline Expanded expanded(const HeldNotes& held, bool byPress, std::size_t e, std::size_t octaves,
                                       OctaveOrder order) noexcept
{
    const auto keys = held.size();
    const auto i = order == OctaveOrder::noteMajor ? e % keys : e / octaves;
    const auto octave = order == OctaveOrder::noteMajor ? e / keys : e % octaves;
    const int base = byPress ? held.pressed(i) : held.sorted(i);
    const auto b = static_cast<std::size_t>(base);
    return {
        .base = base,
        .key = base + (12 * static_cast<int>(octave)),
        .place = order == OctaveOrder::noteMajor ? (octave * keyCount) + b : (b * maxOctaves) + octave,
    };
}

/// A note past MIDI 0-127, as the setting says: -1 when skipped.
[[nodiscard]] constexpr int inRange(int key, OutOfRange rule) noexcept
{
    if (key >= 0 && key <= 127)
    {
        return key;
    }
    switch (rule)
    {
    case OutOfRange::clamp:
        return std::clamp(key, 0, 127);
    case OutOfRange::fold:
        while (key > 127)
        {
            key -= 12;
        }
        while (key < 0)
        {
            key += 12;
        }
        return key;
    case OutOfRange::skip:
        break;
    }
    return -1;
}

/// The pattern: given the set at each step, the notes to play. One per
/// arpeggiator; next() once per step, in order.
class Pattern
{
public:
    explicit Pattern(std::uint64_t seed) noexcept : random(seed) {}

    /// As prepared: a fresh sequence and the random stream from its seed.
    void reset() noexcept
    {
        random.reset();
        start();
    }

    /// A sequence from silence: step 0 next. The random stream goes on.
    void start() noexcept
    {
        counter = 0;
        pointer = 0;
        sinceWrap = 0;
        hasPrevious = false;
        lastKey = -1;
        lastUp = true;
        lastIndex = 0;
        hasLastIndex = false;
        shuffleLength = 0;
        shufflePosition = 0;
        wrapStart = random;
    }

    /// Steps played since start().
    [[nodiscard]] std::uint64_t steps() const noexcept
    {
        return counter;
    }

    /// The notes of the next step from `held` (not empty).
    void next(const HeldNotes& held, const Settings& s, StepNotes& out) noexcept
    {
        out.count = 0;
        const bool changed = hasPrevious && !held.sameAs(previous);
        previous = held;
        hasPrevious = true;
        const auto& row = rowOf(s.mode);
        switch (row.kind)
        {
        case ModeKind::sorted:
        case ModeKind::ordered:
            walk(held, s, row, changed, out);
            break;
        case ModeKind::random:
            draw(held, s, changed, out);
            break;
        case ModeKind::step:
        case ModeKind::chord:
            sequence(held, s, row, changed, out);
            break;
        }
        ++counter;
    }

    /// The cycle's length for this set (a walk's, or the step modes').
    [[nodiscard]] static std::size_t cycleLength(const HeldNotes& held, const Settings& s) noexcept
    {
        const auto& row = rowOf(s.mode);
        if (row.kind == ModeKind::step || row.kind == ModeKind::chord)
        {
            return stepCount * (s.stepOctaves == StepOctaves::passes ? octavesOf(s) : 1);
        }
        return row.length(held.size() * octavesOf(s), repeatsEnds(row, s.turns));
    }

private:
    [[nodiscard]] static std::size_t octavesOf(const Settings& s) noexcept
    {
        return std::clamp<std::size_t>(s.octaves, 1, maxOctaves);
    }
    [[nodiscard]] static std::size_t wrapOf(const Settings& s, std::size_t length) noexcept
    {
        const auto w = std::min<std::size_t>(s.wrap, stepCount);
        if (w == 0)
        {
            return 0;
        }
        return s.wrapCount == WrapCount::shortensOnly ? std::min(w, length) : w;
    }

    /// The position in a cycle of `length` for this step.
    [[nodiscard]] std::size_t position(const Settings& s, std::size_t length, bool changed,
                                       std::size_t pitchPosition) noexcept
    {
        const auto wrap = wrapOf(s, length);
        if (s.continuation == Continuation::byCounter)
        {
            const auto c = static_cast<std::size_t>(counter);
            return (wrap == 0 ? c : c % wrap) % length;
        }
        std::size_t p = pointer % length;
        if (changed && s.continuation == Continuation::restart)
        {
            p = 0;
            sinceWrap = 0;
        }
        else if (changed && s.continuation == Continuation::byPitch && pitchPosition < length)
        {
            p = pitchPosition;
        }
        if (wrap != 0 && sinceWrap >= wrap)
        {
            p = 0;
            sinceWrap = 0;
        }
        pointer = (p + 1) % length;
        ++sinceWrap;
        return p;
    }

    void walk(const HeldNotes& held, const Settings& s, const ModeRow& row, bool changed, StepNotes& out) noexcept
    {
        const bool byPress = row.kind == ModeKind::ordered;
        const auto octaves = octavesOf(s);
        const auto n = held.size() * octaves;
        const bool repeats = repeatsEnds(row, s.turns);
        const auto length = row.length(n, repeats);
        std::size_t pitchPosition = length;
        if (changed && s.continuation == Continuation::byPitch && !byPress && lastKey >= 0)
        {
            pitchPosition = successor(held, s, row, n, length, repeats);
        }
        const auto p = position(s, length, changed, pitchPosition);
        const auto e = row.index(p, n, repeats);
        const auto note = expanded(held, byPress, e, octaves, s.octaveOrder);
        lastKey = note.key;
        lastPlace = note.place;
        lastUp = row.ascending(p, n);
        const int played = inRange(note.key, s.outOfRange);
        if (played >= 0)
        {
            out.add(played, held.velocityOf(note.base));
        }
    }

    /// By pitch: the first position on the last note's way (up or down)
    /// whose note is beyond it that way, in the cycle's own order (its
    /// place); if none, the first position of the other way (the turn);
    /// else 0. Comparing sounding pitches instead skips notes once the keys
    /// span more than an octave (note-major: D3 F4 G#4 D4 ... isn't
    /// monotonic).
    [[nodiscard]] std::size_t successor(const HeldNotes& held, const Settings& s, const ModeRow& row, std::size_t n,
                                        std::size_t length, bool repeats) const noexcept
    {
        const auto octaves = octavesOf(s);
        for (std::size_t p = 0; p < length; ++p)
        {
            if (row.ascending(p, n) != lastUp)
            {
                continue;
            }
            const auto place = expanded(held, false, row.index(p, n, repeats), octaves, s.octaveOrder).place;
            if (lastUp ? place > lastPlace : place < lastPlace)
            {
                return p;
            }
        }
        for (std::size_t p = 0; p < length; ++p)
        {
            if (row.ascending(p, n) != lastUp)
            {
                return p;
            }
        }
        return 0;
    }

    [[nodiscard]] std::size_t uniform(std::size_t n) noexcept
    {
        return static_cast<std::size_t>((static_cast<std::uint64_t>(random.nextUint32()) * n) >> 32U);
    }

    void draw(const HeldNotes& held, const Settings& s, bool changed, StepNotes& out) noexcept
    {
        const auto octaves = octavesOf(s);
        const auto n = held.size() * octaves;
        const auto wrap = std::min<std::size_t>(s.wrap, stepCount);
        if (s.wrapRepeatsRandom && wrap != 0 && counter % wrap == 0)
        {
            random = wrapStart;
            hasLastIndex = false;
            shuffleLength = 0;
        }
        if (hasLastIndex && lastIndex >= n)
        {
            lastIndex = n - 1;
        }
        std::size_t e = 0;
        switch (s.randomDraw)
        {
        case RandomDraw::independent:
            e = uniform(n);
            break;
        case RandomDraw::noRepeat:
            if (!hasLastIndex || n == 1)
            {
                e = uniform(n);
            }
            else
            {
                e = uniform(n - 1);
                e += e >= lastIndex ? 1 : 0;
            }
            break;
        case RandomDraw::shuffle:
            if (changed || shuffleLength != n || shufflePosition >= shuffleLength)
            {
                shuffleLength = n;
                shufflePosition = 0;
                for (std::size_t i = 0; i < n; ++i)
                {
                    shuffled[i] = static_cast<std::uint16_t>(i);
                }
                for (std::size_t i = n; i > 1; --i)
                {
                    std::swap(shuffled[i - 1], shuffled[uniform(i)]);
                }
            }
            e = shuffled[shufflePosition];
            ++shufflePosition;
            break;
        case RandomDraw::walk:
            if (!hasLastIndex)
            {
                e = uniform(n);
            }
            else if (n == 1)
            {
                e = 0;
            }
            else
            {
                const bool upward = (random.nextUint32() >> 31U) != 0;
                if (lastIndex == 0)
                {
                    e = 1;
                }
                else if (lastIndex == n - 1)
                {
                    e = n - 2;
                }
                else
                {
                    e = upward ? lastIndex + 1 : lastIndex - 1;
                }
            }
            break;
        }
        lastIndex = e;
        hasLastIndex = true;
        const auto note = expanded(held, false, e, octaves, OctaveOrder::noteMajor);
        lastKey = note.key;
        const int played = inRange(note.key, s.outOfRange);
        if (played >= 0)
        {
            out.add(played, held.velocityOf(note.base));
        }
    }

    [[nodiscard]] static int stepBase(const HeldNotes& held, StepBase base) noexcept
    {
        switch (base)
        {
        case StepBase::lowest:
            return held.sorted(0);
        case StepBase::highest:
            return held.sorted(held.size() - 1);
        case StepBase::oldest:
            return held.pressed(0);
        case StepBase::newest:
            break;
        }
        return held.newest();
    }

    void sequence(const HeldNotes& held, const Settings& s, const ModeRow& row, bool changed, StepNotes& out) noexcept
    {
        const auto length = cycleLength(held, s);
        const auto p = position(s, length, changed, length);
        const int offset = s.transpose[p % stepCount] + (12 * static_cast<int>(p / stepCount));
        if (row.kind == ModeKind::step)
        {
            const int base = stepBase(held, s.stepBase);
            const int played = inRange(base + offset, s.outOfRange);
            if (played >= 0)
            {
                out.add(played, held.velocityOf(base));
            }
            return;
        }
        for (std::size_t i = 0; i < held.size(); ++i)
        {
            const int base = held.sorted(i);
            const int played = inRange(base + offset, s.outOfRange);
            if (played >= 0)
            {
                out.add(played, held.velocityOf(base));
            }
        }
    }

    std::uint64_t counter = 0;
    std::size_t pointer = 0;
    std::size_t sinceWrap = 0;
    HeldNotes previous;
    bool hasPrevious = false;
    int lastKey = -1;
    std::size_t lastPlace = 0;
    bool lastUp = true;
    std::size_t lastIndex = 0;
    bool hasLastIndex = false;
    dsp::Random random;
    dsp::Random wrapStart;
    std::array<std::uint16_t, maxExpanded> shuffled{};
    std::size_t shuffleLength = 0;
    std::size_t shufflePosition = 0;
};

// --- A stand-in clock, into a VoiceAllocator ----------------------------------------------------

/// A key event at a sample offset within its block.
struct KeyEvent
{
    std::size_t offset = 0;
    bool on = true;
    int key = 60;
    int velocity = 100;
};

/// The stand-in clock (task 3 builds the real one): a step every `step`
/// samples from the sequence's start, each note off `gate` samples after
/// its onset (gate < step).
struct Timing
{
    std::size_t step = 6000; ///< 1/16 at 120 BPM, 48 kHz
    std::size_t gate = 3000; ///< Gate 50%
};

/// What a step played, for the report.
struct StepRecord
{
    std::uint64_t at = 0;
    std::uint64_t index = 0; ///< steps since the sequence's start
    StepNotes notes;
};

/// The voice events of one block, fixed capacity.
struct VoiceEvents
{
    std::array<dsp::VoiceEvent, 1024> events{};
    std::size_t count = 0;
    std::size_t overflow = 0;

    void add(const dsp::VoiceEvent& e) noexcept
    {
        if (count < events.size())
        {
            events[count] = e;
            ++count;
        }
        else
        {
            ++overflow;
        }
    }
    [[nodiscard]] std::span<const dsp::VoiceEvent> view() const noexcept
    {
        return std::span{events}.first(count);
    }
};

/// An observer for the steps played (the report's log); may be null.
class StepObserver
{
public:
    StepObserver() = default;
    StepObserver(const StepObserver&) = default;
    StepObserver& operator=(const StepObserver&) = default;
    StepObserver(StepObserver&&) = default;
    StepObserver& operator=(StepObserver&&) = default;
    virtual ~StepObserver() = default;
    virtual void stepPlayed(const StepRecord& record) = 0;
};

/// The arpeggiator with the stand-in clock: keys in, voice events out, at
/// exact samples counted from prepare()/reset().
class Arp
{
public:
    Arp(const Settings& settings, Timing timing, std::uint64_t seed) noexcept : s(settings), t(timing), pattern(seed) {}

    void reset() noexcept
    {
        pattern.reset();
        held.clear();
        sounding = {};
        soundingCount = 0;
        running = false;
        now = 0;
    }

    void setObserver(StepObserver* o) noexcept
    {
        observer = o;
    }

    [[nodiscard]] const Settings& settings() const noexcept
    {
        return s;
    }

    /// One block of n samples: `keys` sorted by offset; the voice events,
    /// sorted by offset, into `out` (cleared first).
    void process(std::size_t n, std::span<const KeyEvent> keys, VoiceEvents& out) noexcept
    {
        out.count = 0;
        const auto end = now + n;
        std::size_t k = 0;
        for (;;)
        {
            auto at = std::numeric_limits<std::uint64_t>::max();
            if (k < keys.size())
            {
                at = std::min<std::uint64_t>(at, now + std::min(keys[k].offset, n));
            }
            if (running)
            {
                at = std::min(at, nextStep);
            }
            for (std::size_t i = 0; i < soundingCount; ++i)
            {
                at = std::min(at, sounding[i].off);
            }
            if (at >= end)
            {
                break;
            }
            const auto offset = static_cast<std::size_t>(at - now);
            endNotes(at, offset, out);
            while (k < keys.size() && now + std::min(keys[k].offset, n) == at)
            {
                key(keys[k], at, offset, out);
                ++k;
            }
            if (s.silence != Silence::perEvent)
            {
                settle(at, offset, out);
            }
            if (running && nextStep == at)
            {
                step(at, offset, out);
            }
        }
        now = end;
    }

private:
    struct Sounding
    {
        int key = 0;
        std::uint64_t off = 0;
    };

    void endNotes(std::uint64_t at, std::size_t offset, VoiceEvents& out) noexcept
    {
        std::size_t kept = 0;
        for (std::size_t i = 0; i < soundingCount; ++i)
        {
            if (sounding[i].off == at)
            {
                out.add({.offset = offset, .kind = dsp::VoiceEventKind::noteOff, .value = sounding[i].key});
            }
            else
            {
                sounding[kept] = sounding[i];
                ++kept;
            }
        }
        soundingCount = kept;
    }

    void releaseAll(std::size_t offset, VoiceEvents& out) noexcept
    {
        for (std::size_t i = 0; i < soundingCount; ++i)
        {
            out.add({.offset = offset, .kind = dsp::VoiceEventKind::noteOff, .value = sounding[i].key});
        }
        soundingCount = 0;
    }

    void startSequence(std::uint64_t at) noexcept
    {
        running = true;
        sequenceStart = at;
        stepIndex = 0;
        nextStep = at + std::min(s.gather, t.step - 1);
        pattern.start();
    }

    void endSequence(std::size_t offset, VoiceEvents& out) noexcept
    {
        running = false;
        if (s.lastNote == LastNote::atRelease)
        {
            releaseAll(offset, out);
        }
    }

    void key(const KeyEvent& e, std::uint64_t at, std::size_t offset, VoiceEvents& out) noexcept
    {
        if (e.on)
        {
            held.press(e.key, e.velocity);
        }
        else
        {
            held.release(e.key);
        }
        if (s.silence == Silence::perEvent)
        {
            settle(at, offset, out);
        }
    }

    /// After a key event (or every event at a sample): an empty set ends the
    /// sequence (or, until the next step, may), and a key after silence
    /// starts one.
    void settle(std::uint64_t at, std::size_t offset, VoiceEvents& out) noexcept
    {
        if (held.empty())
        {
            if (s.lastNote == LastNote::atRelease)
            {
                releaseAll(offset, out);
            }
            if (running && s.silence != Silence::untilNextStep)
            {
                endSequence(offset, out);
            }
            return;
        }
        if (!running)
        {
            startSequence(at);
        }
    }

    void step(std::uint64_t at, std::size_t offset, VoiceEvents& out) noexcept
    {
        if (held.empty())
        {
            endSequence(offset, out);
            return;
        }
        record.at = at;
        record.index = stepIndex;
        pattern.next(held, s, record.notes);
        for (const auto& note : record.notes.view())
        {
            out.add(
                {.offset = offset, .kind = dsp::VoiceEventKind::noteOn, .value = note.key, .velocity = note.velocity});
            if (soundingCount < sounding.size())
            {
                sounding[soundingCount] = {.key = note.key, .off = at + t.gate};
                ++soundingCount;
            }
        }
        if (observer != nullptr)
        {
            observer->stepPlayed(record);
        }
        ++stepIndex;
        nextStep = sequenceStart + (stepIndex * t.step);
    }

    Settings s;
    Timing t;
    Pattern pattern;
    HeldNotes held;
    StepRecord record;
    std::array<Sounding, 256> sounding{};
    std::size_t soundingCount = 0;
    bool running = false;
    std::uint64_t sequenceStart = 0;
    std::uint64_t stepIndex = 0;
    std::uint64_t nextStep = 0;
    std::uint64_t now = 0;
    StepObserver* observer = nullptr;
};

} // namespace anoesis::test::arp_pattern
