// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The stage-1 candidates for the arpeggiator's way into the voices (M1.6
// task 5; docs/dsp/arpeggiator-voices.md), as settings of one router that
// sits between the keys and the real VoiceAllocator, around the library's
// sequencing::Arpeggiator (tasks 2-4):
//
// - **The on/off switch, turned on with keys held (AR16):** the keys' own
//   (dry) notes are released at the switch, then the arpeggiator joins its
//   running clock (its first note at the clock's next step), restarts its
//   sequence at the switch (step 0 there), or waits for a key after silence
//   (K6's rule for Mono Legato's switch).
// - **Turned off:** the arpeggiator's notes are released at the switch and
//   the held keys sound when next pressed; released, and the held keys sound
//   at the switch; or the notes end at their own gates, and the held keys
//   sound when next pressed.
// - **The hold pedal (AR17):** on the arpeggiator's input keys (a key
//   released under it stays in the held set until pedal-up, a latch), on its
//   output notes (the pedal goes to the allocator, which sustains each
//   step's note), or ignored while the arpeggiator is on. With it off, the
//   pedal always goes to the allocator; whether it also latches the
//   arpeggiator's keys (which only Step Velocity hears) is a setting.
// - **A note still open at an onset it wasn't tied into** (an overrun): the
//   last note of a sequence still ringing to its gate when a key after
//   silence starts the next one, or an external clock's estimated gate end
//   past a tick that came early. As the arpeggiator sends it; a
//   guard that ends a key's open note just before the arpeggiator starts that
//   key again (a retrigger), so the allocator's note-off, which releases
//   every voice on a key, can't cut the new note; or every overrunning note
//   ended at the onset, before the ons, as Gate 100% does. The overrun check
//   runs only where no step can tie (a tie that continues on its key sends
//   no event, so the router can't tell it from an overrun).
//
// The restart is emulated with the library's reset(), the held keys pressed
// again in their press order and the tempo sent again at the switch. Its
// side effects (Random's stream from its seed, Hold velocity from the keys
// re-pressed) are the emulation's; a library restart wouldn't have them.
//
// Since stage 2 the library's Arpeggiator ends every overrun itself (the
// decided rule), so the three overrun settings render alike; stage 1's
// figures were measured at fc61cc2. Stage 2 also fixed one prototype bug: an
// input listed before a switch at the switch's sample now goes into the piece
// after it, ahead of the switch (the arpeggiator dropped its key, and its dry
// note-on followed the switch's note-off).
//
// The keys always reach the arpeggiator (Step Velocity runs with it off, as
// decided in task 4). The router splits the arpeggiator's block at each
// switch (and, waiting for a key, where the held set empties); the
// arpeggiator's output doesn't depend on its block size (tasks 3-4), so the
// split changes nothing else. Nothing allocates; the outputs are the
// caller's buffers.

#pragma once

#include "arp_step_candidates.hpp"
#include "arp_steps_library.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/sequencing/arp_clock.hpp>
#include <anoesis/dsp/sequencing/arp_pattern.hpp>
#include <anoesis/dsp/sequencing/arp_router.hpp>
#include <anoesis/dsp/sequencing/arp_steps.hpp>
#include <anoesis/dsp/sequencing/arpeggiator.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>

#include <anoesis/test/buffer.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace anoesis::test::arp_voice
{

namespace dsp = anoesis::dsp;
namespace seq = anoesis::dsp::sequencing;

using arp_step::Allocator;
using arp_step::LibraryStepEngine;
using arp_step::Pad;
using arp_step::sameEvents;
using arp_step::sameLevels;
using arp_step::Timed;
using arp_step::TimedLevel;
using arp_step::Voice;

// --- The candidates ---

/// The switch turned on with keys held (the dry notes are released first).
enum class SwitchOn : std::uint8_t
{
    join,       ///< the first note at the running clock's next step
    restart,    ///< step 0 at the switch
    waitForKey, ///< nothing until a key after silence starts a sequence
};

/// The switch turned off with the arpeggiator's notes sounding.
enum class SwitchOff : std::uint8_t
{
    releaseWaitKey,   ///< its notes released at the switch; held keys sound when next pressed
    releaseKeysSound, ///< its notes released; held keys sound at the switch
    gatesWaitKey,     ///< its notes end at their gates; held keys sound when next pressed
};

/// The hold pedal while the arpeggiator is on.
enum class PedalRule : std::uint8_t
{
    input,   ///< a latch on the arpeggiator's keys; the allocator's pedal kept up
    output,  ///< to the allocator, which sustains the arpeggiator's notes
    ignored, ///< dropped
};

/// A note still open at an onset that its step didn't tie into: the last
/// note of a sequence ringing on when a key after silence starts the next,
/// or an external clock's tick earlier than the gate end estimated from the
/// last interval.
enum class Overrun : std::uint8_t
{
    asIs,      ///< sent as it is: on another key a legato overlap; on its own key the
               ///< allocator's next note-off ends both notes
    sameKey,   ///< only a key started again: its open note ended just before
    nextOnset, ///< every such note ended at the onset, before the ons (as Gate 100%)
};

struct RouterSettings
{
    SwitchOn on = SwitchOn::join;
    SwitchOff off = SwitchOff::releaseWaitKey;
    PedalRule pedal = PedalRule::input;
    bool latchWhileOff = true; ///< input: the pedal latches the arpeggiator's keys with it off too
    Overrun overrun = Overrun::asIs;
};

// --- The router ---

// The inputs are the library's (stage 2): a key, the pedal (on: down) or
// the switch (on: the arpeggiator on), at an offset within the block.
using InKind = seq::RouterInput;
using InEvent = seq::RouterEvent;

/// What process() wrote, and what the router saw.
struct RouterWritten
{
    std::size_t count = 0;
    std::size_t dropped = 0;
    std::size_t values = 0;
    std::size_t valuesDropped = 0;
};

/// Counters since prepare().
struct RouterCounts
{
    std::size_t overlaps = 0;   ///< a note-on for a key with an open arpeggiator note
    std::size_t overruns = 0;   ///< notes open at an onset with no end there (any key)
    std::size_t retriggers = 0; ///< notes the rule ended early
    std::size_t dryCuts = 0;    ///< an arpeggiator note-off on a key sounding dry and held
    std::size_t swallowed = 0;  ///< arpeggiator note-offs dropped (their notes already ended)
    std::size_t restarts = 0;   ///< sequences restarted at a switch
};

class ArpRouter
{
public:
    static constexpr std::size_t keyCount = seq::keyCount;
    /// The largest arpeggiator block the router hands out at once.
    static constexpr std::size_t scratchEvents = 8192;

    ArpRouter(std::uint64_t seed, const RouterSettings& settings) noexcept : arp(seed), rules(settings) {}

    void setPattern(const seq::PatternSettings& s) noexcept
    {
        pattern = s;
        arp.setPattern(s);
    }
    /// The steps; `s.enabled` is the switch's position at prepare().
    void setSteps(const seq::ArpSteps& s) noexcept
    {
        steps = s;
        switchOn = s.enabled;
        active = s.enabled;
        arp.setSteps(steps);
    }
    void setClock(const seq::ArpClockSettings& s) noexcept
    {
        arp.setClock(s);
    }

    void prepare(double sampleRate) noexcept
    {
        arp.prepare(sampleRate);
        down = {};
        velocities.fill(100);
        latched = {};
        dry = {};
        sounding = {};
        swallow = {};
        orderCount = 0;
        pedalDown = false;
        allocatorPedal = false;
        waiting = false;
        bpm = 120.0;
        counts = {};
        active = switchOn;
        steps.enabled = active;
        arp.setSteps(steps);
    }

    [[nodiscard]] const RouterCounts& counters() const noexcept
    {
        return counts;
    }
    [[nodiscard]] bool isOn() const noexcept
    {
        return switchOn;
    }
    /// Whether the arpeggiator plays notes (on, and not waiting for a key).
    [[nodiscard]] bool isPlaying() const noexcept
    {
        return active;
    }
    [[nodiscard]] float stepVelocity() const noexcept
    {
        return arp.stepVelocity();
    }

    /// One block of n samples: the inputs, the host's tempo (and an
    /// external clock), sorted by offset; the allocator's events and Step
    /// Velocity's values out.
    RouterWritten process(std::size_t n, std::span<const InEvent> in, const seq::ArpInput& host,
                          std::span<dsp::VoiceEvent> out, std::span<seq::StepVelocityEvent> values) noexcept
    {
        written = {};
        output = out;
        valueOutput = values;
        std::size_t from = 0;
        std::size_t i = 0;
        while (from < n)
        {
            // This segment: up to the next switch after its start (the
            // inputs at that sample, before the switch, go with it, stage 2's
            // fix), or past the key or pedal event that empties the set
            // while waiting.
            keyCountInSegment = 0;
            directCount = 0;
            std::size_t to = n;
            for (std::size_t j = i; j < in.size(); ++j)
            {
                if (in[j].kind == InKind::arpSwitch && std::min(in[j].offset, n) > from)
                {
                    to = std::min(in[j].offset, n);
                    break;
                }
            }
            while (i < in.size())
            {
                const auto& e = in[i];
                const auto at = std::min(e.offset, n);
                if (at >= to && to < n)
                {
                    break;
                }
                if (e.kind == InKind::arpSwitch)
                {
                    // The inputs before the switch at this sample go out first.
                    for (std::size_t j = 0; j < directCount; ++j)
                    {
                        emitNow(directEvents[j]);
                    }
                    directCount = 0;
                    flip(e.on, from);
                    ++i;
                    continue;
                }
                handle(e, at);
                ++i;
                if (waiting && arpSetEmpty())
                {
                    to = std::min(n, at + 1);
                    break;
                }
            }
            runSegment(from, to, host);
            if (waiting && arpSetEmpty())
            {
                waiting = false;
                setActive(true);
            }
            from = to;
        }
        return written;
    }

private:
    // --- Inputs ---

    [[nodiscard]] bool latchApplies() const noexcept
    {
        return rules.pedal == PedalRule::input && pedalDown && (switchOn || rules.latchWhileOff);
    }

    [[nodiscard]] bool arpSetEmpty() const noexcept
    {
        return orderCount == 0;
    }

    [[nodiscard]] bool allocatorPedalWanted() const noexcept
    {
        return pedalDown && (!switchOn || rules.pedal == PedalRule::output);
    }

    void handle(const InEvent& e, std::size_t at) noexcept
    {
        if (e.kind == InKind::pedal)
        {
            pedal(e.on, at);
            return;
        }
        if (e.key < 0 || std::cmp_greater_equal(e.key, keyCount))
        {
            return;
        }
        const auto k = static_cast<std::size_t>(e.key);
        if (e.on)
        {
            down[k] = true;
            latched[k] = false;
            velocities[k] = std::clamp(e.velocity, 1, 127);
            arpPress(e.key, velocities[k], at);
            if (!switchOn)
            {
                direct({.offset = at, .kind = dsp::VoiceEventKind::noteOn, .value = e.key, .velocity = velocities[k]});
                dry[k] = true;
            }
            return;
        }
        if (!down[k])
        {
            return;
        }
        down[k] = false;
        if (latchApplies())
        {
            latched[k] = true;
        }
        else
        {
            arpRelease(e.key, at);
        }
        if (!switchOn && dry[k])
        {
            direct({.offset = at, .kind = dsp::VoiceEventKind::noteOff, .value = e.key});
            dry[k] = false;
        }
    }

    void pedal(bool isDown, std::size_t at) noexcept
    {
        if (isDown == pedalDown)
        {
            return;
        }
        pedalDown = isDown;
        syncAllocatorPedal(at);
        if (!isDown)
        {
            releaseLatched(at);
        }
    }

    void releaseLatched(std::size_t at) noexcept
    {
        for (std::size_t k = 0; k < keyCount; ++k)
        {
            if (latched[k])
            {
                latched[k] = false;
                arpRelease(static_cast<int>(k), at);
            }
        }
    }

    void syncAllocatorPedal(std::size_t at) noexcept
    {
        const bool want = allocatorPedalWanted();
        if (want != allocatorPedal)
        {
            direct({.offset = at, .kind = dsp::VoiceEventKind::pedal, .value = want ? 127 : 0});
            allocatorPedal = want;
        }
    }

    // --- The switch ---

    void flip(bool on, std::size_t at) noexcept
    {
        if (on == switchOn)
        {
            return;
        }
        switchOn = on;
        if (on)
        {
            turnOn(at);
        }
        else
        {
            turnOff(at);
        }
    }

    void turnOn(std::size_t at) noexcept
    {
        // The dry notes end: the pedal's sustain first, then the held keys.
        if (allocatorPedal)
        {
            emitNow({.offset = at, .kind = dsp::VoiceEventKind::pedal, .value = 0});
            allocatorPedal = false;
        }
        for (std::size_t k = 0; k < keyCount; ++k)
        {
            if (dry[k])
            {
                emitNow({.offset = at, .kind = dsp::VoiceEventKind::noteOff, .value = static_cast<int>(k)});
                dry[k] = false;
            }
        }
        // From here the pedal latches (input); keys already up stay up.
        syncAllocatorPedalNow(at);
        switch (rules.on)
        {
        case SwitchOn::join:
            setActive(true);
            break;
        case SwitchOn::restart:
            if (!arpSetEmpty())
            {
                restartAt(at); // with no key held there is nothing to restart
            }
            setActive(true);
            break;
        case SwitchOn::waitForKey:
            if (arpSetEmpty())
            {
                setActive(true);
            }
            else
            {
                waiting = true;
            }
            break;
        }
    }

    void turnOff(std::size_t at) noexcept
    {
        waiting = false;
        if (rules.off != SwitchOff::gatesWaitKey)
        {
            releaseSounding(at);
        }
        setActive(false);
        syncAllocatorPedalNow(at);
        if (rules.pedal == PedalRule::input && !rules.latchWhileOff)
        {
            releaseLatched(at);
        }
        if (rules.off == SwitchOff::releaseKeysSound)
        {
            for (std::size_t j = 0; j < orderCount; ++j)
            {
                const auto k = order[j];
                if (down[k])
                {
                    direct({
                        .offset = at,
                        .kind = dsp::VoiceEventKind::noteOn,
                        .value = static_cast<int>(k),
                        .velocity = velocities[k],
                    });
                    dry[k] = true;
                }
            }
        }
    }

    void syncAllocatorPedalNow(std::size_t at) noexcept
    {
        const bool want = allocatorPedalWanted();
        if (want != allocatorPedal)
        {
            emitNow({.offset = at, .kind = dsp::VoiceEventKind::pedal, .value = want ? 127 : 0});
            allocatorPedal = want;
        }
    }

    /// The arpeggiator's open notes end now; their own ends are dropped.
    void releaseSounding(std::size_t at) noexcept
    {
        for (std::size_t k = 0; k < keyCount; ++k)
        {
            while (sounding[k] > 0)
            {
                emitNow({.offset = at, .kind = dsp::VoiceEventKind::noteOff, .value = static_cast<int>(k)});
                --sounding[k];
                ++swallow[k];
            }
        }
    }

    void restartAt(std::size_t at) noexcept
    {
        releaseSounding(at);
        // The emulation: reset (which drops the arpeggiator's notes, now
        // ended, and its swallowed ends), the tempo and the keys again.
        swallow = {};
        if (std::fpclassify(arp.stepVelocity()) != FP_ZERO && written.values < valueOutput.size())
        {
            // reset() drops Step Velocity to 0 without a value: send it.
            valueOutput[written.values] = {.offset = at, .value = 0.0f};
            ++written.values;
        }
        arp.reset();
        restartTempo = true;
        for (std::size_t j = 0; j < orderCount; ++j)
        {
            const auto k = order[j];
            pushKey({.offset = at, .on = true, .key = static_cast<int>(k), .velocity = velocities[k]});
        }
        ++counts.restarts;
    }

    void setActive(bool on) noexcept
    {
        active = on;
        steps.enabled = on;
        arp.setSteps(steps);
    }

    // --- The arpeggiator's keys ---

    void arpPress(int key, int velocity, std::size_t at) noexcept
    {
        removeFromOrder(key);
        order[orderCount] = static_cast<std::uint8_t>(key);
        ++orderCount;
        pushKey({.offset = at, .on = true, .key = key, .velocity = velocity});
    }

    void arpRelease(int key, std::size_t at) noexcept
    {
        removeFromOrder(key);
        pushKey({.offset = at, .on = false, .key = key});
    }

    void removeFromOrder(int key) noexcept
    {
        const auto held = std::span{order}.first(orderCount);
        const auto it = std::ranges::find(held, static_cast<std::uint8_t>(key));
        if (it != held.end())
        {
            std::copy(it + 1, held.end(), it);
            --orderCount;
        }
    }

    void pushKey(const seq::ArpKey& k) noexcept
    {
        if (keyCountInSegment < segmentKeys.size())
        {
            segmentKeys[keyCountInSegment] = k;
            ++keyCountInSegment;
        }
    }

    void direct(const dsp::VoiceEvent& e) noexcept
    {
        if (directCount < directEvents.size())
        {
            directEvents[directCount] = e;
            ++directCount;
        }
    }

    // --- Output ---

    void emitNow(const dsp::VoiceEvent& e) noexcept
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

    /// The arpeggiator's events through the guard.
    void fromArp(dsp::VoiceEvent e) noexcept
    {
        const auto k = static_cast<std::size_t>(std::clamp(e.value, 0, static_cast<int>(keyCount) - 1));
        if (e.kind == dsp::VoiceEventKind::noteOn)
        {
            if (sounding[k] > 0)
            {
                ++counts.overlaps;
                if (rules.overrun == Overrun::sameKey)
                {
                    emitNow({.offset = e.offset, .kind = dsp::VoiceEventKind::noteOff, .value = e.value});
                    swallow[k] += sounding[k];
                    sounding[k] = 0;
                    ++counts.retriggers;
                }
            }
            ++sounding[k];
            emitNow(e);
            return;
        }
        if (e.kind == dsp::VoiceEventKind::noteOff)
        {
            if (swallow[k] > 0)
            {
                --swallow[k];
                ++counts.swallowed;
                return;
            }
            if (sounding[k] > 0)
            {
                --sounding[k];
            }
            if (dry[k] && down[k])
            {
                ++counts.dryCuts;
            }
        }
        emitNow(e);
    }

    void runSegment(std::size_t from, std::size_t to, const seq::ArpInput& host) noexcept
    {
        // The host's lists, re-based to the segment.
        std::size_t tempoCount = 0;
        if (restartTempo)
        {
            tempoScratch[tempoCount] = {.offset = 0, .bpm = bpm};
            ++tempoCount;
            restartTempo = false;
        }
        for (const auto& t : host.tempo)
        {
            if (t.offset >= from && t.offset < to && tempoCount < tempoScratch.size())
            {
                tempoScratch[tempoCount] = {.offset = t.offset - from, .bpm = t.bpm};
                ++tempoCount;
            }
            if (t.offset < to)
            {
                bpm = t.bpm;
            }
        }
        const auto rebase = [&](std::span<const std::size_t> src, std::span<std::size_t> dst)
        {
            std::size_t c = 0;
            for (const auto s : src)
            {
                if (s >= from && s < to && c < dst.size())
                {
                    dst[c] = s - from;
                    ++c;
                }
            }
            return dst.first(c);
        };
        const seq::ArpInput in{
            .tempo = std::span{tempoScratch}.first(tempoCount),
            .ticks = rebase(host.ticks, tickScratch),
            .resets = rebase(host.resets, resetScratch),
        };
        for (std::size_t j = 0; j < keyCountInSegment; ++j)
        {
            segmentKeys[j].offset -= std::min(segmentKeys[j].offset, from);
        }
        const auto valueRoom = valueOutput.size() - std::min(valueOutput.size(), written.values);
        const auto w = arp.process(to - from, std::span{segmentKeys}.first(keyCountInSegment), in, arpScratch,
                                   valueOutput.subspan(std::min(valueOutput.size(), written.values), valueRoom));
        written.dropped += w.dropped;
        for (std::size_t j = 0; j < w.values; ++j)
        {
            valueOutput[written.values + j].offset += from;
        }
        written.values += w.values;
        written.valuesDropped += w.valuesDropped;
        // Merge: the arpeggiator's first at a shared sample.
        std::size_t a = 0;
        std::size_t d = 0;
        std::size_t checked = never;
        while (a < w.count || d < directCount)
        {
            const bool takeArp =
                d >= directCount || (a < w.count && arpScratch[a].offset + from <= directEvents[d].offset);
            if (takeArp)
            {
                if (!tiesPossible() && arpScratch[a].kind == dsp::VoiceEventKind::noteOn &&
                    arpScratch[a].offset != checked)
                {
                    checked = arpScratch[a].offset;
                    overrunsAt(a, w.count, from);
                }
                auto e = arpScratch[a];
                e.offset += from;
                fromArp(e);
                ++a;
            }
            else
            {
                emitNow(directEvents[d]);
                ++d;
            }
        }
        keyCountInSegment = 0;
        directCount = 0;
    }

    static constexpr std::size_t never = std::numeric_limits<std::size_t>::max();

    /// At an onset (the arpeggiator's events from `a` share its offset): the
    /// notes open now with no end among those events overrun it.
    void overrunsAt(std::size_t a, std::size_t count, std::size_t from) noexcept
    {
        const auto t = arpScratch[a].offset;
        std::array<int, keyCount> ends{};
        for (std::size_t j = a; j < count && arpScratch[j].offset == t; ++j)
        {
            if (arpScratch[j].kind == dsp::VoiceEventKind::noteOff)
            {
                ++ends[static_cast<std::size_t>(std::clamp(arpScratch[j].value, 0, static_cast<int>(keyCount) - 1))];
            }
        }
        for (std::size_t k = 0; k < keyCount; ++k)
        {
            const int over = sounding[k] - swallowedEnds(k, ends[k]);
            if (over <= 0)
            {
                continue;
            }
            counts.overruns += static_cast<std::size_t>(over);
            if (rules.overrun == Overrun::nextOnset)
            {
                // One note-off ends every voice on the key: the rest of its
                // ends, this onset's included, are dropped.
                emitNow({.offset = t + from, .kind = dsp::VoiceEventKind::noteOff, .value = static_cast<int>(k)});
                swallow[k] += sounding[k];
                sounding[k] = 0;
                counts.retriggers += static_cast<std::size_t>(over);
            }
        }
    }

    /// A tie that continues on its key sends nothing, so from the events
    /// alone it looks like an overrun: the check runs only where no step
    /// ties (the emulation's limit; the arpeggiator itself knows its ties).
    [[nodiscard]] bool tiesPossible() const noexcept
    {
        return seq::stepsApply(pattern.mode, steps.velocity) &&
               std::ranges::any_of(steps.steps, [](const seq::ArpStep& st) { return st.hold; });
    }

    /// Of `ends` note-offs to come on key k, those that end open notes (the
    /// rest are already swallowed).
    [[nodiscard]] int swallowedEnds(std::size_t k, int ends) const noexcept
    {
        return std::max(0, ends - swallow[k]);
    }

    seq::Arpeggiator arp;
    RouterSettings rules;
    seq::PatternSettings pattern;
    seq::ArpSteps steps;
    bool switchOn = true;
    bool active = true;
    bool waiting = false;
    bool pedalDown = false;
    bool allocatorPedal = false;
    bool restartTempo = false;
    double bpm = 120.0;
    std::array<bool, keyCount> down{};
    std::array<int, keyCount> velocities{};
    std::array<bool, keyCount> latched{};
    std::array<bool, keyCount> dry{};
    std::array<int, keyCount> sounding{}; ///< the arpeggiator's open notes per key
    std::array<int, keyCount> swallow{};  ///< its note-offs to drop per key
    std::array<std::uint8_t, keyCount> order{};
    std::size_t orderCount = 0; ///< the arpeggiator's held set, in press order
    std::array<seq::ArpKey, 1024> segmentKeys{};
    std::size_t keyCountInSegment = 0;
    std::array<dsp::VoiceEvent, 1024> directEvents{};
    std::size_t directCount = 0;
    std::array<dsp::VoiceEvent, scratchEvents> arpScratch{};
    std::array<seq::ArpTempo, 64> tempoScratch{};
    std::array<std::size_t, 1024> tickScratch{};
    std::array<std::size_t, 64> resetScratch{};
    std::span<dsp::VoiceEvent> output;
    std::span<seq::StepVelocityEvent> valueOutput;
    RouterWritten written;
    RouterCounts counts;
};

// --- Renders ---

/// An input at an absolute sample.
struct ScriptIn
{
    std::uint64_t at = 0;
    InKind kind = InKind::key;
    bool on = true;
    int key = 60;
    int velocity = 100;
};

inline ScriptIn press(std::uint64_t at, int key, int velocity = 100)
{
    return {.at = at, .kind = InKind::key, .on = true, .key = key, .velocity = velocity};
}
inline ScriptIn lift(std::uint64_t at, int key)
{
    return {.at = at, .kind = InKind::key, .on = false, .key = key};
}
inline ScriptIn pedalAt(std::uint64_t at, bool isDown)
{
    return {.at = at, .kind = InKind::pedal, .on = isDown};
}
inline ScriptIn switchAt(std::uint64_t at, bool on)
{
    return {.at = at, .kind = InKind::arpSwitch, .on = on};
}

/// Sorted by sample, keeping the order of inputs at one sample.
inline void sortScript(std::vector<ScriptIn>& s)
{
    std::ranges::stable_sort(s, {}, &ScriptIn::at);
}

struct Spec
{
    seq::PatternSettings pattern;
    seq::ArpClockSettings clock;
    seq::ArpSteps steps; ///< steps.enabled: the switch at the start
    RouterSettings router;
    std::size_t length = 48000;
    std::size_t hostBlock = 512;
    double sampleRate = 48000.0;
    double bpm = 120.0;
    std::uint64_t seed = 7;
    bool audio = true;
    bool gater = false;
    Pad pad;
    double rampMs = 2.0;
    // The allocator's settings.
    std::size_t polyphony = 16;
    bool monoLegato = false;
    float portamentoSeconds = 0.0f;
    dsp::PortamentoMode portamentoMode = dsp::PortamentoMode::normal;
    std::vector<std::uint64_t> ticks; ///< an external clock's ticks (absolute)
    /// Record, per sample, the largest distance in semitones between a held
    /// voice's pitch and its key (needs hostBlock 1 to be per sample).
    bool tracePitch = false;
};

struct Render
{
    Buffer out{2, 1};
    std::vector<Timed> events; ///< what the allocator got
    std::vector<TimedLevel> levels;
    std::vector<float> glide;      ///< tracePitch's trace, one per block
    std::vector<std::size_t> busy; ///< busy voices after each block
    std::size_t allocations = 0;
    std::size_t dropped = 0;
    std::size_t steals = 0;
    std::size_t busyAtEnd = 0;
    std::size_t keyDownAtEnd = 0;
    RouterCounts counts;
};

/// The script through a router (the prototype's ArpRouter in spec.router's
/// settings, or the library's seq::ArpRouter, the switch at spec.steps.enabled)
/// and, with spec.audio, the allocator on dsp::Voice (LibraryStepEngine, Step
/// Velocity on the engine's ramp), in host blocks of spec.hostBlock.
template <typename Router = ArpRouter>
inline Render render(const Spec& spec, std::vector<ScriptIn> script)
{
    sortScript(script);
    Render r;
    if (spec.audio)
    {
        r.out = Buffer{2, spec.length};
    }
    auto router = [&]
    {
        if constexpr (std::is_same_v<Router, ArpRouter>)
        {
            return std::make_unique<ArpRouter>(spec.seed, spec.router);
        }
        else
        {
            auto made = std::make_unique<Router>(spec.seed);
            made->setSwitchAtReset(spec.steps.enabled);
            return made;
        }
    }();
    router->setPattern(spec.pattern);
    router->setSteps(spec.steps);
    router->setClock(spec.clock);
    router->prepare(spec.sampleRate);
    auto engine = std::make_unique<LibraryStepEngine>(spec.seed, spec.gater, spec.pad, spec.rampMs);
    auto& voices = engine->voices();
    voices.setPolyphony(spec.polyphony);
    voices.setMonoLegato(spec.monoLegato);
    voices.setPortamento(spec.portamentoSeconds);
    voices.setPortamentoMode(spec.portamentoMode);
    if (spec.audio)
    {
        engine->prepare(spec.sampleRate, spec.hostBlock);
    }
    struct Block
    {
        std::vector<InEvent> in;
        std::vector<seq::ArpTempo> tempo;
        std::vector<std::size_t> ticks;
    };
    std::vector<Block> blocks;
    std::size_t next = 0;
    std::size_t nextTick = 0;
    for (std::size_t start = 0; start < spec.length; start += spec.hostBlock)
    {
        const auto n = std::min(spec.hostBlock, spec.length - start);
        Block b;
        while (next < script.size() && script[next].at < start + n)
        {
            const auto& s = script[next];
            b.in.push_back({
                .offset = static_cast<std::size_t>(s.at - start),
                .kind = s.kind,
                .on = s.on,
                .key = s.key,
                .velocity = s.velocity,
            });
            ++next;
        }
        while (nextTick < spec.ticks.size() && spec.ticks[nextTick] < start + n)
        {
            b.ticks.push_back(static_cast<std::size_t>(spec.ticks[nextTick] - start));
            ++nextTick;
        }
        if (start == 0)
        {
            b.tempo.push_back({.offset = 0, .bpm = spec.bpm});
        }
        blocks.push_back(std::move(b));
    }
    std::vector<dsp::VoiceEvent> events(16384);
    std::vector<seq::StepVelocityEvent> values(16384);
    const std::size_t room = std::min<std::size_t>((spec.length / 4) + 4096, std::size_t{1} << 20U);
    r.events.reserve(room);
    r.levels.reserve(room);
    const std::size_t blockCount = blocks.size();
    r.glide.reserve(spec.tracePitch ? blockCount : 0);
    r.busy.reserve(blockCount);
    {
        const AllocationCounter counter;
        std::size_t b = 0;
        for (std::size_t start = 0; start < spec.length; start += spec.hostBlock, ++b)
        {
            const auto n = std::min(spec.hostBlock, spec.length - start);
            const seq::ArpInput in{.tempo = blocks[b].tempo, .ticks = blocks[b].ticks};
            const auto w = router->process(n, blocks[b].in, in, events, values);
            r.dropped += w.dropped + w.valuesDropped;
            const auto notes = std::span<const dsp::VoiceEvent>{events}.first(w.count);
            for (const auto& e : notes)
            {
                if (r.events.size() < r.events.capacity())
                {
                    r.events.push_back({.at = start + e.offset, .event = e});
                }
            }
            for (std::size_t i = 0; i < w.values; ++i)
            {
                if (r.levels.size() < r.levels.capacity())
                {
                    r.levels.push_back({.at = start + values[i].offset, .level = values[i].value});
                }
            }
            if (spec.audio)
            {
                engine->process(r.out.block().subBlock(start, n), notes, std::span{values}.first(w.values));
                if (spec.tracePitch)
                {
                    float worst = 0.0f;
                    for (std::size_t v = 0; v < Allocator::maxVoices; ++v)
                    {
                        if (voices.isKeyDown(v))
                        {
                            worst = std::max(
                                worst, std::abs(voices.voice(v).currentPitch() - static_cast<float>(voices.noteOf(v))));
                        }
                    }
                    r.glide.push_back(worst);
                }
                r.busy.push_back(voices.activeNotes());
            }
        }
        r.allocations = counter.count();
    }
    if constexpr (std::is_same_v<Router, ArpRouter>)
    {
        r.counts = router->counters();
    }
    if (spec.audio)
    {
        r.steals = voices.steals();
        for (std::size_t v = 0; v < Allocator::maxVoices; ++v)
        {
            r.busyAtEnd += voices.isBusy(v) ? 1U : 0U;
            r.keyDownAtEnd += voices.isKeyDown(v) ? 1U : 0U;
        }
    }
    return r;
}

/// The keys straight to the allocator (no router, no arpeggiator), the
/// engine as render()'s: what the engine does today.
inline Buffer renderDirect(const Spec& spec, std::vector<ScriptIn> script)
{
    sortScript(script);
    Buffer out{2, spec.length};
    auto engine = std::make_unique<LibraryStepEngine>(spec.seed, spec.gater, spec.pad, spec.rampMs);
    auto& voices = engine->voices();
    voices.setPolyphony(spec.polyphony);
    voices.setMonoLegato(spec.monoLegato);
    voices.setPortamento(spec.portamentoSeconds);
    voices.setPortamentoMode(spec.portamentoMode);
    engine->prepare(spec.sampleRate, spec.hostBlock);
    std::size_t next = 0;
    std::vector<dsp::VoiceEvent> events;
    for (std::size_t start = 0; start < spec.length; start += spec.hostBlock)
    {
        const auto n = std::min(spec.hostBlock, spec.length - start);
        events.clear();
        while (next < script.size() && script[next].at < start + n)
        {
            const auto& s = script[next];
            const auto off = static_cast<std::size_t>(s.at - start);
            if (s.kind == InKind::key)
            {
                events.push_back({
                    .offset = off,
                    .kind = s.on ? dsp::VoiceEventKind::noteOn : dsp::VoiceEventKind::noteOff,
                    .value = s.key,
                    .velocity = s.velocity,
                });
            }
            else if (s.kind == InKind::pedal)
            {
                events.push_back({.offset = off, .kind = dsp::VoiceEventKind::pedal, .value = s.on ? 127 : 0});
            }
            ++next;
        }
        engine->process(out.block().subBlock(start, n), events, {});
    }
    return out;
}

/// The library's arpeggiator alone (no router), its notes to the allocator:
/// task 4's assembly (renderLibrary's), for comparison.
inline std::vector<Timed> libraryEvents(const Spec& spec, std::vector<ScriptIn> script)
{
    sortScript(script);
    auto arp = std::make_unique<seq::Arpeggiator>(spec.seed);
    arp->setPattern(spec.pattern);
    arp->setSteps(spec.steps);
    arp->setClock(spec.clock);
    arp->prepare(spec.sampleRate);
    std::vector<Timed> out;
    std::vector<dsp::VoiceEvent> events(16384);
    std::size_t next = 0;
    for (std::size_t start = 0; start < spec.length; start += spec.hostBlock)
    {
        const auto n = std::min(spec.hostBlock, spec.length - start);
        std::vector<seq::ArpKey> keys;
        while (next < script.size() && script[next].at < start + n)
        {
            const auto& s = script[next];
            if (s.kind == InKind::key)
            {
                keys.push_back({
                    .offset = static_cast<std::size_t>(s.at - start),
                    .on = s.on,
                    .key = s.key,
                    .velocity = s.velocity,
                });
            }
            ++next;
        }
        std::vector<seq::ArpTempo> tempo;
        if (start == 0)
        {
            tempo.push_back({.offset = 0, .bpm = spec.bpm});
        }
        const auto w = arp->process(n, keys, {.tempo = tempo}, events);
        for (std::size_t i = 0; i < w.count; ++i)
        {
            out.push_back({.at = start + events[i].offset, .event = events[i]});
        }
    }
    return out;
}

// --- Measures ---

/// The note-ons, in order.
[[nodiscard]] inline std::vector<Timed> noteOns(const std::vector<Timed>& events)
{
    std::vector<Timed> ons;
    for (const auto& e : events)
    {
        if (e.event.kind == dsp::VoiceEventKind::noteOn)
        {
            ons.push_back(e);
        }
    }
    return ons;
}

/// The first event at or after `t` of a kind (never: none).
[[nodiscard]] inline std::uint64_t firstAtOrAfter(const std::vector<Timed>& events, std::uint64_t t,
                                                  dsp::VoiceEventKind kind)
{
    for (const auto& e : events)
    {
        if (e.at >= t && e.event.kind == kind)
        {
            return e.at;
        }
    }
    return std::numeric_limits<std::uint64_t>::max();
}

/// Ons minus offs per key, over the whole render: a key left above 0 hangs
/// (unless the allocator's pedal still holds it).
[[nodiscard]] inline int openNotes(const std::vector<Timed>& events)
{
    std::array<int, 128> open{};
    for (const auto& e : events)
    {
        const auto k = static_cast<std::size_t>(std::clamp(e.event.value, 0, 127));
        if (e.event.kind == dsp::VoiceEventKind::noteOn)
        {
            ++open[k];
        }
        else if (e.event.kind == dsp::VoiceEventKind::noteOff && open[k] > 0)
        {
            open[k] = 0; // the allocator's note-off releases every voice on the key
        }
    }
    int total = 0;
    for (const auto o : open)
    {
        total += o;
    }
    return total;
}

/// Bit-for-bit equality of two renders.
[[nodiscard]] inline bool sameAudio(const Buffer& a, const Buffer& b)
{
    if (a.numChannels() != b.numChannels() || a.numSamples() != b.numSamples())
    {
        return false;
    }
    for (std::size_t c = 0; c < a.numChannels(); ++c)
    {
        for (std::size_t i = 0; i < a.numSamples(); ++i)
        {
            if (std::bit_cast<std::uint32_t>(a.channel(c)[i]) != std::bit_cast<std::uint32_t>(b.channel(c)[i]))
            {
                return false;
            }
        }
    }
    return true;
}

/// The peak of |a - b| over [from, to), in dBFS (-inf as -999).
[[nodiscard]] inline double peakDifferenceDb(const Buffer& a, const Buffer& b, std::size_t from, std::size_t to)
{
    float peak = 0.0f;
    for (std::size_t c = 0; c < a.numChannels(); ++c)
    {
        for (std::size_t i = from; i < std::min(to, a.numSamples()); ++i)
        {
            peak = std::max(peak, std::abs(a.channel(c)[i] - b.channel(c)[i]));
        }
    }
    return peak > 0.0f ? 20.0 * std::log10(static_cast<double>(peak)) : -999.0;
}

} // namespace anoesis::test::arp_voice
