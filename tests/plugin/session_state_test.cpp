// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The state outside presets as decided (M1.9 task 4, stage 2;
// docs/interop/session-state.md#as-built): the plugin against the stage-1
// prototype at the decided settings, to the bit; the session saved and
// reopened; a tolerant load; Solo restored; the seed (a reopened project, a
// duplicated track); the settings an instance owns and the user's defaults;
// a new factor rebuilt at once; the readouts; the persisted names against
// their tracked list; no allocation; the threads.

#include "state_candidates.hpp"

#include "allocation_counter.hpp"
#include "bank_layout.hpp"
#include "instance_settings.hpp"
#include "menu_keys.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"
#include "preset_layout.hpp"
#include "session_layout.hpp"

#include <anoesis/dsp/modulation/registry.hpp>
#include <anoesis/test/golden.hpp>
#include <anoesis/test/uniform.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <functional>
#include <iostream>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace st = anoesis::test::state;
namespace io = anoesis::interop;
namespace mod = anoesis::dsp::modulation;
using Catch::Matchers::WithinULP;

namespace
{

constexpr int block = 512;
constexpr double rate = 48000.0;

bool sameBits(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

std::size_t rowCount()
{
    return brutalis::parameterTable().rows.size();
}

std::size_t row(std::string_view id)
{
    const auto r = st::row(id);
    REQUIRE(r < rowCount());
    return r;
}

void setRow(const brutalis::PluginProcessor& p, std::size_t r, float value)
{
    p.parameter(r).setValueNotifyingHost(brutalis::normalisedOf(brutalis::parameterTable().rows[r], value));
}

void randomiseRows(const brutalis::PluginProcessor& p, std::uint64_t seed)
{
    std::mt19937_64 random{seed};
    const anoesis::test::UniformReal<float> unit{.a = 0.0f, .b = 1.0f};
    for (std::size_t r = 0; r < rowCount(); ++r)
    {
        p.parameter(r).setValueNotifyingHost(unit(random));
    }
}

template <typename P>
void prepare(P& p, int size = block)
{
    p.setRateAndBufferSizeDetails(rate, size);
    p.prepareToPlay(rate, size);
}

/// A host's render as JUCE's wrappers make it: under the callback lock,
/// silence while suspended.
template <typename P>
void hostRender(P& p, juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    const juce::ScopedLock sl(p.getCallbackLock());
    if (p.isSuspended())
    {
        buffer.clear();
        return;
    }
    p.processBlock(buffer, midi);
}

/// Renders `samples` in host blocks of `size`, `notes` on channel 1 at
/// velocity 100, `between(blockIndex)` before each block. L then R.
template <typename P>
std::vector<float> render(P& p, int samples, int size, const std::vector<st::Note>& notes,
                          const std::function<void(std::size_t)>& between = {})
{
    std::vector<float> out(static_cast<std::size_t>(samples) * 2, 0.0f);
    juce::AudioBuffer<float> buffer(2, size);
    std::size_t index = 0;
    for (int at = 0; at < samples; at += size, ++index)
    {
        const int n = std::min(size, samples - at);
        if (between)
        {
            between(index);
        }
        juce::MidiBuffer midi;
        for (const auto& note : notes)
        {
            if (note.start >= at && note.start < at + n)
            {
                midi.addEvent(juce::MidiMessage::noteOn(1, note.key, static_cast<juce::uint8>(100)), note.start - at);
            }
            const int end = note.start + note.length;
            if (end >= at && end < at + n)
            {
                midi.addEvent(juce::MidiMessage::noteOff(1, note.key), end - at);
            }
        }
        buffer.setSize(2, n, false, false, true);
        hostRender(p, buffer, midi);
        for (int i = 0; i < n; ++i)
        {
            const int left = at + i;
            const int right = samples + left;
            out[static_cast<std::size_t>(left)] = buffer.getSample(0, i);
            out[static_cast<std::size_t>(right)] = buffer.getSample(1, i);
        }
    }
    return out;
}

std::vector<st::Note> chord(int length, int start = 0)
{
    return {
        st::Note{.key = 48, .start = start, .length = length},
        st::Note{.key = 55, .start = start, .length = length},
        st::Note{.key = 64, .start = start, .length = length},
    };
}

std::size_t differing(const std::vector<float>& a, const std::vector<float>& b)
{
    std::size_t count = a.size() == b.size() ? 0 : 1;
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i)
    {
        count += sameBits(a[i], b[i]) ? 0U : 1U;
    }
    return count;
}

/// The prototype's settings as decided.
st::Settings decided()
{
    st::Settings s;
    s.format = st::Format::xmlJuce;
    s.values = st::Values::hostValue;
    s.scope = st::Scope::session;
    s.rebuild = st::Rebuild::suspend;
    s.seed = st::SeedRestore::unlessTaken;
    s.publish = st::Publish::seqlock;
    s.solo = st::SoloOnLoad::restore;
    return s;
}

brutalis::PluginProcessor::Options seeded(std::uint64_t seed, brutalis::SettingsStore* store = nullptr)
{
    return {.seed = seed, .store = store, .settings = brutalis::InstanceSettings{}};
}

/// A temporary folder for a settings file, removed with it.
struct TemporaryFolder
{
    juce::File folder = juce::File::createTempFile("brutalis-settings");
    TemporaryFolder()
    {
        REQUIRE(folder.createDirectory());
    }
    ~TemporaryFolder()
    {
        folder.deleteRecursively();
    }
    TemporaryFolder(const TemporaryFolder&) = delete;
    TemporaryFolder& operator=(const TemporaryFolder&) = delete;
    TemporaryFolder(TemporaryFolder&&) = delete;
    TemporaryFolder& operator=(TemporaryFolder&&) = delete;

    [[nodiscard]] juce::File file() const
    {
        return folder.getChildFile("Brutalis.settings");
    }
};

/// Everything a session holds, moved: every row, menus, Solo on Part B, the
/// step page, the settings.
void touchEverything(brutalis::PluginProcessor& p)
{
    randomiseRows(p, 11);
    p.setDestination(3, mod::Destination::cutoffAB);
    p.setDestination(12, mod::Destination::pitchA);
    p.setMiscSource(1, mod::Source::velocity);
    p.setSolo(true);
    p.selectPart(1);
    p.showStepPage(1);
    p.setSettings(brutalis::InstanceSettings{.masterTuneHz = 432.0f, .driftCents = 0.75f, .realtime = 1, .render = 8});
}

juce::MemoryBlock stateOf(brutalis::PluginProcessor& p)
{
    juce::MemoryBlock data;
    p.getStateInformation(data);
    return data;
}

void load(brutalis::PluginProcessor& p, const juce::MemoryBlock& data)
{
    p.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
}

} // namespace

TEST_CASE("Session state: the plugin is the stage-1 prototype at the decided settings, to the bit", "[plugin][state]")
{
    for (const int size : {37, 512})
    {
        CAPTURE(size);
        brutalis::PluginProcessor plugin{seeded(1)};
        st::StateProcessor prototype(decided(), nullptr, 1);
        prepare(plugin, size);
        prepare(prototype, size);
        const auto amount = row("mod.misc_2a.amount_1");
        const auto lfoAmount = row("mod.lfo_1.amount_1");
        // The same session on both, block by block: rows, interface state,
        // menus, tuning, drift, a factor rebuilt twice.
        const auto script = [&](auto& p, auto setSettings, std::size_t b)
        {
            switch (b)
            {
            case 0:
                p.parameter(row("filter.a.cutoff")).setValueNotifyingHost(0.6f);
                p.parameter(amount).setValueNotifyingHost(0.8f);
                p.parameter(lfoAmount).setValueNotifyingHost(0.3f);
                // Mix A at its own default's host value: the default itself.
                p.parameter(row("mix.a")).setValueNotifyingHost(p.parameter(row("mix.a")).getDefaultValue());
                break;
            case 10:
                p.setSolo(true);
                p.selectPart(1);
                break;
            case 20:
                p.setSolo(false);
                p.selectPart(0);
                p.showStepPage(1);
                break;
            case 30:
                p.setDestination(4, mod::Destination::cutoffAB);
                p.setMiscSource(2, mod::Source::velocity);
                p.setDestination(12, mod::Destination::pitchAB);
                break;
            case 40:
                setSettings(432.0f, 1.5f, 2U);
                break;
            case 50:
                setSettings(432.0f, 0.0f, 2U);
                break;
            case 60:
                setSettings(432.0f, 0.5f, 4U); // a rebuild
                break;
            case 75:
                setSettings(440.0f, 0.5f, 1U); // and another
                break;
            default:
                break;
            }
        };
        const auto onPlugin = [&](std::size_t b)
        {
            script(
                plugin,
                [&](float tune, float drift, std::uint32_t factor)
                {
                    plugin.setSettings(brutalis::InstanceSettings{
                        .masterTuneHz = tune,
                        .driftCents = drift,
                        .realtime = factor,
                        .render = 4,
                    });
                },
                b * static_cast<std::size_t>(size) / 512);
        };
        const auto onPrototype = [&](std::size_t b)
        {
            script(
                prototype,
                [&](float tune, float drift, std::uint32_t factor)
                {
                    prototype.setGlobals(st::Globals{
                        .masterTuneHz = tune,
                        .driftCents = drift,
                        .realtime = factor,
                        .render = 4,
                    });
                },
                b * static_cast<std::size_t>(size) / 512);
        };
        std::vector<st::Note> notes = chord(30000, 100);
        notes.push_back(st::Note{.key = 67, .start = 25000, .length = 9000});
        const auto a = render(plugin, 48000, size, notes, onPlugin);
        const auto b = render(prototype, 48000, size, notes, onPrototype);
        CHECK(differing(a, b) == 0);
        CHECK(plugin.rebuilds() == prototype.rebuilds());
        CHECK(plugin.rebuilds() == 2);
        float peak = 0.0f;
        for (const float x : a)
        {
            peak = std::max(peak, std::abs(x));
        }
        CHECK(peak > 0.01f);
    }
}

TEST_CASE("Session state: a session restores into a new instance: every row's host value, the menus, the interface, "
          "the settings",
          "[plugin][state]")
{
    brutalis::PluginProcessor a{seeded(7)};
    touchEverything(a);
    const auto data = stateOf(a);

    brutalis::PluginProcessor b{seeded(99)};
    load(b, data);
    std::size_t hostDiffers = 0;
    std::size_t valueDiffers = 0;
    for (std::size_t r = 0; r < rowCount(); ++r)
    {
        hostDiffers += sameBits(a.parameter(r).getValue(), b.parameter(r).getValue()) ? 0U : 1U;
        valueDiffers += sameBits(a.parameter(r).value(), b.parameter(r).value()) ? 0U : 1U;
    }
    CHECK(hostDiffers == 0);
    CHECK(valueDiffers == 0);
    for (std::size_t slot = 0; slot < brutalis::destinationMenus; ++slot)
    {
        CHECK(b.destination(slot) == a.destination(slot));
    }
    for (std::size_t m = 0; m < brutalis::miscMenus; ++m)
    {
        CHECK(b.miscSource(m) == a.miscSource(m));
    }
    CHECK(b.destination(3) == mod::Destination::cutoffAB);
    CHECK(b.miscSource(1) == mod::Source::velocity);
    CHECK(b.solo());
    CHECK(b.selectedPart() == 1);
    CHECK(b.stepPage() == 1);
    CHECK(brutalis::sameSettings(b.settings(), a.settings()));
    CHECK_THAT(b.settings().masterTuneHz, WithinULP(432.0f, 0));
    CHECK(b.lastLoad().unknown == 0);
    CHECK(b.lastLoad().missing == 0);
    CHECK(b.rebuilds() == 1);
    // The original is alive: b is a duplicate, and keeps its own seed.
    CHECK(b.seed() == 99);
}

TEST_CASE("Session state: a reopened session plays as saved, to the bit, with the saved seed", "[plugin][state]")
{
    const auto notes = chord(9000);
    juce::MemoryBlock data;
    std::vector<float> original;
    {
        brutalis::PluginProcessor a{seeded(7)};
        prepare(a);
        setRow(a, row("filter.a.cutoff"), 6.0f);
        setRow(a, row("fx.delay.on"), 1.0f);
        a.setDestination(4, mod::Destination::cutoffAB);
        setRow(a, row("mod.lfo_1.amount_1"), 3.0f);
        a.setSettings(
            brutalis::InstanceSettings{.masterTuneHz = 438.0f, .driftCents = 6.0f, .realtime = 2, .render = 4});
        (void)render(a, 12000, block, notes);
        data = stateOf(a);
        a.reset();
        original = render(a, 24000, block, notes);
    }
    // The project is closed and reopened: a new instance, a new seed drawn,
    // the session loaded before the host prepares it.
    brutalis::PluginProcessor b{seeded(99)};
    load(b, data);
    CHECK(b.seed() == 7);
    prepare(b);
    (void)render(b, 12000, block, {});
    b.reset();
    const auto restored = render(b, 24000, block, notes);
    CHECK(differing(original, restored) == 0);

    // Without its seed (the instance's own), the drift differs.
    brutalis::PluginProcessor c{seeded(99)};
    {
        const brutalis::PluginProcessor holder{seeded(7)}; // holds 7: c keeps 99
        load(c, data);
    }
    CHECK(c.seed() == 99);
    prepare(c);
    (void)render(c, 12000, block, {});
    c.reset();
    CHECK(st::differenceDb(original, render(c, 24000, block, notes)) > -100.0);
}

TEST_CASE("Session state: a duplicated track keeps its own seed; a reopened session and a reloaded instance take the "
          "saved one",
          "[plugin][state]")
{
    juce::MemoryBlock data;
    {
        brutalis::PluginProcessor original{seeded(7)};
        data = stateOf(original);
        brutalis::PluginProcessor duplicate{seeded(99)};
        load(duplicate, data);
        CHECK(duplicate.seed() == 99);
        // An instance loading its own state keeps its seed.
        load(original, data);
        CHECK(original.seed() == 7);
        // The duplicate's own state, loaded into a third: 99 is held too.
        brutalis::PluginProcessor third{seeded(5)};
        load(third, stateOf(duplicate));
        CHECK(third.seed() == 5);
    }
    brutalis::PluginProcessor reopened{seeded(5)};
    load(reopened, data);
    CHECK(reopened.seed() == 7);
}

TEST_CASE("Session state: a session load: unknown names skipped, missing rows at their defaults, unknown keys as None",
          "[plugin][state]")
{
    brutalis::PluginProcessor p{seeded(1)};
    const auto cutoff = row("filter.a.cutoff");
    setRow(p, cutoff, 3.0f);
    p.setDestination(0, mod::Destination::cutoffAB);
    p.setSettings(brutalis::InstanceSettings{.masterTuneHz = 450.0f});

    io::SessionState s;
    s.version = 3; // a newer build's: what this build knows still loads
    s.add("engine").addText("seed", "zz-not-hex");
    auto& rows = s.add("rows");
    rows.addNumber("filter.a.resonance", 0.4);
    rows.addNumber("osc.z9.volume", 1.0);
    rows.addText("filter.a.drive", "loud");
    auto& menus = s.add("menus");
    menus.addText(brutalis::session::destinationName(1), "a.future.destination");
    menus.addText(brutalis::session::destinationName(2), "filter.cutoff.ab");
    menus.addText("mod.future.destination_9", "none");
    auto& ui = s.add("interface");
    ui.addNumber("ui.solo", 1.0);
    ui.addNumber("ui.future_view", 2.0);
    s.add("settings").addNumber("settings.drift", 0.25);
    s.add("a_future_section").addNumber("x", 1.0);
    const auto data = io::encodeSession(s, brutalis::session::root);
    load(p, data);

    // osc.z9.volume, filter.a.drive's text, the future menu, ui.future_view.
    CHECK(p.lastLoad().unknown == 4);
    CHECK(p.lastLoad().missing == rowCount() - 1);
    CHECK_THAT(p.parameter(cutoff).value(), WithinULP(brutalis::parameterTable().rows[cutoff].defaultValue, 0));
    CHECK_THAT(p.parameter(row("filter.a.resonance")).getValue(), WithinULP(0.4f, 0));
    // A menu the session doesn't hold, and a key this build doesn't know: None.
    CHECK(p.destination(0) == mod::Destination::none);
    CHECK(p.destination(1) == mod::Destination::none);
    CHECK(p.destination(2) == mod::Destination::cutoffAB);
    CHECK(p.solo());
    // A setting the session doesn't hold keeps the instance's.
    CHECK_THAT(p.settings().masterTuneHz, WithinULP(450.0f, 0));
    CHECK_THAT(p.settings().driftCents, WithinULP(0.25f, 0));
    // A seed that can't be read: the instance keeps its own.
    CHECK(p.seed() == 1);
}

TEST_CASE("Session state: data that isn't a session changes nothing", "[plugin][state]")
{
    brutalis::PluginProcessor p{seeded(1)};
    touchEverything(p);
    const auto before = stateOf(p);
    const auto rebuilds = p.rebuilds();
    const std::string junk = "not a session at all";
    p.setStateInformation(junk.data(), static_cast<int>(junk.size()));
    p.setStateInformation(nullptr, 0);
    io::SessionState other;
    other.version = 1;
    other.add("rows").addNumber("filter.a.cutoff", 0.0);
    const auto otherPlugin = io::encodeSession(other, "another_plugin");
    load(p, otherPlugin);
    io::SessionState unversioned;
    unversioned.add("rows").addNumber("filter.a.cutoff", 0.0);
    load(p, io::encodeSession(unversioned, brutalis::session::root));
    CHECK(stateOf(p) == before);
    CHECK(p.rebuilds() == rebuilds);
}

TEST_CASE("Session state: Solo, Part select and the step page reopen as they were left", "[plugin][state]")
{
    for (const bool on : {true, false})
    {
        brutalis::PluginProcessor a{seeded(1)};
        a.setSolo(on);
        a.selectPart(on ? 1 : 0);
        a.showStepPage(on ? 1 : 0);
        brutalis::PluginProcessor b{seeded(2)};
        b.setSolo(!on);
        b.selectPart(on ? 0 : 1);
        load(b, stateOf(a));
        CHECK(b.solo() == on);
        CHECK(b.selectedPart() == (on ? 1U : 0U));
        CHECK(b.stepPage() == (on ? 1U : 0U));
    }
}

TEST_CASE("Session state: a new instance starts from the user's defaults; a session reopens with its own settings",
          "[plugin][state]")
{
    const TemporaryFolder temp;
    brutalis::SettingsStore store{temp.file()};
    {
        // No file yet: the decided defaults, never applied before task 4.
        brutalis::PluginProcessor fresh{brutalis::PluginProcessor::Options{.seed = 1, .store = &store}};
        CHECK(brutalis::sameSettings(fresh.settings(), brutalis::InstanceSettings{}));
        CHECK_THAT(fresh.settings().driftCents, WithinULP(1.5f, 0));
        CHECK(fresh.settings().realtime == 2);
        CHECK(fresh.settings().render == 4);
        prepare(fresh);
        CHECK(fresh.engine().oversampling() == 2);
        CHECK_THAT(fresh.engine().voices().voice(0).drift().depthCents(), WithinULP(1.5f, 0));
        fresh.setNonRealtime(true);
        prepare(fresh);
        CHECK(fresh.engine().oversampling() == 4);
    }
    juce::MemoryBlock session;
    {
        brutalis::PluginProcessor a{brutalis::PluginProcessor::Options{.seed = 1, .store = &store}};
        a.setSettings(
            brutalis::InstanceSettings{.masterTuneHz = 432.0f, .driftCents = 0.0f, .realtime = 4, .render = 16});
        REQUIRE(a.saveSettingsAsDefault());
        session = stateOf(a);
    }
    CHECK(temp.file().existsAsFile());
    // Another process's store reads what was saved.
    const brutalis::SettingsStore other{temp.file()};
    CHECK_THAT(other.defaults().masterTuneHz, WithinULP(432.0f, 0));
    CHECK(other.defaults().render == 16);
    {
        const brutalis::PluginProcessor b{brutalis::PluginProcessor::Options{.seed = 2, .store = &store}};
        CHECK_THAT(b.settings().masterTuneHz, WithinULP(432.0f, 0));
        CHECK(b.settings().realtime == 4);
    }
    // The user's default goes back to 440; the session reopens at 432.
    REQUIRE(store.saveDefaults(brutalis::InstanceSettings{}));
    brutalis::PluginProcessor c{brutalis::PluginProcessor::Options{.seed = 3, .store = &store}};
    CHECK_THAT(c.settings().masterTuneHz, WithinULP(440.0f, 0));
    load(c, session);
    CHECK_THAT(c.settings().masterTuneHz, WithinULP(432.0f, 0));
    CHECK(c.settings().realtime == 4);

    // A broken file gives the defaults, and the next save replaces it.
    REQUIRE(temp.file().replaceWithText("<<< not XML"));
    brutalis::SettingsStore broken{temp.file()};
    CHECK(brutalis::sameSettings(broken.defaults(), brutalis::InstanceSettings{}));
    REQUIRE(broken.saveDefaults(brutalis::InstanceSettings{.masterTuneHz = 415.0f}));
    CHECK_THAT(brutalis::SettingsStore{temp.file()}.defaults().masterTuneHz, WithinULP(415.0f, 0));
}

TEST_CASE("Session state: settings are sanitised: a bad tuning is 440, drift within its range, a factor a power of two",
          "[plugin][state]")
{
    const auto s = brutalis::sanitised(
        brutalis::InstanceSettings{.masterTuneHz = std::nanf(""), .driftCents = -3.0f, .realtime = 3, .render = 100});
    CHECK_THAT(s.masterTuneHz, WithinULP(440.0f, 0));
    CHECK_THAT(s.driftCents, WithinULP(0.0f, 0));
    CHECK(s.realtime == 2);
    CHECK(s.render == 16);
    const auto z = brutalis::sanitised(brutalis::InstanceSettings{.masterTuneHz = -1.0f, .realtime = 0, .render = 8});
    CHECK_THAT(z.masterTuneHz, WithinULP(440.0f, 0));
    CHECK(z.realtime == 1);
    CHECK(z.render == 8);
}

TEST_CASE(
    "Session state: a new factor in use rebuilds the engine at once; the render factor waits for offline rendering",
    "[plugin][state]")
{
    brutalis::PluginProcessor p{seeded(1)};
    // Not prepared: nothing to rebuild; prepareToPlay() takes the factor.
    p.setSettings(brutalis::InstanceSettings{.realtime = 8});
    CHECK(p.rebuilds() == 0);
    prepare(p);
    CHECK(p.engine().oversampling() == 8);
    p.setSettings(brutalis::InstanceSettings{.realtime = 4});
    CHECK(p.rebuilds() == 1);
    CHECK(p.engine().oversampling() == 4);
    // The render factor isn't in use in real time.
    p.setSettings(brutalis::InstanceSettings{.realtime = 4, .render = 16});
    CHECK(p.rebuilds() == 1);
    p.setNonRealtime(true);
    prepare(p);
    CHECK(p.engine().oversampling() == 16);
    // It plays after all that.
    const auto out = render(p, 4096, block, chord(4000));
    float peak = 0.0f;
    for (const float x : out)
    {
        peak = std::max(peak, std::abs(x));
    }
    CHECK(peak > 0.01f);
}

TEST_CASE("Session state: the readouts: the meter and the Voices readout as the engine has them after the block",
          "[plugin][state]")
{
    brutalis::PluginProcessor p{seeded(1)};
    prepare(p);
    CHECK(p.readout().block == 0);
    (void)render(p, 8192, block, chord(48000));
    const auto r = p.readout();
    const auto& meter = p.engine().meter();
    CHECK_THAT(r.left, WithinULP(meter.channel(0).reading(), 0));
    CHECK_THAT(r.right, WithinULP(meter.channel(1).reading(), 0));
    CHECK(r.overLeft == meter.channel(0).over());
    CHECK(r.overRight == meter.channel(1).over());
    CHECK(r.activeNotes == 3);
    CHECK(r.activeVoices == p.engine().voices().activeVoices());
    CHECK(r.maximumVoices == p.engine().voices().maximumVoices());
    CHECK(r.block == 16);
    CHECK(r.left > 0.0f);
}

TEST_CASE(
    "Session state: an off-grid default reaches the engine as the default itself, from the host and from a session",
    "[plugin][state]")
{
    const auto& rows = brutalis::parameterTable().rows;
    const auto specs = brutalis::parameterSpecs();
    std::size_t offGrid = 0;
    brutalis::PluginProcessor p{seeded(1)};
    prepare(p, 64);
    juce::AudioBuffer<float> buffer(2, 64);
    juce::MidiBuffer none;
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        const float host = brutalis::normalisedOf(rows[r], rows[r].defaultValue);
        if (sameBits(io::denormalise(specs[r], host), rows[r].defaultValue))
        {
            continue;
        }
        ++offGrid;
        // Moved away and back to the default's host value.
        p.parameter(r).setValueNotifyingHost(0.0f);
        p.processBlock(buffer, none);
        p.parameter(r).setValueNotifyingHost(host);
        p.processBlock(buffer, none);
        CAPTURE(rows[r].id);
        CHECK(sameBits(p.receivedValue(r), rows[r].defaultValue));
    }
    // Which defaults miss the grid depends on the rounding of minimum + span
    // x n: 5 where it is one fused multiply-add (Apple Clang on arm64), 4
    // where it is two roundings (GCC and MSVC on x86-64; Version CI's Linux).
    CHECK(offGrid >= 4);
}

TEST_CASE("Session state: the session's persisted names are in the tracked list", "[plugin][state]")
{
    std::ifstream file{anoesis::test::defaultGoldenDirectory() / "parameters" / "session_names.txt"};
    REQUIRE(file.good());
    std::set<std::pair<std::string, std::string>> list;
    std::size_t duplicates = 0;
    std::string line;
    while (std::getline(file, line))
    {
        if (line.empty() || line.front() == '#')
        {
            continue;
        }
        std::istringstream fields{line};
        std::pair<std::string, std::string> e;
        fields >> e.first >> e.second;
        duplicates += list.insert(e).second ? 0U : 1U;
    }
    CHECK(duplicates == 0);
    std::set<std::pair<std::string, std::string>> inPlugin;
    for (const auto& n : brutalis::session::names())
    {
        CAPTURE(n.first, n.second);
        CHECK(inPlugin.insert(n).second);
        // A new name: append "<section> <name>" to tests/golden/parameters/session_names.txt.
        CHECK(list.contains(n));
    }
    for (const auto& n : list)
    {
        CAPTURE(n.first, n.second);
        // Removed or renamed: names are permanent once released.
        CHECK(inPlugin.contains(n));
    }
    // The session holds exactly these but version 1's menus, which are the
    // preset's since version 2 (M1.10 task 2): the patch is a preset section
    // and the changed slots a bank section, each with only its format of its
    // own (their names are the preset's and the bank's tracked lists).
    brutalis::PluginProcessor p{seeded(1)};
    const auto data = stateOf(p);
    const auto s = io::decodeSession(data.getData(), data.getSize(), brutalis::session::root);
    REQUIRE(s.has_value());
    std::set<std::pair<std::string, std::string>> written;
    for (const auto& section : s.value_or(io::SessionState{}).sections)
    {
        if (section.name == brutalis::presets::root || section.name == brutalis::banks::root)
        {
            CHECK(section.entries.size() == 1);
            CHECK(section.text(io::preset_names::format).has_value());
            continue;
        }
        CHECK(section.children.empty());
        for (const auto& e : section.entries)
        {
            CAPTURE(section.name, e.name);
            CHECK(list.contains({section.name, e.name}));
            CHECK(written.insert({section.name, e.name}).second);
        }
    }
    auto expected = list;
    std::erase_if(expected, [](const auto& n) { return n.first == brutalis::session::menusSection; });
    CHECK(written == expected);
    CHECK(s.value_or(io::SessionState{}).find(brutalis::session::rowsSection) == nullptr);
}

TEST_CASE("Session state: nothing allocates in a block: cells and readouts changing every block", "[plugin][state]")
{
    brutalis::PluginProcessor p{seeded(1)};
    prepare(p);
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer midi;
    midi.ensureSize(256);
    std::size_t allocations = 0;
    for (int b = 0; b < 64; ++b)
    {
        midi.clear();
        if (b == 0)
        {
            midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 10);
        }
        p.setSolo((b % 2) != 0);
        p.selectPart(static_cast<std::size_t>(b % 2));
        p.showStepPage(static_cast<std::size_t>(b % 2));
        p.setDestination(static_cast<std::size_t>(b % 16), mod::Destination::cutoffAB);
        p.setMiscSource(static_cast<std::size_t>(b % 4), mod::Source::velocity);
        p.setSettings(brutalis::InstanceSettings{
            .masterTuneHz = 430.0f + static_cast<float>(b),
            .driftCents = static_cast<float>(b % 3),
            .render = 8,
        });
        setRow(p, row("filter.a.cutoff"), static_cast<float>(b % 10));
        {
            const anoesis::test::AllocationCounter counter;
            p.processBlock(buffer, midi);
            allocations += counter.count();
        }
        (void)p.readout();
    }
    CHECK(allocations == 0);
    CHECK(p.rebuilds() == 0);
    CHECK(p.readout().block == 64);
}

TEST_CASE("Session state: threads: the GUI, saves and factor changes while the host renders", "[plugin][state]")
{
    brutalis::PluginProcessor p{seeded(1)};
    prepare(p, 128);
    std::atomic<bool> done{false};
    std::thread audio(
        [&]
        {
            juce::AudioBuffer<float> buffer(2, 128);
            juce::MidiBuffer midi;
            for (int b = 0; !done.load(std::memory_order_acquire); ++b)
            {
                midi.clear();
                if (b % 50 == 0)
                {
                    midi.addEvent(juce::MidiMessage::noteOn(1, 60 + (b % 12), static_cast<juce::uint8>(100)), 3);
                }
                hostRender(p, buffer, midi);
            }
        });
    std::thread gui(
        [&]
        {
            for (std::size_t i = 0; !done.load(std::memory_order_acquire); ++i)
            {
                p.setSolo((i % 2) != 0);
                p.selectPart(i % 2);
                p.setDestination(i % 16, mod::Destination::cutoffAB);
                setRow(p, row("filter.a.cutoff"), static_cast<float>(i % 10));
                (void)p.readout();
                (void)stateOf(p);
            }
        });
    // The message thread: factor changes, each a rebuild, a session load
    // between them, the audio running throughout.
    const auto saved = stateOf(p);
    for (std::uint32_t k = 0; k < 6; ++k)
    {
        p.setSettings(brutalis::InstanceSettings{.realtime = (k % 2 == 0) ? 1U : 2U});
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    load(p, saved);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    done.store(true, std::memory_order_release);
    audio.join();
    gui.join();
    CHECK(p.rebuilds() == 7);
    CHECK(p.readout().block > 0);
}

TEST_CASE("Session state: the report: the session's size, a save, a load and a rebuild", "[.][session-report]")
{
    // Median of 15, in a prepared instance at the decided settings (2x).
    const auto median = [](std::vector<double> v)
    {
        std::ranges::sort(v);
        return v[v.size() / 2];
    };
    using Clock = std::chrono::steady_clock;
    const auto since = [](Clock::time_point t)
    {
        return std::chrono::duration<double, std::micro>(Clock::now() - t).count();
    };
    std::vector<double> saves;
    std::vector<double> loads;
    std::vector<double> rebuilds;
    std::size_t bytes = 0;
    for (int i = 0; i < 15; ++i)
    {
        brutalis::PluginProcessor p{seeded(1)};
        prepare(p);
        touchEverything(p);
        p.setSettings(brutalis::InstanceSettings{});
        auto t = Clock::now();
        const auto data = stateOf(p);
        saves.push_back(since(t));
        bytes = data.getSize();
        t = Clock::now();
        load(p, data);
        loads.push_back(since(t));
        t = Clock::now();
        p.setSettings(brutalis::InstanceSettings{.realtime = 4});
        rebuilds.push_back(since(t));
    }
    std::cout << "| Session | Bytes | Save (µs) | Load, with its rebuild (µs) | A new factor, 2x to 4x (µs) |\n"
              << "|---|---|---|---|---|\n"
              << "| as built | " << bytes << " | " << median(saves) << " | " << median(loads) << " | "
              << median(rebuilds) << " |\n";
}
