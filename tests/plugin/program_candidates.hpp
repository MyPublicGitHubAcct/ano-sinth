// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Banks, programs and the session on Brutalis (M1.10 task 2, stage 1;
// docs/interop/banks.md): the bank candidates of
// tests/interop/bank_candidates.hpp given Brutalis's preset layout, a
// browser that selects a slot through the processor's one load(), as built,
// and the session's three candidates around the processor's own state:
// - **current only**: the session as built, plus a `program` element (the
//   bank's file, the slot, the preset's metadata);
// - **changed slots**: current only, plus the slots whose preset differs
//   from the bank file's (an edit kept in its slot, a paste), inline;
// - **whole bank**: the same, plus the bank inline (512 presets).
//
// The axes: what a slot keeps when the user edits its preset and selects
// another (the edit, as a VST2 program does, or the preset as loaded); and
// whether a restore re-posts its own patch, so a program selected just
// before it can't land after it.

#pragma once

#include "bank_candidates.hpp"

#include "plugin_processor.hpp"

#include <juce_core/juce_core.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace anoesis::test::programs
{

namespace bk = anoesis::test::bank;
namespace io = anoesis::interop;

enum class Edits : std::uint8_t
{
    keptInSlot, ///< selecting another slot keeps the edit in this one (VST2's programs)
    dropped,    ///< the slot keeps the preset as loaded; the edit is lost
};

enum class SessionKind : std::uint8_t
{
    currentOnly,
    changedSlots, ///< current only, plus each slot whose preset differs from the bank file's
    wholeBank,
};

/// An instance's bank and where it is in it.
struct Browser
{
    bk::Bank bank;
    std::string bankFile; ///< where the bank was read from; empty for none
    /// The slot selected; bk::slots before any is (a new instance's patch
    /// is no slot's, so selecting one mustn't store it anywhere).
    std::size_t current = bk::slots;
    Edits edits = Edits::keptInSlot;
};

/// Selects `slot`: with keptInSlot the instance's patch first goes into the
/// current slot; then the slot's preset, part A's amp envelope winning, as
/// one load().
void select(brutalis::PluginProcessor& p, Browser& b, std::size_t slot);

/// The session's `program` element and the bank's names in it.
inline constexpr std::string_view programTag = "program";

/// The processor's session with the browser's state added. changedSlots
/// compares with `file`, the bank as its file holds it (none: every slot).
[[nodiscard]] juce::MemoryBlock saveSession(brutalis::PluginProcessor& p, const Browser& b, SessionKind kind,
                                            const bk::Bank* file = nullptr);

/// Reads a bank file by its name; none if it is missing or refused.
using BankReader = std::function<std::optional<bk::Bank>(const std::string&)>;

struct Restored
{
    Browser browser;
    bool bankFromSession = false; ///< the session held the bank
    bool bankFound = false;       ///< else: the reader found the file
};

/// The processor's restore, then the browser: the file's bank through
/// `reader` (else a bank of init presets), with every slot the session holds
/// over it; with neither, the session's patch in its slot under its name. With `reassert`, the restored patch is posted
/// as a load once the restore is done, replacing a load not yet taken.
[[nodiscard]] Restored restoreSession(brutalis::PluginProcessor& p, const juce::MemoryBlock& session,
                                      const BankReader& reader, bool reassert);

} // namespace anoesis::test::programs
