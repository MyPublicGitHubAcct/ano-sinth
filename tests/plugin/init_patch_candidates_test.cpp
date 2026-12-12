// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.10 task 5, stage 1 (docs/interop/init-patch.md): the init patch's
// candidates and the factory content's on task 4's processor, unchanged.

#include "init_patch_candidates.hpp"

#include "bank_layout.hpp"
#include "locking.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"
#include "preset_layout.hpp"

#include "bench_patches.hpp"
#include "render_case.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace
{

namespace io = anoesis::interop;
namespace ip = anoesis::test::init_patch;
namespace rd = anoesis::test::render;
namespace bt = brutalis;

bool sameFloat(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

bool sameBits(const io::Patch& a, const io::Patch& b)
{
    return a.rows.size() == b.rows.size() && a.cells.size() == b.cells.size() &&
           std::ranges::equal(a.rows, b.rows, sameFloat) && std::ranges::equal(a.cells, b.cells, sameFloat);
}

std::size_t row(std::string_view id)
{
    const auto r = bt::rowIndex(id);
    REQUIRE(r.has_value());
    return r.value_or(0);
}

/// Every engine input the table's init patch gives, as settings.
std::vector<rd::Setting> initSettings()
{
    const auto& t = bt::parameterTable();
    const auto p = bt::initPatch();
    std::vector<float> values;
    values.reserve(t.rows.size());
    for (std::size_t r = 0; r < t.rows.size(); ++r)
    {
        values.push_back(bt::rowValueOf(t.rows[r], p.rows[r]));
    }
    std::vector<rd::Setting> out;
    out.reserve(t.outputs.size());
    for (const auto& o : t.outputs)
    {
        out.push_back({.param = o.param, .index = o.index, .value = bt::outputValue(o, values)});
    }
    return out;
}

/// A settings file in a temporary folder, removed with it.
struct Instance
{
    juce::File root = juce::File::createTempFile("brutalis-init-candidates");
    std::unique_ptr<bt::SettingsStore> store;
    io::MemoryClipboard clipboard;
    std::unique_ptr<bt::PluginProcessor> processor;

    Instance()
    {
        REQUIRE(root.createDirectory());
        store = std::make_unique<bt::SettingsStore>(root.getChildFile("Brutalis.settings"));
        const bt::InstanceSettings settings;
        processor = std::make_unique<bt::PluginProcessor>(bt::PluginProcessor::Options{
            .seed = 1,
            .store = store.get(),
            .settings = settings,
            .clipboard = &clipboard,
        });
        processor->setRateAndBufferSizeDetails(48000.0, 64);
        processor->prepareToPlay(48000.0, 64);
        idle();
    }
    ~Instance()
    {
        processor = nullptr;
        store = nullptr;
        (void)root.deleteRecursively();
    }
    Instance(const Instance&) = delete;
    Instance& operator=(const Instance&) = delete;
    Instance(Instance&&) = delete;
    Instance& operator=(Instance&&) = delete;

    void idle() const
    {
        play(juce::MidiBuffer{});
    }
    void play(juce::MidiBuffer midi) const
    {
        juce::AudioBuffer<float> buffer{2, 64};
        buffer.clear();
        processor->processBlock(buffer, midi);
    }
};

} // namespace

TEST_CASE("Init patch candidates: every row in exactly one group of the check", "[plugin][init-patch]")
{
    const auto checks = ip::defaultChecks();
    std::vector<std::size_t> used(checks.size(), 0);
    for (const auto& r : bt::parameterTable().rows)
    {
        const auto g = ip::checkOf(r.id);
        INFO(r.id);
        REQUIRE(g < checks.size());
        ++used[g];
    }
    for (std::size_t g = 0; g < checks.size(); ++g)
    {
        INFO(checks[g].rows);
        CHECK(used[g] > 0);
    }
}

TEST_CASE("Init patch candidates: a new instance and Clear give the init patch as built", "[plugin][init-patch]")
{
    const Instance fresh;
    CHECK(sameBits(fresh.processor->patch(), bt::initPatch()));

    const Instance other;
    auto p = bt::initPatch();
    p.rows[row("voice.polyphony")] = 0.5f;
    p.rows[row("fx.chorus.on")] = 1.0f;
    p.cells[0] = 3.0f;
    other.processor->load(p);
    other.idle();
    REQUIRE_FALSE(sameBits(other.processor->patch(), bt::initPatch()));
    other.processor->clear();
    other.idle();
    CHECK(sameBits(other.processor->patch(), bt::initPatch()));
}

TEST_CASE("Init patch candidates: the evidence's candidate plays three notes of a chord, the chorus in Dual",
          "[plugin][init-patch]")
{
    const auto candidates = ip::initCandidates();
    REQUIRE(candidates.size() == 2);
    const auto evidence = ip::candidatePatch(candidates[1]);
    const auto& rows = bt::parameterTable().rows;
    CHECK(sameFloat(bt::rowValueOf(rows[row("voice.polyphony")], evidence.rows[row("voice.polyphony")]), 3.0f));
    CHECK(sameFloat(bt::rowValueOf(rows[row("fx.chorus.mode")], evidence.rows[row("fx.chorus.mode")]), 1.0f));
    CHECK(sameBits(ip::candidatePatch(candidates[0]), bt::initPatch()));

    for (const auto& [patch, notes] : {std::pair{ip::candidatePatch(candidates[0]), 4U}, std::pair{evidence, 3U}})
    {
        const Instance i;
        i.processor->load(patch);
        i.idle();
        juce::MidiBuffer chord;
        for (const int k : {48, 52, 55, 60})
        {
            chord.addEvent(juce::MidiMessage::noteOn(1, k, static_cast<juce::uint8>(100)), 0);
        }
        i.play(chord);
        i.idle();
        CHECK(i.processor->readout().activeNotes == notes);
    }
}

TEST_CASE("Init patch candidates: the init patch's own engine inputs invert to it", "[plugin][init-patch]")
{
    const auto settings = initSettings();
    auto start = bt::initPatch();
    // Start every row away from its default, so nothing is found by luck.
    for (auto& v : start.rows)
    {
        v = v < 0.5f ? 1.0f : 0.0f;
    }
    const auto inv = ip::invert(settings, start);
    for (const auto& m : inv.misses)
    {
        UNSCOPED_INFO("Param " << static_cast<int>(m.param) << "[" << int{m.index} << "] wanted " << m.wanted << " got "
                               << m.got << ": " << m.why);
    }
    CHECK(inv.misses.empty());
    CHECK(inv.exact == settings.size());
    // Every output as the init patch gives it. A row may differ in its bits
    // and give the same input (a default off the host's grid).
    const auto& t = bt::parameterTable();
    const auto init = bt::initPatch();
    std::size_t differing = 0;
    for (const auto& o : t.outputs)
    {
        const auto a = static_cast<std::size_t>(o.a);
        const auto b = static_cast<std::size_t>(o.b < 0 ? o.a : o.b);
        const auto value = [&](const io::Patch& p)
        {
            const std::array<float, 2> v{bt::rowValueOf(t.rows[a], p.rows[a]), bt::rowValueOf(t.rows[b], p.rows[b])};
            return o.law(v[0], o.b < 0 ? 0.0f : v[1]);
        };
        differing += sameFloat(value(inv.patch), value(init)) ? 0 : 1;
    }
    CHECK(differing == 0);
}

TEST_CASE("Init patch candidates: settings to rows, by hand", "[plugin][init-patch]")
{
    using lib = anoesis::dsp::engine::Param;
    const std::vector<rd::Setting> s{
        {.param = lib::cutoff, .index = 0, .value = 6.0f},
        {.param = lib::slotVolume, .index = 1, .value = 0.8f},
        {.param = lib::filterResponse, .index = 1, .value = 1.0f},
        {.param = lib::routeDestination, .index = 9, .value = 4.0f},
        {.param = lib::masterTune, .index = 0, .value = 1.0f},
        {.param = lib::delaySync, .index = 0, .value = 1.0f},
    };
    const auto inv = ip::invert(s, bt::initPatch());
    const auto& rows = bt::parameterTable().rows;
    CHECK(sameFloat(bt::rowValueOf(rows[row("filter.a.cutoff")], inv.patch.rows[row("filter.a.cutoff")]), 6.0f));
    CHECK(sameFloat(inv.patch.cells[9], 4.0f));
    CHECK(inv.notARow == 1);
    // The delay's Sync is the shared Sync: the LFOs' and the arpeggiator's
    // move with it, but no setting asked for those, so nothing missed.
    CHECK(sameFloat(bt::rowValueOf(rows[row("tempo.sync")], inv.patch.rows[row("tempo.sync")]), 1.0f));
}

TEST_CASE("Init patch candidates: the examples as presets, through the preset codec exactly", "[plugin][init-patch]")
{
    const auto patches = rd::benchmarkPatches();
    const auto presets = ip::examplePresets(patches);
    REQUIRE(presets.size() == ip::examples().size());
    CHECK(sameBits(presets.front().patch, bt::initPatch()));
    for (const auto& p : presets)
    {
        INFO(p.meta.name);
        const auto text = io::encodePreset(bt::presets::layout(), p);
        const auto back = io::decodePreset(bt::presets::layout(), {text.data(), text.size()});
        REQUIRE(back.preset.has_value());
        CHECK(sameBits(back.preset.value_or(io::Preset{}).patch, p.patch));
        CHECK(back.preset.value_or(io::Preset{}).meta.name == p.meta.name);
    }
}

TEST_CASE("Init patch candidates: the factory bank, whole or only its examples, loads the same", "[plugin][init-patch]")
{
    const auto bank = ip::factoryBank(ip::examplePresets(rd::benchmarkPatches()));
    const auto whole = ip::bankText(bank, false);
    const auto only = ip::bankText(bank, true);
    CHECK(only.size() * 20 < whole.size());
    const auto a = io::decodeBank(bt::banks::layout(), bt::presets::layout(), {whole.data(), whole.size()});
    const auto b = io::decodeBank(bt::banks::layout(), bt::presets::layout(), {only.data(), only.size()});
    REQUIRE(a.bank.has_value());
    REQUIRE(b.bank.has_value());
    CHECK(b.missing == bt::banks::slots - ip::examples().size());
    const auto ab = a.bank.value_or(io::Bank{});
    const auto bb = b.bank.value_or(io::Bank{});
    REQUIRE(ab.presets.size() == bb.presets.size());
    for (std::size_t s = 0; s < ab.presets.size(); ++s)
    {
        CHECK(io::samePreset(ab.presets[s], bb.presets[s]));
    }
    CHECK(bb.subBankNames.front() == "Examples");
    CHECK(bb.presets[2].meta.name == "Arp Bass");
}

TEST_CASE("Init patch candidates: the examples play the benchmark patches' sound", "[plugin][init-patch]")
{
    // Against the engine playing each benchmark patch: init, pad and
    // arp-bass to the bit; effects and modulation within the host values'
    // reach (the nearest a knob gives, a last-bit rounding); everything
    // apart, as its delay is synced and its LFOs free, which one Sync can't
    // hold. Bit for bit only where every value is reached exactly (init):
    // the others' nearest values round with the compiler's contraction.
    struct Expect
    {
        std::string_view name;
        double belowDb = 0.0; ///< the difference's RMS re the sound, at most
    };
    const auto patches = rd::benchmarkPatches();
    for (const auto& e : {
             Expect{.name = "init", .belowDb = -200.0},
             Expect{.name = "pad", .belowDb = -100.0},
             Expect{.name = "arp-bass", .belowDb = -100.0},
             Expect{.name = "effects", .belowDb = -100.0},
             Expect{.name = "modulation", .belowDb = -55.0},
         })
    {
        INFO(e.name);
        const auto* b = rd::findPatch(patches, e.name);
        REQUIRE(b != nullptr);
        const ip::Play play{.keys = b->keys, .heldSeconds = 0.3, .tailSeconds = 0.1, .bpm = b->base.bpm};
        const auto engine = ip::renderEngine(b->base.patch, 1, play);
        const auto processor = ip::renderProcessor(ip::benchAsPreset(*b).patch, 1, play);
        const auto d = ip::compare(processor, engine);
        CHECK(d.differenceDb <= e.belowDb);
        CHECK(d.peakDb > -30.0);
    }
    const auto* everything = rd::findPatch(patches, "everything");
    REQUIRE(everything != nullptr);
    const ip::Play play{.keys = everything->keys, .heldSeconds = 0.3, .tailSeconds = 0.1};
    const auto d = ip::compare(ip::renderProcessor(ip::benchAsPreset(*everything).patch, 1, play),
                               ip::renderEngine(everything->base.patch, 1, play));
    CHECK(d.differenceDb > -20.0);
}
