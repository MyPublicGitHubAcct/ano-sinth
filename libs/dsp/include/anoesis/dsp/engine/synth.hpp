// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/control/host_tempo.hpp>
#include <anoesis/dsp/control/lfo.hpp>
#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/math/pitch.hpp>
#include <anoesis/dsp/modulation/controller_ramp.hpp>
#include <anoesis/dsp/modulation/registry.hpp>
#include <anoesis/dsp/modulation/route_compiler.hpp>
#include <anoesis/dsp/modulation/routing.hpp>
#include <anoesis/dsp/modulation/source_context.hpp>
#include <anoesis/dsp/oscillators/min_blep.hpp>
#include <anoesis/dsp/output/main_volume.hpp>
#include <anoesis/dsp/output/output_guard.hpp>
#include <anoesis/dsp/output/peak_meter.hpp>
#include <anoesis/dsp/sequencing/arp_clock.hpp>
#include <anoesis/dsp/sequencing/arp_pattern.hpp>
#include <anoesis/dsp/sequencing/arp_router.hpp>
#include <anoesis/dsp/sequencing/arp_steps.hpp>
#include <anoesis/dsp/sequencing/arpeggiator.hpp>
#include <anoesis/dsp/voice/part_solo.hpp>
#include <anoesis/dsp/voice/voice.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>
#include <anoesis/dsp/voice/voice_knobs.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

/// The engine (M1.8; docs/dsp/engine.md). Task 1, the frame (decided
/// 2026-12-03; docs/dsp/engine-events.md): the voices and their allocator,
/// the global ramps they read, Main Volume, the meter and the guard, driven
/// by one sorted list of events at samples, in library units. Task 2, MIDI
/// in (decided 2026-12-03; docs/dsp/engine-midi.md): parsed MIDI and the
/// tempo at samples, the arpeggiator's router, Polyphony, Mono Legato and
/// the arpeggiator's settings, and Step Velocity's ramp. Task 3, the
/// modulation state (decided 2026-12-04; docs/dsp/engine-modulation.md): the
/// routes, the mod envelopes' and LFOs' knobs, and each channel's mod wheel,
/// channel pressure and Step Velocity.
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
    // Task 2. The allocator's settings: events among the notes at their
    // samples, after the voice knobs and before the arpeggiator's notes.
    polyphony,  ///< 0-16 notes
    monoLegato, ///< off (0) or on
    // The arpeggiator's. The switch is the router's input, before every key
    // at its sample; the settings end the router's pieces and nothing else.
    arpSwitch,           ///< off (0) or on
    arpMode,             ///< sequencing::ArpMode as a number
    arpOctave,           ///< 1-4
    arpWrap,             ///< 0-16
    arpGate,             ///< 0-1
    arpSwing,            ///< 0-200
    arpTime,             ///< Time with Sync on: an index into syncNoteValues
    arpTimeMilliseconds, ///< Time with Sync off, ms
    arpSync,             ///< Sync off (0) or on
    arpVelocity,         ///< sequencing::VelocityMode as a number
    stepVelocity,        ///< step `index`: 0-127
    stepTranspose,       ///< step `index`: semitones
    stepHold,            ///< step `index`: off (0) or on
    // Task 3: the modulation state. What the voices read, at their samples.
    modAttack,   ///< mod envelope `index` (0, 1): seconds
    modDecay,    ///< mod envelope: seconds
    modSustain,  ///< mod envelope: 0-1
    modRelease,  ///< mod envelope: seconds
    lfoWaveform, ///< LFO `index` (0, 1): dsp::LfoWaveform as a number
    lfoRate,     ///< LFO: knob units 0-10 (modulation::lfoRateHz())
    lfoGain,     ///< LFO: 0-10, ramped over 10 ms
    lfoOffset,   ///< LFO: -10 to 10, ramped over 10 ms
    lfoFree,     ///< LFO: off (0) or on
    lfoSyncTime, ///< LFO: its Rate with Sync on, an index into syncNoteValues
    lfoSync,     ///< Sync, for both LFOs: off (0) or on
    // Modulation slot `index` (0-15).
    routeSource,      ///< modulation::Source as a number
    routeDestination, ///< modulation::Destination as a number
    routeAmount,      ///< -10 to 10 knob units
    count,
};

/// Whether a parameter is read by the voices, and so splits their call at
/// its sample. Main Volume splits only the output stage; task 2's split
/// nothing (the arpeggiator's settings end the router's pieces).
[[nodiscard]] constexpr bool splitsVoices(Param p) noexcept
{
    return p < Param::mainVolume || (p >= Param::modAttack && p < Param::count);
}

/// The arpeggiator's settings (not its switch).
[[nodiscard]] constexpr bool isArpSetting(Param p) noexcept
{
    return p >= Param::arpMode && p <= Param::stepHold;
}

enum class EventKind : std::uint8_t
{
    note,      ///< a VoiceEvent straight to the allocator, as a direct event (task 1's)
    parameter, ///< a Param at its sample
    midi,      ///< a parsed MIDI message (task 2)
    tempo,     ///< the host's tempo from its sample, `bpm` (task 2)
};

/// A parsed MIDI message's kind (the plugin parses the bytes).
enum class MidiKind : std::uint8_t
{
    noteOn,          ///< number: the key; value: the velocity (0: a note-off)
    noteOff,         ///< number: the key
    controller,      ///< number: the CC; value: 0-127
    pitchBend,       ///< value: 0-16383
    channelPressure, ///< value: 0-127
    polyPressure,    ///< number: the key; value: 0-127 (ignored)
    programChange,   ///< number: the program (M1.10's)
};

/// A parsed MIDI message. The engine reads the notes, CC 64 (the pedal),
/// CC 1 (the mod wheel), channel pressure, CC 120 and 123 (All Sound Off and
/// All Notes Off: every note released, the pedal's state kept), CC 121 (Reset
/// All Controllers: the bend centred, the pedal up, the wheel and pressure at
/// 0) and the bend. Every other CC is the parameter layer's (M1.9). Every
/// channel is played; a note is its channel and key, and everything above is
/// its channel's.
struct MidiMessage
{
    MidiKind kind = MidiKind::noteOn;
    std::uint8_t channel = 0; ///< 0-15
    int number = 60;
    int value = 100;
};

/// An event at a sample offset within the block it is passed with. A list
/// is sorted by offset. An offset at or past the block's end takes effect
/// after its last sample; notes, the pedal, the bend, the arpeggiator's tempo
/// and task 2's parameters at its last sample. `note.offset` is ignored:
/// `offset` is the event's.
struct EngineEvent
{
    std::size_t offset = 0;
    EventKind kind = EventKind::note;
    VoiceEvent note{};
    Param param = Param::cutoff;
    std::uint8_t index = 0;
    float value = 0.0f;
    MidiMessage midi{};
    double bpm = 120.0;
};

/// The engine. Every event takes effect at its sample, and a parameter
/// splits only the stages that read it: a voice knob the voices' call, Main
/// Volume the output stage. At one sample the voice knobs come first, then
/// the direct events in the list's order (a VoiceEvent, Polyphony, Mono
/// Legato, the bend, CC 121's centred bend), then the router's (the keys'
/// notes, the arpeggiator's). The router runs ahead of the voices in pieces
/// of at most routerPieceSamples, ending at each arpeggiator setting, and
/// splits nothing; at one sample its inputs are the switches first, then the
/// rest in the list's order. The mod wheel, channel pressure and Step
/// Velocity split the voices' call only while a voice may read them, and the
/// tempo only while an LFO is synced, with the voice knobs at their sample. An empty block's MIDI and tempo take effect
/// at the next block's first sample. The output doesn't depend on the host's blocks.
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
    /// MIDI's channels: a router (an arpeggiator) and a Step Velocity per channel.
    static constexpr std::size_t channelCount = Allocator::channelCount;
    /// The router's pieces, and its room (decided in M1.6 task 5).
    static constexpr std::size_t routerPieceSamples = sequencing::ArpRouter::pieceSamples;
    /// Router inputs per piece (a piece ends early where more would come),
    /// tempo values per piece, and an empty block's inputs carried.
    static constexpr std::size_t routerInputRoom = 2048;
    static constexpr std::size_t routerTempoRoom = 256;
    static constexpr std::size_t carriedRoom = 512;
    /// Step Velocity's values waiting for their samples, from one piece.
    static constexpr std::size_t stepValueRoom = 1024;

    /// `table` must outlive the engine; `seed` seeds the voices and, mixed
    /// with one past the last voice's index plus the channel, each channel's
    /// arpeggiator.
    explicit Synth(const MinBlepTable& table, std::uint64_t seed = 1);

    /// The arpeggiator's settings, and its switch at prepare() and reset()
    /// (`steps.enabled`). Outside process(), as setImmediately().
    void configureArp(const sequencing::PatternSettings& pattern, const sequencing::ArpSteps& steps,
                      const sequencing::ArpClockSettings& clock) noexcept;

    /// Call before processing, and again for a new sample rate. Nothing
    /// allocates here or after: the voices were allocated at construction.
    void prepare(const ProcessSpec& spec) noexcept;
    /// Silence: every voice stopped, every ramp at its target, the clock,
    /// the meter and the guard at 0. The knobs are kept.
    void reset() noexcept;
    /// A parameter with no ramp, outside process() (a restored session). The
    /// arpeggiator's switch takes effect at the next prepare() or reset().
    void setImmediately(Param p, float value, std::uint8_t index = 0) noexcept;
    /// Every modulation slot at once, outside process() (a restored session; in
    /// it, a preset's slots are its Params at one sample).
    void setPatch(const modulation::Slots& slots) noexcept;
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
    /// A channel's Step Velocity, a ramp at absolute samples.
    [[nodiscard]] const modulation::ControllerRamp& stepVelocity(int channel = 0) const noexcept
    {
        return state->controllers[channelIndex(channel)].stepVelocity;
    }
    /// A channel's router, its arpeggiator.
    [[nodiscard]] const sequencing::ArpRouter& router(int channel = 0) const noexcept
    {
        return *arpRouters[channelIndex(channel)];
    }
    /// Router events, Step Velocity values and router inputs that didn't fit
    /// since reset(); 0 in every test.
    [[nodiscard]] std::size_t dropped() const noexcept
    {
        return droppedCount;
    }

private:
    static constexpr std::size_t defaultLfoSyncTime = 12;

    /// The router's buffers, allocated with the engine.
    struct RouterScratch
    {
        std::array<sequencing::RouterEvent, routerInputRoom> inputs{};
        std::array<sequencing::ArpTempo, routerTempoRoom> tempo{};
        std::array<VoiceEvent, sequencing::ArpRouter::pieceEvents> out{};
        std::array<sequencing::StepVelocityEvent, sequencing::ArpRouter::pieceEvents> values{};
        std::array<sequencing::RouterEvent, carriedRoom> carried{};
        std::array<sequencing::RouterEvent, routerInputRoom> channelInputs{}; ///< one router's
        std::array<VoiceEvent, sequencing::ArpRouter::pieceEvents> merged{};  ///< the routers' merged
    };

    /// A Step Velocity value at its sample in the chunk.
    struct StepValue
    {
        std::size_t at = 0;
        std::size_t order = 0; ///< among the piece's values
        std::size_t channel = 0;
        float value = 0.0f;
    };

    /// What the voices read of the modulation state, allocated with the
    /// engine: the voices' knobs point into it.
    struct ModulationState
    {
        modulation::Patch patch;
        modulation::SourceContext context;
        std::array<modulation::ChannelControllers, channelCount> controllers{};
        std::array<Lfo, modulation::lfoCount> freeLfos{Lfo{}, Lfo{}};
        std::array<LinearSmoother, modulation::lfoCount> gains{};
        std::array<LinearSmoother, modulation::lfoCount> offsets{};
        std::array<StepValue, stepValueRoom> stepValues{};
    };

    [[nodiscard]] static std::size_t channelIndex(int channel) noexcept
    {
        return static_cast<std::size_t>(std::clamp(channel, 0, static_cast<int>(channelCount) - 1));
    }

    void set(Param p, float value, std::uint8_t index) noexcept;
    void applyArp(Param p, float value, std::uint8_t index) noexcept;
    // The modulation state.
    void setModulation(Param p, float value, std::uint8_t index) noexcept;
    void setRoute(Param p, float value, std::uint8_t index) noexcept;
    void restartModulation() noexcept;
    void updateSync() noexcept;
    [[nodiscard]] bool mayRead(modulation::Source source) noexcept;
    [[nodiscard]] bool splitsNow(const EngineEvent& e) noexcept;
    void applyController(const EngineEvent& e, std::uint64_t at) noexcept;
    void addStepValues(std::size_t channel, std::size_t from, std::size_t count, bool read) noexcept;
    void applyStepValuesAt(std::size_t at) noexcept;
    [[nodiscard]] std::size_t nextStepValue() const noexcept;
    [[nodiscard]] std::size_t nextRouteChange() noexcept;
    // One chunk's stream of notes: the list's direct events merged with the
    // router's, which runs ahead in pieces.
    void beginStream(std::span<const EngineEvent> events, std::size_t base, std::size_t n) noexcept;
    [[nodiscard]] std::size_t sampleIn(const EngineEvent& e) const noexcept;
    [[nodiscard]] std::size_t nextKnobSample() noexcept;
    [[nodiscard]] std::size_t nextDirect() noexcept;
    [[nodiscard]] std::size_t nextRoutedSample() noexcept;
    [[nodiscard]] std::size_t nextNoteSample() noexcept;
    void pushNextNote(std::size_t offset) noexcept;
    void pushNotesAt(const AudioBlock& out, std::size_t at) noexcept;
    void runPiece() noexcept;
    void mergeRouted(const std::array<std::size_t, channelCount + 1>& runs) noexcept;
    [[nodiscard]] std::size_t gatherInputs(std::size_t from, std::size_t to, std::size_t& inputCount,
                                           std::size_t& tempoCount) noexcept;
    void carryEmptyBlock() noexcept;
    template <typename F>
    void forEachVoice(const F& f) noexcept
    {
        allocator->forEachVoice(f);
    }
    [[nodiscard]] std::array<LinearSmoother*, 12> ramps() noexcept;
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

    // Task 2.
    std::array<std::unique_ptr<sequencing::ArpRouter>, channelCount> arpRouters;
    std::unique_ptr<RouterScratch> scratch;
    sequencing::PatternSettings pattern;
    sequencing::ArpSteps steps;
    sequencing::ArpClockSettings clockSettings;
    std::size_t carriedCount = 0;
    double pendingTempo = 120.0;
    bool hasPendingTempo = false;
    std::size_t droppedCount = 0;

    // Task 3.
    std::unique_ptr<ModulationState> state;
    modulation::RouteCompiler routes{modulation::Scope::voice};
    /// Until when a voice may still crossfade off a source no route reads.
    std::array<std::uint64_t, modulation::sourceCount> heldUntil{};
    std::uint64_t fadeSamples = 1024;
    HostTempo hostTempo;
    bool lfoSync = false;
    std::array<std::size_t, modulation::lfoCount> lfoSyncTimes{defaultLfoSyncTime, defaultLfoSyncTime};
    double sampleRate = 48000.0;
    std::size_t stepValueCount = 0;
    std::size_t stepValueNext = 0;

    // The stream over one chunk.
    std::span<const EngineEvent> stream;
    std::size_t streamBase = 0;
    std::size_t streamLength = 0;
    std::uint64_t streamTime = 0;
    std::size_t knobCursor = 0;
    std::size_t routeCursor = 0;  ///< the next change of a route
    std::size_t noteCursor = 0;   ///< task 1's VoiceEvents
    std::size_t directCursor = 0; ///< task 2's direct events
    std::size_t inputCursor = 0;
    std::size_t arpCursor = 0;
    std::size_t pieceFrom = 0;
    std::size_t pieceTo = 0;
    std::span<const VoiceEvent> routed; ///< the current piece's, from every router
    std::size_t routedNext = 0;
};

} // namespace anoesis::dsp::engine
