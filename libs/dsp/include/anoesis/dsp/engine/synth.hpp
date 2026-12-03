// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/math/pitch.hpp>
#include <anoesis/dsp/oscillators/min_blep.hpp>
#include <anoesis/dsp/output/main_volume.hpp>
#include <anoesis/dsp/output/output_guard.hpp>
#include <anoesis/dsp/output/peak_meter.hpp>
#include <anoesis/dsp/voice/part_solo.hpp>
#include <anoesis/dsp/voice/voice.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>
#include <anoesis/dsp/voice/voice_knobs.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

/// The engine (M1.8; docs/dsp/engine.md). Task 1, the frame (decided
/// 2026-12-03; docs/dsp/engine-events.md): the voices and their allocator,
/// the global ramps they read, Main Volume, the meter and the guard, driven
/// by one sorted list of events at samples, in library units.
namespace anoesis::dsp::engine
{

/// The engine's parameters, in library units (M1.9 maps host IDs and values
/// to them). `index` selects the part (0, 1) or the oscillator slot (0-3)
/// where a parameter has one; out of range, the last.
enum class Param : std::uint8_t
{
    // Global ramps every voice reads (VoiceKnobs), 10 ms.
    cutoff,           ///< part: Cutoff A/B, knob units 0-10
    resonance,        ///< part: Resonance A/B, knob units 0-10
    controlCutoff,    ///< the Filter Control's Cutoff, 0-10
    controlResonance, ///< the Filter Control's Resonance, 0-10
    mix,              ///< part: Mix A/B, internal units 0-15
    keytrack,         ///< the Keytrack knob, 0-10 (a value, no ramp)
    solo,             ///< Solo off (0) or on
    partSelect,       ///< Part select: the part in `index`
    // Setters on every voice, each behaving as its milestone decided.
    slotVolume,     ///< slot: linear gain
    slotPan,        ///< slot: -1 to 1
    slotDetune,     ///< slot: semitones
    slotVoices,     ///< slot: unison voices 0-8
    slotWaveform,   ///< slot: dsp::Waveform as a number
    slotOctave,     ///< slot: octaves
    slotNote,       ///< slot: semitones
    slotFine,       ///< slot: semitones
    slotPhase,      ///< slot: degrees
    slotRetrigger,  ///< slot: off (0) or on
    slotInvert,     ///< slot: off (0) or on
    slotStereo,     ///< slot: 0-1
    ampAttack,      ///< part: seconds
    ampDecay,       ///< part: seconds
    ampSustain,     ///< part: 0-1
    ampRelease,     ///< part: seconds
    filterInput,    ///< part: dsp::FilterInput as a number
    filterBypass,   ///< part: off (0) or on
    filterResponse, ///< part: dsp::FilterResponse as a number
    filterDrive,    ///< part: linear gain
    warmDrive,      ///< off (0) or on
    masterTune,     ///< A4 in Hz
    // The allocator's settings.
    portamento,     ///< seconds
    portamentoMode, ///< 0 Normal, 1 Slide
    bendRange,      ///< semitones
    // The output stage.
    mainVolume, ///< linear gain, ramped over 10 ms
    count,
};

/// Whether a parameter is read by the voices, and so splits their call at
/// its sample. Main Volume splits only the output stage.
[[nodiscard]] constexpr bool splitsVoices(Param p) noexcept
{
    return p != Param::mainVolume;
}

enum class EventKind : std::uint8_t
{
    note,      ///< a VoiceEvent for the allocator: a note, Polyphony, Mono Legato, the bend, the pedal
    parameter, ///< a Param at its sample
};

/// An event at a sample offset within the block it is passed with. A list
/// is sorted by offset; an offset at or past the block's end takes effect
/// after its last sample. `note.offset` is ignored: `offset` is the event's.
struct EngineEvent
{
    std::size_t offset = 0;
    EventKind kind = EventKind::note;
    VoiceEvent note{};
    Param param = Param::cutoff;
    std::uint8_t index = 0;
    float value = 0.0f;
};

/// The engine. Every event takes effect at its sample, and a parameter
/// splits only the stages that read it: a voice knob the voices' call, Main
/// Volume the output stage. At one sample, every parameter comes before
/// every note. The output doesn't depend on the host's blocks.
class Synth
{
public:
    using Voice = dsp::Voice<>;
    using Allocator = VoiceAllocator<Voice, 16>;
    static constexpr std::size_t partCount = 2;
    static constexpr std::size_t slotCount = 4;
    /// Notes per allocator call; a full buffer ends the call at the note
    /// that didn't fit, so none is ever dropped.
    static constexpr std::size_t noteCapacity = 256;
    /// The global knobs' ramps, s.
    static constexpr float rampSeconds = 0.01f;

    /// `table` must outlive the engine; `seed` seeds the voices.
    explicit Synth(const MinBlepTable& table, std::uint64_t seed = 1);

    /// Call before processing, and again for a new sample rate. Nothing
    /// allocates here or after: the voices were allocated at construction.
    void prepare(const ProcessSpec& spec) noexcept;
    /// Silence: every voice stopped, every ramp at its target, the clock,
    /// the meter and the guard at 0. The knobs are kept.
    void reset() noexcept;
    /// A parameter with no ramp, outside process() (a restored session).
    void setImmediately(Param p, float value, std::uint8_t index = 0) noexcept;
    /// One host block and its events, sorted by offset. The output is
    /// written, not added to. A block longer than prepare()'s is processed in
    /// chunks.
    void process(const AudioBlock& out, std::span<const EngineEvent> events) noexcept;

    /// The voices, to configure what no Param covers yet.
    [[nodiscard]] Allocator& voices() noexcept
    {
        return *allocator;
    }
    [[nodiscard]] const StereoPeakMeter& meter() const noexcept
    {
        return peakMeter;
    }
    /// Samples the guard has had to repair since reset(); 0 in every test.
    [[nodiscard]] std::size_t guardCount() const noexcept
    {
        return guard.count();
    }
    /// Samples rendered since reset().
    [[nodiscard]] std::uint64_t time() const noexcept
    {
        return clock;
    }

private:
    void set(Param p, float value, std::uint8_t index) noexcept;
    template <typename F>
    void forEachVoice(const F& f) noexcept
    {
        allocator->forEachVoice(f);
    }
    [[nodiscard]] std::array<LinearSmoother*, 8> ramps() noexcept;
    [[nodiscard]] VoiceKnobs knobs() const noexcept;
    void processChunk(const AudioBlock& out, std::span<const EngineEvent> events, std::size_t base) noexcept;
    void renderVoices(const AudioBlock& out, std::span<const EngineEvent> events, std::size_t base) noexcept;
    void renderOutput(const AudioBlock& out, std::span<const EngineEvent> events, std::size_t base) noexcept;
    void handOver(const AudioBlock& out, std::size_t from, std::size_t to) noexcept;
    void outputStage(const AudioBlock& piece) noexcept;

    std::unique_ptr<Allocator> allocator;
    std::array<LinearSmoother, partCount> cutoffs{};
    std::array<LinearSmoother, partCount> resonances{};
    LinearSmoother controlCutoff;
    LinearSmoother controlResonance;
    std::array<LinearSmoother, partCount> mixes{};
    float keytrack = 0.0f;
    PartSolo partSolo;
    bool soloOn = false;
    std::size_t selectedPart = 0;
    std::array<Tuning, slotCount> tunings{};
    MainVolume mainVolume;
    StereoPeakMeter peakMeter;
    OutputGuard guard;
    std::array<VoiceEvent, noteCapacity> notes{};
    std::size_t noteCount = 0;
    std::size_t maxBlock = 4096;
    std::uint64_t clock = 0;
};

} // namespace anoesis::dsp::engine
