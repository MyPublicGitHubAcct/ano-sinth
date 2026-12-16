// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Locking's candidates (M1.9 task 6, stage 1; docs/interop/locking.md): what
// each candidate does, pinned before the report measures them.

#include "lock_candidates.hpp"

#include "allocation_counter.hpp"
#include "parameter_table.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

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

/// Renders `blocks` blocks of silence (and `midi` in the first) through `f`.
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

/// A random patch that sounds: polyphony at 8, the arpeggiator off, Main
/// Volume and the mixes at their defaults.
lk::Patch playable(std::uint64_t s)
{
    auto p = lk::randomPatch(s);
    const auto set = [&](std::string_view id, float value)
    {
        const auto r = row(id);
        p.rows[r] = brutalis::normalisedOf(rows()[r], value);
    };
    set("voice.polyphony", 8.0f);
    set("arp.on", 0.0f);
    for (const auto* id : {"main.volume", "mix.a", "mix.b"})
    {
        set(id, rows()[row(id)].defaultValue);
    }
    return p;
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

constexpr std::array deliveries{
    lk::Delivery::messageRows,
    lk::Delivery::snapshotRamped,
    lk::Delivery::snapshotImmediate,
};

} // namespace

TEST_CASE("Lock candidates: each part's rows have their counterparts, and the shared panels are no part's",
          "[plugin][locks]")
{
    std::size_t a = 0;
    std::size_t b = 0;
    for (std::size_t r = 0; r < rows().size(); ++r)
    {
        const auto p = lk::partOf(rows()[r].id);
        a += p == lk::Part::a ? 1 : 0;
        b += p == lk::Part::b ? 1 : 0;
        if (p == lk::Part::none)
        {
            CHECK_FALSE(lk::counterpart(r).has_value());
            continue;
        }
        const auto c = lk::counterpart(r);
        REQUIRE(c.has_value());
        CHECK(lk::partOf(rows()[c.value_or(0)].id) != p);
        CHECK(lk::counterpart(c.value_or(0)) == r);
    }
    CHECK(a == 35);
    CHECK(a == b);
    for (const auto* shared : {
             "filter_control.cutoff",
             "mod.lfo_1.amount_1",
             "voice.polyphony",
             "fx.delay.mix",
             "main.volume",
             "lfo.1.rate",
             "mod_env.1.attack",
         })
    {
        CHECK(lk::partOf(shared) == lk::Part::none);
    }
}

TEST_CASE("Lock candidates: every row and menu is on a panel whose name persists", "[plugin][locks]")
{
    const auto all = lk::panels();
    for (const auto& p : all)
    {
        CHECK(std::ranges::all_of(
            p, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_'; }));
    }
    CHECK(lk::panelOf("arp.step_07.hold") == "arp");
    CHECK(lk::panelOf("fx.delay.time_l") == "fx.delay");
    CHECK(lk::panelOf("mod.misc_1a.destination_2") == "mod.misc_1a");
    CHECK(lk::panelOf("mix.a") == "mix");
}

TEST_CASE("Lock candidates: a load leaves locked rows and menus alone, every other at the patch", "[plugin][locks]")
{
    for (const auto combine : {lk::Combine::flags, lk::Combine::expand})
    {
        for (const auto d : deliveries)
        {
            CAPTURE(static_cast<int>(combine), static_cast<int>(d));
            const lk::Instance inst{seed, block};
            lk::Front front{*inst.processor, d};
            lk::Locks locks{combine};
            locks.setRow(row("filter.a.cutoff"), true);
            locks.setPart(lk::Part::b, true);
            locks.setPanel("fx.delay", true);
            locks.setPanel("mod.lfo_1", true);
            locks.setMenu(9, true);
            const auto before = lk::capture(*inst.processor);
            const auto target = lk::randomPatch(3);
            front.load(target, locks);
            (void)render(front, 1);
            const auto after = lk::capture(*inst.processor);
            for (std::size_t r = 0; r < rows().size(); ++r)
            {
                CAPTURE(rows()[r].id);
                CHECK(sameBits(after.rows[r], locks.row(r) ? before.rows[r] : target.rows[r]));
            }
            for (std::size_t m = 0; m < lk::menuCount; ++m)
            {
                CAPTURE(m);
                CHECK(sameBits(after.menus[m], locks.menu(m) ? before.menus[m] : target.menus[m]));
            }
            CHECK(locks.lockedRows() == 1 + 35 + 11 + 2);
            CHECK(locks.lockedMenus() == 3);
        }
    }
}

TEST_CASE("Lock candidates: flags give back a row locked on its own when its part unlocks; expand doesn't",
          "[plugin][locks]")
{
    const auto attack = row("amp_env.a.attack");
    const auto decay = row("amp_env.a.decay");
    lk::Locks flags{lk::Combine::flags};
    lk::Locks expand{lk::Combine::expand};
    for (auto* l : {&flags, &expand})
    {
        l->setRow(attack, true);
        l->setPart(lk::Part::a, true);
        CHECK(l->row(decay));
        l->setPart(lk::Part::a, false);
        CHECK_FALSE(l->row(decay));
    }
    CHECK(flags.row(attack));
    CHECK_FALSE(expand.row(attack));
}

TEST_CASE("Lock candidates: the locks round trip by name through the session; the plugin loads them", "[plugin][locks]")
{
    lk::Locks locks;
    locks.setRow(row("voice.bend_range"), true);
    locks.setMenu(17, true);
    locks.setPart(lk::Part::a, true);
    locks.setPanel("arp", true);
    const lk::Instance inst{seed, block};
    juce::MemoryBlock session;
    inst.processor->getStateInformation(session);
    const auto saved = lk::withLocks(session, locks);
    const auto back = lk::locksOf(saved);
    REQUIRE(back.has_value());
    CHECK(back.value_or(lk::Locks{}).names() == locks.names());
    // The plugin saves its own locks since stage 2: none here.
    CHECK(lk::locksOf(session).value_or(locks).names().empty());

    const lk::Instance other{seed + 1, block};
    other.processor->setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
    CHECK(other.processor->lastLoad().unknown == 0);
    CHECK(other.processor->lastLoad().missing == 0);
    CHECK(other.processor->locks().names() == locks.names());

    std::vector<std::string> names{"part.c", "panel.nowhere", "no.such.row", "voice.bend_range"};
    lk::Locks l;
    CHECK(l.setNames(names) == 3);
    CHECK(l.lockedRows() == 1);
}

TEST_CASE("Lock candidates: Copy to Part, Init and Randomize go through the same load", "[plugin][locks]")
{
    const lk::Instance inst{seed, block};
    lk::Front front{*inst.processor, lk::Delivery::snapshotImmediate};
    const lk::Locks none;
    front.load(lk::randomPatch(5), none);
    (void)render(front, 1);

    lk::Locks locks;
    const auto release = row("amp_env.b.release");
    locks.setRow(release, true);
    const auto before = lk::capture(*inst.processor);
    front.load(lk::copyToPart(before, lk::Part::b), locks);
    (void)render(front, 1);
    const auto after = lk::capture(*inst.processor);
    for (std::size_t r = 0; r < rows().size(); ++r)
    {
        CAPTURE(rows()[r].id);
        if (lk::partOf(rows()[r].id) == lk::Part::b && r != release)
        {
            CHECK(sameBits(after.rows[r], before.rows[lk::counterpart(r).value_or(0)]));
            CHECK(sameBits(inst.processor->receivedValue(r),
                           inst.processor->receivedValue(lk::counterpart(r).value_or(0))));
        }
        else
        {
            CHECK(sameBits(after.rows[r], before.rows[r]));
        }
    }
    CHECK(after.menus == before.menus);

    front.load(lk::initPatch(), locks);
    (void)render(front, 1);
    const auto init = lk::capture(*inst.processor);
    for (std::size_t r = 0; r < rows().size(); ++r)
    {
        CHECK(sameBits(init.rows[r], r == release ? after.rows[r] : lk::initPatch().rows[r]));
    }
}

TEST_CASE("Lock candidates: the host hears of each changed row once, from the message thread with a snapshot",
          "[plugin][locks]")
{
    for (const auto d : deliveries)
    {
        CAPTURE(static_cast<int>(d));
        const lk::Instance inst{seed, block};
        lk::Front front{*inst.processor, d};
        Counter heard;
        inst.processor->addListener(&heard);
        lk::Locks locks;
        locks.setPart(lk::Part::a, true);
        const auto target = lk::randomPatch(9);
        front.load(target, locks);
        const auto atLoad = heard.changes.load();
        (void)render(front, 2);
        const auto afterBlocks = heard.changes.load();
        front.messageTick();
        const auto total = heard.changes.load();
        inst.processor->removeListener(&heard);

        CHECK(front.lastChanged() > 150);
        CHECK(total == front.lastChanged());
        if (d == lk::Delivery::messageRows)
        {
            CHECK(atLoad == total);
        }
        else
        {
            CHECK(atLoad == 0);
            CHECK(afterBlocks == 0);
        }
    }
}

TEST_CASE("Lock candidates: a snapshot no block takes is applied by the message thread's timer", "[plugin][locks]")
{
    const lk::Instance inst{seed, block};
    lk::Front front{*inst.processor, lk::Delivery::snapshotRamped, 2};
    const auto target = lk::randomPatch(4);
    front.load(target, lk::Locks{});
    front.messageTick();
    front.messageTick();
    CHECK(front.takenByTimer() == 0);
    front.messageTick();
    CHECK(front.takenByTimer() == 1);
    CHECK(lk::capture(*inst.processor).rows == target.rows);
    // A block soon after takes the next one itself.
    front.load(lk::initPatch(), lk::Locks{});
    front.messageTick();
    (void)render(front, 1);
    CHECK(front.takenByAudio() == 1);
    CHECK(lk::capture(*inst.processor).rows == lk::initPatch().rows);
}

TEST_CASE("Lock candidates: a snapshot is taken whole while the message thread loads", "[plugin][locks]")
{
    for (const auto d : {lk::Delivery::snapshotRamped, lk::Delivery::snapshotImmediate})
    {
        CAPTURE(static_cast<int>(d));
        const lk::Instance inst{seed, block};
        lk::Front front{*inst.processor, d};
        const auto a = lk::randomPatch(1);
        const auto b = lk::randomPatch(2);
        front.load(a, lk::Locks{});
        (void)render(front, 1);
        front.watch(a, b);
        std::atomic<bool> done{false};
        std::thread audio{[&]
                          {
                              juce::AudioBuffer<float> buffer{2, block};
                              juce::MidiBuffer midi;
                              while (!done.load())
                              {
                                  buffer.clear();
                                  front.process(buffer, midi);
                              }
                          }};
        for (int i = 0; i < 200; ++i)
        {
            front.load(i % 2 == 0 ? b : a, lk::Locks{});
            std::this_thread::yield();
        }
        done.store(true);
        audio.join();
        CHECK(front.tornBlocks() == 0);
        CHECK(front.wholeBlocks() > 0);
    }
}

TEST_CASE("Lock candidates: the audio thread takes a snapshot without allocating", "[plugin][locks]")
{
    for (const auto d : {lk::Delivery::snapshotRamped, lk::Delivery::snapshotImmediate})
    {
        CAPTURE(static_cast<int>(d));
        const lk::Instance inst{seed, block};
        lk::Front front{*inst.processor, d};
        juce::AudioBuffer<float> buffer{2, block};
        juce::MidiBuffer midi = chord();
        front.process(buffer, midi);
        front.load(lk::randomPatch(6), lk::Locks{});
        midi.clear();
        std::size_t allocations = 0;
        {
            const anoesis::test::AllocationCounter counter;
            front.process(buffer, midi);
            allocations = counter.count();
        }
        CHECK(front.takenByAudio() == 1);
        CHECK(allocations == 0);
    }
}

TEST_CASE("Lock candidates: an immediate load plays as a restored session does, to the bit", "[plugin][locks]")
{
    for (const std::uint64_t s : {21U, 22U, 23U})
    {
        CAPTURE(s);
        const auto patch = playable(s);
        // The patch as a host's session restores it: a new engine at its values.
        juce::MemoryBlock session;
        {
            const lk::Instance from{seed, block};
            lk::Front f{*from.processor, lk::Delivery::messageRows};
            f.load(patch, lk::Locks{});
            from.processor->getStateInformation(session);
        }
        std::vector<float> restored;
        {
            const lk::Instance inst{seed, block};
            inst.processor->setStateInformation(session.getData(), static_cast<int>(session.getSize()));
            lk::Front f{*inst.processor, lk::Delivery::messageRows};
            restored = render(f, 40, chord());
        }
        std::vector<float> immediate;
        std::vector<float> ramped;
        for (const auto d : {lk::Delivery::snapshotImmediate, lk::Delivery::snapshotRamped})
        {
            const lk::Instance inst{seed, block};
            lk::Front f{*inst.processor, d};
            f.load(patch, lk::Locks{});
            (d == lk::Delivery::snapshotImmediate ? immediate : ramped) = render(f, 40, chord());
        }
        REQUIRE(std::ranges::any_of(restored, [](float x) { return std::fpclassify(x) != FP_ZERO; }));
        CHECK(std::ranges::equal(immediate, restored, sameBits));
        CHECK_FALSE(std::ranges::equal(ramped, restored, sameBits));
    }
}
