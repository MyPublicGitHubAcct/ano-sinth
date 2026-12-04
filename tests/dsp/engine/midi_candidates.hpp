// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// MIDI in (M1.8 task 2, stage 1; docs/dsp/engine-midi.md): the engine's MIDI
// and the arpeggiator around task 1's library engine. MidiEngine owns the
// library's dsp::engine::Synth (task 1, as built), the library's
// sequencing::ArpRouter (M1.6) and Step Velocity's ControllerRamp, and copies
// neither: it turns parsed MIDI, the new parameters and the tempo into the
// router's inputs and the allocator's direct events, runs the router in
// pieces, merges its output with the direct events and the Synth's own
// parameters into one sorted list, and calls Synth::process(), whose output
// doesn't depend on its blocks. Every candidate is a setting.
//
// The axes and their candidates (the expected recommendation first):
//
// - Pieces: how the router's 64-sample pieces meet task 1's splits.
//   * stream: the router runs ahead of the voices in pieces of at most 64
//     samples (ArpRouter::pieceSamples) with 2048 of room each; its output
//     joins the one event list, so a piece splits nothing;
//   * splitVoices: each router piece is also a separate Synth call (the
//     voices split every 64 samples);
//   * wholeBlock: the router is called once per host block with one buffer
//     of `routerRoom`, so a long block can overflow it.
// - DirectAt: at one sample, the allocator's direct events (pitch bend,
//   Polyphony, Mono Legato) against the router's (the keys' notes, the
//   arpeggiator's, the pedal).
//   * first: the direct events, then the router's (a note starts with the
//     Polyphony and Mono Legato it shares a sample with, as task 1's
//     parameters come before notes);
//   * last: the router's, then the direct ones.
// - SwitchAt: the arpeggiator's switch against the keys at one sample.
//   * first: the switches before every other input there, in the list's
//     order (a parameter before notes);
//   * listed: in the list's order (the router's own rule).
// - Channels:
//   * perChannel (decided): every channel, a note its channel and key in the
//     router and the allocator (RouterEvent::channel, VoiceEvent::channel);
//     revised after stage 2, everything per channel: each channel has its
//     own router (the settings and the switch shared), pedal, bend, CC
//     120/121/123 and Step Velocity;
//   * omni: every channel, keys merged by number (all on channel 0);
//   * single: one channel (`channel`); the rest ignored;
//   * omniCounted: every channel, a key's off passed on only when no
//     channel still holds it.
// - VelocityZero: a note-on at velocity 0.
//   * noteOff: a note-off (the MIDI 1.0 rule; JUCE's isNoteOff() default);
//   * velocityOne: a note-on at the router's lowest velocity, 1 (what the
//     router does with it today).
// - AllNotesOff (CC 123), decided in M1.6 task 5 as `released`:
//   * released: the router's keys and latch cleared and the arpeggiator's
//     notes released at once, as switching off does, then the allocator's
//     (its pedal's sustain released; the pedal stays down if it is);
//   * pedalHonoured: the keys released, so notes the pedal holds sound on to
//     pedal-up (the MIDI 1.0 text);
//   * ignored.
// - AllSoundOff (CC 120):
//   * asAllNotesOff: as CC 123, each note through its release;
//   * cut: as CC 123, and every voice stopped at the sample;
//   * ignored.
// - ResetControllers (CC 121):
//   * rp15: the bend to its centre and the pedal up (RP-015; the wheel and
//     channel pressure are task 3's);
//   * ignored.
// - Tempo:
//   * atSample: a tempo event takes effect at its sample;
//   * blockStart: at the start of the next block, as the host reports a
//     tempo with each block (JUCE 9.0.5's AudioPlayHead), unless it is at 0.
// - stepVelocitySplits: Step Velocity's values split the Synth's call at
//   their samples, so the ramp is set there (M1.6 task 4's hand-off), or each
//   is set at its own sample without a split (decided: no voice reads the
//   ramp until task 3 wires a route to it). Either way the ramp stands the
//   same at every call's end. (Stage 1's unsplit mode set each value at its
//   call's start instead; nothing read the ramp, so no table moved.)
//
// All Notes Off, released, is the router's own input (RouterInput::
// allNotesOff, built in stage 2); stage 1 emulated it with inputs the router
// already took (each held key's release, the pedal up, the switch off and
// on again, the pedal down again), and pedalHonoured still emulates its
// rule. An empty block's inputs and its last tempo are carried to the next
// one's first sample (the router can't take a block of 0). Stage 2 also
// corrected three flaws (docs/dsp/engine-midi.md, "As built"): two switches
// at one sample ran in reverse; an empty block's tempo was dropped; setting
// Time forced Sync on (now arpTime, arpTimeMilliseconds and arpSync).
// Per channel (the owner's revision): router c is seeded voiceSeed(seed,
// maxVoices + c), as the library's, except router 0, which takes
// `routerSeed` so stage 1's single-router results stand; each piece runs the
// routers in channel order, each with the switches and its channel's inputs
// in the room the earlier ones left, its events relabelled to its channel,
// and the runs merged by sample, channel by channel at one sample. The other
// channel modes use router 0 alone.
// Nothing allocates after prepare() while the scratch's capacities hold,
// which the tests check.

#pragma once

#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/engine/synth.hpp>
#include <anoesis/dsp/modulation/controller_ramp.hpp>
#include <anoesis/dsp/oscillators/min_blep.hpp>
#include <anoesis/dsp/sequencing/arp_clock.hpp>
#include <anoesis/dsp/sequencing/arp_modes.hpp>
#include <anoesis/dsp/sequencing/arp_pattern.hpp>
#include <anoesis/dsp/sequencing/arp_router.hpp>
#include <anoesis/dsp/sequencing/arp_steps.hpp>
#include <anoesis/dsp/sequencing/arpeggiator.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace anoesis::test::midi
{

namespace dsp = anoesis::dsp;
namespace lib = anoesis::dsp::engine;
namespace seq = anoesis::dsp::sequencing;
namespace mod = anoesis::dsp::modulation;

// --- The events ----------------------------------------------------------------------------

/// A parsed MIDI message (the plugin parses the bytes).
enum class MidiKind : std::uint8_t
{
    noteOn,          ///< number: the key; value: the velocity 0-127
    noteOff,         ///< number: the key
    controller,      ///< number: the CC; value 0-127
    pitchBend,       ///< value: 0-16383
    channelPressure, ///< value 0-127 (task 3's)
    polyPressure,    ///< number: the key; value 0-127 (ignored, M21)
    programChange,   ///< number: the program (M1.10's)
};

struct Midi
{
    MidiKind kind = MidiKind::noteOn;
    std::uint8_t channel = 0; ///< 0-15
    int number = 60;
    int value = 100;
};

/// The parameters task 2 adds, in library units.
enum class Ctl : std::uint8_t
{
    polyphony,           ///< 0-16 notes
    monoLegato,          ///< off (0) or on
    arpSwitch,           ///< the arpeggiator off (0) or on
    arpMode,             ///< seq::ArpMode as a number
    arpOctave,           ///< 1-4
    arpWrap,             ///< 0-16
    arpGate,             ///< 0-1
    arpSwing,            ///< 0-200
    arpTime,             ///< Time with Sync on: an index into dsp::syncNoteValues
    arpTimeMilliseconds, ///< Time with Sync off, ms
    arpSync,             ///< Sync off (0) or on
    arpVelocity,         ///< seq::VelocityMode as a number
    stepVelocity,        ///< step `index`: 0-127
    stepTranspose,       ///< step `index`: semitones
    stepHold,            ///< step `index`: off (0) or on
    count,
};

enum class InKind : std::uint8_t
{
    midi,
    param,   ///< one of task 1's lib::Param
    control, ///< one of task 2's Ctl
    tempo,   ///< the host's tempo from here
};

/// An input at a sample offset within its host block (a list is sorted by
/// offset).
struct In
{
    std::size_t offset = 0;
    InKind kind = InKind::midi;
    Midi midi{};
    lib::Param param = lib::Param::cutoff;
    Ctl ctl = Ctl::polyphony;
    std::uint8_t index = 0;
    float value = 0.0f;
    double bpm = 120.0;
};

// --- The candidates ------------------------------------------------------------------------

enum class Pieces : std::uint8_t
{
    stream,
    splitVoices,
    wholeBlock,
};

enum class DirectAt : std::uint8_t
{
    first,
    last,
};

enum class SwitchAt : std::uint8_t
{
    first,
    listed,
};

enum class Channels : std::uint8_t
{
    perChannel,
    omni,
    single,
    omniCounted,
};

enum class VelocityZero : std::uint8_t
{
    noteOff,
    velocityOne,
};

enum class AllNotesOff : std::uint8_t
{
    released,
    pedalHonoured,
    ignored,
};

enum class AllSoundOff : std::uint8_t
{
    asAllNotesOff,
    cut,
    ignored,
};

enum class ResetControllers : std::uint8_t
{
    rp15,
    ignored,
};

enum class Tempo : std::uint8_t
{
    atSample,
    blockStart,
};

struct Settings
{
    Pieces pieces = Pieces::stream;
    DirectAt direct = DirectAt::first;
    SwitchAt switchAt = SwitchAt::first;
    Channels channels = Channels::perChannel;
    std::uint8_t channel = 0; ///< single's
    VelocityZero velocityZero = VelocityZero::noteOff;
    AllNotesOff allNotesOff = AllNotesOff::released;
    AllSoundOff allSoundOff = AllSoundOff::asAllNotesOff;
    ResetControllers resetControllers = ResetControllers::rp15;
    Tempo tempo = Tempo::atSample;
    bool stepVelocitySplits = false;
    std::size_t routerRoom = seq::ArpRouter::pieceEvents; ///< events per router call
};

/// A note event the Synth got, at its absolute sample.
struct Sent
{
    std::uint64_t at = 0;
    dsp::VoiceEvent event{};
};

/// A value Step Velocity's ramp was set to, at its absolute sample.
struct Level
{
    std::uint64_t at = 0;
    float value = 0.0f;
    std::size_t channel = 0; ///< whose ramp
};

// --- The engine ----------------------------------------------------------------------------

/// Over any engine with the Synth's interface (MidiEngine, below, is the
/// library's Synth; task 3's prototype puts its own there).
template <typename Inner>
class BasicMidiEngine
{
public:
    using Voice = Inner::Voice;
    using Allocator = Inner::Allocator;
    static constexpr std::size_t keyCount = 128;
    static constexpr std::size_t channelCount = 16;
    static constexpr std::size_t pieceSamples = seq::ArpRouter::pieceSamples;

    explicit BasicMidiEngine(const dsp::MinBlepTable& table) : BasicMidiEngine(table, Settings{}) {}
    BasicMidiEngine(const dsp::MinBlepTable& table, const Settings& s, std::uint64_t seed = 1,
                    std::uint64_t routerSeed = 1)
        : settings(s),
          synth(std::make_unique<Inner>(table, seed)),
          routerCount(s.channels == Channels::perChannel ? channelCount : 1)
    {
        for (std::size_t c = 0; c < channelCount; ++c)
        {
            arpRouters[c] =
                std::make_unique<seq::ArpRouter>(c == 0 ? routerSeed : dsp::voiceSeed(seed, Allocator::maxVoices + c));
            arpRouters[c]->setPattern(pattern);
            arpRouters[c]->setSteps(steps);
            arpRouters[c]->setClock(clock);
            arpRouters[c]->setSwitchAtReset(false);
            stepVelocity[c] = mod::ControllerRamp{mod::stepVelocityRampMilliseconds};
        }
    }

    [[nodiscard]] Inner& engine() noexcept
    {
        return *synth;
    }
    [[nodiscard]] Allocator& voices() noexcept
    {
        return synth->voices();
    }
    [[nodiscard]] const seq::ArpRouter& router(std::size_t channel = 0) const noexcept
    {
        return *arpRouters[channel % channelCount];
    }

    /// The arpeggiator's settings and the switch at reset (before prepare()).
    void configureArp(const seq::PatternSettings& p, const seq::ArpSteps& s, const seq::ArpClockSettings& c)
    {
        pattern = p;
        steps = s;
        clock = c;
        for (auto& r : arpRouters)
        {
            r->setPattern(pattern);
            r->setSteps(steps);
            r->setClock(clock);
            r->setSwitchAtReset(s.enabled);
        }
    }

    void setImmediately(lib::Param p, float value, std::uint8_t index = 0) noexcept
    {
        synth->setImmediately(p, value, index);
    }

    /// The scratch is sized here; nothing allocates after it.
    void prepare(const dsp::ProcessSpec& spec)
    {
        synth->prepare(spec);
        for (std::size_t c = 0; c < channelCount; ++c)
        {
            arpRouters[c]->prepare(static_cast<double>(spec.sampleRate));
            stepVelocity[c].prepare(static_cast<double>(spec.sampleRate));
        }
        const std::size_t room = (8 * std::max<std::size_t>(spec.maxBlockSize, 64)) + 65536;
        routerIns.reserve(room);
        switchIns.reserve(room);
        otherIns.reserve(room);
        carried.reserve(room);
        directs.reserve(room);
        synthEvents.reserve(room);
        arpChanges.reserve(room);
        tempos.reserve(room);
        pieceIns.resize(room);
        channelIns.resize(room);
        pieceTempo.resize(room);
        pieceOut.resize(std::max<std::size_t>(settings.routerRoom, 1));
        pieceValues.resize(std::max<std::size_t>(settings.routerRoom, 1));
        routed.reserve(room);
        values.reserve(room);
        merged.reserve(2 * room);
        callEvents.reserve(2 * room);
        splits.reserve(room);
        cuts.reserve(1024);
        clear();
    }

    void reset() noexcept
    {
        (*synth).reset();
        for (std::size_t c = 0; c < channelCount; ++c)
        {
            (*arpRouters[c]).reset();
            stepVelocity[c].reset();
        }
        clear();
    }

    /// Records every note event the Synth gets and every Step Velocity value
    /// (up to `capacity` each).
    void record(std::size_t capacity)
    {
        sentLog.clear();
        levelLog.clear();
        sentLog.reserve(capacity);
        levelLog.reserve(capacity);
        recording = true;
    }
    [[nodiscard]] const std::vector<Sent>& sent() const noexcept
    {
        return sentLog;
    }
    [[nodiscard]] const std::vector<Level>& levels() const noexcept
    {
        return levelLog;
    }

    [[nodiscard]] std::size_t dropped() const noexcept
    {
        return droppedCount;
    }
    [[nodiscard]] std::size_t guardCount() const noexcept
    {
        return synth->guardCount();
    }
    [[nodiscard]] float stepVelocityAt(std::uint64_t time, std::size_t channel = 0) const noexcept
    {
        return stepVelocity[channel % channelCount].valueAt(time);
    }

    /// A channel's Step Velocity ramp, and whether its values split the
    /// engine's call (task 3's, while a route reads it).
    [[nodiscard]] const mod::ControllerRamp& stepVelocityRamp(std::size_t channel) const noexcept
    {
        return stepVelocity[channel % channelCount];
    }
    void setStepVelocitySplits(bool splitsThere) noexcept
    {
        settings.stepVelocitySplits = splitsThere;
    }

    void process(const dsp::AudioBlock& out, std::span<const In> in)
    {
        const auto n = out.numSamples();
        translate(in, n);
        runRouter(n);
        merge();
        render(out, n);
    }

private:
    /// A Step Velocity value and the channel whose router sent it.
    struct RoutedValue
    {
        std::size_t offset = 0;
        float value = 0.0f;
        std::size_t channel = 0;
    };

    struct ArpChange
    {
        std::size_t offset = 0;
        Ctl ctl = Ctl::arpMode;
        std::uint8_t index = 0;
        float value = 0.0f;
    };

    void clear()
    {
        down = {};
        held = {};
        droppedCount = 0;
        hasPendingTempo = false;
        carried.clear();
    }

    // --- 1. The inputs: MIDI, the controls and the tempo ---

    void translate(std::span<const In> in, std::size_t n)
    {
        routerIns.clear();
        switchIns.clear();
        otherIns.clear();
        directs.clear();
        synthEvents.clear();
        arpChanges.clear();
        tempos.clear();
        cuts.clear();
        for (const auto& c : carried)
        {
            (c.kind == seq::RouterInput::arpSwitch && settings.switchAt == SwitchAt::first ? switchIns : otherIns)
                .push_back(c);
        }
        carried.clear();
        if (hasPendingTempo)
        {
            tempos.push_back({.offset = 0, .bpm = pendingTempo});
            hasPendingTempo = false;
        }
        const std::size_t last = n > 0 ? n - 1 : 0;
        for (const auto& e : in)
        {
            const auto at = std::min(e.offset, last);
            switch (e.kind)
            {
            case InKind::param:
                synthEvents.push_back({
                    .offset = e.offset,
                    .kind = lib::EventKind::parameter,
                    .param = e.param,
                    .index = e.index,
                    .value = e.value,
                });
                break;
            case InKind::control:
                control(e, at);
                break;
            case InKind::tempo:
                if (settings.tempo == Tempo::atSample || e.offset == 0)
                {
                    tempos.push_back({.offset = at, .bpm = e.bpm});
                }
                else
                {
                    pendingTempo = e.bpm;
                    hasPendingTempo = true;
                }
                break;
            case InKind::midi:
                midiIn(e.midi, at);
                break;
            }
        }
        // At each sample, the switches first.
        std::size_t a = 0;
        std::size_t b = 0;
        while (a < switchIns.size() || b < otherIns.size())
        {
            const auto at = std::min(a < switchIns.size() ? switchIns[a].offset : SIZE_MAX,
                                     b < otherIns.size() ? otherIns[b].offset : SIZE_MAX);
            for (; a < switchIns.size() && switchIns[a].offset == at; ++a)
            {
                routerIns.push_back(switchIns[a]);
            }
            for (; b < otherIns.size() && otherIns[b].offset == at; ++b)
            {
                routerIns.push_back(otherIns[b]);
            }
        }
    }

    void control(const In& e, std::size_t at)
    {
        switch (e.ctl)
        {
        case Ctl::polyphony:
            direct({.offset = at, .kind = dsp::VoiceEventKind::polyphony, .value = static_cast<int>(e.value)});
            break;
        case Ctl::monoLegato:
            direct({.offset = at, .kind = dsp::VoiceEventKind::monoLegato, .value = e.value > 0.5f ? 1 : 0});
            break;
        case Ctl::arpSwitch:
        {
            const bool on = e.value > 0.5f;
            const seq::RouterEvent sw{.offset = at, .kind = seq::RouterInput::arpSwitch, .on = on};
            (settings.switchAt == SwitchAt::first ? switchIns : otherIns).push_back(sw);
            break;
        }
        default:
            arpChanges.push_back({.offset = at, .ctl = e.ctl, .index = e.index, .value = e.value});
            break;
        }
    }

    void midiIn(const Midi& m, std::size_t at)
    {
        if (settings.channels == Channels::single && m.channel != settings.channel)
        {
            return;
        }
        switch (m.kind)
        {
        case MidiKind::noteOn:
            if (m.value <= 0 && settings.velocityZero == VelocityZero::noteOff)
            {
                keyOff(m.channel, m.number, at);
            }
            else
            {
                keyOn(m.channel, m.number, std::max(m.value, 0), at);
            }
            break;
        case MidiKind::noteOff:
            keyOff(m.channel, m.number, at);
            break;
        case MidiKind::controller:
            switch (m.number)
            {
            case 64:
                pedal(m.value >= 64, at, m.channel);
                break;
            case 120:
                allSoundOff(at, m.channel);
                break;
            case 121:
                if (settings.resetControllers == ResetControllers::rp15)
                {
                    direct({
                        .offset = at,
                        .kind = dsp::VoiceEventKind::pitchBend,
                        .value = 8192,
                        .channel = routerChannel(m.channel),
                    });
                    pedal(false, at, m.channel);
                }
                break;
            case 123:
                allNotesOff(at, settings.allNotesOff, m.channel);
                break;
            default:
                break; // the wheel and pressure: task 3; a knob's CC: M1.9's map
            }
            break;
        case MidiKind::pitchBend:
            direct({
                .offset = at,
                .kind = dsp::VoiceEventKind::pitchBend,
                .value = std::clamp(m.value, 0, 16383),
                .channel = routerChannel(m.channel),
            });
            break;
        case MidiKind::channelPressure:
        case MidiKind::polyPressure:
        case MidiKind::programChange:
            break;
        }
    }

    [[nodiscard]] static bool validKey(int key) noexcept
    {
        return key >= 0 && std::cmp_less(key, keyCount);
    }

    void keyOn(std::uint8_t channel, int key, int velocity, std::size_t at)
    {
        if (!validKey(key))
        {
            return;
        }
        const auto k = static_cast<std::size_t>(key);
        held[channel % channelCount][k] = true;
        down[k] = true;
        otherIns.push_back({
            .offset = at,
            .kind = seq::RouterInput::key,
            .on = true,
            .key = key,
            .velocity = velocity,
            .channel = routerChannel(channel),
        });
    }

    /// The channel the router sees: the key's own, or 0 with keys merged.
    [[nodiscard]] int routerChannel(std::uint8_t channel) const noexcept
    {
        return settings.channels == Channels::perChannel ? static_cast<int>(channel % channelCount) : 0;
    }

    void keyOff(std::uint8_t channel, int key, std::size_t at)
    {
        if (!validKey(key))
        {
            return;
        }
        const auto k = static_cast<std::size_t>(key);
        held[channel % channelCount][k] = false;
        if (settings.channels == Channels::omniCounted)
        {
            for (const auto& c : held)
            {
                if (c[k])
                {
                    return; // another channel still holds it
                }
            }
        }
        down[k] = false;
        otherIns.push_back(
            {.offset = at, .kind = seq::RouterInput::key, .on = false, .key = key, .channel = routerChannel(channel)});
    }

    void pedal(bool isDown, std::size_t at, std::uint8_t channel)
    {
        otherIns.push_back(
            {.offset = at, .kind = seq::RouterInput::pedal, .on = isDown, .channel = routerChannel(channel)});
    }

    void allNotesOff(std::size_t at, AllNotesOff mode, std::uint8_t channel)
    {
        if (mode == AllNotesOff::ignored)
        {
            return;
        }
        const auto c = static_cast<std::size_t>(channel % channelCount);
        if (mode == AllNotesOff::released)
        {
            otherIns.push_back(
                {.offset = at, .kind = seq::RouterInput::allNotesOff, .channel = routerChannel(channel)});
            forget(c);
            return;
        }
        // pedalHonoured: each held key's release, emulated.
        if (settings.channels == Channels::perChannel)
        {
            // The channel's held keys.
            for (std::size_t k = 0; k < keyCount; ++k)
            {
                if (held[c][k])
                {
                    otherIns.push_back({
                        .offset = at,
                        .kind = seq::RouterInput::key,
                        .on = false,
                        .key = static_cast<int>(k),
                        .channel = static_cast<int>(c),
                    });
                }
            }
        }
        else
        {
            for (std::size_t k = 0; k < keyCount; ++k)
            {
                if (down[k])
                {
                    otherIns.push_back(
                        {.offset = at, .kind = seq::RouterInput::key, .on = false, .key = static_cast<int>(k)});
                }
            }
        }
        forget(c);
    }

    /// The keys All Notes Off released: the channel's, per channel; every
    /// key otherwise (one router).
    void forget(std::size_t channel) noexcept
    {
        if (settings.channels == Channels::perChannel)
        {
            held[channel] = {};
            return;
        }
        down = {};
        held = {};
    }

    void allSoundOff(std::size_t at, std::uint8_t channel)
    {
        if (settings.allSoundOff == AllSoundOff::ignored)
        {
            return;
        }
        allNotesOff(at, AllNotesOff::released, channel);
        if (settings.allSoundOff == AllSoundOff::cut)
        {
            cuts.push_back(at);
        }
    }

    void direct(const dsp::VoiceEvent& e)
    {
        directs.push_back(e);
    }

    // --- 2. The router, in pieces ---

    void applyArp(const ArpChange& c)
    {
        const auto step = std::min<std::size_t>(c.index, seq::stepCount - 1);
        switch (c.ctl)
        {
        case Ctl::arpMode:
            pattern.mode = static_cast<seq::ArpMode>(std::clamp(static_cast<int>(c.value), 0, 9));
            break;
        case Ctl::arpOctave:
            pattern.octaves = static_cast<std::size_t>(std::clamp(static_cast<int>(c.value), 1, 4));
            break;
        case Ctl::arpWrap:
            pattern.wrap = static_cast<std::size_t>(std::clamp(static_cast<int>(c.value), 0, 16));
            break;
        case Ctl::stepTranspose:
            pattern.transpose[step] = static_cast<int>(c.value);
            break;
        case Ctl::arpVelocity:
            steps.velocity = static_cast<seq::VelocityMode>(std::clamp(static_cast<int>(c.value), 0, 4));
            break;
        case Ctl::stepVelocity:
            steps.steps[step].velocity = static_cast<int>(c.value);
            break;
        case Ctl::stepHold:
            steps.steps[step].hold = c.value > 0.5f;
            break;
        case Ctl::arpGate:
            clock.gate = std::clamp(static_cast<double>(c.value), 0.0, 1.0);
            break;
        case Ctl::arpSwing:
            clock.swing = std::clamp(static_cast<double>(c.value), 0.0, 200.0);
            break;
        case Ctl::arpTime:
            clock.value = dsp::syncNoteValues[std::min<std::size_t>(static_cast<std::size_t>(std::max(c.value, 0.0f)),
                                                                    dsp::syncNoteValues.size() - 1)];
            break;
        case Ctl::arpTimeMilliseconds:
            clock.milliseconds = std::max(static_cast<double>(c.value), 0.0);
            break;
        case Ctl::arpSync:
            clock.source = c.value > 0.5f ? seq::ArpTimeSource::synced : seq::ArpTimeSource::milliseconds;
            break;
        default:
            break;
        }
        for (auto& r : arpRouters)
        {
            r->setPattern(pattern);
            r->setSteps(steps);
            r->setClock(clock);
        }
    }

    void runRouter(std::size_t n)
    {
        routed.clear();
        values.clear();
        splits.clear();
        if (n == 0)
        {
            // The router can't take an empty block: its inputs wait for the
            // next block's first sample.
            for (auto e : routerIns)
            {
                e.offset = 0;
                carried.push_back(e);
            }
            for (const auto& c : arpChanges)
            {
                applyArp(c);
            }
            if (!tempos.empty())
            {
                pendingTempo = tempos.back().bpm;
                hasPendingTempo = true;
            }
            return;
        }
        std::size_t ri = 0;
        std::size_t ti = 0;
        std::size_t ai = 0;
        std::size_t from = 0;
        while (from < n)
        {
            while (ai < arpChanges.size() && arpChanges[ai].offset <= from)
            {
                applyArp(arpChanges[ai]);
                ++ai;
            }
            auto to = settings.pieces == Pieces::wholeBlock ? n : std::min(n, from + pieceSamples);
            if (ai < arpChanges.size())
            {
                to = std::min(to, arpChanges[ai].offset);
            }
            std::size_t pi = 0;
            for (; ri < routerIns.size() && routerIns[ri].offset < to; ++ri, ++pi)
            {
                pieceIns[pi] = routerIns[ri];
                pieceIns[pi].offset -= from;
            }
            std::size_t pt = 0;
            for (; ti < tempos.size() && tempos[ti].offset < to; ++ti, ++pt)
            {
                pieceTempo[pt] = tempos[ti];
                pieceTempo[pt].offset = std::max(pieceTempo[pt].offset, from) - from;
            }
            const seq::ArpInput host{.tempo = std::span<const seq::ArpTempo>{pieceTempo}.first(pt)};
            runRouters(from, to, pi, host);
            splits.push_back(to);
            from = to;
        }
        for (; ai < arpChanges.size(); ++ai)
        {
            applyArp(arpChanges[ai]);
        }
    }

    /// Each router in channel order: the switches and its channel's inputs,
    /// its events relabelled to its channel in the piece's room that is
    /// left; then the runs merged by sample, channel by channel at one.
    void runRouters(std::size_t from, std::size_t to, std::size_t inputCount, const seq::ArpInput& host)
    {
        std::array<std::size_t, channelCount + 1> runs{};
        std::size_t used = 0;
        for (std::size_t c = 0; c < routerCount; ++c)
        {
            runs[c] = used;
            std::size_t count = 0;
            for (std::size_t i = 0; i < inputCount; ++i)
            {
                if (pieceIns[i].kind == seq::RouterInput::arpSwitch || std::cmp_equal(pieceIns[i].channel, c))
                {
                    channelIns[count] = pieceIns[i];
                    ++count;
                }
            }
            const auto w = arpRouters[c]->process(to - from, std::span<const seq::RouterEvent>{channelIns}.first(count),
                                                  host, std::span{pieceOut}.subspan(used), pieceValues);
            droppedCount += w.dropped + w.valuesDropped;
            for (std::size_t j = used; j < used + w.count; ++j)
            {
                pieceOut[j].channel = static_cast<int>(c);
            }
            used += w.count;
            for (std::size_t j = 0; j < w.values; ++j)
            {
                keep(values, {.offset = pieceValues[j].offset + from, .value = pieceValues[j].value, .channel = c});
            }
        }
        for (std::size_t c = routerCount; c <= channelCount; ++c)
        {
            runs[c] = used;
        }
        std::array<std::size_t, channelCount> next{};
        std::copy_n(runs.begin(), channelCount, next.begin());
        for (std::size_t k = 0; k < used; ++k)
        {
            std::size_t best = channelCount;
            for (std::size_t c = 0; c < routerCount; ++c)
            {
                if (next[c] < runs[c + 1] &&
                    (best == channelCount || pieceOut[next[c]].offset < pieceOut[next[best]].offset))
                {
                    best = c;
                }
            }
            auto e = pieceOut[next[best]];
            ++next[best];
            e.offset += from;
            keep(routed, e);
        }
    }

    template <typename T>
    void keep(std::vector<T>& v, const T& e)
    {
        if (v.size() < v.capacity())
        {
            v.push_back(e);
        }
        else
        {
            ++droppedCount;
        }
    }

    // --- 3. One list ---

    void merge()
    {
        merged.clear();
        // The notes: the router's and the direct ones by sample, the tie as
        // the setting says; the Synth's parameters before them at a sample
        // (the Synth applies them first anyway).
        std::size_t r = 0;
        std::size_t d = 0;
        std::size_t p = 0;
        const auto note = [](const dsp::VoiceEvent& v)
        {
            return lib::EngineEvent{.offset = v.offset, .kind = lib::EventKind::note, .note = v};
        };
        while (r < routed.size() || d < directs.size() || p < synthEvents.size())
        {
            std::size_t at = SIZE_MAX;
            if (r < routed.size())
            {
                at = std::min(at, routed[r].offset);
            }
            if (d < directs.size())
            {
                at = std::min(at, directs[d].offset);
            }
            if (p < synthEvents.size())
            {
                at = std::min(at, synthEvents[p].offset);
            }
            for (; p < synthEvents.size() && synthEvents[p].offset == at; ++p)
            {
                merged.push_back(synthEvents[p]);
            }
            const auto takeDirect = [&]
            {
                for (; d < directs.size() && directs[d].offset == at; ++d)
                {
                    merged.push_back(note(directs[d]));
                }
            };
            const auto takeRouted = [&]
            {
                for (; r < routed.size() && routed[r].offset == at; ++r)
                {
                    merged.push_back(note(routed[r]));
                }
            };
            if (settings.direct == DirectAt::first)
            {
                takeDirect();
                takeRouted();
            }
            else
            {
                takeRouted();
                takeDirect();
            }
        }
    }

    // --- 4. The Synth's calls ---

    /// The routers' values come channel by channel: in sample order, each
    /// channel's kept in its own (an insertion sort, which allocates nothing).
    void sortValues()
    {
        for (std::size_t i = 1; i < values.size(); ++i)
        {
            const auto v = values[i];
            auto j = i;
            for (; j > 0 && values[j - 1].offset > v.offset; --j)
            {
                values[j] = values[j - 1];
            }
            values[j] = v;
        }
    }

    void render(const dsp::AudioBlock& out, std::size_t n)
    {
        if (settings.stepVelocitySplits)
        {
            sortValues();
        }
        std::size_t a = 0;
        std::size_t e = 0;
        std::size_t v = 0;
        std::size_t c = 0;
        std::size_t s = 0;
        while (true)
        {
            const auto base = synth->time();
            for (; c < cuts.size() && cuts[c] <= a; ++c)
            {
                synth->voices().forEachVoice([](Voice& voice) { voice.stop(); });
            }
            std::size_t b = n;
            if (c < cuts.size())
            {
                b = std::min(b, cuts[c]);
            }
            if (settings.pieces == Pieces::splitVoices)
            {
                while (s < splits.size() && splits[s] <= a)
                {
                    ++s;
                }
                if (s < splits.size())
                {
                    b = std::min(b, splits[s]);
                }
            }
            // Step Velocity's values: each at its sample, the call ending
            // there (the hand-off), or (decided) each at its sample with no
            // split: nothing reads the ramp inside the call until task 3.
            if (settings.stepVelocitySplits)
            {
                for (; v < values.size() && values[v].offset <= a; ++v)
                {
                    setLevel(base, base, values[v]);
                }
                if (v < values.size())
                {
                    b = std::min(b, values[v].offset);
                }
            }
            else
            {
                for (; v < values.size() && (b >= n || values[v].offset < b); ++v)
                {
                    const auto at = base + (values[v].offset - std::min(values[v].offset, a));
                    setLevel(at, at, values[v]);
                }
            }
            callEvents.clear();
            for (; e < merged.size() && (b >= n || merged[e].offset < b); ++e)
            {
                auto ev = merged[e];
                ev.offset -= std::min(ev.offset, a);
                callEvents.push_back(ev);
                if (recording && ev.kind == lib::EventKind::note && sentLog.size() < sentLog.capacity())
                {
                    sentLog.push_back({.at = base + ev.offset, .event = ev.note});
                }
            }
            synth->process(out.subBlock(a, b - a), callEvents);
            a = b;
            if (a >= n)
            {
                break;
            }
        }
    }

    /// A channel's Step Velocity set at `time`; recorded as meant for `meant`.
    void setLevel(std::uint64_t time, std::uint64_t meant, const RoutedValue& v)
    {
        stepVelocity[v.channel].set(time, v.value);
        if (recording && levelLog.size() < levelLog.capacity())
        {
            levelLog.push_back({.at = meant, .value = v.value, .channel = v.channel});
        }
    }

    Settings settings;
    std::unique_ptr<Inner> synth;
    std::array<std::unique_ptr<seq::ArpRouter>, channelCount> arpRouters;
    std::array<mod::ControllerRamp, channelCount> stepVelocity{};
    std::size_t routerCount = 1; ///< 16 per channel; router 0 alone otherwise
    seq::PatternSettings pattern;
    seq::ArpSteps steps;
    seq::ArpClockSettings clock;

    std::array<bool, keyCount> down{};                           ///< keys passed to the router as down
    std::array<std::array<bool, keyCount>, channelCount> held{}; ///< keys down per channel
    double pendingTempo = 120.0;
    bool hasPendingTempo = false;
    std::size_t droppedCount = 0;

    std::vector<seq::RouterEvent> routerIns;
    std::vector<seq::RouterEvent> switchIns;
    std::vector<seq::RouterEvent> otherIns;
    std::vector<seq::RouterEvent> carried;
    std::vector<dsp::VoiceEvent> directs;
    std::vector<lib::EngineEvent> synthEvents;
    std::vector<ArpChange> arpChanges;
    std::vector<seq::ArpTempo> tempos;
    std::vector<seq::RouterEvent> pieceIns;
    std::vector<seq::RouterEvent> channelIns;
    std::vector<seq::ArpTempo> pieceTempo;
    std::vector<dsp::VoiceEvent> pieceOut;
    std::vector<seq::StepVelocityEvent> pieceValues;
    std::vector<dsp::VoiceEvent> routed;
    std::vector<RoutedValue> values;
    std::vector<lib::EngineEvent> merged;
    std::vector<lib::EngineEvent> callEvents;
    std::vector<std::size_t> splits;
    std::vector<std::size_t> cuts;

    bool recording = false;
    std::vector<Sent> sentLog;
    std::vector<Level> levelLog;
};

using MidiEngine = BasicMidiEngine<lib::Synth>;

} // namespace anoesis::test::midi
