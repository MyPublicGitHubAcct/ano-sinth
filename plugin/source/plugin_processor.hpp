// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "bank_layout.hpp"
#include "engine_feed.hpp"
#include "engine_outputs.hpp"
#include "instance_settings.hpp"
#include "locking.hpp"
#include "parameter_table.hpp"
#include "preset_actions.hpp"
#include "reset_fade.hpp"
#include "session_layout.hpp"
#include "shims/host_points.hpp"

#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/engine/synth.hpp>
#include <anoesis/dsp/modulation/registry.hpp>
#include <anoesis/dsp/oscillators/min_blep.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace brutalis
{

/// The process-wide minBLEP table, built on first use and shared read-only by
/// every instance (32 ms and 33 KB to build: docs/interop/parameters.md).
[[nodiscard]] const anoesis::dsp::MinBlepTable& sharedMinBlepTable();

/// The readouts the audio thread publishes after each block, for the GUI's
/// timer (docs/interop/session-state.md#as-built).
struct Readout
{
    float left = 0.0f; ///< the meter's reading per channel, linear
    float right = 0.0f;
    bool overLeft = false; ///< the meter's over light per channel
    bool overRight = false;
    std::uint32_t activeVoices = 0; ///< the Voices readout
    std::uint32_t maximumVoices = 0;
    std::uint32_t activeNotes = 0;
    std::uint64_t block = 0; ///< the block that published it, counted from construction
};

/// The Brutalis audio processor: the engine (anoesis::dsp::engine::Synth)
/// driven by the host's parameters and MIDI (docs/interop/parameters.md),
/// through the parameter table (docs/interop/parameter-table.md), and by the
/// host's time (docs/interop/host-bridge.md#as-built): its automation points
/// at their samples, through the shims in front of JUCE's wrappers; its tempo;
/// its transport (a start, a loop and a locate reset the engine, crossfaded;
/// a stop releases the notes); its reset. Outside the host's parameters
/// (docs/interop/session-state.md#as-built): the interface state and the
/// preset's menus as cells, sent to the engine as events; the instance's
/// settings (master tuning, drift, the two oversampling factors), starting
/// from the user's defaults; the readouts; and the session the host saves.
/// MIDI control (docs/interop/midi-control.md#as-built): a CC the user's map
/// gives a row is that row's host point at its sample, the row set on the
/// audio thread and the host told from the message thread's timer; a CC
/// learned to the bend is a centred bend. Locking
/// (docs/interop/locking.md#as-built): a whole-patch load over the
/// instance's locks, taken whole before a block and set in the engine at
/// once; the locks saved with the session, a new instance starting from the
/// user's default locks. The AmpEnv A/B link
/// (docs/interop/amp-envelope-link.md#as-built): while on, an edit of either
/// part's amp envelope knob writes both, mirrored at the edit's source (the
/// editor's drag, the host's value, its points, a CC), a load and a restore
/// never. MIDI program change and bank select
/// (docs/interop/program-change.md#as-built): selected on the audio thread
/// before the block, from the bank as the message thread keeps it ready,
/// the edit left kept in its slot and the host told from the timer.
class PluginProcessor final : public juce::AudioProcessor, public shim::PointSink
{
public:
    /// Engine events per Synth::process() call; a block with more is rendered
    /// in pieces (EngineFeed). At least one more than the table's outputs, so
    /// a block's parameter events always fit in its first piece.
    static constexpr std::size_t defaultEventCapacity = 1024;
    /// The host's automation points a block holds; a row whose points don't
    /// fit takes its value at the block's start.
    static constexpr std::size_t defaultPointCapacity = 4096;
    /// The samples between values along a host's line, on a grid counted from
    /// prepareToPlay(): the engine's modulation grid (M1.5).
    static constexpr int rampGrid = 32;
    /// A transport reset's crossfade.
    static constexpr double fadeSeconds = 0.003;

    struct Options
    {
        /// The engine's seed; none draws one for this instance.
        std::optional<std::uint64_t> seed;
        std::size_t eventCapacity = defaultEventCapacity;
        std::size_t pointCapacity = defaultPointCapacity;
        /// The store of defaults; none: the user's, shared by the process's
        /// instances. It must outlive the processor.
        SettingsStore* store = nullptr;
        /// The instance's settings; none: the store's defaults.
        std::optional<InstanceSettings> settings;
        /// Where Copy puts text and Paste reads it; none: the system's. It
        /// must outlive the processor.
        anoesis::interop::Clipboard* clipboard = nullptr;
    };

    /// What the last session load found.
    struct LoadReport
    {
        std::size_t unknown = 0; ///< names this build doesn't know (a newer build's), skipped
        std::size_t missing = 0; ///< rows the session didn't hold, set to their defaults
    };

    /// The transport's events seen since construction.
    struct TransportCounts
    {
        std::size_t starts = 0;
        std::size_t stops = 0;
        std::size_t loops = 0;
        std::size_t locates = 0;
    };

    PluginProcessor();
    explicit PluginProcessor(Options options);
    ~PluginProcessor() override;
    PluginProcessor(const PluginProcessor&) = delete;
    PluginProcessor& operator=(const PluginProcessor&) = delete;
    PluginProcessor(PluginProcessor&&) = delete;
    PluginProcessor& operator=(PluginProcessor&&) = delete;

    void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override;

    /// The host's reset (VST3's setProcessing(false), AU's Reset), from any
    /// thread: the next block resets the engine before it renders.
    void reset() override;

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;
    using juce::AudioProcessor::processBlock;
    /// The host's bypass (JUCE's): the points that came for the block are
    /// dropped.
    void processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;
    using juce::AudioProcessor::processBlockBypassed;

    /// A host automation point for the next block, from a shim, on the audio
    /// thread before the block: from `offset`, parameter `index` holds
    /// `value`, reached along a line over the `ramp` samples before it.
    void hostPoint(int index, int offset, float value, int ramp) noexcept override;

    /// The host parameter for a row of parameterTable().rows.
    [[nodiscard]] anoesis::interop::Parameter& parameter(std::size_t row) const noexcept;
    /// The engine's seed.
    [[nodiscard]] std::uint64_t seed() const noexcept
    {
        return engineSeed.load(std::memory_order_relaxed);
    }

    // The interface state and the preset's menus: any thread (the editor, a
    // host's thread). Each reaches the engine at the next block's start.
    void setSolo(bool on) noexcept;
    /// Part A (0) or B (1).
    void selectPart(std::size_t part) noexcept;
    /// The arpeggiator's step page: 0 or 1. No event: the interface's alone.
    void showStepPage(std::size_t page) noexcept;
    /// The editor's keyboard and wheels shown or hidden (M1.11 task 2). No
    /// event: the interface's alone.
    void showKeyboard(bool shown) noexcept;
    /// The editor's deck's page (M1.11 task 4): 0 to deckPageCount - 1, a
    /// larger one the last. No event: the interface's alone.
    void showDeckPage(std::size_t page) noexcept;
    [[nodiscard]] std::size_t deckPage() const noexcept;
    void setDestination(std::size_t slot, anoesis::dsp::modulation::Destination d) noexcept;
    /// A misc pair's source (its two slots).
    void setMiscSource(std::size_t misc, anoesis::dsp::modulation::Source s) noexcept;
    [[nodiscard]] bool solo() const noexcept;
    [[nodiscard]] std::size_t selectedPart() const noexcept;
    [[nodiscard]] std::size_t stepPage() const noexcept;
    [[nodiscard]] bool keyboardShown() const noexcept;
    /// The editor's zoom (M1.11 task 3, docs/gui/resizing.md#as-built), kept
    /// in editorScales()'s range. The editor sets it from its size; a session
    /// keeps it. No event: the interface's alone.
    void setEditorScale(float scale);
    [[nodiscard]] float editorScale() const noexcept;
    /// The editor's scale as the user's default for new instances ("Set as
    /// default"). False if the file couldn't be written.
    bool saveScaleAsDefault();
    /// Whether the cutoff knobs show their term in Hz (M1.11 task 4, the
    /// user's setting in the settings file; docs/gui/layout.md#as-built).
    [[nodiscard]] bool cutoffInHz() const;
    /// Writes it to the settings file. False if it couldn't be written.
    bool setCutoffInHz(bool on);
    [[nodiscard]] anoesis::dsp::modulation::Destination destination(std::size_t slot) const noexcept;
    [[nodiscard]] anoesis::dsp::modulation::Source miscSource(std::size_t misc) const noexcept;

    /// The instance's settings. The message thread (the settings page; a
    /// restored session). Tuning and drift reach the engine at the next
    /// block; a new factor in use rebuilds the engine at once, the audio held
    /// off by suspendProcessing() for a block or so.
    void setSettings(const InstanceSettings& s);
    [[nodiscard]] InstanceSettings settings() const noexcept;
    /// The settings page's "save as default": the instance's settings become
    /// the user's defaults for new instances. False if the file couldn't be
    /// written.
    bool saveSettingsAsDefault();

    /// The settings file this instance reads: its defaults, and MIDI
    /// control's map and switches, shared by the process's instances.
    [[nodiscard]] SettingsStore& settingsStore() const noexcept
    {
        return *store;
    }
    /// The message thread's work, which the instance's timer does about 30
    /// times a second: the editor's keyboard's releases that waited for
    /// room in its queue sent; the host told of each row a CC moved since (a
    /// notification alone: no gesture, the value not set again), the CC map
    /// saved after a learn, the edits a MIDI program change left kept in the
    /// bank, and the host told of the program it selected. Public for tests,
    /// which run no message loop.
    void messageTick();
    /// The last value of a CC learned to the program or the bank, or -1
    /// (each is also a program change or a bank select). Any thread.
    [[nodiscard]] int learnedProgram() const noexcept
    {
        return programValue.load(std::memory_order_relaxed);
    }
    [[nodiscard]] int learnedBank() const noexcept
    {
        return bankValue.load(std::memory_order_relaxed);
    }
    /// CCs that moved a knob, and that a knob waiting for pickup ignored,
    /// since construction. Read them only while no block is processed.
    [[nodiscard]] std::size_t ccMoves() const noexcept
    {
        return ccMoveCount;
    }
    [[nodiscard]] std::size_t ccIgnored() const noexcept
    {
        return ccIgnoredCount;
    }

    // Locking (docs/interop/locking.md#as-built).

    /// The instance's locks (rows, menus, parts, panels), a copy. Any thread
    /// but the audio thread.
    [[nodiscard]] anoesis::interop::LockSet locks() const;
    /// The locks the next load keeps to. Any thread but the audio thread.
    void setLocks(const anoesis::interop::LockSet& l);
    /// "Save locks as default": the instance's locks become those a new
    /// instance starts from. False if the file couldn't be written.
    bool saveLocksAsDefault();
    /// A whole-patch load over the locks: what a preset load, a program
    /// change, Init, Randomize, Copy to Part and a panel's Paste and Init
    /// call (M1.10). The message thread. The audio thread takes it whole
    /// before its next block and sets the engine at once, no ramp; a load no
    /// block takes within two of the timer's ticks, the timer applies. A
    /// newer load replaces one not yet taken. Locked rows and menus, and
    /// rows already at the patch's value, are left alone; the host is told
    /// of each row the load changed, once, from the message thread.
    void load(const anoesis::interop::Patch& target);
    /// The patch the instance holds now: every row's host value, every menu
    /// (the patch's cells). Any thread.
    [[nodiscard]] anoesis::interop::Patch patch() const;

    // Presets (docs/interop/preset-format.md#as-built).

    /// The patch the instance holds now as a preset file's text, with
    /// `meta` (its build set to this build's version). Any thread.
    [[nodiscard]] std::string savePreset(anoesis::interop::PresetMetadata meta) const;
    /// A preset file's bytes: decoded, migrated, part A's amp envelope
    /// winning if the link is on, then one load() over the locks. A refused
    /// file changes nothing and its report says why. The message thread.
    anoesis::interop::PresetLoad loadPreset(std::span<const char> bytes);
    /// Loads the audio thread took, and the timer, since construction. Read
    /// them only while no block is processed.
    [[nodiscard]] std::size_t loadsByAudio() const noexcept
    {
        return audioLoads;
    }
    [[nodiscard]] std::size_t loadsByTimer() const noexcept
    {
        return timerLoads;
    }
    /// Programs a MIDI program change, a bank select's or a learned CC's,
    /// selected on the audio thread since construction. Read it only while
    /// no block is processed.
    [[nodiscard]] std::size_t selectionsByMidi() const noexcept
    {
        return midiSelections;
    }

    // Banks and the host's programs (docs/interop/banks.md#as-built). The
    // message thread, or a host's thread for its own program calls.

    /// Where the instance's bank came from, as its last bank load, session
    /// restore or construction found it.
    struct BankReport
    {
        /// The bank file was read. False: none was named (the bank is the
        /// factory bank, or the init bank for a session from before it or
        /// naming a factory bank this build doesn't hold), or it was missing
        /// or refused (the factory bank for a default bank, else the init
        /// bank; under the session's name and with its slots, after a
        /// restore).
        bool found = false;
        std::vector<std::size_t> refusedSlots; ///< presets the file held that were refused, at the init preset
        std::string error;            ///< why the named file or factory bank wasn't read; empty if none was named
        std::size_t newerPresets = 0; ///< presets from a newer Brutalis: what this build knows loaded
        bool newer = false;           ///< the bank itself from a newer Brutalis
        std::size_t skipped = 0;      ///< names, keys and elements this build doesn't know, skipped
    };

    /// The slot the host's program and the LCD show, 0 to 511: a MIDI
    /// program change's at once. Any thread.
    [[nodiscard]] std::size_t currentProgram() const noexcept;
    /// A slot's preset's name; empty past the bank.
    [[nodiscard]] std::string programName(std::size_t slot) const;
    /// Selects a slot: the patch now stays in the current slot (unless a
    /// load not yet taken would have replaced it), then the slot's preset,
    /// part A's amp envelope winning, as one load(); the host told. The
    /// current slot, or one past the bank, changes nothing: false.
    bool selectProgram(std::size_t slot);
    /// The next and previous slot, wrapping across the whole bank.
    bool nextProgram();
    bool previousProgram();
    /// The first slot whose preset has `name`, case ignored.
    [[nodiscard]] std::optional<std::size_t> findProgram(std::string_view name) const;
    /// Renames a slot's preset, the name as anoesis::interop::presetName()
    /// keeps it (trimmed, control characters as spaces, at most 64
    /// characters). False past the bank, or for a name with nothing left.
    bool renameProgram(std::size_t slot, std::string_view name);
    /// The instance's bank: its file's, with every edit kept in its slot (not
    /// the current slot's edit since it was selected: that is patch()), the
    /// ones a MIDI program change left included.
    [[nodiscard]] anoesis::interop::Bank bank() const;
    /// The bank's file; none (a default File) for a bank no file holds.
    [[nodiscard]] juce::File bankFile() const;
    /// A bank file, read once per process: every slot its preset, the
    /// current slot's playing (its number kept). Refused or missing, nothing
    /// changes; the report says why.
    BankReport loadBank(const juce::File& file);
    /// The bank, with the current slot's edit, written to `file` through a
    /// temporary file; then the bank's file. False if it couldn't be written.
    bool saveBank(const juce::File& file);
    /// Preset files into consecutive slots from the current one, the current
    /// one then playing if its file loaded; a refused file leaves its slot.
    anoesis::interop::FilesLoad loadPresetFiles(std::span<const juce::File> files);
    /// The bank files in the user's banks folder, in natural order.
    [[nodiscard]] std::vector<juce::File> bankFiles() const;
    [[nodiscard]] BankReport lastBankLoad() const;
    /// A bank the instance opened without the editor asking, and how it went.
    struct BankNews
    {
        BankReport report;
        std::string bank;      ///< the file's name without its extension; empty when none was named
        bool restored = false; ///< a session's bank; false for a new instance's default bank
    };
    /// The news of the last session restore's or default bank's opening,
    /// once, while no bank has been loaded, restored or saved since; then
    /// nothing. The editor's tick tells it (docs/plugin/host-checks.md).
    [[nodiscard]] std::optional<BankNews> takeBankNews();
    /// The factory bank's version when the bank is the factory bank's (no
    /// file); 0 otherwise.
    [[nodiscard]] int factoryBankVersion() const;

    // What the browser needs (docs/gui/browser.md#as-built). The file work
    // can run on the editor's worker thread: the static calls and readBank()
    // touch nothing of the instance's but the shared bank cache; the others
    // are the message thread's.

    /// A slot's metadata, without a copy of the bank; empty past the bank.
    [[nodiscard]] anoesis::interop::PresetMetadata programMeta(std::size_t slot) const;
    /// The patch playing, with the current slot's metadata, as a preset file
    /// written through a temporary file. False if it couldn't be written.
    bool savePresetFile(const juce::File& file) const;
    /// Each file read whole (at most one byte past a preset's limit) and
    /// decoded. Any thread.
    [[nodiscard]] static std::vector<anoesis::interop::PresetLoad> readPresetFiles(std::span<const juce::File> files);
    /// The decoded presets into consecutive slots from the current one, as
    /// loadPresetFiles() places them.
    anoesis::interop::FilesLoad placePresets(std::vector<anoesis::interop::PresetLoad> read);
    /// A folder's preset files (not its subfolders'), in natural order. Any
    /// thread.
    [[nodiscard]] static std::vector<juce::File> presetFilesIn(const juce::File& folder);
    /// A folder's preset files into consecutive slots from the current one.
    anoesis::interop::FilesLoad importPresets(const juce::File& folder);
    /// Each slot of `bank` that isn't the init preset, as a preset file in
    /// `folder` named "NNN Name.brutalis" (the slot from 001). Returns the
    /// files written. Any thread.
    static std::size_t exportPresets(const anoesis::interop::Bank& bank, const juce::File& folder);
    /// The factory bank, with no file: every slot its preset, the current
    /// slot's playing (its number kept).
    void loadFactoryBank();
    /// A bank file read into the shared cache, so loadBank() of it after
    /// finds it read. Any thread.
    void readBank(const juce::File& file) const;

    /// saveBank() in three parts, so the writing can run off the message
    /// thread: the bank to write (the current slot's edit kept in it)...
    struct BankSave
    {
        std::shared_ptr<const anoesis::interop::Bank> bank;
        std::uint64_t epoch = 0; ///< the bank's, as bankWritten() checks it
    };
    [[nodiscard]] BankSave bankToSave();
    /// ...written to `file` through a temporary file (any thread)...
    static bool writeBank(const juce::File& file, const anoesis::interop::Bank& bank);
    /// ...then the bank's file, and what every slot's reference is, unless
    /// another bank was loaded or saved since bankToSave(): false then, the
    /// instance's bank as it is.
    bool bankWritten(const juce::File& file, const BankSave& saved);

    // The preset and panel actions (docs/interop/preset-actions.md#as-built).
    // The message thread. Each is one load() of a patch built from the patch
    // playing, over the locks, and an edit of the current slot; the host is
    // told of a name or a slot that changed.

    /// Clear: the init patch; the slot's preset named "Init".
    void clear();
    /// Randomize, the balanced scope (actions::randomize()), from the
    /// instance's generator, seeded from its seed: a new draw each time. The
    /// name kept.
    void randomize();
    /// Reset: the current slot's reference, part A's amp envelope winning,
    /// its name included. (Not reset(), the host's call to clear the audio
    /// state.)
    void resetPreset();
    /// Whether a row or menu no lock holds differs, bit for bit, from the
    /// current slot's reference as Reset loads it.
    [[nodiscard]] bool edited() const;
    /// A slot's reference, what Reset loads: the preset last loaded into it
    /// (the bank's, a preset file's, a Paste's or an Insert's; a bank saved
    /// makes every slot's what was saved). The init preset past the bank.
    [[nodiscard]] anoesis::interop::Preset reference(std::size_t slot) const;
    /// Copy to Part: `to`'s rows take the other part's (brutalis::copyToPart()).
    void copyToPart(Part to);
    /// Copy To: `from`'s rows onto its twin `to`'s (actions::twins). False,
    /// and nothing loaded, unless they are twins.
    bool copyTo(std::string_view from, std::string_view to);
    /// The bank's Copy: the current slot's preset, with its edit, as a preset
    /// file's text on the clipboard.
    void copyPreset();
    /// Paste: the clipboard's preset into the current slot, which plays it
    /// and takes it as its reference. False, and nothing changed, for text
    /// that isn't a preset.
    bool pastePreset();
    /// Insert: as Paste, once the current slot's preset, with its edit, and
    /// the rest of its sub-bank have moved one later (the sub-bank's last
    /// dropped). False, and nothing changed, for text that isn't a preset.
    bool insertPreset();
    /// Delete: the current slot's preset removed, the rest of its sub-bank
    /// moved one earlier and the init preset at its end; the slot plays what
    /// it then holds.
    void deletePreset();
    /// A panel menu's Copy: the panel's rows as text on the clipboard.
    void copyPanel(actions::Panel panel);
    /// Paste: the clipboard's text for this panel over the patch playing.
    /// False, and nothing loaded, for text that isn't this panel's.
    bool pastePanel(actions::Panel panel);
    /// Init: the panel's rows at the init patch's values, its switch left.
    void initPanel(actions::Panel panel);

    // The AmpEnv A/B link (docs/interop/amp-envelope-link.md#as-built).

    /// The switch, the message thread. On: the part shown (Part select)
    /// keeps its amp envelope and the other part's knobs take its values,
    /// each told to the host with a gesture of its own (begin, set and end in
    /// a row). Off: both keep theirs. The switch is the patch's cell
    /// linkCell: a load sets it as stored and copies nothing.
    void setAmpLink(bool on);
    [[nodiscard]] bool ampLink() const noexcept
    {
        return link.on();
    }
    /// The editor's drag of a row (M1.11), on the message thread: the row
    /// inside a gesture and its values told as set; while linked, an amp
    /// envelope knob's partner too, its gesture opened and closed with the
    /// dragged one's.
    void beginDrag(std::size_t row);
    void drag(std::size_t row, float hostValue);
    void endDrag(std::size_t row);

    /// The readouts after the last block. Any thread.
    [[nodiscard]] Readout readout() const noexcept
    {
        return readouts.read();
    }

    /// The editor's keyboard and wheels (M1.11, docs/gui/editor.md#as-built):
    /// the message thread plays them, and each block takes what they hold at
    /// its start, before the host's MIDI, as if the host had sent it at
    /// sample 0. The keyboard's releases kept while its queue was full are
    /// sent by messageTick().
    [[nodiscard]] anoesis::interop::KeyQueue& keyQueue() noexcept
    {
        return editorMidi.keys();
    }
    [[nodiscard]] anoesis::interop::WheelState& wheelState() noexcept
    {
        return editorMidi.wheels();
    }

    /// The engine; only while no block is processed (tests, the editor's
    /// readouts go through readout()).
    [[nodiscard]] anoesis::dsp::engine::Synth& engine() noexcept
    {
        return *synth;
    }

    /// Engine rebuilds since construction (a new factor in use, a session
    /// load).
    [[nodiscard]] std::size_t rebuilds() const noexcept
    {
        return rebuildCount;
    }
    /// Engine events from the cells in the last block.
    [[nodiscard]] std::size_t cellEvents() const noexcept
    {
        return cellEventCount;
    }
    [[nodiscard]] const LoadReport& lastLoad() const noexcept
    {
        return loadReport;
    }
    /// A row's value as the audio thread last received it, in the row's
    /// range, and an output's value as last sent to the engine. Read them
    /// only while no block is being processed.
    [[nodiscard]] float receivedValue(std::size_t row) const noexcept
    {
        return outputs.rowValue(row);
    }
    [[nodiscard]] float sentOutput(std::size_t output) const noexcept
    {
        return outputs.sentValue(output);
    }
    /// Parameter events sent to the engine in the last block.
    [[nodiscard]] std::size_t parameterEvents() const noexcept
    {
        return parameterEventCount;
    }
    /// Synth::process() calls in the last block.
    [[nodiscard]] std::size_t pieces() const noexcept
    {
        return feed.pieces();
    }
    /// Tempo events sent to the engine since construction.
    [[nodiscard]] std::size_t tempoEvents() const noexcept
    {
        return tempoCount;
    }
    /// Host points dropped since construction (a block with more than the
    /// capacity).
    [[nodiscard]] std::size_t droppedPoints() const noexcept
    {
        return timeline.dropped();
    }
    /// Engine resets since construction (the transport's and the host's).
    [[nodiscard]] std::size_t resets() const noexcept
    {
        return resetCount;
    }
    [[nodiscard]] const TransportCounts& transportCounts() const noexcept
    {
        return counts;
    }

    bool hasEditor() const override;

    const juce::String getName() const override;
    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

protected:
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;

private:
    // Private in juce::AudioProcessor since JUCE 9: callers must use
    // createEditorAndMakeActive() so the processor tracks its active editor.
    juce::AudioProcessorEditor* createEditor() override;

    void resetEngine() noexcept;
    void addMidi(const juce::MidiMessage& m, int at) noexcept;
    /// The block's CCs through the map, before its points are built: each
    /// one a row takes is a host point at its sample, and the row is set to
    /// its last at the end.
    void takeControlChanges(const juce::MidiBuffer& midi) noexcept;
    /// A message of the block for the engine: a CC the map took isn't one,
    /// nor is a bank select; a CC learned to the bend is a bend.
    void forward(const juce::MidiMessage& m, int at) noexcept;
    /// The block's program changes, bank selects and the CCs learned to the
    /// program, the bank and the steps, read; then the last request
    /// selected before the block if the block `held` the switch (else it
    /// waits a block: the message thread holds the bank).
    void selectFromMidi(const juce::MidiBuffer& midi, bool held) noexcept;
    /// The patch playing, as patch() gives it, into storage of its sizes.
    void capturePatch(std::span<float> rowValues, std::span<float> cellValues) const noexcept;

    /// The oversampling factor in use: the render setting in the host's
    /// offline mode, else the real-time one.
    [[nodiscard]] std::size_t factor() const noexcept;
    /// The cells' values, as a new engine takes them.
    void applyCells(anoesis::dsp::engine::Synth& s) const noexcept;
    /// The cells changed since the last block, as events at its start.
    void drainCells() noexcept;
    void setSettingCells(const InstanceSettings& s) noexcept;
    /// A new engine with `newSeed` at the parameters' and cells' values now,
    /// prepared if this is, swapped in while suspendProcessing() holds the
    /// audio off. The message thread.
    void rebuildEngine(std::uint64_t newSeed);
    void restore(const anoesis::interop::SessionState& state);
    /// A load's rows and menus: on the audio thread before a block, the
    /// engine set at once; else on the message thread, the host told.
    void applyLoad(const anoesis::interop::ResolvedLoad& l, bool audio);
    void setPatchCell(std::size_t cell, float value) noexcept;
    /// Version 1's patch: the rows and menus as sections of their own.
    void restoreSections(const anoesis::interop::SessionState& state);
    /// Version 2's: a preset section, then `exact`, the rows section of the
    /// rows a preset can't hold exactly (left between their steps), if any.
    void restorePatch(const anoesis::interop::SessionSection& section, const anoesis::interop::SessionSection* exact);
    /// The bank file, the program and the changed slots; a session from
    /// before banks keeps the instance's.
    void restorePrograms(const anoesis::interop::SessionState& state);
    /// A new instance's bank: the user's default bank file, else the init
    /// bank.
    void openDefaultBank();
    /// Selects a slot; the host told if it didn't ask.
    bool select(std::size_t slot, bool notifyHost);
    /// The patch into the current slot, unless a load no block has taken
    /// means the rows aren't the slot's: a selection drops such a load, a
    /// save leaves it to play. programAccess and the switch held.
    void keepEdit(bool drop);
    /// The edits the audio thread kept, into their slots. programAccess and
    /// the switch held.
    void collectKept() const;
    /// The whole bank and the locks into the switch. programAccess and the
    /// switch held.
    void publishBank();
    /// load(), the switch held: a selection's load is posted while the
    /// audio thread can't select.
    void post(const anoesis::interop::Patch& target);
    /// A slot's reference. programAccess held.
    [[nodiscard]] const anoesis::interop::Preset& referenceOf(std::size_t slot) const;
    /// A slot's reference set: none kept if it is the bank file's.
    /// programAccess held.
    void setReference(std::size_t slot, const anoesis::interop::Preset& preset);
    /// Every slot's reference the bank file's. programAccess held.
    void clearReferences();
    /// The references an Insert (or a Delete) at `slot` shifts with their
    /// presets, `value` taking the slot (the sub-bank's last). programAccess
    /// held.
    void shiftReferences(std::size_t slot, bool insert, const anoesis::interop::Preset& value);
    /// The session's section of the references that aren't the bank file's;
    /// none if there are none. programAccess held.
    [[nodiscard]] std::optional<anoesis::interop::SessionSection> referencesSection() const;
    /// The clipboard's text as a preset; none if it isn't one.
    [[nodiscard]] std::optional<anoesis::interop::Preset> clipboardPreset() const;

    std::optional<juce::SharedResourcePointer<SettingsStore>> userStore;
    SettingsStore* store;
    std::atomic<std::uint64_t> engineSeed; ///< written by a rebuild, read by a save on any thread
    std::unique_ptr<anoesis::dsp::engine::Synth> synth;
    anoesis::interop::ParameterBinding binding;
    EngineOutputs outputs;              ///< the audio thread's
    const EngineOutputs initialOutputs; ///< the init patch's, for a rebuild
    anoesis::interop::StateCells cells;
    anoesis::interop::Published<Readout> readouts;
    std::optional<anoesis::dsp::ProcessSpec> spec; ///< prepareToPlay()'s
    std::uint64_t blockCount = 0;
    std::size_t cellEventCount = 0;
    std::size_t rebuildCount = 0;
    LoadReport loadReport;
    std::size_t parameterEventCount = 0;
    EngineFeed feed;
    anoesis::interop::AutomationTimeline timeline; ///< the audio thread's
    anoesis::interop::TransportReader transport;   ///< the audio thread's
    ResetFade fade;
    std::atomic<bool> resetPending{false};
    /// The tempo the host last gave, for the tail (getTailLengthSeconds()):
    /// written before each block that has one, read on any thread.
    std::atomic<double> hostBpm{120.0};
    std::size_t tempoCount = 0;
    std::size_t resetCount = 0;
    TransportCounts counts;
    // MIDI control: the audio thread's but for the flags the timer takes.
    anoesis::interop::CcPickup pickup;
    std::vector<float> ccValues;         ///< per row: the last value a CC gave it in the block
    std::vector<std::uint8_t> ccTouched; ///< per row: a CC moved it in the block
    std::vector<std::uint32_t> ccRows;   ///< the rows moved in the block, by count
    std::size_t ccRowCount = 0;
    std::vector<std::atomic<std::uint8_t>> tellHost; ///< per row: the timer tells the host
    bool respondThisBlock = true;
    std::size_t ccMoveCount = 0;
    std::size_t ccIgnoredCount = 0;
    std::atomic<int> programValue{-1};
    std::atomic<int> bankValue{-1};
    // Locking.
    mutable std::mutex lockAccess;     ///< guards lockSet
    anoesis::interop::LockSet lockSet; ///< the message thread's, and a save's
    anoesis::interop::LoadSlot loads;
    EngineOutputs loadOutputs; ///< the audio thread's: the outputs a load sets at once
    std::size_t audioLoads = 0;
    std::size_t timerLoads = 0;
    /// Events for the next block's start: what a rebuild set that the engine
    /// takes only at a reset (the arpeggiator's switch).
    std::array<anoesis::dsp::engine::EngineEvent, 4> startEvents{};
    std::size_t startEventCount = 0;
    /// The AmpEnv link: the amp envelopes' four pairs. The host's points
    /// and a CC's are mirrored as they arrive, a changed row in the drain;
    /// a load's and a restore's rows are marked so the drain skips them.
    anoesis::interop::RowLink link;
    // Banks and the host's programs: the message thread's, and a save's.
    juce::SharedResourcePointer<banks::SharedCache> bankCache;
    mutable std::mutex programAccess; ///< guards what follows
    /// The instance's bank, every kept edit in its slot (the audio thread's
    /// collected on reading it, so a read may change it).
    mutable anoesis::interop::Bank programs;
    /// The bank as its file holds it (or the init bank): a slot that differs
    /// is a changed slot, held by the session.
    std::shared_ptr<const anoesis::interop::Bank> programBase;
    std::string programPath; ///< the bank file's, as this system or the session's wrote it; empty for none
    int programFactory = 0;  ///< the factory bank's version the bank is (no file), as the session named it; 0 for none
    BankReport bankReport;
    /// Up by one with each bank loaded, restored or saved: a save's write
    /// that another overtook changes nothing.
    std::uint64_t bankEpoch = 0;
    /// The last restore's or default bank's news, told while bankNewsEpoch is
    /// bankEpoch; taken by the editor.
    std::optional<BankNews> bankNews;
    std::uint64_t bankNewsEpoch = 0;
    // MIDI program change (docs/interop/program-change.md#as-built).
    /// The bank as a selection loads it, the locks, and the slot playing:
    /// the message thread keeps it in step with `programs` while holding
    /// it, the audio thread selects from it.
    mutable anoesis::interop::ProgramSwitch programSwitch;
    anoesis::interop::ProgramChangeReader programReader; ///< the audio thread's
    anoesis::interop::ResolvedLoad programLoad;          ///< the audio thread's: a selection's load
    std::atomic<bool> programTold{false};                ///< a selection the timer tells the host of
    std::size_t midiSelections = 0;
    // The preset and panel actions (docs/interop/preset-actions.md#as-built).
    anoesis::interop::Clipboard* clipboard;
    /// Per slot: its reference where it isn't the bank file's preset.
    /// Guarded by programAccess.
    std::vector<std::optional<anoesis::interop::Preset>> ownReferences;
    /// Randomize's draws. Guarded by programAccess.
    anoesis::interop::RandomDraws randomDraws;
    // The editor's keyboard and wheels (docs/gui/editor.md#as-built).
    anoesis::interop::EditorMidi editorMidi;
    // Last, so it stops before the rest goes (the destructor stops it first).
    juce::TimedCallback tick{[this] { messageTick(); }};

    JUCE_LEAK_DETECTOR(PluginProcessor)
};

} // namespace brutalis
