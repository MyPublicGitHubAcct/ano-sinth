// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "../state/session_state.hpp"
#include "preset_file.hpp"

#include <juce_core/juce_core.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace anoesis::interop
{

/// What a plugin gives the bank codec (docs/interop/banks.md#as-built): the
/// root element its bank files carry, the bank format it writes, and the
/// bank's shape, `subBanks` sub-banks of `perSubBank` slots each. Slot s is
/// in sub-bank s / perSubBank. The codec knows nothing about the presets'
/// meaning: they are the PresetLayout's.
struct BankLayout
{
    std::string root;
    int format = 1; ///< the bank format this build writes
    std::size_t subBanks = 4;
    std::size_t perSubBank = 128;

    [[nodiscard]] std::size_t slots() const noexcept
    {
        return subBanks * perSubBank;
    }
};

/// A bank: its own metadata, each sub-bank's name (empty for none), and one
/// preset per slot, in order.
struct Bank
{
    std::string name;
    std::string author;
    std::string comment;
    std::vector<std::string> subBankNames;
    std::vector<Preset> presets;
};

/// What a bank load found. A refused bank has an error and nothing else.
struct BankLoad
{
    std::optional<Bank> bank;
    /// Slots whose preset was refused (a bad value, a slot held twice), each
    /// left at the init preset, in the order found.
    std::vector<std::size_t> refusedSlots;
    std::size_t missing = 0;        ///< slots the bank didn't hold, at the init preset
    std::size_t unknown = 0;        ///< names, menu keys and elements this build doesn't know, skipped
    std::size_t newerPresets = 0;   ///< presets of a newer format: what this build knows loaded
    bool newer = false;             ///< the bank's own format is newer: what this build knows loaded
    std::vector<std::uint8_t> held; ///< per slot: 1 if the bank held it (refused or not)
    std::string error;              ///< why the whole bank was refused; empty if it loaded
};

/// The largest bank file a load reads (512 presets of 16 KB); a larger one is
/// refused unread.
inline constexpr std::size_t maxBankBytes = std::size_t{8} << 20U;

/// The bank format's names, permanent once released (the plugin's tracked
/// list checks them). The root's `format` and the metadata are the preset
/// format's names.
namespace bank_names
{
inline constexpr std::string_view subBank = "sub_bank";
inline constexpr std::string_view index = "index"; ///< a sub-bank's, from 1
inline constexpr std::string_view slot = "slot";   ///< a preset's in its sub-bank, from 1
} // namespace bank_names

/// The init preset: the layout's defaults, named "Init".
[[nodiscard]] Preset initPreset(const PresetLayout& layout);
/// Every slot the init preset, every sub-bank unnamed.
[[nodiscard]] Bank initBank(const BankLayout& bank, const PresetLayout& preset, std::string name);

/// The bank as a document element under the bank's root: `format`, `meta`
/// (name, author, comment), then each sub-bank (`index`, `name`) holding its
/// presets, each the preset format's document with its `slot`. With `only`,
/// just the slots it marks.
[[nodiscard]] SessionSection bankSection(const BankLayout& bank, const PresetLayout& preset, const Bank& b,
                                         std::span<const std::uint8_t> only = {});
/// The element back: each preset read on its own by the preset codec, so a
/// preset it refuses leaves its slot at the init preset and the others load;
/// a slot held twice keeps the first; a slot not held is the init preset.
/// Refused whole: another root, no format version.
[[nodiscard]] BankLoad bankFromSection(const BankLayout& bank, const PresetLayout& preset,
                                       const SessionSection& section, std::span<const PresetMigration> migrations = {});

/// The bank file's text: bankSection() as XML, one attribute a line, LF,
/// UTF-8 with its header. With `only`, just the slots it marks (a bank of a
/// few presets, the rest read back as the init preset).
[[nodiscard]] std::string encodeBank(const BankLayout& bank, const PresetLayout& preset, const Bank& b,
                                     std::span<const std::uint8_t> only = {});
/// A bank file's bytes. Refused whole, nothing loaded: empty, larger than
/// maxBankBytes, not UTF-8, not ending with the root's end tag (a cut file),
/// not XML, or refused by bankFromSection().
[[nodiscard]] BankLoad decodeBank(const BankLayout& bank, const PresetLayout& preset, std::span<const char> bytes,
                                  std::span<const PresetMigration> migrations = {});

/// Writes `bytes` to a temporary file beside `file` and renames it over
/// `file`, so `file` is never left half written. False if it couldn't.
bool replaceFileAtomically(const juce::File& file, std::span<const char> bytes);

/// Bitwise: the patches' bits and the metadata.
[[nodiscard]] bool samePreset(const Preset& a, const Preset& b) noexcept;
/// Per slot of `mine`: 1 if its preset isn't `base`'s (samePreset()), or
/// `base` has no such slot.
[[nodiscard]] std::vector<std::uint8_t> changedSlots(const Bank& mine, const Bank& base);

/// The slot `step` slots from `slot`, wrapping across the whole bank (the
/// last slot's next is the first).
[[nodiscard]] std::size_t stepSlot(const BankLayout& bank, std::size_t slot, int step) noexcept;
/// The first slot whose preset's name is `name`, case ignored; none if no
/// preset's is.
[[nodiscard]] std::optional<std::size_t> findPreset(const Bank& b, std::string_view name);
/// Natural order, as a reader sorts: case ignored, a run of digits as a
/// number ("Bank 2" before "Bank 10").
[[nodiscard]] bool naturalLess(std::string_view a, std::string_view b);

/// What loading preset files into a bank did.
struct FilesLoad
{
    std::size_t loaded = 0;          ///< files whose preset took its slot
    std::vector<PresetLoad> refused; ///< files refused, each leaving its slot as it was
    /// Each refused file's place in the list given, in order (refused's
    /// order), so a report can name it.
    std::vector<std::size_t> refusedFiles;
    std::size_t dropped = 0; ///< files past the bank's last slot, not read
};
/// Each file's bytes decoded into consecutive slots from `first`; a refused
/// file still takes its slot's turn (the slot unchanged).
FilesLoad loadPresets(const PresetLayout& layout, Bank& b, std::size_t first,
                      std::span<const std::span<const char>> files, std::span<const PresetMigration> migrations = {});
/// loadPresets() in two halves, so the decoding can run off the message
/// thread (docs/gui/browser.md#as-built): each file decoded, touching no
/// bank...
[[nodiscard]] std::vector<PresetLoad> decodePresets(const PresetLayout& layout,
                                                    std::span<const std::span<const char>> files,
                                                    std::span<const PresetMigration> migrations = {});
/// ...then placed, as loadPresets() places them: consecutive slots from
/// `first`, a refused one taking its turn, those past the last slot dropped.
FilesLoad placePresets(Bank& b, std::size_t first, std::vector<PresetLoad> loads);

/// Bank files read once per process (docs/interop/banks.md#as-built): a file
/// read before and unchanged since (its modification time and size) is the
/// same decoded bank, shared; a changed one is read again; a refused or
/// missing one is never kept. Thread-safe. The layouts and migrations must
/// outlive the cache.
class BankCache
{
public:
    BankCache(const BankLayout& bank, const PresetLayout& preset, std::span<const PresetMigration> migrations);

    /// The file's bank and its load's report, never changed once returned.
    /// A missing file is refused ("missing").
    [[nodiscard]] std::shared_ptr<const BankLoad> read(const juce::File& file);
    /// The file is read again next time (one this process just wrote).
    void forget(const juce::File& file);
    /// Files read and decoded since construction (not served from the cache).
    [[nodiscard]] std::size_t reads() const;

private:
    struct Entry
    {
        juce::Time modified;
        juce::int64 size = 0;
        std::shared_ptr<const BankLoad> load;
    };

    const BankLayout* bankLayout;
    const PresetLayout* presetLayout;
    std::span<const PresetMigration> steps;
    mutable std::mutex access;
    std::map<juce::String, Entry> entries; ///< by full path
    std::size_t readCount = 0;
};

} // namespace anoesis::interop
