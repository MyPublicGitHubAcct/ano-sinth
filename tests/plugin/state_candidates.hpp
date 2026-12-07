// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The state outside presets' candidates (M1.9 task 4, stage 1;
// docs/interop/session-state.md): on task 3's plugin's pieces (its table, its
// outputs, its feed, the binding), a processor that adds
// - interface state (Solo, Part select, the arpeggiator's step page) and the
//   preset's menus as cells: an atomic value each and a dirty bit, set on
//   any thread, drained by the audio thread into events at offset 0;
// - the global settings (master tuning, drift, the two oversampling
//   factors) in a per-user file, either global and live (Sylenth1's model)
//   or owned by each session with the file as the default for new ones;
// - a new oversampling factor or a restored seed applied by rebuilding the
//   engine while JUCE's suspendProcessing() holds the audio off, or at the
//   next prepareToPlay();
// - the readouts (the meter per channel, the Voices readout) published at
//   each block's end as separate atomics or under a sequence lock;
// - the session state (getStateInformation()) in four encodings.
// The host bridge (points, tempo, transport) is left out: it is orthogonal,
// and none of the sessions here automate or play the transport.

#pragma once

#include "engine_feed.hpp"
#include "engine_outputs.hpp"
#include "parameter_table.hpp"

#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/engine/synth.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace anoesis::test::state
{

namespace lib = anoesis::dsp::engine;

inline constexpr double rate = 48000.0;

// ---------------------------------------------------------------------------
// The candidates.

/// How getStateInformation() encodes the session.
enum class Format : std::uint8_t
{
    xmlJuce,   ///< XML through copyXmlToBinary(), numbers as JUCE writes a double
    xmlExact,  ///< the same XML, numbers as the shortest text that reads back to the same float
    valueTree, ///< a ValueTree in JUCE's binary stream (numbers as 8-byte doubles)
    json,      ///< JSON through juce::JSON, numbers as it writes a double
};

/// What a row's entry in the session holds.
enum class Values : std::uint8_t
{
    hostValue, ///< the host's value, 0-1, as the parameter holds it and a host's lane draws it
    rowUnits,  ///< the row's value in its own units (Hz, ms, the knob's 0-10), set back through normalisedOf()
};

/// Where the global settings live.
enum class Scope : std::uint8_t
{
    /// One value per user, in the settings file, used by every instance and
    /// changed live in each (Sylenth1's Settings.xml, read at start).
    global,
    /// Each instance's own, saved with its session; the settings file holds
    /// the defaults a new instance (no session) starts from.
    session,
};

/// How a new oversampling factor reaches an instance that is prepared.
enum class Rebuild : std::uint8_t
{
    nextPrepare, ///< taken at the host's next prepareToPlay()
    suspend,     ///< the engine rebuilt and prepared at once, the audio held off by suspendProcessing()
};

/// What a restored session's seed does.
enum class SeedRestore : std::uint8_t
{
    ignore,  ///< the instance keeps the seed it drew (today's plugin saves nothing)
    rebuild, ///< the engine is rebuilt with the session's seed, at the session's values
    /// As rebuild, unless another live instance in the process holds the
    /// session's seed (a duplicated track: the host copied a state into a
    /// new instance), which then keeps its own.
    unlessTaken,
};

/// How the audio thread publishes the readouts.
enum class Publish : std::uint8_t
{
    atomics, ///< one atomic per value: a reader may mix two blocks' values
    seqlock, ///< the same atomics under a sequence counter: a reader retries until it reads one block's
};

/// What a restored session does with Solo.
enum class SoloOnLoad : std::uint8_t
{
    restore, ///< as saved
    off,     ///< always off: a session never reopens with a part silenced
};

struct Settings
{
    Format format = Format::xmlExact;
    Values values = Values::hostValue;
    Scope scope = Scope::session;
    Rebuild rebuild = Rebuild::suspend;
    SeedRestore seed = SeedRestore::rebuild;
    Publish publish = Publish::atomics;
    SoloOnLoad solo = SoloOnLoad::restore;
};

// ---------------------------------------------------------------------------
// The values outside the parameter table.

/// The global settings.
struct Globals
{
    float masterTuneHz = 440.0f;
    float driftCents = 1.5f; ///< PitchDrift::defaultDepthCents: on by default (M1.1)
    std::uint32_t realtime = 2;
    std::uint32_t render = 4;
};

[[nodiscard]] bool sameGlobals(const Globals& a, const Globals& b) noexcept;

/// The cells: every value outside the parameter table that reaches the
/// engine or the session, by index.
enum class Cell : std::uint8_t
{
    solo = 0,
    partSelect = 1,
    stepPage = 2,
    masterTune = 3,
    drift = 4,
    realtime = 5,
    render = 6,
    destination = 7, ///< 16: a slot's destination menu (a Destination as a number)
    miscSource = 23, ///< 4: a misc slot pair's source menu
    count = 27,
};
inline constexpr std::size_t cellCount = static_cast<std::size_t>(Cell::count);
inline constexpr std::size_t destinationMenus = 16;
inline constexpr std::size_t miscMenus = 4;
inline constexpr std::size_t firstMiscSlot = 8;

[[nodiscard]] constexpr std::size_t cellIndex(Cell c, std::size_t offset = 0) noexcept
{
    return static_cast<std::size_t>(c) + offset;
}

/// Values with a dirty bit each: any thread sets a value; the audio thread
/// collects the changed cells once a block, each with its value now. A cell
/// set twice before a collection is collected once, at its last value.
/// Lock-free; allocates only at construction. (The candidate for
/// libs/interop: it knows cells by index only.)
class StateCells
{
public:
    explicit StateCells(std::span<const float> defaults);

    /// Any thread. Marks the cell only if its value changed (bitwise).
    void set(std::size_t cell, float value) noexcept;
    [[nodiscard]] float get(std::size_t cell) const noexcept
    {
        return values[cell].load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::size_t size() const noexcept
    {
        return values.size();
    }
    /// One thread (the audio thread): f(cell, value) for each cell set since
    /// the last call, in cell order.
    template <typename F>
    void drain(const F& f)
    {
        dirty.drain([&](std::uint32_t c)
                    { f(static_cast<std::size_t>(c), values[c].load(std::memory_order_relaxed)); });
    }

private:
    std::vector<std::atomic<float>> values;
    anoesis::interop::DirtyBits dirty;
};

// ---------------------------------------------------------------------------
// The readouts.

struct Readout
{
    float left = 0.0f; ///< the meter's reading, linear
    float right = 0.0f;
    bool overLeft = false;
    bool overRight = false;
    std::uint32_t activeVoices = 0; ///< the Voices readout
    std::uint32_t maximumVoices = 0;
    std::uint32_t activeNotes = 0;
    std::uint64_t block = 0; ///< the block that published it (counted from construction)
};

/// The audio thread's readouts for the GUI. Lock-free (checked at compile
/// time on every target that builds it).
class ReadoutPublisher
{
public:
    explicit ReadoutPublisher(Publish mode) noexcept : how(mode) {}
    /// The audio thread, at the end of each block.
    void publish(const Readout& r) noexcept;
    /// Any thread (the GUI's timer).
    [[nodiscard]] Readout read() const noexcept;
    /// Retries a seqlock read took since construction.
    [[nodiscard]] std::uint64_t retries() const noexcept
    {
        return retryCount.load(std::memory_order_relaxed);
    }

private:
    Publish how;
    std::atomic<std::uint32_t> sequence{0};
    std::atomic<float> left{0.0f};
    std::atomic<float> right{0.0f};
    std::atomic<bool> overLeft{false};
    std::atomic<bool> overRight{false};
    std::atomic<std::uint32_t> activeVoices{0};
    std::atomic<std::uint32_t> maximumVoices{0};
    std::atomic<std::uint32_t> activeNotes{0};
    std::atomic<std::uint64_t> block{0};
    mutable std::atomic<std::uint64_t> retryCount{0};
};

// ---------------------------------------------------------------------------
// The session state.

/// What getStateInformation() holds, whatever the encoding.
struct Snapshot
{
    int version = 1;
    std::uint64_t seed = 0;
    std::vector<std::pair<std::string, float>> rows;        ///< row ID, its value (Values)
    std::vector<std::pair<std::string, std::string>> menus; ///< persisted name, key
    std::vector<std::pair<std::string, float>> interface;   ///< ui.*
    std::vector<std::pair<std::string, float>> settings;    ///< settings.* (session scope only)
};

[[nodiscard]] juce::MemoryBlock encode(const Snapshot& s, Format f);
/// Nothing for data that isn't a session in `f`.
[[nodiscard]] std::optional<Snapshot> decode(const void* data, std::size_t size, Format f);

/// The persisted names of the cells that are saved, and of the menus.
[[nodiscard]] std::string destinationName(std::size_t slot);
[[nodiscard]] std::string miscSourceName(std::size_t misc);

// ---------------------------------------------------------------------------
// The per-user settings file.

class StateProcessor;

/// The global settings in a per-user file (JUCE's PropertiesFile, XML, an
/// InterProcessLock around each read and write), one per process. Message
/// thread only. A missing or unreadable file gives the defaults.
class SettingsStore
{
public:
    explicit SettingsStore(const juce::File& file);
    ~SettingsStore();
    SettingsStore(const SettingsStore&) = delete;
    SettingsStore& operator=(const SettingsStore&) = delete;
    SettingsStore(SettingsStore&&) = delete;
    SettingsStore& operator=(SettingsStore&&) = delete;

    [[nodiscard]] Globals values() const noexcept
    {
        return current;
    }
    /// Writes the file now, and gives the values to every attached
    /// instance (the global scope's live change).
    void set(const Globals& g);
    /// Reads the file again if another process wrote it (its time or size
    /// changed); gives the values to the attached instances. True if it did.
    bool reloadIfChanged();

    void attach(StateProcessor& p);
    void detach(const StateProcessor& p);

    /// The last read's and write's duration, µs.
    [[nodiscard]] double readMicroseconds() const noexcept
    {
        return readTime;
    }
    [[nodiscard]] double writeMicroseconds() const noexcept
    {
        return writeTime;
    }
    [[nodiscard]] const juce::File& file() const noexcept
    {
        return path;
    }

private:
    void read();
    void tellInstances();

    juce::File path;
    juce::InterProcessLock lock;
    std::unique_ptr<juce::PropertiesFile> properties;
    Globals current;
    juce::Time stamp;
    juce::int64 bytes = 0;
    std::vector<StateProcessor*> instances;
    double readTime = 0.0;
    double writeTime = 0.0;
};

// ---------------------------------------------------------------------------
// The processor.

/// Task 3's plugin's engine path (the binding, the outputs, the feed) with
/// the task's candidates. Rows reach the engine at offset 0 of the block
/// after their change, as the plugin's do without host points.
class StateProcessor final : public juce::AudioProcessor
{
public:
    StateProcessor(Settings settings, SettingsStore* store, std::optional<std::uint64_t> seed);
    ~StateProcessor() override;
    StateProcessor(const StateProcessor&) = delete;
    StateProcessor& operator=(const StateProcessor&) = delete;
    StateProcessor(StateProcessor&&) = delete;
    StateProcessor& operator=(StateProcessor&&) = delete;

    void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override {}
    /// The host's reset, deferred to the next block (task 3's decision).
    void reset() override;
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;
    using juce::AudioProcessor::processBlock;

    // The interface's side: any thread (the message thread, a GUI).
    void setSolo(bool on) noexcept;
    void selectPart(std::size_t part) noexcept;
    void showStepPage(std::size_t page) noexcept;
    void setDestination(std::size_t slot, anoesis::dsp::modulation::Destination d) noexcept;
    void setMiscSource(std::size_t misc, anoesis::dsp::modulation::Source s) noexcept;
    /// This instance's settings (the session scope's GUI): the message thread.
    void setGlobals(const Globals& g);
    /// The store's values (the global scope): the message thread.
    void storeChanged(const Globals& g);
    [[nodiscard]] Globals globals() const noexcept;
    [[nodiscard]] float cell(Cell c, std::size_t offset = 0) const noexcept
    {
        return cells.get(cellIndex(c, offset));
    }

    /// The readouts, as the GUI reads them.
    [[nodiscard]] Readout readout() const noexcept
    {
        return readouts.read();
    }
    [[nodiscard]] const ReadoutPublisher& publisher() const noexcept
    {
        return readouts;
    }

    [[nodiscard]] anoesis::interop::Parameter& parameter(std::size_t row) const noexcept
    {
        return binding.parameter(row);
    }
    [[nodiscard]] std::uint64_t seed() const noexcept
    {
        return engineSeed.load(std::memory_order_relaxed);
    }
    /// The engine; only while no block is processed.
    [[nodiscard]] lib::Synth& engine() noexcept
    {
        return *synth;
    }
    [[nodiscard]] std::size_t rebuilds() const noexcept
    {
        return rebuildCount;
    }
    /// The last rebuild: how long the audio was held off, and of that the
    /// engine's construction and its prepare(), µs.
    [[nodiscard]] double suspendedMicroseconds() const noexcept
    {
        return suspendedTime;
    }
    [[nodiscard]] double constructMicroseconds() const noexcept
    {
        return constructTime;
    }
    [[nodiscard]] double prepareMicroseconds() const noexcept
    {
        return prepareTime;
    }
    /// The last session load: names it didn't know, rows it didn't find.
    [[nodiscard]] std::size_t unknownOnLoad() const noexcept
    {
        return unknownCount;
    }
    [[nodiscard]] std::size_t missingOnLoad() const noexcept
    {
        return missingCount;
    }
    /// Engine events from the rows in the last block.
    [[nodiscard]] std::size_t rowEvents() const noexcept
    {
        return rowEventCount;
    }
    /// Engine events from the cells in the last block.
    [[nodiscard]] std::size_t cellEvents() const noexcept
    {
        return cellEventCount;
    }
    [[nodiscard]] const Settings& settings() const noexcept
    {
        return options;
    }

    [[nodiscard]] Snapshot snapshot() const;
    /// False for data that isn't a session: nothing changes.
    bool restore(const Snapshot& s);

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    const juce::String getName() const override
    {
        return "StateProcessor";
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

private:
    juce::AudioProcessorEditor* createEditor() override
    {
        return nullptr;
    }

    /// A row's value for the engine: the default itself at the default's
    /// host value, else the parameter's value.
    [[nodiscard]] float engineValue(std::size_t r) const noexcept;
    /// The factor the engine takes in the current mode.
    [[nodiscard]] std::size_t factor() const noexcept;
    /// A new engine with `newSeed` at the parameters' and cells' current
    /// values, prepared if this is; the audio held off meanwhile.
    void rebuildEngine(std::uint64_t newSeed);
    void applyCells(lib::Synth& s) const noexcept;
    void applyDrift(lib::Synth& s, float cents) const noexcept;
    void applyGlobals(const Globals& g);

    Settings options;
    SettingsStore* store;
    std::atomic<std::uint64_t> engineSeed; ///< written by a rebuild, read by a save on any thread
    std::unique_ptr<lib::Synth> synth;
    anoesis::interop::ParameterBinding binding;
    brutalis::EngineOutputs outputs; ///< the audio thread's
    std::vector<float> defaultHost;  ///< each row's default as a host value
    brutalis::EngineFeed feed;
    StateCells cells;
    ReadoutPublisher readouts;
    std::atomic<bool> resetPending{false};
    std::optional<anoesis::dsp::ProcessSpec> spec;
    std::uint64_t blockCount = 0;
    std::size_t cellEventCount = 0;
    std::size_t rowEventCount = 0;
    std::size_t rebuildCount = 0;
    double suspendedTime = 0.0;
    double constructTime = 0.0;
    double prepareTime = 0.0;
    std::size_t unknownCount = 0;
    std::size_t missingCount = 0;
};

// ---------------------------------------------------------------------------
// The host model and the sessions.

/// A host's render as JUCE's wrappers make it: under the callback lock,
/// silence while suspended.
void hostRender(StateProcessor& p, juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi);

/// A row by ID (the test fails if it isn't there).
[[nodiscard]] std::size_t row(std::string_view id);

/// Sets a row's value in its own units, as a host would.
void setRow(const StateProcessor& p, std::size_t row, float value);

/// Every row moved to a value drawn from `seed`: a session that touches the
/// whole table.
void randomiseRows(const StateProcessor& p, std::uint64_t seed);

/// Renders `samples` in host blocks of `block`, `notes` (key, start, length)
/// on channel 1 at velocity 100, `between(blockIndex)` called before each
/// block. Returns L then R.
struct Note
{
    int key = 60;
    int start = 0;
    int length = 0;
};
using BetweenBlocks = std::function<void(std::size_t)>;
[[nodiscard]] std::vector<float> render(StateProcessor& p, int samples, int block, std::span<const Note> notes,
                                        const BetweenBlocks& between);

/// The difference between two renders, dB re the first's RMS (-inf when
/// identical).
[[nodiscard]] double differenceDb(std::span<const float> a, std::span<const float> b);

} // namespace anoesis::test::state
