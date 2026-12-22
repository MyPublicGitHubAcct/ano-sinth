// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "plugin_processor.hpp"

#include "plugin_editor.hpp"

#include "amp_link.hpp"
#include "brutalis_info.hpp"
#include "engine_midi.hpp"
#include "host_contract.hpp"
#include "menu_keys.hpp"
#include "midi_control.hpp"
#include "preset_layout.hpp"
#include "system_clipboard.hpp"

#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis_gui/anoesis_gui.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brutalis
{

namespace
{

/// The largest factory bank version a session may name: past it, a
/// damaged session, read as naming none.
constexpr double maxFactoryVersion = 1.0e6;

/// A seed of 64 random bits for a new instance.
std::uint64_t drawSeed()
{
    std::random_device device;
    return (std::uint64_t{device()} << 32U) ^ std::uint64_t{device()};
}

/// Every row's host value at its default.
std::vector<float> defaultHostValues()
{
    std::vector<float> values;
    const auto& rows = parameterTable().rows;
    values.reserve(rows.size());
    for (const auto& r : rows)
    {
        values.push_back(normalisedOf(r, r.defaultValue));
    }
    return values;
}

anoesis::dsp::engine::EngineEvent midiEvent(const anoesis::dsp::engine::MidiMessage& m) noexcept
{
    anoesis::dsp::engine::EngineEvent e;
    e.kind = anoesis::dsp::engine::EventKind::midi;
    e.midi = m;
    return e;
}

anoesis::dsp::engine::EngineEvent parameterEvent(anoesis::dsp::engine::Param p, float value, std::size_t index) noexcept
{
    anoesis::dsp::engine::EngineEvent e;
    e.kind = anoesis::dsp::engine::EventKind::parameter;
    e.param = p;
    e.value = value;
    e.index = static_cast<std::uint8_t>(index);
    return e;
}

/// Whether the engine takes `p` from setImmediately() only at its next
/// prepare() or reset() (Synth::setImmediately()): a rebuild sends it as the
/// next block's event too.
bool takesEffectAtReset(anoesis::dsp::engine::Param p) noexcept
{
    return p == anoesis::dsp::engine::Param::arpSwitch;
}

bool sameFloat(float a, float b) noexcept
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

/// Part select's cell as the engine's part index.
std::uint8_t partOf(float v) noexcept
{
    return (v >= 0.5f) ? std::uint8_t{1} : std::uint8_t{0};
}

/// The table's rows by ID.
const std::map<std::string_view, std::size_t, std::less<>>& rowsById()
{
    static const auto index = []
    {
        std::map<std::string_view, std::size_t, std::less<>> m;
        const auto& rows = parameterTable().rows;
        for (std::size_t i = 0; i < rows.size(); ++i)
        {
            m.emplace(rows[i].id, i);
        }
        return m;
    }();
    return index;
}

void applyDrift(anoesis::dsp::engine::Synth& s, float cents) noexcept
{
    auto& voices = s.voices();
    for (std::size_t i = 0; i < anoesis::dsp::engine::Synth::Allocator::maxVoices; ++i)
    {
        voices.voice(i).drift().setDepthCents(cents);
    }
}

/// The store an instance reads its defaults from: the one it was given, else
/// the user's, which the constructor made shared when none was given.
SettingsStore* chosenStore(SettingsStore* given, std::optional<juce::SharedResourcePointer<SettingsStore>>& shared)
{
    if (given != nullptr || !shared.has_value())
    {
        return given;
    }
    return &(*shared).get();
}

/// The system's clipboard, the process's one adapter.
anoesis::interop::Clipboard& systemClipboard()
{
    static SystemClipboard clipboard;
    return clipboard;
}

} // namespace

const anoesis::dsp::MinBlepTable& sharedMinBlepTable()
{
    static const anoesis::dsp::MinBlepTable table{anoesis::dsp::minBlepTaps};
    return table;
}

PluginProcessor::PluginProcessor() : PluginProcessor(Options{}) {}

PluginProcessor::PluginProcessor(Options options)
    : juce::AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      userStore(options.store == nullptr ? std::optional<juce::SharedResourcePointer<SettingsStore>>{std::in_place}
                                         : std::nullopt),
      store(chosenStore(options.store, userStore)),
      engineSeed(options.seed.has_value() ? *options.seed : drawSeed()),
      synth(std::make_unique<anoesis::dsp::engine::Synth>(sharedMinBlepTable(), engineSeed.load())),
      binding(*this, parameterSpecs()),
      outputs(parameterTable()),
      initialOutputs(parameterTable()),
      cells(initialCells(options.settings.value_or(store->defaults()))),
      feed(std::max(options.eventCapacity, parameterTable().outputs.size() + cellEventRoom + 1)),
      timeline(defaultHostValues(), options.pointCapacity, rampGrid),
      pickup(parameterTable().rows.size()),
      ccValues(parameterTable().rows.size(), 0.0f),
      ccTouched(parameterTable().rows.size(), 0),
      ccRows(parameterTable().rows.size(), 0),
      tellHost(parameterTable().rows.size()),
      lockSet(lockLayout()),
      loads(parameterTable().rows.size(), patchCells),
      loadOutputs(parameterTable()),
      link(parameterTable().rows.size()),
      programSwitch(banks::slots, parameterTable().rows.size(), patchCells),
      programReader(banks::layout().subBanks),
      clipboard(options.clipboard != nullptr ? options.clipboard : &systemClipboard()),
      ownReferences(banks::slots),
      randomDraws(actions::randomSeed(engineSeed.load()))
{
    for (const auto& [a, b] : ampEnvelopePairs())
    {
        (void)link.pair(a, b);
    }
    // A new instance's editor: the user's default scale.
    setEditorScale(store->defaultScale());
    // A new instance's locks: the user's defaults.
    (void)lockSet.setText(store->defaultLocks());
    // A MIDI program change's load, sized once: the audio thread fills it.
    programLoad.values.rows.assign(parameterTable().rows.size(), 0.0f);
    programLoad.values.cells.assign(patchCells, 0.0f);
    programLoad.rowMask.assign(parameterTable().rows.size(), 0);
    programLoad.cellMask.assign(patchCells, 0);
    // The AmpEnv link's rule for a selection on the audio thread, built here.
    presets::partAWins(std::span<float>{}, std::span<const float>{});
    // And its bank: the user's default bank file, its first slot playing.
    openDefaultBank();
    // The engine starts at the init patch, the table's defaults, which count
    // as sent, and at the cells' values: the settings, every menu at None.
    outputs.applyDefaults(*synth);
    applyCells(*synth);
    synth->setOversampling(factor());
    anoesis::interop::InstanceSeeds::hold(seed());
    // A shim making this instance takes its points here.
    shim::attachToCreatingShim(*this, *this);
    // The host told of CCs' moves, and learns saved, from the message
    // thread. Tests make processors with no message manager: they call
    // messageTick() themselves.
    if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
    {
        tick.startTimerHz(30);
    }
}

PluginProcessor::~PluginProcessor()
{
    tick.stopTimer();
    anoesis::interop::InstanceSeeds::release(seed());
}

anoesis::interop::Parameter& PluginProcessor::parameter(std::size_t row) const noexcept
{
    return binding.parameter(row);
}

void PluginProcessor::prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock)
{
    const auto maxBlock = static_cast<std::size_t>(std::max(maximumExpectedSamplesPerBlock, 1));
    spec = anoesis::dsp::ProcessSpec{
        .sampleRate = static_cast<float>(sampleRate),
        .maxBlockSize = maxBlock,
        .numChannels = 2,
    };
    // The factor in use: the host has said by now whether it renders offline.
    synth->setOversampling(factor());
    synth->prepare(spec.value_or(anoesis::dsp::ProcessSpec{}));
    // prepare() puts the engine's tempo back to 120 BPM: the host's is sent
    // again.
    transport.restart();
    timeline.prepare(maxBlock);
    fade.prepare(static_cast<std::size_t>(std::lround(fadeSeconds * std::max(sampleRate, 0.0))));
}

void PluginProcessor::reset()
{
    resetPending.store(true, std::memory_order_release);
}

void PluginProcessor::resetEngine() noexcept
{
    (*synth).reset();
    // reset() puts the engine's tempo back to 120 BPM too.
    transport.forgetTempo();
    ++resetCount;
}

void PluginProcessor::hostPoint(int index, int offset, float value, int ramp) noexcept
{
    if (index < 0)
    {
        return;
    }
    timeline.add({.row = static_cast<std::uint32_t>(index), .offset = offset, .value = value, .ramp = ramp});
    // Linked: the partner takes the same point. The host isn't told of it.
    if (const auto other = link.mirrorOf(static_cast<std::size_t>(index)))
    {
        timeline.add({.row = static_cast<std::uint32_t>(*other), .offset = offset, .value = value, .ramp = ramp});
    }
}

void PluginProcessor::addMidi(const juce::MidiMessage& m, int at) noexcept
{
    if (const auto e = toEngineMidi(m))
    {
        feed.add(static_cast<std::size_t>(std::max(at, 0)), midiEvent(*e));
    }
}

void PluginProcessor::takeControlChanges(const juce::MidiBuffer& midi) noexcept
{
    respondThisBlock = store->respondsToCcs();
    if (!respondThisBlock)
    {
        return;
    }
    const bool pickingUp = store->picksUp();
    auto& map = store->midiMap();
    const auto rowCount = parameterTable().rows.size();
    // A knob a CC set that has moved since (the host, the editor, a load)
    // waits to be picked up again.
    for (std::size_t r = 0; r < rowCount; ++r)
    {
        pickup.watch(r, binding.parameter(r).getValue());
    }
    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        if (!m.isController())
        {
            continue;
        }
        const int number = m.getControllerNumber();
        if (programReader.takes(number))
        {
            continue; // a bank select: not learnable, not mapped
        }
        const bool learned = map.learn(number);
        const auto t = map.target(number);
        if (t == midi::targetNumber(midi::Target::program))
        {
            programValue.store(m.getControllerValue(), std::memory_order_relaxed);
            continue;
        }
        if (t == midi::targetNumber(midi::Target::bank))
        {
            bankValue.store(m.getControllerValue(), std::memory_order_relaxed);
            continue;
        }
        if (t < 0 || std::cmp_greater_equal(t, rowCount))
        {
            continue;
        }
        const auto r = static_cast<std::size_t>(t);
        const auto& param = binding.parameter(r);
        const float v = anoesis::interop::hostValueForCc(param.spec(), m.getControllerValue());
        if (learned)
        {
            pickup.engage(r);
        }
        if (!pickup.takes(r, v, param.getValue(), pickingUp))
        {
            ++ccIgnoredCount;
            continue;
        }
        // The host's automation path: a step at the CC's sample.
        timeline.add({.row = static_cast<std::uint32_t>(r), .offset = meta.samplePosition, .value = v, .ramp = 0});
        pickup.moved(r, v);
        ccValues[r] = v;
        if (ccTouched[r] == 0)
        {
            ccTouched[r] = 1;
            ccRows[ccRowCount++] = static_cast<std::uint32_t>(r);
        }
        // Linked: the partner's point at the same sample, set and told as
        // the CC's own row is.
        if (const auto other = link.mirrorOf(r))
        {
            const auto o = *other;
            timeline.add({.row = static_cast<std::uint32_t>(o), .offset = meta.samplePosition, .value = v, .ramp = 0});
            ccValues[o] = v;
            if (ccTouched[o] == 0)
            {
                ccTouched[o] = 1;
                ccRows[ccRowCount++] = static_cast<std::uint32_t>(o);
            }
        }
        ++ccMoveCount;
    }
    // Each row at its last value, as a host's wrapper sets a row its points
    // moved; the host hears of it from the timer.
    for (std::size_t i = 0; i < ccRowCount; ++i)
    {
        const auto r = ccRows[i];
        ccTouched[r] = 0;
        binding.parameter(r).setValue(ccValues[r]);
        tellHost[r].store(1, std::memory_order_release);
    }
    ccRowCount = 0;
}

void PluginProcessor::forward(const juce::MidiMessage& m, int at) noexcept
{
    if (m.isController() && programReader.takes(m.getControllerNumber()))
    {
        return; // a bank select: not the engine's
    }
    if (respondThisBlock && m.isController())
    {
        const auto t = store->midiMap().target(m.getControllerNumber());
        if (t == midi::targetNumber(midi::Target::bend))
        {
            addMidi(juce::MidiMessage::pitchWheel(m.getChannel(), anoesis::interop::bendForCc(m.getControllerValue())),
                    at);
            return;
        }
        if (t != anoesis::interop::CcMap::none)
        {
            return; // a knob's, the program's or the bank's: not the engine's
        }
    }
    addMidi(m, at);
}

void PluginProcessor::messageTick()
{
    editorMidi.keys().retry();
    // A load no block has taken: the host isn't running the audio.
    if (loads.tick([this](const anoesis::interop::ResolvedLoad& l) { applyLoad(l, false); }))
    {
        ++timerLoads;
    }
    // A MIDI program change's bookkeeping: the edit it left, into the bank;
    // the host told of the program.
    {
        const std::scoped_lock guard{programAccess};
        const auto h = programSwitch.hold();
        collectKept();
    }
    if (programTold.exchange(false, std::memory_order_acq_rel))
    {
        updateHostDisplay(ChangeDetails().withProgramChanged(true));
    }
    for (std::size_t r = 0; r < tellHost.size(); ++r)
    {
        if (tellHost[r].exchange(0, std::memory_order_acq_rel) != 0)
        {
            binding.parameter(r).notifyHost();
        }
    }
    if (store->midiMap().takeLearned())
    {
        (void)store->saveMidiMap();
    }
}

void PluginProcessor::selectFromMidi(const juce::MidiBuffer& midi, bool held) noexcept
{
    programReader.setSwitches(
        {.programChanges = store->respondsToProgramChanges(), .bankSelect = store->readsBankSelect()});
    // The CCs learned to the program, the bank and the steps are CCs: read
    // only while CCs are.
    const bool ccs = store->respondsToCcs();
    const auto& map = std::as_const(*store).midiMap();
    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        if (m.isProgramChange())
        {
            (void)programReader.programChange(m.getProgramChangeNumber());
            continue;
        }
        if (!m.isController())
        {
            continue;
        }
        const int number = m.getControllerNumber();
        const int value = m.getControllerValue();
        if (programReader.controller(number, value) || !ccs)
        {
            continue;
        }
        const auto t = map.target(number);
        if (t == midi::targetNumber(midi::Target::program))
        {
            programReader.learnedProgram(value);
        }
        else if (t == midi::targetNumber(midi::Target::bank))
        {
            programReader.learnedBank(value);
        }
        else if (t == midi::targetNumber(midi::Target::programNext))
        {
            programReader.learnedStep(1, value);
        }
        else if (t == midi::targetNumber(midi::Target::programPrevious))
        {
            programReader.learnedStep(-1, value);
        }
    }
    const auto request = programReader.take();
    if (!request.has_value())
    {
        return;
    }
    // The message thread holds the bank (or a restore paused it): the
    // request waits a block.
    if (!held)
    {
        programReader.putBack(*request);
        return;
    }
    const auto slot = anoesis::interop::slotOf(banks::layout(), *request, programSwitch.playing());
    if (!slot.has_value())
    {
        return;
    }
    const auto done = programSwitch.select(
        *slot, [this](std::span<float> rows, std::span<float> c) { capturePatch(rows, c); },
        [](std::span<float> rows, std::span<const float> c) { presets::partAWins(rows, c); }, programLoad);
    if (done != anoesis::interop::ProgramSwitch::Selection::selected)
    {
        return;
    }
    // As a load the block takes: the engine set at once, the host told of
    // each row from the timer.
    applyLoad(programLoad, true);
    ++midiSelections;
    programTold.store(true, std::memory_order_release);
}

void PluginProcessor::releaseResources() {}

bool PluginProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    return layouts.inputBuses.isEmpty() && layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void PluginProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    const juce::ScopedNoDenormals noDenormals;
    {
        // The switch tried first and held across both: every load is posted
        // while the message thread holds it, so none is posted between the
        // take and a MIDI selection.
        const auto held = programSwitch.tryHold();
        // A whole-patch load, before anything reads the rows.
        if (loads.take([this](const anoesis::interop::ResolvedLoad& l) { applyLoad(l, true); }))
        {
            ++audioLoads;
        }
        // A MIDI program change: its load too, before the block, so it lands
        // at the block's start at any speed (docs/interop/program-change.md).
        selectFromMidi(midi, static_cast<bool>(held));
    }
    const auto n = static_cast<std::size_t>(buffer.getNumSamples());
    if (buffer.getNumChannels() < 2)
    {
        buffer.clear();
        timeline.skip(n);
        return;
    }
    // The editor's keyboard and wheels, at the block's start. Notes, the
    // bend and CC 1 are nothing to the program change reader or the CC map
    // (CC 1 is the engine's, never learned or mapped), so they go to the
    // engine alone, after the points at sample 0 and before the host's
    // MIDI, as if the host had sent them first.
    const auto& fromEditor = editorMidi.take();
    // The host's reset, deferred to here: everything stops.
    if (resetPending.exchange(false, std::memory_order_acquire))
    {
        resetEngine();
        fade.clear();
    }
    const std::array<float*, 2> channels{buffer.getWritePointer(0), buffer.getWritePointer(1)};
    feed.begin(*synth, anoesis::dsp::AudioBlock{channels.data(), channels.size(), n});
    // What the last rebuild set that the engine takes only as an event.
    for (std::size_t i = 0; i < startEventCount; ++i)
    {
        feed.add(0, startEvents[i]);
    }
    startEventCount = 0;

    // The host's time, once a block. A start, a loop and a locate reset the
    // engine, crossfaded; a stop releases the notes, leaving the tails.
    const auto position = anoesis::interop::TransportReader::position(getPlayHead());
    const auto events = transport.read(position, getSampleRate(), n);
    counts.starts += static_cast<std::size_t>(events.start);
    counts.stops += static_cast<std::size_t>(events.stop);
    counts.loops += static_cast<std::size_t>(events.loop);
    counts.locates += static_cast<std::size_t>(events.locate);
    if (events.start || events.loop || events.locate)
    {
        fade.capture(*synth);
        resetEngine();
    }
    if (events.stop)
    {
        for (std::uint8_t ch = 0; ch < 16; ++ch)
        {
            feed.add(
                0, midiEvent(
                       {.kind = anoesis::dsp::engine::MidiKind::controller, .channel = ch, .number = 123, .value = 0}));
        }
    }
    if (const auto bpm = transport.tempo(position))
    {
        anoesis::dsp::engine::EngineEvent e;
        e.kind = anoesis::dsp::engine::EventKind::tempo;
        e.bpm = *bpm;
        feed.add(0, e);
        hostBpm.store(*bpm, std::memory_order_relaxed);
        ++tempoCount;
    }

    // The interface state, the menus and the settings set since the last
    // block, at its start.
    drainCells();

    // The CCs the map gives rows, as the host's points (before the rows'
    // changes are drained: a row a CC moved takes its points).
    takeControlChanges(midi);

    // The rows changed without points (the editor, the host's own setting,
    // the host's automation where its points didn't fit), at the block's
    // start. Each changed row marks the outputs that read it; each output
    // whose value changed is one event. Linked, an edit's row (not a load's)
    // sets its partner, the host not told.
    binding.drain(
        [&](anoesis::interop::ParameterChange c)
        {
            if (const auto o = link.mirrorChange(binding, c.row); o.has_value() && !timeline.takesPoints(*o))
            {
                timeline.set(*o, binding.parameter(*o).getValue());
                outputs.receive(*o, binding.parameter(*o).value());
            }
            if (!timeline.takesPoints(c.row))
            {
                timeline.set(c.row, binding.parameter(c.row).getValue());
                outputs.receive(c.row, c.value);
            }
        });
    parameterEventCount = outputs.send([&](const anoesis::dsp::engine::EngineEvent& e) { feed.add(0, e); });

    // The host's points at their samples, the MIDI between: a parameter and
    // a note at the same sample, the parameter first.
    const auto& rows = parameterTable().rows;
    const auto values = timeline.build(n);
    auto meta = midi.begin();
    bool editorSent = false;
    const auto sendEditor = [&]
    {
        if (!editorSent)
        {
            for (const auto e : fromEditor)
            {
                forward(e.getMessage(), 0);
            }
            editorSent = true;
        }
    };
    for (std::size_t i = 0; i < values.size();)
    {
        const auto at = values[i].offset;
        if (at > 0)
        {
            sendEditor();
        }
        for (; meta != midi.end() && (*meta).samplePosition < at; ++meta)
        {
            forward((*meta).getMessage(), (*meta).samplePosition);
        }
        for (; i < values.size() && values[i].offset == at; ++i)
        {
            outputs.receive(values[i].row, rowValueOf(rows[values[i].row], values[i].value));
        }
        parameterEventCount += outputs.send([&](const anoesis::dsp::engine::EngineEvent& e)
                                            { feed.add(static_cast<std::size_t>(at), e); });
    }
    sendEditor();
    for (; meta != midi.end(); ++meta)
    {
        forward((*meta).getMessage(), (*meta).samplePosition);
    }
    feed.finish();
    fade.mix(channels[0], channels[1], n);

    // The readouts, whole, for the GUI's timer.
    const auto& meter = synth->meter();
    const auto& voices = synth->voices();
    readouts.publish(Readout{
        .left = meter.channel(0).reading(),
        .right = meter.channel(1).reading(),
        .overLeft = meter.channel(0).over(),
        .overRight = meter.channel(1).over(),
        .activeVoices = static_cast<std::uint32_t>(voices.activeVoices()),
        .maximumVoices = static_cast<std::uint32_t>(voices.maximumVoices()),
        .activeNotes = static_cast<std::uint32_t>(voices.activeNotes()),
        .block = ++blockCount,
    });

    // Any channel past the two the engine writes is silent.
    for (int ch = 2; ch < buffer.getNumChannels(); ++ch)
    {
        buffer.clear(ch, 0, buffer.getNumSamples());
    }
}

void PluginProcessor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    timeline.skip(static_cast<std::size_t>(buffer.getNumSamples()));
    juce::AudioProcessor::processBlockBypassed(buffer, midi);
}

juce::AudioProcessorEditor* PluginProcessor::createEditor()
{
    // JUCE's API transfers ownership of a raw pointer to the caller.
    return new PluginEditor(*this); // NOLINT(cppcoreguidelines-owning-memory)
}

bool PluginProcessor::hasEditor() const
{
    return true;
}

const juce::String PluginProcessor::getName() const
{
    return info::productName;
}

bool PluginProcessor::acceptsMidi() const
{
    return true;
}

bool PluginProcessor::producesMidi() const
{
    return false;
}

bool PluginProcessor::isMidiEffect() const
{
    return false;
}

double PluginProcessor::getTailLengthSeconds() const
{
    // The current patch's own tail (M1.12 task 1, decided 2026-12-14;
    // docs/plugin/host-contract.md#as-built): from the rows as they are now,
    // each output the tail reads through its law, at the tempo the host last
    // gave. Any thread: the rows and the tempo are atomics; no allocation.
    TailPatch patch;
    for (const auto& o : parameterTable().outputs)
    {
        if (!TailPatch::reads(o.param))
        {
            continue;
        }
        const float a = binding.parameter(static_cast<std::size_t>(o.a)).value();
        const float b = o.b >= 0 ? binding.parameter(static_cast<std::size_t>(o.b)).value() : 0.0f;
        patch.set(o.param, o.index, o.law(a, b));
    }
    return tailSeconds(patch, hostBpm.load(std::memory_order_relaxed));
}

// ---------------------------------------------------------------------------
// Banks and the host's programs (docs/interop/banks.md#as-built).

namespace
{

PluginProcessor::BankReport reportOf(const anoesis::interop::BankLoad& read)
{
    return PluginProcessor::BankReport{
        .found = read.bank.has_value(),
        .refusedSlots = read.refusedSlots,
        .error = read.error,
        .newerPresets = read.newerPresets,
        .newer = read.newer,
        .skipped = read.unknown,
    };
}

/// A bank not read, and why (empty: none was named).
PluginProcessor::BankReport notRead(std::string error)
{
    return PluginProcessor::BankReport{
        .found = false,
        .refusedSlots = {},
        .error = std::move(error),
        .newerPresets = 0,
        .newer = false,
        .skipped = 0,
    };
}

/// A bank file's name without its folder or extension, from a path this
/// system or another wrote; empty for none.
std::string bankFileName(const std::string& path)
{
    const auto text = juce::String::fromUTF8(path.data(), static_cast<int>(path.size()));
    auto name = text.fromLastOccurrenceOf("/", false, false).fromLastOccurrenceOf("\\", false, false);
    const auto extension = juce::String{std::string{brutalis::banks::extension}};
    if (name.endsWithIgnoreCase(extension))
    {
        name = name.dropLastCharacters(extension.length());
    }
    return name.toStdString();
}

/// The read's bank, shared with the read (never changed).
std::shared_ptr<const anoesis::interop::Bank> bankOf(const std::shared_ptr<const anoesis::interop::BankLoad>& read)
{
    if (read == nullptr || !read->bank.has_value())
    {
        return nullptr;
    }
    return {read, std::addressof(read->bank.value())};
}

} // namespace

int PluginProcessor::getNumPrograms()
{
    // Fixed for the instance's life: JUCE's VST3 program parameter has one
    // step per program, made once.
    return static_cast<int>(banks::slots);
}

int PluginProcessor::getCurrentProgram()
{
    return static_cast<int>(currentProgram());
}

void PluginProcessor::setCurrentProgram(int index)
{
    // The host's own selection: it knows, so it isn't told (JUCE's VST3
    // controller would echo it as a gesture on the program parameter).
    if (index >= 0)
    {
        (void)select(static_cast<std::size_t>(index), false);
    }
}

const juce::String PluginProcessor::getProgramName(int index)
{
    return index < 0 ? juce::String{} : juce::String{programName(static_cast<std::size_t>(index))};
}

void PluginProcessor::changeProgramName(int index, const juce::String& newName)
{
    if (index >= 0)
    {
        (void)renameProgram(static_cast<std::size_t>(index), newName.toStdString());
    }
}

std::size_t PluginProcessor::currentProgram() const noexcept
{
    return programSwitch.playing();
}

std::string PluginProcessor::programName(std::size_t slot) const
{
    const std::scoped_lock guard{programAccess};
    return slot < programs.presets.size() ? programs.presets[slot].meta.name : std::string{};
}

void PluginProcessor::keepEdit(bool drop)
{
    // A load no block has taken: the rows are still the patch before it, not
    // the slot's, so there is nothing of the slot's to keep. A selection
    // drops it (its own load replaces it); a save leaves it to play.
    const bool waited = drop ? loads.drop() : !loads.settled();
    const auto slot = programSwitch.playing();
    if (!waited && slot < programs.presets.size())
    {
        auto p = patch();
        programSwitch.setSlot(slot, p);
        programs.presets[slot].patch = std::move(p);
    }
}

void PluginProcessor::collectKept() const
{
    (void)programSwitch.collect(
        [this](std::size_t slot, std::span<const float> rows, std::span<const float> c)
        {
            if (slot < programs.presets.size())
            {
                auto& p = programs.presets[slot].patch;
                p.rows.assign(rows.begin(), rows.end());
                p.cells.assign(c.begin(), c.end());
            }
        });
}

void PluginProcessor::publishBank()
{
    for (std::size_t s = 0; s < programs.presets.size(); ++s)
    {
        programSwitch.setSlot(s, programs.presets[s].patch);
    }
    programSwitch.setLocks(locks());
}

bool PluginProcessor::select(std::size_t slot, bool notifyHost)
{
    {
        const std::scoped_lock guard{programAccess};
        // The audio thread selects nothing meanwhile: the edit kept, the slot
        // and the load posted change together.
        const auto h = programSwitch.hold();
        if (slot >= programs.presets.size() || slot == programSwitch.playing())
        {
            return false;
        }
        collectKept();
        keepEdit(true);
        programSwitch.setPlaying(slot);
        post(presets::partAWins(programs.presets[slot].patch));
    }
    if (notifyHost)
    {
        updateHostDisplay(ChangeDetails().withProgramChanged(true));
    }
    return true;
}

bool PluginProcessor::selectProgram(std::size_t slot)
{
    return select(slot, true);
}

bool PluginProcessor::nextProgram()
{
    return selectProgram(anoesis::interop::stepSlot(banks::layout(), currentProgram(), 1));
}

bool PluginProcessor::previousProgram()
{
    return selectProgram(anoesis::interop::stepSlot(banks::layout(), currentProgram(), -1));
}

std::optional<std::size_t> PluginProcessor::findProgram(std::string_view name) const
{
    const std::scoped_lock guard{programAccess};
    return anoesis::interop::findPreset(programs, name);
}

bool PluginProcessor::renameProgram(std::size_t slot, std::string_view name)
{
    const auto kept = anoesis::interop::presetName(name);
    if (!kept.has_value())
    {
        return false;
    }
    bool current = false;
    {
        const std::scoped_lock guard{programAccess};
        if (slot >= programs.presets.size())
        {
            return false;
        }
        programs.presets[slot].meta.name = *kept;
        current = slot == programSwitch.playing();
    }
    if (current)
    {
        // AU's present preset carries the name.
        updateHostDisplay(ChangeDetails().withProgramChanged(true));
    }
    return true;
}

anoesis::interop::Bank PluginProcessor::bank() const
{
    const std::scoped_lock guard{programAccess};
    const auto h = programSwitch.hold();
    collectKept();
    return programs;
}

juce::File PluginProcessor::bankFile() const
{
    const std::scoped_lock guard{programAccess};
    // A path another system wrote (a session from Windows on a Mac) is no
    // file here.
    const auto path = juce::String::fromUTF8(programPath.data(), static_cast<int>(programPath.size()));
    return juce::File::isAbsolutePath(path) ? juce::File{path} : juce::File{};
}

PluginProcessor::BankReport PluginProcessor::lastBankLoad() const
{
    const std::scoped_lock guard{programAccess};
    return bankReport;
}

std::optional<PluginProcessor::BankNews> PluginProcessor::takeBankNews()
{
    const std::scoped_lock guard{programAccess};
    // A bank loaded, restored or saved since makes it stale.
    std::optional<BankNews> news;
    if (bankNewsEpoch == bankEpoch)
    {
        news = std::move(bankNews);
    }
    bankNews.reset();
    return news;
}

int PluginProcessor::factoryBankVersion() const
{
    const std::scoped_lock guard{programAccess};
    return programFactory;
}

PluginProcessor::BankReport PluginProcessor::loadBank(const juce::File& file)
{
    const auto read = bankCache->read(file);
    const auto base = bankOf(read);
    const auto report = reportOf(*read);
    if (base == nullptr)
    {
        return report;
    }
    {
        const std::scoped_lock guard{programAccess};
        const auto h = programSwitch.hold();
        // The old bank's edits go with it (a MIDI program change's too), and
        // a selection not yet taken.
        (void)loads.drop();
        programs = *base;
        programBase = base;
        clearReferences();
        programPath = file.getFullPathName().toStdString();
        programFactory = 0;
        bankReport = report;
        ++bankEpoch;
        publishBank();
        post(presets::partAWins(programs.presets[programSwitch.playing()].patch));
    }
    updateHostDisplay(ChangeDetails().withProgramChanged(true));
    return report;
}

bool PluginProcessor::saveBank(const juce::File& file)
{
    const auto saved = bankToSave();
    return writeBank(file, *saved.bank) && bankWritten(file, saved);
}

PluginProcessor::BankSave PluginProcessor::bankToSave()
{
    const std::scoped_lock guard{programAccess};
    const auto h = programSwitch.hold();
    collectKept();
    keepEdit(false);
    return {.bank = std::make_shared<const anoesis::interop::Bank>(programs), .epoch = bankEpoch};
}

bool PluginProcessor::writeBank(const juce::File& file, const anoesis::interop::Bank& bank)
{
    const auto text = anoesis::interop::encodeBank(banks::layout(), presets::layout(), bank);
    return anoesis::interop::replaceFileAtomically(file, {text.data(), text.size()});
}

bool PluginProcessor::bankWritten(const juce::File& file, const BankSave& saved)
{
    // The file changed, whoever's bank it is now.
    bankCache->forget(file);
    const std::scoped_lock guard{programAccess};
    if (saved.bank == nullptr || saved.epoch != bankEpoch)
    {
        return false;
    }
    programPath = file.getFullPathName().toStdString();
    programFactory = 0;
    programBase = saved.bank;
    clearReferences();
    bankReport = BankReport{
        .found = true,
        .refusedSlots = {},
        .error = {},
        .newerPresets = 0,
        .newer = false,
        .skipped = 0,
    };
    ++bankEpoch;
    return true;
}

anoesis::interop::PresetMetadata PluginProcessor::programMeta(std::size_t slot) const
{
    const std::scoped_lock guard{programAccess};
    return slot < programs.presets.size() ? programs.presets[slot].meta : anoesis::interop::PresetMetadata{};
}

bool PluginProcessor::savePresetFile(const juce::File& file) const
{
    const auto text = savePreset(programMeta(currentProgram()));
    return anoesis::interop::replaceFileAtomically(file, {text.data(), text.size()});
}

std::vector<anoesis::interop::PresetLoad> PluginProcessor::readPresetFiles(std::span<const juce::File> files)
{
    // Each file read whole, at most one byte past a preset's limit.
    std::vector<std::string> texts;
    texts.reserve(files.size());
    for (const auto& f : files)
    {
        juce::FileInputStream in{f};
        juce::MemoryBlock block;
        if (in.openedOk())
        {
            (void)in.readIntoMemoryBlock(block,
                                         static_cast<juce::pointer_sized_int>(anoesis::interop::maxPresetBytes + 1));
        }
        texts.emplace_back(static_cast<const char*>(block.getData()), block.getSize());
    }
    std::vector<std::span<const char>> bytes;
    bytes.reserve(texts.size());
    for (const auto& t : texts)
    {
        bytes.emplace_back(t.data(), t.size());
    }
    return anoesis::interop::decodePresets(presets::layout(), bytes, presets::migrations());
}

std::vector<juce::File> PluginProcessor::presetFilesIn(const juce::File& folder)
{
    auto found =
        folder.findChildFiles(juce::File::findFiles, false, "*" + juce::String{std::string{presets::extension}});
    std::vector<juce::File> files{found.begin(), found.end()};
    std::ranges::sort(
        files, [](const juce::File& a, const juce::File& b)
        { return anoesis::interop::naturalLess(a.getFileName().toStdString(), b.getFileName().toStdString()); });
    return files;
}

anoesis::interop::FilesLoad PluginProcessor::importPresets(const juce::File& folder)
{
    return loadPresetFiles(presetFilesIn(folder));
}

std::size_t PluginProcessor::exportPresets(const anoesis::interop::Bank& bank, const juce::File& folder)
{
    if (!folder.createDirectory())
    {
        return 0;
    }
    const auto init = anoesis::interop::initPreset(presets::layout());
    std::size_t written = 0;
    for (std::size_t s = 0; s < bank.presets.size(); ++s)
    {
        const auto& preset = bank.presets[s];
        if (anoesis::interop::samePreset(preset, init))
        {
            continue;
        }
        const auto name =
            juce::String(s + 1).paddedLeft('0', 3) + " " + juce::String(presets::fileName(preset.meta.name));
        const auto text = anoesis::interop::encodePreset(presets::layout(), preset);
        if (anoesis::interop::replaceFileAtomically(folder.getChildFile(name), {text.data(), text.size()}))
        {
            ++written;
        }
    }
    return written;
}

void PluginProcessor::loadFactoryBank()
{
    auto factory = banks::factoryBank(banks::factoryVersion);
    {
        const std::scoped_lock guard{programAccess};
        const auto h = programSwitch.hold();
        // As loadBank(): the old bank's edits go with it.
        (void)loads.drop();
        programBase = factory != nullptr ? std::move(factory) : banks::initBank();
        programs = *programBase;
        clearReferences();
        programPath.clear();
        programFactory = banks::factoryVersion;
        bankReport = notRead({});
        ++bankEpoch;
        publishBank();
        post(presets::partAWins(programs.presets[programSwitch.playing()].patch));
    }
    updateHostDisplay(ChangeDetails().withProgramChanged(true));
}

void PluginProcessor::readBank(const juce::File& file) const
{
    (void)bankCache->read(file);
}

anoesis::interop::FilesLoad PluginProcessor::loadPresetFiles(std::span<const juce::File> files)
{
    return placePresets(readPresetFiles(files));
}

anoesis::interop::FilesLoad PluginProcessor::placePresets(std::vector<anoesis::interop::PresetLoad> read)
{
    anoesis::interop::FilesLoad done;
    {
        const std::scoped_lock guard{programAccess};
        const auto h = programSwitch.hold();
        collectKept();
        const auto current = programSwitch.playing();
        const auto last = std::min(programs.presets.size(), current + read.size());
        const std::vector before(programs.presets.begin() + static_cast<std::ptrdiff_t>(current),
                                 programs.presets.begin() + static_cast<std::ptrdiff_t>(last));
        done = anoesis::interop::placePresets(programs, current, std::move(read));
        for (auto s = current; s < last; ++s)
        {
            if (!anoesis::interop::samePreset(before[s - current], programs.presets[s]))
            {
                setReference(s, programs.presets[s]);
            }
        }
        publishBank();
        if (!before.empty() && !anoesis::interop::samePreset(before.front(), programs.presets[current]))
        {
            post(presets::partAWins(programs.presets[current].patch));
        }
    }
    return done;
}

std::vector<juce::File> PluginProcessor::bankFiles() const
{
    auto found = banks::banksFolder(*store).findChildFiles(juce::File::findFiles, false,
                                                           "*" + juce::String{std::string{banks::extension}});
    std::vector<juce::File> files{found.begin(), found.end()};
    std::ranges::sort(
        files, [](const juce::File& a, const juce::File& b)
        { return anoesis::interop::naturalLess(a.getFileName().toStdString(), b.getFileName().toStdString()); });
    return files;
}

void PluginProcessor::openDefaultBank()
{
    namespace io = anoesis::interop;
    const auto path = store->defaultBank();
    std::shared_ptr<const io::Bank> base;
    BankReport report;
    if (!path.empty())
    {
        const auto text = juce::String::fromUTF8(path.data(), static_cast<int>(path.size()));
        const auto read = juce::File::isAbsolutePath(text) ? bankCache->read(juce::File{text}) : nullptr;
        report = read == nullptr ? notRead("missing") : reportOf(*read);
        base = bankOf(read);
    }
    const bool found = base != nullptr;
    // None named, or none read: the factory bank (M1.10 task 5), whose first
    // slot is the init patch the instance holds, so nothing is posted.
    auto factory = found ? nullptr : banks::factoryBank(banks::factoryVersion);
    const bool onFactory = factory != nullptr;
    const std::scoped_lock guard{programAccess};
    const auto h = programSwitch.hold();
    if (found)
    {
        programBase = std::move(base);
    }
    else
    {
        programBase = onFactory ? std::move(factory) : banks::initBank();
    }
    programs = *programBase;
    clearReferences();
    programPath = found ? path : std::string{};
    programFactory = onFactory ? banks::factoryVersion : 0;
    programSwitch.setPlaying(0);
    bankReport = std::move(report);
    ++bankEpoch;
    bankNews = BankNews{.report = bankReport, .bank = bankFileName(path), .restored = false};
    bankNewsEpoch = bankEpoch;
    publishBank();
    if (found)
    {
        post(presets::partAWins(programs.presets.front().patch));
    }
}

// ---------------------------------------------------------------------------
// Outside the host's parameters (docs/interop/session-state.md#as-built).

std::size_t PluginProcessor::factor() const noexcept
{
    const auto c = isNonRealtime() ? Cell::render : Cell::realtime;
    return static_cast<std::size_t>(cells.get(cellIndex(c)));
}

void PluginProcessor::applyCells(anoesis::dsp::engine::Synth& s) const noexcept
{
    using anoesis::dsp::engine::Param;
    s.setImmediately(Param::solo, cells.get(cellIndex(Cell::solo)));
    s.setImmediately(Param::partSelect, 0.0f, partOf(cells.get(cellIndex(Cell::partSelect))));
    s.setImmediately(Param::masterTune, cells.get(cellIndex(Cell::masterTune)));
    applyDrift(s, cells.get(cellIndex(Cell::drift)));
    for (std::size_t slot = 0; slot < destinationMenus; ++slot)
    {
        s.setImmediately(Param::routeDestination, cells.get(cellIndex(Cell::destination, slot)),
                         static_cast<std::uint8_t>(slot));
    }
    for (std::size_t m = 0; m < miscMenus; ++m)
    {
        const float v = cells.get(cellIndex(Cell::miscSource, m));
        const auto slot = firstMiscSlot + (2 * m);
        s.setImmediately(Param::routeSource, v, static_cast<std::uint8_t>(slot));
        s.setImmediately(Param::routeSource, v, static_cast<std::uint8_t>(slot + 1));
    }
}

void PluginProcessor::drainCells() noexcept
{
    using anoesis::dsp::engine::Param;
    cellEventCount = 0;
    const auto add = [&](Param p, float v, std::size_t index)
    {
        feed.add(0, parameterEvent(p, v, index));
        ++cellEventCount;
    };
    cells.drain(
        [&](std::size_t c, float v)
        {
            const auto firstDestination = cellIndex(Cell::destination);
            const auto firstMisc = cellIndex(Cell::miscSource);
            if (c == cellIndex(Cell::solo))
            {
                add(Param::solo, v, 0);
            }
            else if (c == cellIndex(Cell::partSelect))
            {
                add(Param::partSelect, 0.0f, partOf(v));
            }
            else if (c == cellIndex(Cell::masterTune))
            {
                add(Param::masterTune, v, 0);
            }
            else if (c == cellIndex(Cell::drift))
            {
                // Drift has no Param: the voices take it before the block.
                applyDrift(*synth, v);
            }
            else if (c >= firstDestination && c < firstDestination + destinationMenus)
            {
                add(Param::routeDestination, v, c - firstDestination);
            }
            else if (c >= firstMisc && c < firstMisc + miscMenus)
            {
                const auto slot = firstMiscSlot + (2 * (c - firstMisc));
                add(Param::routeSource, v, slot);
                add(Param::routeSource, v, slot + 1);
            }
            // The step page is the interface's alone; a factor is taken by a
            // rebuild or the next prepareToPlay().
        });
}

void PluginProcessor::setSolo(bool on) noexcept
{
    cells.set(cellIndex(Cell::solo), on ? 1.0f : 0.0f);
}

void PluginProcessor::selectPart(std::size_t part) noexcept
{
    cells.set(cellIndex(Cell::partSelect), static_cast<float>(std::min<std::size_t>(part, 1)));
}

void PluginProcessor::showStepPage(std::size_t page) noexcept
{
    cells.set(cellIndex(Cell::stepPage), static_cast<float>(std::min<std::size_t>(page, 1)));
}

void PluginProcessor::showDeckPage(std::size_t page) noexcept
{
    cells.set(cellIndex(Cell::deckPage), static_cast<float>(std::min(page, deckPageCount - 1)));
}

std::size_t PluginProcessor::deckPage() const noexcept
{
    return static_cast<std::size_t>(cells.get(cellIndex(Cell::deckPage)));
}

bool PluginProcessor::cutoffInHz() const
{
    return store->cutoffInHz();
}

bool PluginProcessor::setCutoffInHz(bool on)
{
    return store->setCutoffInHz(on);
}

void PluginProcessor::showKeyboard(bool shown) noexcept
{
    cells.set(cellIndex(Cell::keyboardHidden), shown ? 0.0f : 1.0f);
}

void PluginProcessor::setDestination(std::size_t slot, anoesis::dsp::modulation::Destination d) noexcept
{
    if (slot < destinationMenus && static_cast<std::size_t>(d) < menus::destinationKeys.size())
    {
        cells.set(cellIndex(Cell::destination, slot), static_cast<float>(d));
    }
}

void PluginProcessor::setMiscSource(std::size_t misc, anoesis::dsp::modulation::Source s) noexcept
{
    if (misc < miscMenus && static_cast<std::size_t>(s) < menus::sourceKeys.size())
    {
        cells.set(cellIndex(Cell::miscSource, misc), static_cast<float>(s));
    }
}

bool PluginProcessor::solo() const noexcept
{
    return cells.get(cellIndex(Cell::solo)) >= 0.5f;
}

std::size_t PluginProcessor::selectedPart() const noexcept
{
    return partOf(cells.get(cellIndex(Cell::partSelect)));
}

std::size_t PluginProcessor::stepPage() const noexcept
{
    return static_cast<std::size_t>(cells.get(cellIndex(Cell::stepPage)));
}

bool PluginProcessor::keyboardShown() const noexcept
{
    return cells.get(cellIndex(Cell::keyboardHidden)) < 0.5f;
}

void PluginProcessor::setEditorScale(float scale)
{
    cells.set(cellIndex(Cell::scale), editorScales().clamp(scale));
}

float PluginProcessor::editorScale() const noexcept
{
    return cells.get(cellIndex(Cell::scale));
}

bool PluginProcessor::saveScaleAsDefault()
{
    return store->saveDefaultScale(editorScale());
}

anoesis::dsp::modulation::Destination PluginProcessor::destination(std::size_t slot) const noexcept
{
    return static_cast<anoesis::dsp::modulation::Destination>(
        static_cast<int>(cells.get(cellIndex(Cell::destination, slot))));
}

anoesis::dsp::modulation::Source PluginProcessor::miscSource(std::size_t misc) const noexcept
{
    return static_cast<anoesis::dsp::modulation::Source>(
        static_cast<int>(cells.get(cellIndex(Cell::miscSource, misc))));
}

InstanceSettings PluginProcessor::settings() const noexcept
{
    return InstanceSettings{
        .masterTuneHz = cells.get(cellIndex(Cell::masterTune)),
        .driftCents = cells.get(cellIndex(Cell::drift)),
        .realtime = static_cast<std::uint32_t>(cells.get(cellIndex(Cell::realtime))),
        .render = static_cast<std::uint32_t>(cells.get(cellIndex(Cell::render))),
    };
}

void PluginProcessor::setSettingCells(const InstanceSettings& s) noexcept
{
    const auto v = sanitised(s);
    cells.set(cellIndex(Cell::masterTune), v.masterTuneHz);
    cells.set(cellIndex(Cell::drift), v.driftCents);
    cells.set(cellIndex(Cell::realtime), static_cast<float>(v.realtime));
    cells.set(cellIndex(Cell::render), static_cast<float>(v.render));
}

void PluginProcessor::setSettings(const InstanceSettings& s)
{
    const auto before = factor();
    setSettingCells(s);
    if (factor() != before && spec.has_value())
    {
        rebuildEngine(seed());
    }
}

bool PluginProcessor::saveSettingsAsDefault()
{
    return store->saveDefaults(settings());
}

void PluginProcessor::rebuildEngine(std::uint64_t newSeed)
{
    // No block runs from here until the resume: JUCE's wrappers render under
    // the callback lock and output silence while suspended. The audio
    // thread's objects are this thread's meanwhile.
    suspendProcessing(true);
    auto fresh = std::make_unique<anoesis::dsp::engine::Synth>(sharedMinBlepTable(), newSeed);
    outputs.applyDefaults(*fresh);
    applyCells(*fresh);
    fresh->setOversampling(factor());
    if (spec.has_value())
    {
        fresh->prepare(spec.value_or(anoesis::dsp::ProcessSpec{}));
    }
    // Every row as its parameter holds it now, after prepare() as a running
    // engine takes them: the engine is at the session's values at once, and
    // the next block finds nothing changed.
    const auto& table = parameterTable();
    for (std::size_t r = 0; r < table.rows.size(); ++r)
    {
        outputs.receive(r, binding.parameter(r).value());
    }
    outputs.send([](const anoesis::dsp::engine::EngineEvent&) {});
    // Only the outputs away from the init patch, as a running engine has
    // received them: setting the others again moves the output by a rounding.
    startEventCount = 0;
    for (std::size_t i = 0; i < table.outputs.size(); ++i)
    {
        if (!sameFloat(outputs.sentValue(i), initialOutputs.sentValue(i)))
        {
            const auto& o = table.outputs[i];
            fresh->setImmediately(o.param, outputs.sentValue(i), o.index);
            // The arpeggiator's switch, as the next block's first event: set
            // here alone, the engine would take it at its next reset, and a
            // reopened project would play without it until the transport
            // started (docs/interop/locking.md#what-the-build-found).
            if (takesEffectAtReset(o.param) && startEventCount < startEvents.size())
            {
                startEvents[startEventCount++] = parameterEvent(o.param, outputs.sentValue(i), o.index);
            }
        }
    }
    std::swap(synth, fresh);
    anoesis::interop::InstanceSeeds::move(seed(), newSeed);
    engineSeed.store(newSeed, std::memory_order_relaxed);
    // The new engine plays at 120 BPM until it hears the host's tempo; a fade
    // of the old engine has nothing to add.
    transport.forgetTempo();
    fade.clear();
    ++rebuildCount;
    suspendProcessing(false);
    // The old engine is freed here, on this thread.
}

void PluginProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    namespace io = anoesis::interop;
    io::SessionState state;
    state.version = session::version;
    state.add(std::string{session::engineSection}).addText(std::string{session::seedName}, session::seedText(seed()));

    // The bank: its file, the program, and the slots this instance changed
    // from the file's (docs/interop/banks.md#as-built).
    io::Preset current;
    std::string path;
    int factory = 0;
    std::size_t slot = 0;
    io::SessionSection held;
    std::optional<io::SessionSection> references;
    {
        const std::scoped_lock guard{programAccess};
        const auto h = programSwitch.hold();
        // The edits a MIDI program change left, in their slots.
        collectKept();
        slot = programSwitch.playing();
        path = programPath;
        factory = programFactory;
        current.meta = programs.presets[slot].meta;
        held = io::bankSection(banks::layout(), presets::layout(), programs, io::changedSlots(programs, *programBase));
        references = referencesSection();
    }
    // The patch as a preset (task 1's format), under its slot's metadata:
    // every row's host value, every menu by key, the link. A load no block
    // has taken yet (a program just selected, a preset just loaded) is what
    // the next block plays, so the session holds it over the rows
    // (docs/plugin/validators-and-state.md#as-built, decision 4).
    current.patch = patch();
    {
        const std::scoped_lock guard{lockAccess};
        (void)loads.overlay(current.patch);
    }
    auto preset = io::presetSection(presets::layout(), current);
    // A row a host left between its steps (automation, pluginval's random
    // values) is no preset's value: the preset snaps it, and a menu's is its
    // key. Each such row's host value exactly, in the rows section, so the
    // session reads back to the bit; none for a patch a preset holds whole.
    const auto readBack = io::presetFromSection(presets::layout(), preset, presets::migrations());
    const auto back = readBack.preset.value_or(io::Preset{}).patch.rows;
    io::SessionSection exact{.name = std::string{session::rowsSection}, .entries = {}, .children = {}};
    const auto& rows = parameterTable().rows;
    for (std::size_t r = 0; r < rows.size() && r < current.patch.rows.size(); ++r)
    {
        const float host = current.patch.rows[r];
        if (r >= back.size() || std::bit_cast<std::uint32_t>(back[r]) != std::bit_cast<std::uint32_t>(host))
        {
            exact.addNumber(std::string{rows[r].id}, static_cast<double>(host));
        }
    }
    state.sections.push_back(std::move(preset));
    if (!exact.entries.empty())
    {
        state.sections.push_back(std::move(exact));
    }

    auto& ui = state.add(std::string{session::interfaceSection});
    ui.addNumber(std::string{session::soloName}, static_cast<double>(cells.get(cellIndex(Cell::solo))));
    ui.addNumber(std::string{session::partName}, static_cast<double>(cells.get(cellIndex(Cell::partSelect))));
    ui.addNumber(std::string{session::pageName}, static_cast<double>(cells.get(cellIndex(Cell::stepPage))));
    ui.addNumber(std::string{session::keyboardName}, keyboardShown() ? 0.0 : 1.0);
    ui.addNumber(std::string{session::scaleName}, static_cast<double>(editorScale()));
    ui.addNumber(std::string{session::deckPageName}, static_cast<double>(deckPage()));

    const auto s = settings();
    auto& own = state.add(std::string{session::settingsSection});
    own.addNumber(std::string{session::tuneName}, static_cast<double>(s.masterTuneHz));
    own.addNumber(std::string{session::driftName}, static_cast<double>(s.driftCents));
    own.addNumber(std::string{session::realtimeName}, static_cast<double>(s.realtime));
    own.addNumber(std::string{session::renderName}, static_cast<double>(s.render));

    // The locks as the scopes chosen, by name; an empty section is none.
    auto& lockSection = state.add(std::string{locking::section});
    for (auto& name : locks().names())
    {
        lockSection.addNumber(std::move(name), 1.0);
    }

    auto& program = state.add(std::string{session::programSection});
    program.addText(std::string{session::bankFileName}, path);
    program.addNumber(std::string{session::programNumberName}, static_cast<double>(slot + 1));
    if (factory != 0)
    {
        program.addNumber(std::string{session::factoryBankName}, static_cast<double>(factory));
    }
    state.sections.push_back(std::move(held));
    if (references.has_value())
    {
        state.sections.push_back(std::move(*references));
    }

    destData = io::encodeSession(state, session::root);
}

void PluginProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    const auto state =
        anoesis::interop::decodeSession(data, static_cast<std::size_t>(std::max(sizeInBytes, 0)), session::root);
    // Data that isn't a session changes nothing.
    if (state.has_value() && state->version >= 1)
    {
        restore(*state);
    }
}

void PluginProcessor::restore(const anoesis::interop::SessionState& state)
{
    // MIDI program changes wait while the rows, the bank and the slot are
    // restored (the host may call back as each row is set: nothing is held).
    const auto paused = programSwitch.pause();
    // A load no block has taken (a program selected just before) would land
    // after the restore and overwrite it: dropped.
    (void)loads.drop();
    loadReport = {};
    // The patch: a preset since version 2; the rows and menus as sections
    // of their own before.
    if (const auto* preset = state.find(presets::root))
    {
        restorePatch(*preset, state.find(session::rowsSection));
    }
    else
    {
        restoreSections(state);
    }

    // The interface as it was left, Solo included.
    bool soloOn = false;
    std::size_t part = 0;
    std::size_t page = 0;
    bool keyboardOn = true;
    // A session from before the deck's page was kept: the first.
    std::size_t deck = 0;
    // A session from before the scale was kept: the user's default.
    float scale = store->defaultScale();
    if (const auto* section = state.find(session::interfaceSection))
    {
        for (const auto& e : section->entries)
        {
            const auto v = static_cast<float>(section->number(e.name).value_or(0.0));
            if (e.name == session::soloName)
            {
                soloOn = v >= 0.5f;
            }
            else if (e.name == session::partName)
            {
                part = partOf(v);
            }
            else if (e.name == session::pageName)
            {
                page = (v >= 0.5f) ? 1 : 0;
            }
            else if (e.name == session::keyboardName)
            {
                keyboardOn = v < 0.5f;
            }
            else if (e.name == session::scaleName)
            {
                scale = static_cast<float>(section->number(e.name).value_or(static_cast<double>(scale)));
            }
            else if (e.name == session::deckPageName)
            {
                // Kept in the deck; a negative or a non-number the first.
                const auto last = static_cast<float>(deckPageCount - 1);
                deck = std::isfinite(v) && v > 0.0f ? static_cast<std::size_t>(std::lround(std::min(v, last))) : 0;
            }
            else
            {
                ++loadReport.unknown;
            }
        }
    }
    setSolo(soloOn);
    selectPart(part);
    showStepPage(page);
    showDeckPage(deck);
    showKeyboard(keyboardOn);
    setEditorScale(scale);

    // The session's own settings; one it doesn't hold keeps the instance's.
    auto s = settings();
    if (const auto* section = state.find(session::settingsSection))
    {
        for (const auto& e : section->entries)
        {
            const auto v = section->number(e.name);
            const bool known = e.name == session::tuneName || e.name == session::driftName ||
                               e.name == session::realtimeName || e.name == session::renderName;
            if (!known || !v.has_value())
            {
                ++loadReport.unknown;
                continue;
            }
            if (e.name == session::tuneName)
            {
                s.masterTuneHz = static_cast<float>(v.value_or(0.0));
            }
            else if (e.name == session::driftName)
            {
                s.driftCents = static_cast<float>(v.value_or(0.0));
            }
            else if (e.name == session::realtimeName)
            {
                s.realtime = static_cast<std::uint32_t>(std::clamp(v.value_or(1.0), 0.0, 16.0));
            }
            else
            {
                s.render = static_cast<std::uint32_t>(std::clamp(v.value_or(1.0), 0.0, 16.0));
            }
        }
    }
    setSettingCells(s);

    // The session's locks; a session from before locking keeps the
    // instance's.
    if (const auto* section = state.find(locking::section))
    {
        std::vector<std::string> names;
        for (const auto& e : section->entries)
        {
            if (section->number(e.name).value_or(0.0) >= 0.5)
            {
                names.push_back(e.name);
            }
        }
        const std::scoped_lock guard{lockAccess};
        loadReport.unknown += lockSet.setNames(names);
    }

    restorePrograms(state);

    // One rebuild: the session's seed, unless another live instance holds it
    // (a duplicated track keeps its own), the factor, and every value at once.
    std::uint64_t target = seed();
    if (const auto* section = state.find(session::engineSection))
    {
        if (const auto text = section->text(session::seedName))
        {
            if (const auto saved = session::seedOf(*text))
            {
                const bool mine = *saved == seed();
                target = (!mine && anoesis::interop::InstanceSeeds::isHeld(*saved)) ? seed() : *saved;
            }
        }
    }
    rebuildEngine(target);
}

void PluginProcessor::restoreSections(const anoesis::interop::SessionState& state)
{
    namespace mod = anoesis::dsp::modulation;
    const auto& rows = parameterTable().rows;
    std::vector<bool> seen(rows.size(), false);
    if (const auto* section = state.find(session::rowsSection))
    {
        const auto& byId = rowsById();
        for (const auto& e : section->entries)
        {
            const auto it = byId.find(e.name);
            const auto host = section->number(e.name);
            if (it == byId.end() || !host.has_value())
            {
                ++loadReport.unknown;
                continue;
            }
            seen[it->second] = true;
            // A restore is no edit: the link mirrors none of its rows.
            link.markLoaded(it->second);
            binding.parameter(it->second)
                .setValueNotifyingHost(std::clamp(static_cast<float>(host.value_or(0.0)), 0.0f, 1.0f));
        }
    }
    // A row the session doesn't hold (it is older than the row) takes its
    // default.
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        if (!seen[r])
        {
            ++loadReport.missing;
            link.markLoaded(r);
            binding.parameter(r).setValueNotifyingHost(normalisedOf(rows[r], rows[r].defaultValue));
        }
    }

    // Every menu to None first: a menu the session doesn't hold, or whose key
    // this build doesn't know, loads as None.
    for (std::size_t slot = 0; slot < destinationMenus; ++slot)
    {
        setDestination(slot, mod::Destination::none);
    }
    for (std::size_t m = 0; m < miscMenus; ++m)
    {
        setMiscSource(m, mod::Source::none);
    }
    // The link as saved, off if not; restored, it copies nothing.
    link.setOn(false);
    if (const auto* section = state.find(session::menusSection))
    {
        for (const auto& e : section->entries)
        {
            bool known = false;
            if (e.name == session::linkName)
            {
                link.setOn(e.text == session::linkOn);
                known = true;
            }
            for (std::size_t slot = 0; slot < destinationMenus && !known; ++slot)
            {
                if (e.name == session::destinationName(slot))
                {
                    setDestination(slot, menus::byKey(menus::destinationKeys, e.text).value_or(mod::Destination::none));
                    known = true;
                }
            }
            for (std::size_t m = 0; m < miscMenus && !known; ++m)
            {
                if (e.name == session::miscSourceName(m))
                {
                    setMiscSource(m, menus::byKey(menus::sourceKeys, e.text).value_or(mod::Source::none));
                    known = true;
                }
            }
            loadReport.unknown += known ? 0 : 1;
        }
    }
}

void PluginProcessor::restorePatch(const anoesis::interop::SessionSection& section,
                                   const anoesis::interop::SessionSection* exact)
{
    namespace io = anoesis::interop;
    const auto& layout = presets::layout();
    const auto loaded = io::presetFromSection(layout, section, presets::migrations());
    const auto& rows = parameterTable().rows;
    if (loaded.preset.has_value())
    {
        loadReport.unknown += loaded.report.unknown + loaded.report.unknownKeys;
        loadReport.missing += loaded.report.missing;
    }
    else
    {
        // Refused: the init patch.
        loadReport.missing += rows.size();
    }
    const auto p = loaded.preset.has_value() ? loaded.preset.value_or(io::Preset{}).patch : io::presetDefaults(layout);
    for (std::size_t r = 0; r < rows.size() && r < p.rows.size(); ++r)
    {
        // A restore is no edit: the link mirrors none of its rows.
        link.markLoaded(r);
        binding.parameter(r).setValueNotifyingHost(p.rows[r]);
    }
    // The menus and the link as stored: restored, the link copies nothing.
    for (std::size_t c = 0; c < patchCells && c < p.cells.size(); ++c)
    {
        setPatchCell(c, p.cells[c]);
    }
    // The rows left between their steps, exactly as saved.
    if (exact == nullptr)
    {
        return;
    }
    const auto& byId = rowsById();
    for (const auto& e : exact->entries)
    {
        const auto it = byId.find(e.name);
        const auto host = exact->number(e.name);
        if (it == byId.end() || !host.has_value())
        {
            ++loadReport.unknown;
            continue;
        }
        link.markLoaded(it->second);
        binding.parameter(it->second)
            .setValueNotifyingHost(std::clamp(static_cast<float>(host.value_or(0.0)), 0.0f, 1.0f));
    }
}

void PluginProcessor::restorePrograms(const anoesis::interop::SessionState& state)
{
    namespace io = anoesis::interop;
    const auto* program = state.find(session::programSection);
    if (program == nullptr)
    {
        // A session from before banks: the instance's bank as it is.
        return;
    }
    const auto path = std::string{program->text(session::bankFileName).value_or("")};
    const double number = program->number(session::programNumberName).value_or(1.0);
    const auto slot = std::isfinite(number)
                          ? static_cast<std::size_t>(std::clamp(number, 1.0, static_cast<double>(banks::slots))) - 1
                          : std::size_t{0};

    // No file: the factory bank of the version the session names (M1.10
    // task 5); a session from before it names none, and is on the init bank.
    const double named = path.empty() ? program->number(session::factoryBankName).value_or(0.0) : 0.0;
    const int factory =
        std::isfinite(named) && named >= 1.0 && named <= maxFactoryVersion ? static_cast<int>(named) : 0;

    std::shared_ptr<const io::Bank> base;
    BankReport report;
    std::string found = path;
    if (factory != 0)
    {
        base = banks::factoryBank(factory);
        if (base == nullptr)
        {
            report = notRead("unknown factory bank");
        }
    }
    if (!path.empty())
    {
        const auto text = juce::String::fromUTF8(path.data(), static_cast<int>(path.size()));
        std::shared_ptr<const io::BankLoad> read;
        if (juce::File::isAbsolutePath(text))
        {
            read = bankCache->read(juce::File{text});
        }
        if (bankOf(read) == nullptr)
        {
            // Moved, or saved on another system: a file of its name in the
            // user's banks folder.
            const auto name = text.fromLastOccurrenceOf("/", false, false).fromLastOccurrenceOf("\\", false, false);
            if (name.isNotEmpty())
            {
                const auto moved = banks::banksFolder(*store).getChildFile(name);
                if (auto again = bankCache->read(moved); bankOf(again) != nullptr)
                {
                    read = std::move(again);
                    found = moved.getFullPathName().toStdString();
                }
            }
        }
        report = read == nullptr ? notRead("missing") : reportOf(*read);
        base = bankOf(read);
    }
    if (base == nullptr)
    {
        base = banks::initBank();
    }
    auto bank = *base;
    // The session's slots over the file's, and its bank's own metadata.
    if (const auto* section = state.find(banks::root))
    {
        const auto loaded = io::bankFromSection(banks::layout(), presets::layout(), *section, presets::migrations());
        loadReport.unknown += loaded.unknown;
        if (const auto& held = loaded.bank; held.has_value())
        {
            bank.name = held->name;
            bank.author = held->author;
            bank.comment = held->comment;
            bank.subBankNames = held->subBankNames;
            for (std::size_t s = 0; s < bank.presets.size() && s < loaded.held.size(); ++s)
            {
                const bool refused = std::ranges::find(loaded.refusedSlots, s) != loaded.refusedSlots.end();
                if (loaded.held[s] != 0 && !refused)
                {
                    bank.presets[s] = held->presets[s];
                }
            }
        }
    }
    // The references the session held that aren't the bank file's presets.
    std::vector<std::optional<io::Preset>> references(banks::slots);
    if (const auto* section = state.find(session::referencesSection))
    {
        const auto it = std::ranges::find(section->children, std::string{banks::root}, &io::SessionSection::name);
        if (it != section->children.end())
        {
            const auto loaded = io::bankFromSection(banks::layout(), presets::layout(), *it, presets::migrations());
            loadReport.unknown += loaded.unknown;
            const auto& read = loaded.bank;
            for (std::size_t s = 0; read.has_value() && s < references.size() && s < loaded.held.size(); ++s)
            {
                const bool refused = std::ranges::find(loaded.refusedSlots, s) != loaded.refusedSlots.end();
                if (loaded.held[s] != 0 && !refused && !io::samePreset(read->presets[s], base->presets[s]))
                {
                    references[s] = read->presets[s];
                }
            }
        }
    }
    const std::scoped_lock guard{programAccess};
    const auto h = programSwitch.hold();
    programs = std::move(bank);
    programBase = std::move(base);
    ownReferences = std::move(references);
    programPath = report.found ? found : path;
    programFactory = factory;
    programSwitch.setPlaying(slot);
    bankReport = std::move(report);
    ++bankEpoch;
    bankNews = BankNews{
        .report = bankReport,
        .bank = path.empty() ? std::string{"Factory"} : bankFileName(path),
        .restored = true,
    };
    bankNewsEpoch = bankEpoch;
    publishBank();
}

// ---------------------------------------------------------------------------
// Locking (docs/interop/locking.md#as-built).

anoesis::interop::LockSet PluginProcessor::locks() const
{
    const std::scoped_lock guard{lockAccess};
    return lockSet;
}

void PluginProcessor::setLocks(const anoesis::interop::LockSet& l)
{
    // Only a set of this plugin's layout: a load's masks are its size.
    if (&l.layout() != &lockLayout())
    {
        return;
    }
    {
        const std::scoped_lock guard{lockAccess};
        lockSet = l;
    }
    // A MIDI program change keeps to them too.
    const std::scoped_lock guard{programAccess};
    const auto h = programSwitch.hold();
    programSwitch.setLocks(l);
}

bool PluginProcessor::saveLocksAsDefault()
{
    return store->saveDefaultLocks(locks().text());
}

void PluginProcessor::load(const anoesis::interop::Patch& target)
{
    // Posted while the audio thread can't select: a selection then waits for
    // the block that takes it.
    const auto h = programSwitch.hold();
    post(target);
}

void PluginProcessor::post(const anoesis::interop::Patch& target)
{
    const std::scoped_lock guard{lockAccess};
    loads.post(target, lockSet);
}

anoesis::interop::Patch PluginProcessor::patch() const
{
    anoesis::interop::Patch p;
    p.rows.assign(parameterTable().rows.size(), 0.0f);
    p.cells.assign(patchCells, 0.0f);
    capturePatch(p.rows, p.cells);
    return p;
}

void PluginProcessor::capturePatch(std::span<float> rowValues, std::span<float> cellValues) const noexcept
{
    for (std::size_t r = 0; r < rowValues.size() && r < binding.size(); ++r)
    {
        rowValues[r] = binding.parameter(r).getValue();
    }
    std::size_t c = 0;
    for (std::size_t slot = 0; slot < destinationMenus && c < cellValues.size(); ++slot)
    {
        cellValues[c++] = static_cast<float>(destination(slot));
    }
    for (std::size_t m = 0; m < miscMenus && c < cellValues.size(); ++m)
    {
        cellValues[c++] = static_cast<float>(miscSource(m));
    }
    if (c < cellValues.size())
    {
        cellValues[c] = link.on() ? 1.0f : 0.0f;
    }
}

std::string PluginProcessor::savePreset(anoesis::interop::PresetMetadata meta) const
{
    anoesis::interop::Preset preset;
    meta.build = info::version;
    preset.meta = std::move(meta);
    preset.patch = patch();
    return anoesis::interop::encodePreset(presets::layout(), preset);
}

anoesis::interop::PresetLoad PluginProcessor::loadPreset(std::span<const char> bytes)
{
    auto loaded = anoesis::interop::decodePreset(presets::layout(), bytes, presets::migrations());
    if (!loaded.preset.has_value())
    {
        return loaded;
    }
    {
        const std::scoped_lock guard{programAccess};
        const auto h = programSwitch.hold();
        // Loaded into the current slot: its name, and what Reset gives back.
        const auto& preset = loaded.preset.value_or(anoesis::interop::Preset{});
        const auto slot = programSwitch.playing();
        programs.presets[slot].meta = preset.meta;
        setReference(slot, preset);
        // AL6: part A's amp envelope wins in the patch built; then one load.
        post(presets::partAWins(preset.patch));
    }
    updateHostDisplay(ChangeDetails().withProgramChanged(true));
    return loaded;
}

void PluginProcessor::setPatchCell(std::size_t cell, float value) noexcept
{
    const auto entry = static_cast<int>(value);
    if (cell < destinationMenus)
    {
        setDestination(cell, static_cast<anoesis::dsp::modulation::Destination>(entry));
    }
    else if (cell < linkCell)
    {
        setMiscSource(cell - destinationMenus, static_cast<anoesis::dsp::modulation::Source>(entry));
    }
    else
    {
        // The switch as stored: a load copies nothing.
        link.setOn(value >= 0.5f);
    }
}

// ---------------------------------------------------------------------------
// The AmpEnv A/B link (docs/interop/amp-envelope-link.md#as-built).

void PluginProcessor::setAmpLink(bool on)
{
    if (!on)
    {
        link.setOn(false);
        return;
    }
    (void)link.turnOn(binding, selectedPart() == 0 ? anoesis::interop::RowLink::Side::first
                                                   : anoesis::interop::RowLink::Side::second);
}

void PluginProcessor::beginDrag(std::size_t row)
{
    if (row < binding.size())
    {
        link.beginEdit(binding, row);
    }
}

void PluginProcessor::drag(std::size_t row, float hostValue)
{
    if (row < binding.size())
    {
        link.edit(binding, row, hostValue);
    }
}

void PluginProcessor::endDrag(std::size_t row)
{
    if (row < binding.size())
    {
        link.endEdit(binding, row);
    }
}

void PluginProcessor::applyLoad(const anoesis::interop::ResolvedLoad& l, bool audio)
{
    const auto& rows = parameterTable().rows;
    if (audio)
    {
        // The outputs as the engine has them now.
        for (std::size_t r = 0; r < rows.size(); ++r)
        {
            loadOutputs.receive(r, outputs.rowValue(r));
        }
        (void)loadOutputs.send([](const anoesis::dsp::engine::EngineEvent&) {});
    }
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        auto& param = binding.parameter(r);
        const float v = l.values.rows[r];
        if (l.rowMask[r] == 0 || sameFloat(param.getValue(), v))
        {
            continue;
        }
        // A load is no edit: the link mirrors none of its rows.
        link.markLoaded(r);
        if (audio)
        {
            // As a CC's move: the block drains it as a change; the host
            // hears of it from the timer.
            param.setValue(v);
            tellHost[r].store(1, std::memory_order_release);
            loadOutputs.receive(r, param.value());
        }
        else
        {
            param.setValueNotifyingHost(v);
        }
    }
    for (std::size_t c = 0; c < patchCells; ++c)
    {
        if (l.cellMask[c] != 0)
        {
            setPatchCell(c, l.values.cells[c]);
        }
    }
    if (audio)
    {
        // The engine at the patch before the block, no ramp; the block's own
        // events for these outputs then change nothing but what the engine
        // takes only as an event (the arpeggiator's switch).
        (void)loadOutputs.send([this](const anoesis::dsp::engine::EngineEvent& e)
                               { synth->setImmediately(e.param, e.value, e.index); });
    }
}
// ---------------------------------------------------------------------------
// The preset and panel actions (docs/interop/preset-actions.md#as-built).

void PluginProcessor::clear()
{
    {
        const std::scoped_lock guard{programAccess};
        const auto h = programSwitch.hold();
        programs.presets[programSwitch.playing()].meta = anoesis::interop::initPreset(presets::layout()).meta;
        post(initPatch());
    }
    // The name changed.
    updateHostDisplay(ChangeDetails().withProgramChanged(true));
}

void PluginProcessor::randomize()
{
    const std::scoped_lock guard{programAccess};
    const auto h = programSwitch.hold();
    post(actions::randomize(patch(), randomDraws));
}

void PluginProcessor::resetPreset()
{
    {
        const std::scoped_lock guard{programAccess};
        const auto h = programSwitch.hold();
        const auto slot = programSwitch.playing();
        const auto& reference = referenceOf(slot);
        programs.presets[slot].meta = reference.meta;
        post(presets::partAWins(reference.patch));
    }
    updateHostDisplay(ChangeDetails().withProgramChanged(true));
}

bool PluginProcessor::edited() const
{
    anoesis::interop::Patch reference;
    {
        const std::scoped_lock guard{programAccess};
        reference = presets::partAWins(referenceOf(programSwitch.playing()).patch);
    }
    const auto held = locks();
    return anoesis::interop::patchDifferences(patch(), reference, &held) != 0;
}

anoesis::interop::Preset PluginProcessor::reference(std::size_t slot) const
{
    const std::scoped_lock guard{programAccess};
    return slot < ownReferences.size() ? referenceOf(slot) : anoesis::interop::initPreset(presets::layout());
}

void PluginProcessor::copyToPart(Part to)
{
    load(brutalis::copyToPart(patch(), to));
}

bool PluginProcessor::copyTo(std::string_view from, std::string_view to)
{
    auto copied = actions::copyTo(patch(), from, to);
    if (!copied.has_value())
    {
        return false;
    }
    load(*copied);
    return true;
}

void PluginProcessor::copyPreset()
{
    anoesis::interop::PresetMetadata meta;
    {
        const std::scoped_lock guard{programAccess};
        meta = programs.presets[programSwitch.playing()].meta;
    }
    clipboard->put(savePreset(std::move(meta)));
}

std::optional<anoesis::interop::Preset> PluginProcessor::clipboardPreset() const
{
    const auto text = clipboard->get();
    auto read = anoesis::interop::decodePreset(presets::layout(), std::span<const char>{text.data(), text.size()},
                                               presets::migrations());
    return std::move(read.preset);
}

bool PluginProcessor::pastePreset()
{
    const auto preset = clipboardPreset();
    if (!preset.has_value())
    {
        return false;
    }
    {
        const std::scoped_lock guard{programAccess};
        const auto h = programSwitch.hold();
        collectKept();
        const auto slot = programSwitch.playing();
        (void)anoesis::interop::pasteSlot(programs, slot, *preset);
        setReference(slot, *preset);
        programSwitch.setSlot(slot, preset->patch);
        post(presets::partAWins(preset->patch));
    }
    updateHostDisplay(ChangeDetails().withProgramChanged(true));
    return true;
}

bool PluginProcessor::insertPreset()
{
    const auto preset = clipboardPreset();
    if (!preset.has_value())
    {
        return false;
    }
    {
        const std::scoped_lock guard{programAccess};
        const auto h = programSwitch.hold();
        collectKept();
        // The slot's edit moves with its preset.
        keepEdit(true);
        const auto slot = programSwitch.playing();
        const auto changed = anoesis::interop::insertSlot(programs, banks::layout(), slot, *preset);
        if (!changed.has_value())
        {
            return false;
        }
        shiftReferences(slot, true, *preset);
        for (auto s = changed->first; s <= changed->last; ++s)
        {
            programSwitch.setSlot(s, programs.presets[s].patch);
        }
        post(presets::partAWins(preset->patch));
    }
    updateHostDisplay(ChangeDetails().withProgramChanged(true));
    return true;
}

void PluginProcessor::deletePreset()
{
    {
        const std::scoped_lock guard{programAccess};
        const auto h = programSwitch.hold();
        collectKept();
        const auto slot = programSwitch.playing();
        const auto blank = anoesis::interop::initPreset(presets::layout());
        const auto changed = anoesis::interop::deleteSlot(programs, banks::layout(), slot, blank);
        if (!changed.has_value())
        {
            return;
        }
        shiftReferences(slot, false, blank);
        for (auto s = changed->first; s <= changed->last; ++s)
        {
            programSwitch.setSlot(s, programs.presets[s].patch);
        }
        post(presets::partAWins(programs.presets[slot].patch));
    }
    updateHostDisplay(ChangeDetails().withProgramChanged(true));
}

void PluginProcessor::copyPanel(actions::Panel panel)
{
    clipboard->put(
        anoesis::interop::encodePanel(presets::layout(), actions::panelRoot, actions::panelLayout(panel), patch()));
}

bool PluginProcessor::pastePanel(actions::Panel panel)
{
    const auto text = clipboard->get();
    const auto pasted =
        anoesis::interop::decodePanel(presets::layout(), actions::panelRoot, actions::panelLayout(panel), patch(),
                                      std::span<const char>{text.data(), text.size()}, presets::migrations());
    if (!pasted.has_value())
    {
        return false;
    }
    load(*pasted);
    return true;
}

void PluginProcessor::initPanel(actions::Panel panel)
{
    load(anoesis::interop::copyPanelValues(actions::panelLayout(panel), initPatch(), patch()));
}

const anoesis::interop::Preset& PluginProcessor::referenceOf(std::size_t slot) const
{
    const auto& own = ownReferences.at(slot);
    return own.has_value() ? *own : programBase->presets.at(slot);
}

void PluginProcessor::setReference(std::size_t slot, const anoesis::interop::Preset& preset)
{
    if (slot >= ownReferences.size())
    {
        return;
    }
    if (anoesis::interop::samePreset(preset, programBase->presets.at(slot)))
    {
        ownReferences[slot].reset();
        return;
    }
    ownReferences[slot] = preset;
}

void PluginProcessor::clearReferences()
{
    ownReferences.assign(banks::slots, std::nullopt);
}

void PluginProcessor::shiftReferences(std::size_t slot, bool insert, const anoesis::interop::Preset& value)
{
    const auto& layout = banks::layout();
    if (slot >= ownReferences.size())
    {
        return;
    }
    const auto end = anoesis::interop::subBankEnd(layout, slot);
    // Each one its own preset while they move: none means the bank file's
    // preset at its slot, which a shift changes.
    for (auto s = slot; s <= end; ++s)
    {
        if (!ownReferences[s].has_value())
        {
            ownReferences[s] = programBase->presets.at(s);
        }
    }
    if (insert)
    {
        (void)anoesis::interop::insertShift(ownReferences, layout, slot, std::optional{value});
    }
    else
    {
        (void)anoesis::interop::deleteShift(ownReferences, layout, slot, std::optional{value});
    }
    for (auto s = slot; s <= end; ++s)
    {
        auto& reference = ownReferences[s];
        if (reference.has_value() && anoesis::interop::samePreset(*reference, programBase->presets.at(s)))
        {
            reference.reset();
        }
    }
}

std::optional<anoesis::interop::SessionSection> PluginProcessor::referencesSection() const
{
    namespace io = anoesis::interop;
    io::Bank held;
    held.presets.resize(banks::slots);
    std::vector<std::uint8_t> only(banks::slots, 0);
    bool any = false;
    for (std::size_t s = 0; s < ownReferences.size() && s < banks::slots; ++s)
    {
        if (const auto& reference = ownReferences[s]; reference.has_value())
        {
            held.presets[s] = *reference;
            only[s] = 1;
            any = true;
        }
    }
    if (!any)
    {
        return std::nullopt;
    }
    io::SessionSection section{.name = std::string{session::referencesSection}, .entries = {}, .children = {}};
    section.children.push_back(io::bankSection(banks::layout(), presets::layout(), held, only));
    return section;
}

} // namespace brutalis

// JUCE's plugin wrappers call this to create the processor.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    // JUCE's API transfers ownership of a raw pointer to the caller.
    return new brutalis::PluginProcessor(); // NOLINT(cppcoreguidelines-owning-memory)
}
