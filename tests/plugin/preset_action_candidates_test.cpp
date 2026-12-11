// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The preset and panel actions' candidates on Brutalis (M1.10 task 4,
// stage 1; docs/interop/preset-actions.md), on task 3's processor as built:
// Clear and Copy to Part as loads over the locks; Randomize's three scopes;
// Copy To between twins; the eight panel menus' Copy, Paste and Init; Reset
// to each reference, and edited by each rule.

#include "preset_action_candidates.hpp"

#include "bank_layout.hpp"
#include "locking.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"
#include "preset_layout.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{

namespace io = anoesis::interop;
namespace ac = anoesis::test::actions;
namespace pa = anoesis::test::plugin_actions;
namespace presets = brutalis::presets;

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
    const auto r = brutalis::rowIndex(id);
    REQUIRE(r.has_value());
    return r.value_or(0);
}

/// A processor on a settings file of its own (the init bank), prepared.
struct Instance
{
    juce::File root = juce::File::createTempFile("preset-actions");
    std::unique_ptr<brutalis::SettingsStore> store;
    std::unique_ptr<brutalis::PluginProcessor> processor;

    explicit Instance(std::uint64_t seed = 5)
    {
        REQUIRE(root.createDirectory());
        store = std::make_unique<brutalis::SettingsStore>(root.getChildFile("Brutalis.settings"));
        REQUIRE(store->setContentFolder(root.getChildFile("Content").getFullPathName().toStdString()));
        const brutalis::InstanceSettings settings;
        processor = std::make_unique<brutalis::PluginProcessor>(brutalis::PluginProcessor::Options{
            .seed = seed,
            .store = store.get(),
            .settings = settings,
        });
        processor->setRateAndBufferSizeDetails(48000.0, block);
        processor->prepareToPlay(48000.0, block);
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

    /// One block: a load posted is taken.
    void run() const
    {
        juce::AudioBuffer<float> buffer{2, block};
        juce::MidiBuffer midi;
        processor->processBlock(buffer, midi);
    }

    /// `p` as a preset file in the folder.
    [[nodiscard]] juce::File file(const std::string& name, const io::Patch& p) const
    {
        const auto f = root.getChildFile(juce::String{name} + ".brutalis");
        const auto text = io::encodePreset(presets::layout(), io::Preset{.meta = {.name = name}, .patch = p});
        REQUIRE(f.replaceWithText(juce::String::fromUTF8(text.data(), static_cast<int>(text.size()))));
        return f;
    }
};

io::Preset presetOf(const io::Patch& p)
{
    io::Preset preset;
    preset.patch = p;
    return preset;
}

/// A patch every value of which a preset holds: Randomize's whole draw.
io::Patch somePatch(std::uint64_t seed)
{
    ac::Draws d{seed};
    return pa::randomize(brutalis::initPatch(), pa::Scope::everything, d);
}

void edit(brutalis::PluginProcessor& p, std::size_t r, float host)
{
    p.beginDrag(r);
    p.drag(r, host);
    p.endDrag(r);
}

} // namespace

TEST_CASE("Clear and Copy to Part are each one load over the locks", "[plugin][actions]")
{
    const Instance inst;
    auto& p = *inst.processor;
    const auto start = somePatch(1);
    p.load(start);
    inst.run();
    REQUIRE(sameBits(p.patch(), start));

    // Clear: the init patch, but a locked row keeps its value.
    auto locks = p.locks();
    const auto volume = row("osc.a1.volume");
    locks.setRow(volume, true);
    p.setLocks(locks);
    p.load(brutalis::initPatch());
    inst.run();
    auto expected = brutalis::initPatch();
    expected.rows[volume] = start.rows[volume];
    CHECK(sameBits(p.patch(), expected));

    // Copy to Part B: part B's rows take part A's; the modulation menus stay
    // (M29); with the link on, the amp envelopes are an equal pair (AL7).
    p.setLocks(io::LockSet{brutalis::lockLayout()});
    auto linked = start;
    linked.cells[brutalis::linkCell] = 1.0f;
    p.load(presets::partAWins(linked));
    inst.run();
    const auto before = p.patch();
    p.load(brutalis::copyToPart(before, brutalis::Part::b));
    inst.run();
    const auto after = p.patch();
    CHECK(std::ranges::equal(after.cells, before.cells, sameFloat));
    for (const std::string_view k : {"attack", "decay", "sustain", "release"})
    {
        CHECK(sameFloat(after.rows[row(std::string{"amp_env.b."} + std::string{k})],
                        after.rows[row(std::string{"amp_env.a."} + std::string{k})]));
    }
    CHECK(sameFloat(after.rows[row("osc.b2.detune")], before.rows[row("osc.a2.detune")]));
}

TEST_CASE("Randomize's scopes: repeatable, legal, the setup kept, the link's pair equal", "[plugin][actions]")
{
    const auto& layout = presets::layout();
    const auto from = brutalis::initPatch();

    for (const auto s : pa::scopes)
    {
        CAPTURE(pa::scopeName(s));
        ac::Draws a{42};
        ac::Draws b{42};
        const auto one = pa::randomize(from, s, a);
        CHECK(sameBits(one, pa::randomize(from, s, b)));

        ac::Draws draws{static_cast<std::uint64_t>(s) + 100};
        for (int i = 0; i < 200; ++i)
        {
            const auto p = pa::randomize(from, s, draws);
            // Every value one a preset holds, exactly.
            const auto text = io::encodePreset(layout, presetOf(p));
            const auto back = io::decodePreset(layout, {text.data(), text.size()}, presets::migrations());
            REQUIRE(back.preset.has_value());
            REQUIRE(sameBits(back.preset.value_or(io::Preset{}).patch, p));
            // The link's switch is never drawn.
            REQUIRE(sameFloat(p.cells[brutalis::linkCell], from.cells[brutalis::linkCell]));
            if (s != pa::Scope::everything)
            {
                for (const std::string_view id : {"main.volume", "voice.polyphony", "voice.bend_range", "tempo.sync"})
                {
                    REQUIRE(sameFloat(p.rows[row(id)], from.rows[row(id)]));
                }
            }
            if (s == pa::Scope::guarded || s == pa::Scope::levelled)
            {
                REQUIRE(p.rows[row("osc.a1.voices")] > 0.0f);
                REQUIRE(p.rows[row("osc.b1.voices")] > 0.0f);
                REQUIRE(p.rows[row("mix.a")] >= 0.4f);
                REQUIRE(p.rows[row("amp_env.a.attack")] <= 0.3f);
                REQUIRE(p.rows[row("filter.a.input")] <= 0.5f);
            }
            if (s == pa::Scope::levelled)
            {
                REQUIRE(p.rows[row("osc.b2.volume")] <= 0.6f);
                REQUIRE(p.rows[row("fx.eq.bass")] <= 0.4f);
            }
        }
    }

    // A menu with room for Phase 2 draws only its real entries.
    {
        const auto wave = row("osc.a1.wave");
        const auto& r = brutalis::parameterTable().rows[wave];
        std::set<int> seen;
        ac::Draws d{9};
        for (int i = 0; i < 1000; ++i)
        {
            seen.insert(static_cast<int>(brutalis::rowValueOf(r, pa::randomize(from, pa::Scope::sound, d).rows[wave])));
        }
        CHECK(seen.size() == r.labels.size());
        CHECK(*seen.rbegin() == static_cast<int>(r.labels.size()) - 1);
    }

    // The link on: part B's amp envelope is part A's draw.
    auto linked = from;
    linked.cells[brutalis::linkCell] = 1.0f;
    ac::Draws d{3};
    for (int i = 0; i < 50; ++i)
    {
        const auto p = pa::randomize(linked, pa::Scope::sound, d);
        for (const auto& m : pa::ampMirrors())
        {
            REQUIRE(sameFloat(p.rows[m.to], p.rows[m.from]));
        }
    }
}

TEST_CASE("Randomize through load(): the locks kept", "[plugin][actions]")
{
    const Instance inst;
    auto& p = *inst.processor;
    auto locks = p.locks();
    REQUIRE(locks.setGroup("panel.arp", true));
    p.setLocks(locks);
    pa::Front front{p, pa::Reference::lastLoaded};
    const auto before = p.patch();
    front.randomize(pa::Scope::sound, 77);
    inst.run();
    const auto after = p.patch();
    for (std::size_t r = 0; r < after.rows.size(); ++r)
    {
        if (locks.row(r))
        {
            REQUIRE(sameFloat(after.rows[r], before.rows[r]));
        }
    }
    CHECK(ac::differences(after, before) > 100);
}

TEST_CASE("Copy To copies one twin onto another, nothing else", "[plugin][actions]")
{
    const auto p = somePatch(4);
    CHECK(pa::twinPairs("osc.a1", "osc.b2").size() == 12);
    CHECK(pa::twinPairs("filter.a", "filter.b").size() == 6);
    CHECK(pa::twinPairs("amp_env.b", "amp_env.a").size() == 4);
    CHECK(pa::twinPairs("mod_env.1", "mod_env.2").size() == 4);
    CHECK(pa::twinPairs("lfo.1", "lfo.2").size() == 5);
    CHECK(pa::twinPairs("osc.a1", "filter.b").empty());
    CHECK(pa::twinPairs("lfo.1", "lfo.1").empty());

    const auto c = pa::copyTo(p, "osc.a1", "osc.b2");
    const auto pairs = pa::twinPairs("osc.a1", "osc.b2");
    for (std::size_t r = 0; r < p.rows.size(); ++r)
    {
        const auto it = std::ranges::find(pairs, r, &std::pair<std::size_t, std::size_t>::second);
        CHECK(sameFloat(c.rows[r], it == pairs.end() ? p.rows[r] : p.rows[it->first]));
    }
    CHECK(std::ranges::equal(c.cells, p.cells, sameFloat));
}

TEST_CASE("The panel menus carry their settings, not their switch", "[plugin][actions]")
{
    const auto count = [](std::string_view n)
    {
        return pa::panelMenu(n).rows.size();
    };
    CHECK(pa::panelMenus().size() == 8);
    CHECK(count("arp") == 7 + 48); // Mode, Velocity, Octave, Wrap, Time, Swing, Gate and the 16 steps (AR20)
    CHECK(count("fx.distortion") == 3);
    CHECK(count("fx.phaser") == 8);
    CHECK(count("fx.chorus") == 7);
    CHECK(count("fx.eq") == 5);
    CHECK(count("fx.reverb") == 5);
    CHECK(count("fx.delay") == 10);
    CHECK(count("fx.comp") == 4);
    for (const auto& panel : pa::panelMenus())
    {
        CHECK(std::ranges::find(panel.rows, row(panel.name + ".on")) == panel.rows.end());
        CHECK(panel.cells.empty());
    }

    // Copy in one instance, Paste in another through the process's
    // clipboard; the instance's own clipboard isn't seen there.
    const Instance first{1};
    const Instance second{2};
    const auto source = somePatch(8);
    first.processor->load(source);
    first.run();
    const auto& delay = pa::panelMenu("fx.delay");
    ac::ProcessClipboard shared;
    shared.put(pa::copyPanel(first.processor->patch(), delay));
    ac::InstanceClipboard own;
    own.put(pa::copyPanel(first.processor->patch(), delay));

    const auto target = second.processor->patch();
    const ac::ProcessClipboard seenBySecond;
    const auto pasted = pa::pastePanel(target, delay, seenBySecond.get());
    REQUIRE(pasted.has_value());
    second.processor->load(pasted.value_or(io::Patch{}));
    second.run();
    const auto got = second.processor->patch();
    for (std::size_t r = 0; r < got.rows.size(); ++r)
    {
        const bool panelRow = std::ranges::find(delay.rows, r) != delay.rows.end();
        REQUIRE(sameFloat(got.rows[r], panelRow ? source.rows[r] : target.rows[r]));
    }
    const ac::InstanceClipboard secondsOwn;
    CHECK_FALSE(pa::pastePanel(target, delay, secondsOwn.get()).has_value());

    // Another panel's text is refused.
    CHECK_FALSE(pa::pastePanel(target, pa::panelMenu("fx.reverb"), shared.get()).has_value());

    // Init: the arpeggiator's steps at Transpose 0, Velocity 127, Hold off;
    // its switch as it was.
    auto arpOn = source;
    arpOn.rows[row("arp.on")] = 1.0f;
    const auto init = pa::initPanel(arpOn, pa::panelMenu("arp"));
    const auto& rows = brutalis::parameterTable().rows;
    for (int s = 1; s <= 16; ++s)
    {
        const auto step = std::string{"arp.step_"} + (s < 10 ? "0" : "") + std::to_string(s);
        const auto t = row(step + ".transpose");
        const auto v = row(step + ".velocity");
        const auto h = row(step + ".hold");
        CHECK(static_cast<int>(brutalis::rowValueOf(rows[t], init.rows[t])) == 0);
        CHECK(static_cast<int>(brutalis::rowValueOf(rows[v], init.rows[v])) == 127);
        CHECK(static_cast<int>(brutalis::rowValueOf(rows[h], init.rows[h])) == 0);
    }
    CHECK(sameFloat(init.rows[row("arp.on")], 1.0f));
}

TEST_CASE("Reset: the bank file's preset, or the preset last loaded into the slot", "[plugin][actions]")
{
    const Instance inst;
    auto& p = *inst.processor;
    const auto loaded = somePatch(12);
    const std::array files{inst.file("Dropped", loaded)};
    const auto cutoff = row("filter.a.cutoff");

    for (const auto kind : {pa::Reference::bankFile, pa::Reference::lastLoaded})
    {
        CAPTURE(static_cast<int>(kind));
        pa::Front front{p, kind};
        REQUIRE(p.currentProgram() == 0);
        // A preset file dropped on slot 0, then an edit.
        (void)front.loadPresetFiles(files);
        inst.run();
        REQUIRE(sameBits(p.patch(), presets::partAWins(loaded)));
        CHECK(front.edited(pa::Edited::everyRow) == (kind == pa::Reference::bankFile));
        edit(p, cutoff, 0.123f);
        CHECK(front.edited(pa::Edited::everyRow));

        front.reset();
        inst.run();
        if (kind == pa::Reference::bankFile)
        {
            // Back to the init bank's slot: the file dropped is gone too.
            CHECK(sameBits(p.patch(), brutalis::initPatch()));
        }
        else
        {
            CHECK(sameBits(p.patch(), presets::partAWins(loaded)));
        }
        CHECK_FALSE(front.edited(pa::Edited::everyRow));

        // Randomize and Clear are edits Reset undoes.
        front.randomize(pa::Scope::sound, 3);
        inst.run();
        CHECK(front.edited(pa::Edited::everyRow));
        front.clear();
        inst.run();
        front.reset();
        inst.run();
        CHECK_FALSE(front.edited(pa::Edited::everyRow));

        // An edit kept in its slot across a selection is still an edit there.
        edit(p, cutoff, 0.9f);
        REQUIRE(front.select(1));
        inst.run();
        CHECK_FALSE(front.edited(pa::Edited::everyRow));
        REQUIRE(front.select(0));
        inst.run();
        CHECK(front.edited(pa::Edited::everyRow));
        front.reset();
        inst.run();
        CHECK_FALSE(front.edited(pa::Edited::everyRow));

        // Start the next round from the init bank's slot 0.
        p.load(brutalis::initPatch());
        inst.run();
        const auto bank = io::initBank(brutalis::banks::layout(), presets::layout(), "Init");
        const auto f = inst.root.getChildFile("init.brutalisbank");
        const auto text = io::encodeBank(brutalis::banks::layout(), presets::layout(), bank);
        REQUIRE(io::replaceFileAtomically(f, {text.data(), text.size()}));
        (void)p.loadBank(f);
        inst.run();
    }
}

TEST_CASE("Edited: a locked row kept apart from the preset is an edit by every row, not by the unlocked",
          "[plugin][actions]")
{
    const Instance inst;
    auto& p = *inst.processor;
    pa::Front front{p, pa::Reference::lastLoaded};
    const auto volume = row("main.volume");
    edit(p, volume, 0.5f);
    auto locks = p.locks();
    locks.setRow(volume, true);
    p.setLocks(locks);

    // Slot 1 holds the init patch (Main Volume 10): the lock keeps 5.
    REQUIRE(front.select(1));
    inst.run();
    CHECK(sameFloat(p.patch().rows[volume], 0.5f));
    CHECK(front.edited(pa::Edited::everyRow));
    CHECK(front.differences(pa::Edited::everyRow) == 1);
    CHECK_FALSE(front.edited(pa::Edited::unlocked));

    // Reset can't undo it either way: the lock holds the row.
    front.reset();
    inst.run();
    CHECK(front.edited(pa::Edited::everyRow));
    CHECK_FALSE(front.edited(pa::Edited::unlocked));

    // An unlocked edit counts by both.
    edit(p, row("filter.a.cutoff"), 0.2f);
    CHECK(front.edited(pa::Edited::unlocked));
}
