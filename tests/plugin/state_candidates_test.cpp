// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The state outside presets' candidates (M1.9 task 4, stage 1;
// docs/interop/session-state.md): the session's encodings, a session
// restored into a new instance, the cells' events against the engine given
// the same events, the settings file in its two scopes, a new oversampling
// factor, a restored seed, the readouts, no allocation, and the threads.

#include "state_candidates.hpp"

#include "allocation_counter.hpp"
#include "engine_outputs.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"

#include <anoesis/dsp/modulation/registry.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace st = anoesis::test::state;
namespace lib = anoesis::dsp::engine;
namespace mod = anoesis::dsp::modulation;
using Catch::Matchers::WithinULP;

namespace
{

constexpr int block = 512;

std::vector<st::Note> chord(int length)
{
    return {
        st::Note{.key = 48, .start = 0, .length = length},
        st::Note{.key = 55, .start = 0, .length = length},
        st::Note{.key = 64, .start = 0, .length = length},
    };
}

void prepare(st::StateProcessor& p)
{
    p.setRateAndBufferSizeDetails(st::rate, block);
    p.prepareToPlay(st::rate, block);
}

/// A temporary settings file, removed at the end of the test.
struct TempFile
{
    juce::File file = juce::File::createTempFile("settings");
    TempFile() = default;
    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;
    TempFile(TempFile&&) = delete;
    TempFile& operator=(TempFile&&) = delete;
    ~TempFile()
    {
        file.deleteFile();
    }
};

/// A session that touches everything: every row moved, menus, Solo on Part
/// B, the step page.
void touchEverything(st::StateProcessor& p)
{
    st::randomiseRows(p, 11);
    p.setDestination(3, mod::Destination::cutoffAB);
    p.setDestination(12, mod::Destination::pitchA);
    p.setMiscSource(1, mod::Source::velocity);
    p.setSolo(true);
    p.selectPart(1);
    p.showStepPage(1);
}

bool sameBits(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

/// The rows whose values differ (bitwise) between two snapshots, in order.
std::size_t rowsDiffering(const st::Snapshot& a, const st::Snapshot& b)
{
    std::size_t count = 0;
    for (std::size_t i = 0; i < a.rows.size(); ++i)
    {
        const bool same =
            i < b.rows.size() && a.rows[i].first == b.rows[i].first && sameBits(a.rows[i].second, b.rows[i].second);
        count += same ? 0 : 1;
    }
    return count;
}

st::Settings withFormat(st::Format f)
{
    st::Settings s;
    s.format = f;
    return s;
}

} // namespace

TEST_CASE("the session's encodings: the exact ones read back every row to the bit", "[plugin][state]")
{
    for (const auto f : {st::Format::xmlExact, st::Format::valueTree, st::Format::xmlJuce, st::Format::json})
    {
        st::StateProcessor p(withFormat(f), nullptr, 1);
        touchEverything(p);
        const auto before = p.snapshot();
        const auto data = st::encode(before, f);
        const auto after = st::decode(data.getData(), data.getSize(), f);
        INFO("format " << static_cast<int>(f));
        REQUIRE(after.has_value());
        const auto& a = after.value_or(st::Snapshot{});
        CHECK(a.seed == before.seed);
        CHECK(a.version == before.version);
        CHECK(a.rows.size() == before.rows.size());
        CHECK(a.menus == before.menus);
        CHECK(a.interface.size() == before.interface.size());
        CHECK(a.settings.size() == before.settings.size());
        const auto differing = rowsDiffering(before, a);
        if (f == st::Format::xmlExact || f == st::Format::valueTree)
        {
            CHECK(differing == 0);
        }
        // Every encoding stays within a float's rounding.
        for (std::size_t i = 0; i < before.rows.size() && i < a.rows.size(); ++i)
        {
            CHECK_THAT(a.rows[i].second, WithinULP(before.rows[i].second, 1));
        }
    }
}

TEST_CASE("a session restores into a new instance: rows, menus, interface state, settings, seed", "[plugin][state]")
{
    for (const auto f : {st::Format::xmlExact, st::Format::valueTree})
    {
        auto settings = withFormat(f);
        settings.values = st::Values::hostValue;
        st::StateProcessor a(settings, nullptr, 7);
        touchEverything(a);
        st::Globals g;
        g.masterTuneHz = 432.0f;
        g.driftCents = 0.0f;
        a.setGlobals(g);
        juce::MemoryBlock data;
        a.getStateInformation(data);

        st::StateProcessor b(settings, nullptr, 99);
        b.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
        const auto sa = a.snapshot();
        const auto sb = b.snapshot();
        CHECK(rowsDiffering(sa, sb) == 0);
        CHECK(sb.menus == sa.menus);
        CHECK(sb.interface == sa.interface);
        CHECK(sb.settings == sa.settings);
        CHECK(b.seed() == 7);
        CHECK(b.unknownOnLoad() == 0);
        CHECK(b.missingOnLoad() == 0);
        CHECK(st::sameGlobals(b.globals(), g));
    }
}

TEST_CASE("a row stored in its own units can come back one rounding off; a host value comes back exact",
          "[plugin][state]")
{
    for (const auto v : {st::Values::hostValue, st::Values::rowUnits})
    {
        st::Settings s;
        s.values = v;
        st::StateProcessor a(s, nullptr, 1);
        st::randomiseRows(a, 11);
        juce::MemoryBlock data;
        a.getStateInformation(data);
        st::StateProcessor b(s, nullptr, 1);
        b.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
        std::size_t hostDiffers = 0;
        std::size_t valueDiffers = 0;
        for (std::size_t r = 0; r < brutalis::parameterTable().rows.size(); ++r)
        {
            hostDiffers += sameBits(a.parameter(r).getValue(), b.parameter(r).getValue()) ? 0U : 1U;
            valueDiffers += sameBits(a.parameter(r).value(), b.parameter(r).value()) ? 0U : 1U;
        }
        INFO("host values differing " << hostDiffers << ", row values differing " << valueDiffers);
        if (v == st::Values::hostValue)
        {
            CHECK(hostDiffers == 0);
            CHECK(valueDiffers == 0);
        }
        else
        {
            CHECK(hostDiffers > 0);
        }
    }
}

TEST_CASE("a session load: unknown names ignored, missing rows at their defaults, unknown keys as None",
          "[plugin][state]")
{
    st::Settings rowUnits;
    rowUnits.values = st::Values::rowUnits;
    st::StateProcessor p(rowUnits, nullptr, 1);
    const auto cutoff = st::row("filter.a.cutoff");
    REQUIRE(cutoff < brutalis::parameterTable().rows.size());
    st::setRow(p, cutoff, 3.0f);
    p.setDestination(0, mod::Destination::cutoffAB);

    st::Snapshot s;
    s.seed = 5;
    s.rows = {{"filter.a.resonance", 4.0f}, {"osc.z9.volume", 1.0f}};
    s.menus = {{st::destinationName(1), "a.future.destination"}, {st::destinationName(2), "filter.cutoff.ab"}};
    s.interface = {{"ui.solo", 1.0f}, {"ui.future_view", 2.0f}};
    REQUIRE(p.restore(s));
    CHECK(p.unknownOnLoad() == 2); // osc.z9.volume, ui.future_view
    CHECK(p.missingOnLoad() == brutalis::parameterTable().rows.size() - 1);
    CHECK_THAT(p.parameter(cutoff).value(), WithinULP(brutalis::parameterTable().rows[cutoff].defaultValue, 0));
    CHECK_THAT(p.parameter(st::row("filter.a.resonance")).value(), WithinULP(4.0f, 0));
    // A menu the session doesn't hold, and a key this build doesn't know: None.
    CHECK_THAT(p.cell(st::Cell::destination, 0), WithinULP(static_cast<float>(mod::Destination::none), 0));
    CHECK_THAT(p.cell(st::Cell::destination, 1), WithinULP(static_cast<float>(mod::Destination::none), 0));
    CHECK_THAT(p.cell(st::Cell::destination, 2), WithinULP(static_cast<float>(mod::Destination::cutoffAB), 0));
    CHECK_THAT(p.cell(st::Cell::solo), WithinULP(1.0f, 0));
}

TEST_CASE("data that isn't a session changes nothing", "[plugin][state]")
{
    for (const auto f : {st::Format::xmlJuce, st::Format::xmlExact, st::Format::valueTree, st::Format::json})
    {
        st::StateProcessor p(withFormat(f), nullptr, 1);
        touchEverything(p);
        const auto before = p.snapshot();
        const std::string junk = "not a session at all";
        p.setStateInformation(junk.data(), static_cast<int>(junk.size()));
        p.setStateInformation(nullptr, 0);
        const auto after = p.snapshot();
        CHECK(rowsDiffering(before, after) == 0);
        CHECK(after.menus == before.menus);
        CHECK(after.interface == before.interface);
        CHECK(p.seed() == 1);
        CHECK(p.rebuilds() == 0);
    }
}

TEST_CASE("Solo off on load, when chosen: a session never reopens with a part silenced", "[plugin][state]")
{
    const st::Settings defaults;
    st::StateProcessor a(defaults, nullptr, 1);
    a.setSolo(true);
    a.selectPart(1);
    juce::MemoryBlock data;
    a.getStateInformation(data);
    st::Settings off;
    off.solo = st::SoloOnLoad::off;
    st::StateProcessor b(off, nullptr, 2);
    b.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
    CHECK_THAT(b.cell(st::Cell::solo), WithinULP(0.0f, 0));
    CHECK_THAT(b.cell(st::Cell::partSelect), WithinULP(1.0f, 0));
}

TEST_CASE("interface state, menus, tuning and drift reach the engine at the next block's start, to the bit",
          "[plugin][state]")
{
    const auto& table = brutalis::parameterTable();
    const auto amount = st::row("mod.misc_2a.amount_1");
    const auto lfoAmount = st::row("mod.lfo_1.amount_1");
    REQUIRE(amount < table.rows.size());
    REQUIRE(lfoAmount < table.rows.size());

    const st::Settings defaults;
    st::StateProcessor p(defaults, nullptr, 3);
    prepare(p);

    // The reference: the engine given the same events itself.
    lib::Synth ref(brutalis::sharedMinBlepTable(), 3);
    brutalis::EngineOutputs outs(table);
    outs.applyDefaults(ref);
    const st::Globals g0;
    ref.setImmediately(lib::Param::masterTune, g0.masterTuneHz);
    for (std::size_t i = 0; i < lib::Synth::Allocator::maxVoices; ++i)
    {
        ref.voices().voice(i).drift().setDepthCents(g0.driftCents);
    }
    // The menus at None, as the processor sets them at construction.
    for (std::size_t slot = 0; slot < st::destinationMenus; ++slot)
    {
        ref.setImmediately(lib::Param::routeDestination, 0.0f, static_cast<std::uint8_t>(slot));
    }
    for (std::size_t slot = st::firstMiscSlot; slot < mod::slotCount; ++slot)
    {
        ref.setImmediately(lib::Param::routeSource, 0.0f, static_cast<std::uint8_t>(slot));
    }
    ref.setOversampling(g0.realtime);
    ref.prepare(anoesis::dsp::ProcessSpec{
        .sampleRate = static_cast<float>(st::rate),
        .maxBlockSize = block,
        .numChannels = 2,
    });

    const auto ev = [](lib::Param prm, float v, std::size_t index)
    {
        lib::EngineEvent e;
        e.kind = lib::EventKind::parameter;
        e.param = prm;
        e.value = v;
        e.index = static_cast<std::uint8_t>(index);
        return e;
    };
    const auto note = [](std::uint8_t key)
    {
        lib::EngineEvent e;
        e.kind = lib::EventKind::midi;
        e.midi = lib::MidiMessage{.kind = lib::MidiKind::noteOn, .channel = 0, .number = key, .value = 100};
        return e;
    };

    constexpr int blocks = 24;
    std::vector<float> outL(static_cast<std::size_t>(blocks) * block);
    std::vector<float> outR(outL.size());
    std::vector<float> refL(outL.size());
    std::vector<float> refR(outL.size());
    juce::AudioBuffer<float> buffer(2, block);
    for (int b = 0; b < blocks; ++b)
    {
        std::vector<lib::EngineEvent> events;
        juce::MidiBuffer midi;
        switch (b)
        {
        case 0:
            st::setRow(p, amount, 6.0f);
            st::setRow(p, lfoAmount, -4.0f);
            // The engine takes the parameter's value: the host value read back.
            outs.receive(amount, p.parameter(amount).value());
            outs.receive(lfoAmount, p.parameter(lfoAmount).value());
            outs.send([&](const lib::EngineEvent& e) { events.push_back(e); });
            midi.addEvent(juce::MidiMessage::noteOn(1, 48, static_cast<juce::uint8>(100)), 0);
            midi.addEvent(juce::MidiMessage::noteOn(1, 64, static_cast<juce::uint8>(100)), 0);
            events.push_back(note(48));
            events.push_back(note(64));
            break;
        case 3:
            p.setSolo(true);
            p.selectPart(1);
            events.push_back(ev(lib::Param::solo, 1.0f, 0));
            events.push_back(ev(lib::Param::partSelect, 0.0f, 1));
            break;
        case 6:
            p.selectPart(0);
            p.setSolo(false);
            events.push_back(ev(lib::Param::solo, 0.0f, 0));
            events.push_back(ev(lib::Param::partSelect, 0.0f, 0));
            break;
        case 8:
            p.setDestination(4, mod::Destination::cutoffAB);
            p.setMiscSource(2, mod::Source::velocity);
            p.setDestination(12, mod::Destination::pitchAB);
            events.push_back(ev(lib::Param::routeDestination, static_cast<float>(mod::Destination::cutoffAB), 4));
            events.push_back(ev(lib::Param::routeDestination, static_cast<float>(mod::Destination::pitchAB), 12));
            events.push_back(ev(lib::Param::routeSource, static_cast<float>(mod::Source::velocity), 12));
            events.push_back(ev(lib::Param::routeSource, static_cast<float>(mod::Source::velocity), 13));
            break;
        case 12:
        {
            auto g = p.globals();
            g.masterTuneHz = 432.0f;
            p.setGlobals(g);
            events.push_back(ev(lib::Param::masterTune, 432.0f, 0));
            break;
        }
        case 16:
        {
            auto g = p.globals();
            g.driftCents = 0.0f;
            p.setGlobals(g);
            for (std::size_t i = 0; i < lib::Synth::Allocator::maxVoices; ++i)
            {
                ref.voices().voice(i).drift().setDepthCents(0.0f);
            }
            break;
        }
        default:
            break;
        }
        buffer.clear();
        st::hostRender(p, buffer, midi);
        CHECK(p.cellEvents() + p.rowEvents() == events.size() - static_cast<std::size_t>(midi.getNumEvents()));
        const auto at = static_cast<std::ptrdiff_t>(b) * block;
        const std::array<float*, 2> ch{refL.data() + at, refR.data() + at};
        ref.process(anoesis::dsp::AudioBlock{ch.data(), 2, block}, events);
        for (int i = 0; i < block; ++i)
        {
            const int k = (b * block) + i;
            outL[static_cast<std::size_t>(k)] = buffer.getSample(0, i);
            outR[static_cast<std::size_t>(k)] = buffer.getSample(1, i);
        }
    }
    std::size_t first = outL.size();
    for (std::size_t i = 0; i < outL.size(); ++i)
    {
        if (!sameBits(outL[i], refL[i]) || !sameBits(outR[i], refR[i]))
        {
            first = i;
            break;
        }
    }
    INFO("first difference at sample " << first << " (block " << (first / block) << ")");
    CHECK(first == outL.size());
    CHECK(p.rebuilds() == 0);
}

TEST_CASE("the settings file: global scope changes every running instance, session scope only new ones",
          "[plugin][state]")
{
    const TempFile tmp;
    st::SettingsStore store(tmp.file);
    CHECK(st::sameGlobals(store.values(), st::Globals{}));

    st::Settings global;
    global.scope = st::Scope::global;
    st::Settings session;
    session.scope = st::Scope::session;
    const st::StateProcessor g1(global, &store, 1);
    const st::StateProcessor g2(global, &store, 2);
    const st::StateProcessor s1(session, &store, 3);

    st::Globals changed;
    changed.masterTuneHz = 432.0f;
    changed.driftCents = 0.0f;
    store.set(changed);
    CHECK(st::sameGlobals(g1.globals(), changed));
    CHECK(st::sameGlobals(g2.globals(), changed));
    CHECK(st::sameGlobals(s1.globals(), st::Globals{}));
    // A new session-scope instance starts from the file.
    const st::StateProcessor s2(session, &store, 4);
    CHECK(st::sameGlobals(s2.globals(), changed));
    // The file holds it.
    const st::SettingsStore again(tmp.file);
    CHECK(st::sameGlobals(again.values(), changed));
}

TEST_CASE("the settings file: another process's write is seen when the file is read again", "[plugin][state]")
{
    const TempFile tmp;
    st::SettingsStore here(tmp.file);
    st::SettingsStore otherProcess(tmp.file);
    st::Settings global;
    global.scope = st::Scope::global;
    const st::StateProcessor p(global, &here, 1);
    CHECK_FALSE(here.reloadIfChanged());

    st::Globals changed;
    changed.realtime = 1;
    changed.masterTuneHz = 443.5f;
    otherProcess.set(changed);
    CHECK(st::sameGlobals(here.values(), st::Globals{}));
    CHECK(here.reloadIfChanged());
    CHECK(st::sameGlobals(here.values(), changed));
    CHECK(st::sameGlobals(p.globals(), changed));
    CHECK_FALSE(here.reloadIfChanged());
}

TEST_CASE("the settings file: missing or broken gives the defaults, and the next write replaces it", "[plugin][state]")
{
    const TempFile tmp;
    REQUIRE(tmp.file.deleteFile());
    {
        const st::SettingsStore missing(tmp.file);
        CHECK(st::sameGlobals(missing.values(), st::Globals{}));
    }
    REQUIRE(tmp.file.replaceWithText("<PROPERTIES><VALUE name=\"master_tune\" val="));
    st::SettingsStore broken(tmp.file);
    CHECK(st::sameGlobals(broken.values(), st::Globals{}));
    st::Globals changed;
    changed.render = 8;
    broken.set(changed);
    const st::SettingsStore again(tmp.file);
    CHECK(st::sameGlobals(again.values(), changed));
}

TEST_CASE("a session reopens with its own settings in session scope, the user's in global scope", "[plugin][state]")
{
    const TempFile tmp;
    st::SettingsStore store(tmp.file);
    for (const auto scope : {st::Scope::session, st::Scope::global})
    {
        st::Settings s;
        s.scope = scope;
        st::StateProcessor a(s, &store, 1);
        st::Globals saved;
        saved.masterTuneHz = 432.0f;
        if (scope == st::Scope::global)
        {
            store.set(saved);
        }
        else
        {
            a.setGlobals(saved);
        }
        juce::MemoryBlock data;
        a.getStateInformation(data);
        // Later the user's default is 440 again; the session is reopened.
        store.set(st::Globals{});
        st::StateProcessor b(s, &store, 2);
        b.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
        const float expected = (scope == st::Scope::session) ? 432.0f : 440.0f;
        CHECK_THAT(b.globals().masterTuneHz, WithinULP(expected, 0));
    }
}

TEST_CASE("a new oversampling factor: suspend rebuilds the engine at once, nextPrepare waits", "[plugin][state]")
{
    for (const auto r : {st::Rebuild::suspend, st::Rebuild::nextPrepare})
    {
        st::Settings s;
        s.rebuild = r;
        st::StateProcessor p(s, nullptr, 1);
        prepare(p);
        CHECK(p.engine().oversampling() == 2);
        auto g = p.globals();
        g.realtime = 4;
        p.setGlobals(g);
        const std::size_t now = (r == st::Rebuild::suspend) ? 4 : 2;
        CHECK(p.engine().oversampling() == now);
        CHECK(p.rebuilds() == ((r == st::Rebuild::suspend) ? 1U : 0U));
        // The render factor isn't the one in use: no rebuild.
        g.render = 16;
        p.setGlobals(g);
        CHECK(p.rebuilds() == ((r == st::Rebuild::suspend) ? 1U : 0U));
        prepare(p);
        CHECK(p.engine().oversampling() == 4);
        p.setNonRealtime(true);
        prepare(p);
        CHECK(p.engine().oversampling() == 16);
        // It still plays after the rebuild.
        const auto notes = chord(4000);
        const auto out = st::render(p, 4096, block, notes, {});
        float peak = 0.0f;
        for (const float x : out)
        {
            peak = std::max(peak, std::abs(x));
        }
        CHECK(peak > 0.01f);
    }
}

TEST_CASE("a restored seed: after a reset the passage is the original's to the bit, only if the seed is restored",
          "[plugin][state]")
{
    for (const auto seedRestore : {st::SeedRestore::rebuild, st::SeedRestore::ignore})
    {
        st::Settings s;
        s.seed = seedRestore;
        const auto notes = chord(9000);
        st::StateProcessor a(s, nullptr, 7);
        prepare(a);
        st::setRow(a, st::row("filter.a.cutoff"), 6.0f);
        st::setRow(a, st::row("fx.delay.on"), 1.0f);
        a.setDestination(4, mod::Destination::cutoffAB);
        st::setRow(a, st::row("mod.lfo_1.amount_1"), 3.0f);
        (void)st::render(a, 12000, block, notes, {});
        juce::MemoryBlock data;
        a.getStateInformation(data);
        a.reset();
        const auto original = st::render(a, 24000, block, notes, {});

        st::StateProcessor b(s, nullptr, 99);
        prepare(b);
        b.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
        (void)st::render(b, 12000, block, {}, {});
        b.reset();
        const auto restored = st::render(b, 24000, block, notes, {});
        if (seedRestore == st::SeedRestore::rebuild)
        {
            CHECK(restored == original);
        }
        else
        {
            CHECK(st::differenceDb(original, restored) > -100.0);
        }
    }
}

TEST_CASE("the readouts: the meter and the Voices readout as the engine has them after the block", "[plugin][state]")
{
    for (const auto mode : {st::Publish::atomics, st::Publish::seqlock})
    {
        st::Settings s;
        s.publish = mode;
        st::StateProcessor p(s, nullptr, 1);
        prepare(p);
        st::setRow(p, st::row("mix.a"), 10.0f);
        const auto notes = chord(48000);
        (void)st::render(p, 8192, block, notes, {});
        const auto r = p.readout();
        const auto& meter = p.engine().meter();
        CHECK_THAT(r.left, WithinULP(meter.channel(0).reading(), 0));
        CHECK_THAT(r.right, WithinULP(meter.channel(1).reading(), 0));
        CHECK(r.overLeft == meter.channel(0).over());
        CHECK(r.activeNotes == 3);
        CHECK(r.activeVoices == p.engine().voices().activeVoices());
        CHECK(r.maximumVoices == p.engine().voices().maximumVoices());
        CHECK(r.block == 16);
        CHECK(r.left > 0.0f);
    }
}

TEST_CASE("the readouts across threads: the sequence lock never mixes two blocks", "[plugin][state]")
{
    for (const auto mode : {st::Publish::seqlock, st::Publish::atomics})
    {
        st::ReadoutPublisher publisher(mode);
        std::atomic<bool> done{false};
        std::size_t mixed = 0;
        std::size_t reads = 0;
        std::thread gui(
            [&]
            {
                while (!done.load(std::memory_order_acquire))
                {
                    const auto r = publisher.read();
                    const auto k = static_cast<std::uint32_t>(r.block);
                    const bool one = r.activeVoices == k && r.maximumVoices == k && r.activeNotes == k &&
                                     sameBits(r.left, static_cast<float>(k)) &&
                                     sameBits(r.right, static_cast<float>(k)) && r.overLeft == ((k & 1U) != 0);
                    mixed += one ? 0 : 1;
                    ++reads;
                }
            });
        for (std::uint32_t k = 1; k <= 200000; ++k)
        {
            publisher.publish(st::Readout{
                .left = static_cast<float>(k),
                .right = static_cast<float>(k),
                .overLeft = (k & 1U) != 0,
                .overRight = (k & 1U) != 0,
                .activeVoices = k,
                .maximumVoices = k,
                .activeNotes = k,
                .block = k,
            });
        }
        done.store(true, std::memory_order_release);
        gui.join();
        INFO("reads " << reads << ", mixed " << mixed);
        if (mode == st::Publish::seqlock)
        {
            CHECK(mixed == 0);
        }
        CHECK(reads > 0);
    }
}

TEST_CASE("nothing allocates in a block: cells, settings and readouts changing every block", "[plugin][state]")
{
    const st::Settings defaults;
    st::StateProcessor p(defaults, nullptr, 1);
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
        auto g = p.globals();
        g.masterTuneHz = 430.0f + static_cast<float>(b);
        g.driftCents = static_cast<float>(b % 3);
        g.render = 8;
        p.setGlobals(g);
        st::setRow(p, st::row("filter.a.cutoff"), static_cast<float>(b % 10));
        {
            const anoesis::test::AllocationCounter counter;
            p.processBlock(buffer, midi);
            allocations += counter.count();
        }
        (void)p.readout();
    }
    CHECK(allocations == 0);
    CHECK(p.rebuilds() == 0);
}

TEST_CASE("threads: the GUI, a save and a factor change while the host renders", "[plugin][state]")
{
    const st::Settings defaults;
    st::StateProcessor p(defaults, nullptr, 1);
    prepare(p);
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
                st::hostRender(p, buffer, midi);
            }
        });
    std::thread gui(
        [&]
        {
            for (std::size_t i = 0; !done.load(std::memory_order_acquire); ++i)
            {
                p.setSolo((i & 1U) != 0);
                p.selectPart(i & 1U);
                p.setDestination(i % 16, mod::Destination::cutoffAB);
                st::setRow(p, st::row("filter.a.cutoff"), static_cast<float>(i % 10));
                (void)p.readout();
                juce::MemoryBlock data;
                p.getStateInformation(data);
            }
        });
    // The message thread: oversampling changes, each a rebuild, with the
    // audio running between them.
    for (std::uint32_t k = 0; k < 6; ++k)
    {
        auto g = p.globals();
        g.realtime = (k % 2 == 0) ? 1 : 2;
        p.setGlobals(g);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    done.store(true, std::memory_order_release);
    audio.join();
    gui.join();
    CHECK(p.rebuilds() == 6);
    CHECK(p.readout().block > 0);
}

TEST_CASE("a duplicated track keeps its own seed; a reopened session takes its saved one", "[plugin][state]")
{
    st::Settings s;
    s.seed = st::SeedRestore::unlessTaken;
    juce::MemoryBlock data;
    {
        st::StateProcessor original(s, nullptr, 7);
        original.getStateInformation(data);
        // The host duplicates the track while the original lives.
        st::StateProcessor duplicate(s, nullptr, 99);
        duplicate.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
        CHECK(duplicate.seed() == 99);
        CHECK(duplicate.rebuilds() == 1);
        // An instance loading its own state keeps its seed.
        original.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
        CHECK(original.seed() == 7);
    }
    // The project is closed and reopened: the seed is free again.
    st::StateProcessor reopened(s, nullptr, 5);
    reopened.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
    CHECK(reopened.seed() == 7);
}
