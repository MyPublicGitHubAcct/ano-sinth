# How to build the layer between the host and the engine, and presets

Interop work (M1.9, M1.10) is everything between a host and the engine: host parameters and the table behind them, the host's time, the state a session keeps, MIDI control, locking, linked controls, and presets and banks. It differs from a DSP component in three ways: the host and the framework are half the system, so their behaviour is evidence; most of what is decided is permanent once released (IDs, keys, names, file formats); and the code splits between a library that must know nothing about Brutalis and a plugin that holds everything that does. This guide is the interop-specific part of the process. Read [the common process](component-process.md) first; this guide doesn't repeat it.

Begun 2026-12-07 from M1.9's seven tasks ([parameters.md](../interop/parameters.md) to [amp-envelope-link.md](../interop/amp-envelope-link.md)), with the parameter table as its worked example, and from M1.10 task 1 ([preset-format.md](../interop/preset-format.md)). Each later task adds to it.

## What is different about interop work

- **Two places for every piece of code.** `libs/interop` is a JUCE module that knows nothing about this synth: no `engine::Param`, no parameter ID, no law, label, key or default (CLAUDE.md). Everything Brutalis-specific is in `plugin/`. Each task decides the split explicitly (a recommendation of its own), and its library tests use **a table of their own**, never the plugin's: if a library test needs Brutalis to pass, the library knows too much.
- **The host and JUCE are evidence.** What a host stores, when it calls, what it records, and what JUCE 9.0.5's wrappers deliver or drop decide as much as Sylenth1 does. Read them in `external/JUCE` and record what you read, with file and function names, in the write-up's evidence section (not in the inventory, which is Sylenth1's).
- **Permanence.** A parameter ID, a menu key, a session or preset name, a lock name, a file format: once released, each is forever, or every saved project and preset breaks. Each lives on a tracked list in `tests/golden/parameters/` (later `tests/golden/presets/`) that a test checks the code against, edited by hand and never regenerated. A new name joins its list in the same change that adds it.
- **Tasks build on each other's plugin.** Each stage 1 prototypes *in front of* the previous task's plugin, unchanged (a "front end"), so the comparison with what was already built stays in the suite. M1.9 task 6's `load()` is what every M1.10 action calls.
- **Threads are part of every answer.** The audio thread never allocates, locks, parses or does I/O; the message thread does the rest; a few values cross lock-free. Every task says which thread each operation runs on, and tests the crossings under `tsan`.

## Step 1 for interop: where the evidence is

- **What a user sees of Sylenth1's state.** A third-party template of the `.fxp` ([FXPSylenth1Preset.bt](https://github.com/perivar/AudioVSTToolbox/blob/master/PresetConverter/Assorted/FXPSylenth1Preset.bt)) and its sibling converter gave every control's range, every menu's order and stored values (task 2), and which state the preset holds (Solo and Part select, task 4). **Take only what a user sees**: ranges, labels, the menus' order. Never the layout, the numbering or the encoding (the clean room; [preset-format.md](../interop/preset-format.md#sylenth1)).
- **The developer's forum answers** describe the files a user can open: `Settings.xml`'s fields, `MidiLearn.dat` (task 4, task 5), `useV2Engine` (M1.10 task 1). A fix described in a thread says what the behaviour was meant to be.
- **The changelog** dates each v3 feature and its wording is often all there is (locking, the AmpEnv link, Copy to Part).
- **JUCE 9.0.5's source.** The wrappers (`juce_audio_plugin_client`), `AudioProcessor`, `XmlDocument`, `JSON`, `ValueTree`, `PropertiesFile`, `File`. Most of M1.9's surprises were here: every wrapper drops automation offsets (task 3); VST3 asks a host to re-read values only through a program list (task 6); a change reported inside the host's own call is dropped (task 7); `ValueTree` reads a damaged stream in part (M1.10 task 1); the VST3 program parameter exists only above 1 program and its count is fixed at construction, and no wrapper ever calls `changeProgramName()` (M1.10 task 2); a MIDI program change reaches the block as MIDI from an AU host and from a VST3 host's legacy event, which the SDK documents as output-only but JUCE's own hosting sends (M1.10 task 3).
- **Other products' sources and manuals** as design evidence: how Surge XT and Vital version their presets, how Softube and Arturia lock (task 6), how hosts record a parameter that moves another (task 7). Say clearly in the write-up that they are not Sylenth1's.
- **Host behaviour reports** (JUCE's forum, KVR, Steinberg's portal) for what REAPER, Live, Bitwig and Logic do. They are anecdotes: test what you can with pluginval, auval, the offset hosts and, where it matters, one host by hand.

## Step 2 for interop: the prototype

- **Two test assemblies.** `tests/interop/<x>_candidates.*` holds the generic part on a toy table (the binding candidates, the preset codec); `tests/plugin/<x>_candidates.*` holds it on Brutalis's table with the real processor and JUCE's real classes. The plugin one includes the interop one: the generic code is prototyped once.
- **A front end, not a fork.** Task 5's MIDI control, task 6's loads and task 7's link were each a class in front of the previous task's `PluginProcessor`, calling its public interface. Nothing in `plugin/` changes in stage 1.
- **Every candidate a setting** of one `Settings` struct, the expected recommendation first in each enum (the common process). A toy table with a **version 1 and a version 2** that makes one change of each kind (a rename, an inserted row, a widened range, a changed law, a grown menu) answers every compatibility question at once (M1.10 task 1, table 3).
- **Use the plugin's own types for the result.** A prototype load builds an `interop::Patch` and calls the real `load()`; a prototype session is a `SessionState`. Stage 2 then compares like with like.
- **Model the host when the host is the question.** Task 7's host model recorded from JUCE's own listener calls in read, touch, latch and override modes; task 3's offset hosts loaded the built plugin through its VST3 and AU entry points. A model that only replays what you expect proves nothing: drive it from the plugin's real notifications.

## Step 3 for interop: the measurements

| Question | Measurement | Where it is |
|---|---|---|
| Does it reach the engine right? | The plugin against a reference (the `Synth` alone fed every output at each block's start), to the bit at host blocks 1/37/4096 | The table's processor ([parameter-table.md](../interop/parameter-table.md)); every later task |
| Does a value come back exactly? | Save, load, compare every row's host value bitwise, over random patches across every row's range | Session table 1b; preset tables 1 and 2 |
| What does a host see and record? | The host's calls (gestures, values, notifications) in order, from JUCE's own listeners; a host model's lanes after a pass | Link tables 1–4 |
| Is it late or torn? | The sample a change reaches the engine; a block that starts with part of a patch; a read that mixes two blocks; for anything that crosses to the message thread, the delay in *audio* time at real time and at 10× and 100× render speed | Bridge tables; locking table 1; session table 7; program change table 1 |
| What does a user hear? | The click measure at a load (against the larger of both patches' own edges); dB from the original after a reset or a restore; for a generated patch (Randomize), the share silent and past full scale over hundreds of rendered draws, and what each silent or loud draw had | Locking table 3; session table 5 |
| Does an old file still load? | A version 1 file in version 2, with and without its steps: which rows changed meaning | Preset table 3 |
| Is the loader robust? | Thousands of mutations per encoding (flips, cuts, insertions, deletions): refused, loaded whole, loaded in part, crashed | Preset table 4 |
| What does it cost? | µs a block on the audio thread (with the engine's own share subtracted); µs and bytes for a save and a load | Table 7 of the table; MIDI control's cost; preset table 1 |
| Do the validators pass? | pluginval at strictness 10 and `auval -strict`, with the feature built in (a scratch copy in stage 1: a patch applied by a script, one build per candidate) | Link's validators; banks' table 6 ([try-programs.sh](../../tests/plugin/banks/try-programs.sh)) |

## A worked example: the parameter table (M1.9 task 2)

The table is the clearest example because it touches every kind of interop question: a permanent list, laws, text, defaults, and coverage of the engine.

1. **Identify** ([860bbb0](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/860bbb0)). The evidence was the decisions already taken in M1.1–M1.8 (each a requirement), the inventory's open questions (56 rows still wait on one), and the preset template and converter, which gave every control's range and every menu's stored value k/(n−1). The inventory's §17 gained "The parameter table: what is known", and HP2 (how a host value maps to a menu) gained the evidence without being settled.
2. **Prototype.** `makeTable(Settings)` builds the whole table in a `constexpr` function for three axes: one knob or two rows per synced control; a menu read rounded or in bands; the extensible menus' capacity (16, exact, 32). A processor bound the table through task 1's binding; a reference fed the `Synth` every output at each block's start.
3. **Measure.** Coverage by `static_assert` (262 engine inputs: 227 outputs, 35 excluded with reasons); every law at five host values; the text's round trip (two decimals of a law's Hz lose 5.1% of the chorus Rate's travel, so laws got four significant digits); both menu readings decode every stored value alike and disagree between entries on about a fifth of the range; capacity 16 keeps every host value when an entry is appended; the defaults against the engine's fresh state (three oscillators' Voices 0 make the init chord 12.4 dB quieter each); the table's own cost about 4 µs of a 334 µs block that changes every row.
4. **Decide** ([4b7616f](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/4b7616f)). Ten recommendations, three of them choices (one knob per synced control, the free laws left as placeholders, a capacity of 16). The owner chose every one.
5. **Build** ([fae1866](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/fae1866)). `libs/interop` gained only what is generic: text and parse hooks on `ParameterSpec` that may read other rows, and `RowValues`. Everything else went to `plugin/`: the laws, the table, the text, `EngineOutputs` (an output sent only when it changes), the menu keys. The tracked lists gained 212 IDs and every menu key. The plugin matched the prototype row for row, law for law, and to the bit in audio at host blocks 1/37/4096.

What it left for later shows how interop decisions travel: the keys it put on the tracked list are what M1.10's presets store; the capacity of 16 that was right for automation was wrong for a CC (task 5, below); and its five defaults off the host's grid were found only in task 4.

## Step 4 for interop: building it

The common process's step 4 holds. What interop adds:
- **Tests against an inert stub first**, then the real code, so each test is known to fail (M1.9 counted 14 of 14 breaks caught in task 4, 19 of 19 in task 7).
- **Bit for bit the prototype**, in everything observable: the audio, every host message in order, every row's value, the bytes of a saved session or file.
- **The tracked list in the same commit**, and its test: the code's names must be exactly the list's.
- **A corpus for a file format** (M1.10 task 1): files written once by a hidden generator that writes only what is missing, each with an expectation built without the loader (the patch it must load to, every float as its bits), then never regenerated. A test loads every file in every later build. Keep the files' bytes out of git's line-ending conversion (`.gitattributes`).
- **The fuzz test over more than one seed**: stage 1's seed never cut a preset inside its root's start tag, which JUCE reads as an empty root; stage 2's second seed did.
- **The audio thread checked twice:** `AllocationCounter` around `processBlock()` with the feature busy, and a `tsan` test with the message thread, the host's thread and the audio thread all running (`tools/check.sh --tsan`).
- **pluginval and auval** at the end of every task, through `ctest -L pluginval` and `ctest -L auval`.
- **One host by hand** only where a model can't answer (task 7's REAPER procedure), written as a procedure the project owner can follow, and carried to M1.12.

## Common decisions

| Question | Seen in | What decided it |
|---|---|---|
| Is it a host parameter, interface state, a global setting or preset state? | Tasks 2 and 4 (Solo, Part select, tuning, the modulation menus) | What a load must change and what it must not: a preset changes the sound only. |
| Host value or the row's own units when stored? | Task 4 (the session), M1.10 task 1 (presets) | Only the host value comes back exactly (0 of 22,000 values differ; in its own units 1,808 do). |
| By key or by position? | Task 2 (the menus), M1.10 task 1 | By key wherever a list may grow or reorder: no step needed when it does. |
| Where does a change reach the engine: at its sample, at a block's start, from the timer? | Tasks 3, 5, 6 | The host's points and a CC at their samples; a whole load before a block; the host told from the timer. |
| How is the host told? | Tasks 5, 6, 7 | From the message thread, never the audio thread (JUCE's listener lock); not at all for a mirrored copy of the host's own automation. |
| Global or per instance? | Task 4 (settings), task 5 (the learned map), task 6 (locks) | Each instance owns what changes a project's sound; the per-user file holds new instances' defaults and what is truly the user's (the learned map). |
| What a newer file does | Task 4 (the session), M1.10 task 1 | Loads what this build knows and reports the rest. |
| How strict a load is | M1.10 task 1 | Unknown and missing names tolerated; a damaged value refuses the whole file. |

## Things to watch out for

- **A value at its default must reach the engine as the default itself.** Five rows' defaults (Mix A and B, the chorus's Mix, the delay's Feedback, the compressor's Threshold) aren't on the host's grid; through the host value they come back a rounding off. `valueAt()` gives the default exactly at the default's host value (task 4).
- **Choose a test value off every grid.** A pickup test at host value 0.5 sat exactly half a CC step from 63, so it passed or failed on float rounding (task 5); a lane stepping at multiples of 64 hid a block-late mirror at blocks of 64 (task 7). Use 0.3, offsets of 100, and keys off the block starts.
- **Hear what you test.** Part B is silent in the init patch (B1 and B2 at 0 voices), so a test of part B's envelope heard nothing (task 7); a test that compares the plugin with itself must also require the output's energy.
- **A thread test can end before its subject.** In debug a rebuild outlasted a fixed-length render loop (task 4): run until the thing under test has finished.
- **A test's reference must take what the code takes.** The plugin sends `parameter.value()`, the host value read back, not the literal you set (task 4).
- **Count what a load is made of, not only whether it is valid.** A cut binary preset is a *valid* patch with the rest at defaults; only comparing it with the original showed the partial load (M1.10 task 1).
- **JUCE writes CRLF by default** in XML and JSON; a file people diff wants LF. And float `std::to_chars`/`from_chars` don't exist at the macOS 12.0 deployment target: write numbers through a classic-locale stream (task 4, M1.10 task 1).
- **A validator passing isn't the feature being safe.** pluginval selects a random program before each state restore, but compares values at once, before any block; a load still waiting then lands after the restore and nothing sees it (M1.10 task 2). Ask what each validator test actually checks, and test the gap yourself.
- **A wall-clock delay is an audio-time delay times the render's speed.** The message thread's timer ticks in wall-clock time, and an offline render runs blocks many times faster: a program change through the 30 Hz timer lands up to 33 ms late live, but 3.3 s of audio late in a render at 100× (M1.10 task 3). Simulate the host's speed when you measure anything that waits for the message thread.
- **Count the causes, not only the rate.** Randomize's silent draws were expected to come from Polyphony and the oscillators' voices; counting what each silent draw had showed the filters' input "-" silenced more than everything else together, and that the loud draws were the oscillators' volumes added up, not any one knob (M1.10 task 4, tables 2 and 2b). A guard on the wrong control would have changed nothing.
- **A list in a bank saved as differences.** Shifting a bank moves every slot after the edit, and the session holds every slot moved: an insert at the bank's first slot puts the whole bank in the session (M1.10 task 4, table 3). Measure an edit's cost where it is stored, not only where it runs.
- **The fuzz corpus is fixed.** Seed the mutations with a constant (with a NOLINT saying why), so a failure reproduces.

## Pitfalls

| Pitfall | What went wrong | How it was found | The fix |
|---|---|---|---|
| **A capacity right for automation, wrong for a CC** | The five extensible menus' 16 host steps put 40–96 of 128 CC values past the real entries (task 5, table 2). | Measuring every row's CC law over 0–127. | A CC reads a menu over its real entries, in equal bins. |
| **Pickup by equality** | A knob waiting for a CC to equal its value never picked up on a third of the default knobs (task 5, table 5). | The takeover table over the 77 default knobs. | Pickup (a per-user option, off by default) by crossing or within half a step. |
| **A restored session without its arpeggiator** | The rebuild set the arpeggiator's switch with `setImmediately()`, which the engine takes only at the next reset (task 6, table 6). | Locking's measurement of a restore, compared with an immediate load. | The rebuild applies the switch so it takes effect, tested first. |
| **A click metric that measured the patch** | Comparing the largest step after a load with the 10 ms before it read the new patch's own edges as a click (task 6). | Turning the effects off made the "click" larger. | Measured against the larger of both patches' own edges. |
| **A mirrored copy recorded a tick late** | Telling the host from the timer stamps a mirrored value up to 33 ms after its cause; a latching host re-records it every pass and an overriding one disables the lane (task 7, table 4). | The host model over repeated passes. | The host's own automation is mirrored but not told. |
| **A binary format that loads in part** | JUCE's `ValueTree::readFromStream` returns what it read before the damage; 879 of 1000 cut presets loaded (M1.10 task 1, table 4). | The fuzz test compared cut files' loads with the original. | A text encoding; a cut document has no closing tag (but see the next row). |
| **A cut file JUCE reads as an empty root** | JUCE 9.0.5's parser returns the root, with no error, from text that ends inside its start tag (`<brutalis_preset format="1"`); every row would then load at its default (M1.10 task 1, stage 2). Stage 1's fuzz test never cut there and measured 0 loads in part. | Stage 2's fuzz test, over a second seed. | A whole file must end with its root's end tag; a corpus case and a library test pin it. |
| **A program selected before a restore wins** | A selection posts a `load()` that the next block takes; `setStateInformation()` restores at once but leaves the waiting load, so the project reopens with the program selected before it (M1.10 task 2). pluginval's state tests do this and pass. | A prototype test: select, restore, run a block, compare with the saved patch. | A restore drops a waiting load (stage 2); the prototype posted the restored patch after the restore. |
| **A new instance's patch stored in slot 0** | A browser that started at slot 0 kept "the edit" of a new instance (its init patch) in slot 0 at its first selection (M1.10 task 2). | The changed-slots session test found two slots changed, not one. | No slot selected until the first selection. |
| **A zip reader that trusts the archive** | JUCE's `ZipFile` never checks an entry's CRC and asserts (debug) on damaged dates and non-UTF-8 names, so a fuzz test stops in the debugger; an inserted byte loses every later entry (M1.10 task 2, table 2). | Fuzzing the archive bank. | Recorded; the inline XML bank recommended, with UTF-8 checked before JUCE parses it. |
| **A preset can't carry a value between steps** | Task 1's format snaps a stepped row and stores a menu row as its key, so a session holding the patch only as a preset brought 87 rows back changed after random host values, and pluginval wants the state read back byte for byte (M1.10 task 2, stage 2). | A test that sets every row at random, selects programs, restores and compares the bytes. | The session also writes the exact host value of each row the preset doesn't read back to the bit; usually none. |
| **A host's own selection told back** | JUCE's VST3 controller reports a program change it is told of as an edit of its program parameter, a gesture the host never made (M1.10 task 2). | Reading the wrapper while building recommendation 3. | `setCurrentProgram()` tells nothing; the processor's own selections do. A listener test counts them. |
| **A menu with no labels** | The phaser's LFO rate is a menu of note values: `labels` empty, `steps` set. A randomizer that took a menu's entries from its labels drew it as a knob, and the preset codec snapped the draw to a step, so it didn't come back exactly (M1.10 task 4). | The round trip through the preset codec of every random draw, in the test. | A menu's entries are its labels, or its steps when it has none. |
| **A tree copied by recursion** | A section holding its children copied itself through `std::vector`, once per level; clang-tidy's `misc-no-recursion` flagged it, partly in the SDK's headers, where no NOLINT reaches (M1.10 task 2). | The gate's clang-tidy. | The children's copy, and the XML conversions, walk the tree with a list of their own. |
| **A check no test could reach** | A MIDI selection put its request back if a load was waiting, guarding a load posted between the block's take and the selection; removing the check failed nothing, because no single-threaded test can open that gap (M1.10 task 3). | A deliberate break that every test survived. | Close the gap instead of guarding it: the block holds the switch across the take and the selection, and every load is posted under the same hold, so the check went. |
| **A stub that passes a property test** | "Allocates nothing" and "two threads race on nothing" hold for a stub that never selects (M1.10 task 3). | Two library tests and one plugin test passed against the inert stub. | Each property test first requires that the work happened (a selection made, selections counted). |
| **An entity test that expected the wrong failure** | A billion-laughs preset loaded, as the name `j`: JUCE doesn't expand DTD entities in attributes (M1.10 task 1). | The hostile test failed. | Recorded as the expectation: harmless, no expansion, no file read. |
| **An action named after a host call** | The decision named Reset's call `reset()`, which is `AudioProcessor::reset()`, the host's call to clear the audio state; the processor already overrides it, and a test's `p.reset()` would compile with no action at all and reset the engine instead (M1.10 task 4). | The real definition clashed with the processor's override. | `resetPreset()`. Check a new processor call's name against `AudioProcessor`'s before the tests are written. |
| **A check another check shadows** | A panel's paste checks the panel's name, but Brutalis's panels each have their own rows, so another panel's text was always refused first for lacking them; removing the name check failed nothing (M1.10 task 4). | A deliberate break that every test survived. | A library test gives two panels the same rows, where only the name can refuse. A generic check is tested where it alone decides. |
| **The engine's fresh state taken for the init patch** | The benchmark patches leave unset what a fresh `Synth` already has; four of its inputs (two Syncs, two note entries) aren't the table's defaults, so the patches as presets first played 2.6 and 1.3 dB apart (M1.10 task 5). | Rendering each patch through the processor against the engine. | Build such a preset over the fresh engine's context, and state every input a baseline depends on. |
| **A round value no host value reaches** | `min + (max − min) × n` lands on 0.3 or 4.0 for no float `n`; the nearest is a float or two off, so a golden case's settings can't become a preset to the bit (M1.10 task 5, table 4). | Inverting every case through the table's laws and checking each setting to the bit. | Inverting by bisection, then a scan of the neighbouring floats; a setting none reaches is reported as "the nearest", and test patches stay in code. |
| **One row, several engine inputs that disagree** | Brutalis's one Sync feeds the LFOs', the delay's and the arpeggiator's; the fresh engine has the first off and the others on, so one patch (`everything`) can't be held (M1.10 task 5). | Its preset played 0.3 dB from its sound: a different sound. | Recorded; the inversion puts last the Sync the patch uses. |
| **A tidy fix that builds only on libc++** | clang-tidy's `readability-qualified-auto` asks for `const auto*` on what `std::ranges::find()` returns over a `std::array`: a pointer in libc++, a class in MSVC's library (M1.10 task 4). | Reading the suggestion before applying it. | A range-for over the array, which needs no iterator type. |

## Checklist (stage 1)

- [ ] The task's hand-offs read in PLAN.md; each is a requirement in the prototype.
- [ ] Sylenth1's evidence in the inventory (what a user sees, never the file's layout); JUCE 9.0.5 read in `external/JUCE` and recorded in the write-up; other products named as design evidence.
- [ ] The generic part on a toy table in `tests/interop/`, the plugin part on Brutalis's table in `tests/plugin/`, in front of the previous task's plugin, unchanged.
- [ ] Every candidate a setting; for anything stored, a version 1 and a version 2 of the toy table.
- [ ] The thread of every operation named; a `tsan` test where a value crosses.
- [ ] Exactness to the bit, block independence at 1/37/4096, no allocation on the audio thread; for a loader, a fuzz test.
- [ ] The report's tables; the write-up in its house order; the split between `libs/interop` and `plugin/` a recommendation; every new permanent name listed for the tracked list.
- [ ] PLAN.md's status; the docs index; this guide.

## Checklist (stage 2)

- [ ] The prototype's `Settings{}` is the decision.
- [ ] Library tests on their own table; each run against an inert stub first, the breaks counted. A test that passes against the stub is a property that holds for doing nothing: make it require the work first.
- [ ] A break that no test catches: either a test is missing, or the code guards a case that can't be reached deterministically. Prefer closing the case off over guarding it. In generic code, the case may be reachable only on another table: test it there.
- [ ] Bit for bit the prototype: audio, host messages, rows, bytes written.
- [ ] The tracked lists updated in the same commit, and their tests.
- [ ] `tools/check.sh` and `tools/check.sh --tsan`; pluginval and auval.
- [ ] The write-up's As built and What this pushes on; PLAN.md; this guide.
