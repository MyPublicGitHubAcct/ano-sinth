// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The preset format's candidates (M1.10 task 1, stage 1;
// docs/interop/preset-format.md): one preset in a file, generic over a
// plugin's layout (its rows as ParameterSpecs, its menus' keys, its cells),
// so the same codec runs on a toy table here and on Brutalis's table in
// tests/plugin/preset_candidates.hpp.
//
// A preset is encoded in two steps: the preset becomes a document (sections
// of named entries, the session's SessionState), and the document becomes
// bytes in an encoding. A load runs them backwards, with the format's
// migrations run on the document between them.
//
// Axes (the expected recommendation first):
// - the encoding: XML (one element per section, one attribute per entry, one
//   entry per line, JUCE's numbers), JSON (JUCE's writer, an object per
//   section), binary (a juce::ValueTree, names kept, doubles exact), or
//   positional (Sylenth1's kind: a header and one float per row in the
//   table's order, no names);
// - the units of a row: its host value (0-1, as the session stores it), the
//   host value plus the panel's text in a section the loader ignores, the
//   row's own range (a 0-10 knob's 0-10), or the panel's text (what the
//   LCD shows, read back through the row's parsing);
// - a number's text: the shortest (at most 9 significant digits, the classic
//   locale) that reads back to the same float through the loader's own
//   reading, or JUCE's (the float widened to a double, up to 17 digits);
// - a menu row (a choice) by its entry's key, or by its value in the units;
// - a known entry whose value is bad (not a number, not finite, an unknown
//   row key): the whole file refused, or that row at its default;
// - a file from a newer format: what this build knows loaded (reported as
//   newer), or refused.
// Tolerated without a step in every candidate: an unknown name ignored, a
// row the file doesn't hold at its default, a cell's unknown key at the
// cell's first entry (its "-"). Migrations are ordered steps on the
// document, each taking it to one format version.

#pragma once

#include <anoesis_interop/anoesis_interop.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace anoesis::test::preset
{

enum class Encoding : std::uint8_t
{
    xml,
    json,
    binary,
    positional,
};

enum class Units : std::uint8_t
{
    host,  ///< the host value, 0-1
    both,  ///< the host value, and the panel's text in a section ignored on load
    row,   ///< the row's own range
    shown, ///< the panel's text
};

enum class Numbers : std::uint8_t
{
    shortest, ///< the fewest digits that read back to the float
    juce,     ///< JUCE's text for the float widened to a double
};

enum class MenuRows : std::uint8_t
{
    key,   ///< the entry's key
    value, ///< the entry in the row's units
};

enum class BadValue : std::uint8_t
{
    reject,     ///< the whole file refused
    rowDefault, ///< that row at its default
};

enum class Newer : std::uint8_t
{
    loadKnown, ///< what this build knows, reported as newer
    refuse,
};

struct Settings
{
    Encoding encoding = Encoding::xml;
    Units units = Units::host;
    Numbers numbers = Numbers::shortest;
    MenuRows menus = MenuRows::key;
    BadValue bad = BadValue::reject;
    Newer newer = Newer::loadKnown;
    /// A file larger is refused unread.
    std::size_t maxBytes = std::size_t{1} << 20U;
};

/// A cell stored by key: a menu that isn't a host parameter, or a switch.
/// Entry k's key is keys[k]; keys[0] is what an unknown key loads as.
struct CellSpec
{
    std::string name;
    std::vector<std::string> keys;
};

/// What a plugin gives the codec.
struct Layout
{
    std::string root;
    int format = 1; ///< the format version this build writes
    std::vector<interop::ParameterSpec> rows;
    /// Per row: a choice's entries' keys, or empty (stored in its units).
    std::vector<std::vector<std::string>> rowKeys;
    std::vector<CellSpec> cells;
};

struct Metadata
{
    std::string name;
    std::string author;
    std::string category;
    std::string comment;
    std::string build; ///< the build that wrote it
};

struct Preset
{
    Metadata meta;
    interop::Patch patch; ///< rows as host values; cells as entry indices
};

/// The document between the bytes and the preset: the session's sections.
using Document = interop::SessionState;

/// One format change: takes a document at version `to - 1` to `to`.
struct Migration
{
    int to = 2;
    std::function<void(Document&)> step;
};

struct LoadReport
{
    std::size_t unknown = 0;     ///< names this build doesn't know, skipped
    std::size_t missing = 0;     ///< rows not in the file, at their defaults
    std::size_t unknownKeys = 0; ///< keys this build doesn't know
    std::size_t badValues = 0;   ///< values that weren't values (rowDefault)
    int migrated = 0;            ///< steps run
    bool newer = false;          ///< written by a newer format
    std::string error;           ///< why the file was refused
};

struct Loaded
{
    std::optional<Preset> preset;
    LoadReport report;
};

// The sections' and the metadata's names.
inline constexpr std::string_view metaSection = "meta";
inline constexpr std::string_view rowsSection = "rows";
inline constexpr std::string_view menusSection = "menus";
inline constexpr std::string_view shownSection = "shown";

/// The panel's text for a row's value (its own range): the row's text, or
/// its kind's (two decimals, On and Off, a choice's label), as
/// interop::Parameter shows it.
[[nodiscard]] std::string textOf(const interop::ParameterSpec& row, float value, const interop::RowValues& rows);
/// The panel's text read back to the row's value; none if unreadable.
[[nodiscard]] std::optional<float> parseOf(const interop::ParameterSpec& row, std::string_view text,
                                           const interop::RowValues& rows);

/// The fewest significant digits (1 to 9, the classic locale) that read
/// back to `v` through readNumber().
[[nodiscard]] std::string shortestText(float v);
/// A number's text as the loader reads it (JUCE's String::getDoubleValue(),
/// as the session's), as a float; none for text that isn't a number.
[[nodiscard]] std::optional<float> readNumber(std::string_view text);

[[nodiscard]] Document toDocument(const Layout& layout, const Preset& preset, const Settings& settings);
[[nodiscard]] std::string write(const Layout& layout, const Document& doc, Encoding encoding);
/// None for bytes that aren't a document of this encoding under the root.
[[nodiscard]] std::optional<Document> read(const Layout& layout, std::span<const char> bytes, Encoding encoding);
/// The document through the migrations, then to a whole preset or nothing.
[[nodiscard]] Loaded fromDocument(const Layout& layout, Document doc, const Settings& settings,
                                  std::span<const Migration> migrations);

[[nodiscard]] std::string encode(const Layout& layout, const Preset& preset, const Settings& settings);
[[nodiscard]] Loaded decode(const Layout& layout, std::span<const char> bytes, const Settings& settings,
                            std::span<const Migration> migrations = {});

/// The init patch: every row at its default's host value, every cell 0.
[[nodiscard]] interop::Patch defaults(const Layout& layout);
/// A patch on each row's steps and each cell's entries, drawn from `seed`.
[[nodiscard]] interop::Patch randomPatch(const Layout& layout, std::uint64_t seed);

/// Lines of `a` and `b` outside their longest common subsequence: what a
/// line diff of the two shows.
[[nodiscard]] std::size_t diffLines(std::string_view a, std::string_view b);

/// File names: JUCE's File::createLegalFileName(), and the candidate's rule
/// (JUCE's, plus control characters as spaces, leading dots, trailing dots
/// and spaces, Windows' reserved names, and a length in UTF-8 bytes), each
/// falling back to `fallback` when nothing is left.
[[nodiscard]] std::string juceFileName(std::string_view name);
[[nodiscard]] std::string safeFileName(std::string_view name, std::string_view fallback);

// ---------------------------------------------------------------------------
// The toy table: version 1, and version 2 with one change of each kind.

/// Version 1: rows `osc.level` (0-10), `osc.octave` (-2..2), `osc.wave` (3
/// entries in 8 host steps), `filter.cutoff` (0-1, 20 Hz x 1000^x),
/// `filter.on`, `fx.mix` (0-100 %), `amp.gain` (0-15, default 10, off the
/// host's grid), `env.a.attack`, `env.b.attack`; cells `mod.destination`
/// (none, pitch, cutoff), `mod.source` (none, velocity, lfo), `env.link`
/// (off, on).
///
/// Version 2: `osc.level` renamed `osc.volume`, `osc.detune` added after
/// it, `osc.octave` widened to -3..3, `osc.wave` given a fourth entry and 16
/// host steps, `filter.cutoff`'s law 10 Hz x 2000^x, `mod.destination` a
/// fourth entry (level).
[[nodiscard]] Layout toyLayout(int version);
/// filter.cutoff's Hz at a host value under each version's law.
[[nodiscard]] double toyCutoffHz(int version, double host);
/// The steps that take a version 1 document to version 2 in `units` and
/// `menus`: the rename always; the octave's range, the wave's host steps
/// and the cutoff's law only where the units store what they move.
[[nodiscard]] std::vector<Migration> toyMigrations(Units units, MenuRows menus);
/// The version 1 rows whose meaning a version 2 load didn't keep (the same
/// knob position, octave, entry or Hz, within the panel text's resolution),
/// by their version 1 IDs; the cells whose entry differs, by name.
[[nodiscard]] std::vector<std::string> toyChanged(const interop::Patch& v1, const interop::Patch& v2);

} // namespace anoesis::test::preset
