// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Locking as decided (M1.9 task 6, stage 2; docs/interop/locking.md#as-built):
// every row, menu, part and panel lockable; a whole-patch load over the
// locks, taken whole before a block and set in the engine at once; the
// locks in the session, a new instance from the user's default locks.

#include "lock_candidates.hpp"

#include "allocation_counter.hpp"
#include "locking.hpp"
#include "parameter_table.hpp"

#include <anoesis/dsp/modulation/registry.hpp>
#include <anoesis/test/golden.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace io = anoesis::interop;
namespace lk = anoesis::test::locks;

namespace
{

constexpr int block = 64;
constexpr std::uint64_t seed = 11;

bool sameBits(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

const std::vector<brutalis::Row>& rows()
{
    return brutalis::parameterTable().rows;
}

std::size_t row(std::string_view id)
{
    return brutalis::rowIndex(id).value_or(0);
}

/// The prototype's patch as the plugin's: its menus, then the AmpEnv link's
/// switch, off (M1.9 task 7).
io::Patch asPatch(const lk::Patch& p)
{
    io::Patch out{.rows = p.rows, .cells = {p.menus.begin(), p.menus.end()}};
    out.cells.push_back(0.0f);
    return out;
}

/// Renders `blocks` blocks (and `first` in the first) through the processor.
std::vector<float> render(brutalis::PluginProcessor& p, int blocks, const juce::MidiBuffer& first = {})
{
    std::vector<float> out;
    juce::AudioBuffer<float> buffer{2, block};
    for (int b = 0; b < blocks; ++b)
    {
        buffer.clear();
        juce::MidiBuffer midi = b == 0 ? first : juce::MidiBuffer{};
        p.processBlock(buffer, midi);
        for (int i = 0; i < block; ++i)
        {
            out.push_back(buffer.getSample(0, i));
            out.push_back(buffer.getSample(1, i));
        }
    }
    return out;
}

std::vector<float> render(lk::Front& f, int blocks, const juce::MidiBuffer& first = {})
{
    std::vector<float> out;
    juce::AudioBuffer<float> buffer{2, block};
    for (int b = 0; b < blocks; ++b)
    {
        buffer.clear();
        juce::MidiBuffer midi = b == 0 ? first : juce::MidiBuffer{};
        f.process(buffer, midi);
        for (int i = 0; i < block; ++i)
        {
            out.push_back(buffer.getSample(0, i));
            out.push_back(buffer.getSample(1, i));
        }
    }
    return out;
}

juce::MidiBuffer chord()
{
    juce::MidiBuffer m;
    for (const int key : {48, 55, 60, 64})
    {
        m.addEvent(juce::MidiMessage::noteOn(1, key, std::uint8_t{100}), 0);
    }
    return m;
}

/// A random patch that sounds: polyphony at 8, Main Volume and the mixes at
/// their defaults; the arpeggiator as `arp`.
lk::Patch playable(std::uint64_t s, bool arp = false)
{
    auto p = lk::randomPatch(s);
    const auto set = [&](std::string_view id, float value)
    {
        const auto r = row(id);
        p.rows[r] = brutalis::normalisedOf(rows()[r], value);
    };
    set("voice.polyphony", 8.0f);
    set("arp.on", arp ? 1.0f : 0.0f);
    for (const auto* id : {"main.volume", "mix.a", "mix.b"})
    {
        set(id, rows()[row(id)].defaultValue);
    }
    return p;
}

void lockSome(io::LockSet& l)
{
    l.setRow(row("voice.bend_range"), true);
    l.setCell(17, true);
    REQUIRE(l.setGroup("part.a", true));
    REQUIRE(l.setGroup("panel.arp", true));
}

struct Counter final : juce::AudioProcessorListener
{
    std::atomic<std::size_t> changes{0};

    void audioProcessorParameterChanged(juce::AudioProcessor* /*processor*/, int /*index*/, float /*value*/) override
    {
        changes.fetch_add(1);
    }
    void audioProcessorChanged(juce::AudioProcessor* /*processor*/, const ChangeDetails& /*details*/) override {}
};

juce::MemoryBlock stateOf(brutalis::PluginProcessor& p)
{
    juce::MemoryBlock data;
    p.getStateInformation(data);
    return data;
}

void restore(brutalis::PluginProcessor& p, const juce::MemoryBlock& data)
{
    p.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
}

/// The session without its locks section (an earlier build's).
juce::MemoryBlock withoutLocks(const juce::MemoryBlock& data)
{
    const auto s = io::decodeSession(data.getData(), data.getSize(), brutalis::session::root);
    REQUIRE(s.has_value());
    auto state = s.value_or(io::SessionState{});
    std::erase_if(state.sections, [](const io::SessionSection& x) { return x.name == brutalis::locking::section; });
    return io::encodeSession(state, brutalis::session::root);
}

} // namespace

TEST_CASE("Locking: two parts of 35 rows, 33 panels, and every lock name in the tracked list", "[plugin][locks]")
{
    const auto& layout = brutalis::lockLayout();
    REQUIRE(layout.rowNames.size() == rows().size());
    REQUIRE(layout.cellNames.size() == brutalis::patchCells);
    REQUIRE(layout.groups.size() == 2 + 33);
    CHECK(layout.groups[0].name == "part.a");
    CHECK(layout.groups[1].name == "part.b");
    CHECK(layout.groups[0].rows.size() == 35);
    CHECK(layout.groups[1].rows.size() == 35);
    for (const auto r : layout.groups[0].rows)
    {
        const auto c = brutalis::counterpart(r);
        REQUIRE(c.has_value());
        CHECK(brutalis::counterpart(c.value_or(0)) == r);
        CHECK(std::ranges::find(layout.groups[1].rows, c.value_or(0)) != layout.groups[1].rows.end());
    }
    // Every row and menu on exactly one panel; the AmpEnv link's switch on
    // none (M1.9 task 7).
    std::vector<int> rowPanels(rows().size(), 0);
    std::vector<int> cellPanels(brutalis::patchCells, 0);
    for (std::size_t g = 2; g < layout.groups.size(); ++g)
    {
        CHECK(layout.groups[g].name.starts_with("panel."));
        for (const auto r : layout.groups[g].rows)
        {
            ++rowPanels[r];
        }
        for (const auto c : layout.groups[g].cells)
        {
            ++cellPanels[c];
        }
    }
    CHECK(std::ranges::all_of(rowPanels, [](int n) { return n == 1; }));
    CHECK(std::ranges::all_of(cellPanels.begin(), cellPanels.begin() + static_cast<std::ptrdiff_t>(brutalis::linkCell),
                              [](int n) { return n == 1; }));
    CHECK(cellPanels[brutalis::linkCell] == 0);

    std::ifstream file{anoesis::test::defaultGoldenDirectory() / "parameters" / "lock_names.txt"};
    REQUIRE(file.good());
    std::set<std::pair<std::string, std::string>> list;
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
        CHECK(list.insert(e).second);
    }
    std::set<std::pair<std::string, std::string>> inPlugin{
        {"section", std::string{brutalis::locking::section}},
        {"settings", std::string{brutalis::SettingsStore::locksKey}},
    };
    for (const auto& g : layout.groups)
    {
        inPlugin.emplace("group", g.name);
    }
    for (const auto& n : inPlugin)
    {
        CAPTURE(n.first, n.second);
        // A new name: append "<kind> <name>" to tests/golden/parameters/lock_names.txt.
        CHECK(list.contains(n));
    }
    for (const auto& n : list)
    {
        CAPTURE(n.first, n.second);
        // Removed or renamed: names are permanent once released.
        CHECK(inPlugin.contains(n));
    }
}

TEST_CASE("Locking: a load leaves locked rows and menus alone and takes effect at the next block", "[plugin][locks]")
{
    const lk::Instance inst{seed, block};
    auto& p = *inst.processor;
    auto locks = p.locks();
    lockSome(locks);
    p.setLocks(locks);
    // A locked menu away from None; every menu of the patch differs from the
    // instance's.
    p.setMiscSource(1, anoesis::dsp::modulation::Source::velocity);
    const auto before = p.patch();
    REQUIRE(locks.cell(17));
    auto target = asPatch(lk::randomPatch(3));
    for (std::size_t c = 0; c < brutalis::patchCells; ++c)
    {
        target.cells[c] = sameBits(before.cells[c], 1.0f) ? 2.0f : 1.0f;
    }
    p.load(target);
    // Nothing moves until a block takes it.
    CHECK(p.patch().rows == before.rows);
    (void)render(p, 1);
    CHECK(p.loadsByAudio() == 1);
    const auto after = p.patch();
    std::size_t kept = 0;
    for (std::size_t r = 0; r < rows().size(); ++r)
    {
        CAPTURE(rows()[r].id);
        const bool locked = locks.row(r);
        kept += locked ? 1 : 0;
        CHECK(sameBits(after.rows[r], locked ? before.rows[r] : target.rows[r]));
    }
    CHECK(kept == locks.lockedRows());
    CHECK(kept > 36);
    for (std::size_t c = 0; c < brutalis::patchCells; ++c)
    {
        CAPTURE(c);
        CHECK(sameBits(after.cells[c], locks.cell(c) ? before.cells[c] : target.cells[c]));
    }
}

TEST_CASE("Locking: the plugin's load is the stage-1 prototype as decided, to the bit", "[plugin][locks]")
{
    for (const std::uint64_t s : {21U, 22U, 23U})
    {
        CAPTURE(s);
        const auto patch = playable(s);
        // Part A locked at the init patch, which sounds (part B's init
        // oscillators have no voices).
        std::vector<std::string> names{"voice.bend_range", "part.a", "panel.fx.delay", "mod.lfo_2.destination_1"};
        lk::Locks prototypeLocks;
        REQUIRE(prototypeLocks.setNames(names) == 0);

        std::vector<float> prototype;
        {
            const lk::Instance inst{seed, block};
            lk::Front f{*inst.processor, lk::Delivery::snapshotImmediate};
            (void)render(f, 3, chord());
            f.load(patch, prototypeLocks);
            prototype = render(f, 40, chord());
        }
        std::vector<float> plugin;
        {
            const lk::Instance inst{seed, block};
            auto& p = *inst.processor;
            auto locks = p.locks();
            REQUIRE(locks.setNames(names) == 0);
            p.setLocks(locks);
            (void)render(p, 3, chord());
            p.load(asPatch(patch));
            plugin = render(p, 40, chord());
        }
        REQUIRE(std::ranges::any_of(plugin, [](float x) { return std::fpclassify(x) != FP_ZERO; }));
        CHECK(std::ranges::equal(plugin, prototype, sameBits));
    }
}

TEST_CASE("Locking: a lock acts on loads only: automation, a CC, an edit and a session restore move a locked row",
          "[plugin][locks]")
{
    const lk::Instance inst{seed, block};
    auto& p = *inst.processor;
    const auto t = p.settingsStore().midiMap().target(74);
    REQUIRE(t >= 0);
    const auto r = static_cast<std::size_t>(t);
    auto locks = p.locks();
    locks.setRow(r, true);
    (void)locks.setGroup("panel.osc.a1", true);
    p.setLocks(locks);
    auto& param = p.parameter(r);

    // A load keeps it.
    auto target = p.patch();
    target.rows[r] = 0.125f;
    p.load(target);
    (void)render(p, 1);
    CHECK_FALSE(sameBits(param.getValue(), 0.125f));

    // The host's automation.
    p.hostPoint(static_cast<int>(r), 0, 0.25f, 0);
    (void)render(p, 1);
    CHECK(sameBits(p.receivedValue(r), brutalis::rowValueOf(rows()[r], 0.25f)));

    // A CC.
    juce::MidiBuffer cc;
    cc.addEvent(juce::MidiMessage::controllerEvent(1, 74, 127), 0);
    (void)render(p, 1, cc);
    CHECK(sameBits(param.getValue(), 1.0f));

    // An edit.
    param.setValueNotifyingHost(0.5f);
    (void)render(p, 1);
    CHECK(sameBits(p.receivedValue(r), param.value()));
    CHECK(sameBits(param.getValue(), 0.5f));

    // A session restore: everything as saved, the locks with it.
    const auto osc = row("osc.a1.volume");
    p.parameter(osc).setValueNotifyingHost(0.75f);
    const auto saved = stateOf(p);
    p.parameter(osc).setValueNotifyingHost(0.0f);
    param.setValueNotifyingHost(0.0f);
    restore(p, saved);
    CHECK(sameBits(param.getValue(), 0.5f));
    CHECK(sameBits(p.parameter(osc).getValue(), 0.75f));
    CHECK(p.locks().names() == locks.names());
}

TEST_CASE("Locking: the locks are the session's; a new instance starts from the user's default locks",
          "[plugin][locks]")
{
    const lk::Instance inst{seed, block};
    auto& p = *inst.processor;
    CHECK(p.locks().names().empty());
    auto locks = p.locks();
    lockSome(locks);
    p.setLocks(locks);
    const auto saved = stateOf(p);

    // Another instance of the same user restores the session's locks.
    brutalis::PluginProcessor other{brutalis::PluginProcessor::Options{.seed = seed + 1, .store = inst.store.get()}};
    CHECK(other.locks().names().empty());
    restore(other, saved);
    CHECK(other.locks().names() == locks.names());
    CHECK(other.lastLoad().unknown == 0);

    // A session with no locks (an empty section) unlocks; one from an earlier
    // build (no section) keeps the instance's.
    brutalis::PluginProcessor plain{brutalis::PluginProcessor::Options{.seed = seed + 2, .store = inst.store.get()}};
    const auto unlocked = stateOf(plain);
    restore(other, withoutLocks(saved));
    CHECK(other.locks().names() == locks.names());
    restore(other, unlocked);
    CHECK(other.locks().names().empty());

    // Save as default: new instances start from them; existing ones don't change.
    REQUIRE(p.saveLocksAsDefault());
    const brutalis::PluginProcessor fresh{
        brutalis::PluginProcessor::Options{.seed = seed + 3, .store = inst.store.get()}};
    CHECK(fresh.locks().names() == locks.names());
    CHECK(plain.locks().names().empty());
    const brutalis::SettingsStore reread{inst.store->file()};
    CHECK(reread.defaultLocks() == locks.text());

    // A name this build doesn't know is skipped and counted.
    const auto s = io::decodeSession(saved.getData(), saved.getSize(), brutalis::session::root);
    REQUIRE(s.has_value());
    auto state = s.value_or(io::SessionState{});
    for (auto& section : state.sections)
    {
        if (section.name == brutalis::locking::section)
        {
            section.addNumber("panel.future", 1.0);
            section.addNumber("part.c", 1.0);
        }
    }
    restore(other, io::encodeSession(state, brutalis::session::root));
    CHECK(other.lastLoad().unknown == 2);
    CHECK(other.locks().names() == locks.names());
}

TEST_CASE("Locking: Copy to Part and Init go through the load, leaving locked rows alone", "[plugin][locks]")
{
    const lk::Instance inst{seed, block};
    auto& p = *inst.processor;
    p.load(asPatch(lk::randomPatch(5)));
    (void)render(p, 1);

    const auto release = row("amp_env.b.release");
    auto locks = p.locks();
    locks.setRow(release, true);
    p.setLocks(locks);
    const auto before = p.patch();
    p.load(brutalis::copyToPart(before, brutalis::Part::b));
    (void)render(p, 1);
    const auto after = p.patch();
    for (std::size_t r = 0; r < rows().size(); ++r)
    {
        CAPTURE(rows()[r].id);
        if (brutalis::partOfRow(rows()[r].id) == brutalis::Part::b && r != release)
        {
            const auto c = brutalis::counterpart(r).value_or(0);
            CHECK(sameBits(after.rows[r], before.rows[c]));
            CHECK(sameBits(p.receivedValue(r), p.receivedValue(c)));
        }
        else
        {
            CHECK(sameBits(after.rows[r], before.rows[r]));
        }
    }
    CHECK(after.cells == before.cells);

    p.load(brutalis::initPatch());
    (void)render(p, 1);
    const auto init = p.patch();
    for (std::size_t r = 0; r < rows().size(); ++r)
    {
        CHECK(sameBits(init.rows[r], r == release ? after.rows[r] : brutalis::initPatch().rows[r]));
    }
    CHECK(init.cells == brutalis::initPatch().cells);
}

TEST_CASE("Locking: the host hears of each row a load changed once, from the message thread", "[plugin][locks]")
{
    const lk::Instance inst{seed, block};
    auto& p = *inst.processor;
    Counter heard;
    p.addListener(&heard);
    auto locks = p.locks();
    (void)locks.setGroup("part.a", true);
    p.setLocks(locks);
    const auto before = p.patch();
    const auto target = asPatch(lk::randomPatch(9));
    p.load(target);
    (void)render(p, 2);
    const auto afterBlocks = heard.changes.load();
    p.messageTick();
    const auto total = heard.changes.load();
    p.messageTick();
    const auto again = heard.changes.load();
    p.removeListener(&heard);

    std::size_t changed = 0;
    for (std::size_t r = 0; r < rows().size(); ++r)
    {
        changed += (!locks.row(r) && !sameBits(before.rows[r], target.rows[r])) ? 1U : 0U;
    }
    CHECK(changed > 150);
    CHECK(afterBlocks == 0);
    CHECK(total == changed);
    CHECK(again == total);
}

TEST_CASE("Locking: a load no block takes is applied by the message thread's timer", "[plugin][locks]")
{
    const lk::Instance inst{seed, block};
    auto& p = *inst.processor;
    Counter heard;
    p.addListener(&heard);
    const auto target = asPatch(lk::randomPatch(4));
    p.load(target);
    p.messageTick();
    p.messageTick();
    CHECK(p.loadsByTimer() == 0);
    CHECK(heard.changes.load() == 0);
    p.messageTick();
    CHECK(p.loadsByTimer() == 1);
    CHECK(p.patch().rows == target.rows);
    CHECK(p.patch().cells == target.cells);
    CHECK(heard.changes.load() > 150);
    p.removeListener(&heard);

    // A block soon after takes the next one itself.
    p.load(brutalis::initPatch());
    p.messageTick();
    (void)render(p, 1);
    CHECK(p.loadsByAudio() == 1);
    CHECK(p.patch().rows == brutalis::initPatch().rows);
}

TEST_CASE("Locking: a load is taken whole while the message thread loads", "[plugin][locks]")
{
    const lk::Instance inst{seed, block};
    auto& p = *inst.processor;
    const auto a = asPatch(lk::randomPatch(1));
    const auto b = asPatch(lk::randomPatch(2));
    p.load(a);
    (void)render(p, 1);
    std::vector<std::size_t> differ;
    for (std::size_t r = 0; r < rows().size(); ++r)
    {
        if (!sameBits(a.rows[r], b.rows[r]))
        {
            differ.push_back(r);
        }
    }
    REQUIRE(differ.size() > 150);
    std::atomic<bool> done{false};
    std::size_t torn = 0;
    std::size_t whole = 0;
    std::thread audio{[&]
                      {
                          juce::AudioBuffer<float> buffer{2, block};
                          juce::MidiBuffer midi;
                          while (!done.load())
                          {
                              buffer.clear();
                              p.processBlock(buffer, midi);
                              // Only the audio thread moves the rows here.
                              std::size_t atA = 0;
                              std::size_t atB = 0;
                              for (const auto r : differ)
                              {
                                  const float v = p.parameter(r).getValue();
                                  atA += sameBits(v, a.rows[r]) ? 1U : 0U;
                                  atB += sameBits(v, b.rows[r]) ? 1U : 0U;
                              }
                              ((atA > 0 && atB > 0) ? torn : whole) += 1;
                          }
                      }};
    for (int i = 0; i < 200; ++i)
    {
        p.load(i % 2 == 0 ? b : a);
        std::this_thread::yield();
    }
    done.store(true);
    audio.join();
    CHECK(torn == 0);
    CHECK(whole > 0);
}

TEST_CASE("Locking: a block takes a load without allocating", "[plugin][locks]")
{
    const lk::Instance inst{seed, block};
    auto& p = *inst.processor;
    juce::AudioBuffer<float> buffer{2, block};
    juce::MidiBuffer midi = chord();
    p.processBlock(buffer, midi);
    auto locks = p.locks();
    lockSome(locks);
    p.setLocks(locks);
    p.load(asPatch(lk::randomPatch(6)));
    midi.clear();
    std::size_t allocations = 0;
    {
        const anoesis::test::AllocationCounter counter;
        p.processBlock(buffer, midi);
        allocations = counter.count();
    }
    CHECK(p.loadsByAudio() == 1);
    CHECK(allocations == 0);
}

TEST_CASE("Locking: a load and a restored session with the arpeggiator on play it", "[plugin][locks]")
{
    const auto differs = [](const std::vector<float>& x, const std::vector<float>& y)
    {
        return !std::ranges::equal(x, y, sameBits);
    };
    const auto viaLoad = [](const lk::Patch& patch)
    {
        const lk::Instance inst{seed, block};
        inst.processor->load(asPatch(patch));
        return render(*inst.processor, 375, chord());
    };
    const auto viaSession = [](const lk::Patch& patch)
    {
        juce::MemoryBlock session;
        {
            const lk::Instance from{seed, block};
            from.processor->load(asPatch(patch));
            (void)render(*from.processor, 1);
            session = stateOf(*from.processor);
        }
        const lk::Instance inst{seed, block};
        restore(*inst.processor, session);
        return render(*inst.processor, 375, chord());
    };
    CHECK(differs(viaLoad(playable(31, true)), viaLoad(playable(31, false))));
    // Task 4's restore set the switch where the engine takes it only at a
    // reset: the arpeggiator was silent until the transport started.
    CHECK(differs(viaSession(playable(31, true)), viaSession(playable(31, false))));
}
