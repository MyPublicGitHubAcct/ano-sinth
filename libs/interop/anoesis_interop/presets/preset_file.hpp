// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "../parameters/parameter_spec.hpp"
#include "../state/session_state.hpp"
#include "patch_load.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace anoesis::interop
{

/// A cell stored by key (a menu that isn't a host parameter, or a switch):
/// entry k's key is keys[k], and keys[0] is what an unknown key loads as
/// (its "-", None or off). Never empty.
struct PresetCell
{
    std::string name;
    std::vector<std::string> keys;
};

/// What a plugin gives the preset codec (docs/interop/preset-format.md#as-built):
/// the root element its files carry, the format version it writes, its rows
/// (each stored by ID as its host value, or a menu of names by its entry's
/// key) and its cells. The codec knows nothing about what they mean.
struct PresetLayout
{
    std::string root;
    int format = 1; ///< the format version this build writes
    std::vector<ParameterSpec> rows;
    /// Per row: a choice row's entries' keys in its order (stored by key), or
    /// empty (stored as its host value). Missing rows count as empty.
    std::vector<std::vector<std::string>> rowKeys;
    std::vector<PresetCell> cells;
};

struct PresetMetadata
{
    std::string name;
    std::string author;
    std::string category;
    std::string comment;
    std::string build; ///< the build that wrote the file
};

/// One preset: its metadata, and its patch (each row's host value, each
/// cell's entry).
struct Preset
{
    PresetMetadata meta;
    Patch patch;
};

/// One change in meaning: takes a document at format `to - 1` to `to`, run on
/// the document before it is read. A plugin keeps them, in any order; they
/// run in the order of `to`.
struct PresetMigration
{
    int to = 2;
    std::function<void(SessionState&)> step;
};

/// What a load found. A refused file has an error and nothing else counted.
struct PresetReport
{
    std::size_t unknown = 0;     ///< names and sections this build doesn't know, skipped
    std::size_t missing = 0;     ///< rows the file didn't hold, at their defaults
    std::size_t unknownKeys = 0; ///< keys this build doesn't know: a cell's at keys[0], a row's at its default
    int migrated = 0;            ///< migration steps run
    bool newer = false;          ///< written by a newer format: what this build knows was loaded
    std::string error;           ///< why the file was refused; empty if it loaded
};

struct PresetLoad
{
    std::optional<Preset> preset; ///< none if the file was refused
    PresetReport report;
};

/// The largest file a load reads; a larger one is refused unread.
inline constexpr std::size_t maxPresetBytes = std::size_t{1} << 20U;

/// The format's names, permanent once released (the plugin's tracked list
/// checks them).
namespace preset_names
{
inline constexpr std::string_view format = "format";
inline constexpr std::string_view meta = "meta";
inline constexpr std::string_view rows = "rows";
inline constexpr std::string_view menus = "menus";
inline constexpr std::string_view name = "name";
inline constexpr std::string_view author = "author";
inline constexpr std::string_view category = "category";
inline constexpr std::string_view comment = "comment";
inline constexpr std::string_view build = "build";
} // namespace preset_names

/// The fewest significant digits (1 to 9, the classic locale) that read back
/// to `v` through readNumberText(): 0.5 as "0.5", never "0.5000000000".
[[nodiscard]] std::string shortestNumberText(float v);
/// A number's text as a load reads it (JUCE's String::getDoubleValue(), as
/// the session's), as a float; none for text that isn't a number.
[[nodiscard]] std::optional<float> readNumberText(std::string_view text);

/// The init patch: every row at its default's host value, every cell at
/// entry 0.
[[nodiscard]] Patch presetDefaults(const PresetLayout& layout);

/// The preset as a document: `meta`, `rows`, `menus`, at the layout's format.
[[nodiscard]] SessionState presetDocument(const PresetLayout& layout, const Preset& preset);
/// The document as the file's text: XML under `root` with the version as its
/// `format`, one element per section and one attribute per entry, each on
/// its own line, LF line endings, UTF-8 with its header.
[[nodiscard]] std::string writePresetDocument(const SessionState& doc, std::string_view root);
/// The file's text as a document; none for bytes that aren't UTF-8 XML under
/// `root` with a `format`, ending with the root's end tag (so a cut file is
/// never read). Parsed from text alone, so no external entity is read.
[[nodiscard]] std::optional<SessionState> readPresetDocument(std::span<const char> bytes, std::string_view root);
/// The document through the migrations, then to a whole preset, or refused
/// (no format version, a row or menu twice, a row's value that isn't a
/// finite float, text that isn't UTF-8). Values outside 0-1 are clamped, a
/// stepped row's snapped to its steps.
[[nodiscard]] PresetLoad presetFromDocument(const PresetLayout& layout, SessionState doc,
                                            std::span<const PresetMigration> migrations);

/// The preset as one section under the layout's root, for a document that
/// holds presets (a bank's, a session's): its `format` entry, then the
/// document's sections as its children. writePresetDocument() of the same
/// preset is this section as XML.
[[nodiscard]] SessionSection presetSection(const PresetLayout& layout, const Preset& preset);
/// The section back, as presetFromDocument() reads a document. Refused: a
/// section under another name, or with no `format`. Other entries of its
/// own (a bank's `slot`) are skipped.
[[nodiscard]] PresetLoad presetFromSection(const PresetLayout& layout, const SessionSection& section,
                                           std::span<const PresetMigration> migrations = {});

/// presetDocument() then writePresetDocument().
[[nodiscard]] std::string encodePreset(const PresetLayout& layout, const Preset& preset);
/// A file's bytes to a preset: refused if empty, larger than maxPresetBytes,
/// not a document, or refused by presetFromDocument(). Never a preset in
/// part: a refused file loads nothing.
[[nodiscard]] PresetLoad decodePreset(const PresetLayout& layout, std::span<const char> bytes,
                                      std::span<const PresetMigration> migrations = {});

/// A preset's name as a file name every desktop system accepts: JUCE's
/// File::createLegalFileName() characters removed, control characters as
/// spaces, leading dots, trailing dots and spaces dropped, Windows' device
/// names (CON, COM1...) prefixed with '_', at most 100 bytes of UTF-8 cut at
/// a character's start; `fallback` if nothing is left. Without its
/// extension.
[[nodiscard]] std::string safeFileName(std::string_view name, std::string_view fallback);

} // namespace anoesis::interop
