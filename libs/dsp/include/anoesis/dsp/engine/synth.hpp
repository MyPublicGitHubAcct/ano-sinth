// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis/dsp/control/host_tempo.hpp>
#include <anoesis/dsp/control/lfo.hpp>
#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/engine/effects_stage.hpp>
#include <anoesis/dsp/engine/engine_event.hpp>
#include <anoesis/dsp/engine/global_sources.hpp>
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
#include <anoesis/dsp/resampling/decimator.hpp>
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
#include <vector>

/// The engine (M1.8; docs/dsp/engine.md). Task 1, the frame (decided
/// 2026-12-03; docs/dsp/engine-events.md): the voices and their allocator,
/// the global ramps they read, Main Volume, the meter and the guard, driven
/// by one sorted list of events at samples, in library units. Task 2, MIDI
/// in (decided 2026-12-03; docs/dsp/engine-midi.md): parsed MIDI and the
/// tempo at samples, the arpeggiator's router, Polyphony, Mono Legato and
/// the arpeggiator's settings, and Step Velocity's ramp. Task 3, the
/// modulation state (decided 2026-12-04; docs/dsp/engine-modulation.md): the
/// routes, the mod envelopes' and LFOs' knobs, and each channel's mod wheel,
/// channel pressure and Step Velocity. Task 4, the master effects (decided
/// 2026-12-04; docs/dsp/engine-effects.md): the chain, the global
/// destinations and the at-rest check. Task 5, the oversampling options
/// (decided 2026-12-04; docs/dsp/engine-oversampling.md): everything before
/// Main Volume at N times the host's rate.
namespace anoesis::dsp::engine
{

/// The engine. Every event takes effect at its sample, and a parameter splits
/// only the stages that read it: a voice knob the voices' call, a master
/// effect's knob that effect, Main Volume the output stage. At one sample the
/// voice knobs come first, then the direct events in the list's order (a
/// VoiceEvent, Polyphony, Mono Legato, the bend, CC 121's centred bend), then
/// the router's (the keys' notes, the arpeggiator's). The router runs ahead of
/// the voices in pieces of at most routerPieceSamples, ending at each
/// arpeggiator setting, and splits nothing; at one sample its inputs are the
/// switches first, then the rest in the list's order. The mod wheel, channel
/// pressure and Step Velocity split the voices' call only while a voice may
/// read them, and the tempo only while an LFO is synced, with the voice knobs
/// at their sample. An empty block's MIDI and tempo take effect at the next
/// block's first sample. The output doesn't depend on the host's blocks.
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

    /// How many times the host's rate the voices and the master effects run at
    /// (the v3 oversampling options): 1, 2, 4, 8 or 16; anything else, the one
    /// below. Takes effect at the next prepare().
    void setOversampling(std::size_t factor) noexcept;
    /// The factor prepare() took.
    [[nodiscard]] std::size_t oversampling() const noexcept
    {
        return ratio;
    }

    /// Call before processing, and again for a new sample rate. Allocates the
    /// effects' buffers; nothing allocates after it.
    void prepare(const ProcessSpec& spec);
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
    /// The master effects, for their meters and their state.
    [[nodiscard]] const effects::MasterEffects& masterEffects() const noexcept
    {
        return effectsStage->effects();
    }
    /// Whether silence would go on for ever with no further event: no voice
    /// sounds, no note is to come (the arpeggiator plays held keys; an empty
    /// block's keys wait for the next), and no effect has anything left. Exact,
    /// so an echo that can't be heard still counts.
    [[nodiscard]] bool isAtRest() const noexcept;
    [[nodiscard]] const StereoPeakMeter& meter() const noexcept
    {
        return peakMeter;
    }
    /// Samples the guard has had to repair since reset(); 0 in every test.
    [[nodiscard]] std::size_t guardCount() const noexcept
    {
        return guard.count();
    }
    /// Samples rendered since reset(), oversampling() of them to a host sample.
    [[nodiscard]] std::uint64_t time() const noexcept
    {
        return clock;
    }
    /// A channel's Step Velocity, a ramp at time()'s samples.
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
    void updateReaders() noexcept;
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
    void decimate(const AudioBlock& high, const AudioBlock& out) noexcept;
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
    std::size_t maxBlock = 4096; ///< host samples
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
    /// The sources a voice's route or a global one reads, for the patch's version.
    std::array<bool, modulation::sourceCount> readers{};
    std::uint32_t readersVersion = 0;
    /// Until when a source no route reads may still be crossfaded off.
    std::array<std::uint64_t, modulation::sourceCount> heldUntil{};
    std::uint64_t fadeSamples = 1024;
    HostTempo hostTempo;
    bool lfoSync = false;
    std::array<std::size_t, modulation::lfoCount> lfoSyncTimes{defaultLfoSyncTime, defaultLfoSyncTime};
    double sampleRate = 48000.0;
    std::size_t stepValueCount = 0;
    std::size_t stepValueNext = 0;

    // Task 4.
    std::unique_ptr<GlobalSources> globals;
    std::unique_ptr<EffectsStage> effectsStage;
    std::vector<GlobalSums> globalSums; ///< the chunk's grid points'
    std::size_t globalSumCount = 0;

    // Task 5.
    std::size_t requestedRatio = 1;
    std::size_t ratio = 1;
    std::array<Decimator, 2> decimators{};
    std::vector<float> highSamples; ///< the chunk at `ratio` times the host's rate
    std::array<float*, 2> highChannels{};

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
