// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The arpeggiator clock's stage-1 candidates (M1.6 task 3; docs/dsp/
// arpeggiator-clock.md), each as a setting, driving the library's Pattern and
// HeldNotes and rendered through the real VoiceAllocator, as task 2's
// harness does:
//
// - **Step positions:** a 64-bit phase (whole steps and a 2^-64 fraction,
//   advanced by an integer increment per sample), or NoteValue's exact
//   ceil(k * num / den) from the sequence's start; and two deliberate breaks
//   (adding a rounded length, rounding down).
// - **Tempo changes:** the phase within the step kept (re-anchored at the
//   change), the change taken at the next step, or a restart; a ramp
//   followed per block, or corrected from the host's position.
// - **Gate:** a fraction of each step (two decimals of %), Gate 0 silent or
//   one sample, rounded from the exact onset or added (a break), of each
//   step's own swung length or the straight one, and a sounding note's end
//   moved by a tempo change or fixed at its onset.
// - **Swing (0-200):** three laws, three parities (by the sequence's step,
//   reset at Wrap, by the host's grid) and a break (the even steps).
// - **The source:** the tempo, a time in ms (Sync off), or external ticks
//   and resets (R1) with three gates for a clock that has no tempo.
//
// Every position is an integer count of 1/1.2e9 of a step (unitsPerStep),
// so swing (in 1/120000 of a step) and gate (in 1/10000) are exact. Nothing
// allocates; the note log, when given, is filled only up to its capacity.

#pragma once

#include "arp_library_clock.hpp"
#include "arp_pattern_support.hpp"

#include <anoesis/dsp/control/host_tempo.hpp>
#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/sequencing/arp_pattern.hpp>
#include <anoesis/dsp/sequencing/held_notes.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <span>
#include <vector>

namespace anoesis::test::arp_clock
{

namespace dsp = anoesis::dsp;
namespace seq = anoesis::dsp::sequencing;
using arp_pattern::KeyEvent;
using arp_pattern::VoiceEvents;

// --- 128-bit arithmetic --------------------------------------------------------------------------

/// An unsigned 128-bit value (hi, lo); compares as one number.
struct U128
{
    std::uint64_t hi = 0;
    std::uint64_t lo = 0;

    friend constexpr auto operator<=>(const U128&, const U128&) noexcept = default;
};

[[nodiscard]] constexpr U128 mul(std::uint64_t a, std::uint64_t b) noexcept
{
    constexpr std::uint64_t mask = 0xFFFFFFFFU;
    const std::uint64_t aLo = a & mask;
    const std::uint64_t aHi = a >> 32U;
    const std::uint64_t bLo = b & mask;
    const std::uint64_t bHi = b >> 32U;
    const std::uint64_t ll = aLo * bLo;
    const std::uint64_t lh = aLo * bHi;
    const std::uint64_t hl = aHi * bLo;
    const std::uint64_t hh = aHi * bHi;
    const std::uint64_t mid = (ll >> 32U) + (lh & mask) + (hl & mask);
    return {.hi = hh + (lh >> 32U) + (hl >> 32U) + (mid >> 32U), .lo = (mid << 32U) | (ll & mask)};
}

[[nodiscard]] constexpr U128 add(U128 a, U128 b) noexcept
{
    const std::uint64_t lo = a.lo + b.lo;
    return {.hi = a.hi + b.hi + (lo < a.lo ? 1U : 0U), .lo = lo};
}

[[nodiscard]] constexpr U128 sub(U128 a, U128 b) noexcept
{
    return {.hi = a.hi - b.hi - (a.lo < b.lo ? 1U : 0U), .lo = a.lo - b.lo};
}

struct DivMod
{
    std::uint64_t quotient = 0;
    std::uint64_t remainder = 0;
};

/// x / d for x.hi < d (so the quotient fits 64 bits), by shift and
/// subtract: portable to every compiler (MSVC has no 128-bit integer).
[[nodiscard]] constexpr DivMod divModPortable(U128 x, std::uint64_t d) noexcept
{
    std::uint64_t rem = x.hi;
    std::uint64_t q = 0;
    for (int i = 63; i >= 0; --i)
    {
        const bool carry = (rem >> 63U) != 0;
        rem = (rem << 1U) | ((x.lo >> static_cast<unsigned>(i)) & 1U);
        q <<= 1U;
        if (carry || rem >= d)
        {
            rem -= d;
            q |= 1U;
        }
    }
    return {.quotient = q, .remainder = rem};
}

/// The same, with the compiler's 128-bit integer where it has one (Clang,
/// GCC); the tests check the two agree.
[[nodiscard]] inline DivMod divMod(U128 x, std::uint64_t d) noexcept
{
#ifdef __SIZEOF_INT128__
    __extension__ using Wide = unsigned __int128;
    const Wide n = (static_cast<Wide>(x.hi) << 64U) | x.lo;
    return {.quotient = static_cast<std::uint64_t>(n / d), .remainder = static_cast<std::uint64_t>(n % d)};
#else
    return divModPortable(x, d);
#endif
}

[[nodiscard]] inline std::uint64_t divCeil(U128 x, std::uint64_t d) noexcept
{
    const auto r = divMod(x, d);
    return r.quotient + (r.remainder != 0 ? 1U : 0U);
}

[[nodiscard]] inline std::uint64_t divFloor(U128 x, std::uint64_t d) noexcept
{
    return divMod(x, d).quotient;
}

// --- The settings --------------------------------------------------------------------------------

/// A position is a count of these per step: 1/120000 (swing) x 1/10000 (gate).
inline constexpr std::int64_t swingUnitsPerStep = 120000;
inline constexpr std::int64_t gateUnitsPerFraction = 10000;
inline constexpr std::int64_t unitsPerStep = swingUnitsPerStep * gateUnitsPerFraction;

enum class Position : std::uint8_t
{
    phase64,      ///< whole steps + a 2^-64 fraction, an integer increment per sample
    exactRatio,   ///< ceil(position x num / den) from the anchor, in integers
    accumulated,  ///< (a break) each step's onset = the last + round(length)
    floorRounded, ///< (a break) the phase, but the sample at or before the time
};

/// How the 64-bit increment (2^64 / samples per step) is rounded.
enum class IncrementRounding : std::uint8_t
{
    up,      ///< never late: an exact whole-sample time stays on its sample
    nearest, ///< late by one wherever it rounds down and the time is whole
    down,    ///< (a break) late by one at every whole-sample time
};

/// A tempo step during a sequence.
enum class TempoRule : std::uint8_t
{
    keepPhase, ///< re-anchored at the change: the fraction of the step kept, the new rate from there
    nextStep,  ///< the step in progress keeps the old rate; the new one from the next onset
    restart,   ///< a step starts at the change (the rhythm stumbles)
};

/// A tempo that changes inside the host's blocks.
enum class RampRule : std::uint8_t
{
    perBlock,          ///< the block's reported tempo, held (a staircase)
    positionCorrected, ///< the increment nudged each block towards the host's position
};

enum class GateZero : std::uint8_t
{
    silent,    ///< Gate 0 plays nothing; the step still advances the pattern
    oneSample, ///< a note one sample long
};

enum class GateRounding : std::uint8_t
{
    fromStart, ///< the first sample at or after the exact onset + gate x length
    added,     ///< (a break) the onset's sample + round(gate x length)
};

enum class GateLength : std::uint8_t
{
    ownStep,      ///< a fraction of the step's own (swung) length: the duty kept
    straightStep, ///< a fraction of the straight step: equal lengths
};

/// A tempo change while a note sounds.
enum class GateTempo : std::uint8_t
{
    moves, ///< the end is a position: it follows the new tempo
    fixed, ///< the end is a sample, fixed at the onset
};

/// Swing 0-200 to the off-beat's delay, as a fraction of a step.
enum class SwingLaw : std::uint8_t
{
    quarterPair,  ///< (a) s/400: 100 a 62.5% pair, 200 a 75% pair
    tripletAt100, ///< (b) s/300: 100 a triplet feel (66.7%), 200 an 83.3% pair
    centred,      ///< (c) (s - 100)/200: 100 straight, 0 a 25% pair, 200 a 75% pair
};

/// Which steps swing.
enum class SwingParity : std::uint8_t
{
    sequence,   ///< the odd steps counted from the sequence's start
    wrapResets, ///< the same, the count restarting at each Wrap restart
    hostGrid,   ///< the odd slots of the host's grid at the step's value
    evenSteps,  ///< (a break) the even steps
};

enum class TimeSource : std::uint8_t
{
    synced,       ///< a note value at the host's tempo
    milliseconds, ///< Sync off: a time in ms (S4)
    external,     ///< ticks and resets as events (R1)
};

/// An external clock's gate, where no tempo gives a step's length.
enum class ExternalGate : std::uint8_t
{
    lastInterval,  ///< Gate x the last interval between ticks (the tempo's length for the first)
    tempoLength,   ///< Gate x the host tempo's step, whatever the ticks do
    untilNextTick, ///< every note ends at the next tick (Gate ignored)
};

struct ClockSettings
{
    dsp::NoteValue value = dsp::NoteValue::straight(1, 16);
    double milliseconds = 125.0; ///< Time with Sync off
    double gate = 0.5;           ///< 0-1, kept to two decimals of a percent
    double swing = 0.0;          ///< 0-200, kept to two decimals
    TimeSource source = TimeSource::synced;
    Position position = Position::phase64;
    IncrementRounding rounding = IncrementRounding::up;
    TempoRule tempoRule = TempoRule::keepPhase;
    RampRule ramp = RampRule::perBlock;
    GateZero gateZero = GateZero::silent;
    GateRounding gateRounding = GateRounding::fromStart;
    GateLength gateLength = GateLength::ownStep;
    GateTempo gateTempo = GateTempo::moves;
    SwingLaw law = SwingLaw::quarterPair;
    SwingParity parity = SwingParity::sequence;
    ExternalGate externalGate = ExternalGate::lastInterval;
    /// Task 5's overrun rule (decided 2026-11-28, built in the library): a
    /// note still sounding at a step that plays ends there, before the ons, in
    /// key order. Off for stage 1's figures; on for the library comparisons.
    bool endOverruns = false;
};

/// Swing's delay of a swung step, in 1/120000 of a step.
[[nodiscard]] inline std::int64_t swingDelayUnits(const ClockSettings& c) noexcept
{
    const auto s = static_cast<std::int64_t>(std::llround(std::clamp(c.swing, 0.0, 200.0) * 100.0));
    switch (c.law)
    {
    case SwingLaw::tripletAt100:
        return s * 4;
    case SwingLaw::centred:
        return (s - 10000) * 6;
    case SwingLaw::quarterPair:
        break;
    }
    return s * 3;
}

/// Gate in 1/10000 (0.01 %, the LCD's two decimals).
[[nodiscard]] inline std::int64_t gateUnits(const ClockSettings& c) noexcept
{
    return static_cast<std::int64_t>(std::llround(std::clamp(c.gate, 0.0, 1.0) * 10000.0));
}

/// The pair's ratio (the first step's share of the pair) under a law, in %.
[[nodiscard]] inline double pairRatio(const ClockSettings& c) noexcept
{
    return 100.0 * (1.0 + (static_cast<double>(swingDelayUnits(c)) / static_cast<double>(swingUnitsPerStep))) / 2.0;
}

// --- The clock -----------------------------------------------------------------------------------

/// Steps and gate ends at samples, counted from the sequence's start. Plain
/// C++: no notes, no allocation.
class StepClock
{
public:
    void configure(const ClockSettings& settings, double sampleRateValue) noexcept
    {
        c = settings;
        sampleRate = sampleRateValue;
        delay = swingDelayUnits(c);
        gate = gateUnits(c);
        rate = rateFor(tempo.bpm());
        increment = rate.increment;
    }

    /// The host's tempo from absolute sample `at` (ignored if not valid).
    void setTempo(double bpmValue, std::uint64_t at) noexcept
    {
        tempo.report(bpmValue);
        if (c.source == TimeSource::milliseconds)
        {
            return;
        }
        const Rate next = rateFor(tempo.bpm());
        const Rate& current = hasPending ? pending : rate;
        if (next.num == current.num && next.den == current.den && next.increment == current.increment)
        {
            return; // the same tempo again
        }
        if (!running)
        {
            rate = next;
            increment = rate.increment;
            return;
        }
        if (c.position == Position::exactRatio || c.position == Position::accumulated ||
            c.tempoRule == TempoRule::nextStep)
        {
            pending = next;
            hasPending = true;
            return;
        }
        reanchor(at);
        rate = next;
        increment = rate.increment;
        if (c.tempoRule == TempoRule::restart)
        {
            // The next whole step starts here.
            anchorPos = {.hi = anchorPos.hi + 1, .lo = 0};
        }
    }

    [[nodiscard]] double bpm() const noexcept
    {
        return tempo.bpm();
    }

    /// A sequence starting at absolute sample `at` (step 0 there). `ppq`:
    /// the host's position at that sample, if it reports one.
    void start(std::uint64_t at, double ppq, bool hasPpq) noexcept
    {
        running = true;
        anchorSample = at;
        anchorPos = {};
        anchorUnits = 0;
        accumulatedStraight = at;
        accumulatedIndex = 0;
        if (hasPending)
        {
            rate = pending;
            hasPending = false;
        }
        increment = rate.increment;
        ppqStart = ppq;
        ppqKnown = hasPpq;
        const double q = quarterNotesPerStep();
        gridOffset = hasPpq && q > 0.0 ? static_cast<std::int64_t>(std::llround(ppq / q)) : 0;
    }

    void stop() noexcept
    {
        running = false;
    }

    [[nodiscard]] bool isRunning() const noexcept
    {
        return running;
    }

    /// Whether step k is swung.
    [[nodiscard]] bool swung(std::uint64_t k, std::size_t wrap) const noexcept
    {
        switch (c.parity)
        {
        case SwingParity::wrapResets:
            return wrap > 0 ? ((k % wrap) % 2U) == 1U : (k % 2U) == 1U;
        case SwingParity::hostGrid:
            return ((static_cast<std::uint64_t>(gridOffset) + k) % 2U) == 1U;
        case SwingParity::evenSteps:
            return k > 0 && (k % 2U) == 0U;
        case SwingParity::sequence:
            break;
        }
        return (k % 2U) == 1U;
    }

    /// Step k's onset as a position (units from the sequence's start).
    [[nodiscard]] std::int64_t onsetUnits(std::uint64_t k, std::size_t wrap) const noexcept
    {
        const std::int64_t d = swung(k, wrap) ? delay : 0;
        return (static_cast<std::int64_t>(k) * unitsPerStep) + (d * gateUnitsPerFraction);
    }

    /// Step k's length in 1/120000 of a step: its own (to the next onset)
    /// or the straight one.
    [[nodiscard]] std::int64_t lengthUnits(std::uint64_t k, std::size_t wrap) const noexcept
    {
        if (c.gateLength == GateLength::straightStep)
        {
            return swingUnitsPerStep;
        }
        return (onsetUnits(k + 1, wrap) - onsetUnits(k, wrap)) / gateUnitsPerFraction;
    }

    [[nodiscard]] std::int64_t gateEndUnits(std::uint64_t k, std::size_t wrap) const noexcept
    {
        return onsetUnits(k, wrap) + (gate * lengthUnits(k, wrap));
    }

    [[nodiscard]] std::int64_t gateFraction() const noexcept
    {
        return gate;
    }

    /// The sample of step k's onset.
    [[nodiscard]] std::uint64_t onsetSample(std::uint64_t k, std::size_t wrap) const noexcept
    {
        if (c.position == Position::accumulated)
        {
            const double length = samplesPerStep();
            const double d = swung(k, wrap) ? static_cast<double>(delay) / static_cast<double>(swingUnitsPerStep) : 0.0;
            return accumulatedStraight + static_cast<std::uint64_t>(std::llround(d * length));
        }
        return sampleOf(onsetUnits(k, wrap));
    }

    /// The sample at which step k's note ends, given its onset's sample.
    [[nodiscard]] std::uint64_t gateEndSample(std::uint64_t k, std::size_t wrap, std::uint64_t onset) const noexcept
    {
        if (gate == 0)
        {
            return onset + 1; // GateZero::oneSample; silent plays no note
        }
        if (c.gateRounding == GateRounding::added || c.position == Position::accumulated)
        {
            const double length =
                static_cast<double>(gate * lengthUnits(k, wrap)) / static_cast<double>(unitsPerStep) * samplesPerStep();
            return onset + static_cast<std::uint64_t>(std::llround(length));
        }
        return std::max(onset, sampleOf(gateEndUnits(k, wrap)));
    }

    /// Called at each step's onset: a pending tempo (next-step rule, or the
    /// exact ratio's re-anchoring) takes effect here.
    void stepped(std::uint64_t k, std::uint64_t at, std::size_t wrap) noexcept
    {
        if (c.position == Position::accumulated)
        {
            if (hasPending)
            {
                rate = pending;
                hasPending = false;
            }
            accumulatedStraight += static_cast<std::uint64_t>(std::llround(samplesPerStep()));
            ++accumulatedIndex;
            return;
        }
        if (!hasPending)
        {
            return;
        }
        if (c.position == Position::exactRatio)
        {
            anchorSample = at;
            anchorUnits = onsetUnits(k, wrap);
        }
        else
        {
            reanchor(at);
        }
        rate = pending;
        increment = rate.increment;
        hasPending = false;
    }

    /// The fraction of a sample by which step k's onset sample follows its
    /// exact time, in [0, 1) (what noteOn(since) would take).
    [[nodiscard]] double sinceOf(std::int64_t units) const noexcept
    {
        if (c.position == Position::exactRatio)
        {
            const auto rel = static_cast<std::uint64_t>(units - anchorUnits);
            const std::uint64_t divisor = static_cast<std::uint64_t>(unitsPerStep) * rate.den;
            const auto r = divMod(mul(rel, rate.num), divisor);
            return r.remainder == 0 ? 0.0 : static_cast<double>(divisor - r.remainder) / static_cast<double>(divisor);
        }
        const U128 target = toPosition(units);
        const std::uint64_t at = sampleOf(units);
        const U128 over = sub(positionAt(at), target);
        return static_cast<double>(over.lo) / static_cast<double>(increment);
    }

    /// Position-corrected ramps: once per host block, the increment for the
    /// block nudged so the phase meets the host's position at its end.
    void correct(std::uint64_t blockStart, double ppq, bool playing, std::size_t blockLength) noexcept
    {
        if (c.ramp != RampRule::positionCorrected || !running || c.position != Position::phase64 ||
            c.source != TimeSource::synced)
        {
            return;
        }
        if (!playing || !ppqKnown || blockLength == 0)
        {
            setIncrementAt(blockStart, rate.increment);
            return;
        }
        const double q = quarterNotesPerStep();
        const U128 now = positionAt(blockStart);
        const double actual = static_cast<double>(now.hi) + std::ldexp(static_cast<double>(now.lo), -64);
        const double expected = (ppq - ppqStart) / q;
        const double error = expected - actual;
        if (std::abs(error) > 0.25)
        {
            // A loop or a locate: re-anchor on the host's new position, no jump.
            ppqStart = ppq - (actual * q);
            setIncrementAt(blockStart, rate.increment);
            return;
        }
        if (std::abs(error) < 1e-6)
        {
            setIncrementAt(blockStart, rate.increment);
            return;
        }
        const auto base = static_cast<double>(rate.increment);
        const double nudged =
            std::clamp(base + (std::ldexp(error, 64) / static_cast<double>(blockLength)), base * 0.5, base * 2.0);
        setIncrementAt(blockStart, static_cast<std::uint64_t>(nudged));
    }

    /// Samples per step at the current rate (for reports and the breaks).
    [[nodiscard]] double samplesPerStep() const noexcept
    {
        return static_cast<double>(rate.num) / static_cast<double>(rate.den);
    }

    [[nodiscard]] double quarterNotesPerStep() const noexcept
    {
        return c.value.quarterNotes().toDouble();
    }

    [[nodiscard]] std::uint64_t currentIncrement() const noexcept
    {
        return increment;
    }

private:
    /// Samples per step as num/den, and the 64-bit increment.
    struct Rate
    {
        std::uint64_t num = 6000;
        std::uint64_t den = 1;
        std::uint64_t increment = 0;
    };

    [[nodiscard]] Rate rateFor(double bpmValue) const noexcept
    {
        const auto fs = static_cast<std::uint64_t>(std::llround(sampleRate));
        std::uint64_t num = 0;
        std::uint64_t den = 0;
        if (c.source == TimeSource::milliseconds)
        {
            // In microseconds, exactly: L = us x fs / 10^6.
            num = static_cast<std::uint64_t>(std::llround(c.milliseconds * 1000.0)) * fs;
            den = 1000000;
        }
        else
        {
            // L = 60 x fs x q / bpm, the tempo in millibeats per minute.
            const dsp::Ratio q = c.value.quarterNotes();
            const auto milli = static_cast<std::uint64_t>(std::llround(bpmValue * 1000.0));
            num = 60000U * fs * q.numerator();
            den = q.denominator() * milli;
        }
        const std::uint64_t g = std::gcd(num, den);
        Rate r{.num = num / g, .den = den / g, .increment = 0};
        if (c.source != TimeSource::milliseconds && c.rounding == IncrementRounding::up &&
            c.position == Position::phase64)
        {
            // Stage 2 found the tempo above taken to 0.001 BPM. The phase's
            // increment is exact from the tempo's double instead (as the
            // library's): bpm = m x 2^(e - 53), so 2^64 / L =
            // m x qd x 2^(64 + e - 53) / (60 x fs x qn), rounded up.
            const dsp::Ratio q = c.value.quarterNotes();
            int exponent = 0;
            const double mantissa = std::frexp(bpmValue, &exponent);
            const auto m = static_cast<std::uint64_t>(std::ldexp(mantissa, 53));
            const auto s = static_cast<unsigned>(std::clamp(64 + exponent - 53, 1, 63));
            const std::uint64_t numerator = m * q.denominator();
            const U128 scaled{.hi = numerator >> (64U - s), .lo = numerator << s};
            r.increment = divCeil(scaled, 60U * fs * q.numerator());
            return r;
        }
        // 2^64 x den / num (num > den: a step is longer than a sample).
        const auto dm = divMod({.hi = r.den, .lo = 0}, r.num);
        switch (c.rounding)
        {
        case IncrementRounding::nearest:
            r.increment = dm.quotient + (dm.remainder >= r.num - dm.remainder ? 1U : 0U);
            break;
        case IncrementRounding::down:
            r.increment = dm.quotient;
            break;
        case IncrementRounding::up:
            r.increment = dm.quotient + (dm.remainder != 0 ? 1U : 0U);
            break;
        }
        return r;
    }

    [[nodiscard]] U128 positionAt(std::uint64_t sample) const noexcept
    {
        return add(anchorPos, mul(sample - anchorSample, increment));
    }

    void reanchor(std::uint64_t at) noexcept
    {
        anchorPos = positionAt(at);
        anchorSample = at;
    }

    void setIncrementAt(std::uint64_t at, std::uint64_t value) noexcept
    {
        if (value == increment)
        {
            return;
        }
        reanchor(at);
        increment = value;
    }

    /// A position in units as whole steps and a 2^-64 fraction, rounded down.
    [[nodiscard]] static U128 toPosition(std::int64_t units) noexcept
    {
        const auto u = static_cast<std::uint64_t>(units);
        const auto step = static_cast<std::uint64_t>(unitsPerStep);
        return {.hi = u / step, .lo = divFloor({.hi = u % step, .lo = 0}, step)};
    }

    /// The first sample at or after a position (the last at or before it,
    /// for the floor-rounded break).
    [[nodiscard]] std::uint64_t sampleOf(std::int64_t units) const noexcept
    {
        if (c.position == Position::exactRatio)
        {
            const auto rel = static_cast<std::uint64_t>(std::max<std::int64_t>(units - anchorUnits, 0));
            return anchorSample + divCeil(mul(rel, rate.num), static_cast<std::uint64_t>(unitsPerStep) * rate.den);
        }
        const U128 target = toPosition(units);
        if (target <= anchorPos)
        {
            return anchorSample;
        }
        const U128 distance = sub(target, anchorPos);
        if (distance.hi >= increment)
        {
            return std::numeric_limits<std::uint64_t>::max();
        }
        const std::uint64_t n =
            c.position == Position::floorRounded ? divFloor(distance, increment) : divCeil(distance, increment);
        return anchorSample + n;
    }

    ClockSettings c;
    double sampleRate = 48000.0;
    dsp::HostTempo tempo;
    std::int64_t delay = 0;
    std::int64_t gate = 5000;
    Rate rate;
    Rate pending;
    bool hasPending = false;
    std::uint64_t increment = 0;
    bool running = false;
    std::uint64_t anchorSample = 0;
    U128 anchorPos;
    std::int64_t anchorUnits = 0;
    std::uint64_t accumulatedStraight = 0;
    std::uint64_t accumulatedIndex = 0;
    double ppqStart = 0.0;
    bool ppqKnown = false;
    std::int64_t gridOffset = 0;
};

// --- The arpeggiator on the clock ----------------------------------------------------------------

/// A tempo the host reports from a sample offset in the block.
struct TempoEvent
{
    std::size_t offset = 0;
    double bpm = 120.0;
};

/// What the host tells the arpeggiator for one block, besides the keys.
struct ClockInput
{
    std::span<const TempoEvent> tempo;
    std::span<const std::size_t> ticks;  ///< external clock ticks (offsets, sorted)
    std::span<const std::size_t> resets; ///< external resets (offsets, sorted)
    double ppq = 0.0;                    ///< the host's position at the block's start
    bool playing = false;
    bool hasPpq = false;
};

/// One note the arpeggiator played, for the reports.
struct NoteRecord
{
    std::uint64_t on = 0;
    std::uint64_t off = 0;
    std::uint64_t step = 0;
    int key = 0;
    double since = 0.0;
};

/// A fixed-capacity log: `notes` is sized before the run and filled up to
/// `count` (so recording never allocates); renderClock() trims it after.
struct NoteLog
{
    std::vector<NoteRecord> notes;
    std::size_t count = 0;
    std::size_t dropped = 0;
};

/// The arpeggiator with a candidate clock: keys (and the host's tempo,
/// ticks and resets) in, voice events out, at exact samples counted from
/// reset(). At each sample, in order: a tempo change, a reset, gate ends,
/// key events, the empty-set check, a tick, the step.
class ClockArp
{
public:
    ClockArp(const seq::PatternSettings& settings, const ClockSettings& clockSettings, double sampleRateValue,
             std::uint64_t seed) noexcept
        : s(settings), cs(clockSettings), sampleRate(sampleRateValue), pattern(seed)
    {
        clock.configure(cs, sampleRate);
    }

    void reset() noexcept
    {
        pattern.reset();
        held.clear();
        soundingCount = 0;
        running = false;
        now = 0;
        clock = {};
        clock.configure(cs, sampleRate);
        lastTick = 0;
        tickCount = 0;
        tickPending = false;
        armedReset = false;
    }

    void setLog(NoteLog* l) noexcept
    {
        log = l;
    }

    [[nodiscard]] const StepClock& stepClock() const noexcept
    {
        return clock;
    }

    void process(std::size_t n, std::span<const KeyEvent> keys, const ClockInput& in, VoiceEvents& out) noexcept
    {
        out.count = 0;
        const auto end = now + n;
        blockPpq = in.ppq;
        blockPlaying = in.playing;
        blockHasPpq = in.hasPpq;
        // Reports at the block's start come before the correction.
        std::size_t t = 0;
        while (t < in.tempo.size() && in.tempo[t].offset == 0)
        {
            clock.setTempo(in.tempo[t].bpm, now);
            ++t;
        }
        clock.correct(now, in.ppq, in.playing, n);
        std::size_t k = 0;
        std::size_t tick = 0;
        std::size_t r = 0;
        for (;;)
        {
            auto at = std::numeric_limits<std::uint64_t>::max();
            if (t < in.tempo.size())
            {
                at = std::min<std::uint64_t>(at, now + in.tempo[t].offset);
            }
            if (r < in.resets.size())
            {
                at = std::min<std::uint64_t>(at, now + in.resets[r]);
            }
            if (k < keys.size())
            {
                at = std::min<std::uint64_t>(at, now + std::min(keys[k].offset, n));
            }
            if (tick < in.ticks.size())
            {
                at = std::min<std::uint64_t>(at, now + in.ticks[tick]);
            }
            const std::uint64_t onset = nextOnset();
            at = std::min(at, onset);
            for (std::size_t i = 0; i < soundingCount; ++i)
            {
                at = std::min(at, endOf(sounding[i]));
            }
            if (at >= end)
            {
                break;
            }
            const auto offset = static_cast<std::size_t>(at - now);
            if (t < in.tempo.size() && now + in.tempo[t].offset == at)
            {
                // A tempo change first: the positions are kept, the samples recomputed.
                while (t < in.tempo.size() && now + in.tempo[t].offset == at)
                {
                    clock.setTempo(in.tempo[t].bpm, at);
                    ++t;
                }
                continue;
            }
            while (r < in.resets.size() && now + in.resets[r] == at)
            {
                armedReset = true;
                ++r;
            }
            endNotes(at, offset, out);
            while (k < keys.size() && now + std::min(keys[k].offset, n) == at)
            {
                if (keys[k].on)
                {
                    held.press(keys[k].key, keys[k].velocity);
                }
                else
                {
                    held.release(keys[k].key);
                }
                ++k;
            }
            settle(at);
            while (tick < in.ticks.size() && now + in.ticks[tick] == at)
            {
                onTick(at, offset, out);
                ++tick;
            }
            if (running && nextOnset() == at)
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
        std::uint64_t off = 0;   ///< the end's sample, when fixed
        std::uint64_t step = 0;  ///< its step, when its end is a position
        bool positional = false; ///< the end follows the clock (GateTempo::moves)
        std::size_t logIndex = 0;
    };

    [[nodiscard]] std::uint64_t nextOnset() const noexcept
    {
        if (!running)
        {
            return std::numeric_limits<std::uint64_t>::max();
        }
        if (cs.source == TimeSource::external)
        {
            return tickPending ? pendingOnset : std::numeric_limits<std::uint64_t>::max();
        }
        return clock.onsetSample(stepIndex, s.wrap);
    }

    [[nodiscard]] std::uint64_t endOf(const Sounding& note) const noexcept
    {
        if (note.positional && running && clock.isRunning())
        {
            return std::max(clock.gateEndSample(note.step, s.wrap, 0), now);
        }
        return note.off;
    }

    void endNotes(std::uint64_t at, std::size_t offset, VoiceEvents& out) noexcept
    {
        std::size_t kept = 0;
        for (std::size_t i = 0; i < soundingCount; ++i)
        {
            if (endOf(sounding[i]) == at)
            {
                out.add({.offset = offset, .kind = dsp::VoiceEventKind::noteOff, .value = sounding[i].key});
                if (log != nullptr && sounding[i].logIndex < log->count)
                {
                    log->notes[sounding[i].logIndex].off = at;
                }
            }
            else
            {
                sounding[kept] = sounding[i];
                ++kept;
            }
        }
        soundingCount = kept;
    }

    /// Positional ends become samples when the sequence that owns them ends.
    void freezeEnds() noexcept
    {
        for (std::size_t i = 0; i < soundingCount; ++i)
        {
            if (sounding[i].positional)
            {
                sounding[i].off = endOf(sounding[i]);
                sounding[i].positional = false;
            }
        }
    }

    void settle(std::uint64_t at) noexcept
    {
        if (held.empty())
        {
            if (running)
            {
                freezeEnds();
            }
            running = false;
            clock.stop();
            tickPending = false;
            return;
        }
        if (!running)
        {
            freezeEnds();
            running = true;
            stepIndex = 0;
            pattern.start();
            const double ppqAt = blockPpq + (static_cast<double>(at - now) * clock.bpm() / (60.0 * sampleRate));
            clock.start(at, ppqAt, blockHasPpq && blockPlaying);
            if (cs.source == TimeSource::external)
            {
                // The first step waits for the next tick.
                tickPending = false;
            }
        }
    }

    void onTick(std::uint64_t at, std::size_t offset, VoiceEvents& out) noexcept
    {
        if (cs.source == TimeSource::external && cs.externalGate == ExternalGate::untilNextTick)
        {
            endUntilTick(offset, out);
        }
        const std::uint64_t interval = tickCount > 0 ? at - lastTick : 0;
        if (tickCount > 0)
        {
            lastInterval = interval;
        }
        lastTick = at;
        ++tickCount;
        if (!running || cs.source != TimeSource::external)
        {
            return;
        }
        if (armedReset)
        {
            stepIndex = 0;
            pattern.start();
            armedReset = false;
        }
        tickSample = at;
        pendingOnset = at + externalOffset(clock.onsetUnits(stepIndex, s.wrap) -
                                           (static_cast<std::int64_t>(stepIndex) * unitsPerStep));
        tickPending = true;
    }

    /// Samples after the tick for a position within the step, at the
    /// external clock's interval for this note.
    [[nodiscard]] std::uint64_t externalOffset(std::int64_t units) const noexcept
    {
        const std::uint64_t length = externalLength();
        return divCeil(mul(static_cast<std::uint64_t>(std::max<std::int64_t>(units, 0)), length),
                       static_cast<std::uint64_t>(unitsPerStep));
    }

    [[nodiscard]] std::uint64_t externalLength() const noexcept
    {
        const auto tempoLength = static_cast<std::uint64_t>(std::llround(clock.samplesPerStep()));
        if (cs.externalGate == ExternalGate::tempoLength || lastInterval == 0)
        {
            return tempoLength;
        }
        return lastInterval;
    }

    void step(std::uint64_t at, std::size_t offset, VoiceEvents& out) noexcept
    {
        pattern.next(held, s, notes);
        const bool silent = clock.gateFraction() == 0 && cs.gateZero == GateZero::silent;
        const std::uint64_t k = stepIndex;
        std::uint64_t off = 0;
        bool positional = false;
        if (cs.source == TimeSource::external)
        {
            if (cs.externalGate == ExternalGate::untilNextTick)
            {
                off = std::numeric_limits<std::uint64_t>::max() - 1; // ended at the next tick
            }
            else if (clock.gateFraction() == 0)
            {
                off = at + 1;
            }
            else
            {
                const std::int64_t base = static_cast<std::int64_t>(k) * unitsPerStep;
                off = tickSample + externalOffset(clock.gateEndUnits(k, s.wrap) - base);
                off = std::max(off, at);
            }
        }
        else
        {
            off = clock.gateEndSample(k, s.wrap, at);
            positional = cs.gateTempo == GateTempo::moves && clock.gateFraction() != 0 &&
                         cs.gateRounding == GateRounding::fromStart && cs.position != Position::accumulated;
        }
        const double since = cs.source == TimeSource::synced || cs.source == TimeSource::milliseconds
                                 ? clock.sinceOf(clock.onsetUnits(k, s.wrap))
                                 : 0.0;
        if (!silent)
        {
            while (cs.endOverruns && notes.count != 0 && soundingCount > 0)
            {
                std::size_t low = 0;
                for (std::size_t i = 1; i < soundingCount; ++i)
                {
                    low = sounding[i].key < sounding[low].key ? i : low;
                }
                out.add({.offset = offset, .kind = dsp::VoiceEventKind::noteOff, .value = sounding[low].key});
                if (log != nullptr && sounding[low].logIndex < log->count)
                {
                    log->notes[sounding[low].logIndex].off = at;
                }
                std::copy(sounding.begin() + static_cast<std::ptrdiff_t>(low + 1),
                          sounding.begin() + static_cast<std::ptrdiff_t>(soundingCount),
                          sounding.begin() + static_cast<std::ptrdiff_t>(low));
                --soundingCount;
            }
            for (const auto& note : notes.view())
            {
                out.add({
                    .offset = offset,
                    .kind = dsp::VoiceEventKind::noteOn,
                    .value = note.key,
                    .velocity = note.velocity,
                });
                std::size_t logIndex = std::numeric_limits<std::size_t>::max();
                if (log != nullptr)
                {
                    if (log->count < log->notes.size())
                    {
                        logIndex = log->count;
                        log->notes[log->count] = {.on = at, .off = off, .step = k, .key = note.key, .since = since};
                        ++log->count;
                    }
                    else
                    {
                        ++log->dropped;
                    }
                }
                if (soundingCount < sounding.size())
                {
                    sounding[soundingCount] = {
                        .key = note.key,
                        .off = off,
                        .step = k,
                        .positional = positional,
                        .logIndex = logIndex,
                    };
                    ++soundingCount;
                }
            }
        }
        clock.stepped(k, at, s.wrap);
        ++stepIndex;
        tickPending = false;
    }

    /// Under ExternalGate::untilNextTick, the notes still sounding end at
    /// the tick, before its step's note-ons.
    void endUntilTick(std::size_t offset, VoiceEvents& out) noexcept
    {
        for (std::size_t i = 0; i < soundingCount; ++i)
        {
            if (sounding[i].off == std::numeric_limits<std::uint64_t>::max() - 1)
            {
                sounding[i].off = now + offset;
            }
        }
        endNotes(now + offset, offset, out);
    }

    seq::PatternSettings s;
    ClockSettings cs;
    double sampleRate = 48000.0;
    seq::Pattern pattern;
    seq::HeldNotes held;
    seq::StepNotes notes;
    StepClock clock;
    std::array<Sounding, 256> sounding{};
    std::size_t soundingCount = 0;
    bool running = false;
    std::uint64_t stepIndex = 0;
    std::uint64_t now = 0;
    NoteLog* log = nullptr;
    double blockPpq = 0.0;
    bool blockPlaying = false;
    bool blockHasPpq = false;
    std::uint64_t lastTick = 0;
    std::uint64_t lastInterval = 0;
    std::uint64_t tickCount = 0;
    std::uint64_t tickSample = 0;
    std::uint64_t pendingOnset = 0;
    bool tickPending = false;
    bool armedReset = false;
};

// --- The host ------------------------------------------------------------------------------------

/// The host's tempo over absolute samples: a constant, a step at one
/// sample, or a linear ramp between two samples; and its position in
/// quarter notes, the exact integral.
struct HostTimeline
{
    double from = 120.0;
    double to = 120.0;
    std::uint64_t begin = 0; ///< the step's sample, or the ramp's start
    std::uint64_t end = 0;   ///< the ramp's end (== begin: a step)
    double sampleRate = 48000.0;
    double ppqOffset = 0.0; ///< the position at sample 0
    bool playing = true;
    /// A loop or a locate: from this sample the position is moved by `locateBy`.
    std::uint64_t locateAt = std::numeric_limits<std::uint64_t>::max();
    double locateBy = 0.0;

    [[nodiscard]] double tempoAt(double n) const noexcept
    {
        if (n < static_cast<double>(begin))
        {
            return from;
        }
        if (end <= begin || n >= static_cast<double>(end))
        {
            return to;
        }
        const double x = (n - static_cast<double>(begin)) / static_cast<double>(end - begin);
        return from + ((to - from) * x);
    }

    /// Quarter notes played by sample n (a fraction of a sample allowed).
    [[nodiscard]] double ppqAt(double n) const noexcept
    {
        return playedAt(n) + (n >= static_cast<double>(locateAt) ? locateBy : 0.0);
    }

    /// Quarter notes played by sample n, without the locate.
    [[nodiscard]] double playedAt(double n) const noexcept
    {
        const double perSample = 1.0 / (60.0 * sampleRate);
        const auto b = static_cast<double>(begin);
        if (n <= b)
        {
            return ppqOffset + (from * n * perSample);
        }
        const double e = end <= begin ? b : static_cast<double>(end);
        double q = ppqOffset + (from * b * perSample);
        const double rampEnd = std::min(n, e);
        if (rampEnd > b)
        {
            const double x = rampEnd - b;
            const double slope = (to - from) / (e - b);
            q += ((from * x) + (0.5 * slope * x * x)) * perSample;
        }
        if (n > e)
        {
            q += to * (n - e) * perSample;
        }
        return q;
    }

    /// The (fractional) sample at which the position reaches `ppq`.
    [[nodiscard]] double sampleAtPpq(double ppq) const noexcept
    {
        double lo = 0.0;
        double hi = 1.0;
        while (playedAt(hi) < ppq)
        {
            hi *= 2.0;
        }
        for (int i = 0; i < 200 && hi - lo > 1e-7; ++i)
        {
            const double mid = 0.5 * (lo + hi);
            (playedAt(mid) < ppq ? lo : hi) = mid;
        }
        return 0.5 * (lo + hi);
    }
};

/// How the host delivers its tempo.
enum class TempoDelivery : std::uint8_t
{
    perBlock, ///< one report at each block's start (a staircase that depends on the block size)
    events,   ///< sample-accurate: at the step's sample, and every 32 absolute samples of a ramp
};

struct RenderSpec
{
    seq::PatternSettings pattern;
    ClockSettings clock;
    std::size_t length = 48000;
    std::size_t hostBlock = 512;
    double sampleRate = 48000.0;
    HostTimeline host;
    TempoDelivery delivery = TempoDelivery::events;
    std::vector<std::uint64_t> ticks;  ///< external clock ticks, absolute samples
    std::vector<std::uint64_t> resets; ///< external resets, absolute samples
    std::uint64_t seed = 7;
    bool audio = true;
    std::size_t logCapacity = 0; ///< 0: no log (and allocations counted)
};

struct ClockRender
{
    Buffer out{2, 1};
    NoteLog log;
    std::size_t allocations = 0;
    std::size_t overflow = 0;
};

/// The script through the candidate's arpeggiator and the allocator
/// (Polyphony 16, the sine patch) in host blocks of spec.hostBlock.
inline ClockRender renderClock(const RenderSpec& spec, const std::vector<arp_pattern::ScriptKey>& script)
{
    ClockRender r;
    if (spec.audio)
    {
        r.out = Buffer{2, spec.length};
    }
    auto arp = std::make_unique<ClockArp>(spec.pattern, spec.clock, spec.sampleRate, spec.seed);
    auto voices = std::make_unique<arp_pattern::Allocator>(spec.seed, d6::minBlepTable64());
    voices->forEachVoice([](arp_pattern::Voice& v) { arp_pattern::sinePatch(v); });
    voices->prepare(
        {.sampleRate = static_cast<float>(spec.sampleRate), .maxBlockSize = spec.hostBlock, .numChannels = 2});
    (*arp).reset();
    if (spec.logCapacity > 0)
    {
        r.log.notes.resize(spec.logCapacity);
        arp->setLog(&r.log);
    }
    std::vector<KeyEvent> keys;
    keys.reserve(script.size() + 1);
    std::vector<TempoEvent> tempo;
    tempo.reserve((spec.hostBlock / 32) + 4);
    std::vector<std::size_t> ticks;
    ticks.reserve(spec.ticks.size() + 1);
    std::vector<std::size_t> resets;
    resets.reserve(spec.resets.size() + 1);
    auto events = std::make_unique<VoiceEvents>();
    std::size_t next = 0;
    std::size_t nextTick = 0;
    std::size_t nextReset = 0;
    const auto& h = spec.host;
    const bool ramp = h.end > h.begin;
    {
        const AllocationCounter counter;
        for (std::size_t start = 0; start < spec.length; start += spec.hostBlock)
        {
            const auto n = std::min(spec.hostBlock, spec.length - start);
            keys.clear();
            while (next < script.size() && script[next].at < start + n)
            {
                const auto& k = script[next];
                keys.push_back({
                    .offset = static_cast<std::size_t>(k.at - start),
                    .on = k.on,
                    .key = k.key,
                    .velocity = k.velocity,
                });
                ++next;
            }
            tempo.clear();
            if (spec.delivery == TempoDelivery::perBlock || start == 0)
            {
                tempo.push_back({.offset = 0, .bpm = h.tempoAt(static_cast<double>(start))});
            }
            if (spec.delivery == TempoDelivery::events)
            {
                for (std::size_t i = start == 0 ? 1 : 0; i < n; ++i)
                {
                    const std::uint64_t at = start + i;
                    const bool stepHere = !ramp && at == h.begin;
                    const bool rampHere = ramp && at >= h.begin && at <= h.end + 32 && (at % 32) == 0;
                    if (stepHere || rampHere)
                    {
                        tempo.push_back({.offset = i, .bpm = h.tempoAt(static_cast<double>(at))});
                    }
                }
            }
            ticks.clear();
            while (nextTick < spec.ticks.size() && spec.ticks[nextTick] < start + n)
            {
                ticks.push_back(static_cast<std::size_t>(spec.ticks[nextTick] - start));
                ++nextTick;
            }
            resets.clear();
            while (nextReset < spec.resets.size() && spec.resets[nextReset] < start + n)
            {
                resets.push_back(static_cast<std::size_t>(spec.resets[nextReset] - start));
                ++nextReset;
            }
            const ClockInput in{
                .tempo = tempo,
                .ticks = ticks,
                .resets = resets,
                .ppq = h.ppqAt(static_cast<double>(start)),
                .playing = h.playing,
                .hasPpq = true,
            };
            arp->process(n, keys, in, *events);
            r.overflow += events->overflow;
            if (spec.audio)
            {
                voices->process(r.out.block().subBlock(start, n), events->view(), {});
            }
        }
        r.allocations = spec.logCapacity > 0 ? 0 : counter.count();
    }
    r.log.notes.resize(r.log.count);
    return r;
}

/// A voice event at its absolute sample.
struct TimedEvent
{
    std::uint64_t at = 0;
    dsp::VoiceEvent event;
};

/// The voice events the script produces, at absolute samples, without
/// audio (tempo as spec.delivery says; ticks and resets as given).
inline std::vector<TimedEvent> eventsOf(const RenderSpec& spec, const std::vector<arp_pattern::ScriptKey>& script)
{
    std::vector<TimedEvent> all;
    ClockArp arp{spec.pattern, spec.clock, spec.sampleRate, spec.seed};
    arp.reset();
    auto events = std::make_unique<VoiceEvents>();
    std::vector<KeyEvent> keys;
    std::vector<TempoEvent> tempo;
    std::vector<std::size_t> ticks;
    std::vector<std::size_t> resets;
    std::size_t next = 0;
    const auto& h = spec.host;
    const bool ramp = h.end > h.begin;
    for (std::size_t start = 0; start < spec.length; start += spec.hostBlock)
    {
        const auto n = std::min(spec.hostBlock, spec.length - start);
        keys.clear();
        while (next < script.size() && script[next].at < start + n)
        {
            const auto& k = script[next];
            keys.push_back(
                {.offset = static_cast<std::size_t>(k.at - start), .on = k.on, .key = k.key, .velocity = k.velocity});
            ++next;
        }
        tempo.clear();
        if (spec.delivery == TempoDelivery::perBlock || start == 0)
        {
            tempo.push_back({.offset = 0, .bpm = h.tempoAt(static_cast<double>(start))});
        }
        if (spec.delivery == TempoDelivery::events)
        {
            for (std::size_t i = start == 0 ? 1 : 0; i < n; ++i)
            {
                const std::uint64_t at = start + i;
                if ((!ramp && at == h.begin) || (ramp && at >= h.begin && at <= h.end + 32 && (at % 32) == 0))
                {
                    tempo.push_back({.offset = i, .bpm = h.tempoAt(static_cast<double>(at))});
                }
            }
        }
        ticks.clear();
        for (const auto t : spec.ticks)
        {
            if (t >= start && t < start + n)
            {
                ticks.push_back(static_cast<std::size_t>(t - start));
            }
        }
        resets.clear();
        for (const auto t : spec.resets)
        {
            if (t >= start && t < start + n)
            {
                resets.push_back(static_cast<std::size_t>(t - start));
            }
        }
        const ClockInput in{
            .tempo = tempo,
            .ticks = ticks,
            .resets = resets,
            .ppq = h.ppqAt(static_cast<double>(start)),
            .playing = h.playing,
            .hasPpq = true,
        };
        arp.process(n, keys, in, *events);
        for (const auto& e : events->view())
        {
            all.push_back({.at = start + e.offset, .event = e});
        }
    }
    return all;
}

} // namespace anoesis::test::arp_clock
