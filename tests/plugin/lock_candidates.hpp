// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Locking's candidates (M1.9 task 6, stage 1; docs/interop/locking.md): a
// front end in front of task 5's plugin, unchanged, that loads a whole patch
// (what M1.10's preset loads, Init, Randomize and Copy to Part call) over the
// user's locks.
//
// Candidates:
// - what can be locked: a row, a menu (the 20 modulation menus), a part
//   (A's or B's own panels: two oscillators, the filter, the amp envelope,
//   the mix), a panel (the rows and menus that share an ID's prefix);
// - how the scopes combine: flags (a row is locked if it, its part or its
//   panel is; unlocking a part gives back the rows locked on their own) or
//   expand (locking a part locks each of its rows; unlocking unlocks each);
// - how a load reaches the engine: the message thread sets each row
//   (setValueNotifyingHost(), the path the plugin's session load takes), or
//   the message thread hands one snapshot to the audio thread, which takes it
//   whole before a block, as the host's changes (ramped from the block's
//   start) or with the engine's setImmediately() (no ramp); with a snapshot
//   the host is told from the message thread's timer, which also applies a
//   snapshot no block has taken (the host isn't running the audio);
// - where the locks live: a section of the session (this prototype), the
//   per-user file, or both (the session's, new instances from the user's).
//
// The locks are read on the message thread only: a load resolves the patch
// over them into masks before it is handed over, so the audio thread never
// reads a lock.

#pragma once

#include "engine_outputs.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"
#include "session_layout.hpp"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace anoesis::test::locks
{

inline constexpr double rate = 48000.0;
/// The modulation menus: the 16 destinations, then the 4 misc sources.
inline constexpr std::size_t menuCount = brutalis::destinationMenus + brutalis::miscMenus;

// ---------------------------------------------------------------------------
// A patch: what a preset holds.

struct Patch
{
    std::vector<float> rows;              ///< every row's host value, 0-1
    std::array<float, menuCount> menus{}; ///< each menu's entry (its enum value)
};

/// The init patch: every row at its default, every menu at None.
[[nodiscard]] Patch initPatch();
/// Every row at a uniform host value on its steps, every menu a uniform
/// entry (a stand-in for M1.10's Randomize, which decides what it draws).
[[nodiscard]] Patch randomPatch(std::uint64_t seed);
/// The instance's values now. Any thread.
[[nodiscard]] Patch capture(const brutalis::PluginProcessor& p);

// ---------------------------------------------------------------------------
// Parts and panels.

enum class Part : std::uint8_t
{
    none,
    a,
    b,
};

/// A row's part: A's or B's oscillators, filter, amp envelope and mix; none
/// for the shared panels (the Filter Control, modulation, voicing, the
/// arpeggiator, the effects, Main Volume).
[[nodiscard]] Part partOf(std::string_view id) noexcept;
/// A row's or menu's panel: its ID up to the last '.' (osc.a1, fx.delay,
/// mod.lfo_1), the arpeggiator's steps in "arp".
[[nodiscard]] std::string panelOf(std::string_view id);
/// Every panel, in the table's order.
[[nodiscard]] std::vector<std::string> panels();
/// A menu's persisted name (the session's).
[[nodiscard]] std::string menuName(std::size_t menu);
/// The row of the other part that `row` copies to (osc.a1.x to osc.b1.x);
/// none for a row of no part.
[[nodiscard]] std::optional<std::size_t> counterpart(std::size_t row);

/// Copy to Part: `to`'s rows take the other part's values; everything else
/// as `from` (the modulation slots are no part's: M1.5 task 5).
[[nodiscard]] Patch copyToPart(const Patch& from, Part to);

// ---------------------------------------------------------------------------
// The locks.

enum class Combine : std::uint8_t
{
    flags,  ///< a row is locked if it, its part or its panel is
    expand, ///< a part or panel lock sets (and its unlock clears) each of its rows' locks
};

/// The user's locks. The message thread only.
class Locks
{
public:
    explicit Locks(Combine c = Combine::flags);

    void setRow(std::size_t row, bool on);
    void setMenu(std::size_t menu, bool on);
    void setPart(Part p, bool on);
    void setPanel(std::string_view panel, bool on);

    [[nodiscard]] bool row(std::size_t r) const;
    [[nodiscard]] bool menu(std::size_t m) const;
    [[nodiscard]] std::size_t lockedRows() const;
    [[nodiscard]] std::size_t lockedMenus() const;

    /// As persisted names: the row IDs and menu names locked on their own,
    /// "part.a", "part.b", "panel.<panel>".
    [[nodiscard]] std::vector<std::string> names() const;
    /// From persisted names; returns the names this build doesn't know,
    /// which are skipped.
    std::size_t setNames(std::span<const std::string> names);

private:
    Combine combine;
    std::vector<std::uint8_t> rows;
    std::array<std::uint8_t, menuCount> menus{};
    std::array<bool, 2> parts{};
    std::set<std::string, std::less<>> panelSet;
};

/// What a load changes: each row and menu the patch sets (not locked), with
/// its value.
struct Resolved
{
    Patch values;
    std::vector<std::uint8_t> rowMask; ///< 1: the row takes values.rows[r]
    std::array<std::uint8_t, menuCount> menuMask{};
};

/// `target` over `locks`: a locked row or menu is left out.
[[nodiscard]] Resolved resolve(const Patch& target, const Locks& locks);

/// The locks as a "locks" section added to a session the plugin saved; the
/// session with none when `data` isn't a session.
[[nodiscard]] juce::MemoryBlock withLocks(const juce::MemoryBlock& session, const Locks& locks);
/// The locks a session holds (none: the session has no "locks" section).
[[nodiscard]] std::optional<Locks> locksOf(const juce::MemoryBlock& session, Combine c = Combine::flags);

// ---------------------------------------------------------------------------
// The front end.

enum class Delivery : std::uint8_t
{
    messageRows,       ///< the message thread sets each changed row, notifying the host
    snapshotRamped,    ///< one snapshot, taken whole by the audio thread; rows as host changes
    snapshotImmediate, ///< ... and the engine set with setImmediately() before the block
};

class Front
{
public:
    /// `patience`: the message ticks a snapshot may wait for a block before
    /// the tick applies it itself.
    Front(brutalis::PluginProcessor& processor, Delivery d, int patience = 2);

    /// The message thread: a load of `target` over `locks`. Waits while the
    /// audio thread is taking an earlier one; replaces one not yet taken.
    void load(const Patch& target, const Locks& locks);

    /// The audio thread: one block (a snapshot first, if one is waiting).
    void process(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi);

    /// The message thread's timer: the host told of each row a snapshot
    /// changed (a notification alone); a snapshot waiting past `patience`
    /// ticks applied here.
    void messageTick();

    /// Watch whether each block starts with a whole patch: `before` or
    /// `after` for every row and menu that differ between them.
    void watch(const Patch& before, const Patch& after);
    /// Blocks that started with some rows or menus at `after` and some at
    /// `before` (a torn load), and with all at `after`, since watch().
    [[nodiscard]] std::size_t tornBlocks() const noexcept
    {
        return torn.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::size_t wholeBlocks() const noexcept
    {
        return whole.load(std::memory_order_relaxed);
    }

    /// Snapshots applied by the audio thread and by the timer.
    [[nodiscard]] std::size_t takenByAudio() const noexcept
    {
        return byAudio.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::size_t takenByTimer() const noexcept
    {
        return byTimer;
    }
    /// Rows the last applied load changed.
    [[nodiscard]] std::size_t lastChanged() const noexcept
    {
        return changedRows.load(std::memory_order_relaxed);
    }

private:
    enum class State : std::uint8_t
    {
        idle,
        writing,
        ready,
        applying,
    };

    /// Applies the pending snapshot; `audio`: on the audio thread before a
    /// block, else on the message thread.
    void apply(bool audio);
    void checkWatch() noexcept;

    brutalis::PluginProcessor* proc;
    Delivery delivery;
    int patienceTicks;
    std::atomic<State> state{State::idle};
    Resolved pending;
    int waitedTicks = 0;
    brutalis::EngineOutputs mirror; ///< the audio thread's: the outputs, for setImmediately()
    std::vector<std::atomic<std::uint8_t>> tellHost;
    std::atomic<std::size_t> byAudio{0};
    std::size_t byTimer = 0;
    std::atomic<std::size_t> changedRows{0};
    // The watch: the message thread sets it before blocks run.
    std::atomic<bool> watching{false};
    Patch watchBefore;
    Patch watchAfter;
    std::vector<std::uint32_t> watchRows;
    std::vector<std::uint32_t> watchMenus;
    std::atomic<std::size_t> torn{0};
    std::atomic<std::size_t> whole{0};
};

/// A processor at the earlier prototypes' settings (drift off, 1x), on a
/// store of its own in a temporary folder, prepared at `rate` and `block`.
struct Instance
{
    juce::File folder;
    std::unique_ptr<brutalis::SettingsStore> store;
    std::unique_ptr<brutalis::PluginProcessor> processor;

    Instance(std::uint64_t seed, int block);
    ~Instance();
    Instance(const Instance&) = delete;
    Instance& operator=(const Instance&) = delete;
    Instance(Instance&&) = delete;
    Instance& operator=(Instance&&) = delete;
};

} // namespace anoesis::test::locks
