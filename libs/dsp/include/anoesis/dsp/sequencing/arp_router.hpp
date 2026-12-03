// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/sequencing/arp_clock.hpp>
#include <anoesis/dsp/sequencing/arp_pattern.hpp>
#include <anoesis/dsp/sequencing/arp_steps.hpp>
#include <anoesis/dsp/sequencing/arpeggiator.hpp>
#include <anoesis/dsp/sequencing/held_notes.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

/// The router between the played keys and the voice allocator (M1.6 task 5;
/// docs/dsp/arpeggiator-voices.md): the keys, the hold pedal and the
/// arpeggiator's on/off switch in, at samples; the allocator's events and
/// Step Velocity's values out. It owns the Arpeggiator.
///
/// - **The keys always reach the arpeggiator**, which runs with the switch
///   off as well, for Step Velocity (task 4). With the switch off the keys
///   also go to the allocator directly (dry); with it on, only the
///   arpeggiator's notes do, as played notes.
/// - **Switched on:** the allocator's pedal goes up, then each dry note is
///   released (in key order). The arpeggiator joins its running clock: its
///   first note is at the clock's next step.
/// - **Switched off:** the arpeggiator's sounding notes are released at the
///   switch (in key order; their own ends are dropped). The keys held sound
///   when next pressed. The allocator's pedal goes down if the pedal is.
/// - **The hold pedal** is a latch on the arpeggiator's keys, whatever the
///   switch: a key released under it stays in the held set until pedal-up.
///   With the switch on the allocator's pedal stays up; with it off the
///   allocator gets the pedal too, so the dry notes sustain as without an
///   arpeggiator, and Step Velocity follows the sustained keys.
/// - **At a sample**, inputs take effect in their order: an input listed
///   before a switch at its sample goes out before the switch's events. The
///   arpeggiator's events come before the dry ones otherwise.
/// - **The block** is split at each switch (the arpeggiator's output doesn't
///   depend on its block size), and where the fixed scratch would fill, so
///   any block length and any number of inputs work. An input's offset past
///   the block counts as its last sample.
///
/// - **MIDI channels** (M1.8 task 2, docs/dsp/engine-midi.md): a dry note
///   carries its key's channel to the allocator and ends only on that
///   channel's note-off; switching on releases each dry note on its channel
///   (in key order, then channel order). The arpeggiator's key is held while
///   any channel holds it (or the latch), and its own notes are on channel 0.
///   The pedal and the switch act on every channel.
///
/// - **All Notes Off** (CC 123; M1.6 task 5's rule, built in M1.8 task 2):
///   every key held is released on its channel, the latch is cleared (the
///   pedal up), and with the arpeggiator on its notes end at once, as
///   switching off and on again does, joining its running clock with no keys.
///   The pedal's state is kept: if it was down it goes down again, so it
///   sustains what is played next. Like a switch it takes effect at a piece's
///   first sample, after the inputs before it at its sample.
///
/// The engine calls it in pieces of at most pieceSamples samples with
/// pieceEvents of room, which holds the event bound for any step of 22
/// samples or more under Swing 200 (recommendation 7). The outputs are the
/// caller's buffers: events past their ends are dropped and counted. Nothing
/// allocates; no exceptions.
/// Doc: docs/dsp/arpeggiator-voices.md
namespace anoesis::dsp::sequencing
{

/// What a router input is.
enum class RouterInput : std::uint8_t
{
    key,
    pedal,       ///< the hold pedal (CC 64)
    arpSwitch,   ///< the arpeggiator's on/off
    allNotesOff, ///< All Notes Off (CC 123): see the class's comment
};

/// An input at a sample offset within its block (sorted by offset).
struct RouterEvent
{
    std::size_t offset = 0;
    RouterInput kind = RouterInput::key;
    bool on = true; ///< a key pressed, the pedal down, the arpeggiator on
    int key = 60;
    int velocity = 100;
    int channel = 0; ///< a key's MIDI channel, 0-15 (clamped)
};

class ArpRouter
{
public:
    /// The engine's piece and event room (recommendation 7).
    static constexpr std::size_t pieceSamples = 64;
    static constexpr std::size_t pieceEvents = 2048;

    explicit ArpRouter(std::uint64_t seed) noexcept : arp(seed) {}

    void setPattern(const PatternSettings& settings) noexcept
    {
        arp.setPattern(settings);
    }

    /// The steps and the velocity mode. Their `enabled` is ignored: the
    /// switch is the router's.
    void setSteps(const ArpSteps& settings) noexcept
    {
        steps = settings;
        steps.enabled = switchOn;
        arp.setSteps(steps);
    }

    void setClock(const ArpClockSettings& settings) noexcept
    {
        arp.setClock(settings);
    }

    /// Where prepare() and reset() put the switch. Otherwise it moves only by
    /// RouterInput::arpSwitch events, at their samples.
    void setSwitchAtReset(bool on) noexcept
    {
        switchAtReset = on;
    }

    /// The sample rate; then as reset().
    void prepare(double sampleRate) noexcept
    {
        arp.prepare(sampleRate);
        clear();
    }

    /// No keys, no pedal, the switch at setSwitchAtReset()'s position, and
    /// the arpeggiator reset. The settings are kept.
    void reset() noexcept
    {
        arp.reset();
        clear();
    }

    [[nodiscard]] bool isOn() const noexcept
    {
        return switchOn;
    }

    /// Step Velocity's value now (after the last process() call).
    [[nodiscard]] float stepVelocity() const noexcept
    {
        return arp.stepVelocity();
    }

    [[nodiscard]] const Arpeggiator& arpeggiator() const noexcept
    {
        return arp;
    }

    /// One block of n samples: the inputs sorted by offset, the host's tempo
    /// (and an external clock); the allocator's events and Step Velocity's
    /// values out, sorted by offset.
    ArpWritten process(std::size_t n, std::span<const RouterEvent> in, const ArpInput& host, std::span<VoiceEvent> out,
                       std::span<StepVelocityEvent> values) noexcept
    {
        written = {};
        output = out;
        valueOutput = values;
        tempoAt = 0;
        tickAt = 0;
        resetAt = 0;
        keysCount = 0;
        directCount = 0;
        std::size_t from = 0;
        std::size_t i = 0;
        while (from < n)
        {
            auto to = hostLimit(host, from, n);
            while (i < in.size())
            {
                const auto& e = in[i];
                const auto at = std::clamp(e.offset, from, n - 1);
                if (at >= to)
                {
                    break;
                }
                if (at > from && (e.kind == RouterInput::arpSwitch || e.kind == RouterInput::allNotesOff || !fits(e)))
                {
                    // The next piece starts here, with this input; those
                    // before it at this sample are carried into it.
                    to = at;
                    break;
                }
                if (e.kind == RouterInput::arpSwitch)
                {
                    flip(e.on, at);
                }
                else if (e.kind == RouterInput::allNotesOff)
                {
                    allNotesOff(at);
                }
                else
                {
                    handle(e, at);
                }
                ++i;
            }
            runPiece(from, to, host);
            from = to;
        }
        return written;
    }

private:
    // A piece's scratch: room for every key pressed and released at one
    // sample, and more; past it (only at one sample), inputs are dropped.
    static constexpr std::size_t keyRoom = 4 * keyCount;    ///< the arpeggiator's keys
    static constexpr std::size_t directRoom = 4 * keyCount; ///< the dry events
    static constexpr std::size_t hostRoom = 64;             ///< each host list's entries

    void clear() noexcept
    {
        down = {};
        latched = {};
        dry = {};
        latchedCount = 0;
        dryCount = 0;
        pedalDown = false;
        allocatorPedal = false;
        keysCount = 0;
        directCount = 0;
        setActive(switchAtReset);
    }

    void setActive(bool on) noexcept
    {
        switchOn = on;
        steps.enabled = on;
        arp.setSteps(steps);
    }

    // --- Inputs ---

    /// Whether an input's worst case fits the piece's scratch.
    [[nodiscard]] bool fits(const RouterEvent& e) const noexcept
    {
        const auto arpKeys = e.kind == RouterInput::pedal ? latchedCount : std::size_t{1};
        return keysCount + arpKeys <= keyRoom && directCount < directRoom;
    }

    void handle(const RouterEvent& e, std::size_t at) noexcept
    {
        if (e.kind == RouterInput::pedal)
        {
            pedal(e.on, at);
            return;
        }
        if (e.key < 0 || std::cmp_greater_equal(e.key, keyCount))
        {
            return;
        }
        const auto k = static_cast<std::size_t>(e.key);
        const int channel = std::clamp(e.channel, 0, static_cast<int>(channelCount) - 1);
        const auto bit = static_cast<std::uint16_t>(1U << static_cast<unsigned>(channel));
        if (e.on)
        {
            const int velocity = std::clamp(e.velocity, 1, 127);
            setLatched(k, false);
            down[k] = static_cast<std::uint16_t>(down[k] | bit);
            pushKey({.offset = at, .on = true, .key = e.key, .velocity = velocity});
            if (!switchOn)
            {
                direct({
                    .offset = at,
                    .kind = VoiceEventKind::noteOn,
                    .value = e.key,
                    .velocity = velocity,
                    .channel = channel,
                });
                setDry(k, bit, true);
            }
            return;
        }
        if ((down[k] & bit) == 0)
        {
            return;
        }
        down[k] = static_cast<std::uint16_t>(static_cast<unsigned>(down[k]) & ~static_cast<unsigned>(bit));
        if (down[k] == 0)
        {
            // No channel holds the key: the arpeggiator's key is up.
            if (pedalDown)
            {
                setLatched(k, true);
            }
            else
            {
                pushKey({.offset = at, .on = false, .key = e.key});
            }
        }
        if (!switchOn && (dry[k] & bit) != 0)
        {
            direct({.offset = at, .kind = VoiceEventKind::noteOff, .value = e.key, .channel = channel});
            setDry(k, bit, false);
        }
    }

    void pedal(bool isDown, std::size_t at) noexcept
    {
        if (isDown == pedalDown)
        {
            return;
        }
        pedalDown = isDown;
        if (allocatorPedalWanted() != allocatorPedal)
        {
            allocatorPedal = !allocatorPedal;
            direct({.offset = at, .kind = VoiceEventKind::pedal, .value = allocatorPedal ? 127 : 0});
        }
        if (!isDown)
        {
            for (std::size_t k = 0; k < keyCount && latchedCount > 0; ++k)
            {
                if (latched[k])
                {
                    setLatched(k, false);
                    pushKey({.offset = at, .on = false, .key = static_cast<int>(k)});
                }
            }
        }
    }

    /// Every held key released on its channel (channel by channel, in key
    /// order), the pedal up, the arpeggiator's notes ended (off and on again)
    /// if it is on, and the pedal down again if it was.
    void allNotesOff(std::size_t at) noexcept
    {
        for (std::size_t c = 0; c < channelCount; ++c)
        {
            const auto bit = static_cast<std::uint16_t>(1U << c);
            for (std::size_t k = 0; k < keyCount; ++k)
            {
                if ((down[k] & bit) != 0)
                {
                    const RouterEvent off{
                        .offset = at,
                        .kind = RouterInput::key,
                        .on = false,
                        .key = static_cast<int>(k),
                        .channel = static_cast<int>(c),
                    };
                    handle(off, at);
                }
            }
        }
        const bool wasDown = pedalDown;
        pedal(false, at);
        if (switchOn)
        {
            flip(false, at);
            flip(true, at);
        }
        if (wasDown)
        {
            pedal(true, at);
        }
    }

    [[nodiscard]] bool allocatorPedalWanted() const noexcept
    {
        return pedalDown && !switchOn;
    }

    void setLatched(std::size_t k, bool on) noexcept
    {
        if (latched[k] != on)
        {
            latched[k] = on;
            latchedCount = on ? latchedCount + 1 : latchedCount - 1;
        }
    }

    void setDry(std::size_t k, std::uint16_t bit, bool on) noexcept
    {
        if (((dry[k] & bit) != 0) != on)
        {
            dry[k] = static_cast<std::uint16_t>(dry[k] ^ bit);
            dryCount = on ? dryCount + 1 : dryCount - 1;
        }
    }

    // --- The switch (at the piece's first sample) ---

    void flip(bool on, std::size_t at) noexcept
    {
        if (on == switchOn)
        {
            return;
        }
        // The inputs before the switch at this sample go out first.
        for (std::size_t j = 0; j < directCount; ++j)
        {
            emit(directEvents[j]);
        }
        directCount = 0;
        if (on)
        {
            // The dry notes end: the pedal's sustain first, then the keys.
            if (allocatorPedal)
            {
                emit({.offset = at, .kind = VoiceEventKind::pedal, .value = 0});
                allocatorPedal = false;
            }
            for (std::size_t k = 0; k < keyCount && dryCount > 0; ++k)
            {
                for (std::size_t c = 0; c < channelCount && dry[k] != 0; ++c)
                {
                    const auto bit = static_cast<std::uint16_t>(1U << c);
                    if ((dry[k] & bit) != 0)
                    {
                        emit({
                            .offset = at,
                            .kind = VoiceEventKind::noteOff,
                            .value = static_cast<int>(k),
                            .channel = static_cast<int>(c),
                        });
                        setDry(k, bit, false);
                    }
                }
            }
            setActive(true);
            return;
        }
        const auto w = arp.releaseNotes(at, output.subspan(written.count));
        written.count += w.count;
        written.dropped += w.dropped;
        setActive(false);
        if (pedalDown)
        {
            emit({.offset = at, .kind = VoiceEventKind::pedal, .value = 127});
            allocatorPedal = true;
        }
    }

    // --- Output ---

    void pushKey(const ArpKey& k) noexcept
    {
        if (keysCount < keys.size())
        {
            keys[keysCount] = k;
            ++keysCount;
        }
        else
        {
            ++written.dropped;
        }
    }

    void direct(const VoiceEvent& e) noexcept
    {
        if (directCount < directEvents.size())
        {
            directEvents[directCount] = e;
            ++directCount;
        }
        else
        {
            ++written.dropped;
        }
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

    /// Where the piece from `from` must end for each host list's entries to
    /// fit its scratch (more than hostRoom at one sample: the rest dropped).
    [[nodiscard]] std::size_t hostLimit(const ArpInput& host, std::size_t from, std::size_t n) const noexcept
    {
        auto limit = n;
        const auto cap = [&](std::size_t cursor, std::size_t size, auto offsetOf)
        {
            if (cursor + hostRoom < size)
            {
                limit = std::min(limit, std::max(offsetOf(cursor + hostRoom), from + 1));
            }
        };
        cap(tempoAt, host.tempo.size(), [&](std::size_t j) { return host.tempo[j].offset; });
        cap(tickAt, host.ticks.size(), [&](std::size_t j) { return host.ticks[j]; });
        cap(resetAt, host.resets.size(), [&](std::size_t j) { return host.resets[j]; });
        return limit;
    }

    /// The host list's entries before `to`, re-based to `from`.
    template <typename T, typename Offset>
    static std::size_t take(std::span<const T> src, std::size_t& cursor, std::size_t from, std::size_t to,
                            std::span<T> dst, Offset offset) noexcept
    {
        std::size_t c = 0;
        for (; cursor < src.size() && offset(src[cursor]) < to; ++cursor)
        {
            if (c < dst.size())
            {
                dst[c] = src[cursor];
                offset(dst[c]) = std::max(offset(dst[c]), from) - from;
                ++c;
            }
        }
        return c;
    }

    /// The arpeggiator over [from, to), its events merged in place with the
    /// dry ones (the arpeggiator's first at a shared sample). The inputs at
    /// `to` (before the switch or the input that ends the piece) are carried
    /// into the next piece.
    void runPiece(std::size_t from, std::size_t to, const ArpInput& host) noexcept
    {
        auto keysNow = keysCount;
        while (keysNow > 0 && keys[keysNow - 1].offset >= to)
        {
            --keysNow;
        }
        auto directNow = directCount;
        while (directNow > 0 && directEvents[directNow - 1].offset >= to)
        {
            --directNow;
        }
        const auto tempoCount = take(host.tempo, tempoAt, from, to, std::span<ArpTempo>{tempoScratch},
                                     [](auto& t) -> auto& { return t.offset; });
        const auto tickCount =
            take(host.ticks, tickAt, from, to, std::span<std::size_t>{tickScratch}, [](auto& t) -> auto& { return t; });
        const auto resetCount = take(host.resets, resetAt, from, to, std::span<std::size_t>{resetScratch},
                                     [](auto& t) -> auto& { return t; });
        const ArpInput in{
            .tempo = std::span{tempoScratch}.first(tempoCount),
            .ticks = std::span{tickScratch}.first(tickCount),
            .resets = std::span{resetScratch}.first(resetCount),
        };
        for (std::size_t j = 0; j < keysNow; ++j)
        {
            keys[j].offset -= from;
        }
        const auto base = written.count;
        const auto room = output.size() - base;
        const auto w = arp.process(to - from, std::span{keys}.first(keysNow), in, output.subspan(base),
                                   valueOutput.subspan(written.values));
        for (std::size_t j = 0; j < w.values; ++j)
        {
            valueOutput[written.values + j].offset += from;
        }
        written.values += w.values;
        written.valuesDropped += w.valuesDropped;
        written.dropped += w.dropped;
        // From the back: position p takes the later of the two lists' last
        // events (the dry one at a shared sample); past the room, dropped.
        const auto arpOut = output.subspan(base);
        auto a = w.count;
        auto d = directNow;
        auto p = a + d;
        while (d > 0)
        {
            --p;
            const bool dryLast = a == 0 || directEvents[d - 1].offset >= arpOut[a - 1].offset + from;
            VoiceEvent e;
            if (dryLast)
            {
                --d;
                e = directEvents[d];
            }
            else
            {
                --a;
                e = arpOut[a];
                e.offset += from;
            }
            if (p < room)
            {
                arpOut[p] = e;
            }
            else
            {
                ++written.dropped;
            }
        }
        for (std::size_t j = 0; j < a; ++j)
        {
            arpOut[j].offset += from;
        }
        written.count = base + std::min(w.count + directNow, room);
        std::copy(keys.begin() + static_cast<std::ptrdiff_t>(keysNow),
                  keys.begin() + static_cast<std::ptrdiff_t>(keysCount), keys.begin());
        keysCount -= keysNow;
        std::copy(directEvents.begin() + static_cast<std::ptrdiff_t>(directNow),
                  directEvents.begin() + static_cast<std::ptrdiff_t>(directCount), directEvents.begin());
        directCount -= directNow;
    }

    Arpeggiator arp;
    ArpSteps steps;
    bool switchAtReset = true;
    bool switchOn = true;
    bool pedalDown = false;
    bool allocatorPedal = false;
    static constexpr std::size_t channelCount = 16;
    std::array<std::uint16_t, keyCount> down{}; ///< per key, a bit per channel holding it
    std::array<bool, keyCount> latched{};       ///< released under the pedal, still held for the arpeggiator
    std::array<std::uint16_t, keyCount> dry{};  ///< per key, a bit per channel sounding it dry

    std::size_t latchedCount = 0;
    std::size_t dryCount = 0;
    std::array<ArpKey, keyRoom> keys{};
    std::size_t keysCount = 0;
    std::array<VoiceEvent, directRoom> directEvents{};
    std::size_t directCount = 0;
    std::array<ArpTempo, hostRoom> tempoScratch{};
    std::array<std::size_t, hostRoom> tickScratch{};
    std::array<std::size_t, hostRoom> resetScratch{};
    std::size_t tempoAt = 0;
    std::size_t tickAt = 0;
    std::size_t resetAt = 0;
    std::span<VoiceEvent> output;
    std::span<StepVelocityEvent> valueOutput;
    ArpWritten written;
};

} // namespace anoesis::dsp::sequencing
