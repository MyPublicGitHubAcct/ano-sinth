// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The host bridge's candidates (M1.9 task 3, stage 1;
// docs/interop/host-bridge.md): how the host's automation points, its tempo
// and its transport reach the engine, on task 2's plugin (its table, its
// outputs, its feed). A host model sends automation as the VST3 spec defines
// its parameter queues, reports the tempo and the transport once per block
// through an AudioPlayHead, and stands in for whatever passes each point on
// (automationPoint()): in round 1 a patch to JUCE's wrappers
// (juce-sample-accurate.patch), in round 2 shims in front of JUCE's
// unchanged wrappers (host-bridge.md, round 2). Round 2 adds blockRamp, which needs
// nothing from the host, and the transport's rules.

#pragma once

#include "engine_feed.hpp"
#include "engine_outputs.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"

#include <anoesis/dsp/engine/synth.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace anoesis::test::bridge
{

namespace lib = anoesis::dsp::engine;

inline constexpr double rate = 48000.0;

// ---------------------------------------------------------------------------
// The candidates.

/// How the host's automation reaches the engine.
enum class Delivery : std::uint8_t
{
    /// JUCE 9.0.5's wrappers as they are: each parameter's last point, set
    /// before the block, sent at offset 0.
    blockStart,
    /// Every point at its offset, as a step: AU's immediate events and
    /// AUv3's parameter events; VST3's points without the lines between them.
    points,
    /// VST3's sections: the line from each point to the next, sent at each
    /// point and at every `rampGrid`-th absolute sample along a slope (AU's
    /// and AUv3's ramp events the same).
    ramps,
    /// JUCE 9.0.5's wrappers as they are, with no points: a continuous row's
    /// change is the line from its last value to its new one across the block
    /// (a VST3 slope's own point is the block's last sample), at every
    /// `rampGrid`-th absolute sample and the block's last; stepped rows,
    /// switches and menus at the block's start.
    blockRamp,
};

/// How the host's tempo reaches the engine (AudioPlayHead, once a block).
enum class Tempo : std::uint8_t
{
    none,       ///< not read: today's plugin (the engine stays at 120 BPM)
    everyBlock, ///< a tempo event at offset 0 of every block that reports one
    onChange,   ///< only when the reported tempo differs from the last sent
};

/// What the plugin does at a transport event.
enum class Action : std::uint8_t
{
    nothing,      ///< nothing (the LFOs and the arpeggiator never read the position: M1.2, M1.6)
    releaseNotes, ///< All Notes Off (CC 123) on every channel: held notes release, tails ring
    reset,        ///< Synth::reset() before the block: everything stops at once
    crossfade,    ///< reset, with what was sounding faded out over `fadeSamples`
};

/// The transport's rules: what a start (stopped to playing), a stop, a loop
/// (a jump while playing to the loop's start, the host looping) and a locate
/// (any other jump while playing) do.
struct Transport
{
    Action start = Action::nothing;
    Action stop = Action::nothing;
    Action loop = Action::nothing;
    Action locate = Action::nothing;
    int fadeSamples = 144; ///< 3 ms at 48 kHz
};

/// Round 1's three candidates as rules.
[[nodiscard]] constexpr Transport ignoreTransport() noexcept
{
    return {};
}
[[nodiscard]] constexpr Transport notesOffAtStop() noexcept
{
    return {.stop = Action::releaseNotes};
}
[[nodiscard]] constexpr Transport resetAtJump() noexcept
{
    return {.start = Action::reset, .loop = Action::reset, .locate = Action::reset};
}

/// What AudioProcessor::reset() does (VST3's setProcessing(false), AU's
/// Reset).
enum class HostReset : std::uint8_t
{
    ignore,   ///< nothing: today's plugin doesn't override it
    deferred, ///< flags a reset the next block makes before it renders
};

struct Settings
{
    Delivery delivery = Delivery::ramps;
    int rampGrid = 32;
    Tempo tempo = Tempo::onChange;
    Transport transport;
    HostReset hostReset = HostReset::deferred;
    /// Points a block can hold (the rest are dropped and counted).
    std::size_t pointCapacity = 8192;
};

// ---------------------------------------------------------------------------
// The host model.

/// An automation lane's breakpoint: a normalised value at a sample.
struct Breakpoint
{
    int sample = 0;
    float value = 0.0f;
};

/// An automation lane: a piecewise-linear curve through its breakpoints
/// (samples strictly increasing), `start` before the first.
struct Lane
{
    std::size_t row = 0;
    float start = 0.0f;
    std::vector<Breakpoint> points;
};

/// The curve's value at a sample.
[[nodiscard]] float laneValue(const Lane& lane, int sample);
/// A jump to `to` at `sample`: as the VST3 spec sends one, two breakpoints,
/// the old value at sample - 1 and the new one at sample.
void addJump(Lane& lane, int sample, float to);

/// One automation point as a patched wrapper passes it on: from `offset`
/// within the block, the row holds `value`, reached linearly over the `ramp`
/// samples before it (0: a step).
struct Point
{
    std::size_t row = 0;
    int offset = 0;
    float value = 0.0f;
    int ramp = 0;
};

/// The lane's queue for the block [start, start + n), as the VST3 spec
/// defines it: every breakpoint inside the block, then a point at the
/// block's last sample while the curve slopes there; each point a line from
/// the one before (from -1, the last value, for the first).
void queuePoints(const Lane& lane, int start, int n, std::vector<Point>& out);

/// The host's tempo: linear between its points, constant outside them;
/// `reported` false for a host that reports none (the standalone build).
struct TempoMap
{
    struct Node
    {
        int sample = 0;
        double bpm = 120.0;
    };
    std::vector<Node> nodes{Node{}};
    bool reported = true;
    /// A report that is no tempo (0, NaN), from this sample on; -1 never.
    int invalidFrom = -1;
};
[[nodiscard]] double bpmAt(const TempoMap& tempo, int sample);

/// A change of the transport at a render sample: it plays or stops, and the
/// song position moves to `position` (a locate or a loop when it doesn't
/// follow on). The host ends a block at each change.
struct TransportChange
{
    int sample = 0;
    bool playing = true;
    std::int64_t position = 0;
};

/// The host's loop (cycle), in song samples: reported as looping, with its
/// points in quarter notes, while it is on.
struct LoopRange
{
    std::int64_t start = 0;
    std::int64_t end = 0;
};

/// What the host plays: MIDI, automation lanes, the tempo and the transport.
struct Session
{
    int length = 48000;
    juce::MidiBuffer midi;
    std::vector<Lane> lanes;
    TempoMap tempo;
    std::vector<TransportChange> transport{TransportChange{}};
    std::optional<LoopRange> loop;
    /// Host values set before the first block (the patch), by row.
    std::vector<std::pair<std::size_t, float>> setup;
    /// Samples where the host calls reset() before the block (VST3's
    /// setProcessing(false) and true again); the host ends a block at each.
    std::vector<int> hostResets;
};

/// The row with this ID (fails the test if there is none).
[[nodiscard]] std::size_t row(std::string_view id);

// ---------------------------------------------------------------------------
// The processor.

/// Task 2's plugin with the bridge's candidates: the table bound by
/// interop::ParameterBinding, its outputs sent through EngineOutputs and
/// EngineFeed, and the patched wrappers' points (automationPoint()).
class BridgeProcessor final : public juce::AudioProcessor
{
public:
    BridgeProcessor();
    explicit BridgeProcessor(Settings settings, std::uint64_t seed = 1);
    ~BridgeProcessor() override;
    BridgeProcessor(const BridgeProcessor&) = delete;
    BridgeProcessor& operator=(const BridgeProcessor&) = delete;
    BridgeProcessor(BridgeProcessor&&) = delete;
    BridgeProcessor& operator=(BridgeProcessor&&) = delete;

    void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override {}
    void reset() override;
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;
    using juce::AudioProcessor::processBlock;

    /// What a patched wrapper calls before the block, for each point.
    void automationPoint(int parameterIndex, int sampleOffset, float value, int rampSamples);

    [[nodiscard]] interop::Parameter& parameter(std::size_t r) const noexcept
    {
        return binding.parameter(r);
    }
    [[nodiscard]] const Settings& settings() const noexcept
    {
        return config;
    }
    /// Parameter and tempo events sent to the engine in the last block.
    [[nodiscard]] std::size_t parameterEvents() const noexcept
    {
        return parameterCount;
    }
    [[nodiscard]] std::size_t tempoEvents() const noexcept
    {
        return tempoCount;
    }
    /// Tempo events sent since construction.
    [[nodiscard]] std::size_t allTempoEvents() const noexcept
    {
        return tempoTotal;
    }
    /// Points dropped since construction (a block with more than the capacity).
    [[nodiscard]] std::size_t droppedPoints() const noexcept
    {
        return dropped;
    }
    /// Engine resets since construction (the transport's and the host's).
    [[nodiscard]] std::size_t resets() const noexcept
    {
        return resetCount;
    }
    /// Transport events seen since construction.
    struct Seen
    {
        std::size_t starts = 0;
        std::size_t stops = 0;
        std::size_t loops = 0;
        std::size_t locates = 0;
    };
    [[nodiscard]] const Seen& seen() const noexcept
    {
        return events;
    }
    [[nodiscard]] const lib::Synth& engine() const noexcept
    {
        return *synth;
    }

    const juce::String getName() const override
    {
        return "BridgeProcessor";
    }
    bool acceptsMidi() const override
    {
        return true;
    }
    bool producesMidi() const override
    {
        return false;
    }
    double getTailLengthSeconds() const override
    {
        return 0.0;
    }
    bool hasEditor() const override
    {
        return false;
    }
    int getNumPrograms() override
    {
        return 1;
    }
    int getCurrentProgram() override
    {
        return 0;
    }
    void setCurrentProgram(int /*index*/) override {}
    const juce::String getProgramName(int /*index*/) override
    {
        return {};
    }
    void changeProgramName(int /*index*/, const juce::String& /*newName*/) override {}
    void getStateInformation(juce::MemoryBlock& /*destData*/) override {}
    void setStateInformation(const void* /*data*/, int /*sizeInBytes*/) override {}

private:
    juce::AudioProcessorEditor* createEditor() override
    {
        return nullptr;
    }

    void resetEngine() noexcept;
    void act(Action a);
    void readHost(std::size_t n);
    void sendTimeline(const juce::MidiBuffer& midi, std::size_t n);
    void addMidi(const juce::MidiMessage& m, std::size_t at);
    void receive(std::size_t r, float value);

    Settings config;
    std::unique_ptr<lib::Synth> synth;
    interop::ParameterBinding binding;
    brutalis::EngineOutputs outputs;
    brutalis::EngineFeed feed;
    std::vector<float> normalised;     ///< each row's host value as last sent
    std::vector<std::uint8_t> pointed; ///< rows with points this block
    std::vector<Point> points;         ///< this block's, as the wrapper gave them
    struct Timed
    {
        int offset = 0;
        std::uint32_t order = 0;
        std::uint32_t row = 0;
        float value = 0.0f;
    };
    std::vector<Timed> timeline; ///< the points and their ramps, in time
    std::atomic<bool> resetPending{false};
    double lastBpm = 0.0;
    bool hasLastBpm = false;
    bool wasPlaying = false;
    std::optional<std::int64_t> expectedTime;
    std::uint64_t clock = 0; ///< host samples since prepare
    std::size_t parameterCount = 0;
    std::size_t tempoCount = 0;
    std::size_t tempoTotal = 0;
    std::size_t dropped = 0;
    std::size_t resetCount = 0;
    Seen events;
    std::vector<float> fadeLeft;  ///< what was sounding at a crossfade, rendered ahead
    std::vector<float> fadeRight; ///<
    std::size_t fadeAt = 0;       ///< the next fade sample to mix; fadeLeft.size(): none
};

// ---------------------------------------------------------------------------
// Rendering.

/// The session through a processor at a host block: each block's points
/// queued per lane, each parameter set to its last point (as JUCE's wrappers
/// do) and, for the patched candidates, every point passed on; the play head
/// reporting the tempo at the block's start and the transport. Interleaved.
[[nodiscard]] std::vector<float> render(BridgeProcessor& p, const Session& s, int block);
/// The same through the plugin as built (stage 2): every point passed on as
/// its shims do, or none (`points` false: a format without them, JUCE's
/// delivery alone).
[[nodiscard]] std::vector<float> render(brutalis::PluginProcessor& p, const Session& s, int block, bool points = true);

/// The reference: the Synth alone, every lane's value at every sample where
/// an output changes as an event at that sample, the tempo at every sample
/// where it changes, the MIDI at its samples. Interleaved.
[[nodiscard]] std::vector<float> renderExact(const Session& s);

/// RMS of a - reference over RMS of the reference, in dB (-inf: identical).
[[nodiscard]] double differenceDb(const std::vector<float>& a, const std::vector<float>& reference);

// ---------------------------------------------------------------------------
// Sessions.

/// A chord held over most of the render, on the init patch.
[[nodiscard]] Session heldChord(int length = 48000);
/// heldChord with sparse automation: 40 jumps over ten rows (knobs, a menu,
/// a switch), at random samples, Resonance below self-oscillation.
[[nodiscard]] Session sparseSession(std::uint32_t seed = 1);
/// heldChord with dense automation: Cutoff A as a 3 Hz sine drawn as lines
/// between breakpoints every 256 samples, Main Volume as a 1/32 gate at
/// 128 BPM (a jump every 2812 samples), and Osc A1 Pan as one ramp across
/// the render.
[[nodiscard]] Session denseSession();

} // namespace anoesis::test::bridge
