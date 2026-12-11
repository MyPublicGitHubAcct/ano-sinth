// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Program change on Brutalis (M1.10 task 3, stage 1;
// docs/interop/program-change.md): the candidates of
// tests/interop/program_change_candidates.hpp wired to the processor as
// task 2 built it, outside it. The router reads each block's MIDI before the
// processor does (the audio thread), and a selection is task 2's
// selectProgram(): the edit kept in the slot it leaves, the slot's preset as
// one load(), the host told. Two hand-offs:
// - **timer**: the block's last request goes into a lock-free mailbox; the
//   message thread's tick (the processor's timer, 30 Hz) takes it and
//   selects. The load lands at the first block after the tick.
// - **before block**: the selection is made on the audio thread itself,
//   before the block, so its load lands at the start of the event's own
//   block. Not real-time safe as written (selectProgram() locks and posts
//   on the audio thread): the prototype's measure of the earliest a load can
//   land.

#pragma once

#include "program_change_candidates.hpp"

#include "plugin_processor.hpp"

#include <juce_audio_basics/juce_audio_basics.h>

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace anoesis::test::program_router
{

namespace pc = anoesis::test::program_change;

enum class HandOff : std::uint8_t
{
    timer,
    beforeBlock,
};

/// Brutalis's bank: four sub-banks of 128.
inline constexpr pc::Layout layout{.subBanks = 4, .perSubBank = 128};

class Router
{
public:
    Router(brutalis::PluginProcessor& processor, pc::Options options, HandOff handOff);

    /// The audio thread, before the processor's block: the block's program
    /// changes, bank selects, and the CCs the user's map gives the program
    /// and the bank, in order.
    void audio(const juce::MidiBuffer& midi);
    /// The message thread's tick: the request waiting, selected.
    void tick();

    /// Selections that changed the program, since construction.
    [[nodiscard]] std::size_t selections() const noexcept
    {
        return selected.load(std::memory_order_relaxed);
    }
    /// Requests a later one replaced: in a block, or before a tick.
    [[nodiscard]] std::size_t replaced() const noexcept
    {
        return reader.replaced() + box.replaced();
    }

private:
    void select(const pc::Request& r);

    brutalis::PluginProcessor& proc;
    pc::Options opts;
    HandOff hand;
    pc::Reader reader;
    pc::Mailbox box;
    std::atomic<std::size_t> selected{0};
};

} // namespace anoesis::test::program_router
