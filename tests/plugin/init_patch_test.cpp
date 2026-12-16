// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The init patch and the factory content as decided (M1.10 task 5, stage 2;
// docs/interop/init-patch.md#as-built): Polyphony 3 and the chorus in Dual;
// the factory bank in the binary, its Examples generated from the
// representative patches; a new instance on it; a session naming it by its
// version; the init-patch benchmark patch the table's init patch.

#include "init_patch_candidates.hpp"

#include "bank_layout.hpp"
#include "locking.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"
#include "preset_layout.hpp"
#include "session_layout.hpp"

#include "bench_patches.hpp"
#include "render_case.hpp"

#include <anoesis/test/golden.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <memory>
#include <optional>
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
namespace lib = anoesis::dsp::engine;

using Catch::Matchers::WithinAbs;

constexpr int block = 64;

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

float defaultOf(std::string_view id)
{
    return bt::parameterTable().rows[row(id)].defaultValue;
}

/// A settings file and a content folder in a temporary folder, removed with
/// it.
struct Folder
{
    juce::File root = juce::File::createTempFile("brutalis-init-patch");
    std::unique_ptr<bt::SettingsStore> store;
    io::MemoryClipboard clipboard;

    Folder()
    {
        REQUIRE(root.createDirectory());
        store = std::make_unique<bt::SettingsStore>(root.getChildFile("Brutalis.settings"));
        REQUIRE(store->setContentFolder(root.getChildFile("Content").getFullPathName().toStdString()));
    }
    ~Folder()
    {
        store.reset();
        (void)root.deleteRecursively();
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    Folder(Folder&&) = delete;
    Folder& operator=(Folder&&) = delete;

    [[nodiscard]] bt::PluginProcessor::Options options(std::uint64_t seed)
    {
        const bt::InstanceSettings settings;
        return {
            .seed = seed,
            .store = store.get(),
            .settings = settings,
            .clipboard = &clipboard,
        };
    }
    /// `bank` written as a file in the banks folder.
    [[nodiscard]] juce::File write(std::string_view name, const io::Bank& bank) const
    {
        const auto file = bt::banks::banksFolder(*store).getChildFile(juce::String{std::string{name}} +
                                                                      juce::String{std::string{bt::banks::extension}});
        const auto text = io::encodeBank(bt::banks::layout(), bt::presets::layout(), bank);
        REQUIRE(io::replaceFileAtomically(file, {text.data(), text.size()}));
        return file;
    }
};

void prepare(bt::PluginProcessor& p)
{
    p.setRateAndBufferSizeDetails(48000.0, block);
    p.prepareToPlay(48000.0, block);
}

void run(bt::PluginProcessor& p, juce::MidiBuffer midi = {})
{
    juce::AudioBuffer<float> buffer{2, block};
    buffer.clear();
    p.processBlock(buffer, midi);
}

juce::MemoryBlock stateOf(bt::PluginProcessor& p)
{
    juce::MemoryBlock data;
    p.getStateInformation(data);
    return data;
}

void restore(bt::PluginProcessor& p, const juce::MemoryBlock& data)
{
    p.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
}

io::SessionState sessionOf(const juce::MemoryBlock& data)
{
    auto s = io::decodeSession(data.getData(), data.getSize(), bt::session::root);
    REQUIRE(s.has_value());
    return std::move(s).value_or(io::SessionState{});
}

void edit(bt::PluginProcessor& p, std::size_t r, float host)
{
    p.beginDrag(r);
    p.drag(r, host);
    p.endDrag(r);
}

/// The tracked factory bank file of `version`, as its bytes.
std::optional<std::string> trackedFactoryFile(int version)
{
    const auto path = std::string{BRUTALIS_FACTORY_FOLDER} + "/factory_" + std::to_string(version) +
                      std::string{bt::banks::extension};
    std::ifstream in{path, std::ios::binary};
    if (!in.good())
    {
        return std::nullopt;
    }
    return std::string{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
}

} // namespace

TEST_CASE("The init patch: Polyphony 3 and the chorus in Dual; the reverb's Size kept", "[plugin][init-patch]")
{
    // IP1 and IP7 (docs/reference/sylenth1-features.md, section 11).
    CHECK_THAT(defaultOf("voice.polyphony"), WithinAbs(3.0, 0.0));
    CHECK_THAT(defaultOf("fx.chorus.mode"), WithinAbs(1.0, 0.0));
    CHECK_THAT(defaultOf("fx.reverb.size"), WithinAbs(5.0, 0.0));
    for (const auto* id :
         {"fx.distortion.on", "fx.phaser.on", "fx.chorus.on", "fx.eq.on", "fx.reverb.on", "fx.delay.on", "fx.comp.on"})
    {
        CAPTURE(id);
        CHECK_THAT(defaultOf(id), WithinAbs(0.0, 0.0));
    }

    Folder folder;
    bt::PluginProcessor p{folder.options(1)};
    prepare(p);
    run(p);
    CHECK(sameBits(p.patch(), bt::initPatch()));
    juce::MidiBuffer chord;
    for (const int k : {48, 52, 55, 60})
    {
        chord.addEvent(juce::MidiMessage::noteOn(1, k, static_cast<juce::uint8>(100)), 0);
    }
    run(p, chord);
    run(p);
    CHECK(p.readout().activeNotes == 3);
}

TEST_CASE("The factory bank: Factory, its Examples, every other slot the init preset", "[plugin][init-patch]")
{
    CHECK(bt::banks::factoryVersion == 1);
    const auto bank = bt::banks::factoryBank(bt::banks::factoryVersion);
    REQUIRE(bank != nullptr);
    CHECK(bt::banks::factoryBank(bt::banks::factoryVersion) == bank); // decoded once
    CHECK(bt::banks::factoryBank(0) == nullptr);
    CHECK(bt::banks::factoryBank(bt::banks::factoryVersion + 1) == nullptr);

    CHECK(bank->name == "Factory");
    CHECK(bank->author == "Anoesis Audio");
    CHECK(bank->subBankNames == std::vector<std::string>{"Examples", "", "", ""});
    REQUIRE(bank->presets.size() == bt::banks::slots);
    const std::array<std::string_view, 6> names{"Init", "Pad", "Arp Bass", "Effects", "Modulation", "Everything"};
    for (std::size_t s = 0; s < names.size(); ++s)
    {
        CAPTURE(s);
        CHECK(bank->presets[s].meta.name == names[s]);
        CHECK(bank->presets[s].meta.author == "Anoesis Audio");
        CHECK_FALSE(bank->presets[s].meta.category.empty());
        CHECK_FALSE(bank->presets[s].meta.comment.empty());
    }
    CHECK(sameBits(bank->presets[0].patch, bt::initPatch()));
    const auto init = io::initPreset(bt::presets::layout());
    std::size_t initSlots = 0;
    for (std::size_t s = names.size(); s < bank->presets.size(); ++s)
    {
        initSlots += io::samePreset(bank->presets[s], init) ? 1U : 0U;
    }
    CHECK(initSlots == bt::banks::slots - names.size());
}

TEST_CASE("The factory bank: the tracked file is what the generator writes, and only its examples",
          "[plugin][init-patch]")
{
    // The examples are generated from the representative patches
    // (init_patch_candidates.hpp). ANOESIS_UPDATE_GOLDEN=1 writes the file;
    // once a factory bank is released, a change is a new version.
    const auto generated = ip::factoryBank(ip::examplePresets(rd::benchmarkPatches()));
    const auto text = ip::bankText(generated, true);
    const auto version = bt::banks::factoryVersion;
    if (anoesis::test::updateRequestedByEnvironment())
    {
        const auto path = std::string{BRUTALIS_FACTORY_FOLDER} + "/factory_" + std::to_string(version) +
                          std::string{bt::banks::extension};
        std::ofstream out{path, std::ios::binary};
        out << text;
        REQUIRE(out.good());
    }
    const auto tracked = trackedFactoryFile(version);
    REQUIRE(tracked.has_value());
    const auto& bytes = tracked.value_or(std::string{});
    CHECK(bytes.size() < 64'000);
    const auto loaded = io::decodeBank(bt::banks::layout(), bt::presets::layout(), {bytes.data(), bytes.size()},
                                       bt::presets::migrations());
    REQUIRE(loaded.bank.has_value());
    CHECK(loaded.error.empty());
    CHECK(loaded.refusedSlots.empty());
    CHECK(loaded.unknown == 0);
    CHECK(loaded.missing == bt::banks::slots - ip::examples().size());
    const auto& file = loaded.bank.value_or(io::Bank{});

    // The binary's bank is the tracked file's, to the bit.
    const auto embedded = bt::banks::factoryBank(version);
    REQUIRE(embedded != nullptr);
    for (std::size_t s = 0; s < bt::banks::slots; ++s)
    {
        CAPTURE(s);
        CHECK(io::samePreset(embedded->presets[s], file.presets[s]));
    }

    // The generator's, every row within a float or two of the host value a
    // compiler's contraction can move (an exact preset here on macOS).
    CHECK(file.name == generated.name);
    CHECK(file.author == generated.author);
    CHECK(file.comment == generated.comment);
    CHECK(file.subBankNames == generated.subBankNames);
    for (std::size_t s = 0; s < ip::examples().size(); ++s)
    {
        CAPTURE(s);
        const auto& a = file.presets[s];
        const auto& b = generated.presets[s];
        CHECK(a.meta.name == b.meta.name);
        CHECK(a.meta.category == b.meta.category);
        CHECK(a.meta.comment == b.meta.comment);
        REQUIRE(a.patch.rows.size() == b.patch.rows.size());
        for (std::size_t r = 0; r < a.patch.rows.size(); ++r)
        {
            CAPTURE(bt::parameterTable().rows[r].id);
            CHECK_THAT(a.patch.rows[r], WithinAbs(b.patch.rows[r], 1e-6));
        }
        CHECK(std::ranges::equal(a.patch.cells, b.patch.cells, sameFloat));
    }
}

TEST_CASE("The factory bank: each example plays its patch's sound", "[plugin][init-patch]")
{
    // Against the engine playing each benchmark patch: Init against the
    // init-patch benchmark patch, to the bit; Pad, Arp Bass and Effects within
    // the host values' reach (the nearest a knob gives); Modulation's 16
    // amounts the nearest too; Everything apart, its delay synced and its
    // LFOs free in the engine, which one Sync can't hold (init-patch.md,
    // table 3).
    struct Expect
    {
        std::size_t slot = 0;
        std::string_view patch;
        double belowDb = 0.0; ///< the difference's RMS re the sound, at most
    };
    const auto bank = bt::banks::factoryBank(bt::banks::factoryVersion);
    REQUIRE(bank != nullptr);
    const auto patches = rd::benchmarkPatches();
    for (const auto& e : {
             Expect{.slot = 0, .patch = "init-patch", .belowDb = -200.0},
             Expect{.slot = 1, .patch = "pad", .belowDb = -100.0},
             Expect{.slot = 2, .patch = "arp-bass", .belowDb = -100.0},
             Expect{.slot = 3, .patch = "effects", .belowDb = -100.0},
             Expect{.slot = 4, .patch = "modulation", .belowDb = -55.0},
         })
    {
        INFO(e.patch);
        const auto* b = rd::findPatch(patches, e.patch);
        REQUIRE(b != nullptr);
        const ip::Play play{.keys = b->keys, .heldSeconds = 0.3, .tailSeconds = 0.1, .bpm = b->base.bpm};
        const auto d = ip::compare(ip::renderProcessor(bank->presets[e.slot].patch, 1, play),
                                   ip::renderEngine(b->base.patch, 1, play));
        CHECK(d.differenceDb <= e.belowDb);
        CHECK(d.peakDb > -30.0);
    }
    const auto* everything = rd::findPatch(patches, "everything");
    REQUIRE(everything != nullptr);
    const ip::Play play{.keys = everything->keys, .heldSeconds = 0.3, .tailSeconds = 0.1};
    const auto d = ip::compare(ip::renderProcessor(bank->presets[5].patch, 1, play),
                               ip::renderEngine(everything->base.patch, 1, play));
    CHECK(d.differenceDb > -20.0);
    CHECK(d.peakDb > -30.0);
}

TEST_CASE("The init-patch benchmark patch is the table's init patch, in every engine input the probes hear",
          "[plugin][init-patch]")
{
    // The fresh engine with the patch's settings against the fresh engine
    // with every input the table sends at construction (227), heard as is,
    // with every effect on, and through the arpeggiator: where a Sync, a
    // note entry or the chorus's mode differed, these hear it.
    const auto patches = rd::benchmarkPatches();
    const auto* b = rd::findPatch(patches, "init-patch");
    REQUIRE(b != nullptr);
    const auto& t = bt::parameterTable();
    const auto init = bt::initPatch();
    std::vector<float> values;
    values.reserve(t.rows.size());
    for (std::size_t r = 0; r < t.rows.size(); ++r)
    {
        values.push_back(bt::rowValueOf(t.rows[r], init.rows[r]));
    }
    std::vector<rd::Setting> every;
    every.reserve(t.outputs.size());
    for (const auto& o : t.outputs)
    {
        every.push_back({.param = o.param, .index = o.index, .value = bt::outputValue(o, values)});
    }
    REQUIRE(every.size() > 200);
    CHECK(b->base.patch.size() < 50); // the differences, not the whole table

    using P = lib::Param;
    const std::vector<rd::Setting> asIs;
    const std::vector<rd::Setting> effectsOn{
        {.param = P::distortionOn, .index = 0, .value = 1.0f}, {.param = P::phaserOn, .index = 0, .value = 1.0f},
        {.param = P::chorusOn, .index = 0, .value = 1.0f},     {.param = P::eqOn, .index = 0, .value = 1.0f},
        {.param = P::reverbOn, .index = 0, .value = 1.0f},     {.param = P::delayOn, .index = 0, .value = 1.0f},
        {.param = P::compressorOn, .index = 0, .value = 1.0f},
    };
    const std::vector<rd::Setting> arpOn{{.param = P::arpSwitch, .index = 0, .value = 1.0f}};
    for (const auto* probe : {&asIs, &effectsOn, &arpOn})
    {
        auto mine = b->base.patch;
        auto table = every;
        mine.insert(mine.end(), probe->begin(), probe->end());
        table.insert(table.end(), probe->begin(), probe->end());
        const ip::Play play{.keys = {48, 52, 55, 60}, .heldSeconds = 0.5, .tailSeconds = 0.5, .bpm = 120.0};
        const auto a = ip::renderEngine(mine, 1, play);
        const auto c = ip::renderEngine(table, 1, play);
        const auto d = ip::compare(a, c);
        CHECK(d.differing == 0);
        CHECK(d.peakDb > -30.0);
    }
}

TEST_CASE("A new instance opens the factory bank, the init patch playing", "[plugin][init-patch]")
{
    Folder folder;
    bt::PluginProcessor p{folder.options(2)};
    prepare(p);
    run(p);
    // No bank file named: nothing read, nothing wrong.
    CHECK_FALSE(p.lastBankLoad().found);
    CHECK(p.lastBankLoad().error.empty());
    CHECK(p.bankFile() == juce::File{});
    CHECK(p.factoryBankVersion() == bt::banks::factoryVersion);
    CHECK(p.bank().name == "Factory");
    CHECK(p.getCurrentProgram() == 0);
    CHECK(p.getProgramName(0) == "Init");
    CHECK(p.getProgramName(1) == "Pad");
    CHECK(p.getProgramName(6) == "Init");
    CHECK(sameBits(p.patch(), bt::initPatch()));
    CHECK_FALSE(p.edited());
    CHECK(p.selectProgram(1));
    run(p);
    const auto factory = bt::banks::factoryBank(bt::banks::factoryVersion);
    REQUIRE(factory != nullptr);
    CHECK(sameBits(p.patch(), bt::presets::partAWins(factory->presets[1].patch)));

    // Its session names the factory bank and holds no slot.
    const auto s = sessionOf(stateOf(p));
    const auto* program = s.find(bt::session::programSection);
    REQUIRE(program != nullptr);
    CHECK(program->text(bt::session::bankFileName).value_or("x").empty());
    CHECK(program->number(bt::session::factoryBankName) == std::optional<double>{1.0});
    const auto* held = s.find(bt::banks::root);
    REQUIRE(held != nullptr);
    CHECK(io::bankFromSection(bt::banks::layout(), bt::presets::layout(), *held).missing == bt::banks::slots);

    // A default bank set and gone: the factory bank, reported.
    REQUIRE(
        folder.store->setDefaultBank(folder.root.getChildFile("gone.brutalisbank").getFullPathName().toStdString()));
    const bt::PluginProcessor missing{folder.options(3)};
    CHECK_FALSE(missing.lastBankLoad().found);
    CHECK(missing.lastBankLoad().error == "missing");
    CHECK(missing.factoryBankVersion() == bt::banks::factoryVersion);
    CHECK(missing.bank().name == "Factory");
}

TEST_CASE("A session on the factory bank: its version and the slots changed, restored to the bit",
          "[plugin][init-patch]")
{
    Folder folder;
    juce::MemoryBlock saved;
    io::Bank kept;
    io::Patch live;
    {
        // Gone before the restore, so its seed is free to take (a live
        // instance keeps its own: docs/interop/session-state.md).
        bt::PluginProcessor p{folder.options(4)};
        prepare(p);
        run(p);
        CHECK(p.selectProgram(2));
        run(p);
        edit(p, row("filter.a.cutoff"), 0.25f);
        run(p);
        CHECK(p.selectProgram(3)); // slot 2's edit kept
        run(p);
        saved = stateOf(p);
        kept = p.bank();
        live = p.patch();
    }
    {
        const auto s = sessionOf(saved);
        const auto* held = s.find(bt::banks::root);
        REQUIRE(held != nullptr);
        const auto loaded = io::bankFromSection(bt::banks::layout(), bt::presets::layout(), *held);
        CHECK(loaded.missing == bt::banks::slots - 1);
        CHECK(loaded.held[2] == 1);
    }

    // Into an instance on another bank's file.
    auto other = io::initBank(bt::banks::layout(), bt::presets::layout(), "Other");
    other.presets[3].meta.name = "Elsewhere";
    const auto file = folder.write("Other", other);
    bt::PluginProcessor q{folder.options(5)};
    prepare(q);
    REQUIRE(q.loadBank(file).found);
    CHECK(q.factoryBankVersion() == 0);
    restore(q, saved);
    run(q);
    CHECK_FALSE(q.lastBankLoad().found);
    CHECK(q.lastBankLoad().error.empty());
    CHECK(q.factoryBankVersion() == bt::banks::factoryVersion);
    CHECK(q.bankFile() == juce::File{});
    CHECK(q.getCurrentProgram() == 3);
    CHECK(sameBits(q.patch(), live));
    const auto b = q.bank();
    CHECK(b.name == "Factory");
    std::size_t same = 0;
    for (std::size_t s = 0; s < bt::banks::slots; ++s)
    {
        same += io::samePreset(b.presets[s], kept.presets[s]) ? 1U : 0U;
    }
    CHECK(same == bt::banks::slots);
    CHECK(stateOf(q) == saved);
}

TEST_CASE("A session naming a factory bank this build doesn't hold: its slots over the init bank, reported",
          "[plugin][init-patch]")
{
    Folder folder;
    bt::PluginProcessor p{folder.options(6)};
    prepare(p);
    run(p);
    CHECK(p.renameProgram(4, "Renamed"));
    auto s = sessionOf(stateOf(p));
    for (auto& section : s.sections)
    {
        if (section.name == bt::session::programSection)
        {
            for (auto& e : section.entries)
            {
                if (e.name == bt::session::factoryBankName)
                {
                    e.text = "99";
                    e.number = 99.0;
                }
            }
        }
    }
    const auto changed = io::encodeSession(s, bt::session::root);

    bt::PluginProcessor q{folder.options(7)};
    prepare(q);
    restore(q, changed);
    run(q);
    CHECK_FALSE(q.lastBankLoad().found);
    CHECK(q.lastBankLoad().error == "unknown factory bank");
    CHECK(q.factoryBankVersion() == 99); // saved again, the session still names it
    const auto b = q.bank();
    CHECK(b.presets[4].meta.name == "Renamed");
    CHECK(io::samePreset(b.presets[1], io::initPreset(bt::presets::layout())));
    const auto again = sessionOf(stateOf(q));
    const auto* program = again.find(bt::session::programSection);
    REQUIRE(program != nullptr);
    CHECK(program->number(bt::session::factoryBankName) == std::optional<double>{99.0});
}

TEST_CASE("A bank file loaded or saved leaves the factory bank; its session names none", "[plugin][init-patch]")
{
    Folder folder;
    const auto file = folder.write("Plain", io::initBank(bt::banks::layout(), bt::presets::layout(), "Plain"));
    SECTION("loaded")
    {
        bt::PluginProcessor p{folder.options(8)};
        prepare(p);
        REQUIRE(p.loadBank(file).found);
        CHECK(p.factoryBankVersion() == 0);
        const auto s = sessionOf(stateOf(p));
        const auto* program = s.find(bt::session::programSection);
        REQUIRE(program != nullptr);
        CHECK_FALSE(program->number(bt::session::factoryBankName).has_value());
    }
    SECTION("the factory bank saved as a file")
    {
        bt::PluginProcessor p{folder.options(9)};
        prepare(p);
        const auto copy = bt::banks::banksFolder(*folder.store).getChildFile("Copy.brutalisbank");
        REQUIRE(p.saveBank(copy));
        CHECK(p.factoryBankVersion() == 0);
        CHECK(p.bankFile() == copy);
        CHECK(p.bank().name == "Factory");
        const auto s = sessionOf(stateOf(p));
        const auto* program = s.find(bt::session::programSection);
        REQUIRE(program != nullptr);
        CHECK_FALSE(program->number(bt::session::factoryBankName).has_value());
    }
}
