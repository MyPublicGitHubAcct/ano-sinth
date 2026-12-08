// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Banks' candidates (M1.10 task 2, stage 1; docs/interop/banks.md): a bank
// of 512 presets in four sub-banks of 128 (the manual, p. 11), stored three
// ways on task 1's preset format (anoesis::interop's codec, as built):
// - **inline**: one XML file, each preset's own document inside a sub-bank
//   element, read preset by preset;
// - **archive**: one file, a zip (JUCE's ZipFile) of the 512 preset files;
// - **folder**: a folder of four sub-folders of preset files.
// Plus what a browser needs whatever the store: the slots a host's program
// list shows, previous and next, a sub-bank, a preset by name, a list of
// names sorted three ways, and preset files loaded into slots.
//
// Generic: a bank is presets of any PresetLayout; the tests use the toy
// table of preset_candidates.hpp, the plugin's report Brutalis's layout.

#pragma once

#include <anoesis_interop/anoesis_interop.hpp>

#include <juce_core/juce_core.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace anoesis::test::bank
{

namespace io = anoesis::interop;

inline constexpr std::size_t subBanks = 4;
inline constexpr std::size_t perSubBank = 128;
inline constexpr std::size_t slots = subBanks * perSubBank;

/// A bank: its own metadata, the sub-banks' names, and `slots` presets in
/// order (sub-bank k holds slots 128k to 128k + 127).
struct Bank
{
    std::string name;
    std::string author;
    std::string comment;
    std::array<std::string, subBanks> subBankNames;
    std::vector<io::Preset> presets;
};

/// `slots` presets at the layout's init patch, named "Init".
[[nodiscard]] Bank initBank(const io::PresetLayout& layout, std::string name);

/// What a bank load found. A refused bank has an error and nothing else.
struct BankLoad
{
    std::optional<Bank> bank;
    std::vector<std::size_t> refusedSlots; ///< presets refused, each left at "Init"
    std::size_t missing = 0;               ///< slots the bank didn't hold, at "Init"
    std::size_t unknown = 0;               ///< names the presets held that the layout doesn't know
    std::size_t newer = 0;                 ///< presets of a newer format, loaded as known
    std::vector<std::uint8_t> filled;      ///< per slot: 1 if the bank held it
    std::string error;                     ///< why the whole bank was refused
};

enum class Store : std::uint8_t
{
    inlineXml,
    archive,
    folder,
};

/// The bank file's root element and format in the prototype.
inline constexpr std::string_view bankRoot = "brutalis_bank";
inline constexpr int bankFormat = 1;
/// The largest bank file a load reads (512 presets of at most 16 KB).
inline constexpr std::size_t maxBankBytes = std::size_t{8} << 20U;

// Inline: one XML document.
//   <brutalis_bank format="1">
//     <meta name=… author=… comment=…/>
//     <sub_bank index="1" name="…">
//       <brutalis_preset format="1" slot="1"> (the preset's document) </…>
//       …
[[nodiscard]] std::string encodeInline(const io::PresetLayout& layout, const Bank& bank);
/// The same document as an element (for a session that embeds it); with
/// `only`, just the slots it marks (the rest are missing).
[[nodiscard]] std::unique_ptr<juce::XmlElement> inlineElement(const io::PresetLayout& layout, const Bank& bank,
                                                              std::span<const std::uint8_t> only = {});
/// Each preset read on its own through the preset codec: one it refuses
/// leaves its slot at "Init" and the others load. Text that isn't a bank
/// document (cut, damaged XML, the wrong root) refuses the whole bank.
[[nodiscard]] BankLoad decodeInline(const io::PresetLayout& layout, std::span<const char> bytes,
                                    std::span<const io::PresetMigration> migrations = {});
/// The same, from the bank's element (a session that embeds it).
[[nodiscard]] BankLoad decodeInlineElement(const io::PresetLayout& layout, const juce::XmlElement& root,
                                           std::span<const io::PresetMigration> migrations = {});

// Archive: a zip of `bank.xml` (the inline document's meta and sub-bank names,
// no presets) and `<k>/<nnn>.<ext>`, each a preset file as task 1 writes it.
[[nodiscard]] juce::MemoryBlock encodeArchive(const io::PresetLayout& layout, const Bank& bank,
                                              std::string_view extension);
[[nodiscard]] BankLoad decodeArchive(const io::PresetLayout& layout, std::span<const char> bytes,
                                     std::span<const io::PresetMigration> migrations = {});

// Folder: <dir>/bank.xml as above, and <dir>/<k> <sub-bank name>/<nnn> <name><ext>
// for each preset. Read back by the number before the first space; a file
// with no number takes the next free slot in its sub-folder, in natural
// order of the names.
bool writeFolder(const io::PresetLayout& layout, const Bank& bank, const juce::File& dir, std::string_view extension);
[[nodiscard]] BankLoad readFolder(const io::PresetLayout& layout, const juce::File& dir, std::string_view extension,
                                  std::span<const io::PresetMigration> migrations = {});

// ---------------------------------------------------------------------------
// The host's program list.

enum class HostList : std::uint8_t
{
    none,    ///< one program, the stub's: the host shows nothing to choose
    subBank, ///< 128: the current sub-bank's
    whole,   ///< 512: the whole bank
};

[[nodiscard]] int programCount(HostList list) noexcept;
/// The slot a host's program index selects, with sub-bank `current` shown.
[[nodiscard]] std::size_t slotOfProgram(HostList list, std::size_t current, int program) noexcept;
/// The host's program index for a slot; -1 if the list doesn't hold it.
[[nodiscard]] int programOfSlot(HostList list, std::size_t slot) noexcept;

// ---------------------------------------------------------------------------
// Browsing.

enum class Edge : std::uint8_t
{
    wrapBank,    ///< 512 → 1 and 1 → 512
    wrapSubBank, ///< within the current sub-bank
    stop,        ///< stays at the ends
};

/// The slot `step` (±1) from `slot`.
[[nodiscard]] std::size_t stepSlot(std::size_t slot, int step, Edge edge) noexcept;
/// Sub-bank `k` shown: the same program number in it.
[[nodiscard]] std::size_t subBankSlot(std::size_t slot, std::size_t k) noexcept;
/// The first slot whose preset has `name`, ignoring case; none if no preset does.
[[nodiscard]] std::optional<std::size_t> findByName(const Bank& bank, std::string_view name);

enum class Sort : std::uint8_t
{
    bytes,    ///< std::string's order: "B" before "a", "10" before "9"
    caseless, ///< case ignored: "a" with "A", "10" before "9"
    natural,  ///< case ignored, digits as numbers: "9" before "10" (JUCE's compareNatural)
};

[[nodiscard]] std::vector<std::string> sorted(std::vector<std::string> names, Sort sort);

/// Preset files' bytes loaded into consecutive slots from `first` (the
/// manual: several files selected at once, p. 12), stopping at the bank's
/// end. A refused file leaves its slot as it was and isn't counted.
struct FilesLoad
{
    std::size_t loaded = 0;
    std::size_t refused = 0;
    std::size_t dropped = 0; ///< past the bank's end
};
FilesLoad loadFiles(const io::PresetLayout& layout, Bank& bank, std::size_t first, std::span<const std::string> files);

} // namespace anoesis::test::bank
