// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/control/host_tempo.hpp>
#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/math/wide.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

/// The arpeggiator's clock (M1.6 task 3), chosen by the project owner from
/// measured candidates (docs/dsp/arpeggiator-clock.md): when each step
/// starts and when each note's gate ends, as samples counted from the
/// sequence's start. It knows nothing about notes.
///
/// - **Positions, not sums.** Every event is a position in integer units of
///   1/1.2e9 of a step (unitsPerStep: 1/120000 for Swing times 1/10000 for
///   Gate, so both are exact), turned into a sample once: the first sample
///   at or after it. The position runs as a 64-bit phase, whole steps and a
///   2^-64 fraction, advanced by an integer increment per sample that is
///   2^64 / samples per step **rounded up**, computed exactly from the
///   host's tempo (any double) or the time in microseconds. Rounded up, a
///   step that falls exactly on a sample stays on it.
/// - **Tempo.** The host's last valid tempo (HostTempo: 120 BPM until one
///   is reported, bad reports ignored), read whether or not the transport
///   plays; the song position is never read. A change at a sample keeps the
///   phase within the step: the position is re-anchored there, and the rest
///   of the step runs at the new rate. A ramp is whatever the host reports,
///   once per block or at samples.
/// - **Time:** a NoteValue at the tempo (Sync on), or a time in ms that
///   ignores the tempo (Sync off). A step is never shorter than 2 samples.
/// - **Gate** 0-100%, kept to 0.01%, a fraction of each step's own
///   (swung) length; 0 is silent (the arpeggiator plays nothing).
/// - **Swing** 0-200, kept to 0.01, delays the odd steps counted from the
///   sequence's start by s/400 of a step (100 a 62.5% pair, 200 a 75% pair),
///   at every Time value.
/// - **An external clock** (R1): each tick() is a step, at the tick's
///   sample (a swung step later by its fraction of the last interval
///   between ticks), and a note's gate is Gate x that interval (the tempo's
///   step before there are two ticks).
///
/// Plain C++: no allocation, no exceptions, no state beyond the members.
/// Doc: docs/dsp/arpeggiator-clock.md
namespace anoesis::dsp::sequencing
{

/// What Time follows.
enum class ArpTimeSource : std::uint8_t
{
    synced,       ///< a note value at the host's tempo (Sync on)
    milliseconds, ///< a time in ms, absolute (Sync off)
    external,     ///< tick() and the arpeggiator's reset (R1)
};

struct ArpClockSettings
{
    NoteValue value = NoteValue::straight(1, 16); ///< Time with Sync on
    double milliseconds = 125.0;                  ///< Time with Sync off
    ArpTimeSource source = ArpTimeSource::synced;
    double gate = 0.5;  ///< 0-1, kept to 0.0001 (0.01 %)
    double swing = 0.0; ///< 0-200, kept to 0.01
};

class ArpClock
{
public:
    static constexpr std::int64_t swingUnitsPerStep = 120000;
    static constexpr std::int64_t gateUnitsPerFraction = 10000;
    /// A position's units per step.
    static constexpr std::int64_t unitsPerStep = swingUnitsPerStep * gateUnitsPerFraction;
    /// The shortest step, in samples.
    static constexpr std::uint64_t minimumStep = 2;

    ArpClock() noexcept : increment(rateFor(HostTempo::defaultBpm)) {}

    /// The sample rate; then as reset().
    void prepare(double sampleRateValue) noexcept
    {
        sampleRate = sampleRateValue > 0.0 && std::isfinite(sampleRateValue) ? sampleRateValue : 48000.0;
        reset();
    }

    /// Stopped, 120 BPM, no tick seen; the settings kept.
    void reset() noexcept
    {
        tempo.reset();
        running = false;
        anchorSample = 0;
        anchorPos = {};
        lastTick = 0;
        interval = 0;
        ticks = 0;
        pendingTick = false;
        increment = rateFor(tempo.bpm());
    }

    /// New settings from absolute sample `at`. A new Time keeps the phase
    /// within the step, as a tempo change does. Returns whether the samples
    /// of positions not yet reached have moved.
    bool setSettings(const ArpClockSettings& next, std::uint64_t at) noexcept
    {
        settings = next;
        delay = static_cast<std::int64_t>(std::llround(std::clamp(next.swing, 0.0, 200.0) * 100.0)) * 3;
        gateUnits = static_cast<std::int64_t>(std::llround(std::clamp(next.gate, 0.0, 1.0) * 10000.0));
        return setIncrement(rateFor(tempo.bpm()), at);
    }

    /// The host's tempo from absolute sample `at` (ignored if not valid).
    /// Returns whether the samples of positions not yet reached have moved.
    bool setTempo(double bpmValue, std::uint64_t at) noexcept
    {
        tempo.report(bpmValue);
        if (settings.source == ArpTimeSource::milliseconds)
        {
            return false;
        }
        return setIncrement(rateFor(tempo.bpm()), at);
    }

    [[nodiscard]] double bpm() const noexcept
    {
        return tempo.bpm();
    }

    [[nodiscard]] const ArpClockSettings& clockSettings() const noexcept
    {
        return settings;
    }

    /// Samples per step at the current rate (the tempo's, for an external
    /// clock).
    [[nodiscard]] double samplesPerStep() const noexcept
    {
        double length = 0.0;
        if (settings.source == ArpTimeSource::milliseconds)
        {
            length = static_cast<double>(std::llround(settings.milliseconds * 1000.0)) * sampleRate / 1.0e6;
        }
        else
        {
            const Ratio q = settings.value.quarterNotes();
            length = (60.0 * sampleRate * static_cast<double>(q.numerator())) /
                     (tempo.bpm() * static_cast<double>(q.denominator()));
        }
        return std::max(length, static_cast<double>(minimumStep));
    }

    /// The phase's increment per sample (2^-64 steps).
    [[nodiscard]] std::uint64_t phaseIncrement() const noexcept
    {
        return increment;
    }

    /// A sequence starting at absolute sample `at`, step 0 there.
    void start(std::uint64_t at) noexcept
    {
        running = true;
        anchorSample = at;
        anchorPos = {};
        pendingTick = false;
    }

    void stop() noexcept
    {
        running = false;
        pendingTick = false;
    }

    [[nodiscard]] bool isRunning() const noexcept
    {
        return running;
    }

    /// Swing's delay of a swung step, in 1/120000 of a step.
    [[nodiscard]] std::int64_t swingDelay() const noexcept
    {
        return delay;
    }

    /// Gate in 1/10000 (0.01 %).
    [[nodiscard]] std::int64_t gate() const noexcept
    {
        return gateUnits;
    }

    /// Whether step k (counted from the sequence's start) is swung.
    [[nodiscard]] static constexpr bool swung(std::uint64_t k) noexcept
    {
        return (k % 2U) == 1U;
    }

    /// Step k's onset as a position.
    [[nodiscard]] std::int64_t onsetUnits(std::uint64_t k) const noexcept
    {
        const std::int64_t d = swung(k) ? delay : 0;
        return (static_cast<std::int64_t>(k) * unitsPerStep) + (d * gateUnitsPerFraction);
    }

    /// Step k's own length, to the next onset, in 1/120000 of a step.
    [[nodiscard]] std::int64_t lengthUnits(std::uint64_t k) const noexcept
    {
        return (onsetUnits(k + 1) - onsetUnits(k)) / gateUnitsPerFraction;
    }

    /// The position at which step k's note ends.
    [[nodiscard]] std::int64_t gateEndUnits(std::uint64_t k) const noexcept
    {
        return onsetUnits(k) + (gateUnits * lengthUnits(k));
    }

    /// The first sample at or after a position (Time synced or in ms).
    [[nodiscard]] std::uint64_t sampleOf(std::int64_t units) const noexcept
    {
        const UInt128 target = toPosition(units);
        if (target <= anchorPos)
        {
            return anchorSample;
        }
        const UInt128 distance = subWide(target, anchorPos);
        if (distance.hi >= increment)
        {
            return std::numeric_limits<std::uint64_t>::max();
        }
        return anchorSample + divCeilWide(distance, increment);
    }

    /// The sample of step k's onset: from its position, or, for an external
    /// clock, from the last tick (none: the largest sample).
    [[nodiscard]] std::uint64_t onsetSample(std::uint64_t k) const noexcept
    {
        if (settings.source == ArpTimeSource::external)
        {
            if (!pendingTick)
            {
                return std::numeric_limits<std::uint64_t>::max();
            }
            return lastTick + externalSamples(onsetUnits(k) - (static_cast<std::int64_t>(k) * unitsPerStep));
        }
        return sampleOf(onsetUnits(k));
    }

    /// The sample at which step k's note ends, given its onset's sample:
    /// never before it.
    [[nodiscard]] std::uint64_t gateEndSample(std::uint64_t k, std::uint64_t onset) const noexcept
    {
        if (settings.source == ArpTimeSource::external)
        {
            const std::int64_t within = gateEndUnits(k) - (static_cast<std::int64_t>(k) * unitsPerStep);
            return std::max(onset, lastTick + externalSamples(within));
        }
        return std::max(onset, sampleOf(gateEndUnits(k)));
    }

    /// How far a position's sample follows its exact time, in [0, 1) of a
    /// sample (what noteOn(since) would take; not passed on, as decided).
    [[nodiscard]] double fractionOf(std::int64_t units) const noexcept
    {
        const UInt128 target = toPosition(units);
        const UInt128 over = subWide(positionAt(sampleOf(units)), target);
        return static_cast<double>(over.lo) / static_cast<double>(increment);
    }

    /// An external clock's tick at absolute sample `at`: the interval since
    /// the last one is kept, and, while a sequence runs, a step is due.
    void tick(std::uint64_t at) noexcept
    {
        if (ticks > 0)
        {
            interval = at - lastTick;
        }
        lastTick = at;
        ++ticks;
        pendingTick = running && settings.source == ArpTimeSource::external;
    }

    /// The step a tick made due has been played.
    void stepped() noexcept
    {
        pendingTick = false;
    }

private:
    /// 2^64 / samples per step, rounded up: exact from the tempo's double
    /// (its mantissa and exponent) or the time in microseconds.
    [[nodiscard]] std::uint64_t rateFor(double bpmValue) const noexcept
    {
        const auto fs = static_cast<std::uint64_t>(std::llround(sampleRate));
        // The increment is at most 2^64 / minimumStep.
        constexpr std::uint64_t ceiling = std::uint64_t{1} << 63U;
        if (settings.source == ArpTimeSource::milliseconds)
        {
            // L = us x fs / 10^6, so 2^64 / L = 2^64 x 10^6 / (us x fs).
            const auto us =
                static_cast<std::uint64_t>(std::max<long long>(std::llround(settings.milliseconds * 1000.0), 1));
            const std::uint64_t num = us * fs;
            if (num < minimumStep * 1000000U)
            {
                return ceiling;
            }
            return divCeilWide({.hi = 1000000U, .lo = 0}, num);
        }
        // L = 60 x fs x qn / (bpm x qd), so 2^64 / L = bpm x qd x 2^64 / (60 x fs x qn),
        // with bpm = m x 2^e exactly (m < 2^53).
        const Ratio q = settings.value.quarterNotes();
        int exponent = 0;
        const double mantissa = std::frexp(bpmValue, &exponent);
        const auto m = static_cast<std::uint64_t>(std::ldexp(mantissa, 53));
        const int shift = 64 + exponent - 53; // bpm >= 1, so exponent >= 1 and shift >= 12
        const std::uint64_t numerator = m * q.denominator();
        const std::uint64_t divisor = 60U * fs * q.numerator();
        const auto s = static_cast<unsigned>(std::clamp(shift, 1, 63));
        const UInt128 scaled{.hi = numerator >> (64U - s), .lo = numerator << s};
        if (scaled.hi >= divisor)
        {
            return ceiling;
        }
        return std::min(divCeilWide(scaled, divisor), ceiling);
    }

    /// Takes a new increment from sample `at`, the position kept there.
    bool setIncrement(std::uint64_t next, std::uint64_t at) noexcept
    {
        if (next == increment)
        {
            return false;
        }
        if (running)
        {
            anchorPos = positionAt(at);
            anchorSample = at;
        }
        increment = next;
        return running;
    }

    [[nodiscard]] UInt128 positionAt(std::uint64_t sample) const noexcept
    {
        return addWide(anchorPos, mulWide(sample - anchorSample, increment));
    }

    /// A position as whole steps and a 2^-64 fraction, rounded down.
    [[nodiscard]] static UInt128 toPosition(std::int64_t units) noexcept
    {
        const auto u = static_cast<std::uint64_t>(std::max<std::int64_t>(units, 0));
        const auto step = static_cast<std::uint64_t>(unitsPerStep);
        return {.hi = u / step, .lo = divModWide({.hi = u % step, .lo = 0}, step).quotient};
    }

    /// Samples after a tick for a position within its step, at the last
    /// interval (the tempo's step before there is one).
    [[nodiscard]] std::uint64_t externalSamples(std::int64_t units) const noexcept
    {
        const std::uint64_t length =
            interval > 0 ? interval : static_cast<std::uint64_t>(std::llround(samplesPerStep()));
        return divCeilWide(mulWide(static_cast<std::uint64_t>(std::max<std::int64_t>(units, 0)), length),
                           static_cast<std::uint64_t>(unitsPerStep));
    }

    ArpClockSettings settings;
    double sampleRate = 48000.0;
    HostTempo tempo;
    std::int64_t delay = 0;
    std::int64_t gateUnits = 5000;
    std::uint64_t increment = 0;
    bool running = false;
    std::uint64_t anchorSample = 0;
    UInt128 anchorPos;
    std::uint64_t lastTick = 0;
    std::uint64_t interval = 0;
    std::uint64_t ticks = 0;
    bool pendingTick = false;
};

} // namespace anoesis::dsp::sequencing
