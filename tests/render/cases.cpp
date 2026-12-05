// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "render_case.hpp"

#include <anoesis/dsp/control/lfo.hpp>
#include <anoesis/dsp/effects/distortion.hpp>
#include <anoesis/dsp/filters/ladder_filter.hpp>
#include <anoesis/dsp/modulation/registry.hpp>
#include <anoesis/dsp/oscillators/waveform.hpp>
#include <anoesis/dsp/sequencing/arp_modes.hpp>
#include <anoesis/dsp/voice/voice.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace anoesis::test::render
{

using lib::Param;
using Src = dsp::modulation::Source;
using Dst = dsp::modulation::Destination;

namespace
{

lib::EngineEvent midi(lib::MidiKind kind, std::uint8_t channel, int number, int value)
{
    lib::EngineEvent e{.kind = lib::EventKind::midi};
    e.midi = {.kind = kind, .channel = channel, .number = number, .value = value};
    return e;
}

template <typename E>
float as(E e)
{
    return static_cast<float>(static_cast<int>(e));
}

/// Builds a case's patch.
class Patch
{
public:
    explicit Patch(RenderCase& target) : c(&target) {}

    Patch& set(Param p, float value, std::uint8_t index = 0)
    {
        c->patch.push_back({.param = p, .index = index, .value = value});
        return *this;
    }
    /// Slot `s` (A1, A2, B1, B2): its waveform and unison voices (0: off).
    Patch& osc(std::uint8_t s, dsp::Waveform w, int voices, float volume = 1.0f)
    {
        return set(Param::slotWaveform, as(w), s)
            .set(Param::slotVoices, static_cast<float>(voices), s)
            .set(Param::slotVolume, volume, s);
    }
    Patch& amp(std::uint8_t part, float a, float d, float s, float r)
    {
        return set(Param::ampAttack, a, part)
            .set(Param::ampDecay, d, part)
            .set(Param::ampSustain, s, part)
            .set(Param::ampRelease, r, part);
    }
    Patch& modEnv(std::uint8_t e, float a, float d, float s, float r)
    {
        return set(Param::modAttack, a, e)
            .set(Param::modDecay, d, e)
            .set(Param::modSustain, s, e)
            .set(Param::modRelease, r, e);
    }
    Patch& filter(std::uint8_t part, dsp::FilterResponse response, float cutoff, float resonance, float drive = 1.0f)
    {
        return set(Param::filterResponse, as(response), part)
            .set(Param::cutoff, cutoff, part)
            .set(Param::resonance, resonance, part)
            .set(Param::filterDrive, drive, part);
    }
    /// Modulation slot `slot`: source to destination by `amount` (-10 to 10).
    Patch& route(std::uint8_t slot, Src s, Dst d, float amount)
    {
        return set(Param::routeSource, as(s), slot)
            .set(Param::routeDestination, as(d), slot)
            .set(Param::routeAmount, amount, slot);
    }
    Patch& lfo(std::uint8_t k, dsp::LfoWaveform w, float rate, float gain = 10.0f)
    {
        return set(Param::lfoWaveform, as(w), k).set(Param::lfoRate, rate, k).set(Param::lfoGain, gain, k);
    }

private:
    RenderCase* c; ///< never null
};

RenderCase make(std::string name, std::string about, double seconds)
{
    RenderCase c;
    c.name = std::move(name);
    c.about = std::move(about);
    c.seconds = seconds;
    return c;
}

/// A short, bright pluck through part A, for the effects' cases.
void pluck(RenderCase& c)
{
    Patch{c}
        .osc(0, dsp::Waveform::saw, 1)
        .osc(1, dsp::Waveform::pulse, 1, 0.5f)
        .set(Param::slotOctave, -1.0f, 1)
        .amp(0, 0.002f, 0.25f, 0.2f, 0.15f)
        .filter(0, dsp::FilterResponse::lp24, 6.5f, 2.0f);
}

/// A phrase that leaves room for tails: four notes and a chord.
std::vector<TimedEvent> phrase()
{
    return Script{}
        .note(0.0, 57, 0.12, 110)
        .note(0.25, 60, 0.12, 90)
        .note(0.5, 64, 0.12, 100)
        .note(0.75, 67, 0.12, 80)
        .note(1.0, 57, 0.5, 100)
        .note(1.0, 64, 0.5, 100)
        .note(1.0, 69, 0.5, 100)
        .done();
}

void addOscillatorCases(std::vector<RenderCase>& cases)
{
    {
        auto c = make("init", "the engine as constructed: a chord, then one note", 1.6);
        c.script = Script{}.note(0.0, 60, 0.8).note(0.0, 64, 0.8).note(0.0, 67, 0.8).note(1.0, 48, 0.4, 64).done();
        cases.push_back(std::move(c));
    }
    {
        auto c = make("waveforms", "the eight waveforms on A1, a note each, noise among them", 2.0);
        Patch{c}.osc(0, dsp::Waveform::saw, 1).amp(0, 0.002f, 0.0f, 1.0f, 0.02f).set(Param::filterBypass, 1.0f, 0);
        Script s;
        for (int w = 0; w < 8; ++w)
        {
            const double at = 0.25 * w;
            s.param(at, Param::slotWaveform, static_cast<float>(w), 0).note(at, 57 + (2 * w), 0.2);
        }
        c.script = s.done();
        Patch{c}.set(Param::mainVolume, 0.27f);
        cases.push_back(std::move(c));
    }
    {
        auto c = make("unison", "eight detuned voices spread wide, phase and invert, a dyad", 1.5);
        Patch{c}
            .osc(0, dsp::Waveform::saw, 8)
            .set(Param::slotDetune, 0.35f, 0)
            .set(Param::slotStereo, 1.0f, 0)
            .osc(1, dsp::Waveform::pulse, 4, 0.6f)
            .set(Param::slotDetune, 0.2f, 1)
            .set(Param::slotStereo, 0.5f, 1)
            .set(Param::slotPhase, 90.0f, 1)
            .set(Param::slotInvert, 1.0f, 1)
            .set(Param::slotRetrigger, 1.0f, 1)
            .amp(0, 0.01f, 0.2f, 0.7f, 0.2f)
            .filter(0, dsp::FilterResponse::lp12, 7.0f, 1.0f);
        c.script = Script{}.note(0.0, 52, 1.1, 100).note(0.3, 59, 0.8, 90).done();
        Patch{c}.set(Param::mainVolume, 0.14f);
        cases.push_back(std::move(c));
    }
    {
        auto c = make("tuning", "octave, note and fine on four slots, master tune, bend range, pitch bends", 1.6);
        Patch{c}
            .osc(0, dsp::Waveform::triangle, 1)
            .osc(1, dsp::Waveform::sine, 1)
            .set(Param::slotNote, 7.0f, 1)
            .osc(2, dsp::Waveform::saw, 1, 0.5f)
            .set(Param::slotOctave, 1.0f, 2)
            .set(Param::slotFine, -0.12f, 2)
            .osc(3, dsp::Waveform::qpulse, 1, 0.4f)
            .set(Param::slotOctave, -1.0f, 3)
            .set(Param::slotPan, -0.6f, 3)
            .set(Param::filterInput, as(dsp::FilterInput::own), 1)
            .amp(0, 0.005f, 0.0f, 1.0f, 0.1f)
            .amp(1, 0.005f, 0.0f, 1.0f, 0.1f)
            .set(Param::masterTune, 442.0f)
            .set(Param::bendRange, 7.0f);
        c.script = Script{}.note(0.0, 62, 1.4).bend(0.3, 16383).bend(0.6, 0).bend(0.9, 12000).bend(1.2, 8192).done();
        Patch{c}.set(Param::mainVolume, 0.38f);
        cases.push_back(std::move(c));
    }
    {
        auto c = make("drift", "oscillator drift at the plugin's default depth, 1.5 cents", 1.5);
        c.driftCents = 1.5f;
        Patch{c}.osc(0, dsp::Waveform::saw, 3).set(Param::slotDetune, 0.1f, 0).amp(0, 0.05f, 0.0f, 1.0f, 0.2f);
        c.script = Script{}.note(0.0, 45, 1.2).note(0.0, 52, 1.2).note(0.0, 57, 1.2).done();
        Patch{c}.set(Param::mainVolume, 0.08f);
        cases.push_back(std::move(c));
    }
}

void addFilterCases(std::vector<RenderCase>& cases)
{
    for (const double rate : {48000.0, 44100.0})
    {
        auto c =
            make(rate > 46000.0 ? "filter-sweep" : "filter-sweep-44k",
                 "a fast, deep sweep of a self-oscillating LP24 with drive (its overshoot moves with the rate)", 1.6);
        c.sampleRate = rate;
        Patch{c}
            .osc(0, dsp::Waveform::saw, 1)
            .amp(0, 0.002f, 0.0f, 1.0f, 0.2f)
            .filter(0, dsp::FilterResponse::lp24, 0.5f, 9.5f, 3.0f);
        c.script = Script{}
                       .note(0.0, 41, 1.3)
                       .sweep(0.05, 0.4, Param::cutoff, 0.5f, 10.0f, 80, 0)
                       .sweep(0.5, 0.15, Param::cutoff, 10.0f, 1.0f, 30, 0)
                       .sweep(0.7, 0.6, Param::controlCutoff, 5.0f, 8.0f, 60)
                       .done();
        Patch{c}.set(Param::mainVolume, 0.33f);
        cases.push_back(std::move(c));
    }
    {
        auto c = make("filter-responses", "the six responses, bypass, the inputs, Warm Drive, the Filter Control", 2.2);
        Patch{c}
            .osc(0, dsp::Waveform::saw, 1)
            .osc(2, dsp::Waveform::pulse, 1, 0.7f)
            .set(Param::filterInput, as(dsp::FilterInput::both), 0)
            .set(Param::filterInput, as(dsp::FilterInput::none), 1)
            .amp(0, 0.005f, 0.0f, 1.0f, 0.05f)
            .filter(0, dsp::FilterResponse::lp24, 5.0f, 6.0f, 2.0f)
            .set(Param::warmDrive, 1.0f)
            .set(Param::controlResonance, 2.0f)
            .set(Param::keytrack, 5.0f);
        Script s;
        for (int r = 0; r < 6; ++r)
        {
            const double at = 0.3 * r;
            s.param(at, Param::filterResponse, static_cast<float>(r), 0).note(at, 48 + (5 * r), 0.25);
        }
        s.param(1.8, Param::filterBypass, 1.0f, 0).note(1.8, 60, 0.15).param(2.0, Param::filterBypass, 0.0f, 0);
        s.param(2.0, Param::warmDrive, 0.0f).note(2.0, 60, 0.15);
        c.script = s.done();
        Patch{c}.set(Param::mainVolume, 0.036f);
        cases.push_back(std::move(c));
    }
}

void addControlCases(std::vector<RenderCase>& cases)
{
    {
        auto c = make("amp-envelopes", "both parts' ADSRs, staccato and legato notes, a release cut short", 2.0);
        Patch{c}
            .osc(0, dsp::Waveform::saw, 1)
            .osc(2, dsp::Waveform::triangle, 1)
            .set(Param::slotOctave, 1.0f, 2)
            .amp(0, 0.15f, 0.3f, 0.4f, 0.5f)
            .amp(1, 0.001f, 0.08f, 0.0f, 0.05f)
            .filter(0, dsp::FilterResponse::lp24, 6.0f, 1.0f);
        c.script = Script{}
                       .note(0.0, 55, 0.6)
                       .note(0.7, 59, 0.05)
                       .note(0.8, 62, 0.05)
                       .note(1.0, 60, 0.3)
                       .note(1.4, 64, 0.5)
                       .done();
        Patch{c}.set(Param::mainVolume, 0.77f);
        cases.push_back(std::move(c));
    }
    {
        auto c = make("mod-envelopes", "mod envelope 1 on the cutoff, 2 on A's pitch", 1.6);
        Patch{c}
            .osc(0, dsp::Waveform::saw, 2)
            .set(Param::slotDetune, 0.15f, 0)
            .amp(0, 0.002f, 0.0f, 1.0f, 0.2f)
            .filter(0, dsp::FilterResponse::lp24, 2.0f, 5.0f)
            .modEnv(0, 0.01f, 0.4f, 0.2f, 0.3f)
            .modEnv(1, 0.0f, 0.08f, 0.0f, 0.05f)
            .route(0, Src::modEnv1, Dst::cutoffAB, 7.0f)
            .route(1, Src::modEnv2, Dst::pitchA, 3.0f);
        c.script = Script{}.note(0.0, 45, 0.5).note(0.6, 48, 0.3).note(0.8, 52, 0.5).done();
        Patch{c}.set(Param::mainVolume, 0.19f);
        cases.push_back(std::move(c));
    }
    {
        auto c =
            make("lfos", "LFO 1 on pitch, LFO 2 sample-and-hold on the cutoff, synced, Gain and Offset moved", 2.0);
        c.bpm = 128.0;
        Patch{c}
            .osc(0, dsp::Waveform::pulse, 1)
            .amp(0, 0.01f, 0.0f, 1.0f, 0.2f)
            .filter(0, dsp::FilterResponse::lp24, 4.0f, 4.0f)
            .lfo(0, dsp::LfoWaveform::sine, 6.0f, 2.0f)
            .lfo(1, dsp::LfoWaveform::sampleHold, 6.5f)
            .set(Param::lfoSync, 1.0f)
            .set(Param::lfoSyncTime, 14.0f, 1)
            .set(Param::lfoFree, 1.0f, 1)
            .route(0, Src::lfo1, Dst::pitchAB, 1.0f)
            .route(1, Src::lfo2, Dst::cutoffA, 4.0f);
        c.script = Script{}
                       .note(0.0, 50, 1.8)
                       .note(0.4, 57, 1.2)
                       .param(0.9, Param::lfoGain, 4.0f, 1)
                       .param(1.2, Param::lfoOffset, -3.0f, 1)
                       .tempo(1.5, 90.0)
                       .done();
        Patch{c}.set(Param::mainVolume, 0.3f);
        cases.push_back(std::move(c));
    }
    {
        auto c = make("lfo-lorenz", "a fast Lorenz LFO on the cutoff and pan: chaotic in its rounding", 2.0);
        Patch{c}
            .osc(0, dsp::Waveform::saw, 1)
            .amp(0, 0.005f, 0.0f, 1.0f, 0.1f)
            .filter(0, dsp::FilterResponse::lp24, 4.5f, 5.0f)
            .lfo(0, dsp::LfoWaveform::lorenz, 8.0f)
            .route(0, Src::lfo1, Dst::cutoffA, 5.0f)
            .route(1, Src::lfo1, Dst::panA, 6.0f);
        c.script = Script{}.note(0.0, 43, 1.9).done();
        Patch{c}.set(Param::mainVolume, 0.38f);
        c.hashOnly = true; // a last-bit difference grows until no tolerance holds (decided 2026-12-05)
        cases.push_back(std::move(c));
    }
    {
        auto c = make("controllers", "the mod wheel, pressure, velocity and keytrack as sources, CC 121, CC 123", 2.0);
        Patch{c}
            .osc(0, dsp::Waveform::saw, 1)
            .osc(1, dsp::Waveform::sine, 1)
            .amp(0, 0.005f, 0.1f, 0.8f, 0.15f)
            .filter(0, dsp::FilterResponse::bp12, 3.0f, 2.0f)
            .route(0, Src::modWheel, Dst::cutoffA, 6.0f)
            .route(1, Src::aftertouch, Dst::volumeA, -5.0f)
            .route(2, Src::velocity, Dst::resonanceA, 2.0f)
            .route(3, Src::keytrack, Dst::panA, 3.0f);
        Script s;
        s.noteOn(0.0, 48, 40).noteOn(0.1, 60, 120).noteOn(0.2, 72, 90);
        for (int i = 0; i <= 16; ++i)
        {
            s.controller(0.3 + (0.04 * i), 1, i * 8);
            s.pressure(0.35 + (0.04 * i), 127 - (i * 8));
        }
        s.controller(1.2, 121, 0).controller(1.5, 123, 0).note(1.6, 55, 0.3, 127);
        c.script = s.done();
        Patch{c}.set(Param::mainVolume, 0.075f);
        cases.push_back(std::move(c));
    }
}

void addVoicingCases(std::vector<RenderCase>& cases)
{
    {
        auto c = make("mono-portamento", "Mono Legato with Normal and Slide portamento over a legato line", 2.2);
        Patch{c}
            .osc(0, dsp::Waveform::saw, 1)
            .osc(1, dsp::Waveform::pulse, 1, 0.5f)
            .set(Param::slotOctave, -1.0f, 1)
            .amp(0, 0.005f, 0.2f, 0.6f, 0.1f)
            .filter(0, dsp::FilterResponse::lp24, 4.0f, 3.0f)
            .set(Param::polyphony, 1.0f)
            .set(Param::monoLegato, 1.0f)
            .set(Param::portamento, 0.08f);
        c.script = Script{}
                       .noteOn(0.0, 36)
                       .noteOn(0.3, 43)
                       .noteOff(0.35, 36)
                       .noteOn(0.6, 48)
                       .noteOff(0.65, 43)
                       .noteOff(0.9, 48)
                       .param(1.0, Param::portamentoMode, 1.0f)
                       .noteOn(1.1, 40)
                       .noteOn(1.4, 47)
                       .noteOff(1.45, 40)
                       .noteOn(1.7, 52)
                       .noteOff(1.75, 47)
                       .noteOff(2.0, 52)
                       .done();
        Patch{c}.set(Param::mainVolume, 0.43f);
        cases.push_back(std::move(c));
    }
    {
        auto c = make("polyphony", "Polyphony 4 under eight overlapping notes: steals", 1.6);
        Patch{c}.osc(0, dsp::Waveform::trisaw, 1).amp(0, 0.01f, 0.3f, 0.5f, 0.4f).set(Param::polyphony, 4.0f);
        Script s;
        for (int i = 0; i < 8; ++i)
        {
            s.note(0.1 * i, 48 + (3 * i), 0.9, 60 + (8 * i));
        }
        c.script = s.done();
        Patch{c}.set(Param::mainVolume, 0.11f);
        cases.push_back(std::move(c));
    }
    {
        auto c =
            make("arpeggiator", "the arpeggiator: Up/Down over two octaves, gate, swing, steps on the cutoff", 2.5);
        c.bpm = 140.0;
        Patch{c}
            .osc(0, dsp::Waveform::hpulse, 1)
            .amp(0, 0.001f, 0.15f, 0.3f, 0.08f)
            .filter(0, dsp::FilterResponse::lp24, 5.0f, 3.0f)
            .set(Param::arpSwitch, 1.0f)
            .set(Param::arpMode, as(dsp::sequencing::ArpMode::upDown))
            .set(Param::arpOctave, 2.0f)
            .set(Param::arpGate, 0.6f)
            .set(Param::arpSwing, 40.0f)
            .route(0, Src::stepVelocity, Dst::cutoffA, 4.0f);
        for (std::uint8_t step = 0; step < 16; ++step)
        {
            Patch{c}
                .set(Param::stepVelocity, static_cast<float>(40 + ((step * 37) % 88)), step)
                .set(Param::stepTranspose, static_cast<float>((step % 4 == 3) ? 12 : 0), step);
        }
        c.script = Script{}.note(0.0, 57, 2.0).note(0.0, 60, 2.0).note(0.0, 64, 2.0).done();
        Patch{c}.set(Param::mainVolume, 0.5f);
        cases.push_back(std::move(c));
    }
}

void addEffectCases(std::vector<RenderCase>& cases)
{
    {
        auto c = make("fx-distortion", "the five distortion types, Amount modulated by LFO 1", 2.6);
        pluck(c);
        Patch{c}
            .set(Param::distortionOn, 1.0f)
            .set(Param::distortionAmount, 6.0f)
            .set(Param::distortionMix, 0.8f)
            .lfo(0, dsp::LfoWaveform::triangle, 5.0f)
            .route(0, Src::lfo1, Dst::distortionAmount, 3.0f);
        Script s;
        for (int t = 0; t < 5; ++t)
        {
            const double at = 0.5 * t;
            s.param(at, Param::distortionType, static_cast<float>(t)).note(at, 45 + (3 * t), 0.35);
        }
        c.script = s.done();
        Patch{c}.set(Param::mainVolume, 0.38f);
        cases.push_back(std::move(c));
    }
    {
        auto c = make("fx-phaser", "the phaser with feedback, its CenterFreq modulated by the mod wheel", 2.2);
        pluck(c);
        Patch{c}
            .set(Param::phaserOn, 1.0f)
            .set(Param::phaserCenter, 4.0f)
            .set(Param::phaserSpread, 6.0f)
            .set(Param::phaserOffset, 3.0f)
            .set(Param::phaserWidth, 0.8f)
            .set(Param::phaserFeedback, 0.6f)
            .set(Param::phaserLfoGain, 6.0f)
            .set(Param::phaserMix, 0.5f)
            .route(0, Src::modWheel, Dst::phaserFrequency, 5.0f);
        c.script = phrase();
        for (int i = 0; i <= 8; ++i)
        {
            auto more = Script{}.controller(1.0 + (0.08 * i), 1, i * 15).done();
            c.script.insert(c.script.end(), more.begin(), more.end());
        }
        Patch{c}.set(Param::mainVolume, 0.18f);
        cases.push_back(std::move(c));
    }
    {
        auto c = make("fx-chorus", "the chorus, dual, with feedback", 2.2);
        pluck(c);
        Patch{c}
            .set(Param::chorusOn, 1.0f)
            .set(Param::chorusDelay, 12.0f)
            .set(Param::chorusDepth, 0.6f)
            .set(Param::chorusRate, 0.8f)
            .set(Param::chorusFeedback, 0.4f)
            .set(Param::chorusDual, 1.0f)
            .set(Param::chorusWidth, 1.0f)
            .set(Param::chorusMix, 0.5f);
        c.script = phrase();
        Patch{c}.set(Param::mainVolume, 0.21f);
        cases.push_back(std::move(c));
    }
    {
        auto c = make("fx-eq", "the EQ: bass and treble boosts and a cut, then its two-pole mode", 2.2);
        pluck(c);
        Patch{c}
            .set(Param::eqOn, 1.0f)
            .set(Param::eqBass, 9.0f)
            .set(Param::eqBassFrequency, 180.0f)
            .set(Param::eqTreble, -8.0f)
            .set(Param::eqTrebleFrequency, 4000.0f);
        c.script = phrase();
        auto more = Script{}.param(0.6, Param::eqTwoPole, 1.0f).param(1.0, Param::eqTreble, 6.0f).done();
        c.script.insert(c.script.end(), more.begin(), more.end());
        Patch{c}.set(Param::mainVolume, 0.3f);
        cases.push_back(std::move(c));
    }
    {
        auto c = make("fx-reverb", "the reverb, a medium room", 3.0);
        pluck(c);
        Patch{c}
            .set(Param::reverbOn, 1.0f)
            .set(Param::reverbSize, 0.5f)
            .set(Param::reverbDamp, 0.4f)
            .set(Param::reverbPredelay, 20.0f)
            .set(Param::reverbWidth, 1.0f)
            .set(Param::reverbMix, 0.35f);
        c.script = phrase();
        Patch{c}.set(Param::mainVolume, 0.17f);
        cases.push_back(std::move(c));
    }
    {
        auto c = make("fx-delay", "the delay synced, ping-pong, with its filters and smear", 3.0);
        c.bpm = 125.0;
        pluck(c);
        Patch{c}
            .set(Param::delayOn, 1.0f)
            .set(Param::delaySync, 1.0f)
            .set(Param::delaySyncTime, 6.0f, 0)
            .set(Param::delaySyncTime, 8.0f, 1)
            .set(Param::delayFeedback, 0.55f)
            .set(Param::delayPingPong, 1.0f)
            .set(Param::delaySpread, 0.7f)
            .set(Param::delayWidth, 1.0f)
            .set(Param::delayLowCut, 0.2f)
            .set(Param::delayHighCut, 0.3f)
            .set(Param::delaySmear, 0.4f)
            .set(Param::delayMix, 0.4f);
        c.script = phrase();
        Patch{c}.set(Param::mainVolume, 0.14f);
        cases.push_back(std::move(c));
    }
    {
        auto c = make("fx-compressor", "the compressor pumping on a loud chord", 2.2);
        pluck(c);
        Patch{c}
            .set(Param::compressorOn, 1.0f)
            .set(Param::compressorThreshold, -24.0f)
            .set(Param::compressorRatio, 8.0f)
            .set(Param::compressorAttack, 0.005f)
            .set(Param::compressorRelease, 0.15f);
        c.script = phrase();
        Patch{c}.set(Param::mainVolume, 0.7f);
        cases.push_back(std::move(c));
    }
}

void addPatchCases(std::vector<RenderCase>& cases)
{
    {
        auto c =
            make("long-tail", "a large reverb into a long feedback delay, one short note, rendered into the tail", 8.0);
        pluck(c);
        Patch{c}
            .set(Param::reverbOn, 1.0f)
            .set(Param::reverbSize, 1.0f)
            .set(Param::reverbDamp, 0.2f)
            .set(Param::reverbMix, 0.5f)
            .set(Param::delayOn, 1.0f)
            .set(Param::delayTime, 0.37f, 0)
            .set(Param::delayTime, 0.41f, 1)
            .set(Param::delayFeedback, 0.85f)
            .set(Param::delayMix, 0.4f);
        c.script = Script{}.note(0.0, 64, 0.08, 120).done();
        Patch{c}.set(Param::mainVolume, 0.55f);
        cases.push_back(std::move(c));
    }
    {
        // Our own hoover: detuned pulses on both parts an octave apart, a falling
        // pitch envelope, portamento, chorus and some overdrive.
        auto c = make("hoover", "our own hoover: wide detuned pulses, a falling pitch envelope, glide, chorus", 2.4);
        Patch{c}
            .osc(0, dsp::Waveform::pulse, 8)
            .set(Param::slotDetune, 0.6f, 0)
            .set(Param::slotStereo, 1.0f, 0)
            .osc(1, dsp::Waveform::saw, 6, 0.7f)
            .set(Param::slotDetune, 0.45f, 1)
            .set(Param::slotOctave, -1.0f, 1)
            .osc(2, dsp::Waveform::pulse, 4, 0.5f)
            .set(Param::slotOctave, 1.0f, 2)
            .set(Param::slotDetune, 0.3f, 2)
            .amp(0, 0.03f, 0.5f, 0.8f, 0.4f)
            .amp(1, 0.03f, 0.5f, 0.8f, 0.4f)
            .filter(0, dsp::FilterResponse::lp12, 6.5f, 2.0f)
            .filter(1, dsp::FilterResponse::lp12, 6.5f, 2.0f)
            .modEnv(0, 0.0f, 0.35f, 0.0f, 0.3f)
            .route(0, Src::modEnv1, Dst::pitchAB, -2.5f)
            .set(Param::portamento, 0.12f)
            .set(Param::chorusOn, 1.0f)
            .set(Param::chorusDelay, 8.0f)
            .set(Param::chorusDepth, 0.5f)
            .set(Param::chorusRate, 0.5f)
            .set(Param::chorusMix, 0.4f)
            .set(Param::distortionOn, 1.0f)
            .set(Param::distortionAmount, 3.0f)
            .set(Param::distortionMix, 0.5f)
            .set(Param::mainVolume, 0.5f);
        c.script = Script{}.note(0.0, 50, 0.7).note(0.75, 55, 0.4).note(1.2, 53, 0.8).done();
        cases.push_back(std::move(c));
    }
    {
        // One key plays a chord: each slot transposed to a chord tone, both parts.
        auto c =
            make("stacked-chords", "our own stacked chords: one key, four transposed slots, reverb and delay", 3.0);
        Patch{c}
            .osc(0, dsp::Waveform::saw, 2)
            .osc(1, dsp::Waveform::saw, 2)
            .set(Param::slotNote, 3.0f, 1)
            .osc(2, dsp::Waveform::saw, 2)
            .set(Param::slotNote, 7.0f, 2)
            .osc(3, dsp::Waveform::saw, 2)
            .set(Param::slotNote, 10.0f, 3)
            .set(Param::slotDetune, 0.2f, 0)
            .set(Param::slotDetune, 0.2f, 1)
            .set(Param::slotDetune, 0.2f, 2)
            .set(Param::slotDetune, 0.2f, 3)
            .set(Param::filterInput, as(dsp::FilterInput::own), 1)
            .amp(0, 0.001f, 0.35f, 0.25f, 0.2f)
            .amp(1, 0.001f, 0.35f, 0.25f, 0.2f)
            .filter(0, dsp::FilterResponse::lp24, 5.5f, 2.0f)
            .filter(1, dsp::FilterResponse::lp24, 5.5f, 2.0f)
            .modEnv(0, 0.0f, 0.25f, 0.1f, 0.2f)
            .route(0, Src::modEnv1, Dst::cutoffAB, 3.0f)
            .set(Param::reverbOn, 1.0f)
            .set(Param::reverbSize, 0.35f)
            .set(Param::reverbMix, 0.25f)
            .set(Param::delayOn, 1.0f)
            .set(Param::delaySync, 1.0f)
            .set(Param::delayFeedback, 0.35f)
            .set(Param::delayMix, 0.2f)
            .set(Param::mainVolume, 0.5f);
        c.script = Script{}.note(0.0, 60, 0.2).note(0.375, 58, 0.2).note(0.75, 63, 0.2).note(1.125, 56, 0.4).done();
        cases.push_back(std::move(c));
    }
    for (const std::size_t factor : {std::size_t{2}, std::size_t{4}})
    {
        auto c = make(factor == 2 ? "oversampled-2x" : "oversampled-4x",
                      "a driven, resonant patch through the foldback distortion at the default real-time (2x) "
                      "and render (4x) factors",
                      1.2);
        c.oversampling = factor;
        Patch{c}
            .osc(0, dsp::Waveform::saw, 2)
            .set(Param::slotDetune, 0.2f, 0)
            .amp(0, 0.002f, 0.2f, 0.6f, 0.2f)
            .filter(0, dsp::FilterResponse::lp24, 7.0f, 6.0f, 8.0f)
            .set(Param::distortionOn, 1.0f)
            .set(Param::distortionType, as(dsp::effects::DistortionType::foldback))
            .set(Param::distortionAmount, 5.0f)
            .set(Param::distortionMix, 0.6f);
        c.script = Script{}.note(0.0, 64, 0.4).note(0.45, 76, 0.5).done();
        Patch{c}.set(Param::mainVolume, 0.38f);
        cases.push_back(std::move(c));
    }
}

} // namespace

Script& Script::note(double at, int key, double length, int velocity, std::uint8_t channel)
{
    return noteOn(at, key, velocity, channel).noteOff(at + length, key, channel);
}

Script& Script::noteOn(double at, int key, int velocity, std::uint8_t channel)
{
    events.push_back({.seconds = at, .event = midi(lib::MidiKind::noteOn, channel, key, velocity)});
    return *this;
}

Script& Script::noteOff(double at, int key, std::uint8_t channel)
{
    events.push_back({.seconds = at, .event = midi(lib::MidiKind::noteOff, channel, key, 0)});
    return *this;
}

Script& Script::controller(double at, int number, int value, std::uint8_t channel)
{
    events.push_back({.seconds = at, .event = midi(lib::MidiKind::controller, channel, number, value)});
    return *this;
}

Script& Script::bend(double at, int value, std::uint8_t channel)
{
    events.push_back({.seconds = at, .event = midi(lib::MidiKind::pitchBend, channel, 0, value)});
    return *this;
}

Script& Script::pressure(double at, int value, std::uint8_t channel)
{
    events.push_back({.seconds = at, .event = midi(lib::MidiKind::channelPressure, channel, 0, value)});
    return *this;
}

Script& Script::param(double at, lib::Param p, float value, std::uint8_t index)
{
    const lib::EngineEvent e{.kind = lib::EventKind::parameter, .param = p, .index = index, .value = value};
    events.push_back({.seconds = at, .event = e});
    return *this;
}

Script& Script::tempo(double at, double bpm)
{
    lib::EngineEvent e{.kind = lib::EventKind::tempo};
    e.bpm = bpm;
    events.push_back({.seconds = at, .event = e});
    return *this;
}

Script& Script::sweep(double at, double length, lib::Param p, float from, float to, std::size_t steps,
                      std::uint8_t index)
{
    for (std::size_t i = 0; i <= steps; ++i)
    {
        const double t = static_cast<double>(i) / static_cast<double>(std::max<std::size_t>(steps, 1));
        param(at + (t * length), p, from + (static_cast<float>(t) * (to - from)), index);
    }
    return *this;
}

std::vector<TimedEvent> Script::done() const
{
    return events;
}

std::vector<RenderCase> referenceCases()
{
    std::vector<RenderCase> cases;
    addOscillatorCases(cases);
    addFilterCases(cases);
    addControlCases(cases);
    addVoicingCases(cases);
    addEffectCases(cases);
    addPatchCases(cases);
    return cases;
}

const RenderCase* findCase(std::span<const RenderCase> cases, std::string_view name)
{
    const auto it = std::ranges::find(cases, name, &RenderCase::name);
    return it == cases.end() ? nullptr : &*it;
}

std::vector<lib::EngineEvent> eventsAt(const RenderCase& c, double rate)
{
    std::vector<lib::EngineEvent> events;
    events.reserve(c.script.size());
    for (const auto& t : c.script)
    {
        auto e = t.event;
        e.offset = static_cast<std::size_t>(std::llround(std::max(t.seconds, 0.0) * rate));
        events.push_back(e);
    }
    std::ranges::stable_sort(events, {}, &lib::EngineEvent::offset);
    return events;
}

} // namespace anoesis::test::render
