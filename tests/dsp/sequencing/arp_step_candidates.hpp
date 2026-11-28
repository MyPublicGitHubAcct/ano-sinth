// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The step sequencer's stage-1 candidates (M1.6 task 4; docs/dsp/
// arpeggiator-steps.md), each as a setting of one arpeggiator loop: the
// library's (dsp::sequencing::Arpeggiator, task 3) with the 16 steps, the
// five velocity modes, rests, ties and Step Velocity added. It drives the
// library's HeldNotes, Pattern and ArpClock, so with the steps neutral
// (Velocity Key, no rest, no hold) it is the library's arpeggiator to the
// bit (tested).
//
// - **The step a clock step reads:** the pattern's Wrap-restarted count (the
//   step modes' own position), or the clock's step modulo 16.
// - **Where rests and holds apply:** wherever the step sequencer is used
//   (Mode Step or Chord, or a Step velocity mode; the developer), always,
//   in the step modes only, or in the Step velocity modes only.
// - **A rest ("-", velocity 0):** consumes the note that step would have
//   played, or keeps it for the next played step (the note modes).
// - **A tie (Hold):** no note-off at the gate; at the next played onset the
//   next note's on, then the tied note's off (a legato overlap), a tied key
//   played again continuing as one note; the same without that merge (a
//   break: the allocator's note-off ends both); or the tied note sounding on
//   to the next step's gate end. Into a rest: it ends at the rest's onset,
//   at the rest's gate end, or ties across the rest.
// - **Velocity:** Key, Hold (the newest key held, or the last pressed),
//   Step, Step+Key and Step+Hold mixed as a product, the mean or the
//   minimum.
// - **Step Velocity (the global source, 0-1):** its shape (a gate: the
//   step's velocity until its gate ends, a held step on to the next onset;
//   the whole step; the whole step with a rest holding the last value), and
//   its clock with the arpeggiator off (the arpeggiator's sequence; that
//   sequence running on after the keys go up; restarted at every key; free
//   from reset), and its value while stopped (0 or the last). Its edges
//   (hard or ramped) are the renderer's (StepEngine), so the source's events
//   are values at samples, constant between them.
//
// Nothing allocates; the outputs are the caller's buffers.

#pragma once

#include "../oscillators/oscillator_support.hpp"
#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/modulation/controller_ramp.hpp>
#include <anoesis/dsp/modulation/registry.hpp>
#include <anoesis/dsp/modulation/route_compiler.hpp>
#include <anoesis/dsp/modulation/routing.hpp>
#include <anoesis/dsp/modulation/source_context.hpp>
#include <anoesis/dsp/oscillators/waveform.hpp>
#include <anoesis/dsp/sequencing/arp_clock.hpp>
#include <anoesis/dsp/sequencing/arp_modes.hpp>
#include <anoesis/dsp/sequencing/arp_pattern.hpp>
#include <anoesis/dsp/sequencing/arpeggiator.hpp>
#include <anoesis/dsp/sequencing/held_notes.hpp>
#include <anoesis/dsp/voice/voice.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>
#include <anoesis/dsp/voice/voice_knobs.hpp>

#include <anoesis/test/buffer.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <vector>

namespace anoesis::test::arp_step
{

namespace dsp = anoesis::dsp;
namespace seq = anoesis::dsp::sequencing;
namespace mod = anoesis::dsp::modulation;

// --- The settings ------------------------------------------------------------------------------

/// The Velocity menu, in the demo's order (AR13).
enum class VelocityMode : std::uint8_t
{
    key,      ///< each note its key's velocity
    hold,     ///< every note the held velocity (HoldVelocity)
    step,     ///< the step's velocity
    stepKey,  ///< the key's velocity mixed with the step's (Mix)
    stepHold, ///< the held velocity mixed with the step's
};

/// One step of the sequencer: a transpose (-24 to +24, the step modes), a
/// velocity (0-127; 0 is "-", a rest) and a Hold (a tie).
struct Step
{
    int transpose = 0;
    int velocity = 127;
    bool hold = false;
};
using Steps = std::array<Step, seq::stepCount>;

/// Which of the 16 steps a clock step reads.
enum class StepIndex : std::uint8_t
{
    wrapCount, ///< the pattern's own count: restarted by Wrap (Wrap 0: 16), as the step modes' transpose
    sixteen,   ///< the clock's step modulo 16, whatever Wrap
};

/// Where a "-" is a rest and a Hold a tie.
enum class StepUse : std::uint8_t
{
    whenUsed,          ///< Mode Step or Chord, or a Step velocity mode (the developer)
    always,            ///< in every mode and velocity mode
    stepModesOnly,     ///< Mode Step or Chord only
    velocityModesOnly, ///< a Step velocity mode only
};

/// What a rest does to the note modes' pattern (the step modes' step is the
/// pattern's position, so a rest there always takes its step).
enum class Rest : std::uint8_t
{
    consume, ///< the pattern moves on: the rest's note is lost
    keep,    ///< the pattern waits: the next played step plays the note
};

/// What a tied (held) step's note does at the next played onset.
enum class Tie : std::uint8_t
{
    legato,        ///< the next note's on, then the tied note's off; a tied key played again continues as one note
    legatoNoMerge, ///< the same, but a tied key played again is a note-on and a note-off (a break)
    overlapStep,   ///< the tied note sounds on to the next step's gate end
};

/// A tied note followed by a rest (or a step that plays nothing).
enum class TieIntoRest : std::uint8_t
{
    endAtRest,   ///< it ends at the rest's onset (as Gate 100%)
    restGate,    ///< it ends at the rest's gate end (the rest's own length)
    throughRest, ///< it ties across the rest, into the next played note
};

/// How Step+Key and Step+Hold mix the velocities (both 1-127).
enum class VelocityMix : std::uint8_t
{
    product, ///< a x s / 127, rounded, at least 1: a step at 127 leaves a key unchanged
    mean,    ///< (a + s) / 2, rounded
    minimum, ///< the smaller
};

/// The Hold velocity mode's velocity.
enum class HoldVelocity : std::uint8_t
{
    newestHeld,  ///< the newest key still held
    lastPressed, ///< the last key pressed, held or not
};

/// Step Velocity's value over a step.
enum class Shape : std::uint8_t
{
    gate,           ///< the step's velocity until its gate ends, then 0; a held step on to the next onset
    steps,          ///< the step's velocity for the whole step; a rest 0
    stepsRestHolds, ///< the whole step; a rest keeps the last value (M23's first hypothesis)
};

/// What clocks Step Velocity (with the arpeggiator off; with it on, the
/// sequence and runOn rules follow the arpeggiator's own steps).
enum class SourceClock : std::uint8_t
{
    sequence,  ///< the arpeggiator's sequence: from a key after silence, while any key is held
    runOn,     ///< from a key after silence, running on after the keys go up
    everyNote, ///< the sequence, restarted at every key pressed
    free,      ///< from reset, never restarted
};

/// Step Velocity's value while its clock is stopped.
enum class Stopped : std::uint8_t
{
    zero,
    hold, ///< the last value
};

/// The defaults are the project owner's decision (2026-11-28).
struct StepSettings
{
    Steps steps{};
    VelocityMode velocity = VelocityMode::key;
    bool enabled = true; ///< the arpeggiator on (off: only Step Velocity runs)
    StepIndex index = StepIndex::wrapCount;
    StepUse use = StepUse::whenUsed;
    Rest rest = Rest::consume;
    Tie tie = Tie::legato;
    TieIntoRest intoRest = TieIntoRest::endAtRest;
    VelocityMix mix = VelocityMix::product;
    HoldVelocity holdVelocity = HoldVelocity::lastPressed;
    Shape shape = Shape::gate;
    SourceClock sourceClock = SourceClock::runOn;
    Stopped stopped = Stopped::zero;
    /// Task 5's overrun rule (decided 2026-11-28, built in the library): a
    /// note still sounding at a step that plays, and not tied into it, ends
    /// there before the ons, in key order. Off for stage 1's figures; on for
    /// the library comparisons.
    bool endOverruns = false;
};

// --- Pure rules --------------------------------------------------------------------------------

[[nodiscard]] constexpr bool isStepMode(seq::ArpMode m) noexcept
{
    const auto k = seq::modeRow(m).kind;
    return k == seq::ModeKind::step || k == seq::ModeKind::chord;
}

[[nodiscard]] constexpr bool isStepVelocity(VelocityMode v) noexcept
{
    return v == VelocityMode::step || v == VelocityMode::stepKey || v == VelocityMode::stepHold;
}

/// Whether rests and holds apply in this mode and velocity mode.
[[nodiscard]] constexpr bool stepsApply(StepUse use, seq::ArpMode m, VelocityMode v) noexcept
{
    switch (use)
    {
    case StepUse::whenUsed:
        return isStepMode(m) || isStepVelocity(v);
    case StepUse::always:
        return true;
    case StepUse::stepModesOnly:
        return isStepMode(m);
    case StepUse::velocityModesOnly:
        return isStepVelocity(v);
    }
    return false;
}

/// Two velocities (1-127) mixed; at least 1.
[[nodiscard]] constexpr int mixVelocities(VelocityMix m, int a, int s) noexcept
{
    int v = 0;
    switch (m)
    {
    case VelocityMix::product:
        v = ((a * s * 2) + 127) / 254; // a x s / 127, rounded half up
        break;
    case VelocityMix::mean:
        v = (a + s + 1) / 2;
        break;
    case VelocityMix::minimum:
        v = std::min(a, s);
        break;
    }
    return std::clamp(v, 1, 127);
}

[[nodiscard]] constexpr int clampStepVelocity(int v) noexcept
{
    return std::clamp(v, 0, 127);
}

/// The step a clock step reads: the pattern's count (Pattern::position() over
/// 16, restarted by Wrap), or the step modulo 16.
class StepCounter
{
public:
    void start() noexcept
    {
        nextPosition = 0;
        sinceWrap = 0;
        played = 0;
    }

    std::size_t advance(StepIndex rule, std::size_t wrapSetting) noexcept
    {
        const std::size_t wrap = std::min(wrapSetting, seq::maxWrap);
        std::size_t p = 0;
        if (rule == StepIndex::sixteen)
        {
            p = static_cast<std::size_t>(played % seq::stepCount);
        }
        else
        {
            p = nextPosition % seq::stepCount;
            if (wrap != 0 && sinceWrap >= wrap)
            {
                p = 0;
                sinceWrap = 0;
            }
            nextPosition = (p + 1) % seq::stepCount;
            ++sinceWrap;
        }
        ++played;
        return p;
    }

private:
    std::size_t nextPosition = 0;
    std::size_t sinceWrap = 0;
    std::uint64_t played = 0;
};

[[nodiscard]] inline bool sameLevel(float a, float b) noexcept
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

// --- The loop ----------------------------------------------------------------------------------

/// Step Velocity's value from a sample offset within the block.
struct LevelEvent
{
    std::size_t offset = 0;
    float level = 0.0f;
};

struct StepWritten
{
    std::size_t notes = 0;
    std::size_t levels = 0;
    std::size_t dropped = 0;
};

/// What the step arpeggiator played at one step (for the report).
struct StepRecord
{
    std::uint64_t at = 0;
    std::uint64_t k = 0;
    std::size_t index = 0; ///< the step it read
    bool rest = false;
    bool tied = false;
    std::size_t notes = 0;
    int firstKey = -1;
    int firstVelocity = 0;
};

/// Records each step (allocates; the report only).
class StepLog
{
public:
    virtual void stepPlayed(const StepRecord& r) = 0;

protected:
    StepLog() = default;
    ~StepLog() = default;
    StepLog(const StepLog&) = default;
    StepLog& operator=(const StepLog&) = default;
    StepLog(StepLog&&) = default;
    StepLog& operator=(StepLog&&) = default;
};

class StepArp
{
public:
    static constexpr std::size_t maxSounding = 256;

    explicit StepArp(std::uint64_t seed) noexcept : pattern(seed) {}

    void prepare(double sampleRate) noexcept
    {
        arp.clock.prepare(sampleRate);
        src.clock.prepare(sampleRate);
        reset();
    }

    void reset() noexcept
    {
        pattern.reset();
        held.clear();
        soundingCount = 0;
        arpRunning = false;
        srcRunning = false;
        srcSilence = true;
        armedReset = false;
        srcArmed = false;
        arp.step = 0;
        src.step = 0;
        arp.counter.start();
        src.counter.start();
        now = 0;
        lastPress = 100;
        level = 0.0f;
        emitted = 0.0f;
        levelPending = false;
        srcGateEnd = never;
        arp.clock.reset();
        src.clock.reset();
        arp.clock.setSettings(clockSettings, 0);
        src.clock.setSettings(clockSettings, 0);
        pendingClock = false;
        freeArmed = true;
    }

    void setPattern(const seq::PatternSettings& s) noexcept
    {
        patternSettings = s;
        syncTranspose();
    }

    void setSteps(const StepSettings& s) noexcept
    {
        steps = s;
        syncTranspose();
    }

    void setClock(const seq::ArpClockSettings& s) noexcept
    {
        clockSettings = s;
        pendingClock = true;
    }

    void setLog(StepLog* l) noexcept
    {
        log = l;
    }

    [[nodiscard]] float stepVelocity() const noexcept
    {
        return level;
    }

    /// How many times Step Velocity's clock has (re)started (the report).
    [[nodiscard]] std::uint64_t sourceStarts() const noexcept
    {
        return starts;
    }

    /// One block of n samples: keys, the tempo, ticks and resets in (each
    /// sorted by offset); voice events and Step Velocity's values out.
    StepWritten process(std::size_t n, std::span<const seq::ArpKey> keys, const seq::ArpInput& in,
                        std::span<dsp::VoiceEvent> out, std::span<LevelEvent> levelsOut) noexcept
    {
        written = {};
        output = out;
        levelOutput = levelsOut;
        const auto end = now + n;
        if (pendingClock)
        {
            if (arp.clock.setSettings(clockSettings, now))
            {
                refreshEnds(now);
            }
            if (src.clock.setSettings(clockSettings, now))
            {
                refreshSourceGate(now);
            }
            pendingClock = false;
        }
        if (freeArmed && steps.sourceClock == SourceClock::free)
        {
            startSource(now);
        }
        freeArmed = false;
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
            at = std::min({at, arpOnset(), sourceOnset(), srcGateEnd});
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
                while (t < in.tempo.size() && now + in.tempo[t].offset <= at)
                {
                    if (arp.clock.setTempo(in.tempo[t].bpm, at))
                    {
                        refreshEnds(at);
                    }
                    if (src.clock.setTempo(in.tempo[t].bpm, at))
                    {
                        refreshSourceGate(at);
                    }
                    ++t;
                }
                continue;
            }
            while (r < in.resets.size() && now + in.resets[r] <= at)
            {
                armedReset = true;
                srcArmed = true;
                ++r;
            }
            endNotes(at, offset, false);
            bool pressed = false;
            while (k < keys.size() && now + std::min(keys[k].offset, n) <= at)
            {
                if (keys[k].on)
                {
                    held.press(keys[k].key, keys[k].velocity);
                    lastPress = std::clamp(keys[k].velocity, 1, 127);
                    pressed = true;
                }
                else
                {
                    held.release(keys[k].key);
                }
                ++k;
            }
            settleArp(at);
            settleSource(at, pressed);
            while (tick < in.ticks.size() && now + in.ticks[tick] <= at)
            {
                onTick(at);
                ++tick;
            }
            const bool arpDue = arpRunning && arpOnset() <= at;
            if (!arpDue)
            {
                endNotes(at, offset, true);
            }
            if (srcGateEnd <= at)
            {
                setLevel(at, 0.0f);
                srcGateEnd = never;
            }
            bool stepped = false;
            if (arpDue)
            {
                arpStep(at, offset);
                stepped = true;
            }
            if (srcRunning && sourceOnset() <= at)
            {
                sourceStep(at);
                stepped = true;
            }
            if (!stepped)
            {
                floor = at + 1;
            }
        }
        flushLevel();
        now = end;
        return written;
    }

private:
    static constexpr std::uint64_t never = std::numeric_limits<std::uint64_t>::max();

    struct Sequence
    {
        seq::ArpClock clock;
        std::uint64_t step = 0;
        StepCounter counter;
    };

    struct Sounding
    {
        int key = 0;
        std::uint64_t off = 0;
        std::int64_t endUnits = 0;
        bool positional = false;
        bool tied = false; ///< ends at the next onset, handled by that step
        bool due = false;  ///< tied and ending at the step being played
    };

    void syncTranspose() noexcept
    {
        for (std::size_t i = 0; i < seq::stepCount; ++i)
        {
            patternSettings.transpose[i] = steps.steps[i].transpose;
        }
    }

    [[nodiscard]] bool external() const noexcept
    {
        return clockSettings.source == seq::ArpTimeSource::external;
    }

    [[nodiscard]] std::uint64_t arpOnset() const noexcept
    {
        return arpRunning ? arp.clock.onsetSample(arp.step) : never;
    }

    [[nodiscard]] std::uint64_t sourceOnset() const noexcept
    {
        return srcRunning ? src.clock.onsetSample(src.step) : never;
    }

    void emit(const dsp::VoiceEvent& e) noexcept
    {
        if (written.notes < output.size())
        {
            output[written.notes] = e;
            ++written.notes;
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

    /// One value per sample at most, and only a change.
    void flushLevel() noexcept
    {
        if (levelPending && !sameLevel(level, emitted))
        {
            if (written.levels < levelOutput.size())
            {
                levelOutput[written.levels] = {.offset = static_cast<std::size_t>(levelAt - now), .level = level};
                ++written.levels;
            }
            else
            {
                ++written.dropped;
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
                emit({.offset = offset, .kind = dsp::VoiceEventKind::noteOff, .value = s.key});
            }
            else
            {
                sounding[kept] = s;
                ++kept;
            }
        }
        soundingCount = kept;
    }

    void refreshEnds(std::uint64_t at) noexcept
    {
        for (std::size_t i = 0; i < soundingCount; ++i)
        {
            if (sounding[i].positional)
            {
                sounding[i].off = std::max(arp.clock.sampleOf(sounding[i].endUnits), at);
            }
        }
    }

    void refreshSourceGate(std::uint64_t at) noexcept
    {
        if (srcGateEnd != never && !external())
        {
            srcGateEnd = std::max(src.clock.sampleOf(srcGateUnits), at);
        }
    }

    void freezeEnds() noexcept
    {
        for (std::size_t i = 0; i < soundingCount; ++i)
        {
            sounding[i].positional = false;
        }
    }

    void settleArp(std::uint64_t at) noexcept
    {
        if (!steps.enabled)
        {
            return;
        }
        if (held.empty())
        {
            if (arpRunning)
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
            arpRunning = false;
            arp.clock.stop();
            return;
        }
        if (!arpRunning)
        {
            freezeEnds();
            arpRunning = true;
            arp.step = 0;
            arp.counter.start();
            pattern.start();
            arp.clock.start(at);
        }
    }

    void startSource(std::uint64_t at) noexcept
    {
        ++starts;
        srcRunning = true;
        src.step = 0;
        src.counter.start();
        src.clock.start(at);
        srcGateEnd = never;
    }

    void stopSource(std::uint64_t at) noexcept
    {
        srcRunning = false;
        src.clock.stop();
        srcGateEnd = never;
        if (steps.stopped == Stopped::zero)
        {
            setLevel(at, 0.0f);
        }
    }

    void settleSource(std::uint64_t at, bool pressed) noexcept
    {
        switch (steps.sourceClock)
        {
        case SourceClock::sequence:
        case SourceClock::everyNote:
            if (held.empty())
            {
                if (srcRunning)
                {
                    stopSource(at);
                }
            }
            else if (!srcRunning || (pressed && steps.sourceClock == SourceClock::everyNote))
            {
                startSource(at);
            }
            break;
        case SourceClock::runOn:
            if (held.empty())
            {
                srcSilence = true;
            }
            else if (!srcRunning || srcSilence)
            {
                startSource(at);
                srcSilence = false;
            }
            break;
        case SourceClock::free:
            break;
        }
    }

    void onTick(std::uint64_t at) noexcept
    {
        if (arpRunning && armedReset && external())
        {
            arp.step = 0;
            arp.counter.start();
            pattern.start();
            armedReset = false;
        }
        arp.clock.tick(at);
        if (srcRunning && srcArmed && external())
        {
            src.step = 0;
            src.counter.start();
            srcArmed = false;
            armedReset = false; // the one reset, taken (the notes restart at their next sequence anyway)
        }
        src.clock.tick(at);
    }

    [[nodiscard]] int heldVelocity() const noexcept
    {
        if (steps.holdVelocity == HoldVelocity::lastPressed || held.empty())
        {
            return lastPress;
        }
        return held.velocityOf(held.newest());
    }

    [[nodiscard]] int velocityFor(int keyVelocity, int stepVelocityValue) const noexcept
    {
        const int s = std::max(clampStepVelocity(stepVelocityValue), 1);
        switch (steps.velocity)
        {
        case VelocityMode::key:
            return keyVelocity;
        case VelocityMode::hold:
            return heldVelocity();
        case VelocityMode::step:
            return s;
        case VelocityMode::stepKey:
            return mixVelocities(steps.mix, keyVelocity, s);
        case VelocityMode::stepHold:
            return mixVelocities(steps.mix, heldVelocity(), s);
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

    void arpStep(std::uint64_t at, std::size_t offset) noexcept
    {
        const std::uint64_t k = arp.step;
        const std::size_t index = arp.counter.advance(steps.index, patternSettings.wrap);
        const Step& st = steps.steps[index];
        const bool applies = stepsApply(steps.use, patternSettings.mode, steps.velocity);
        const bool rest = applies && clampStepVelocity(st.velocity) == 0;
        const bool tied = applies && st.hold;
        notes.count = 0;
        if (!rest || steps.rest != Rest::keep || isStepMode(patternSettings.mode))
        {
            pattern.next(held, patternSettings, notes);
        }
        if (rest)
        {
            notes.count = 0;
        }
        const bool plays = notes.count != 0 && (arp.clock.gate() != 0 || tied);
        for (std::size_t i = 0; i < soundingCount; ++i)
        {
            sounding[i].due = sounding[i].tied && (sounding[i].off <= at || sounding[i].off == never);
        }
        // This step's ends: the next onset if tied, else its gate end.
        const bool positional = !external();
        const std::int64_t endUnits = tied ? arp.clock.onsetUnits(k + 1) : arp.clock.gateEndUnits(k);
        std::uint64_t off = 0;
        if (tied)
        {
            off = positional ? arp.clock.sampleOf(endUnits) : never;
        }
        else
        {
            off = arp.clock.gateEndSample(k, at);
        }
        if (plays)
        {
            while (steps.endOverruns)
            {
                auto low = soundingCount;
                for (std::size_t i = 0; i < soundingCount; ++i)
                {
                    if (!sounding[i].due && (low == soundingCount || sounding[i].key < sounding[low].key))
                    {
                        low = i;
                    }
                }
                if (low == soundingCount)
                {
                    break;
                }
                emit({.offset = offset, .kind = dsp::VoiceEventKind::noteOff, .value = sounding[low].key});
                std::copy(sounding.begin() + static_cast<std::ptrdiff_t>(low + 1),
                          sounding.begin() + static_cast<std::ptrdiff_t>(soundingCount),
                          sounding.begin() + static_cast<std::ptrdiff_t>(low));
                --soundingCount;
            }
            for (const auto& note : notes.view())
            {
                if (steps.tie == Tie::legato)
                {
                    if (auto* s = dueOn(note.key))
                    {
                        *s = {
                            .key = note.key,
                            .off = off,
                            .endUnits = endUnits,
                            .positional = positional,
                            .tied = tied,
                        };
                        continue;
                    }
                }
                emit({
                    .offset = offset,
                    .kind = dsp::VoiceEventKind::noteOn,
                    .value = note.key,
                    .velocity = velocityFor(note.velocity, st.velocity),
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
        // The tied notes due here and not continued.
        std::size_t i = 0;
        while (i < soundingCount)
        {
            auto& s = sounding[i];
            if (!s.due)
            {
                ++i;
                continue;
            }
            s.due = false;
            bool ends = false;
            if (plays)
            {
                if (steps.tie == Tie::overlapStep)
                {
                    s.off = arp.clock.gateEndSample(k, at);
                    s.endUnits = arp.clock.gateEndUnits(k);
                    s.positional = positional;
                    s.tied = false;
                }
                else
                {
                    ends = true;
                }
            }
            else
            {
                switch (steps.intoRest)
                {
                case TieIntoRest::endAtRest:
                    ends = true;
                    break;
                case TieIntoRest::restGate:
                    s.off = off;
                    s.endUnits = endUnits;
                    s.positional = positional;
                    s.tied = tied;
                    break;
                case TieIntoRest::throughRest:
                {
                    const std::int64_t next = arp.clock.onsetUnits(k + 1);
                    s.off = positional ? arp.clock.sampleOf(next) : never;
                    s.endUnits = next;
                    s.positional = positional;
                    s.tied = true;
                    break;
                }
                }
            }
            if (ends)
            {
                emit({.offset = offset, .kind = dsp::VoiceEventKind::noteOff, .value = s.key});
                // Keep the order of the rest: move the tail down.
                for (std::size_t j = i + 1; j < soundingCount; ++j)
                {
                    sounding[j - 1] = sounding[j];
                }
                --soundingCount;
                continue;
            }
            ++i;
        }
        if (log != nullptr)
        {
            log->stepPlayed({
                .at = at,
                .k = k,
                .index = index,
                .rest = rest,
                .tied = tied,
                .notes = plays ? notes.count : 0,
                .firstKey = plays ? notes.notes[0].key : -1,
                .firstVelocity = plays ? velocityFor(notes.notes[0].velocity, st.velocity) : 0,
            });
        }
        arp.clock.stepped();
        ++arp.step;
    }

    void sourceStep(std::uint64_t at) noexcept
    {
        const std::uint64_t j = src.step;
        const std::size_t index = src.counter.advance(steps.index, patternSettings.wrap);
        const Step& st = steps.steps[index];
        const float v = static_cast<float>(clampStepVelocity(st.velocity)) / 127.0f;
        srcGateEnd = never;
        switch (steps.shape)
        {
        case Shape::gate:
            setLevel(at, v);
            if (!st.hold && v > 0.0f)
            {
                srcGateUnits = src.clock.gateEndUnits(j);
                const auto e = src.clock.gateEndSample(j, at);
                if (e <= at)
                {
                    setLevel(at, 0.0f);
                }
                else
                {
                    srcGateEnd = e;
                }
            }
            break;
        case Shape::steps:
            setLevel(at, v);
            break;
        case Shape::stepsRestHolds:
            if (v > 0.0f)
            {
                setLevel(at, v);
            }
            break;
        }
        src.clock.stepped();
        ++src.step;
    }

    seq::PatternSettings patternSettings;
    seq::ArpClockSettings clockSettings;
    StepSettings steps;
    bool pendingClock = false;
    bool freeArmed = true;
    seq::Pattern pattern;
    seq::HeldNotes held;
    seq::StepNotes notes;
    Sequence arp;
    Sequence src;
    std::array<Sounding, maxSounding> sounding{};
    std::size_t soundingCount = 0;
    bool arpRunning = false;
    bool srcRunning = false;
    bool srcSilence = true;
    bool armedReset = false;
    bool srcArmed = false;
    int lastPress = 100;
    float level = 0.0f;
    float emitted = 0.0f;
    bool levelPending = false;
    std::uint64_t levelAt = 0;
    std::uint64_t srcGateEnd = never;
    std::int64_t srcGateUnits = 0;
    std::uint64_t starts = 0;
    std::uint64_t now = 0;
    std::span<dsp::VoiceEvent> output;
    std::span<LevelEvent> levelOutput;
    StepWritten written;
    StepLog* log = nullptr;
};

// --- Rendering -----------------------------------------------------------------------------------

/// Step Velocity's edges, as the engine would deliver them to the voices: a
/// hard step at the event's sample (0 samples), or a linear ramp from where
/// the value stands to the new one over `samples` (ControllerRamp's closed
/// form, with its own length).
class LevelRamp
{
public:
    void setLength(std::uint64_t samples) noexcept
    {
        length = samples;
    }
    void reset() noexcept
    {
        from = 0.0f;
        to = 0.0f;
        start = 0;
    }
    void set(std::uint64_t time, float value) noexcept
    {
        from = valueAt(time);
        to = value;
        start = time;
    }
    [[nodiscard]] float valueAt(std::uint64_t time) const noexcept
    {
        if (time >= start + length)
        {
            return to;
        }
        if (time <= start)
        {
            return from;
        }
        const float t = static_cast<float>(time - start) / static_cast<float>(length);
        const float d = (to - from) * t;
        return from + d;
    }
    [[nodiscard]] bool isSteadyFrom(std::uint64_t time) const noexcept
    {
        return time >= start + length;
    }

private:
    std::uint64_t length = 0;
    float from = 0.0f;
    float to = 0.0f;
    std::uint64_t start = 0;
};

using Voice = dsp::Voice<>;
using Allocator = dsp::VoiceAllocator<Voice, 16>;

/// A pad on Osc A1 (one voice, Retrig on), both filters bypassed, part B
/// silent: attack, sustain 1 and the release given.
struct Pad
{
    dsp::Waveform wave = dsp::Waveform::sine;
    float attack = 0.0f;
    float release = 0.005f;
};

inline void padPatch(Voice& v, const Pad& p)
{
    for (std::size_t s = 0; s < Voice::slotCount; ++s)
    {
        auto& slot = v.slot(s);
        slot.setWaveform(p.wave);
        slot.setVoices(s == 0 ? 1 : 0);
        slot.setRetrigger(true);
    }
    v.drift().setDepthCents(0.0f);
    for (std::size_t q = 0; q < Voice::partCount; ++q)
    {
        auto& e = v.envelope(q);
        e.setAttack(p.attack);
        e.setDecay(0.0f);
        e.setSustain(1.0f);
        e.setRelease(p.release);
        v.setFilterBypassed(q, true);
    }
}

/// The real VoiceAllocator (Polyphony 16) on dsp::Voice, with the engine's
/// Step Velocity: a patch of one route, Step Velocity to Mix AB at +10 with
/// both Mix knobs at 0 (the manual's gater), when `gater` is on; else no
/// context (the voices as they are today). Each block is split at its voice
/// events and Step Velocity's values, and sample by sample while a ramp
/// moves, so the voices read a constant between splits (M1.5's delivery).
class StepEngine
{
public:
    StepEngine(std::uint64_t seed, bool gaterOn, const Pad& pad, std::uint64_t rampSamples, float mix = 0.0f)
        : gater(gaterOn), allocator(std::make_unique<Allocator>(seed, anoesis::test::d6::minBlepTable64()))
    {
        allocator->forEachVoice([&](Voice& v) { padPatch(v, pad); });
        mixKnob.setCurrentAndTarget(mix);
        patch.set(0, {.source = mod::Source::stepVelocity, .destination = mod::Destination::mixAB, .amount = 10.0f});
        context.patch = &patch;
        context.stepVelocity = &hard;
        ramp.setLength(rampSamples);
    }

    [[nodiscard]] Allocator& voices() noexcept
    {
        return *allocator;
    }

    void prepare(double sampleRate, std::size_t maxBlock)
    {
        allocator->prepare({.sampleRate = static_cast<float>(sampleRate), .maxBlockSize = maxBlock, .numChannels = 2});
        ramp.reset();
        hard.prepare(sampleRate);
        time = 0;
    }

    /// One host block (written, not added to): its voice events and values,
    /// each sorted by offset.
    void process(const dsp::AudioBlock& out, std::span<const dsp::VoiceEvent> events,
                 std::span<const LevelEvent> levels) noexcept
    {
        out.clear();
        const auto n = out.numSamples();
        std::size_t done = 0;
        std::size_t e = 0;
        std::size_t l = 0;
        while (done < n)
        {
            while (l < levels.size() && levels[l].offset <= done)
            {
                ramp.set(time + done, levels[l].level);
                ++l;
            }
            std::array<dsp::VoiceEvent, 64> here{};
            std::size_t count = 0;
            while (e < events.size() && events[e].offset <= done)
            {
                if (count < here.size())
                {
                    here[count] = events[e];
                    here[count].offset = 0;
                    ++count;
                }
                ++e;
            }
            std::size_t next = n;
            if (e < events.size())
            {
                next = std::min(next, events[e].offset);
            }
            if (l < levels.size())
            {
                next = std::min(next, levels[l].offset);
            }
            if (!ramp.isSteadyFrom(time + done))
            {
                next = std::min(next, done + 1);
            }
            hard.set(time + done, ramp.valueAt(time + done));
            dsp::VoiceKnobs k;
            k.time = time + done;
            if (gater)
            {
                k.mix = {&mixKnob, &mixKnob};
                k.sources = &context;
            }
            allocator->process(out.subBlock(done, next - done), std::span{here}.first(count), k);
            done = next;
        }
        time += n;
    }

private:
    bool gater = false;
    std::unique_ptr<Allocator> allocator;
    dsp::LinearSmoother mixKnob;
    mod::Patch patch;
    mod::SourceContext context;
    LevelRamp ramp;
    mod::ControllerRamp hard{0.0}; ///< each piece's value, a hard step (M1.5's delivery)
    std::uint64_t time = 0;
};

/// A key at an absolute sample.
struct ScriptKey
{
    std::uint64_t at = 0;
    bool on = true;
    int key = 60;
    int velocity = 100;
};

inline ScriptKey press(std::uint64_t at, int key, int velocity = 100)
{
    return {.at = at, .on = true, .key = key, .velocity = velocity};
}
inline ScriptKey lift(std::uint64_t at, int key)
{
    return {.at = at, .on = false, .key = key};
}

/// What a render takes.
struct Spec
{
    seq::PatternSettings pattern;
    seq::ArpClockSettings clock;
    StepSettings steps;
    std::size_t length = 48000;
    std::size_t hostBlock = 512;
    double sampleRate = 48000.0;
    double bpm = 120.0;
    /// A tempo step at this absolute sample (never: none).
    std::uint64_t tempoAt = std::numeric_limits<std::uint64_t>::max();
    double tempoTo = 120.0;
    std::uint64_t seed = 7;
    bool audio = true;
    bool gater = false;
    Pad pad;
    double rampMs = 0.0;  ///< Step Velocity's edges (0: hard)
    float mixKnob = 0.0f; ///< the gater's Mix knobs, internal units (0: the manual's)
};

/// A voice event, or a Step Velocity value, at its absolute sample.
struct Timed
{
    std::uint64_t at = 0;
    dsp::VoiceEvent event;
};
struct TimedLevel
{
    std::uint64_t at = 0;
    float level = 0.0f;
};

struct Render
{
    Buffer out{2, 1};
    std::vector<Timed> events;
    std::vector<TimedLevel> levels;
    std::size_t allocations = 0;
    std::size_t dropped = 0;
    std::uint64_t sourceStarts = 0;
};

[[nodiscard]] inline std::uint64_t rampSamples(const Spec& s)
{
    return static_cast<std::uint64_t>(std::llround(s.rampMs * 1e-3 * s.sampleRate));
}

/// The script (sorted by sample) through StepArp and, with spec.audio, the
/// StepEngine, in host blocks of spec.hostBlock. With the arpeggiator off,
/// the keys go straight to the allocator. Events and values are kept at
/// absolute samples (which allocates, so allocations are counted only
/// around the processing, with the lists reserved first).
inline Render render(const Spec& spec, const std::vector<ScriptKey>& script)
{
    Render r;
    if (spec.audio)
    {
        r.out = Buffer{2, spec.length};
    }
    auto arp = std::make_unique<StepArp>(spec.seed);
    arp->setPattern(spec.pattern);
    arp->setSteps(spec.steps);
    arp->setClock(spec.clock);
    arp->prepare(spec.sampleRate);
    auto engine = std::make_unique<StepEngine>(spec.seed, spec.gater, spec.pad, rampSamples(spec), spec.mixKnob);
    if (spec.audio)
    {
        engine->prepare(spec.sampleRate, spec.hostBlock);
    }
    // Every block's input, built before the counted run.
    struct Block
    {
        std::vector<seq::ArpKey> keys;
        std::vector<seq::ArpTempo> tempo;
        std::vector<dsp::VoiceEvent> direct;
    };
    std::vector<Block> blocks;
    std::size_t next = 0;
    for (std::size_t start = 0; start < spec.length; start += spec.hostBlock)
    {
        const auto n = std::min(spec.hostBlock, spec.length - start);
        Block b;
        while (next < script.size() && script[next].at < start + n)
        {
            const auto& k = script[next];
            const auto off = static_cast<std::size_t>(k.at - start);
            b.keys.push_back({.offset = off, .on = k.on, .key = k.key, .velocity = k.velocity});
            b.direct.push_back({
                .offset = off,
                .kind = k.on ? dsp::VoiceEventKind::noteOn : dsp::VoiceEventKind::noteOff,
                .value = k.key,
                .velocity = k.velocity,
            });
            ++next;
        }
        if (start == 0)
        {
            b.tempo.push_back({.offset = 0, .bpm = spec.bpm});
        }
        if (spec.tempoAt >= start && spec.tempoAt < start + n)
        {
            b.tempo.push_back({.offset = static_cast<std::size_t>(spec.tempoAt - start), .bpm = spec.tempoTo});
        }
        blocks.push_back(std::move(b));
    }
    std::vector<dsp::VoiceEvent> events(65536);
    std::vector<LevelEvent> levels(65536);
    const std::size_t room = std::min<std::size_t>((spec.length / 4) + 4096, std::size_t{1} << 20U);
    r.events.reserve(room);
    r.levels.reserve(room);
    {
        const AllocationCounter counter;
        std::size_t b = 0;
        for (std::size_t start = 0; start < spec.length; start += spec.hostBlock, ++b)
        {
            const auto n = std::min(spec.hostBlock, spec.length - start);
            const seq::ArpInput in{.tempo = blocks[b].tempo};
            const auto w = arp->process(n, blocks[b].keys, in, events, levels);
            r.dropped += w.dropped;
            const std::span<const dsp::VoiceEvent> notes = spec.steps.enabled
                                                               ? std::span<const dsp::VoiceEvent>{events}.first(w.notes)
                                                               : std::span<const dsp::VoiceEvent>{blocks[b].direct};
            for (const auto& e : notes)
            {
                if (r.events.size() < r.events.capacity())
                {
                    r.events.push_back({.at = start + e.offset, .event = e});
                }
            }
            for (std::size_t i = 0; i < w.levels; ++i)
            {
                if (r.levels.size() < r.levels.capacity())
                {
                    r.levels.push_back({.at = start + levels[i].offset, .level = levels[i].level});
                }
            }
            if (spec.audio)
            {
                engine->process(r.out.block().subBlock(start, n), notes, std::span{levels}.first(w.levels));
            }
        }
        r.allocations = counter.count();
    }
    r.sourceStarts = arp->sourceStarts();
    return r;
}

/// The library's arpeggiator on the same script and clock, its events at
/// absolute samples (the comparison for neutral steps).
inline std::vector<Timed> libraryEvents(const Spec& spec, const std::vector<ScriptKey>& script)
{
    std::vector<Timed> all;
    seq::Arpeggiator arp{spec.seed};
    auto ps = spec.pattern;
    for (std::size_t i = 0; i < seq::stepCount; ++i)
    {
        ps.transpose[i] = spec.steps.steps[i].transpose;
    }
    arp.setPattern(ps);
    arp.setClock(spec.clock);
    arp.prepare(spec.sampleRate);
    std::vector<dsp::VoiceEvent> out(65536);
    std::size_t next = 0;
    for (std::size_t start = 0; start < spec.length; start += spec.hostBlock)
    {
        const auto n = std::min(spec.hostBlock, spec.length - start);
        std::vector<seq::ArpKey> keys;
        while (next < script.size() && script[next].at < start + n)
        {
            const auto& k = script[next];
            keys.push_back(
                {.offset = static_cast<std::size_t>(k.at - start), .on = k.on, .key = k.key, .velocity = k.velocity});
            ++next;
        }
        std::vector<seq::ArpTempo> tempo;
        if (start == 0)
        {
            tempo.push_back({.offset = 0, .bpm = spec.bpm});
        }
        if (spec.tempoAt >= start && spec.tempoAt < start + n)
        {
            tempo.push_back({.offset = static_cast<std::size_t>(spec.tempoAt - start), .bpm = spec.tempoTo});
        }
        const auto w = arp.process(n, keys, {.tempo = tempo}, out);
        for (std::size_t i = 0; i < w.count; ++i)
        {
            all.push_back({.at = start + out[i].offset, .event = out[i]});
        }
    }
    return all;
}

[[nodiscard]] inline bool sameEvents(const std::vector<Timed>& a, const std::vector<Timed>& b)
{
    if (a.size() != b.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        const auto& x = a[i];
        const auto& y = b[i];
        if (x.at != y.at || x.event.kind != y.event.kind || x.event.value != y.event.value ||
            x.event.velocity != y.event.velocity)
        {
            return false;
        }
    }
    return true;
}

[[nodiscard]] inline bool sameLevels(const std::vector<TimedLevel>& a, const std::vector<TimedLevel>& b)
{
    if (a.size() != b.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        if (a[i].at != b[i].at || !sameLevel(a[i].level, b[i].level))
        {
            return false;
        }
    }
    return true;
}

/// A note-on and its note-off, paired by key (the oldest open note on it).
struct Note
{
    std::uint64_t on = 0;
    std::uint64_t off = std::numeric_limits<std::uint64_t>::max();
    int key = 0;
    int velocity = 0;
};

inline std::vector<Note> notesOf(const std::vector<Timed>& events)
{
    std::vector<Note> notes;
    for (const auto& e : events)
    {
        if (e.event.kind == dsp::VoiceEventKind::noteOn)
        {
            notes.push_back({.on = e.at, .key = e.event.value, .velocity = e.event.velocity});
        }
        else if (e.event.kind == dsp::VoiceEventKind::noteOff)
        {
            for (auto& n : notes)
            {
                if (n.key == e.event.value && n.off == std::numeric_limits<std::uint64_t>::max())
                {
                    n.off = e.at;
                }
            }
        }
    }
    return notes;
}

/// Step Velocity's value at sample t from its events (0 before the first).
[[nodiscard]] inline float levelAt(const std::vector<TimedLevel>& levels, std::uint64_t t)
{
    float v = 0.0f;
    for (const auto& l : levels)
    {
        if (l.at > t)
        {
            break;
        }
        v = l.level;
    }
    return v;
}

} // namespace anoesis::test::arp_step
