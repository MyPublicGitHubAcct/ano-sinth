# The state outside presets: interface state, global settings, the readouts and the session

M1.9 task 4: everything a plugin keeps that isn't a preset's parameter, where it lives and how it moves between threads. This page covers:

- **Theory:** the five kinds of state a synth plugin holds (preset, interface, instance, global, readouts), what a host stores for a session and when it hands it back, what "global" can mean for a setting, and how values cross between the GUI, the host and the audio thread.
- **The evidence:** what Sylenth1 keeps where (its `Settings.xml`, its `MidiLearn.dat`, its preset), what JUCE 9.0.5's wrappers do with a plugin's state, and what the plugin as built keeps today: nothing.
- **The prototype:** a processor on task 3's plugin's engine path with every candidate as an axis: four encodings of the session, two kinds of entry for a row, two scopes for the global settings, two ways to apply a new oversampling factor, three answers to a restored seed, two ways to publish the readouts.
- **What it measured**, what the build found, **the recommendations** for the project owner (four of them choices), **the project owner's decision** (every recommendation), and **as built**: the cells, the sequence lock, the session's sections, the settings file and the seeds in `libs/interop`, and the plugin's settings, session and readouts.

**Status:** done (2026-12-06). The project owner chose every recommendation the same day ([the decision](#the-project-owners-decision-2026-12-06)), and stage 2 built it ([as built](#as-built)).

## Theory

### Five kinds of state

A preset is the sound. A plugin also holds things that aren't the sound, or aren't the preset's to keep:

| Kind | Examples here | Who changes it | Kept where | Reaches the engine |
|---|---|---|---|---|
| **Preset state** | the 220 host parameters; the 20 modulation menus, stored by key (M1.5) | the GUI, the host's automation, MIDI | the preset (M1.10, D7) and the session | as events at their samples (tasks 1–3) |
| **Interface state** | Solo, Part select (M1.4 task 5), the arpeggiator's step page (AR19) | the GUI only | the session, never the preset or the host's automation | Solo and Part select as events; the page not at all |
| **Instance state** | the engine's seed (task 1) | nobody: drawn at construction | the session | at construction (the seed is a constructor argument) |
| **Global settings** | the two oversampling factors (M1.8 task 5), master tuning, drift (M1.1), the MIDI learn map (task 5) | a settings page, or a file | a per-user settings file, and perhaps the session | tuning as an event; drift and oversampling as below |
| **Readouts** | the meter's reading and over light per channel (M1.4 task 4); the Voices readout, active and maximum (M1.4 task 2) | the audio thread | nowhere: recomputed every block | the other way: the engine to the GUI |

### What a host stores for a session

A host saves a project by asking each plugin for an opaque block of bytes (`getStateInformation()`) and gives the block back when the project opens (`setStateInformation()`). What goes in it is the plugin's choice. The host also uses it to **duplicate a track**: it asks the original for its block and gives it to a new instance. So whatever the block holds is copied to the duplicate, the engine's seed included.

The host may call either at any time, including while the audio thread renders, and from a thread of its own. VST3 says the message thread; JUCE documents no thread. A load may come before or after `prepareToPlay()`.

### Global settings and their scope

"Global" can mean two things:

- **One value per user**, read by every instance. Change it and every project changes, including ones saved years ago. This is Sylenth1's model.
- **One value per instance**, saved with the session, with the user's file supplying the default for new instances. A project then reopens as it was saved, on any machine, and the user's file is only where new instances start.

The difference matters for anything that changes the sound. Master tuning at 432 Hz is a quarter-tone flat of a project made at 440. Drift changes every note's pitch. The oversampling factor changes the filters and the reverb slightly ("slightly different", the developer said of his render setting, [engine-oversampling.md](../dsp/engine-oversampling.md)).

### Crossing threads

Three hand-offs, each lock-free, because the audio thread may not wait (CLAUDE.md, real-time safety):

- **GUI or host to audio:** a value that is a *state*, not a history: the last value is all that matters. Task 1 measured three ways for parameters and chose **dirty bits** (an atomic value plus a bit per row; a value set twice before a block arrives once, at its last). A lock-free queue can lose the last change when full ([parameters.md](parameters.md)). Interface state and menus have the same shape.
- **Audio to GUI:** the readouts, written after each block and read at the GUI's 30–60 Hz. Separate atomics are lock-free, but a reader can mix two blocks' values (left from block *k*, right from *k*+1). A **sequence lock** (a counter made odd while the writer writes, even after; the reader retries if it changed) gives one block's values. The writer never waits in either case, and only the GUI ever retries.
- **A change that needs `prepare()`:** a new oversampling factor allocates and silences the engine (M1.8 task 5), so it can't happen on the audio thread. JUCE's `suspendProcessing(true)` sets a flag under the callback lock, which every wrapper holds around its render. Once the call returns, no block runs, and a block that comes outputs silence. The message thread can then rebuild the engine and resume.

## The evidence

### Sylenth1

Inventory [§17, The state outside presets](../reference/sylenth1-features.md#the-state-outside-presets-what-is-known) (SS1–SS6). In brief:

- **One settings file per user, read at start.** `Settings.xml`, in the data folder's `Config` (MENU → Open Data Folder), holds `<Oversampling realtime="1" render="1"/>`, `<GlobalTuning frequency="440" oscdrift="0.015"/>`, `<MIDI controlchanges="0" programchanges="0" pitchbend="1" autoswitchonlearn="0"/>` and `<Compatibility useV2Engine="1" displayCutoffInHz="0"/>`. Every instruction for a change ends "save and restart Sylenth1" (the developer, 2019 and 2026), and users write "When Sylenth1 starts the next time, the new settings will be applied." A missing file is an error dialog ("Error loading Sylenth1 settings file (file not found)"). On Windows a `DataPath` registry value says where the folder is.
- **Learned CCs in a file of their own**, `MidiLearn.dat` in the same folder (the developer, 2026: clear every link by overwriting it).
- **Global, though the developer hesitated.** On drift: "it might be better if it were a preset specific parameter indeed", then "it's probably best to just put it in the global settings for the current instance" (2022). A user worried it "will change how previously stored presets will sound"; another asked for "a menu option per saved instance". The developer plans "a settings page to the graphical interface" (2019).
- **Global settings change old projects.** In 2026 an old project's patches were silent under v3's engine. The fix was `useV2Engine="1"` in `Settings.xml`, a global switch for a per-project problem.
- **The v2 preset holds Solo and Part select** (`Solo`, `YPartSelect`, inventory §17's template). That is evidence against our decided reading (interface state) for Sylenth1, not for ours (M1.4 task 5, PS4).
- **A project may hold the whole bank.** One user: saving a project saves "the entire bank of 512 presets you were working with". Unconfirmed (SS4).

### JUCE 9.0.5

Read in `external/JUCE` (tag 9.0.5):

| | What it does |
|---|---|
| **VST3 state** | `getState()` calls `getStateInformation()` and appends JUCE's own private block (the bypass) with a magic tail; `setState()` strips it before `setStateInformation()`. The controller's `setComponentState()` (message thread, asserted) then reads **every parameter's `getValue()`** and tells the host the values changed. While the state loads, `inSetState` stops JUCE passing parameter notifications back to the host. |
| **AU state** | `SaveState()` stores our block in the AU's class-info dictionary under `jucePluginState`, beside AU's own parameter list; `RestoreState()` **removes AU's parameter data first**, so only our block restores values. |
| **Thread** | Neither the VST3 nor the AU wrapper takes a lock around the state calls or moves them to another thread: they run on whatever thread the host calls on, while the audio thread may be rendering. |
| **Suspending** | `suspendProcessing(b)` sets `suspended` under `callbackLock`. The VST3 and AU v2 wrappers and `AudioProcessorPlayer` take `callbackLock` around every render and output silence while suspended. |
| **Real time or offline** | `setNonRealtime()` comes before `prepareToPlay()` (AU, AUv3; VST3 sets processing up again), so the factor in use is known at each prepare ([engine-oversampling.md](../dsp/engine-oversampling.md)). |
| **A settings file** | `PropertiesFile`: XML (or binary), an optional `InterProcessLock` around each read and write. It saves on a message-thread `Timer` after `millisecondsBeforeSaving` (3 s by default), or at once at 0, or only on `save()` below 0. It **doesn't watch the file**: another process's write is seen only on `reload()`. Its default place is `userApplicationDataDirectory`: `~/Library/Application Support/…` on macOS (JUCE moves old `Preferences` files), `%APPDATA%` on Windows, `$XDG_CONFIG_HOME` or `~/.config` on Linux. |
| **Encodings** | `copyXmlToBinary()` wraps XML with a magic number and a size; `XmlElement::setAttribute(double)` writes up to 17 significant digits, so a float survives (table 1). `Identifier` is documented for `a-zA-Z0-9_-:#@$%`, **without `.`** (not checked); a ValueTree of our IDs stores `.` as `:`. XML names allow `.`. |

### The plugin as built

[plugin_processor.cpp](../../plugin/source/plugin_processor.cpp) after task 3:

- **`getStateInformation()` writes nothing** and `setStateInformation()` reads nothing. A project reopens at the init patch.
- **Solo, Part select and the 20 menus have no path to the engine** (no GUI yet, no cells); the menus sit at None.
- **Drift is never set**, so it is off, though M1.1 decided it on by default at 1.5 cents.
- **The oversampling factor is never set**, so the engine runs at the library's 1×, though M1.8 task 5 decided 2× in real time and 4× for rendering.
- **Master tuning is never sent**; the engine's 440 Hz is the default.
- **Nothing publishes the readouts.**

## The prototype

In `tests/plugin/` ([state_candidates.hpp](../../tests/plugin/state_candidates.hpp)): `StateProcessor`, task 3's plugin's engine path (the `ParameterBinding`, `EngineOutputs`, `EngineFeed` and the `Synth`) without the host bridge, which is orthogonal and which none of the sessions here use. Rows reach the engine at offset 0 of the next block, as the plugin's do without host points. It adds:

- **`StateCells`:** an atomic float and a dirty bit per cell, written on any thread, drained by the audio thread once a block. A cell set to the value it holds marks nothing. 27 cells: Solo, Part select, the step page, the four settings, 16 destinations and 4 misc sources. Solo, Part select, the menus and tuning become events at offset 0; drift goes to the voices' `PitchDrift::setDepthCents()` before the block renders (no `Param` covers it); the page and the factors reach no event.
- **`SettingsStore`:** a `PropertiesFile` at a given path, XML, an `InterProcessLock`, saved explicitly; it gives its values to the instances attached to it.
- **`ReadoutPublisher`:** the meter's reading and over light per channel, the active and maximum voices and the active notes, and the block's number, published at each block's end.
- **The session** (`Snapshot`): a version, the seed (hex), every row by ID, the menus by key under persisted names (`mod.lfo_1.destination_1`, `mod.misc_1a.source`, …), the interface state (`ui.solo`, `ui.part`, `ui.step_page`) and, in session scope, the settings (`settings.master_tune`, …). A load ignores names it doesn't know, puts rows it doesn't find at their defaults and menus it doesn't hold, or whose key it doesn't know, at None (M1.10's rule).
- **The rebuild:** with the audio suspended, a new `Synth` with the seed, the init patch, the cells, the factor, `prepare()`, then every output away from the init patch, then the swap.

| Axis | Candidates |
|---|---|
| Encoding | **xmlJuce** (XML through `copyXmlToBinary()`, numbers as JUCE writes a double); **xmlExact** (the same, numbers as `max_digits10` digits in the classic locale); **valueTree** (JUCE's binary stream); **json** (`juce::JSON`) |
| A row's entry | **hostValue** (0–1, what the parameter holds); **rowUnits** (the row's value in its own units, set back through `normalisedOf()`) |
| Global settings | **global** (one value per user, every instance changed live, nothing in the session); **session** (each instance's own, saved with the session; the file the default for new instances) |
| A new factor | **suspend** (rebuilt at once); **nextPrepare** (taken at the host's next `prepareToPlay()`) |
| A restored seed | **ignore** (today: nothing is saved); **rebuild** (the engine rebuilt with the session's seed); **unlessTaken** (as rebuild, unless another live instance in the process holds that seed: a duplicated track keeps its own) |
| Readouts | **atomics** (one per value); **seqlock** (the same under a sequence counter) |
| Solo on load | **restore**; **off** |

Tests ([state_candidates_test.cpp](../../tests/plugin/state_candidates_test.cpp), `[state]`) and the report ([state_report.cpp](../../tests/plugin/state_report.cpp)):

```sh
cmake --build --preset relwithdebinfo --target brutalis_plugin_tests
build/relwithdebinfo/tests/plugin/brutalis_plugin_tests_artefacts/RelWithDebInfo/brutalis_plugin_tests "[state-report]"
```

## What it measured

Apple M-series, macOS, Apple Clang, `relwithdebinfo`, 48 kHz.

### Correctness (the tests)

- **Every encoding reads back every row within one ULP**, and xmlExact and valueTree to the bit; menus, interface state, settings, seed and version come back as written.
- **A session restores into a new instance:** rows to the bit (host values), menus, interface state, settings and the seed; nothing unknown, nothing missing.
- **A load:** an ID or a `ui.` name it doesn't know is ignored and counted; every row the session lacks takes its default; a menu it lacks, or with a key it doesn't know, is None. **Data that isn't a session changes nothing**, in every encoding.
- **Interface state, menus, tuning and drift reach the engine at the next block's first sample:** the processor is the `Synth` given those events itself, to the bit, through Solo on Part B, Solo off, three menus, 432 Hz and drift off; the event counts match block for block.
- **The settings file:** in global scope a change reaches every running instance; in session scope it reaches only new ones; the file holds it. Another process's write is seen when the file is read again, and not before. A missing file and a broken one give the defaults, and the next write replaces it.
- **A session reopens with its own settings in session scope** (saved at 432 Hz, the user's file at 440 by then: 432) **and the user's in global scope** (440).
- **A new factor:** suspend changes the engine's factor at once with one rebuild; nextPrepare waits for `prepareToPlay()`; a change to the factor not in use rebuilds nothing; `setNonRealtime(true)` and a prepare take the render factor; the rebuilt engine plays.
- **A restored seed:** a passage after a reset is the original's to the bit when the seed is rebuilt, and differs when it is ignored (drift on). With unlessTaken, a duplicate made while the original lives keeps its own seed, an instance loading its own state keeps its seed, and a reopened project (the original gone) takes the saved one.
- **Solo off on load** loads Solo off and keeps Part select.
- **The readouts** equal the engine's meter and allocator after the block. Under a reader thread **the seqlock never mixes two blocks**.
- **Nothing allocates in a block** with Solo, Part select, the page, a menu, a misc source, tuning, drift and a row changing every block, and the readouts published.
- **Threads:** a GUI thread setting cells and rows, reading the readouts and saving the state, while the host renders and the message thread rebuilds the engine six times. Clean under ThreadSanitizer (`tsan`, all 18 cases).

### Table 1: the session state, every row moved (median of 15 runs)

| Encoding | Bytes | Encode (µs) | Decode (µs) | Rows not exact | Largest error (ULP) |
|---|---|---|---|---|---|
| XML, shortest exact numbers | 7,594 | 167 | 211 | 0 of 220 | 0 |
| XML, JUCE's numbers | 9,156 | 216 | 181 | 0 of 220 | 0 |
| ValueTree, binary | 6,952 | 98 | 135 | 0 of 220 | 0 |
| JSON, JUCE's numbers | 9,409 | 293 | 100 | 0 of 220 | 0 |

Every encoding is exact for floats, so they differ only in size, speed and whether a person can read the file. All four are a few KB and under 0.3 ms, a cost paid at a save or a load, never on the audio thread.

### Table 1b: what a row's entry holds

Every row moved, saved, and restored into a new instance:

| Entry | Rows whose host value differs | Rows whose value differs |
|---|---|---|
| the host value | 0 of 220 | 0 |
| the row's value in its units | 128 of 220 | 5 |

A row's value in its own units goes back through the law to a host value, which comes back a rounding off for 128 rows. For 5 the value the engine takes moves as well. The host value is what the parameter holds and what a host's automation lane draws, so it comes back exact.

**Five rows' defaults don't come back from their own host value:** `mix.a`, `mix.b`, `fx.chorus.mix`, `fx.delay.feedback` and `fx.comp.threshold` (Mix's 10 / 1.5 among them, as task 3 found). A fresh engine has the default itself; once anything sets these rows through their host value (a restored session, a host resending defaults), the engine plays them a rounding off. See What the build found.

### Table 2: a session load into a prepared instance (µs, median of 15)

| Seed | Decode and restore | Of which the engine's rebuild (audio suspended) |
|---|---|---|
| ignore | 239 | - |
| rebuild | 1,463 | 1,199 |

### Table 3: the settings file (median of 15)

| Read (µs) | Write (µs) | Bytes |
|---|---|---|
| 79 | 452 | 280 |

### Table 4: a new oversampling factor, rebuilt at once (48 kHz, blocks of 512; median of 15)

| Factor | Construct and set (µs) | `prepare()` (µs) | Audio held off (µs) | Host blocks of silence |
|---|---|---|---|---|
| 1× | 89 | 880 | 978 | 1 |
| 2× | 85 | 1,024 | 1,142 | 1 |
| 4× | 84 | 1,271 | 1,374 | 1 |
| 8× | 91 | 1,811 | 1,903 | 1 |
| 16× | 89 | 2,850 | 2,946 | 1 |

A rebuild holds the audio off for 1–3 ms, at most one host block of 512 (10.7 ms). Constructing the engine is 0.09 ms; the rest is `prepare()` allocating at the new factor. Sylenth1 needs a restart.

### Table 5: a passage after a reset, restored into an instance with another seed, against the original (dB re the output)

8 notes, Osc A1 at 4 voices, the chorus on; the original saved, reset and played; the restored one loaded, settled, reset and played.

| Drift | Seed ignored | Seed restored (rebuild) |
|---|---|---|
| 1.5 cents (the decided default) | −4.7 | to the bit |
| 0 | to the bit | to the bit |

With drift on, an instance that doesn't restore its seed plays its project differently: each voice's drift is drawn from it. With drift off, nothing else in this patch depends on the seed. Noise, the LFOs' random waveforms and Retrig off do (M1.1, M1.2).

### Table 6: the audio thread, 8 held notes, blocks of 512 (µs a block, median of 15)

| Processor | Oversampling | Drift 0 | Drift 1.5 cents (on) |
|---|---|---|---|
| the plugin as built (never sets drift or oversampling) | 1× (the library's default) | 553.4 | - |
| the prototype, nothing changing | 1× | 551.7 | 552.8 |
| the prototype, the step page and a menu every block | 1× | 555.0 | 552.7 |
| the prototype, nothing changing | 2× | 1,050.4 | 1,046.9 |

- **The cells, the settings and the readouts cost nothing measurable:** at 1× the prototype is the plugin within the runs' spread (±2 µs).
- **Drift costs nothing measurable**, as M1.1 measured ([oscillator-drift.md](../dsp/oscillator-drift.md)).
- **2× doubles the block**, as M1.8 task 5 measured and decided. The plugin as built runs at 1×, so applying the decided default doubles its CPU.

### Table 7: the readouts (10⁶ publishes; a GUI thread reading as fast as it can)

| Publish | ns a publish | Reads | Reads mixing two blocks | Seqlock retries |
|---|---|---|---|---|
| atomics | 13.2 | 624,219 | 85,422 | 0 |
| seqlock | 57.8 | 1,973,459 | 0 | 1,272,268 |

The publish costs 13 or 58 ns a block, 0.01% of a block, and never waits. This test publishes back to back, so it shows the worst case. Here 14% of the atomic reads mixed two blocks (53% in an earlier run), and the seqlock's reader retried more than once a read. A real block comes every 1–85 ms and the GUI reads at 30–60 Hz, so a mix is rare but possible. A mixed Voices readout can show more active voices than the maximum for one frame.

## What the build found

- **Float `std::to_chars` and `std::from_chars` are unavailable at our deployment target.** libc++ marks them "introduced in macOS 13.3" and "macOS 26.0", and the plugin targets macOS 12.0. Locale-free, exact text for a float has to use `max_digits10` (9) significant digits through a stream imbued with the classic locale. Table 1 shows it is exact.
- **The default that isn't on the host's grid** (table 1b). The first rebuilt engine was −137 dB from the original from its first sample, whatever the patch. Two experiments located it: engines built alike agree to the bit; the processor rebuilt from its own state didn't. Feeding a rebuilt engine each parameter's `value()` put the five rows above a rounding off their default. Then the first block after any load sent them again through the audio thread's drain, because a load marks every row. The prototype now gives the engine a row's default itself whenever the row's host value is the default's host value, on both paths, and is exact (table 5). The plugin as built has the same flaw wherever a host sets those rows to their default.
- **A test's reference must take what the code takes.** The interface test's reference engine first received the amounts as the literal 6 and −4. The processor sends `parameter.value()`, the host value read back, one rounding away. The difference appeared only in block 8, when a route started reading the amount.
- **A thread test can finish before the thing it tests.** In debug a rebuild takes long enough for a render loop of fixed length to run all its blocks, silent, during the first one. The audio and GUI threads now run until the message thread's rebuilds end.
- **Re-setting a cell to its value** is no change: a cell marks only when its value changes (bitwise), so a load that sets every menu to the value it already holds sends no events.

## Recommendations

| # | Question | Recommendation | Why | Alternatives |
|---|---|---|---|---|
| 1 | **What the session holds** (`getStateInformation()` until M1.10, D7) | A version; the seed; **every row by ID**; the 20 menus by key under persisted names (`mod.<owner>.destination_<n>`, `mod.misc_<1a…2b>.source`), which join a tracked list; the interface state (`ui.solo`, `ui.part`, `ui.step_page`); the settings the session owns (6). **Sections by name**, so tasks 5–7 add theirs (learned CCs if a session holds them, locks, the link). A load ignores names it doesn't know, puts missing rows at their defaults and unknown or missing menus at None, and changes nothing for data that isn't a session. | Every hand-off placed here (M1.4 task 5, M1.5 task 5, task 1's seed) has a home; a session from a newer build loads what this build knows (tested). | Rows only (today's plan before this task): the menus, Solo and the seed lost at every reopen. |
| 2 | **A row's entry** | **The host value** (0–1). | It is what the parameter holds and the host's lane draws, and comes back exact (table 1b: 0 of 220 against 128). Ranges never change once released, so the host value is as permanent as the ID. | The value in the row's units: readable, and robust to a range change we've ruled out; 128 rows come back a rounding off. M1.10 may choose the units for presets, which people read. |
| 3 | **The encoding** *(choice for the owner)* | **XML through `copyXmlToBinary()`, numbers as JUCE writes them.** | Exact (table 1); readable when a user sends a broken project; no code of our own for numbers; 9 KB and 0.4 ms for a save and a load. | **ValueTree binary**: the smallest and fastest (7 KB, 0.23 ms), unreadable, and `.` must be stored as `:`. **JSON**: as readable, larger. xmlExact: smaller, but our own number code for 1.6 KB. |
| 4 | **Interface state and menus to the engine** | **`StateCells` in `libs/interop`**: an atomic value and a dirty bit per cell, set on any thread, marked only on a change, drained once a block into events at offset 0 (the menus as `routeDestination` and `routeSource`). The step page is a cell with no event. All three interface cells are saved with the session. | Task 1's dirty bits, for values that aren't host parameters: lock-free, coalescing, no allocation, the `Synth` given the same events to the bit, nothing measurable on the block (table 6). | A lock-free queue (can lose the last change: task 1); hidden host parameters (M1.4 decided they aren't parameters). |
| 5 | **Solo on load** *(choice for the owner)* | **Restore it as saved**, with Part select and the page. | A session reopens as it was left; Sylenth1's own preset keeps Solo. | **Always off**: a project never reopens with a part silenced. |
| 6 | **Where the global settings live** *(choice for the owner)* | **Each instance owns master tuning, drift and the two oversampling factors, saved with its session; the per-user file holds the defaults a new instance starts from** ("save as default" in the settings page). | A project reopens as it was saved, on any machine, whatever the user's file says now (tested: 432 against 440). Sylenth1's global model changes old projects: its users worry about it, and `useV2Engine` shows it happening. The developer kept drift global "for the current instance" and a user asked for "a menu option per saved instance". | **Global, as Sylenth1** (every instance live; nothing in the session): one place to set, but every project moves with it. |
| 7 | **The MIDI learn map** | **Global**, in the per-user settings file, as a section task 5 defines. | The manual: learned assignments "persist across sessions" (global); Sylenth1 keeps them in `MidiLearn.dat` beside `Settings.xml`. Task 5 decides whether a session also keeps its own. | — |
| 8 | **The settings file** | JUCE's `PropertiesFile`, XML, **`Anoesis Audio/Brutalis.settings` in `userApplicationDataDirectory`** (macOS `~/Library/Application Support/`, Windows `%APPDATA%`, Linux `~/.config`), an `InterProcessLock` around reads and writes, one store per process (`SharedResourcePointer`); **read when an instance is created** (79 µs), **written at once on a change** on the message thread (`millisecondsBeforeSaving` −1, explicit `save()`, 0.45 ms); missing or broken: the defaults, replaced at the next write. No polling. | Off the audio thread, safe between processes (sandboxed hosts run plugins in several). Under 6, a running instance never needs another process's change; a new one reads the file. | Our own file and format; a timer polling the file (needed only under global scope). |
| 9 | **How each setting reaches the engine** | **Tuning**: `Param::masterTune` at offset 0. **Drift**: the voices' `setDepthCents()` on the audio thread before the block renders; no change to `libs/dsp`. **A new factor in use: rebuild at once** under `suspendProcessing()`. | Each tested to the bit or by its factor. A rebuild holds the audio off 1–3 ms, one block (table 4); waiting for the host's next `prepareToPlay()` may mean waiting until the project reopens. | nextPrepare. A `Param` for drift in `libs/dsp` (no need: it isn't sample-accurate state). |
| 10 | **The restored seed** *(choice for the owner)* | **Rebuild the engine with the session's seed, unless another live instance in the process holds it** (unlessTaken). The rebuild also puts the engine at the session's values at once. | A reopened project plays as saved, to the bit (table 5: −4.7 dB otherwise, drift on); a duplicated track, which the host makes by copying the state while the original lives, keeps its own seed and so its own drift, as task 1 chose per-instance seeds for (identical seeds drift together, to the bit). | **rebuild** always: duplicates drift in lockstep. **ignore**: every reopen plays differently with drift on. |
| 11 | **A default that isn't on the host's grid** | In `libs/interop`, **`Parameter::value()` gives the spec's default itself when the host value is the default's host value**. Generic: the spec holds the default. | Five rows (table 1b) otherwise play a rounding off their default whenever a host or a load sets them; it broke the restore until fixed in the prototype, and the plugin as built has it. | Defaults moved onto the grid in the table (changes Mix's 10, a decided display). |
| 12 | **The readouts** | **A sequence lock**, as a generic `Published<T>` in `libs/interop` (any trivially copyable `T`, stored as atomic words): the plugin publishes the meter per channel and the Voices readout (active, maximum, notes) after each block; the GUI reads on its timer. | The writer never waits (58 ns a block); the GUI always reads one block's values (table 7). The Voices readout can't show more active voices than the maximum. | Separate atomics: 13 ns, but a reader mixes blocks. |
| 13 | **The defaults the plugin never applied** | Stage 2 applies them through 6 and 9: **drift on at 1.5 cents, oversampling 2× in real time and 4× for rendering**, the tuning at 440. | They were decided (M1.1, M1.8 task 5); the plugin as built runs drift off at 1×. 2× doubles the block (table 6), the cost M1.8 accepted. | — |
| 14 | **Questions for the demo** | SS1–SS6 in the inventory: whether a project restores Solo and Part select, keeps its own tuning, sees a `Settings.xml` change while running, holds the whole bank, gives a duplicated track the same drift, and shares a learned CC with a running instance. | They say how far ours differs from Sylenth1's, on purpose or not. | — |

## The project owner's decision (2026-12-06)

The project owner chose every recommendation ("Do recommended"; Decisions log):
- **The session (1, 2):** sections by name: a version, the seed, every row by ID as its **host value**, the 20 menus by key under persisted names on a tracked list, the interface state (`ui.solo`, `ui.part`, `ui.step_page`) and the settings the session owns; a load ignores what it doesn't know, puts missing rows at their defaults and missing menus at None, and changes nothing for data that isn't a session.
- **The encoding (3): XML through `copyXmlToBinary()`**, numbers as JUCE writes them.
- **Interface state and menus (4): `StateCells` in `libs/interop`**, drained once a block into events at offset 0; the step page a cell with no event; all three interface cells saved with the session.
- **Solo on load (5): restored as saved**, with Part select and the step page.
- **The global settings (6): each instance owns master tuning, drift and the two oversampling factors, saved with its session**; the per-user file holds the defaults a new instance starts from.
- **The MIDI learn map (7): global**, a section of the per-user file that task 5 defines.
- **The settings file (8):** `PropertiesFile`, XML, `Anoesis Audio/Brutalis.settings` in the user's application data, an inter-process lock, one store per process, read when an instance is created and written at once on a change on the message thread; missing or broken gives the defaults.
- **Reaching the engine (9):** tuning as `Param::masterTune`, drift through the voices before the block, **a new factor in use rebuilt at once under `suspendProcessing()`**.
- **The seed (10): rebuilt with the session's seed unless another live instance in the process holds it.**
- **Off-grid defaults (11):** `Parameter::value()` gives the spec's default itself at the default's host value.
- **The readouts (12): a sequence lock**, a generic `Published<T>` in `libs/interop`, the plugin publishing the meter per channel and the Voices readout after each block.
- **The defaults never applied (13):** drift 1.5 cents, oversampling 2× in real time and 4× for rendering, the tuning at 440, applied at last.
- **The demo (14):** SS1–SS6 for M1.13.

## As built

Stage 2 (2026-12-06) built the decision, with the tests written before the code was compiled. At the decided settings the plugin renders the prototype's output to the bit, at host blocks of 37 and 512, through a session that moves rows, Solo and Part select, the step page, menus, the tuning, drift and the factor twice (two rebuilds). All 14 deliberate breaks were caught: the cells never drained, the saved seed ignored, a duplicate taking the held seed, no default at the default's host value, a new factor waiting for `prepareToPlay()`, the settings not saved, Solo not restored, a rebuild left at the init patch, drift not applied, the readouts not published, missing rows kept, the menus not reset before a load, and the sequence lock without its sequence check (caught by the interop test's reader).

**In `libs/interop`** (`anoesis::interop`, [state/](../../libs/interop/anoesis_interop/state/)), knowing nothing about Brutalis:
- [state_cells.hpp](../../libs/interop/anoesis_interop/state/state_cells.hpp): `StateCells`, values that aren't host parameters, an atomic float and a dirty bit each (task 1's `DirtyBits`). `set()` from any thread marks a cell only when its value changes, bitwise; `drain()` on the audio thread gives each changed cell once, at its last value, in cell order. No lock, no allocation after construction.
- [published.hpp](../../libs/interop/anoesis_interop/state/published.hpp): `Published<T>`, a sequence lock for any trivially copyable `T`, stored as 64-bit atomic words. The writer never waits; a reader retries until it reads one publish whole.
- [session_state.hpp](../../libs/interop/anoesis_interop/state/session_state.hpp): `SessionState`, a version and sections by name, each a list of entries (a number or text), encoded as XML through `copyXmlToBinary()`, a number as JUCE writes a double. `decodeSession()` gives nothing for data that isn't a session under the expected root (another plugin's, a broken block, nothing at all). Since M1.10 task 2, a section's children are the elements nested in it (a preset's sections, a bank's presets), copied and converted without recursion ([banks.md](banks.md#as-built)).
- [user_settings_file.hpp](../../libs/interop/anoesis_interop/state/user_settings_file.hpp): `UserSettingsFile`, JUCE's `PropertiesFile` as XML with an `InterProcessLock`, read at construction and on `reload()`, written only by `save()` (which makes the folder on a first save). Missing or broken reads as empty. `defaultLocation()` is `<company>/<product>.settings` in the user's application data.
- [instance_seeds.hpp](../../libs/interop/anoesis_interop/state/instance_seeds.hpp): `InstanceSeeds`, the seeds the process's live instances hold (a lock and a multiset; never the audio thread).
- [parameter_spec.hpp](../../libs/interop/anoesis_interop/parameters/parameter_spec.hpp): `valueAt()`, the row's value at a host value: the default itself at the default's host value, else `denormalise()`. `Parameter::value()` uses it (recommendation 11), and so does the plugin's `rowValueOf()` for the host's points.

**In `plugin/`**:
- [instance_settings.hpp](../../plugin/source/instance_settings.hpp): `InstanceSettings` (A4 at 440 Hz, drift 1.5 cents, 2× in real time, 4× for rendering), `sanitised()` (a tuning that isn't finite and positive is 440; drift 0 to 1200 cents; a factor 1, 2, 4, 8 or 16, the one below anything else), and `SettingsStore`, the user's defaults in `Anoesis Audio/Brutalis.settings`. Its keys are `version`, `master_tune`, `drift`, `oversampling_realtime` and `oversampling_render`; task 5 added `midi_map`, `midi_respond` and `midi_pickup` beside them ([midi-control.md](midi-control.md#as-built)), and task 6 `default_locks` ([locking.md](locking.md#as-built)).
- [session_layout.hpp](../../plugin/source/session_layout.hpp): the 27 cells (Solo, Part select, the step page, the four settings, 16 destination menus, 4 misc sources; M1.11 task 2 added a 28th, the editor's keyboard hidden, saved as `ui.keyboard_hidden`, [design.md](../gui/design.md#as-built); task 3 a 29th, the editor's scale, saved as `ui.scale` and absent in older sessions, which open at the user's default, [resizing.md](../gui/resizing.md#as-built); task 4 a 30th, the editor's deck page (0–7), saved as `ui.page` and absent in older sessions, which open on the first page, [layout.md](../gui/layout.md#as-built)), and the session's layout: the root `brutalis_session`, version 1, the sections `engine` (the seed, hexadecimal), `rows` (each row's host value under its ID), `menus` (each menu's key under `mod.<owner>.destination_<n>` or `mod.misc_<1a…2b>.source`; since M1.9 task 7, the AmpEnv link's switch, `on` or `off`, under `amp_env.link`), `interface` (`ui.solo`, `ui.part`, `ui.step_page`) and `settings` (`settings.master_tune`, `settings.drift`, `settings.oversampling.realtime`, `settings.oversampling.render`); task 6 added `locks` ([locking.md](locking.md#as-built)), its names in [lock_names.txt](../../tests/golden/parameters/lock_names.txt). Every name but the rows' and the locks' is in the tracked list [session_names.txt](../../tests/golden/parameters/session_names.txt); the rows' are the parameter IDs (`ids.txt`).

  **Since M1.10 task 2 the session is version 2** ([banks.md](banks.md#as-built)). The patch is a `brutalis_preset` section in task 1's format, in place of `rows` and `menus`. `rows` now holds only the rows a preset can't carry exactly: those a host left between their steps, at their exact host values. The session also gains `program` (`bank_file`, `number`) and a `brutalis_bank` section with the slots the instance changed. A version 1 session still loads, and both versions are pinned by a corpus in [tests/golden/sessions/](../../tests/golden/sessions/). **Since M1.10 task 4** a version 2 session may also hold `references` ([preset-actions.md](preset-actions.md#as-built)): a `brutalis_bank` section with each slot whose Reset reference isn't the bank file's preset. It is written only when there is one, and a session without it restores every reference to the bank file's, so the version stays 2 and the corpus loads as before. **Since M1.10 task 5** `program` may also hold `factory_bank` ([init-patch.md](init-patch.md#as-built)): the factory bank's version, for an instance on it (no bank file). A session without it is on the init bank, as before, so the version stays 2.
- [plugin_processor.hpp](../../plugin/source/plugin_processor.hpp):
  - construction takes the settings from `Options::settings`, else from the store (`Options::store`, else the user's, one per process through `SharedResourcePointer`), puts the engine at the cells' values and the factor in use, and holds its seed;
  - each block drains the cells after the transport and the tempo, before the rows: Solo, Part select, the tuning and the menus as events at sample 0 (a misc source as two), drift into the voices before the block renders. After the block it publishes the `Readout` (the meter's reading and over light per channel, active and maximum voices, active notes, the block's number);
  - `setSolo()`, `selectPart()`, `showStepPage()`, `setDestination()` and `setMiscSource()` from any thread; `setSettings()` and `saveSettingsAsDefault()` from the message thread. A new factor in use, once prepared, rebuilds the engine at once; `prepareToPlay()` takes the factor in use (the render one in the host's offline mode);
  - the rebuild suspends processing, makes and prepares a new engine with the cells, sends it every row as its parameter holds it, sets the outputs that differ from the init patch (since task 6, the arpeggiator's switch also as the next block's first event: set alone it took effect only at a reset, [locking.md](locking.md#what-the-build-found)), swaps it in, moves the seed's hold, makes the tempo go out again and drops a running fade;
  - `getStateInformation()` writes the session; `setStateInformation()` loads one: rows by ID (missing ones at their defaults), menus reset to None and then set by key, the interface as it was left, the session's settings over the instance's, then one rebuild with the session's seed unless another live instance holds it. `lastLoad()` reports the names skipped and the rows missing.
- The earlier stages' tests that compare the plugin with their prototypes, which model drift off at 1×, give it those settings ([earlier_settings.hpp](../../tests/plugin/earlier_settings.hpp)). Task 2's table prototype now takes a row's value through `valueAt()` too.

**The tests.**
- [tests/interop/session_state_test.cpp](../../tests/interop/session_state_test.cpp) (`[state]`, 9 cases): the cells (marked once at their last value, the same value no change, another thread's last value always arriving, no allocation draining); `Published` (never two publishes mixed against a reader on another thread, reads moving forward, no allocation publishing); the session (every float back to the bit, text as stored, data that isn't a session); the settings file (missing, saved and read by another, reloaded, broken and replaced, its location); the seeds; `valueAt()` and `Parameter::value()` at Mix A's off-grid default.
- [tests/plugin/session_state_test.cpp](../../tests/plugin/session_state_test.cpp) (`Session state:`, 15 cases and a hidden report): **the plugin is the stage-1 prototype at the decided settings, to the bit**; a session into a new instance (every row's host value, menus, interface, settings); a reopened session playing as saved to the bit, and differing without its seed; a duplicated track keeping its own seed; a tolerant load (a newer version, unknown names, unknown keys, a text where a number belongs, an unreadable seed, a missing section); data that isn't a session; Solo, Part select and the step page as left; the user's defaults for a new instance, saved by one and read by another, a session keeping its own, a broken file; sanitised settings; a factor rebuilt at once and the render factor at the offline prepare; the readouts; the five off-grid defaults reaching the engine as themselves; the names against the tracked list and the session holding exactly them; no allocation; the threads (the GUI setting cells and saving while the host renders, the message thread rebuilding six times and loading a session).
- The offset hosts now render from one saved state ([plugin-validation.md](../development/plugin-validation.md#the-offset-hosts)): with drift on, a new instance's own seed made two renders differ. They pass, so the session goes through the VST3 and AU entry points and back.
- ThreadSanitizer: the new tests in both executables are clean.

**Measured** (relwithdebinfo on the development Mac, median of 15; `"[session-report]"`): the session is 9,172 bytes; a save takes 244 µs; a load, with its rebuild, 1,520 µs in a prepared instance at 2×; a new factor, 2× to 4×, 1,387 µs, about one block of silence at 48 kHz in blocks of 512. The block's cost is the engine's at the factor in use: 2× doubles it (table 6), the cost M1.8 accepted.

**Not yet seen:** real DAWs reopening a project and duplicating a track (M1.12); Linux and Windows (the settings folder, the inter-process lock; Version CI at the next `vX.Y.0`); a host that calls `setStateInformation()` on the audio thread, where the rebuild would allocate (none known).

## What this pushes on

- **Task 5 (MIDI):** the learned map as a section of the per-user file (7), read when an instance is created and written on a change; whether a session keeps its own; the cells as the model for a learn mode.
- **Task 6 (locking):** the locks as a section of the session (1), if the decision puts them there.
- **Task 7 (the AmpEnv link):** the link is a preset parameter, so a row; nothing here.
- **M1.10 (presets, D7):** the session's row and menu sections are what a preset holds; M1.10 decides whether the session embeds the preset in D7's format, and whether a session holds the whole bank (SS4). *Answered by M1.10 task 2 ([banks.md](banks.md#as-built)): the preset embedded, plus the rows a preset can't carry exactly; the changed slots, not the whole bank.*
- **M1.11 (the GUI):** a settings page (tuning, drift, the two factors, "save as default"); Solo, Part select and the step page through the cells; the readouts on the GUI's timer.
- **M1.12 (validation):** the state round trips in pluginval and auval, and a project reopened in real hosts.

## References

- JUCE 9.0.5: `juce_AudioProcessor.h` (get/setStateInformation, suspendProcessing, setNonRealtime), `juce_audio_plugin_client_VST3.cpp` (getState, setState, setComponentState), `juce_audio_plugin_client_AU_1.mm` (SaveState, RestoreState), `juce_PropertiesFile.h/.cpp`, `juce_Identifier.cpp`, `juce_XmlElement.cpp`.
- Steinberg, *VST 3 Developer Portal*: `IComponent::setState`/`getState`, `IEditController::setComponentState`.
- Lennard (LennarDigital), KVR forum: [p=7439607](https://www.kvraudio.com/forum/viewtopic.php?p=7439607) (2019, tuning and oversampling in `Settings.xml`, a settings page planned); [p=8564489](https://www.kvraudio.com/forum/viewtopic.php?p=8564489) (2022, drift "in the global settings for the current instance"); [p=9210569](https://www.kvraudio.com/forum/viewtopic.php?p=9210569) (2026, the `<MIDI …/>` line, `MidiLearn.dat`); [p=9239260](https://www.kvraudio.com/forum/viewtopic.php?p=9239260) (2026, `useV2Engine`); [t=485617](https://www.kvraudio.com/forum/viewtopic.php?t=485617) (2017, the missing-file error, `DataPath`).
- LennarDigital, [Mac troubleshooting](https://lennardigital.com/support/osx/trouble.php): soundbanks and preferences in the data folder; program changes off in `Settings.xml`.
- KVR forum, [p=3376269](https://www.kvraudio.com/forum/viewtopic.php?p=3376269) (2008, FactoryBank1.fxb loaded by default), and the third-party report that a project holds the whole bank (unconfirmed, SS4).
- H.-J. Boehm, "Can seqlocks get along with programming language memory models?", MSPC 2012: why the payload is atomics with an acquire fence, as here.
