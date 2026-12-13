// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The on-screen keyboard's queue and the wheels' state as decided (M1.11
// task 1, stage 2; docs/gui/editor.md#as-built): MIDI from the message thread
// into the audio thread's next block, lock-free.

#include <anoesis_interop/anoesis_interop.hpp>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <cstddef>
#include <thread>
#include <vector>

namespace io = anoesis::interop;

namespace
{

std::vector<juce::MidiMessage> messages(const juce::MidiBuffer& midi)
{
    std::vector<juce::MidiMessage> out;
    for (const auto m : midi)
    {
        CHECK(m.samplePosition == 0);
        out.push_back(m.getMessage());
    }
    return out;
}

} // namespace

TEST_CASE("A key queue's presses and releases reach the reader in order, at sample 0", "[interop][key-queue]")
{
    io::KeyQueue q;
    REQUIRE(q.press(60, 0.5f));
    REQUIRE(q.press(64, 1.0f, 2));
    q.release(60);
    REQUIRE(q.press(67, 0.0f)); // velocity 0 is sent as 1, not as a note-off
    juce::MidiBuffer midi;
    q.drain(midi);
    const auto m = messages(midi);
    REQUIRE(m.size() == 4);
    CHECK(m[0].isNoteOn());
    CHECK(m[0].getNoteNumber() == 60);
    CHECK(m[0].getChannel() == 1);
    CHECK(m[0].getVelocity() == 64);
    CHECK(m[1].isNoteOn());
    CHECK(m[1].getNoteNumber() == 64);
    CHECK(m[1].getChannel() == 2);
    CHECK(m[1].getVelocity() == 127);
    CHECK(m[2].isNoteOff());
    CHECK(m[2].getNoteNumber() == 60);
    CHECK(m[3].isNoteOn());
    CHECK(m[3].getVelocity() == 1);

    // Drained: nothing more.
    midi.clear();
    q.drain(midi);
    CHECK(midi.isEmpty());
}

TEST_CASE("A full key queue refuses a press and keeps a release until there is room", "[interop][key-queue]")
{
    // The decided size holds 256.
    io::KeyQueue full;
    int taken = 0;
    for (int i = 0; i < 300; ++i)
    {
        if (full.press(i % 128, 0.5f))
        {
            ++taken;
        }
    }
    CHECK(taken == io::KeyQueue::defaultCapacity);

    io::KeyQueue q(8);
    std::vector<int> down;
    for (int n = 40; n < 60; ++n)
    {
        if (q.press(n, 0.5f))
        {
            down.push_back(n);
        }
    }
    REQUIRE(down.size() == 8);
    for (std::size_t i = 0; i < 7; ++i)
    {
        q.release(down[i]); // full: each is kept
    }
    CHECK(q.heldBack() == 7);

    juce::MidiBuffer midi;
    q.drain(midi);
    CHECK(messages(midi).size() == 8);
    // There is room now, but releases wait: the last key's release waits
    // behind them, and a press is refused, so neither can overtake them (a
    // press overtaking its key's release would be silenced by it).
    q.release(down[7]);
    CHECK(q.heldBack() == 8);
    CHECK_FALSE(q.press(40, 0.5f));
    midi.clear();
    q.drain(midi);
    CHECK(midi.isEmpty());

    q.retry(); // the writer's tick: all 8 fit
    CHECK(q.heldBack() == 0);
    midi.clear();
    q.drain(midi);
    const auto offs = messages(midi);
    REQUIRE(offs.size() == 8);
    for (std::size_t i = 0; i < offs.size(); ++i)
    {
        CHECK(offs[i].isNoteOff());
        CHECK(offs[i].getNoteNumber() == down[i]); // in the order released
    }
    CHECK(q.press(40, 0.5f));
}

TEST_CASE("A key queue's writer and reader on two threads lose and reorder nothing", "[interop][key-queue]")
{
    io::KeyQueue q(16);
    std::atomic<bool> done{false};
    std::vector<int> read;
    read.reserve(20000);
    std::thread reader(
        [&]
        {
            juce::MidiBuffer midi;
            midi.ensureSize(4096);
            for (;;)
            {
                const bool last = done.load(std::memory_order_acquire);
                midi.clear();
                q.drain(midi);
                for (const auto m : midi)
                {
                    read.push_back(m.getMessage().getNoteNumber());
                }
                if (last)
                {
                    break;
                }
            }
        });
    std::vector<int> sent;
    bool stuck = false; // a press refused for a long time: the reader takes nothing
    for (int i = 0; i < 10000 && !stuck; ++i)
    {
        const int note = i % 128;
        for (int tries = 0; !q.press(note, 0.5f); ++tries)
        {
            if (tries == 1000000)
            {
                stuck = true;
                break;
            }
            std::this_thread::yield();
        }
        if (!stuck)
        {
            sent.push_back(note);
        }
    }
    done.store(true, std::memory_order_release);
    reader.join();
    CHECK_FALSE(stuck);
    CHECK(sent.size() == 10000);
    CHECK(read == sent);
}

TEST_CASE("A wheel is a state: moved many times between blocks, it is one message at its last value",
          "[interop][key-queue]")
{
    io::WheelState w;
    juce::MidiBuffer midi;
    w.drain(midi);
    CHECK(midi.isEmpty()); // at rest, nothing

    for (int v = 0; v < 60; ++v)
    {
        w.setBend(8192 + (v * 100));
        w.setMod(v);
    }
    w.drain(midi);
    auto m = messages(midi);
    REQUIRE(m.size() == 2);
    CHECK(m[0].isPitchWheel());
    CHECK(m[0].getChannel() == 1);
    CHECK(m[0].getPitchWheelValue() == 8192 + (59 * 100));
    CHECK(m[1].isController());
    CHECK(m[1].getControllerNumber() == 1);
    CHECK(m[1].getControllerValue() == 59);

    midi.clear();
    w.drain(midi);
    CHECK(midi.isEmpty()); // nothing new

    // One wheel alone; out-of-range values at the ends.
    w.setMod(500);
    w.setBend(-3);
    w.setBend(20000);
    midi.clear();
    w.drain(midi);
    m = messages(midi);
    REQUIRE(m.size() == 2);
    CHECK(m[0].getPitchWheelValue() == 16383);
    CHECK(m[1].getControllerValue() == 127);
}

TEST_CASE("An editor's MIDI is taken whole, keys then wheels, into room reserved at construction",
          "[interop][key-queue]")
{
    io::EditorMidi e;
    const auto* const empty = &e.take();
    CHECK(empty->isEmpty());
    // The room a block finds: a full queue and both wheels must fit in it,
    // so the buffer's storage never moves.
    const auto* const storage = empty->data.begin();
    REQUIRE(storage != nullptr); // reserved at construction
    int pressed = 0;
    while (e.keys().press(40 + (pressed % 60), 0.5f))
    {
        ++pressed;
    }
    CHECK(pressed == io::KeyQueue::defaultCapacity);
    e.wheels().setBend(0);
    e.wheels().setMod(127);
    const auto& taken = e.take();
    CHECK(taken.data.begin() == storage); // never moved: never allocated
    const auto m = messages(taken);
    REQUIRE(m.size() == static_cast<std::size_t>(pressed) + 2);
    CHECK(m[0].isNoteOn());
    CHECK(m[m.size() - 3].isNoteOn());
    CHECK(m[m.size() - 2].isPitchWheel());
    CHECK(m[m.size() - 1].isController());
    CHECK(e.take().isEmpty()); // taken
}
