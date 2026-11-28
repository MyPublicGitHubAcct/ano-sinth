// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/sequencing/arp_clock.hpp>
#include <anoesis/dsp/sequencing/arp_pattern.hpp>
#include <anoesis/dsp/sequencing/held_notes.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

/// The arpeggiator (M1.6 tasks 2 and 3; docs/dsp/arpeggiator-clock.md): the
/// held keys, the pattern and the clock, keys and the host's tempo in,
/// VoiceEvents out at exact samples counted from prepare()/reset().
///
/// - **A sequence** runs while any key is held. It starts at a key that
///   follows silence, with step 0 at that key's sample (or, for an external
///   clock, at the next tick), and ends when the set is empty after every
///   event at a sample. Key changes take effect at the next step (task 2).
/// - **At each sample, in order:** a tempo change, a reset, gate ends, key
///   events, the empty-set check, a tick, the step. So Gate 100% ends a note
///   before the next note starts (a retrigger), and a quantised chord change
///   plays the same whichever order the host sends its offs and ons in.
/// - **Each note ends at its gate**, also after its keys go up. Its end is
///   kept as a sample and, while its sequence runs, recomputed from its
///   position whenever the clock's rate changes, so a tempo change moves it
///   with the step. Gate 0 plays nothing; the pattern still advances.
/// - **Settings** (setPattern(), setClock()) take effect from the next
///   process() call's first sample; a new Time keeps the phase within the
///   step. A sounding note keeps the end its Gate gave it.
/// - **An external clock** (R1): ticks and resets arrive with the block. A
///   reset arms the pattern, and the next tick plays its step 0.
/// - **The loop always ends:** every event at or before the current sample
///   is handled, the current sample never goes back, and every pass either
///   plays a step or moves on a sample, so no state (nor unsorted input) can
///   stop a block from finishing or emit events out of order.
///
/// The output is a caller's buffer: events past its end are dropped and
/// counted. Nothing allocates; no exceptions; nothing reads the transport
/// or the song position.
/// Doc: docs/dsp/arpeggiator-clock.md, docs/dsp/arpeggiator-pattern.md
namespace anoesis::dsp::sequencing
{

/// A key event at a sample offset within its block.
struct ArpKey
{
    std::size_t offset = 0;
    bool on = true;
    int key = 60;
    int velocity = 100;
};

/// A tempo the host reports from a sample offset within the block.
struct ArpTempo
{
    std::size_t offset = 0;
    double bpm = 120.0;
};

/// What the host passes with a block besides the keys (each sorted by
/// offset).
struct ArpInput
{
    std::span<const ArpTempo> tempo;
    std::span<const std::size_t> ticks;  ///< external clock ticks
    std::span<const std::size_t> resets; ///< external resets
};

/// How many events process() wrote, and how many didn't fit.
struct ArpWritten
{
    std::size_t count = 0;
    std::size_t dropped = 0;
};

class Arpeggiator
{
public:
    /// The most notes sounding at once (a chord of every key, and its last
    /// step still ringing when the next starts).
    static constexpr std::size_t maxSounding = 256;

    explicit Arpeggiator(std::uint64_t seed) noexcept : pattern(seed) {}

    /// The sample rate; then as reset().
    void prepare(double sampleRate) noexcept
    {
        clock.prepare(sampleRate);
        reset();
    }

    /// As prepared: no keys, no sequence, Random's stream from its seed,
    /// 120 BPM, sample 0. The settings are kept.
    void reset() noexcept
    {
        pattern.reset();
        held.clear();
        soundingCount = 0;
        running = false;
        armedReset = false;
        stepIndex = 0;
        now = 0;
        clock.reset();
        clock.setSettings(clockSettings, 0);
        pendingClock = false;
    }

    void setPattern(const PatternSettings& settings) noexcept
    {
        patternSettings = settings;
    }

    /// From the next process() call's first sample.
    void setClock(const ArpClockSettings& settings) noexcept
    {
        clockSettings = settings;
        pendingClock = true;
    }

    [[nodiscard]] const ArpClock& stepClock() const noexcept
    {
        return clock;
    }

    /// One block of n samples. `keys` and the input's lists are sorted by
    /// offset (a key at or past n counts as at the block's end).
    ArpWritten process(std::size_t n, std::span<const ArpKey> keys, const ArpInput& in,
                       std::span<VoiceEvent> out) noexcept
    {
        written = {};
        output = out;
        const auto end = now + n;
        if (pendingClock)
        {
            if (clock.setSettings(clockSettings, now))
            {
                refreshEnds(now);
            }
            pendingClock = false;
        }
        std::size_t t = 0;
        std::size_t k = 0;
        std::size_t tick = 0;
        std::size_t r = 0;
        std::uint64_t floor = now;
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
            at = std::min(at, nextOnset());
            for (std::size_t i = 0; i < soundingCount; ++i)
            {
                at = std::min(at, sounding[i].off);
            }
            at = std::max(at, floor);
            if (at >= end)
            {
                break;
            }
            floor = at;
            const auto offset = static_cast<std::size_t>(at - now);
            if (t < in.tempo.size() && now + in.tempo[t].offset <= at)
            {
                // A tempo change first: positions are kept, their samples recomputed.
                while (t < in.tempo.size() && now + in.tempo[t].offset <= at)
                {
                    if (clock.setTempo(in.tempo[t].bpm, at))
                    {
                        refreshEnds(at);
                    }
                    ++t;
                }
                continue;
            }
            while (r < in.resets.size() && now + in.resets[r] <= at)
            {
                armedReset = true;
                ++r;
            }
            endNotes(at, offset);
            while (k < keys.size() && now + std::min(keys[k].offset, n) <= at)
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
            while (tick < in.ticks.size() && now + in.ticks[tick] <= at)
            {
                onTick(at);
                ++tick;
            }
            if (running && nextOnset() <= at)
            {
                // A step can end its own notes at this sample: one more pass here.
                step(at, offset);
            }
            else
            {
                // Everything at this sample is done: the next pass starts after it.
                floor = at + 1;
            }
        }
        now = end;
        return written;
    }

private:
    struct Sounding
    {
        int key = 0;
        std::uint64_t off = 0;     ///< the end's sample
        std::int64_t endUnits = 0; ///< the end's position in its sequence
        bool positional = false;   ///< recomputed when the rate changes, while its sequence runs
    };

    [[nodiscard]] std::uint64_t nextOnset() const noexcept
    {
        return running ? clock.onsetSample(stepIndex) : std::numeric_limits<std::uint64_t>::max();
    }

    void emit(const VoiceEvent& e) noexcept
    {
        if (written.count < output.size())
        {
            output[written.count] = e;
            ++written.count;
        }
        else
        {
            ++written.dropped;
        }
    }

    void endNotes(std::uint64_t at, std::size_t offset) noexcept
    {
        std::size_t kept = 0;
        for (std::size_t i = 0; i < soundingCount; ++i)
        {
            if (sounding[i].off <= at)
            {
                emit({.offset = offset, .kind = VoiceEventKind::noteOff, .value = sounding[i].key});
            }
            else
            {
                sounding[kept] = sounding[i];
                ++kept;
            }
        }
        soundingCount = kept;
    }

    /// The clock's rate changed at `at`: the running sequence's ends move.
    void refreshEnds(std::uint64_t at) noexcept
    {
        for (std::size_t i = 0; i < soundingCount; ++i)
        {
            if (sounding[i].positional)
            {
                sounding[i].off = std::max(clock.sampleOf(sounding[i].endUnits), at);
            }
        }
    }

    /// Ends stop following the clock once their sequence is over.
    void freezeEnds() noexcept
    {
        for (std::size_t i = 0; i < soundingCount; ++i)
        {
            sounding[i].positional = false;
        }
    }

    /// After every event at a sample: an empty set ends the sequence, and a
    /// key after silence starts one (step 0 now, or at the next tick).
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
            return;
        }
        if (!running)
        {
            freezeEnds();
            running = true;
            stepIndex = 0;
            pattern.start();
            clock.start(at);
        }
    }

    void onTick(std::uint64_t at) noexcept
    {
        if (running && armedReset && clockSettings.source == ArpTimeSource::external)
        {
            stepIndex = 0;
            pattern.start();
            armedReset = false;
        }
        clock.tick(at);
    }

    void step(std::uint64_t at, std::size_t offset) noexcept
    {
        pattern.next(held, patternSettings, notes);
        const std::uint64_t k = stepIndex;
        if (clock.gate() != 0)
        {
            const std::uint64_t off = clock.gateEndSample(k, at);
            const bool positional = clockSettings.source != ArpTimeSource::external;
            for (const auto& note : notes.view())
            {
                emit({.offset = offset, .kind = VoiceEventKind::noteOn, .value = note.key, .velocity = note.velocity});
                if (soundingCount < sounding.size())
                {
                    sounding[soundingCount] = {
                        .key = note.key,
                        .off = off,
                        .endUnits = clock.gateEndUnits(k),
                        .positional = positional,
                    };
                    ++soundingCount;
                }
            }
        }
        clock.stepped();
        ++stepIndex;
    }

    PatternSettings patternSettings;
    ArpClockSettings clockSettings;
    bool pendingClock = false;
    Pattern pattern;
    HeldNotes held;
    StepNotes notes;
    ArpClock clock;
    std::array<Sounding, maxSounding> sounding{};
    std::size_t soundingCount = 0;
    bool running = false;
    bool armedReset = false;
    std::uint64_t stepIndex = 0;
    std::uint64_t now = 0;
    std::span<VoiceEvent> output;
    ArpWritten written;
};

} // namespace anoesis::dsp::sequencing
