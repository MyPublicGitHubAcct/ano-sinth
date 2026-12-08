# The preset format: one preset in a file

M1.10 task 1 (D7): the file a Brutalis preset is saved in and loaded from, and the rules that keep every file loadable by every later build. This page covers:

- **Theory:** what a preset format must settle (the encoding, the numbers, the units, how entries are named, versioning and migration, tolerance, robustness, file names), each in general before this codebase.
- **The evidence:** Sylenth1's `.fxp` as a third-party template reads it, three open-source synths' formats, what JUCE 9.0.5's XML, JSON and `ValueTree` code does, and what the plugin already has (the session's codec, M1.9 task 4).
- **The prototype:** one generic codec with every candidate as a setting, on a toy table with a version 1 and a version 2, and on Brutalis's table and the plugin as built.
- **What it measured**, the **recommendations** for the project owner (four of them choices), **the project owner's decision**, what stage 2 needed, **as built**, and what this pushes on.

**Status:** done (2026-12-07). Stage 1 measured the candidates; the project owner chose every recommendation the same day ([the decision](#the-project-owners-decision-2026-12-07)); stage 2 built it ([as built](#as-built)).

## Theory

### What a preset is, and what it isn't

A preset is the sound: every control a user sets to make it, and nothing else. In Brutalis that is a `Patch` (M1.9 task 6, [locking.md](locking.md#as-built)): every row's host value and every patch cell (the 16 destination menus, the 4 misc source menus, the AmpEnv link's switch). It is what `PluginProcessor::patch()` returns and what `load()` takes. The rest of the plugin's state is not a preset's, and M1.9 has already placed it:

| State | Where it lives | Why not in a preset |
|---|---|---|
| Solo, Part select, the step page | the session (interface state) | Loading a preset must not silence a part or change the view (M1.4 task 5). |
| Master tuning, drift, the two oversampling factors | the session, a new instance's from the user's file | They belong to the instance and the project, not the sound (M1.9 task 4). |
| The locks | the session, a new instance's from the user's file | A lock is about loads, so a load can't carry one (M1.9 task 6). |
| The engine's seed | the session | It makes one instance's drift and noise repeatable, not a sound. |

To the sound a file adds **metadata**: the preset's name, and what helps people find and trust it (an author, a category, a comment, the build that wrote it).

### The encoding

Three families:

- **Text with names** (XML, JSON): every value is next to its name. A person can read a file, a diff shows what changed, a file can be repaired by hand, and a reader can skip what it doesn't know. Larger and slower than binary, but presets are small and loaded rarely.
- **Binary with names** (a tagged tree such as JUCE's `ValueTree`): compact and fast, still self-describing, unreadable without a tool.
- **Binary by position** (VST2's `.fxp`, Sylenth1's layout): one float per parameter in a fixed order. The smallest and fastest, and the most fragile: the order *is* the format, so adding or removing a parameter anywhere but the end changes what every later position means, and a reader must keep every old order to read old files.

Two properties decide most of the rest: **a damaged file must be detectable** (a truncated text document has no closing tag or brace; a binary one needs a length or a checksum), and **a value must come back exactly** (text must hold enough digits, and be read without the user's locale).

### Numbers in text

A float has at most 9 significant decimal digits that matter (`max_digits10`): 9 always come back to the same float, and many floats need fewer (0.5, 0.125). The **shortest** text that reads back is the most readable. A float widened to a double and printed as the double's shortest text (what JUCE writes) needs up to 17 digits, because the double's shortest text must identify the double, not the float. Text must also be written and read in the classic locale: "0,5" in a German locale is not a number to a reader in another.

### Units

What a stored value means:

- **The host value** (0–1): what the host stores and automates, and what the session stores. Exact on the way back, because it is what the plugin holds. It means nothing to a reader for a law-shaped row (a cutoff's 0.0977), and a change of the row's range or of a law-shaped row's law changes what an old file's value means.
- **The row's own range** (a 0–10 knob's 0–10, 0–100 %, a step's integer): readable for the linear rows, and a range change leaves it meaning the same knob position. It is one rounding away from the host value, so it doesn't always come back to the same host value.
- **The panel's text** (what the LCD shows: "632.46 Hz", "76.30 %"): the most readable, and the only one that keeps its meaning across a law change of a law-shaped row. It holds only the display's resolution, so it rarely comes back exactly.

A change of the *law behind a knob* (how a 0–10 Attack maps to seconds) is different: no stored unit sees it, because the knob's value is the same and only the sound moves. Keeping an old preset's sound across such a change needs a migration step that knows both laws, whatever the units.

### Naming entries

A value stored under a **name** (a parameter ID, a menu's key) survives reordering, insertion and removal: a reader takes the names it knows and ignores the others. A **menu** stored by its entry's position or host value breaks when an entry is inserted, or when the menu's host capacity changes; stored by a **key**, a short permanent name per entry, it survives both. Keys and IDs then become a permanent commitment, like the parameter IDs (M1.9 task 1), and live on a tracked list.

### Versioning and migration

A format version is a number in the file that says which rules wrote it. When the meaning of something stored changes, the version goes up by one and a **migration step** is written that rewrites a document of the old version into the new one. A load runs the steps from the file's version to the current one, in order, before it reads the values. Each step is small and permanent; together they let every old file load as it sounded.

What needs no step is decided once and for all: an unknown name is ignored (a newer file's), a missing one takes its default (an older file's), an unknown key takes the menu's neutral entry. With those rules a file from a **newer** build loads what this build knows, which is usually what the user wants; refusing it is the alternative.

### Robustness

A preset is input from anywhere: a download, a forum, a damaged disk. The loader must never crash, never allocate without bound, never read another file because the input asks it to, and never load part of a file. The usual attacks on XML parsers are entity expansion ("billion laughs"), external entities, and deep nesting. A loader is checked by **fuzzing**: mutate a valid file at random (flip bytes, cut it, insert, delete) thousands of times and require that each result is either refused or a whole, valid patch.

### File names

A preset's name becomes its file's name, so it must be made legal on every target: no path separators or reserved characters, no control characters, no leading dot (a hidden file on macOS and Linux), no trailing dot or space (stripped by Windows), none of Windows' device names (`CON`, `PRN`, `AUX`, `NUL`, `COM1`–`COM9`, `LPT1`–`LPT9`, with or without an extension), and a length within every file system's 255.

## The evidence

### Sylenth1

What is known of Sylenth1's preset file comes from a third-party binary template, Per Ivar Nerseth's [FXPSylenth1Preset.bt](https://github.com/perivar/AudioVSTToolbox/blob/master/PresetConverter/Assorted/FXPSylenth1Preset.bt) (revision 1.3), already cited in inventory §6, §9 and §17. Read for this task (2026-12-07), as design evidence only; the clean room keeps its layout out of ours, and no Sylenth1 file is read.

- **The container is VST2's.** A big-endian `CcnK` header, then `FxCk` (a preset of floats), `FPCh` (a preset as an opaque chunk), `FxBk` or `FBCh` (a bank), the plug-in's ID `syl1`, and a 28-character name (36 in the bank's entries). No author, category or comment.
- **The contents are positional.** About 240 fields per preset, nearly all 32-bit floats in little-endian order, menus and switches included (a menu's entries are float bit patterns: `Part_A` 0, `Part_B` 1.0). The fields run in roughly alphabetical order of their names.
- **The version chooses the layout.** The template recognises 2011, 2202 and 2211 and branches on each: 2202 and 2211 add `ZEQMode` after the rest. An unknown version reads nothing. Each new field went **at the end**, the only place a positional format can grow.
- **The preset holds Solo and Part select** (`Solo`, `YPartSelect`), and nothing for v3's later options (the AmpEnv link, locking, master tuning, oversampling, drift: §17).
- **A change of meaning was handled globally, not per file.** v3.029 removed negative volume modulation, with "a legacy option" that keeps the v2 engine's behaviour; the developer's fix for an old project whose patches were silent under v3 was `useV2Engine="1"` in the global `Settings.xml` (§17, the state outside presets). That switch changes every project, not just the old one: the file carried no version that could have told the engine which rule it was written for.

### Other products (design evidence)

Read in their sources (2026-12-07):

| | [Surge XT](https://github.com/surge-synthesizer/surge/blob/main/src/common/SurgePatch.cpp) | [Vital](https://github.com/mtytel/vital/blob/main/src/common/load_save.cpp) | [Dexed](https://github.com/asb2m10/dexed/blob/master/source/PluginData.cpp) |
|---|---|---|---|
| Encoding | XML (`<patch revision=…>`) in a small binary wrapper with wavetables | JSON | DX7 sysex, binary |
| Names | each parameter by its storage name | each control by name | by position (the DX7's) |
| Version | one integer, `ff_revision` (31), each bump commented in the source | the synth's version string, compared component by component | none; old projects read, newer ones can't be |
| Migration | ordered `if (revision < N)` blocks in the loader: "The Great Filter Remap" (`< 15`), LFO sustain (`< 2`), sine shapes (`<= 27`) | ordered `compareVersionStrings(version, "X.Y.Z") < 0` blocks, each renaming or rescaling (0.3.0 renames a destination; 0.6.7 a chorus control) | — |
| Unknown / missing | unknown elements never read; a missing parameter keeps its value; unknown modulation routes dropped with an error | unknown keys ignored; missing ones at the default; unknown modulations skipped | — |
| Newer file | an error dialog ("Certain features of the patch will not be available"), then loaded | refused if major.minor is newer | refused |
| Metadata | name, category, comment, author, license, tags | name, author, comments, style, macro names | the voice name |

Both text formats name every value and migrate by **ordered steps keyed on a version**. They differ on a newer file: Surge loads it with a warning, Vital refuses it.

### JUCE 9.0.5

Read in `external/JUCE`:

- **Numbers.** `XmlElement::setAttribute(name, double)` and `JSON::toString` both write through `serialiseDouble()` (juce_String.cpp), the double's shortest text: a float widened to a double comes back exactly but takes up to 17 digits (`0.09774762392044067`). `String::getDoubleValue()` reads it back; over a million random host values it read the shortest float text back exactly too (the prototype's test).
- **XML text.** `XmlElement::TextFormat` defaults to `"\r\n"` line endings and wraps attributes when a line passes 60 characters (`writeElementAsText`); with `lineWrapLength = 0` every attribute after the first goes on its own line.
- **XML parsing is bounded.** `XmlDocument` rejects elements nested deeper than 256 and entities nested deeper than 40 or expanding past 100 times the document (`XmlParsingLimits`). External entities are fetched only through an input source the caller supplies with `setInputSource()`; neither `parseXML(String)` nor `XmlDocument(File)` does. Inside an **attribute**, a DTD entity isn't expanded at all: `&j;` reads as `j` (the prototype's hostile test), so a billion-laughs or external-entity file loads harmlessly as text.
- **JSON.** `JSON::parse` caps nesting at 256 (`JSONParsingLimits`). Its multi-line writer uses `"\r\n"`. Writing 220 properties into one `DynamicObject` costs 1.5 ms (table 1): `NamedValueSet::set` searches the set on every insertion.
- **`ValueTree::readFromStream` reads damaged data in part.** On a corrupt count or name it asserts (`jassertfalse`, "trying to read corrupted data!") and **returns the tree read so far**. Cut a binary preset short and it loads as a valid tree with fewer properties.
- **`File::createLegalFileName`** removes `"#@,;:<>*^|?\/` and limits the name to 128 characters. It keeps control characters, leading and trailing dots, and Windows' device names (table 6).
- **`copyXmlToBinary`**, the session's wrapper (M1.9 task 4), writes the XML on one line after a magic number and a length: right for a host's opaque chunk, wrong for a file people read.

### The plugin as built

- The **session** ([session-state.md](session-state.md#as-built)) is already sections by name: each row by ID as its host value, the 20 menus and the link by key under their session names, through `SessionState` and XML. A preset's rows and menus are the same entries.
- **Keys exist for 3 of the 19 menu rows**: the arpeggiator's modes and velocity modes, and the distortion's types (M1.6 and M1.7 asked for them). The other 15 (the oscillators' and LFOs' waveforms, the filters' inputs, types and slopes, the portamento mode, the chorus's and EQ's modes) are stored by host value in the session. The phaser's LFO rate is a position in the LFO's note list, not a menu of names.
- The **load** is M1.9 task 6's `load()`, one whole patch over the locks; the **AmpEnv link** ([amp-envelope-link.md](amp-envelope-link.md#what-this-pushes-on)) leaves the rule for a file with the link on and A ≠ B to the loader: part A wins (AL6).

## The prototype

One codec, generic over a plugin's layout, with every candidate a setting. A preset becomes a **document** (the session's `SessionState`: sections of named entries), and the document becomes bytes in an encoding; a load runs backwards, with the migrations run on the document in between. The same code runs on a toy table and on Brutalis.

| Axis | Candidates (the expected recommendation first) |
|---|---|
| The encoding | **XML**: one element per section, one attribute per entry, one entry a line, LF; **JSON**: JUCE's writer, an object per section; **binary**: a `ValueTree`; **positional**: a header and one float per row in the table's order |
| Numbers | **shortest**: the fewest digits (1–9, classic locale) that read back to the float through the loader's own reader; **JUCE's**: the float widened to a double |
| Units | **host value**; **host value + panel text** (a `shown` section the loader ignores); **the row's own range**; **the panel's text**, read back through the row's parsing |
| Menu rows | **by key**; **by value** in the units |
| A bad value | **refuse the file**; **that row at its default** |
| A newer format | **load what is known**, reported as newer; **refuse** |
| (Brutalis) the link on with A ≠ B | **part A wins** in the patch built; **as stored** |

Tolerated in every candidate without a step: an unknown name or section ignored and counted, a row the file lacks at its default, a cell's unknown key at its first entry (None, or the link off), a menu row's unknown key at the row's default, a value outside 0–1 clamped. Refused in every candidate: no format version, more than 1 MiB, text that isn't UTF-8, a row or menu twice.

**The toy table** ([preset_candidates.hpp](../../tests/interop/preset_candidates.hpp)) has nine rows of every kind (a 0–10 knob, a stepped octave, a menu of three entries in eight host steps, a 0–1 cutoff shown in Hz, a toggle, a percentage, a 0–15 knob with a default off the host's grid, an envelope pair) and three cells. Its **version 2** makes one change of each kind: `osc.level` renamed `osc.volume`, `osc.detune` inserted after it, the octave widened from ±2 to ±3, the menu given a fourth entry and 16 host steps, the cutoff's law changed from 20 Hz × 1000ˣ to 10 Hz × 2000ˣ, a fourth destination. `toyMigrations()` writes, for each candidate, the steps it needs; `toyChanged()` says which v1 rows a v2 load didn't keep (the same knob, step, entry or Hz, within the panel's resolution).

**Brutalis's layout** ([preset_file_candidates.hpp](../../tests/plugin/preset_file_candidates.hpp)) is the real table (`parameterSpecs()`, with each row's text and parsing), the 3 existing menu keys and 15 **provisional** ones, and the 21 patch cells by their session names and keys. It saves from `PluginProcessor::patch()` and loads through `load()`, both unchanged.

**The tests** ([preset_candidates_test.cpp](../../tests/interop/preset_candidates_test.cpp), `[preset]`, 14 cases; [preset_file_candidates_test.cpp](../../tests/plugin/preset_file_candidates_test.cpp), `[plugin][preset]`, 6 cases):
- host values come back to the bit in XML, JSON and binary, with either numbers and menus either way, and the metadata as written (a comment with a newline, `&`, `<`, quotes and `é`); positional too; the row's units and the panel's text don't always;
- the shortest text reads back to the float for a million random host values and the extremes;
- the tolerance: an unknown row, a missing row, an unknown key in a menu row and in a cell, an unknown section; a bad value (`abc`, `inf`, `1e400`, empty, `NaN`) refused, or that row at its default; a row or menu twice refused; a newer format loaded and reported, or refused;
- version 1 files in version 2: with its steps every candidate keeps every row; without them the rename loses a row in every candidate; the positional file is read at the wrong rows;
- 2,000 mutations per encoding, each refused or loaded whole; a cut loads only in binary; hostile text (5,000 nested elements, a billion-laughs DTD, an external entity, non-UTF-8 bytes, 2 MiB, nothing) refused or loaded harmlessly;
- file names: JUCE's rule keeps `CON`, `Pad.`, `.hidden` and control characters; the candidate's rule doesn't, cuts at 100 bytes on a character's start, and falls back to "Preset";
- Brutalis: every menu row keyed (18), keys valid and unique; the whole patch exact; a preset saved by one instance and loaded into another plays as the original, to the bit; the link's two rules; a load leaves Solo, Part select, the step page, the settings, the locks and the seed alone, and a locked row keeps its value; 300 mutated files on a live instance either load whole or change nothing.

The report ([preset_report.cpp](../../tests/plugin/preset_report.cpp), hidden, `[preset-report]`, relwithdebinfo) prints the tables below.

## What it measured

### Table 1: the encodings, the full patch (220 rows, 21 cells; host values, menus by key; median of 15, µs)

| Encoding | Numbers | Bytes | Gzipped | Lines | Save (µs) | Load (µs) | Rows not exact (of 220 × 100 patches) | Diff, one knob (lines) | Diff, one menu (lines) |
|---|---|---|---|---|---|---|---|---|---|
| XML | shortest | 8814 | 2261 | 251 | 520 | 293 | 0 | 2 | 2 |
| XML | JUCE's | 10131 | 3015 | 251 | 182 | 283 | 0 | 2 | 2 |
| JSON | JUCE's | 9537 | 2885 | 256 | 1517 | 156 | 0 | 2 | 2 |
| binary (ValueTree) | JUCE's | 6921 | 2173 | — | 69 | 166 | 0 | binary | binary |
| positional (floats in order) | floats | 992 | 754 | — | 25 | 45 | 0 | binary | binary |

- **Every encoding is exact.** 0 of 22,000 host values differ, in each.
- **Size and time don't decide it.** The largest file is 9 KB and the slowest load 0.3 ms, on the message thread, for an action a user takes by hand. A bank of 512 (task 2) would be 4.5 MB of XML, or about 1.2 MB gzipped.
- **The shortest numbers make XML 13% smaller and every value readable** (`0.097747624` against `0.09774762392044067`, table 2b), for 0.34 ms more per save: the writer tries 1 to 9 digits and reads each back.
- **A text file's diff is the change.** One knob or one menu moved is two lines (the old and the new), in XML and JSON, because each entry has its own line.
- **JSON saves slowly** (1.5 ms) because of `DynamicObject`'s insertion, and quotes the shortest numbers as strings if it uses them; it has no advantage over XML here.

### Table 2: the units, XML, the full patch over 100 random patches

| Units | Bytes | Rows ever not exact (of 220) | Values not exact (of 22,000) | Largest error, row's units | Worst row |
|---|---|---|---|---|---|
| host value | 8814 | 0 | 0 | 0.000000 | — |
| host value + panel text | 15919 | 0 | 0 | 0.000000 | — |
| row's own range | 8446 | 102 | 1808 | 0.000002 | fx.comp.threshold |
| panel text | 8072 | 115 | 11498 | 0.033241 | fx.delay.time_l |

### Table 2b: one row as each candidate writes it (XML)

| Units | `filter.a.cutoff` | `lfo.1.rate` (Sync off) | `osc.a1.wave` | `fx.delay.feedback` |
|---|---|---|---|---|
| host value | `0.097747624` | `0.53795284` | `pulse` | `0.76302487` |
| host value, JUCE's numbers | `0.09774762392044067` | `0.5379528403282166` | `pulse` | `0.7630248665809631` |
| row's own range | `0.97747624` | `0.53795284` | `pulse` | `76.30249` |
| panel text | `0.98` | `4.110 Hz` | `pulse` | `76.30 %` |
| (menu rows by value, host units) | | | `0.2` | |

### Table 2c: Brutalis's rows by what a change of law or range would move

| Rows | Count | With a placeholder law, range or default | A step needed, in host values / own range / panel text |
|---|---|---|---|
| knobs shown linearly (0-10, %, dB, degrees) | 102 | 47 | for a range: yes / no / no. For the law behind the knob (seconds from 0-10): none keeps the sound without one |
| law rows (0-1, shown in Hz, ms, a ratio or a note value) | 13 | 6 | for the law: yes / yes / no |
| stepped | 48 | 1 | for a range: yes / no / no |
| toggles | 38 | 1 | — |
| menus | 19 | 1 | for a capacity: yes / no / no; by key, no |

- **Only host values meet the invariant** that a round trip is exact to the bit (PLAN.md, M1.10). In the row's own range 1,808 of 22,000 values (102 rows) come back a rounding off; the error is at most 2·10⁻⁶ of the knob, inaudible, but a saved and reloaded preset would no longer equal itself, and Reset (task 4) compares with it. The panel's text is off on 11,498 values, by up to 0.033 ms of the delay's time.
- **Adding the panel's text beside the host value** makes the file readable for a person and costs 81% more bytes; the loader ignores the text, so an edit to it would silently do nothing.
- **What a later change costs depends on the units** (table 2c). Of the 56 rows still carrying a placeholder, 47 are linear knobs, most waiting on the law *behind* the knob (E1's envelope times, X2's mix): no units keeps their sound across such a change. The 6 law rows' placeholders (the LFO's rate L6, S1's note list) need a step in host values or the row's range and none in panel text. One stepped row (Bend Range, K13's lower end) needs a step in host values only.

### Table 3: a version 1 file loaded by version 2 (the toy table; 30 random patches; rows or cells whose meaning changed)

| Units | Menu rows | Without steps: what changes | Steps the migration needs | With them |
|---|---|---|---|---|
| host value | by key | filter.cutoff, osc.level, osc.octave | rename, octave range, cutoff law | 0 changed |
| host value | by value | filter.cutoff, osc.level, osc.octave, osc.wave | rename, octave range, wave steps, cutoff law | 0 changed |
| host value + panel text | by key | filter.cutoff, osc.level, osc.octave | rename, octave range, cutoff law | 0 changed |
| host value + panel text | by value | filter.cutoff, osc.level, osc.octave, osc.wave | rename, octave range, wave steps, cutoff law | 0 changed |
| row's own range | by key | filter.cutoff, osc.level | rename, cutoff law | 0 changed |
| row's own range | by value | filter.cutoff, osc.level | rename, cutoff law | 0 changed |
| panel text | by key | osc.level | rename | 0 changed |
| panel text | by value | osc.level | rename | 0 changed |
| positional (host) | by value | 8 of 12 | every old layout kept to name the positions | — |

- **Every named candidate keeps every row with its steps.** They differ only in how many steps a change needs: host values need one for each range and law change, the row's range for each law change, the panel's text only for renames.
- **Menus by key need no step when a menu grows**, in any units. By value in host units, the fourth entry and 16 host steps move every entry (k/7 to k/15).
- **The inserted row is free for every named candidate** (`osc.detune` took its default) and breaks the positional file: 8 of its 12 rows and cells read the wrong position.

### Table 4: mutated files, Brutalis's layout (4000 each: a quarter each of byte flips, cuts, insertions, deletions)

| Encoding | Refused | Loaded as written | Loaded, another patch | Cuts loaded in part | Not whole | Crashes |
|---|---|---|---|---|---|---|
| XML | 3218 | 168 | 614 | 0 | 0 | 0 |
| JSON | 3301 | 137 | 562 | 0 | 0 | 0 |
| binary (ValueTree) | 817 | 157 | 3026 | 879 | 0 | 0 |
| positional (floats in order) | 3081 | 69 | 850 | 0 | 0 | 0 |

- **No encoding crashed, and every load was a whole patch** (every row in 0–1, every cell an entry).
- **XML and JSON refuse every cut** (a truncated document has no closing tag or brace), and refuse 80% of all mutations. The 15% that load as another patch changed a digit or a key into another valid one: no format without a checksum can tell, and a checksum would refuse every hand edit.
- **Binary loads 879 of 1000 cuts in part**: JUCE's `ValueTree` returns what it read before the damage, the rest of the rows then at their defaults. It also asserts in a debug build on every corrupt read. It breaks the invariant that a file never loads in part.
- **Positional refuses cuts** only because the prototype checks the counts against the size; a flipped float is a valid float, so 21% load as another patch.

### Table 5: what a load tolerates and what it refuses (XML, host values, menus by key)

| File | Refuse bad values | Bad value at its default |
|---|---|---|
| as written | loaded | loaded |
| a row this build doesn't know | loaded, 1 unknown | loaded, 1 unknown |
| a row missing (an older build's) | loaded, 1 missing | loaded, 1 missing |
| a destination's key unknown | loaded, 1 unknown keys | loaded, 1 unknown keys |
| a wave's key unknown | loaded, 1 unknown keys | loaded, 1 unknown keys |
| a section unknown | loaded, 1 unknown | loaded, 1 unknown |
| a newer format (2) | loaded, newer | loaded, newer |
| no format version | refused (no format version) | refused (no format version) |
| a value `abc` | refused (a bad value: filter.a.cutoff) | loaded, 1 bad |
| a value `1e400` | refused (a bad value: filter.a.cutoff) | loaded, 1 bad |
| a value `1.5` (out of range) | loaded | loaded |
| a value `-0.25` (out of range) | loaded | loaded |

- The counts are the load's report, so a GUI can say "3 settings this version doesn't know were skipped" or "saved by a newer Brutalis".
- An out-of-range value is clamped, not refused: it is what a hand edit or a future range would write, and the clamped value is still the nearest the knob can hold.

### Table 6: a preset's name as a file name

| Name | JUCE's `createLegalFileName()` | The candidate's rule |
|---|---|---|
| `Warm Pad` | `Warm Pad` | `Warm Pad` |
| `Bass: 303/Acid?` | `Bass 303Acid` | `Bass 303Acid` |
| `CON` | `CON` | `_CON` |
| `lpt1.old` | `lpt1.old` | `_lpt1.old` |
| `.hidden` | `.hidden` | `hidden` |
| `Pad...` | `Pad...` | `Pad` |
| `Tab\x09here` | `Tab\x09here` | `Tab here` |
| `???` | `` | `Preset` |
| `éééééééééééééééééé… (160 bytes)` | `éééééééééééééééééé… (160 bytes)` | `éééééééééééééééééé… (100 bytes)` |

- JUCE's rule leaves six of the nine names a file Windows refuses, hides, renames or can't create, and returns an empty name for `???`.

### The init patch's file, as the recommendation writes it (its first lines)

```xml
<?xml version="1.0" encoding="UTF-8"?>

<brutalis_preset format="1">
  <meta name="Init"
        author=""
        category=""
        comment=""
        build="0.1.0"/>
  <rows osc.a1.wave="saw"
        osc.a1.voices="0.125"
        osc.a1.octave="0.5"
        osc.a1.note="0.5"
        osc.a1.fine="0.5"
        osc.a1.volume="1"
        osc.a1.pan="0.5"
        osc.a1.detune="0"
…
```

## What the build found

- **JUCE's `ValueTree` reads damaged data in part** (table 4), and asserts in debug, so a fuzzed binary loader stops in a debugger. The first version of the fuzz test counted only whether a load was a *valid* patch, and binary passed: a cut file is a valid patch with the rest at its defaults. The test now compares a cut file's load with the original, and requires that only binary loads cuts in part.
- **A cut that removes only the trailing newline isn't a load in part.** The truncation check first failed XML for it; a load that equals the original is no partial load.
- **JUCE doesn't expand entities in attributes.** The hostile test expected a billion-laughs file to be refused and it loaded, with the name `j`: the DTD is parsed but `&j;` in an attribute reads as its own name. Harmless, and recorded as the test's expectation.
- **JUCE's text is CRLF by default**, in both the XML and the JSON writer. A file written that way diffs badly in git on macOS and Linux; the prototype writes LF.
- **A dropped control character joins words**: the first rule turned `Tab\there` into `Tabhere`. It now makes each one a space.

## Recommendations

| # | Question | Recommendation | Why | Alternatives | Settled by |
|---|---|---|---|---|---|
| 1 | **The encoding** | **XML**, written as text: one element per section, one attribute per entry on its own line, LF line endings, UTF-8 with its header. *A choice for the owner.* | Exact (table 1); readable, and a diff is the change (2 lines a knob); every cut refused and no crash in 4,000 mutations (table 4); JUCE's parser bounded (depth, entities, no external files); the session's own encoding and document type, so the session can embed a preset unchanged (task 2, SS4). | JSON: as good on every test, slower to save (1.5 ms), quotes the shortest numbers, and a second codec beside the session's. Binary (`ValueTree`): loads cut files in part (879 of 1000). Positional: breaks on any inserted row (table 3), needs every old layout. | — |
| 2 | **Numbers** | **The shortest text that reads back to the float** (1 to 9 significant digits, the classic locale), checked at save against the loader's own reader. | 13% smaller; every value readable (`0.097747624`); exact for a million random values. 0.34 ms more per save. | JUCE's (the double's text, up to 17 digits): exact, unreadable. | — |
| 3 | **The units** | **The host value** (0–1), as the session stores it. *A choice for the owner.* | The only exact candidate (table 2): a saved and reloaded preset equals itself, which Reset and the corpus test need; the same numbers as the session and the host's lanes. Each range or law change gets a migration step, tested by the corpus. | The row's own range: readable for linear knobs, a range change free, 1,808 values off. The panel's text: the most readable, a law change free, 11,498 values off by up to 0.033 ms. Host value + panel text: exact and readable, 81% larger, and an edit to the text would do nothing. | — |
| 4 | **The menu rows** | **By key**, all 18 that are menus of names: the 15 new keys (below) added to `menu_keys.txt` in stage 2, permanent once released. The phaser's LFO rate stays a host value (a position in the note list; S1 may lengthen the list, which would then need a step). | A menu that grows (the five extensible ones, Phase 2) or changes capacity needs no step (table 3), as the modulation menus already are. | By host value: a step for every capacity change and every insertion. | — |
| 5 | **The cells** | The 20 modulation menus and the AmpEnv link **by key under their session names** (`mod.lfo_1.destination_1="filter.cutoff.ab"`, `amp_env.link="on"`). | The session's names and keys, already permanent (M1.9 task 4, task 7). | — | — |
| 6 | **What a preset holds** | `format` on the root; `meta`: name, author, category, comment, and the build that wrote it; `rows`: every row by ID; `menus`: the 21 cells. **Not** the interface state, the instance's settings, the locks or the seed. | A preset is the sound (M1.9's placements). The build says who wrote a file when one misbehaves. | Solo and Part select in the preset, as Sylenth1's v2 file holds them: decided against in M1.4 task 5 (PF1 checks what Sylenth1 does with them). | PF1 |
| 7 | **Versioning and migration** | One integer, `format`, starting at 1. A **step for each change in meaning**, run in order on the document before it is read: a renamed row or key, a range change, a law row's law change, a lengthened note list; a change of the law behind a knob gets a step only if the owner decides old presets must keep their sound (M1.13 decides those laws). **Without a step:** unknown names and sections skipped and counted; a missing row at the init patch's value; a cell's unknown key as "-" (None, or the link off); a menu row's unknown key at the row's default; a value outside 0–1 clamped. | Table 3: every named candidate keeps every row with its steps; the tolerances agree with the session's ("M1.10's rule": a menu it doesn't know at None). The same shape as Surge's and Vital's. | A version string (Vital's); steps keyed on the build rather than the format. | — |
| 8 | **A newer format** | **Load what this build knows**, and report it as newer, so the GUI can say so. Nothing is refused for its version. | The invariant (PLAN.md): "A file from a newer build loads what this build knows." Surge does the same, with a warning. | Refuse it (Vital, for a newer major.minor). | — |
| 9 | **A bad value** | **Refuse the whole file**, with the reason, and change nothing: text that isn't a number, not finite or past a float's range, a row or menu twice, text that isn't UTF-8, no format version, more than 1 MiB. *A choice for the owner.* | A file that holds a non-number was damaged or mis-edited; loading the rest at the defaults would change the sound silently and break "never loads in part". | That row at its default and the rest loaded, with the count reported (Surge-like). | — |
| 10 | **Robustness** | The file read whole (at most 1 MiB) before parsing, UTF-8 checked, parsed from text with JUCE's `parseXMLIfTagMatches` (no input source, so no external entity); a fuzz test of every format version in the suite. | Table 4: no crash, nothing in part; table 5. | — | — |
| 11 | **The loader's rules** | The AmpEnv link's **part A wins**, applied in the patch the loader builds (B's four amp envelope rows take A's when the file has the link on); then **one `load()`**. | AL6, decided in M1.4 task 6; a load mirrors nothing (M1.9 task 7), so it must be the loader's. Tested to the bit. | As stored: the pair stays apart until the next edit. | — |
| 12 | **The file** | The extension **`.brutalis`**, the root element `brutalis_preset`; the file named after the preset by the candidate's rule (table 6: JUCE's characters removed, control characters spaces, leading dots and trailing dots and spaces dropped, Windows' device names prefixed with `_`, at most 100 bytes on a character's start, "Preset" if nothing is left). *A choice for the owner.* | The product's name, as Vital's `.vital`; the root element is the real check, so a renamed file of another kind is refused. Table 6. | `.brpreset`, `.bru`. JUCE's `createLegalFileName()` alone (table 6). | — |
| 13 | **The codec's split** | **`libs/interop`**: the preset layout (root, format, the rows' specs, the menu rows' keys, the cells' names and keys), encoding and decoding to a patch, metadata and a load report, the migration steps' type and their runner, the shortest numbers, the file-name rule. **`plugin/`**: Brutalis's layout (its root, keys and names), its migration list (empty at format 1), the link's rule, the extension, and the processor's `savePreset()` and `loadPreset()`. | The invariant that `libs/interop` knows nothing about Brutalis; the prototype's codec is already generic and runs on the toy table. | The link's rule in `libs/interop` as a generic "pairs equal when a cell is on": possible, but one plugin needs it. | — |
| 14 | **The corpus** | `tests/golden/presets/format-1/`: files written by the stage-2 build (the init patch, random patches over every row's range, every menu entry, the link on with A ≠ B, every tolerance case), each with the patch it must load to, every host value to the bit, checked in every later build. Never regenerated. | The invariant that compatibility is permanent. | — | — |

**The 15 provisional keys** (stage 2 puts them on the tracked list; the owner may rename any before they are released):

| Menu rows | Keys, in the menu's order |
|---|---|
| `osc.*.wave` (4) | `sine`, `saw`, `triangle`, `pulse`, `hpulse`, `qpulse`, `trisaw`, `noise` |
| `lfo.*.wave` (2) | `sine`, `saw`, `ramp`, `triangle`, `pulse`, `hpulse`, `qpulse`, `trisaw`, `lorenz`, `sample_hold`, `smooth` |
| `filter.*.input` (2) | `own`, `both`, `none` |
| `filter.*.type` (2) | `bypass`, `lowpass`, `bandpass`, `highpass` |
| `filter.*.slope` (2) | `db12`, `db24` |
| `voice.portamento_mode` | `slide`, `normal` |
| `fx.chorus.mode` | `single`, `dual` |
| `fx.eq.mode` | `one_pole`, `two_pole` |

## The project owner's decision (2026-12-07)

The project owner chose every recommendation ("do every recommendation"; Decisions log), the four choices included:
- **The encoding (1): XML**, the session's document type, written as text: one element per section, one attribute per entry on its own line, LF line endings, UTF-8 with its header.
- **Numbers (2): the shortest text that reads back to the float**, 1 to 9 significant digits in the classic locale, checked at save against the loader's own reader.
- **The units (3): the host value** (0–1). A change of a row's range or a law row's law gets a migration step and a corpus file.
- **The menu rows (4): by key**, all 18 menus of names, with the 15 provisional keys as listed above, added to the tracked list in stage 2 and permanent once released. The phaser's LFO rate stays a host value.
- **The cells (5):** the 20 modulation menus and the AmpEnv link by key under their session names.
- **What a preset holds (6):** `format`; `meta` (name, author, category, comment, build); `rows`; `menus`. Not the interface state, the instance's settings, the locks or the seed.
- **Versioning and migration (7):** an integer `format` starting at 1; an ordered step for each change in meaning; unknown names and sections skipped and counted, a missing row at the init patch's value, a cell's unknown key as "-", a menu row's unknown key at the row's default, a value outside 0–1 clamped.
- **A newer format (8):** what this build knows is loaded, and the load is reported as newer.
- **A bad value (9): the whole file refused**, with the reason, and nothing changed: a non-number, a value not finite or past a float's range, a row or menu twice, text that isn't UTF-8, no format version, more than 1 MiB.
- **Robustness (10):** read whole, at most 1 MiB, UTF-8 checked, parsed from text with no input source; a fuzz test of every format version.
- **The loader's rules (11): part A wins** for the AmpEnv link, in the patch the loader builds, then one `load()`.
- **The file (12): `.brutalis`**, the root `brutalis_preset`, the file named by the candidate's rule (table 6).
- **The codec's split (13):** the generic codec in `libs/interop`; Brutalis's layout, migrations (none at format 1), link rule, extension and the processor's `savePreset()` and `loadPreset()` in `plugin/`.
- **The corpus (14):** `tests/golden/presets/format-1/`, written by the stage-2 build, never regenerated.

The prototype's `Settings{}` defaults already are these choices, so they don't change.

## What stage 2 needed

- **`libs/interop`** (a new `presets/preset_file.hpp/.cpp`, beside `patch_load`): `PresetLayout`, `PresetMetadata`, `encodePreset()` to text and `decodePreset()` to a `PresetLoad` (the patch, the metadata, the report: unknown, missing, unknown keys, steps run, newer, the error), `PresetMigration` and the runner, `shortestText()`, `safeFileName()`; the session's `SessionState` as the document, and XML written with LF and one attribute a line. Tests on a toy table of their own: the prototype's cases, run against an inert stub first.
- **`plugin/`**: the 15 keys in `menu_keys.hpp` and `menu_keys.txt` (with the arpeggiator's and the distortion's, read from the registries); Brutalis's `PresetLayout`; `PluginProcessor::savePreset()` (the patch now and the metadata, as text) and `loadPreset()` (decode, part A wins, one `load()`; a refused file changes nothing and says why); the preset's names on a tracked list beside `session_names.txt`.
- **Bit for bit the prototype**: the files the library writes equal the prototype's at the decided settings, byte for byte, and load to the same patch; the plugin plays a loaded preset as the original to the bit.
- **The corpus** (recommendation 14) and its test; **the fuzz test** on the library's loader; **pluginval and auval** as the tests run them (nothing a host sees changes in task 1).

## As built

Stage 2 (2026-12-07) built the decision. Each test ran first against an inert stub (every function returning nothing), where every behaviour test failed: the library's 16 of 16, and the plugin's 8 of 8 (the corpus's included). The two tracked-list tests passed against the stub, because they check names and keys written with them. Then the real code went in.

**One thing the build found.** JUCE 9.0.5's parser returns the root, with no error, from text that ends inside the root's start tag: a file cut after `<brutalis_preset format="1"` loaded as an empty preset, with every row at its default. Stage 1's fuzz test never cut there (table 4: 0 loads in part for XML), but stage 2's, over a second seed, did. So **a whole file must end with its root's end tag**, and a file that doesn't is refused as "not a preset". A library test cuts a file there on purpose, and so does the corpus's `refused-cut`. The prototype keeps the flaw, as measured. Its files and every load of a whole file are unchanged.

**In `libs/interop`** (`anoesis::interop`, [presets/preset_file.hpp](../../libs/interop/anoesis_interop/presets/preset_file.hpp)), knowing nothing about Brutalis:
- **`PresetLayout`**: the root, the format this build writes, the rows (`ParameterSpec`s), each row's keys (a menu of names, or empty for a host value), and the cells (`PresetCell`: a name and its keys, `keys[0]` what an unknown key loads as).
- **`Preset`**: a `PresetMetadata` (name, author, category, comment, build) and a `Patch`.
- **`PresetMigration`**: a target format and a step on the document. The steps run in order of their target. A step to a format the file already has, or past this build's, never runs.
- **`encodePreset()`**: `presetDocument()` (the `meta`, `rows` and `menus` sections, a row as its shortest exact number or its key, a cell as its key), then `writePresetDocument()` (XML, one attribute a line, LF, UTF-8 with its header).
- **`decodePreset()`**: refused if empty, over `maxPresetBytes` (1 MiB), not UTF-8, without the root's end tag, not under the root, or without `format`. Otherwise `presetFromDocument()` runs the migrations, then builds the whole patch from the init patch (`presetDefaults()`).
  - **Tolerated and counted in the `PresetReport`:** unknown names and sections; missing rows; unknown keys (a cell at `keys[0]`, a row at its default); a newer format.
  - **Clamped:** a value outside 0–1. A stepped row is also snapped to its steps.
  - **Refused, with the reason:** a value that isn't a finite float, a row or menu twice, text that isn't UTF-8, a format below 1. A refused file has no preset, so nothing loads in part.
- **`shortestNumberText()` and `readNumberText()`**: the reader accepts a number's form only (an optional sign, digits with at most one point, an optional exponent), so `0.5.5`, which JUCE's `getDoubleValue()` reads as 0.5, is refused.
- **`safeFileName()`**: the prototype's rule.

**In `plugin/`**:
- [menu_keys.hpp](../../plugin/source/menu_keys.hpp): the 15 keys as proposed. The arpeggiator's modes and velocity modes and the distortion's types are taken from the registries. `menuRowKeys(labels)` gives a row its keys. Static asserts tie each list to its labels: one key per entry, valid and unique. All are in the tracked [menu_keys.txt](../../tests/golden/parameters/menu_keys.txt), under `osc_wave`, `lfo_wave`, `filter_input`, `filter_type`, `filter_slope`, `portamento_mode`, `chorus_mode` and `eq_mode`.
- [preset_layout.hpp](../../plugin/source/preset_layout.hpp) (`brutalis::presets`):
  - the root `brutalis_preset`, format 1 and the extension `.brutalis`;
  - `layout()`: 220 rows, 18 by key, and the 21 cells under the session's names;
  - `migrations()`: none at format 1;
  - `partAWins()`: with the link on, B's four amp envelope rows take A's;
  - `fileName()`: the safe name plus the extension.
  - The format's names are in the tracked [preset_names.txt](../../tests/golden/parameters/preset_names.txt).
- [plugin_processor.hpp](../../plugin/source/plugin_processor.hpp):
  - **`savePreset(meta)`**: the patch now, with the build set to this build's version;
  - **`loadPreset(bytes)`**: decode, part A wins, then one `load()` over the locks. A refused file changes nothing, and its report says why.
- **The corpus**, [tests/golden/presets/format-1/](../../tests/golden/presets/format-1/): 26 files, each with an `.expected` holding its report, every row's host value as its float's bits, and every cell's key:
  - the init patch;
  - four random patches;
  - ten files that between them hold every entry of every menu and cell;
  - the link on with A ≠ B;
  - unknown names, missing rows, unknown keys, a newer format, and values out of range;
  - five refused files: a bad value, a row twice, a menu twice, no format, and a cut.

  A hidden test (`[.preset-corpus-write]`) wrote them. It writes only files that are missing, and only once the loader agrees with an expectation built without the loader. They are never regenerated, and `.gitattributes` keeps their bytes.

**The tests.**
- [tests/interop/preset_file_test.cpp](../../tests/interop/preset_file_test.cpp) (`[preset-file]`, 16 cases, on the prototype's toy table):
  - **the prototype's files byte for byte**, and its patches, for 100 presets at each version;
  - a round trip to the bit;
  - the init patch;
  - the shortest numbers (a million values, the prototype's text);
  - the text's form;
  - a two-line diff;
  - the tolerances, the clamp and the snap;
  - every refusal and its reason;
  - a newer format;
  - the migrations in order;
  - 4,000 mutations, none loaded in part;
  - hostile text;
  - file names.
- [tests/plugin/preset_file_test.cpp](../../tests/plugin/preset_file_test.cpp) (8 cases):
  - the layout;
  - **the prototype's layout and files byte for byte**;
  - saved and loaded into another instance, playing to the bit with one load;
  - part A wins;
  - a load leaving Solo, Part select, the step page, the settings, the locks, the seed and a locked row alone;
  - refusals that change nothing, and 300 mutations on a live processor;
  - file names;
  - the tracked names.
- [tests/plugin/preset_corpus_test.cpp](../../tests/plugin/preset_corpus_test.cpp): every corpus file loads to its expectation, through the codec and through the processor.
- [tests/plugin/menu_keys_test.cpp](../../tests/plugin/menu_keys_test.cpp): the new keys in the tracked list, and every menu of names keyed.

All 23 deliberate breaks were caught, each by the library's tests, the plugin's or both:
- shortest numbers always written with 9 digits;
- the number form unchecked (so `abc` read as 0);
- no end-tag check;
- no clamp to 0–1;
- a row twice allowed;
- a menu twice allowed;
- a newer format not reported;
- the migrations unsorted, and every step run;
- an unknown menu key loaded as the last entry;
- an unknown row key counted nowhere;
- missing rows not counted;
- no size limit;
- a bad value left at its default;
- CRLF line endings;
- Windows device names kept as they are;
- unknown metadata names not counted;
- part A not winning in `partAWins`;
- part B winning;
- the link's two keys swapped;
- two oscillator wave keys swapped;
- the build not set on save;
- a refused file loading the init patch;
- a load without part A winning.

One more break, posting the loaded patch twice, changed nothing a test could see. A post replaces a load no block has taken yet ([patch_load.hpp](../../libs/interop/anoesis_interop/presets/patch_load.hpp)), so two identical posts in a row are one load: the break is equivalent, not missed. Another break was written wrongly at first: it left `numberForm` unused, and the compiler refused it. It was rewritten and caught.

The codec is the prototype's, so stage 1's measurements stand (table 1: 8.8 KB, a save in 0.52 ms, a load in 0.29 ms). Nothing a host sees changed, so pluginval and auval run as before.

## What this pushes on

- **Task 2 (banks and the session):** a bank is 512 presets of this format, or a folder of `.brutalis` files; a bank of 512 in this XML is about 4.5 MB (1.2 MB gzipped). The session already holds a preset's rows and menus in the same document type, so embedding the current preset is the same sections under another root (SS4).
- **Task 4 (the actions):** Reset compares with the preset as loaded, which the exact round trip makes a bitwise comparison; the panels' Copy and Paste may carry the system clipboard as this XML, a section at a time.
- **Task 5 (the factory content):** the init patch and the six representative patches become `.brutalis` files in this format, and the golden renders' cases may load them.
- **M1.11:** the browser shows the name, author and category, and the load report's counts ("saved by a newer Brutalis", "3 settings skipped").
- **M1.13:** each placeholder law it settles (table 2c: 47 knobs, 6 law rows, Bend Range) is a decision on old presets: a migration step that keeps their sound, or none. Any change after the first release must come with its step and a corpus file.
- **Phase 2:** a new row needs nothing (an old file loads it at its default); a new menu entry needs only its key on the tracked list.

## References

- Per Ivar Nerseth, [FXPSylenth1Preset.bt](https://github.com/perivar/AudioVSTToolbox/blob/master/PresetConverter/Assorted/FXPSylenth1Preset.bt), rev. 1.3: a third party's reading of Sylenth1's `.fxp`/`.fxb`. Design evidence only.
- LennarDigital, [What's new](https://lennardigital.com/sylenth1/whatsnew.php): v3.029's legacy option; the developer on `useV2Engine`, KVR [p=9239260](https://www.kvraudio.com/forum/viewtopic.php?p=9239260) (2026).
- Surge XT, [SurgePatch.cpp](https://github.com/surge-synthesizer/surge/blob/main/src/common/SurgePatch.cpp) and [SurgeStorage.h](https://github.com/surge-synthesizer/surge/blob/main/src/common/SurgeStorage.h) (`ff_revision`, the migration blocks).
- Vital, [load_save.cpp](https://github.com/mtytel/vital/blob/main/src/common/load_save.cpp) (`updateFromOldVersion`, `compareFeatureVersionStrings`).
- Dexed, [PluginData.cpp](https://github.com/asb2m10/dexed/blob/master/source/PluginData.cpp).
- JUCE 9.0.5: `juce_XmlElement.cpp` (`writeElementAsText`, `TextFormat`), `juce_XmlDocument.cpp` (`XmlParsingLimits`, `getFileContents`), `juce_JSON.cpp` (`JSONParsingLimits`), `juce_String.cpp` (`serialiseDouble`), `juce_ValueTree.cpp` (`readFromStream`), `juce_File.cpp` (`createLegalFileName`), `juce_AudioProcessor.cpp` (`copyXmlToBinary`).
- Microsoft, [Naming files, paths, and namespaces](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file): the reserved device names and trailing dots and spaces.
- [session-state.md](session-state.md), [locking.md](locking.md), [amp-envelope-link.md](amp-envelope-link.md), [parameter-table.md](parameter-table.md): what this format builds on.
