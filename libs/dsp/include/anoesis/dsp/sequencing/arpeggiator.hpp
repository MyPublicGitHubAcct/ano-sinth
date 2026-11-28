// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/sequencing/arp_clock.hpp>
#include <anoesis/dsp/sequencing/arp_pattern.hpp>
#include <anoesis/dsp/sequencing/arp_steps.hpp>
#include <anoesis/dsp/sequencing/held_notes.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

/// The arpeggiator (M1.6 tasks 2-4; docs/dsp/arpeggiator-clock.md,
/// docs/dsp/arpeggiator-steps.md): the held keys, the pattern, the step
/// sequencer and the clock; keys and the host's tempo in; VoiceEvents and
/// Step Velocity's values out, at exact samples counted from
/// prepare()/reset().
///
/// - **A sequence** runs while any key is held. It starts at a key that
///   follows silence, with step 0 at that key's sample (or, for an external
///   clock, at the next tick), and ends when the set is empty after every
///   event at a sample. Key changes take effect at the next step (task 2).
/// - **The clock runs on** after a sequence ends, until a key after silence
///   restarts it, so Step Velocity keeps stepping (a release tail stays
///   gated); the notes play only while a sequence runs. Before the first
///   key since reset nothing runs, and Step Velocity is 0.
/// - **At each sample, in order:** a tempo change, a reset, untied gate
///   ends, key events, the empty-set check, a tick, tied ends where no step
///   plays, Step Velocity's gate end, the step (its notes, then Step
///   Velocity's value). So Gate 100% ends a note before the next starts (a
///   retrigger), and a quantised chord change plays the same whichever order
///   the host sends its offs and ons in.
/// - **Each note ends at its gate**, also after its keys go up. Its end is
///   kept as a sample and, while its sequence runs, recomputed from its
///   position whenever the clock's rate changes, so a tempo change moves it
///   with the step. Gate 0 plays nothing; the pattern still advances.
/// - **An overrun ends at the onset** (task 5): a note still sounding at a
///   step that plays notes, and not tied into it, ends there before the
///   step's note-ons (in key order), as Gate 100% does. Only a key after
///   silence within the last note's gate, or an external clock's tick before
///   the gate end estimated from the last interval, leaves one: so a new
///   sequence never slides from the old note, nor loses a note on its key.
/// - **The steps** (task 4, arp_steps.hpp): each step reads the step at the
///   pattern's Wrap count. Wherever the step sequencer is used (Mode Step or
///   Chord, or a Step velocity mode), a "-" step (velocity 0) is a rest that
///   consumes its note, and a Hold is a tie: no note-off at its gate; at the
///   next played onset the next note's on, then the tied note's off; a tied
///   key that the next step plays again continues as one note; a tie ends at
///   a rest, or when the sequence ends at the next onset; a held step plays
///   at Gate 0. The velocity modes are arp_steps.hpp's.
/// - **Step Velocity** is the step's velocity / 127 until its gate ends,
///   then 0; a held step runs on to the next onset; "-" is 0. One value per
///   sample (the last), written only when it changes; the engine ramps it
///   (modulation::ControllerRamp, 2 ms) for the voices.
/// - **Off** (ArpSteps::enabled false) the arpeggiator plays no notes, and
///   the keys still drive the clock and Step Velocity; the engine sends them
///   to the voices itself.
/// - **Settings** (setPattern(), setSteps()) are read at each step;
///   setClock() takes effect from the next process() call's first sample,
///   and a new Time keeps the phase within the step. A sounding note keeps
///   the end its Gate gave it.
/// - **An external clock** (R1): ticks and resets arrive with the block. A
///   reset arms the pattern, and the next tick plays its step 0.
/// - **The loop always ends:** every event at or before the current sample
///   is handled, the current sample never goes back, and every pass either
///   plays a step or moves on a sample, so no state (nor unsorted input) can
///   stop a block from finishing or emit events out of order.
///
/// The outputs are the caller's buffers: events past their ends are dropped
/// and counted. Nothing allocates; no exceptions; nothing reads the
/// transport or the song position.
/// Doc: docs/dsp/arpeggiator-clock.md, docs/dsp/arpeggiator-steps.md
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

/// Step Velocity's value (0-1) from a sample offset within the block.
struct StepVelocityEvent
{
    std::size_t offset = 0;
    float value = 0.0f;
};

/// How many events process() wrote, and how many didn't fit.
struct ArpWritten
{
    std::size_t count = 0;   ///< voice events
    std::size_t dropped = 0; ///< voice events that didn't fit
    std::size_t values = 0;  ///< Step Velocity's values
    std::size_t valuesDropped = 0;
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

    /// As prepared: no keys, no sequence, the clock stopped, Step Velocity
    /// 0, Random's stream from its seed, 120 BPM, sample 0. The settings are
    /// kept.
    void reset() noexcept
    {
        pattern.reset();
        held.clear();
        soundingCount = 0;
        running = false;
        clockRunning = false;
        armedReset = false;
        stepIndex = 0;
        counter.start();
        lastPress = 100;
        level = 0.0f;
        emitted = 0.0f;
        levelPending = false;
        levelAt = 0;
        gateEnd = never;
        gateUnits = 0;
        now = 0;
        clock.reset();
        clock.setSettings(clockSettings, 0);
        pendingClock = false;
    }

    void setPattern(const PatternSettings& settings) noexcept
    {
        patternSettings = settings;
    }

    void setSteps(const ArpSteps& settings) noexcept
    {
        steps = settings;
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

    /// Step Velocity's value now (after the last process() call).
    [[nodiscard]] float stepVelocity() const noexcept
    {
        return level;
    }

    /// Ends every note it is sounding, now: a note-off each at `offset` in
    /// `out` (the caller's block), in key order. Their own ends are dropped;
    /// the sequence, the clock and Step Velocity run on. (ArpRouter's switch
    /// turned off.)
    ArpWritten releaseNotes(std::size_t offset, std::span<VoiceEvent> out) noexcept
    {
        written = {};
        output = out;
        while (soundingCount > 0)
        {
            emitEnd(lowestKey(), offset);
        }
        return written;
    }

    /// One block of n samples, without Step Velocity's values.
    ArpWritten process(std::size_t n, std::span<const ArpKey> keys, const ArpInput& in,
                       std::span<VoiceEvent> out) noexcept
    {
        return process(n, keys, in, out, {});
    }

    /// One block of n samples. `keys` and the input's lists are sorted by
    /// offset (a key at or past n counts as at the block's end).
    ArpWritten process(std::size_t n, std::span<const ArpKey> keys, const ArpInput& in, std::span<VoiceEvent> out,
                       std::span<StepVelocityEvent> values) noexcept
    {
        written = {};
        output = out;
        valueOutput = values;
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
            auto at = never;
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
            at = std::min({at, nextOnset(), gateEnd});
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
            endNotes(at, offset, false);
            while (k < keys.size() && now + std::min(keys[k].offset, n) <= at)
            {
                if (keys[k].on)
                {
                    held.press(keys[k].key, keys[k].velocity);
                    lastPress = std::clamp(keys[k].velocity, 1, 127);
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
            const bool due = clockRunning && nextOnset() <= at;
            if (!(due && playing()))
            {
                endNotes(at, offset, true);
            }
            if (gateEnd <= at)
            {
                setLevel(at, 0.0f);
                gateEnd = never;
            }
            if (due)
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
        flushLevel();
        now = end;
        return written;
    }

private:
    static constexpr std::uint64_t never = std::numeric_limits<std::uint64_t>::max();

    struct Sounding
    {
        int key = 0;
        std::uint64_t off = 0;     ///< the end's sample
        std::int64_t endUnits = 0; ///< the end's position in its sequence
        bool positional = false;   ///< recomputed when the rate changes, while its sequence runs
        bool tied = false;         ///< ends at the next onset, handled by that step
        bool due = false;          ///< tied and ending at the step being played
    };

    [[nodiscard]] bool external() const noexcept
    {
        return clockSettings.source == ArpTimeSource::external;
    }

    /// Whether this step plays notes: a sequence runs and the arpeggiator is on.
    [[nodiscard]] bool playing() const noexcept
    {
        return running && steps.enabled;
    }

    [[nodiscard]] std::uint64_t nextOnset() const noexcept
    {
        return clockRunning ? clock.onsetSample(stepIndex) : never;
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

    void setLevel(std::uint64_t at, float v) noexcept
    {
        if (levelPending && levelAt != at)
        {
            flushLevel();
        }
        levelAt = at;
        level = v;
        levelPending = true;
    }

    /// One value per sample at most (the last), and only a change.
    void flushLevel() noexcept
    {
        if (levelPending && std::bit_cast<std::uint32_t>(level) != std::bit_cast<std::uint32_t>(emitted))
        {
            if (written.values < valueOutput.size())
            {
                valueOutput[written.values] = {.offset = static_cast<std::size_t>(levelAt - now), .value = level};
                ++written.values;
            }
            else
            {
                ++written.valuesDropped;
            }
            emitted = level;
        }
        levelPending = false;
    }

    /// Ends the notes due at `at`: the untied ones (before the keys), or the
    /// tied ones when no step plays here (after the keys). Order kept.
    void endNotes(std::uint64_t at, std::size_t offset, bool tiedOnes) noexcept
    {
        std::size_t kept = 0;
        for (std::size_t i = 0; i < soundingCount; ++i)
        {
            const auto& s = sounding[i];
            if (s.tied == tiedOnes && s.off <= at)
            {
                emit({.offset = offset, .kind = VoiceEventKind::noteOff, .value = s.key});
            }
            else
            {
                sounding[kept] = s;
                ++kept;
            }
        }
        soundingCount = kept;
    }

    /// The clock's rate changed at `at`: the running sequence's ends and
    /// Step Velocity's gate end move.
    void refreshEnds(std::uint64_t at) noexcept
    {
        for (std::size_t i = 0; i < soundingCount; ++i)
        {
            if (sounding[i].positional)
            {
                sounding[i].off = std::max(clock.sampleOf(sounding[i].endUnits), at);
            }
        }
        if (gateEnd != never && !external())
        {
            gateEnd = std::max(clock.sampleOf(gateUnits), at);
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

    /// After every event at a sample: an empty set ends the sequence (the
    /// clock runs on), and a key after silence starts one, restarting the
    /// clock (step 0 now, or at the next tick).
    void settle(std::uint64_t at) noexcept
    {
        if (held.empty())
        {
            if (running)
            {
                freezeEnds();
                // A tie with no known next onset (an external clock) ends here.
                for (std::size_t i = 0; i < soundingCount; ++i)
                {
                    if (sounding[i].tied && sounding[i].off == never)
                    {
                        sounding[i].off = at;
                    }
                }
            }
            running = false;
            return;
        }
        if (!running)
        {
            freezeEnds();
            running = true;
            clockRunning = true;
            stepIndex = 0;
            counter.start();
            pattern.start();
            clock.start(at);
            gateEnd = never;
        }
    }

    void onTick(std::uint64_t at) noexcept
    {
        if (clockRunning && armedReset && external())
        {
            stepIndex = 0;
            counter.start();
            if (running)
            {
                pattern.start();
            }
            armedReset = false;
        }
        clock.tick(at);
    }

    [[nodiscard]] int velocityFor(int keyVelocity, const ArpStep& st) const noexcept
    {
        const int s = std::max(stepVelocityOf(st), 1);
        switch (steps.velocity)
        {
        case VelocityMode::key:
            return keyVelocity;
        case VelocityMode::hold:
            return lastPress;
        case VelocityMode::step:
            return s;
        case VelocityMode::stepKey:
            return mixVelocities(keyVelocity, s);
        case VelocityMode::stepHold:
            return mixVelocities(lastPress, s);
        }
        return keyVelocity;
    }

    /// The tied note still sounding on `key` and due at this step, if any.
    [[nodiscard]] Sounding* dueOn(int key) noexcept
    {
        for (std::size_t i = 0; i < soundingCount; ++i)
        {
            if (sounding[i].due && sounding[i].key == key)
            {
                return &sounding[i];
            }
        }
        return nullptr;
    }

    void step(std::uint64_t at, std::size_t offset) noexcept
    {
        const std::uint64_t k = stepIndex;
        const ArpStep& st = steps.steps[counter.advance(patternSettings.wrap)];
        if (playing())
        {
            playNotes(at, offset, k, st);
        }
        stepVelocityAt(at, k, st);
        clock.stepped();
        ++stepIndex;
    }

    void playNotes(std::uint64_t at, std::size_t offset, std::uint64_t k, const ArpStep& st) noexcept
    {
        const bool applies = stepsApply(patternSettings.mode, steps.velocity);
        const bool tied = applies && st.hold;
        pattern.next(held, patternSettings, notes);
        if (applies && stepVelocityOf(st) == 0)
        {
            notes.count = 0; // a rest: the note is consumed
        }
        const bool plays = notes.count != 0 && (clock.gate() != 0 || tied);
        for (std::size_t i = 0; i < soundingCount; ++i)
        {
            sounding[i].due = sounding[i].tied && (sounding[i].off <= at || sounding[i].off == never);
        }
        // This step's ends: the next onset if tied, else its gate end.
        const bool positional = !external();
        const std::int64_t endUnits = tied ? clock.onsetUnits(k + 1) : clock.gateEndUnits(k);
        std::uint64_t off = 0;
        if (tied)
        {
            off = positional ? clock.sampleOf(endUnits) : never;
        }
        else
        {
            off = clock.gateEndSample(k, at);
        }
        if (plays)
        {
            // An overrun: still sounding, and not tied into this onset.
            for (auto i = lowestKey(true); i != soundingCount; i = lowestKey(true))
            {
                emitEnd(i, offset);
            }
            for (const auto& note : notes.view())
            {
                if (auto* s = dueOn(note.key))
                {
                    // A tied key played again: the same note, with this step's end.
                    *s = {.key = note.key, .off = off, .endUnits = endUnits, .positional = positional, .tied = tied};
                    continue;
                }
                emit({
                    .offset = offset,
                    .kind = VoiceEventKind::noteOn,
                    .value = note.key,
                    .velocity = velocityFor(note.velocity, st),
                });
                if (soundingCount < sounding.size())
                {
                    sounding[soundingCount] = {
                        .key = note.key,
                        .off = off,
                        .endUnits = endUnits,
                        .positional = positional,
                        .tied = tied,
                    };
                    ++soundingCount;
                }
            }
        }
        // The tied notes due here and not continued end now, after the ons.
        std::size_t i = 0;
        while (i < soundingCount)
        {
            if (!sounding[i].due)
            {
                ++i;
                continue;
            }
            emitEnd(i, offset);
        }
    }

    /// The sounding note with the lowest key (the first of equals), among
    /// those not due at this step if `overrunsOnly`; soundingCount if none.
    [[nodiscard]] std::size_t lowestKey(bool overrunsOnly = false) const noexcept
    {
        auto best = soundingCount;
        for (std::size_t i = 0; i < soundingCount; ++i)
        {
            if ((!overrunsOnly || !sounding[i].due) && (best == soundingCount || sounding[i].key < sounding[best].key))
            {
                best = i;
            }
        }
        return best;
    }

    /// The note-off for sounding[i], which leaves the list (order kept).
    void emitEnd(std::size_t i, std::size_t offset) noexcept
    {
        emit({.offset = offset, .kind = VoiceEventKind::noteOff, .value = sounding[i].key});
        for (std::size_t j = i + 1; j < soundingCount; ++j)
        {
            sounding[j - 1] = sounding[j];
        }
        --soundingCount;
    }

    void stepVelocityAt(std::uint64_t at, std::uint64_t k, const ArpStep& st) noexcept
    {
        const float v = static_cast<float>(stepVelocityOf(st)) / 127.0f;
        gateEnd = never;
        setLevel(at, v);
        if (!st.hold && v > 0.0f)
        {
            gateUnits = clock.gateEndUnits(k);
            const auto e = clock.gateEndSample(k, at);
            if (e <= at)
            {
                setLevel(at, 0.0f);
            }
            else
            {
                gateEnd = e;
            }
        }
    }

    PatternSettings patternSettings;
    ArpSteps steps;
    ArpClockSettings clockSettings;
    bool pendingClock = false;
    Pattern pattern;
    HeldNotes held;
    StepNotes notes;
    ArpClock clock;
    StepCounter counter;
    std::array<Sounding, maxSounding> sounding{};
    std::size_t soundingCount = 0;
    bool running = false;      ///< a sequence: keys held since a key after silence
    bool clockRunning = false; ///< the clock: from the first key, running on
    bool armedReset = false;
    std::uint64_t stepIndex = 0;
    int lastPress = 100;
    float level = 0.0f;
    float emitted = 0.0f;
    bool levelPending = false;
    std::uint64_t levelAt = 0;
    std::uint64_t gateEnd = never; ///< Step Velocity's gate end
    std::int64_t gateUnits = 0;
    std::uint64_t now = 0;
    std::span<VoiceEvent> output;
    std::span<StepVelocityEvent> valueOutput;
    ArpWritten written;
};

} // namespace anoesis::dsp::sequencing
