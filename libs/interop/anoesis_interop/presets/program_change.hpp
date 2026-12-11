// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "patch_load.hpp"
#include "preset_bank.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace anoesis::interop
{

/// What a block's MIDI asks of the bank (docs/interop/program-change.md#as-built).
struct ProgramRequest
{
    enum class Kind : std::uint8_t
    {
        program,  ///< program n of a sub-bank
        next,     ///< the next slot, wrapping the bank
        previous, ///< the previous slot, wrapping the bank
    };

    Kind kind = Kind::program;
    int program = 0;  ///< 0-127, for a program
    int subBank = -1; ///< the sub-bank a bank select chose; -1 for none

    [[nodiscard]] bool operator==(const ProgramRequest&) const noexcept = default;
};

/// The slot `r` selects while `playing` plays: program n of the sub-bank a
/// bank select chose, else of the sub-bank playing; a step wraps the bank.
/// None for a program past a sub-bank's slots, or a sub-bank past the bank's.
[[nodiscard]] std::optional<std::size_t> slotOf(const BankLayout& bank, const ProgramRequest& r,
                                                std::size_t playing) noexcept;

/// The user's two switches (the plugin keeps them).
struct ProgramSwitches
{
    /// Program changes, bank selects and the learned program, bank and step
    /// CCs; off, none of them is read and CC 0 and CC 32 are ordinary CCs.
    bool programChanges = true;
    /// CC 0 and CC 32 as bank select; off, they are ordinary CCs.
    bool bankSelect = true;
};

/// The audio thread's reader of a block's MIDI, in order: program changes on
/// every channel; bank select, CC 0's value naming the sub-bank, or CC 32's
/// while CC 0 is 0 (a new CC 0 resets CC 32; a value past the last sub-bank
/// chooses nothing, and a bank select alone selects nothing); and the values
/// of the CCs the user's map gives the program, the bank and the two steps.
/// take() gives the last request. Allocates nothing, locks nothing.
class ProgramChangeReader
{
public:
    static constexpr int bankMsb = 0;
    static constexpr int bankLsb = 32;
    /// A step CC steps when it rises to this or above from below.
    static constexpr int stepThreshold = 64;

    explicit ProgramChangeReader(std::size_t subBanks) noexcept;

    /// The switches, read again each block.
    void setSwitches(ProgramSwitches s) noexcept;
    [[nodiscard]] ProgramSwitches switches() const noexcept
    {
        return on;
    }
    /// Whether CC `number` is a bank select under the switches: taken before
    /// the CC map (not learnable, not mapped, not the engine's).
    [[nodiscard]] bool takes(int number) const noexcept;

    /// A program change, 0-127. True if read.
    bool programChange(int number) noexcept;
    /// A CC: true if it is a bank select, read (takes(number)).
    bool controller(int number, int value) noexcept;
    /// The value of a CC the map gives the program: a program change.
    void learnedProgram(int value) noexcept;
    /// The bank's: a bank select, its value the sub-bank.
    void learnedBank(int value) noexcept;
    /// The next program's (`direction` 1) or the previous one's (-1): a step
    /// when it rises to stepThreshold or above from below.
    void learnedStep(int direction, int value) noexcept;

    /// The last request read since the last take(), once.
    [[nodiscard]] std::optional<ProgramRequest> take() noexcept;
    /// A request the bank couldn't take yet, kept for the next take() unless
    /// a newer one replaces it first.
    void putBack(const ProgramRequest& r) noexcept;
    /// Requests a newer one replaced before they were taken.
    [[nodiscard]] std::size_t replaced() const noexcept
    {
        return replacedCount;
    }
    /// The sub-bank bank select chose; -1 for none yet.
    [[nodiscard]] int chosenSubBank() const noexcept
    {
        return chosen;
    }

private:
    void request(const ProgramRequest& r) noexcept;
    void choose(int subBank) noexcept;

    int subBankCount;
    ProgramSwitches on;
    int msbValue = -1;
    int lsbValue = -1;
    int chosen = -1;
    int nextValue = 0;
    int previousValue = 0;
    std::optional<ProgramRequest> pending;
    std::size_t replacedCount = 0;
};

/// The bank as a selection on the audio thread loads it
/// (docs/interop/program-change.md#as-built): every slot's patch, the locks,
/// and the slot playing. The message thread keeps it in step with its own
/// bank (setSlot(), setLocks()); the audio thread selects from it before a
/// block, keeping the edit it leaves in that slot's patch, and the message
/// thread later collects those edits into its own bank.
///
/// One thread at a time holds it: the message thread's hold() waits while
/// the audio thread selects (microseconds); the audio thread's tryHold()
/// never waits, and is empty while the message thread holds it (the
/// selection then waits for the next block). The slot playing is readable
/// from any thread. Allocates only at construction.
class ProgramSwitch
{
public:
    /// What select() did.
    enum class Selection : std::uint8_t
    {
        selected,  ///< the slot plays; `out` holds its patch over the locks
        unchanged, ///< the slot was playing, or is past the bank
    };

    /// Exclusive use of the switch while it lives.
    class Hold
    {
    public:
        Hold() noexcept = default;
        explicit Hold(std::atomic<bool>& flag) noexcept : held(&flag) {}
        ~Hold();
        Hold(const Hold&) = delete;
        Hold& operator=(const Hold&) = delete;
        Hold(Hold&& other) noexcept;
        Hold& operator=(Hold&& other) noexcept;

        [[nodiscard]] explicit operator bool() const noexcept
        {
            return held != nullptr;
        }

    private:
        std::atomic<bool>* held = nullptr;
    };

    /// Selections wait while it lives: tryHold() is empty.
    class Pause
    {
    public:
        explicit Pause(std::atomic<int>& count) noexcept : paused(&count) {}
        ~Pause();
        Pause(const Pause&) = delete;
        Pause& operator=(const Pause&) = delete;
        Pause(Pause&&) = delete;
        Pause& operator=(Pause&&) = delete;

    private:
        std::atomic<int>* paused;
    };

    /// `slots` patches of `rows` rows and `cells` cells, each empty (a
    /// selection of one loads nothing) until setSlot(); nothing locked; slot
    /// 0 playing.
    ProgramSwitch(std::size_t slots, std::size_t rows, std::size_t cells);

    [[nodiscard]] std::size_t slots() const noexcept
    {
        return slotCount;
    }
    /// The slot playing. Any thread.
    [[nodiscard]] std::size_t playing() const noexcept
    {
        return now.load(std::memory_order_acquire);
    }

    /// The message thread: waits while the audio thread selects.
    [[nodiscard]] Hold hold() noexcept;
    /// The audio thread: never waits; empty while the message thread holds
    /// it or a pause lives.
    [[nodiscard]] Hold tryHold() noexcept;
    /// The message thread, for work that changes what a selection reads
    /// without holding the switch throughout (a session restore setting each
    /// row, the host called back as it goes): once a selection in progress
    /// ends, none starts until the pause ends.
    [[nodiscard]] Pause pause() noexcept;

    // Under a hold.

    /// `slot` plays (the message thread's own selection, a restore).
    void setPlaying(std::size_t slot) noexcept;
    /// A slot's patch as the bank holds it; values past the switch's rows or
    /// cells are ignored, and missing ones are kept as if locked when
    /// selected. Its kept edit, if any, is forgotten.
    void setSlot(std::size_t slot, const Patch& p) noexcept;
    /// The locks a selection keeps to.
    void setLocks(const LockSet& locks) noexcept;
    /// The edits the audio thread kept since the last call, each in its
    /// slot's order: keep(slot, rows, cells), spans of the patch kept.
    template <typename Keep>
    std::size_t collect(const Keep& keep)
    {
        std::size_t n = 0;
        for (std::size_t s = 0; s < slotCount; ++s)
        {
            if (kept[s] == 0)
            {
                continue;
            }
            kept[s] = 0;
            keep(s, rowsOf(s), cellsOf(s));
            ++n;
        }
        return n;
    }
    /// The audio thread's selection of `slot`: unchanged for the slot
    /// playing or one past the bank. Otherwise capture(rows, cells) writes
    /// the patch playing; if it differs from the slot playing's patch, it
    /// becomes that slot's (kept, for collect()). Then `slot` plays, and
    /// `out` holds its patch as a selection loads it: form(rows, cells)
    /// applied (the owner's rule, before the locks), then a locked row or
    /// cell, or one the patch lacks, masked with its value 0, as resolve()
    /// gives. Allocates nothing if `out` has the switch's sizes.
    template <typename Capture, typename Form>
    Selection select(std::size_t slot, const Capture& capture, const Form& form, ResolvedLoad& out) noexcept
    {
        const auto from = now.load(std::memory_order_relaxed);
        if (slot >= slotCount || slot == from)
        {
            return Selection::unchanged;
        }
        capture(std::span<float>{scratch.rows}, std::span<float>{scratch.cells});
        keepScratch(from);
        copy(slot, out);
        form(std::span<float>{out.values.rows}, std::span<const float>{out.values.cells});
        mask(slot, out);
        now.store(slot, std::memory_order_release);
        return Selection::selected;
    }

    /// Edits the audio thread kept, since construction.
    [[nodiscard]] std::size_t keptEdits() const noexcept
    {
        return keptCount.load(std::memory_order_relaxed);
    }

private:
    [[nodiscard]] std::span<float> rowsOf(std::size_t slot) noexcept;
    [[nodiscard]] std::span<float> cellsOf(std::size_t slot) noexcept;
    void keepScratch(std::size_t from) noexcept;
    void copy(std::size_t slot, ResolvedLoad& out) const noexcept;
    void mask(std::size_t slot, ResolvedLoad& out) const noexcept;

    std::size_t slotCount;
    std::size_t rowCount;
    std::size_t cellCount;
    std::atomic<bool> gate{false};
    std::atomic<int> paused{0};
    std::atomic<std::size_t> now{0};
    std::vector<float> values;            ///< slot s: its rows, then its cells
    std::vector<std::uint32_t> rowSizes;  ///< per slot: the rows its patch holds
    std::vector<std::uint32_t> cellSizes; ///< and the cells
    std::vector<std::uint8_t> kept;       ///< per slot: an edit the audio thread kept, not yet collected
    std::vector<std::uint8_t> rowTakes;   ///< per row: not locked
    std::vector<std::uint8_t> cellTakes;
    Patch scratch; ///< the audio thread's capture
    std::atomic<std::size_t> keptCount{0};
};

} // namespace anoesis::interop
