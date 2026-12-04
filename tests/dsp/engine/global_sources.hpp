// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The modulation sources' global copies (M1.8 task 4, stage 1; docs/dsp/
// engine-effects.md): the one value each source has for the master effects'
// two destinations, which no voice owns. The prototype's statement of the
// rules, kept apart from the engine's code: it is told every event at its
// absolute sample, and evaluates the routes at each absolute 32-sample grid
// point, after the events there.
//
// - The envelopes (the mod envelopes and both amp envelopes) are gated once
//   for the phrase: open while a key is down or the pedal holds one.
// - Velocity, keytrack and the channel of the wheel, pressure and Step
//   Velocity are the last note's. A new note moves each from where it stood
//   over 5 ms, or over Portamento's time for a note that glides.
// - A free LFO is the engine's free instance; another restarts with the
//   phrase, slewed, at the synced rate if Sync is on.
// - A route to an LFO's Rate or Gain acts on the LFO's copy, if a global
//   route reads it.

#pragma once

#include "state_candidates.hpp"

#include <anoesis/dsp/control/adsr.hpp>
#include <anoesis/dsp/control/host_tempo.hpp>
#include <anoesis/dsp/control/lfo.hpp>
#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/filters/keytrack.hpp>
#include <anoesis/dsp/math/pitch.hpp>
#include <anoesis/dsp/modulation/controller_ramp.hpp>
#include <anoesis/dsp/modulation/registry.hpp>
#include <anoesis/dsp/modulation/route_compiler.hpp>
#include <anoesis/dsp/modulation/routing.hpp>
#include <anoesis/dsp/modulation/source_bound.hpp>
#include <anoesis/dsp/modulation/source_context.hpp>
#include <anoesis/dsp/voice/pitch_bend.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace anoesis::test::fx
{

namespace dsp = anoesis::dsp;
namespace mod = anoesis::dsp::modulation;
namespace lib = anoesis::dsp::engine;
namespace midi = anoesis::test::midi;
using state::StateIn;
using state::StateKind;
using state::StateKnob;

/// What gates the envelopes and restarts the LFOs.
enum class Gate : std::uint8_t
{
    notes, ///< the notes that sound: the arpeggiator's, or the keys
    keys,  ///< the keys played, whatever the arpeggiator makes of them
};

/// Whose mod wheel, channel pressure and Step Velocity.
enum class Wheel : std::uint8_t
{
    lastNote, ///< the last note's channel's
    latest,   ///< the last one moved, on any channel
    highest,  ///< the highest of the 16
};

/// How a new note's velocity, keytrack and channel are reached.
enum class NoteStep : std::uint8_t
{
    glide,   ///< over 5 ms, or Portamento's time
    segment, ///< over the grid's one segment
};

/// Routes to the LFOs' Rate and Gain.
enum class LfoRoutes : std::uint8_t
{
    taken,
    ignored,
};

struct SourceRules
{
    Gate gate = Gate::notes;
    Wheel wheel = Wheel::lastNote;
    NoteStep step = NoteStep::glide;
    LfoRoutes lfoRoutes = LfoRoutes::taken;
};

inline constexpr std::size_t gridSamples = 32;
inline constexpr std::size_t targetCount = 2;
inline constexpr std::array globalTargets{mod::Target::distortionAmount, mod::Target::phaserFrequency};

/// The two sums at a grid point, and which is modulated.
struct GridValue
{
    std::array<bool, targetCount> on{};
    std::array<float, targetCount> sums{};
    [[nodiscard]] bool any() const noexcept
    {
        return on[0] || on[1];
    }
};

/// The routes that reach a global target, and those to the Rate or Gain of an
/// LFO one of them reads, in slot order.
[[nodiscard]] inline mod::CompiledRoutes globalRoutes(const mod::Slots& slots, LfoRoutes lfoRoutes)
{
    auto kept = mod::compile(slots, mod::Scope::global);
    if (kept.empty() || lfoRoutes == LfoRoutes::ignored)
    {
        return kept;
    }
    const auto all = mod::compile(slots);
    for (int pass = 0; pass < 2; ++pass) // an LFO on an LFO on the effect
    {
        mod::CompiledRoutes next;
        for (const auto& r : all.live())
        {
            const bool toLfo = r.target == mod::Target::lfoRate || r.target == mod::Target::lfoGain;
            const bool read = (mod::includes(r.parts, 0) && kept.uses(mod::Source::lfo1)) ||
                              (mod::includes(r.parts, 1) && kept.uses(mod::Source::lfo2));
            if (r.target == globalTargets[0] || r.target == globalTargets[1] || (toLfo && read))
            {
                next.routes[next.count] = r;
                ++next.count;
                auto& routed = next.routed[static_cast<std::size_t>(r.target)];
                routed = static_cast<std::uint8_t>(static_cast<unsigned>(routed) | static_cast<unsigned>(r.parts));
                next.used[static_cast<std::size_t>(r.source)] = true;
            }
        }
        kept = next;
    }
    return kept;
}

class GlobalSources
{
public:
    static constexpr std::size_t channels = 16;

    GlobalSources(const SourceRules& r, std::uint64_t seed) : rules(r)
    {
        for (std::size_t k = 0; k < 2; ++k)
        {
            freeLfos[k].setSeed(seed ^ (0xBB67AE8584CAA73BU * (k + 1)));
            copies[k].setSeed(seed ^ (0x510E527FADE682D1U * (k + 1)));
            setKnob(StateKnob::rate, k, 5.0f);
            gains[k].setRampTime(0.01f);
            offsets[k].setRampTime(0.01f);
            gains[k].setCurrentAndTarget(10.0f);
        }
    }

    /// The amp envelope `part`'s settings before the first event.
    void setAmp(std::size_t part, const mod::ModEnvelopeSettings& e)
    {
        settings[part] = e;
    }
    void setSlots(const mod::Slots& s)
    {
        slots = s;
        changed = true;
    }
    void knobImmediately(StateKnob k, std::size_t which, float value)
    {
        setKnob(k, which, value);
        if (k == StateKnob::gain)
        {
            gains[which].setCurrentAndTarget(value);
        }
        if (k == StateKnob::offset)
        {
            offsets[which].setCurrentAndTarget(value);
        }
    }
    void paramImmediately(lib::Param p, float value, std::uint8_t index = 0)
    {
        setParam(p, value, index);
    }

    void prepare(const dsp::ProcessSpec& spec)
    {
        sampleRate = static_cast<double>(spec.sampleRate);
        fadeSegments = mod::routeCrossfadeSegments(spec.sampleRate);
        for (std::size_t k = 0; k < 2; ++k)
        {
            freeLfos[k].prepare(spec);
            copies[k].prepare(spec);
            gains[k].prepare(spec);
            offsets[k].prepare(spec);
        }
        for (auto& e : envelopes)
        {
            e.prepare(spec);
        }
        for (std::size_t c = 0; c < channels; ++c)
        {
            for (auto& r : controllers[c])
            {
                r.prepare(sampleRate);
            }
            bends[c].prepare(sampleRate);
        }
        for (auto& r : latest)
        {
            r.prepare(sampleRate);
        }
    }

    // --- The events, each after advance() to its sample ------------------------------------

    void onState(const StateIn& e)
    {
        switch (e.kind)
        {
        case StateKind::knob:
            setKnob(e.knob, e.index, e.value);
            return;
        case StateKind::slot:
            slots.at(e.index) = e.slot;
            changed = true;
            return;
        case StateKind::patch:
            setSlots(*e.all);
            return;
        case StateKind::input:
            break;
        }
        const auto& in = e.in;
        if (in.kind == midi::InKind::param)
        {
            setParam(in.param, in.value, in.index);
        }
        else if (in.kind == midi::InKind::tempo)
        {
            tempo.report(in.bpm);
        }
        else if (in.kind == midi::InKind::midi)
        {
            onMidi(in.midi);
        }
    }

    void onStepVelocity(std::size_t channel, float value)
    {
        controllers[channel][2].set(now, value);
        latest[2].set(now, value);
    }

    /// A note, the pedal, the bend or Mono Legato, as the allocator gets it.
    void onNote(const dsp::VoiceEvent& e)
    {
        using K = dsp::VoiceEventKind;
        const auto channel = static_cast<std::size_t>(e.channel);
        switch (e.kind)
        {
        case K::noteOn:
            noteOn(e.value, channel, static_cast<float>(std::clamp(e.velocity, 1, 127)) / 127.0f);
            break;
        case K::noteOff:
            noteOff(e.value, channel);
            break;
        case K::pedal:
            sounding.setPedal(channel, e.value >= 64);
            break;
        case K::pitchBend:
            bends[channel].setValue(now, e.value);
            break;
        case K::monoLegato:
            if (mono != (e.value != 0))
            {
                mono = e.value != 0;
                sounding.clear();
                stack.clear();
                monoKey = -1;
            }
            break;
        case K::polyphony:
            break;
        }
        if (rules.gate == Gate::notes)
        {
            gateTo(sounding.any());
        }
    }

    /// Every running source to the absolute sample `to`.
    void advance(std::uint64_t to)
    {
        std::array<float, 64> y{};
        while (now < to)
        {
            const auto n = static_cast<std::size_t>(std::min<std::uint64_t>(to - now, y.size()));
            const auto part = std::span{y}.first(n);
            for (std::size_t k = 0; k < 2; ++k)
            {
                freeLfos[k].process(part);
                freeLast[k] = y[n - 1];
                if (live[lfoIndex(k)] && !lfos[k].free)
                {
                    copies[k].process(part);
                    copyLast[k] = y[n - 1];
                }
                gains[k].skip(n);
                offsets[k].skip(n);
            }
            for (std::size_t e = 0; e < envelopes.size(); ++e)
            {
                if (live[static_cast<std::size_t>(envelopeSources[e])])
                {
                    envelopes[e].process(part);
                }
            }
            now += n;
        }
    }

    /// At a grid point, after its events.
    [[nodiscard]] GridValue evaluate()
    {
        updateRoutes();
        GridValue g;
        if (routes.empty() && !fading)
        {
            live = {};
            gainSums = {};
            return g;
        }
        startAndStop();
        const auto values = valuesNow();
        mod::Sums sums{};
        mod::accumulate(routes, values, sums);
        if (fading)
        {
            mod::Sums old{};
            mod::accumulate(fadeFrom, values, old);
            const float w = static_cast<float>(fadeIndex + 1) / static_cast<float>(fadeSegments);
            for (std::size_t t = 0; t < mod::targetCount; ++t)
            {
                for (std::size_t p = 0; p < 2; ++p)
                {
                    const float d = sums.values[t][p] - old.values[t][p];
                    const float dw = d * w;
                    sums.values[t][p] = old.values[t][p] + dw;
                }
            }
        }
        for (std::size_t k = 0; k < 2; ++k)
        {
            gainSums[k] = sums.at(mod::Target::lfoGain, k);
            const float rate = sums.at(mod::Target::lfoRate, k);
            if (!live[lfoIndex(k)] || lfos[k].free)
            {
                continue;
            }
            copies[k].setWaveform(lfos[k].waveform);
            if (syncOn)
            {
                const auto synced =
                    dsp::notePhaseIncrement(dsp::syncNoteValues[syncValues[k]], tempo.bpm(), sampleRate);
                copies[k].setPhaseIncrement(mod::syncedLfoIncrement(synced, rate));
            }
            else
            {
                copies[k].setFrequency(mod::lfoRateHz(lfos[k].rate + rate));
            }
        }
        for (std::size_t t = 0; t < targetCount; ++t)
        {
            g.on[t] = routes.routesTo(globalTargets[t], 0) || (fading && fadeFrom.routesTo(globalTargets[t], 0));
            g.sums[t] = sums.at(globalTargets[t], 0);
        }
        return g;
    }

    [[nodiscard]] const dsp::Lfo& lfoCopy(std::size_t k) const noexcept
    {
        return copies[k];
    }

private:
    static constexpr std::array envelopeSources{
        mod::Source::ampEnvA,
        mod::Source::ampEnvB,
        mod::Source::modEnv1,
        mod::Source::modEnv2,
    };
    static constexpr std::array controllerSources{
        mod::Source::modWheel,
        mod::Source::aftertouch,
        mod::Source::stepVelocity,
    };
    [[nodiscard]] static constexpr std::size_t lfoIndex(std::size_t k) noexcept
    {
        return static_cast<std::size_t>(k == 0 ? mod::Source::lfo1 : mod::Source::lfo2);
    }

    /// The notes down, per key and channel, and those a channel's pedal holds.
    class Held
    {
    public:
        void press(int key, std::size_t channel)
        {
            set(down, key, channel, true);
            set(kept, key, channel, false);
        }
        void release(int key, std::size_t channel)
        {
            if (get(down, key, channel))
            {
                set(down, key, channel, false);
                set(kept, key, channel, pedals[channel]);
            }
        }
        void setPedal(std::size_t channel, bool isDown)
        {
            pedals[channel] = isDown;
            for (int key = 0; key < 128 && !isDown; ++key)
            {
                set(kept, key, channel, false);
            }
        }
        /// The keys, and the pedal's hold on them; the pedals stay.
        void clear()
        {
            down = {};
            kept = {};
        }
        void releaseChannel(std::size_t channel)
        {
            for (int key = 0; key < 128; ++key)
            {
                set(down, key, channel, false);
                set(kept, key, channel, false);
            }
        }
        [[nodiscard]] bool any() const
        {
            return anyDown() || std::ranges::any_of(kept, isSet);
        }
        [[nodiscard]] bool anyDown() const
        {
            return std::ranges::any_of(down, isSet);
        }

    private:
        using Keys = std::array<std::array<bool, 128>, channels>;
        [[nodiscard]] static bool isSet(const std::array<bool, 128>& k)
        {
            return std::ranges::any_of(k, [](bool b) { return b; });
        }
        static void set(Keys& k, int key, std::size_t channel, bool value)
        {
            k[channel][static_cast<std::size_t>(key)] = value;
        }
        [[nodiscard]] static bool get(const Keys& k, int key, std::size_t channel)
        {
            return k[channel][static_cast<std::size_t>(key)];
        }
        Keys down{};
        Keys kept{};
        std::array<bool, channels> pedals{};
    };

    struct MonoNote
    {
        int key = 0;
        std::size_t channel = 0;
    };

    void setKnob(StateKnob k, std::size_t which, float value)
    {
        auto& e = settings[2 + which];
        auto& l = lfos[which];
        switch (k)
        {
        case StateKnob::attack:
            e.attack = value;
            break;
        case StateKnob::decay:
            e.decay = value;
            break;
        case StateKnob::sustain:
            e.sustain = value;
            break;
        case StateKnob::release:
            e.release = value;
            break;
        case StateKnob::rate:
            l.rate = value;
            freeLfos[which].setFrequency(mod::lfoRateHz(value));
            break;
        case StateKnob::gain:
            gains[which].setTarget(value);
            break;
        case StateKnob::offset:
            offsets[which].setTarget(value);
            break;
        case StateKnob::waveform:
            l.waveform = static_cast<dsp::LfoWaveform>(static_cast<int>(value));
            freeLfos[which].setWaveform(l.waveform);
            break;
        case StateKnob::free:
            if (l.free && value <= 0.5f)
            {
                copies[which] = freeLfos[which]; // no longer free: on from where it stands
                copyLast[which] = freeLast[which];
            }
            l.free = value > 0.5f;
            break;
        case StateKnob::syncValue:
            syncValues[which] =
                std::min<std::size_t>(static_cast<std::size_t>(std::max(value, 0.0f)), dsp::syncNoteValues.size() - 1);
            break;
        case StateKnob::sync:
            syncOn = value > 0.5f;
            break;
        }
    }

    void setParam(lib::Param p, float value, std::uint8_t index)
    {
        auto& amp = settings[std::min<std::size_t>(index, 1)];
        switch (p)
        {
        case lib::Param::ampAttack:
            amp.attack = value;
            break;
        case lib::Param::ampDecay:
            amp.decay = value;
            break;
        case lib::Param::ampSustain:
            amp.sustain = value;
            break;
        case lib::Param::ampRelease:
            amp.release = value;
            break;
        case lib::Param::masterTune:
            tune = dsp::masterTuneSemitones(value);
            break;
        case lib::Param::portamento:
            portamento = value;
            break;
        case lib::Param::portamentoMode:
            slide = value > 0.5f;
            break;
        case lib::Param::bendRange:
            for (auto& b : bends)
            {
                b.setRange(value);
            }
            break;
        default:
            break;
        }
    }

    void onMidi(const midi::Midi& m)
    {
        const std::size_t c = m.channel % channels;
        switch (m.kind)
        {
        case midi::MidiKind::controller:
            if (m.number == 1)
            {
                setController(c, 0, m.value);
            }
            else if (m.number == 121)
            {
                setController(c, 0, 0);
                setController(c, 1, 0);
                played.setPedal(c, false);
            }
            else if (m.number == 64)
            {
                played.setPedal(c, m.value >= 64);
            }
            else if (m.number == 120 || m.number == 123)
            {
                played.releaseChannel(c);
            }
            break;
        case midi::MidiKind::channelPressure:
            setController(c, 1, m.value);
            break;
        case midi::MidiKind::noteOn:
        case midi::MidiKind::noteOff:
            if (m.number >= 0 && m.number < 128)
            {
                if (m.kind == midi::MidiKind::noteOn && m.value > 0)
                {
                    played.press(m.number, c);
                }
                else
                {
                    played.release(m.number, c);
                }
            }
            break;
        default:
            return;
        }
        if (rules.gate == Gate::keys)
        {
            gateTo(played.any());
        }
    }

    void setController(std::size_t channel, std::size_t which, int value)
    {
        controllers[channel][which].setMidi(now, value);
        latest[which].setMidi(now, value);
    }

    // --- The last note ---------------------------------------------------------------------

    void noteOn(int key, std::size_t channel, float newVelocity)
    {
        const bool legato = mono && sounding.any();
        const bool another = mono ? legato : sounding.anyDown();
        sounding.press(key, channel);
        if (mono)
        {
            std::erase_if(stack, [&](const MonoNote& n) { return n.key == key && n.channel == channel; });
            stack.push_back({.key = key, .channel = channel});
            if (legato && key == monoKey)
            {
                return; // the note that sounds, pressed again
            }
            monoKey = key;
        }
        moveTo(key, channel, newVelocity, slide || another);
    }

    void noteOff(int key, std::size_t channel)
    {
        sounding.release(key, channel);
        if (!mono)
        {
            return;
        }
        std::erase_if(stack, [&](const MonoNote& n) { return n.key == key && n.channel == channel; });
        if (!stack.empty() && (stack.back().key != monoKey || stack.back().channel != lastChannel))
        {
            const auto back = stack.back();
            monoKey = back.key;
            moveTo(back.key, back.channel, velocityNow(), true); // its velocity stays
        }
    }

    void moveTo(int key, std::size_t channel, float newVelocity, bool glides)
    {
        const bool steps = rules.step == NoteStep::segment || !anyNote;
        const auto samples = [&](float seconds)
        {
            return steps ? std::uint64_t{0}
                         : static_cast<std::uint64_t>(std::llround(static_cast<double>(seconds) * sampleRate));
        };
        const float oldVelocity = velocityNow();
        const float oldPitch = pitchNow();
        for (std::size_t i = 0; i < 3; ++i)
        {
            // Only a controller a route reads moves from where it stood.
            heldControllers[i] = controllerNow(i);
            controllerMoves[i] = wanted(controllerSources[i]);
        }
        fromVelocity = oldVelocity;
        fromPitch = oldPitch;
        movedAt = now;
        controllerLength = samples(0.005f);
        pitchLength = samples(glides && portamento > 0.0f ? portamento : 0.005f);
        velocity = newVelocity;
        note = static_cast<float>(key);
        lastChannel = channel;
        anyNote = true;
    }

    /// From `before` at the last note to `after` over `length` samples.
    [[nodiscard]] float moved(float before, float after, std::uint64_t length) const
    {
        if (now >= movedAt + length)
        {
            return after;
        }
        const float t = static_cast<float>(now - movedAt) / static_cast<float>(length);
        const float step = (after - before) * t;
        return before + step;
    }
    [[nodiscard]] float velocityNow() const
    {
        return moved(fromVelocity, velocity, pitchLength);
    }
    [[nodiscard]] float pitchNow() const
    {
        return moved(fromPitch, note + bends[lastChannel].semitonesAt(now), pitchLength);
    }
    [[nodiscard]] float controllerNow(std::size_t i) const
    {
        switch (rules.wheel)
        {
        case Wheel::latest:
            return latest[i].valueAt(now);
        case Wheel::highest:
        {
            float most = 0.0f;
            for (const auto& c : controllers)
            {
                most = std::max(most, c[i].valueAt(now));
            }
            return most;
        }
        case Wheel::lastNote:
            break;
        }
        const float value = controllers[lastChannel][i].valueAt(now);
        return controllerMoves[i] ? moved(heldControllers[i], value, controllerLength) : value;
    }

    // --- The sources -----------------------------------------------------------------------

    void gateTo(bool isOpen)
    {
        if (isOpen == open)
        {
            return;
        }
        open = isOpen;
        for (std::size_t e = 0; e < envelopes.size(); ++e)
        {
            if (live[static_cast<std::size_t>(envelopeSources[e])])
            {
                if (open)
                {
                    envelopes[e].gateOn();
                }
                else
                {
                    envelopes[e].gateOff();
                }
            }
        }
        for (std::size_t k = 0; k < 2 && open; ++k)
        {
            if (live[lfoIndex(k)] && !lfos[k].free)
            {
                copies[k].retrigger();
            }
        }
    }

    void updateRoutes()
    {
        if (fading)
        {
            ++fadeIndex;
            if (fadeIndex < fadeSegments)
            {
                return;
            }
            fading = false;
        }
        if (!changed)
        {
            return;
        }
        changed = false;
        const auto before = routes;
        routes = globalRoutes(slots, rules.lfoRoutes);
        if (evaluated && !mod::sameRoutes(before, routes))
        {
            fadeFrom = before;
            fading = true;
            fadeIndex = 0;
        }
        evaluated = true;
    }

    [[nodiscard]] bool wanted(mod::Source s) const
    {
        return routes.uses(s) || (fading && fadeFrom.uses(s));
    }

    void startAndStop()
    {
        for (std::size_t e = 0; e < envelopes.size(); ++e)
        {
            const auto s = envelopeSources[e];
            const auto i = static_cast<std::size_t>(s);
            auto& env = envelopes[e];
            const bool starts = wanted(s) && !live[i];
            if (starts)
            {
                env.reset();
            }
            if (starts || !same(settings[e], applied[e]))
            {
                env.setAttack(settings[e].attack);
                env.setDecay(settings[e].decay);
                env.setSustain(settings[e].sustain);
                env.setRelease(settings[e].release);
                applied[e] = settings[e];
            }
            if (starts && open)
            {
                env.gateOn();
            }
            live[i] = wanted(s);
        }
        for (std::size_t k = 0; k < 2; ++k)
        {
            const auto s = k == 0 ? mod::Source::lfo1 : mod::Source::lfo2;
            if (wanted(s) && !live[lfoIndex(k)] && !lfos[k].free)
            {
                copies[k].setWaveform(lfos[k].waveform);
                copies[k].restart();
                copyLast[k] = 0.0f;
            }
            live[lfoIndex(k)] = wanted(s);
        }
    }

    [[nodiscard]] static bool same(const mod::ModEnvelopeSettings& a, const mod::ModEnvelopeSettings& b)
    {
        const auto bits = [](float x)
        {
            return std::bit_cast<std::uint32_t>(x);
        };
        return bits(a.attack) == bits(b.attack) && bits(a.decay) == bits(b.decay) &&
               bits(a.sustain) == bits(b.sustain) && bits(a.release) == bits(b.release);
    }

    [[nodiscard]] mod::SourceValues valuesNow() const
    {
        mod::SourceValues v{};
        const auto at = [&](mod::Source s) -> float&
        {
            return v[static_cast<std::size_t>(s)];
        };
        at(mod::Source::velocity) = velocityNow();
        at(mod::Source::keytrack) = dsp::keytrackSource(pitchNow() + tune);
        for (std::size_t i = 0; i < 3; ++i)
        {
            at(controllerSources[i]) = controllerNow(i);
        }
        for (std::size_t e = 0; e < envelopes.size(); ++e)
        {
            const auto s = envelopeSources[e];
            at(s) = live[static_cast<std::size_t>(s)] ? envelopes[e].level() : 0.0f;
        }
        for (std::size_t k = 0; k < 2; ++k)
        {
            const float wave = lfos[k].free ? freeLast[k] : copyLast[k];
            const float g = std::clamp(gains[k].currentValue() + gainSums[k], 0.0f, 10.0f) / 10.0f;
            const float o = std::clamp(offsets[k].currentValue(), -10.0f, 10.0f) / 10.0f;
            v[lfoIndex(k)] = live[lfoIndex(k)] ? mod::lfoSourceValue(wave, g, o) : 0.0f;
        }
        return v;
    }

    double sampleRate = 48000.0;
    std::uint64_t now = 0;

    // The routes.
    mod::Slots slots{};
    mod::CompiledRoutes routes{};
    mod::CompiledRoutes fadeFrom{};
    std::size_t fadeIndex = 0;
    std::size_t fadeSegments = 15;

    // The sources. The envelopes: amp A and B, mod 1 and 2.
    std::array<mod::ModEnvelopeSettings, 4> settings{};
    std::array<mod::ModEnvelopeSettings, 4> applied{};
    std::array<dsp::Adsr, 4> envelopes{};
    std::array<mod::LfoSettings, 2> lfos{};
    std::array<dsp::Lfo, 2> freeLfos{dsp::Lfo{}, dsp::Lfo{}};
    std::array<dsp::Lfo, 2> copies{dsp::Lfo{}, dsp::Lfo{}};
    std::array<float, 2> freeLast{};
    std::array<float, 2> copyLast{};
    std::array<float, 2> gainSums{};
    std::array<dsp::LinearSmoother, 2> gains{};
    std::array<dsp::LinearSmoother, 2> offsets{};
    std::array<std::size_t, 2> syncValues{12, 12};
    dsp::HostTempo tempo;

    // The notes.
    int monoKey = -1;
    std::vector<MonoNote> stack;
    float portamento = 0.0f;
    float tune = 0.0f;
    std::array<dsp::PitchBend, channels> bends{};
    std::array<std::array<mod::ControllerRamp, 3>, channels> controllers = []
    {
        std::array<std::array<mod::ControllerRamp, 3>, channels> all{};
        for (auto& c : all)
        {
            c[2] = mod::ControllerRamp{mod::stepVelocityRampMilliseconds};
        }
        return all;
    }();
    std::array<mod::ControllerRamp, 3> latest{
        mod::ControllerRamp{},
        mod::ControllerRamp{},
        mod::ControllerRamp{mod::stepVelocityRampMilliseconds},
    };
    float note = 69.0f;
    float velocity = 1.0f;
    std::size_t lastChannel = 0;
    std::uint64_t movedAt = 0;
    std::uint64_t pitchLength = 0;
    std::uint64_t controllerLength = 0;
    float fromVelocity = 1.0f;
    float fromPitch = 69.0f;
    std::array<float, 3> heldControllers{};
    std::array<bool, 3> controllerMoves{};

    // Flags and bytes.
    bool changed = true;
    bool evaluated = false;
    bool fading = false;
    bool syncOn = false;
    bool open = false;
    bool mono = false;
    bool slide = false;
    bool anyNote = false;
    SourceRules rules;
    std::array<bool, mod::sourceCount> live{};
    Held sounding; ///< as the allocator gets them
    Held played;   ///< as the keys are
};

} // namespace anoesis::test::fx
