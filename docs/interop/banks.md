# Banks, the host's program list and the session

M1.10 task 2: how 512 presets are kept together, what a host sees of them, and what a project saves. This page covers:

- **Theory:** a bank as fixed slots or as a folder of files; what a broken preset inside a bank should cost; what a host's program list is in VST3 and AU, and why it is fixed in size; what a session can hold beyond the current sound; where a user's files belong.
- **The evidence:** Sylenth1's manual (pp. 11–13) and every changelog line on banks and presets; what JUCE 9.0.5's VST3 and AU wrappers do with a program list; what pluginval and auval do with one.
- **The prototype:** three stores for a bank on task 1's preset format, a toy table's tests, Brutalis's presets selected through the processor's `load()`, three sessions, and the real plugin built with 1, 128 and 512 programs and run through both validators.
- **What it measured**, what the build found, **the recommendations** for the project owner (five of them choices), **the project owner's decision**, what stage 2 needed, **as built**, and what this pushes on.

**Status:** done (2026-12-08). Stage 1 measured the candidates; the project owner chose every recommendation the same day ([the decision](#the-project-owners-decision-2026-12-08)); stage 2 built it ([as built](#as-built)).

## Theory

### Fixed slots or a folder of files

There are two common models for a set of presets.

- **Fixed slots** (VST2's programs, Sylenth1's banks): a bank is a numbered array, here 512 slots in four sub-banks of 128. A preset *is* a slot. A slot's number never changes unless the user moves its preset (Copy, Insert, Delete). A MIDI program change, a host's program list, and a project that remembers "program 137" all depend on that stability. The bank is one thing to save, load and share.
- **A folder of files** (most current synths' browsers): each preset is a file, and the "bank" is whatever a folder holds, in the order its names sort. Files are easy to share one at a time, to add from anywhere, and to sort into categories. A number is only a position in a sorted list, so adding a file, or renaming one, moves every number after it.

The two can meet. A bank file can be exported as a folder of preset files, and a folder of preset files can be loaded into slots. Sylenth1 does both (v3.009's "export bank to presets", the manual's Load of several presets at once).

### One file: what a damaged byte costs

A bank in one file can be stored in two ways:

- **Inline**: one document holding every preset's document. A preset whose *values* are bad can be refused alone, so its slot falls back to Init and the others load. But a document that no longer parses (a cut, a broken tag) is refused whole: there is no safe way to know where the damage ends.
- **An archive** (a zip of preset files): each entry is compressed on its own, so a damaged entry should fail alone. But a zip's directory is at its end, so a cut file loses every entry. An inserted or deleted byte shifts every later entry away from the offset the directory records.

A folder of files has the property both are after: a damaged file damages only itself. But a folder can't be saved atomically. A one-file bank can be written to a temporary file and renamed over the old one, so a crash mid-save never leaves half a bank.

### A host's program list

A host can show a plugin's presets as its own **programs**: a numbered list of names with a "current" one, which the host can change (from its preset menu, its automation, or MIDI program change in hosts that translate it).

- **VST3**: an `IUnitInfo` program list (a count and names) and one **program-change parameter** (`kIsProgramChange`), a stepped parameter with one step per program. Its `stepCount` is part of the parameter's info, which a host reads when it loads the plugin, so **the number of programs is fixed for an instance's life**. A plugin tells the host that names changed with `IUnitHandler::notifyProgramListChange`. It tells the host that the current program changed by setting the parameter.
- **AU**: **factory presets** (`kAudioUnitProperty_FactoryPresets`, a list of numbered names) and the **present preset** (`kAudioUnitProperty_PresentPreset`, a number and a name). Setting a factory preset by number selects it. **User presets** are different: a host saves the AU's whole state (`ClassInfo`) as an `.aupreset` file, which for a JUCE plugin is the session.

### What a session can hold

A project saves each instance's session (M1.9 task 4). Beyond the current sound, it can hold:

- **nothing of the bank**: a reference to the bank file and the slot. Small. A project depends on the file for every slot but the current one;
- **the slots this instance changed**: the reference, plus each slot whose preset differs from the file's (an edit kept in its slot, a paste). Small until the user changes many slots;
- **the whole bank**: every slot. The project stands alone, but every save writes the whole bank, and so does every host-side preset (`.aupreset`, `.vstpreset`), because those are the session too.

A **duplicated track** gets whatever the session holds, because a host duplicates a track by copying the session to a new instance.

### Where a user's files go

Each desktop system has a per-user place for application data (`~/Library/Application Support` on macOS, `%APPDATA%` on Windows, `~/.config` on Linux) and a per-user place for documents (`~/Documents`). Application data is hidden on macOS (`~/Library`) and not usually backed up by hand. Documents are visible, synced and backed up. Presets are documents a user makes, shares and backs up.

## The evidence

### Sylenth1

From the manual (v2.5, pp. 11–13), read for this task:

- "Sylenth1 soundbanks contain 512 presets divided over four sub-banks of 128 presets each. The currently selected sub-bank and program are shown on top of Sylenth's LCD display." The picture shows four sub-bank buttons (2 lit) and "137: ARP Fifth Prophet": **programs are numbered 1–512 across the bank**, not 1–128 per sub-bank.
- Four ways to change the program: "the host software functionality", "the *Program Select* arrows on the LCD display", "clicking on the program name… a popup menu containing 128 program numbers. You can switch sub-banks by clicking their number to the left of the program name", and MIDI program change ("you can only select the first 128 programs this way").
- Presets: "*Save As..* … with the .fxp file extension. To load a preset to the currently selected program number, choose *Load..* … You can select multiple files at once by holding down the Shift or Ctrl keys." Banks: "*Bank -> Load../Save As..*", ".fxb".
- Renaming: "clicking the small dot on the left side of the preset name".
- Editing (p. 13): Copy, Paste, Insert, Delete, Clear, Randomize, and Reset, which restores "the parameters of the currently selected preset to its original state… undo all parameter changes you made to the selected preset" (task 4's).

From the changelog ([whatsnew.php](https://lennardigital.com/sylenth1/whatsnew.php), read 2026-12-08), every line on banks and presets:

| Version | Line |
|---|---|
| v3.009 | "Export bank to presets bug fixed." "Crash on invalid preset names fixed." |
| v3.010 | "Added default factorybank option in settings file." "Midi Bank Select bug fixed." |
| v3.024 | "Added alphanumeric sorting in soundbanks menu." |
| v3.028, v3.029 | "File drag and drop for fxb and fxp files added." v3.029: "Added option to load presets by filename." "Preset/Bank folder remember bug fixed." |
| v3.031 | "Now displays loaded soundbank in Bank menu (ticked)." |
| v3.032 | "Added menu option to set custom soundbank folder." |
| v3.063 | "Fixed slow preset browsing in AU version." "Preset folder remember bug fixed." |
| v3.072 | "Added support for .vstpreset and .fst preset files (drag & drop)." |
| v3.073 | "Added support for Studio One .preset files." "Allows empty DefaultBank string in Settings file." |
| v3.075 | "Fixes preset change hangs in Reason VST3." |
| v3.077 | "Added menu option Bank > Set as Default." |

What they add up to:

- **The Bank menu lists the bank files in a folder**, sorted alphanumerically (v3.024), with the loaded one ticked (v3.031). The folder is a setting (v3.032).
- **A new instance opens a default bank**, named in `Settings.xml` (`DefaultBank`, v3.010, v3.073), and settable from the menu (v3.077).
- **Banks and presets are files the user drops onto the plugin**: `.fxb` and `.fxp` (v3.028), hosts' preset files (v3.072, v3.073).
- **"Load presets by filename"** (v3.029) is ambiguous: an option to name a loaded preset after its file rather than the name inside it, or an option to load a preset by typing its name (BK4).
- **SS4** (inventory §17): one user's report that a project saves "the entire bank of 512 presets you were working with". Unconfirmed.

Inventory §11 now holds these, with BK1–BK6.

### JUCE 9.0.5

Read in `external/JUCE` (tag 9.0.5):

| | What it does |
|---|---|
| **VST3 program list** | `getProgramListCount()` is 1 whenever `getNumPrograms() > 0`; the list's count and names come from `getNumPrograms()` and `getProgramName()` at each call (`juce_audio_plugin_client_VST3.cpp`). |
| **VST3 program parameter** | Created **only if `getNumPrograms() > 1`**, once, at construction (`juceProgramParameter`, an `AudioParameterInt`), with `stepCount = getNumPrograms() - 1` and the flags `kIsProgramChange | kCanAutomate`. So a host sees a program list but no parameter at 1 program, and the count can't change later. |
| **Who calls `setCurrentProgram()`** | The controller's `ProgramChangeParameter::setNormalized()`, when the host sets the program parameter on the controller: VST3's message thread. On the processor side, a value for the program parameter in `process()` only sets the owned `AudioParameterInt` (the audio thread); nothing calls `setCurrentProgram()` from there. (A host that sends program changes only as processor-side automation changes nothing: task 3's question.) |
| **Telling a VST3 host** | `updateHostDisplay(ChangeDetails().withProgramChanged(true))` sets the program parameter to `getCurrentProgram()` inside a gesture and restarts with `kParamValuesChanged`, **only if the index changed**. JUCE **never sends `notifyProgramListChange`**: a host that caches names isn't told they changed. |
| **AU factory presets** | `GetPresets()` lists `getNumPrograms()` names ("Untitled" for an empty one); `NewFactoryPresetSet()` calls `setCurrentProgram()` on the host's thread for `kAudioUnitProperty_PresentPreset`. `withProgramChanged` sends `PresentPreset` from the message thread. Nothing ever sends a change of `FactoryPresets`. |
| **AU state** | `SaveState()` puts our session in the class info, beside AU's own name and number; `RestoreState()` sets the present preset to the dictionary's name with number −1 (a user preset). So an `.aupreset` is our session. `JUCE_AU_WRAPPERS_SAVE_PROGRAM_STATES` is 0. |
| **Renaming** | Neither the VST3 nor the AU wrapper ever calls `changeProgramName()`. Only VST2's does, and we don't build VST2. |
| **JUCE as a host** (`juce_VST3PluginFormatImpl.h`, which pluginval uses) | `getNumPrograms()` is the names it read from the program list **through the program parameter's unit**, so a plugin with no program parameter has 0 programs. `setCurrentProgram(p)` sets the program parameter to `p / (n − 1)`. The program parameter is an ordinary automatable parameter of the hosted instance. |
| **Zip** (`juce_ZipFile.cpp`) | The reader **never checks an entry's CRC**, and asserts (debug) on a damaged entry's date (`juce_Time.cpp:175`) and on a name that isn't UTF-8 (`juce_String.cpp`), as `ValueTree` asserts on damage (task 1). |

### pluginval and auval

- **pluginval 1.0.4** (`Source/tests/BasicTests.cpp`, read 2026-12-08): "Plugin programs" (strictness 2) logs `getNumPrograms()` and every name, calls `setCurrentProgram()` five times at random, then back to the program it found. "Plugin state" (2) and "Plugin state restoration" (6) **set every automatable parameter to a random value** and restore the saved state; at strictness 8 the state read back must equal the state set, byte for byte. With a program list, the program parameter is one of those parameters, so a random program is selected before each restore.
- **auval** lists the factory presets ("HAS FACTORY PRESETS", each with its ID and name) and doesn't select them (the logs below).

### The plugin as built

- `getNumPrograms()` returns 1, `getProgramName()` an empty name, and the rest are stubs ([plugin_processor.cpp](../../plugin/source/plugin_processor.cpp)).
- Every load is one `load()`: a patch over the locks, posted to `LoadSlot`, **taken by the next block** (or by the timer after two ticks) ([locking.md](locking.md#as-built)).
- The session holds the patch as sections (`rows`, `menus`), the interface, the settings and the locks ([session-state.md](session-state.md#as-built)). It skips a section it doesn't know, and doesn't count it.
- `loadPreset()` decodes task 1's file and calls `load()` once ([preset-format.md](preset-format.md#as-built)).

## The prototype

**Banks** ([tests/interop/bank_candidates.hpp](../../tests/interop/bank_candidates.hpp)), generic over any `PresetLayout`, on task 1's codec as built:

| Store | What it is |
|---|---|
| **inline** | One XML document: `<brutalis_bank format="1">`, a `meta` (name, author, comment), four `sub_bank` elements (index, optional name), each holding its presets' own documents (`<brutalis_preset format="1" slot="n">`). Each preset is read on its own through `presetFromDocument()`, so a preset with a bad value leaves its slot at Init. Text that doesn't parse, or doesn't end with the root's end tag, refuses the bank. At most 8 MiB. |
| **archive** | A zip: `bank.xml` (the meta and sub-bank names) and `<k>/<nnn>.brutalis`, each a preset file as task 1 writes it, compressed at level 9, with a fixed date. |
| **folder** | `bank.xml` and four sub-folders, `<k> <sub-bank name>/<nnn> <preset name>.brutalis`. Read back by the number before the first space; a file without a number, or whose slot is taken, fills the next free slot in natural order of the names. The writer never writes into a folder that holds anything. |

Also generic: the host's program list (none, the current sub-bank's 128, the whole 512) and its mapping to slots; previous and next (wrapping across the bank, within the sub-bank, or stopping at the ends); a sub-bank's slot; a preset by name (case ignored, the first); three sorts (bytes, case ignored, natural); and preset files loaded into consecutive slots.

**On Brutalis** ([tests/plugin/program_candidates.hpp](../../tests/plugin/program_candidates.hpp)): a `Browser` (the bank, its file's name, the current slot, nothing selected at first) selecting a slot as one `load()` with part A winning (task 1's rule), on the processor as built. Two axes:

- **What a slot keeps** after the user edits its preset and selects another: the edit (**kept in the slot**, VST2's programs), or the preset as loaded (**dropped**).
- **The session**: **current only** (the processor's session plus a `program` element: the bank's file, the slot, the preset's name), **changed slots** (the same, plus every slot that differs from the bank file's, inline), or **whole bank** (the same, plus all 512).

**The validators** ([tests/plugin/banks/try-programs.sh](../../tests/plugin/banks/try-programs.sh)): a scratch copy of the repository with [programs.patch](../../tests/plugin/banks/programs.patch) applied. The patch gives the processor `BRUTALIS_TRY_PROGRAMS` programs, each a whole patch through `load()` with the host told by `withProgramChanged()`, named "Program n". The script builds the VST3 and the AU in debug for 1, 128 and 512 and runs pluginval (strictness 10) and `auval -strict` as the plugin's own tests do.

**The tests**: [bank_candidates_test.cpp](../../tests/interop/bank_candidates_test.cpp) (`[interop][bank]`, 9 cases, the toy table) and [program_candidates_test.cpp](../../tests/plugin/program_candidates_test.cpp) (`[plugin][bank]`, 5 cases):

- each store round-trips a bank of 512 to the bit, metadata and sub-bank names included (the toy table's and Brutalis's); the same bank is the same bytes;
- one preset with a bad value inside a bank: its slot at Init, the other 511 loaded, in each store;
- a cut inline bank is refused whole at 1%, 50% and 99.9%; a cut archive loses every entry;
- 300 mutations each of an inline and an archive bank: no crash, every preset loaded whole;
- the program list's mapping; browsing at the edges; finding by name; the three sorts; files into consecutive slots (one refused, one past the end); a folder's loose files in natural order;
- a program selected plays as its preset file loaded into another instance, to the bit;
- an edit kept in its slot, or dropped, across two selections;
- **a program selected just before a session restore**, with and without the restore posting its own patch;
- the three sessions: the bank read again from its file and the edited preset as saved; the file gone; the changed slots over the file's bank, and without it; the whole bank with no file; a duplicated track.

The report ([bank_report.cpp](../../tests/plugin/bank_report.cpp), hidden, `[bank-report]`, relwithdebinfo) prints tables 1 to 5.

## What it measured

### Table 1: a bank of 512 random presets (Brutalis's layout; median of 7)

| Store | Bytes | Gzipped | Files | Save (ms) | Load (ms) | Presets exact |
|---|---|---|---|---|---|---|
| inline (one XML file) | 5,022,909 | 634,703 | 1 | 242.7 | 124.8 | 512 |
| archive (one zip file) | 1,207,163 | — | 1 | 335.6 | 139.7 | 512 |
| folder (four sub-folders) | 4,519,481 | — | 513 | 373.0 | 160.4 | 512 |

- **Every store is exact.** All 512 presets come back to the bit.
- **The inline bank is 5 MB**, 11% more than its 512 files because each preset is indented one level deeper; it gzips to 635 KB. The archive is a quarter of its size and slower both ways (deflate at level 9).
- **A bank load costs about 125 ms** on the message thread. That is fine for a user's choice from a menu. It is not fine 40 times over when a project opens with 40 instances, each reading the same default bank: one read per file per process is the remedy (recommendation 10).

### Table 2: 1,000 mutated bank files each (32 presets; a quarter each of byte flips, cuts, insertions, deletions)

| Store | Refused whole | Loaded, every preset as written | Loaded, presets refused | Loaded, a preset changed silently | Presets lost per mutation (mean) | Crashes |
|---|---|---|---|---|---|---|
| inline | 650 | 124 | 37 | 189 | 20.84 | 0 |
| archive | 501 | 10 | 476 | 13 | 25.11 | 0 |

- **Neither crashed, and no preset loaded in part** (the test's 600 mutations, and these 2,000).
- **The inline bank is refused whole by every cut and every broken tag** (65%), as task 1's preset is. A change inside one preset's values costs that preset alone (37). A digit or key changed into another valid one loads as another value (19%), as in task 1: no format without a checksum can tell, and a checksum would refuse every hand edit.
- **The archive does no better.** Its per-entry compression should isolate damage, but an inserted or deleted byte moves every later entry, and the cut half loses the directory. It loses 25 of 32 presets per mutation against the inline bank's 21. JUCE's reader never checks a CRC, and it asserts in a debug build on damaged dates and names, so a fuzz test of it stops in a debugger.
- **A folder isolates damage by construction**: one file, one preset.

### Table 3: the session (one instance; median of 7)

| Session | Bytes | Gzipped | Save (ms) | Restore (ms) |
|---|---|---|---|---|
| as built (rows and menus as sections) | 8,333 | 2,917 | 0.22 | 1.41 |
| current only (as built + `program`) | 8,401 | 2,963 | 0.30 | 1.39 |
| changed slots, none changed | 8,401 | 2,963 | 0.36 | 1.33 |
| changed slots, 16 changed | 117,680 | 22,766 | 8.02 | 2.61 |
| whole bank (as built + `program` + 512 presets) | 3,501,321 | 605,609 | 243.06 | 39.92 |
| current only, the preset in D7's format in place of the sections | 7,071 | 2,286 | 0.87 | 1.13 |

The restore column is the processor's own `setStateInformation()`, which skips the bank. Reading the bank held in the session adds about Table 1's inline load.

- **A whole bank makes every session 3.5 MB and every save 243 ms** on the message thread, for every instance, at every host save and autosave. It also goes into every `.aupreset` and `.vstpreset` a host saves for the instance, since those are the session.
- **Changed slots cost about 6.8 KB per changed slot** and nothing when none changed.
- **Task 1's format in place of the sections is 15% smaller** (the shortest numbers, the menus by key), saves in 0.87 ms against 0.22 ms, and restores faster (1.13 ms against 1.41 ms).

### Table 4: selecting a program (median of 7)

| From | The message thread and the block that takes the load (µs) |
|---|---|
| the bank in memory (`load()`) | 223 |
| a preset file in memory, decoded (`loadPreset()`) | 526 |
| a preset file read from disk (a folder's) | 462 |

A bank held in memory makes a selection a `load()` alone. A folder read file by file adds a decode of about 0.3 ms. Both are far below a frame.

### Table 5: JUCE's per-user folders on the development Mac

| JUCE location | Path |
|---|---|
| `userApplicationDataDirectory` | `~/Library` (the settings file is in `~/Library/Application Support/Anoesis Audio/`) |
| `userDocumentsDirectory` | `~/Documents` |
| `userMusicDirectory` | `~/Music` |
| `commonApplicationDataDirectory` | `/Library` |

### Table 6: the validators, the real plugin with each program list (debug, macOS)

| Programs | pluginval, strictness 10 | What pluginval saw | `auval -strict` | What auval saw |
|---|---|---|---|---|
| 1 (as built) | **passed** (31.2 s) | "Num programs: 0": JUCE makes no program parameter for 1 | **passed** (12.5 s) | 1 factory preset |
| 128 | **passed** (28.9 s) | 128 programs; five changed at random; the program parameter set at random in the state tests | **passed** (12.4 s) | 128 factory presets, listed |
| 512 | **passed** (29.0 s) | 512 programs; the same | **passed** (12.2 s) | 512 factory presets, listed |

- **The size of the list costs the validators nothing**, and neither fails with it.
- **At 1, a VST3 host sees no program at all**, though the wrapper reports a program list.
- Both validators passing doesn't mean the program list is safe. The next section shows a restore that a waiting program load overwrites, and pluginval's state tests can't see it, because they compare values immediately and the load lands at the next block.

## What the build found

- **A program selected just before a session restore overwrites the restore.** The selection posts a load, and `setStateInformation()` restores every row at once. But the load still waits in `LoadSlot`, and the next block takes it: the project reopens with the program that was selected before it (the test). This happens whenever a host sets the program and then the state, and pluginval does exactly that in its state tests with a program list. Posting the restored patch after the restore replaces the waiting load (the test, with `reassert`). Stage 2 should make **a session restore drop a waiting load** in the processor (recommendation 4).
- **A new instance's patch is no slot's.** The first version of "edits kept in the slot" stored the instance's patch into slot 0 at its first selection, putting the init patch where slot 0's preset was. The browser now starts with no slot selected, and the changed-slots session test caught it (two slots changed instead of one).
- **The processor skips a session section it doesn't know without counting it.** The whole-bank test expected the two new elements to be counted as unknown. They are skipped silently, as before.
- **JUCE's zip reader asserts on damaged input** (dates, names) and never checks a CRC (Table 2).

Stage 2 found five more:

- **A preset can't hold a row a host left between its steps.** Task 1's format snaps a stepped row to its steps and stores a menu's row as its key, so a session holding the patch only as a preset brought 87 rows back with other values after random ones like pluginval's (the voices, octaves, switches, the arpeggiator's steps), and every menu row at its key's own value. At strictness 8, pluginval needs the state read back to equal the state set, byte for byte. So the session also writes, in its `rows` section (version 1's name), **the exact host value of each row the preset doesn't read back to the bit**. For a patch a preset holds whole, that section is empty and isn't written. The byte-for-byte test caught it: it sets every row at random, selects five programs, restores and compares.
- **A host's own program selection isn't told back to it.** Recommendation 3 had every selection tell the host. But JUCE's VST3 controller answers `withProgramChanged` by setting its program parameter and reporting it as an edit, a gesture the host never made, whenever the processor's program differs from the parameter's. So `setCurrentProgram()` (the host's own selection) tells nothing. `selectProgram()`, the next and previous arrows, a rename of the current slot and a bank load do. A test counts the processor's change messages.
- **Copying a tree of sections recursed.** clang-tidy's `misc-no-recursion` caught the implicit copy of a section holding its children, through `std::vector`. Copying, and the conversions to and from XML, now walk the tree with a list of their own, so a deeply nested document can't exhaust the stack through them.
- **A menu's unknown key isn't a damaged preset.** The first damaged-slot test wrote `abc` into the first row, which is a menu (the oscillator's wave). Task 1 tolerates an unknown key (the row at its default, counted), so the bank loaded the preset. The test and the corpus's `preset-refused` now break a number row (`filter.a.cutoff`), which refuses the preset.
- **Stage 1's prototype and the plugin now both write a `program` element.** The prototype's session read the plugin's first. It now replaces the plugin's own `program` and bank sections, so it still measures what it measured. Its restore-hazard test now passes both ways, because a restore drops the waiting load.

## Recommendations

| # | Question | Recommendation | Why | Alternatives | Questions |
|---|---|---|---|---|---|
| 1 | **The bank file** *(a choice for the owner)* | **One file, inline XML**: root `brutalis_bank` with its own integer `format` (1), a `meta` (name, author, comment), four `sub_bank` elements (index 1–4, an optional name, empty by default), each preset its own task 1 document under `brutalis_preset` with its `format` and `slot`, migrated by the presets' own steps. Saved through a temporary file renamed over the old one. Extension **`.brutalisbank`**. **Export to a folder of preset files and import from one** as actions (task 4), as Sylenth1's "export bank to presets". | Fixed slots keep every number stable (program change, the host's list, a session's slot); one file to load, save atomically and share; the presets' own codec, readable and diffable; as robust as the archive (Table 2) without its debug assertions; 125 ms a load. | **Archive**: a quarter the size, slower, loses as much to damage, asserts in debug. **Folder**: damage isolated, but 513 files, numbers that move when files are added outside the plugin, no atomic save. | BK2 |
| 2 | **A broken bank** | **A preset whose values are refused** (task 1's rules) **leaves its slot at Init**, reported by slot, and the rest load. **A file that isn't a bank** (no parse, no end tag, no `format`, over 8 MiB) **is refused whole** and the instance's bank is unchanged. A slot or sub-bank twice: the second refused. Missing slots: Init. Fuzzed. | Table 2: nothing in part, no crash; the same rules as one preset. | | |
| 3 | **The host's program list** *(a choice for the owner)* | **512, the whole bank**, fixed for the instance's life: program n is slot n, its name the preset's name. Every selection, whatever its source, tells the host with `updateHostDisplay(withProgramChanged(true))`. `changeProgramName()` renames the slot (no VST3 or AU wrapper calls it today). Task 6's per-row notifications stay: `kParamValuesChanged` comes only when the index changes, so it can't carry a Reset or an Init in the same slot. | The count must be fixed (JUCE makes the VST3 parameter once); the slot's number is the program's, as on the LCD ("137"); the validators pass at 512 as at 1 (Table 6). | **128, the current sub-bank's**: the names change under the host at every sub-bank switch and JUCE never tells it (no `notifyProgramListChange`, no `FactoryPresets` change). **None** (1): a VST3 host sees no program, an AU host one "Untitled" factory preset. | BK5 |
| 4 | **A restore and a waiting load** | **A session restore drops a load that no block has taken**, so the project reopens as saved. Stage 2, test first, in the processor (`LoadSlot` gains a way to drop a waiting load; or the restore posts its own patch, as the prototype does). | The test: without it, a program selected just before a restore overwrites the restore at the next block. pluginval does exactly this and can't see it. | | |
| 5 | **What a slot keeps after an edit** *(a choice for the owner)* | **The edit, kept in its slot** until the bank is reloaded, as VST2's programs and (probably) Sylenth1 do. Reset (task 4) gives back the slot's preset as the bank file holds it. Saving the bank writes the kept edits. | Selecting another program and coming back keeps the work; the manual's Reset only means something if edits stay with their preset. | **Dropped**: the slot keeps the file's preset; an edit lasts only until the next selection (M1.11 would need to warn). | BK1 |
| 6 | **The session (SS4)** *(a choice for the owner)* | **The bank file's name, the slot, and every slot this instance changed** (kept edits, pastes, renames), inline in the session's `bank` element, beside the current patch. Restored: the bank read from its file, the session's slots over it. **The file missing**: the session's slots over a bank of Init presets, under the saved bank name, reported, so saving writes a new file. A duplicated track gets the same. | A project reopens with the bank as the user left it, as one user reports of Sylenth1 (SS4), at the cost of only what was changed (Table 3: 6.8 KB per slot, nothing when none). | **Current only**: kept edits and pastes in other slots are lost on reopen, unless the bank was saved. **Whole bank**: 3.5 MB and 243 ms per instance per save, and in every host preset file. | SS4 |
| 7 | **The session's encoding** | **The current preset embedded in task 1's format** (a `brutalis_preset` element, with its metadata, in place of `rows` and `menus`): the session's `version` becomes 2, and a version-1 session (unreleased, but cheap to keep) still loads. | 15% smaller and faster to restore (Table 3); one codec for every patch; **task 1's migration steps then apply to projects too**, so a range change can't silently change an old project; the preset's name and metadata come back with the project. | Today's sections: a second codec for the same patch, with no migration path. | |
| 8 | **Where files live** *(a choice for the owner)* | **`Anoesis Audio/Brutalis/` in the user's documents** (`~/Documents` on macOS and Linux, Documents on Windows), with `Banks/` and `Presets/`. A setting in the per-user file (`content_folder`) moves it (v3.032's custom folder). The settings file stays where it is. | Presets are documents users make, share, back up and sync; `~/Library` is hidden on macOS. | Beside the settings file in application data, as Sylenth1's data folder ("Open Data Folder"). | |
| 9 | **The bank a new instance opens** | **The user's default bank** (a `default_bank` key in the per-user file, set by "Set as default", v3.077 and v3.010), **else the factory bank** (task 5's content). A default bank file that is missing or refused: the factory bank, reported. | Sylenth1's own model (`DefaultBank`); one choice for every new instance. | Always the factory bank; the last bank used. | |
| 10 | **Threads and the cost of reading** | Every bank and preset file is read and written **on the message thread, never the audio thread**. A bank file is read **once per process** and shared by every instance that opens it (keyed by its path and modification time); a save writes through a temporary file. A program selection from the bank in memory is one `load()` (Table 4). | 125 ms per bank read (Table 1) would be paid by every instance of a large project; reading once makes it one. | Read per instance; read on a background thread (the names a host asks for at load would then wait). | |
| 11 | **Browsing** (processor calls for M1.11) | `selectProgram(slot)`; `nextProgram()` and `previousProgram()` **wrapping across the whole bank** (511 → 0, into the next sub-bank); `programName(slot)`; `findProgram(name)` (case ignored, the first); a sub-bank is `slot / 128`, a page of the popup with no state of its own; `loadPresetFiles(files)` into consecutive slots from the current one (several at once, the manual), refused files left as they were, the rest past slot 512 dropped; `loadBank(file)`, `saveBank(file)`; `bankFiles()`, the bank folder's files **in natural order** (v3.024; "Bank 2" before "Bank 10", case ignored). Drag-and-drop is the same calls with the dropped files. A loaded preset keeps **its own stored name**. | The manual's four ways and the changelog's; natural order is what "alphanumeric" means to a reader (the test's three sorts). | Arrows within the sub-bank, or stopping at the ends; a byte or caseless sort. A loaded preset named after its file (one reading of v3.029). | BK3, BK4, BK6 |
| 12 | **The code's split** | **`libs/interop`**: the bank codec (inline, robust, generic over a `PresetLayout`), the `Bank` type, the slot and program mapping, browsing's helpers, the natural sort, the once-per-process bank cache, and the restore's dropping of a waiting load (`LoadSlot`). **`plugin/`**: the root, extension, folder names and keys, the processor's program calls and `getNumPrograms()` and friends, the session's `bank` element, the default bank setting. | The invariant that `libs/interop` knows nothing about Brutalis; the prototype is already generic and tested on a toy table. | | |
| 13 | **The corpus** | `tests/golden/banks/format-1/`: bank files written by the stage-2 build (an init bank, random banks, every sub-bank name case, a broken preset inside, the refusals), each with what it must load to, never regenerated; and session files of version 2 in `tests/golden/sessions/`. | The invariant that compatibility is permanent. | | |
| 14 | **The demo** | BK1–BK6 (inventory §11) and SS4. | The manual leaves the arrows, the sub-bank buttons and the edits' fate unsaid. | | |

**Choices for the project owner:** 1 (the bank file: one inline file, an archive, or a folder), 3 (the host's list: 512, 128 or none), 5 (an edit kept in its slot, or dropped), 6 (the session: changed slots, current only, or the whole bank), 8 (where files live: documents, or beside the settings).

## The project owner's decision (2026-12-08)

The project owner chose every recommendation ("do recommended"; Decisions log), the five choices included:
- **The bank file (1): one inline XML file**, `.brutalisbank`, root `brutalis_bank` with its own integer `format` from 1, a `meta` (name, author, comment), four `sub_bank` elements (index, optional name), each preset task 1's document with its `slot`; saved through a temporary file renamed over the old one; export to and import from a folder of preset files (task 4's actions).
- **A broken bank (2):** a refused preset leaves its slot at Init, reported by slot; a file that isn't a bank (no parse, no end tag, no `format`, not UTF-8, over 8 MiB) is refused whole and nothing changes; a slot or sub-bank twice refuses the second; a missing slot is Init.
- **The host's program list (3): 512**, fixed, program n slot n, named by its preset; every selection tells the host with `withProgramChanged`; `changeProgramName()` renames the slot.
- **A restore and a waiting load (4):** a session restore drops a load no block has taken.
- **Edits (5): kept in their slot** until the bank is reloaded; saving the bank writes them.
- **The session (6): the bank file's name, the slot, and the slots this instance changed**; restored over the file's bank, or over a bank of Init presets under the saved name if the file is missing (reported).
- **The session's encoding (7):** the current preset in task 1's format; the session's `version` 2, version 1 still read.
- **Where files live (8): `Anoesis Audio/Brutalis/` in the user's documents**, with `Banks/` and `Presets/`; `content_folder` in the per-user file moves it.
- **A new instance's bank (9):** `default_bank` in the per-user file, else the factory bank (task 5's; until then the init bank); a missing or refused default reported.
- **Threads and reading (10):** files on the message thread only; a bank file read once per process, keyed by path and modification time.
- **Browsing (11):** the processor calls listed in the table, next and previous wrapping the bank, the bank menu in natural order, dropped files into consecutive slots, a loaded preset keeping its own name.
- **The split (12)**, **the corpus (13)** and **the demo (14)** as recommended.

## What stage 2 needed

- **`libs/interop`** (beside `preset_file`): a `Bank` (name, author, comment, four sub-bank names, 512 `PresetFile`s), `encodeBank()` and `decodeBank()` (a `BankLoad`: the bank, the refused slots with their reasons, the missing count, newer, the error), the slot and program mapping, `stepSlot()`, `findByName()`, `compareNatural()`, and a once-per-process bank cache keyed by path and modification time; `LoadSlot` gains a call that drops a waiting load. Tests on a toy table of their own, the prototype's cases, each run against an inert stub first.
- **`plugin/`**: the bank's names (`brutalis_bank`, `.brutalisbank`, the folders, `content_folder`, `default_bank`, the session's `bank` element) on a tracked list; `getNumPrograms()` 512, `getCurrentProgram()`, `setCurrentProgram()`, `getProgramName()`, `changeProgramName()`; `selectProgram()`, `nextProgram()`, `previousProgram()`, `findProgram()`, `loadBank()`, `saveBank()`, `loadPresetFiles()`, `bankFiles()`; the session at version 2 with the preset embedded and the changed slots; a restore dropping a waiting load; a new instance's bank from the setting.
- **Tests:** the prototype's, against the processor as built; the restore hazard first, failing.
- **The corpus:** `tests/golden/banks/format-1/` and version-2 sessions in `tests/golden/sessions/`.
- **The validators** pass with 512 programs, in the plugin's own CTest tests.

## As built

Stage 2 (2026-12-08) built the decision. Each test ran first against an inert stub, with every new function returning nothing, and every behaviour test failed:
- the library's: 15 of the 17 bank cases failed before the 15th stopped on a segmentation fault, at the stub's empty bank; the nested sections, the preset as a section, and both of the slot's drop tests;
- the plugin's: all 18 bank cases, the bank corpus, and the session's names, which still found version 1's `rows` section.

The session corpus of version 1 was written by the build before stage 2, and passed against the stub. Then the real code went in. Five things the build found are [above](#what-the-build-found).

**In `libs/interop`** (`anoesis::interop`), knowing nothing about Brutalis:
- [presets/preset_bank.hpp](../../libs/interop/anoesis_interop/presets/preset_bank.hpp):
  - **`BankLayout`**: the root, the bank format this build writes, the sub-banks and the slots in each, all the plugin's choice. A test runs a bank of 2 × 3.
  - **`Bank`**: name, author, comment, the sub-banks' names, and one `Preset` per slot.
  - **`encodeBank()`**: `bankSection()` as XML, one attribute a line, LF. Each preset is task 1's document, with its `slot` after its `format`. With a mask, `bankSection()` writes only the slots it marks, which is how a session holds the changed ones.
  - **`decodeBank()`** gives a `BankLoad`: the bank, the refused slots in the order found, the missing count, the unknown count, the newer flag and the count of newer presets, which slots it held, and the error.
    - **Refused whole:** empty; over `maxBankBytes` (8 MiB); not UTF-8; without the root's end tag; not XML; another root; no `format`.
    - **Otherwise each preset is read on its own** by `presetFromSection()`. A refused preset leaves its slot at the init preset, and the rest load. A slot held twice keeps the first and refuses the second. A sub-bank held twice, a slot past its sub-bank, and an element this build doesn't know are counted as unknown.
  - **`initPreset()`** (the defaults, named "Init") and **`initBank()`**.
  - **`samePreset()`** (the bits and the metadata) and **`changedSlots()`**.
  - **`stepSlot()`**, wrapping across the whole bank.
  - **`findPreset()`**, case ignored, the first.
  - **`naturalLess()`**: JUCE's `compareNatural()`, the prototype's order.
  - **`loadPresets()`**: files into consecutive slots. A refused file takes its slot's turn and leaves the slot as it was. Files past the last slot are dropped, unread.
  - **`replaceFileAtomically()`**: a `juce::TemporaryFile` beside the target, renamed over it.
  - **`BankCache`**: a decoded bank per file, kept while the file's modification time and size are unchanged, and shared (`std::shared_ptr<const BankLoad>`). A refused or missing file is never kept; `forget()` drops one this process just wrote. Thread-safe.
- [state/session_state.hpp](../../libs/interop/anoesis_interop/state/session_state.hpp): a section's **children** (`SessionSections`) are its nested elements, encoded and decoded with the session. Before, they were skipped. `sectionElement()` and `sectionOf()` convert a section to and from XML. Copying and converting walk the tree without recursion.
- [presets/preset_file.hpp](../../libs/interop/anoesis_interop/presets/preset_file.hpp): **`presetSection()`**, a preset as one section whose XML is its file's text, and **`presetFromSection()`**, which reads it back as a file is read. Another name, or no `format`, is "not a preset"; another entry of its own (a bank's `slot`) is skipped.
- [presets/patch_load.hpp](../../libs/interop/anoesis_interop/presets/patch_load.hpp): **`LoadSlot::drop()`** drops a load no block has taken. It waits while the audio thread applies one, and a load taken stays taken. **`settled()`** is true once no load waits.

**In `plugin/`**:
- [bank_layout.hpp](../../plugin/source/bank_layout.hpp) (`brutalis::banks`):
  - the root `brutalis_bank`, format 1, the extension `.brutalisbank`, 4 × 128 slots;
  - the shared init bank;
  - the folders: `contentFolder()` is the per-user `content_folder` if it is an absolute path, else `Anoesis Audio/Brutalis` in the user's documents; `banksFolder()` and `presetsFolder()` are its `Banks` and `Presets`;
  - `SharedCache`, the process's `BankCache`, through `juce::SharedResourcePointer`.

  Every name is in the tracked [bank_names.txt](../../tests/golden/parameters/bank_names.txt).
- [instance_settings.hpp](../../plugin/source/instance_settings.hpp): `content_folder` and `default_bank` in the per-user file.
- [session_layout.hpp](../../plugin/source/session_layout.hpp): **version 2**. Its sections, in order:
  - `engine`;
  - the patch as a `brutalis_preset` section, under its slot's metadata;
  - `rows`, only if some row can't come back from the preset exactly ([above](#what-the-build-found));
  - `interface`, `settings` and `locks`;
  - `program`: `bank_file`, the path as this system wrote it, and `number`, from 1;
  - a `brutalis_bank` section holding the bank's metadata, the sub-banks' names, and the slots this instance changed.

  A version 1 session (rows and menus as sections) still loads. `program bank_file` and `program number` joined the tracked [session_names.txt](../../tests/golden/parameters/session_names.txt).
- [plugin_processor.hpp](../../plugin/source/plugin_processor.hpp):
  - **the host's list**: `getNumPrograms()` is 512. `getProgramName()` is the slot's preset's name. `setCurrentProgram()` selects the slot without telling the host, and `changeProgramName()` renames it.
  - **`selectProgram(slot)`**: the patch is kept in the current slot, unless a load no block has taken means the rows aren't that slot's yet (two selections before a block). Then the slot's preset, part A winning, as one `load()`, and the host is told.
  - **`nextProgram()`, `previousProgram()`, `findProgram()`, `renameProgram()`, `bank()`, `bankFile()`**.
  - **`loadBank(file)`**: read through the cache. Every slot takes the file's preset, the program number is kept, and its new preset plays. A refused or missing file changes nothing; the report says why and which slots were refused.
  - **`saveBank(file)`**: the bank, with the current slot's edit, written through a temporary file. That file is then the bank's file, and no slot is changed any more.
  - **`loadPresetFiles(files)`**: each read to at most one byte past a preset's limit, into consecutive slots from the current one, which then plays if its file loaded.
  - **`bankFiles()`**: the banks folder in natural order.
  - **a new instance** opens `default_bank` if it is set, with slot 1 playing, else the init bank. A missing or refused default is reported. *Since M1.10 task 5 ([init-patch.md](init-patch.md#as-built)): else the factory bank, which a session names by its version (`program factory_bank`).*
  - **`setStateInformation()`** first drops a load no block has taken.
  - *Since M1.12 task 2 ([validators-and-state.md](../plugin/validators-and-state.md#as-built)): **`getStateInformation()`** lays a load no block has taken over the rows it saves, so a session saved after a selection and before its block holds the selected program's patch, not the one before it.*
  - The bank's file is then found by its path, or, if it has moved or was saved on another system, by its name in the banks folder. The session's changed slots go over the file's bank. If the file is missing, they go over the init bank, under the session's name, and the load is reported (`lastBankLoad()`). *Since M1.10 task 5: a session naming no file but a factory bank's version goes over that factory bank, or, for a version the build doesn't hold, over the init bank, reported.* *Since M1.12 task 4 ([host-checks.md](../plugin/host-checks.md#found-while-writing-the-procedure)): the report reaches the user. A restore's, and a new instance's default bank's, is kept as `BankNews`, and the editor's tick shows it once on the display line when the bank wasn't read or was read with damage.*
  - A session from before banks keeps the instance's bank.
- **The corpus.**
  - [tests/golden/banks/format-1/](../../tests/golden/banks/format-1/) holds 9 files, each with an `.expected` giving its report, the bank's metadata and sub-banks' names, and every slot it held: name, rows as their floats' bits, and cells by key. The cases: two presets; every sub-bank named (Unicode, `&`, `<`, quotes) with a slot in each; a refused preset; a slot twice; unknown elements; a newer format; and three refusals (cut, no format, another root).
  - [tests/golden/sessions/](../../tests/golden/sessions/) holds version 1's `init` and `edited`, written by the build before this stage, and version 2's `init`, `edited` (every row at random, so the `rows` section) and `programs` (an edit kept in its slot, a rename, the current slot edited).

  Hidden tests (`[.bank-corpus-write]`, `[.session-corpus-write]`) wrote them. They write only what is missing, and only this build's version; nothing is regenerated, and `.gitattributes` keeps their bytes.

**The tests.**
- [tests/interop/preset_bank_test.cpp](../../tests/interop/preset_bank_test.cpp) (`[bank-file]`, 17 cases, on the prototype's toy table):
  - **the prototype's inline bank byte for byte**, read back to the bit;
  - the init bank;
  - another shape;
  - a refused preset;
  - the tolerated cases;
  - every whole refusal and its reason;
  - a newer format;
  - the migrations inside;
  - 400 mutations, none loaded in part;
  - an embedded bank through a session;
  - the changed slots;
  - next and previous;
  - by name;
  - natural order;
  - files into slots;
  - the atomic save;
  - the cache.
- The library's other new cases:
  - nested sections ([session_state_test.cpp](../../tests/interop/session_state_test.cpp));
  - a preset as a section, its XML the file's text ([preset_file_test.cpp](../../tests/interop/preset_file_test.cpp));
  - dropping a load, and dropping while another thread takes loads, every load either dropped or taken ([locking_test.cpp](../../tests/interop/locking_test.cpp)).
- [tests/plugin/bank_test.cpp](../../tests/plugin/bank_test.cpp) (`Banks:`, 19 cases):
  - 512 programs named by their presets;
  - a selected program playing as its file does in another instance, and as the prototype's browser, to the bit;
  - an edit kept in its slot;
  - two selections before a block;
  - **a program selected just before a restore**;
  - next, previous, by name and a rename;
  - **the session reopening as left**, in another instance and in a duplicated track (its own seed);
  - the file gone, then back;
  - the file moved, and a Windows path;
  - **the state read back byte for byte after programs and rows set at random**;
  - loading a bank: refused, then kept number;
  - a damaged slot;
  - saving;
  - preset files;
  - natural order;
  - the folders;
  - the default bank, read once for two instances;
  - the host told of the processor's own selections only;
  - the tracked names.
- [tests/plugin/bank_corpus_test.cpp](../../tests/plugin/bank_corpus_test.cpp) and [tests/plugin/session_corpus_test.cpp](../../tests/plugin/session_corpus_test.cpp): every file loads, or restores, to its expectation.
- Stage 1's prototypes still pass against the build. The session's names test checks version 2's sections.

All 28 deliberate breaks were caught. The library's ten breaks were run against both test executables, the plugin's eighteen against the plugin's:
- `drop()` never dropping a load (library and plugin);
- `settled()` true with a load waiting (library);
- `sectionOf` dropping children (library and plugin);
- `sectionElement` writing no children (library and plugin);
- a section copy losing its grandchildren (library);
- `presetFromSection` reading every format as 1 (library and plugin);
- a slot twice keeping the second (library and plugin);
- a refused preset not reported (library and plugin);
- no end-tag check on a bank (library);
- a renamed slot counted as no change (library and plugin);
- next and previous clamping at the ends instead of wrapping (library and plugin);
- the cache keeping refused banks (library);
- the cache ignoring a changed file (library);
- a refused preset file skipping its slot (library and plugin);
- 128 programs instead of 512;
- a restore keeping a waiting load;
- a selection always storing the patch, even over a waiting load;
- a selection keeping no edit;
- no exact rows in the session;
- the session's changed slots ignored;
- a moved bank file not looked for by its name;
- a bank load going back to slot 1;
- a save without the current edit;
- the default bank's slot 1 not played;
- bank files listed in byte order;
- the content folder setting ignored;
- a host's own selection told back to the host;
- a restored program number off by one.

Five library breaks were caught by the library's tests alone, each where it lives. The plugin's tests never check `settled()` with a load waiting, never copy a section three levels deep, and never read one file twice through one cache. The plugin corpus's cut bank stops mid-element, so the XML parser refuses it before the end-tag check is reached.

**Measured:**
- The init patch's session is 6,078 bytes; version 1's was 6,220.
- With every row at random it is 11,623 bytes, because the off-step rows are written twice.
- The corpus's `programs` session, with two changed slots, is 17,158 bytes.
- The codec is the prototype's, so Tables 1 to 4 stand.
- **pluginval (strictness 10) and `auval -strict` pass with 512 programs**, in the plugin's own CTest tests. pluginval lists 512 programs, then runs its state and restoration tests.

**Not yet seen:** real hosts' program menus and a project reopened with its bank file missing (M1.12); Linux and Windows (the documents folder, a Windows path read on Windows; Version CI at the next `vX.Y.0`).

## What this pushes on

- **Task 3 (program change):** a program change selects slot n of the first 128, or of the current sub-bank; JUCE calls `setCurrentProgram()` only from a VST3 host's controller and an AU host's property, never from `process()`, so a host that sends program changes as processor-side automation reaches nothing (to check). Recommendation 4's fix covers a program change that lands just before a restore. *As built:* a program change crossing to the message thread should call `selectProgram()`, which keeps the edit, plays the slot and tells the host. `setCurrentProgram()` is the host's own selection and tells nothing.
- **Task 4 (the actions):** Copy, Paste, Insert, Delete and Rename act on the bank in memory and mark the slots changed (recommendation 6); Reset compares with the bank file's preset; export to and import from a folder of preset files.
- **Task 5 (the factory content):** the factory bank a new instance opens (recommendation 9), and where it lives (in the binary, or installed).
- **M1.11 (the GUI):** the LCD's "137: name", the four sub-bank buttons, the arrows, the popup of 128, the Bank menu in natural order with the loaded bank ticked, drag-and-drop, and the load reports ("slot 73 was damaged and is Init", "bank file not found").
- **M1.12 (validation):** a host's program menu in real hosts (Cubase, Logic, REAPER), names after a bank load (no `notifyProgramListChange`), and a project reopened with a missing bank file.

## References

- LennarDigital, *Sylenth1 User Manual*, v2.5, 2015, pp. 11–13 (3.5 Changing Programs, 3.8 Loading, Saving and Editing Presets).
- LennarDigital, [What's new](https://lennardigital.com/sylenth1/whatsnew.php), read 2026-12-08: v3.009 to v3.077's lines on banks and presets (above).
- Tracktion, pluginval 1.0.4, [`Source/tests/BasicTests.cpp`](https://github.com/Tracktion/pluginval/blob/v1.0.4/Source/tests/BasicTests.cpp): "Plugin programs", "Plugin state", "Plugin state restoration".
- JUCE 9.0.5: `juce_audio_plugin_client_VST3.cpp` (`getProgramListCount`, `ProgramChangeParameter`, `audioProcessorChanged`, the owned program parameter), `juce_audio_plugin_client_AU_1.mm` (`GetPresets`, `NewFactoryPresetSet`, `SaveState`, `RestoreState`, `refreshCurrentPreset`), `AU/AudioUnitSDK/AUBase.cpp` (`RestoreState`, `PresentPreset`), `juce_VST3PluginFormatImpl.h` (`syncProgramNames`, `setCurrentProgram`), `juce_ZipFile.cpp`.
- Steinberg, *VST 3 Developer Portal*: `IUnitInfo`, `ProgramListInfo`, `ParameterInfo::kIsProgramChange`, `IUnitHandler::notifyProgramListChange`.
- Apple, *Audio Unit Properties Reference*: `kAudioUnitProperty_FactoryPresets`, `kAudioUnitProperty_PresentPreset`, `kAudioUnitProperty_ClassInfo`.
- [preset-format.md](preset-format.md), [session-state.md](session-state.md), [locking.md](locking.md): what this builds on.
