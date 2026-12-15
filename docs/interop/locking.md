# Parameter and part locking

M1.9 task 6: keeping chosen controls as they are while a preset changes. This page covers:

- **Theory:** what a lock is for; the scopes a lock can have (a control, a part, a panel) and how they combine; what a lock acts on (loads, or every change); where locks live; and what a *load* is, as one operation over the whole patch, on which thread, and how it reaches a running engine.
- **The evidence:** Sylenth1's two changelog lines (v3.031, v3.053), one user's report from 2017, the demo's arpeggiator panel (AR20); how three other products lock; what JUCE 9.0.5 tells a host about a change and what the plugin as built does with a whole-patch change (nothing yet: its only one is a session load).
- **The prototype:** a front end before task 5's plugin, unchanged, that loads a whole patch over the user's locks, with every candidate as a setting: what can be locked, how scopes combine, where the locks are saved, and three ways for the load to reach the engine.
- **What it measured**, what the build found, **the recommendations** for the project owner (three of them choices), **the project owner's decision** (every recommendation), and **as built**: the lock set and the load slot in `libs/interop`, the plugin's parts, panels, load and saved locks, and the restored arpeggiator fixed.

**Status:** done (2026-12-07). Stage 1 gathered the evidence and measured the candidates; the project owner chose every recommendation the same day ([the decision](#the-project-owners-decision-2026-12-07)); stage 2 built it ([as built](#as-built)).

## Theory

### What a lock is for

A user browsing presets for a sound often wants part of what they have to stay: the arpeggiator pattern under every new sound, the effects chain, a bend range that suits their keyboard, a whole part they have layered. A **lock** marks a control (or a group of them) so that changing the preset leaves it as it is.

A lock is about **loads**: operations that set many controls at once from somewhere else. A preset load, a program change, Init (Clear), Randomize, Copy to Part, and a panel's Paste or Init are loads. A user dragging a knob, the host's automation and a MIDI CC are **edits**: one control, on purpose. Whether a lock also stops edits is a design choice (below); it isn't what the feature is for.

### Scopes, and how they combine

A lock can cover:

- **a control** (a row, or a menu that isn't a host parameter, such as a modulation destination);
- **a part**: in a two-part synth, the controls that belong to one part (its oscillators, its filter, its amp envelope, its mix level), not the shared ones (the filter control, modulation, voicing, the arpeggiator, the effects, the main volume);
- **a panel**: a group on the screen (an oscillator, an effect, the arpeggiator with its steps).

With more than one scope, a control can be locked for two reasons. Two ways to combine them:

- **Flags:** a control is locked if it is locked itself, or its part is, or its panel is. Each scope keeps its own state, so unlocking a part gives back the controls locked on their own.
- **Expand:** locking a part sets each of its controls' locks; unlocking clears each. Only per-control state exists, so unlocking a part also unlocks a control the user had locked on its own before, and the saved form lists every control.

### What a lock acts on

- **Loads only:** a locked control ignores loads; every edit still moves it. The host's automation, a CC and the user's own hand still work.
- **Everything (freeze):** a locked control ignores edits too. For a host parameter that means the plugin refusing a value the host has set: the host's lane, its display and its cached value say one thing and the sound another. JUCE's VST3 wrapper caches each value the host sets (`Param::setNormalized()`), so the plugin can't take the value back.

A **session restore** (the host reopening a project) is a load of a special kind: it must give back the instance exactly as it was saved, locked controls included, and the locks with them.

### Where locks live

- **The session** (the host's project): each instance its own locks, reopened as they were.
- **The per-user file**: every instance shares them; a lock set while browsing in one track applies to another.
- **The preset**: a preset saying what may not be changed by the next preset; no product found does this.
- **The session, with per-user defaults** for a new instance, as task 4 decided for the instance's settings.

### A load as one operation

A load sets up to every row and menu. Three ways for it to reach the engine:

- **Row by row on the message thread**, each with `setValueNotifyingHost()`, as the plugin's session restore does today. The audio thread takes changed rows at the next block's start (task 1's dirty bits). A block that starts while the message thread is part-way through plays **a torn patch**: some rows new, some old. With the host's listeners on each notification (JUCE calls them in the setting thread, under `listenerLock`), the load takes as long as 220 notifications do.
- **One snapshot** for the audio thread: the message thread resolves the patch over the locks into values and masks, hands them over through a single slot, and the audio thread takes them **whole, before a block**. The audio thread never reads a lock. Nothing tells the host from the audio thread; the message thread's timer tells it afterwards, as task 5 does for CCs.
- The snapshot taken **ramped** (each changed row a host change at the block's start: the engine's 10 ms ramps on the smoothed controls, the rest at once) or **immediate** (the engine set with `setImmediately()` before the block: every control at the patch from the block's first sample, as a restored session's new engine is).

A snapshot needs a block to take it. When the host isn't running the audio (a track switched off, a plugin not yet prepared), none comes; the message thread must then take it itself.

## The evidence

### Sylenth1

| What | Source |
|---|---|
| **v3.031** (12 May 2017): "Added lock function in right-mousebutton menu for certain parameters (when switching presets)." | [Version history](https://lennardigital.com/sylenth1/whatsnew.php) |
| A user the next day: "Now I have found some of them - these are at the bottom: pitchbend range, mono legato, porta, etc.... and on the top." "So I can lock Part A... this means i can not lock the settings of Part A but I can lock that Part A is selected." "It would be cool to lock the whole arp, or fx slots or whole part A or B.... maybe in a future update?" No reply from the developer. | dune_rave, KVR [t=484599](https://www.kvraudio.com/forum/viewtopic.php?p=6782687), 13 May 2017 |
| The same user a year earlier, in the developer's Ideabox thread: "Lock modules like: -lock arpeggiator -lock effects -lock oscillators -lock modulation", and "more randomize options, for example randomise arp only". | dune_rave, KVR [Ideabox p=6493904](https://www.kvraudio.com/forum/viewtopic.php?p=6493904), 19 June 2016 |
| **v3.053** (25 March 2019): "Added locking options for all parameters and parts." The same release added the AmpEnv link and master tuning. | Version history; [KVR news](https://www.kvraudio.com/news/lennardigital-updates-sylenth1-to-v3-053-44678), 27 March 2019; [rekkerd.org](https://rekkerd.org/lennardigital-improves-sylenth1s-audio-engine-in-v3-053-update/), 28 March 2019 |
| **The demo's arpeggiator panel** (v3): its ▼ menu holds Copy, Paste, Init, a separator, and **Lock**. | The project owner's screenshots (2026-11-23), inventory AR14, AR20 |
| Nothing found on how a lock is shown, whether locks survive a restart or a project, or whether Init, Randomize, Copy to Part, host automation or a CC respect them. The changelog has no line about Randomize at all. | The changelog, the manual (v2.5, before v3.031), KVR and web searches (2026-12-07) |

So: per-control locks from the right-click menu since 2017, first on the bottom and top bars' controls (the bend range, Mono Legato, Portamento) and on Part select; since 2019, every control and each part; and a Lock entry on at least the arpeggiator's panel menu, which suggests panels too. Sylenth1's preset holds Part select (the v2 template's `YPartSelect`), which is why locking it meant anything there. Ours keeps Part select as interface state, outside the preset (decided in M1.4 task 5), so a preset load never changes it.

### Other products (design evidence)

| Product | What it does | Source |
|---|---|---|
| Softube (every plug-in) | Right-click a control to lock it: "that parameter is ignored when switching presets". The tooltip shows a lock icon; the preset browser lists locked parameters and unlocks them one by one or all at once. "The locked status is remembered for new instances of the plug-in" (configurable). Locked parameters are "not considered when detecting a preset as changed". | [Parameter Value Lock](https://www.softube.com/uk/user-manuals/parameter-value-lock) |
| Minimal Audio, Current | Right-click a knob, slider, button or menu, Lock; "Locked controls are shown in brackets"; settings that aren't automatable can be locked; oversampling has its own Lock; "MPE mode and Global Tune are locked by default, since they describe your setup rather than the sound." | [Parameter locking](https://manual.minimal.audio/current-manual/additional-settings/parameter-locking) |
| Output, Portal | Dry/Wet's right-click "LOCK PARAMETER VALUE" keeps it "the same while switching between presets". | [Tips & tricks](https://support.output.com/en/articles/10297859-tips-tricks), 27 October 2025 |

Every one locks against preset changes only, from the control's right-click menu; none says what automation does to a locked control.

### JUCE 9.0.5

Read in `external/JUCE`:

- **A value the plugin sets from the message thread** with `setValueNotifyingHost()` reaches the VST3 wrapper's `audioProcessorParameterChanged()`, then `paramChanged()`: `setParamNormalized()` and `performEdit()` to the host, **outside a gesture** (`beginEdit()` is sent only from `beginChangeGesture()`). A host recording automation may record it. Inside the host's own `setState()` (`inSetState`), nothing is sent.
- **A value set with `setValue()` alone** leaves the wrapper's cached value (`Param::valueNormalized`) stale until the host is told; the host's display and its next read of the controller disagree with the plugin.
- **No call asks a VST3 host to re-read every value** except through a program parameter: `updateHostDisplay(ChangeDetails().withProgramChanged(true))` restarts with `kParamValuesChanged` only when the program list exists (M1.10's). AU's wrapper sends `kAudioUnitProperty_PresentPreset` for the same flag.

### The plugin as built

The plugin has no preset loads yet (M1.10). Its one whole-patch change is the session restore (`setStateInformation()`), which sets every row with `setValueNotifyingHost()` on the message thread and then rebuilds the engine under `suspendProcessing()`, so no block plays a torn session. The rebuild sets each output away from the init patch with `setImmediately()` after `prepare()`.

## The prototype

[lock_candidates.hpp](../../tests/plugin/lock_candidates.hpp) and [lock_candidates.cpp](../../tests/plugin/lock_candidates.cpp): a front end before task 5's plugin, unchanged.

- **A patch** is what a preset holds: every row's host value and the 20 menus. `initPatch()`, `randomPatch()` (a stand-in for Randomize: every row uniform on its steps, every menu a uniform entry), `capture()`, and `copyToPart()` (the target part's 35 rows take the other part's; the modulation slots are no part's, M1.5 task 5) all produce one, and **all go through the same load**.
- **Parts and panels** come from the table's IDs: part A is `osc.a1.*`, `osc.a2.*`, `filter.a.*`, `amp_env.a.*` and `mix.a`; a panel is an ID up to its last dot (`fx.delay`, `osc.b2`, `mod.lfo_1`), with the arpeggiator's steps in `arp`. Each part row has its counterpart in the other part.
- **`Locks`** holds per-row and per-menu locks, two part locks and a set of panel locks, combined as **flags** or **expand**. It persists as names: row IDs, menu names, `part.a`, `part.b`, `panel.<panel>`, all in the IDs' alphabet. `withLocks()` and `locksOf()` put them in a `locks` section of the plugin's session and read them back.
- **`resolve()`** turns a patch and the locks into values and masks on the message thread.
- **`Front`** delivers a load in one of three ways: **message thread, row by row**; **snapshot, ramped**; **snapshot, immediate**. A snapshot goes through one slot (idle, writing, ready, applying; a load replaces one no block has taken yet). The audio thread claims it before a block, sets each changed row with `setValue()`, sets the menus' cells, and for *immediate* runs a copy of the plugin's `EngineOutputs` to call `setImmediately()` for each output that changed; the block's own events for those outputs then change nothing. Its `messageTick()` tells the host of each changed row (`Parameter::notifyHost()`, task 5's path) and applies a snapshot itself once it has waited more than `patience` ticks (2: about 66 ms at the plugin's 30 Hz timer).
- **`watch()`** checks at each block's start whether every row and menu that differs between two patches is at one of them, and counts the blocks that start torn.

The tests ([lock_candidates_test.cpp](../../tests/plugin/lock_candidates_test.cpp), 11 cases, `[plugin][locks]`, clean under ThreadSanitizer) pin what each candidate does:

- the parts: 35 rows each, every row's counterpart in the other part and back; the shared panels are no part's;
- every panel name in the alphabet;
- **a load leaves locked rows and menus alone and sets every other to the patch**, for each delivery and both combinations (a row, a part, two panels and a menu locked: 49 rows, 3 menus);
- flags give back a row locked on its own when its part unlocks; expand doesn't;
- the locks round trip by name through the session, unknown names are skipped and counted, and **the plugin as built loads a session with a `locks` section** with nothing unknown or missing (it skips sections it doesn't know);
- Copy to Part with a locked row in the target part, then Init over the same lock, through one load;
- **the host hears of each changed row once**: row by row, during the load; with a snapshot, nothing during the blocks and every row at the next tick;
- a snapshot no block takes is applied by the timer after its patience, and one a block comes for is the audio thread's;
- **a snapshot is never torn** with a message thread loading as fast as it can against a free-running audio thread (200 loads);
- the audio thread takes a snapshot **without allocating**, ramped or immediate;
- **an immediate load plays as a restored session does, to the bit** (three random patches, a chord at the load, 40 blocks); a ramped one doesn't.

## What it measured

All from the hidden `[lock-report]` test ([lock_report.cpp](../../tests/plugin/lock_report.cpp)), relwithdebinfo, 48 kHz, one run.

### Table 1: what can be locked

| Scope | How many | Rows each | Menus each |
|---|---|---|---|
| a row | 220 | 1 | 0 |
| a menu | 20 | 0 | 1 |
| a part | 2 | 35 | 0 |
| a panel | 33 | 1–56 rows and menus | |

The panels, with their rows (and menus): osc.a1, osc.a2, osc.b1, osc.b2 (12 each); filter.a, filter.b (6); filter_control (4); amp_env.a, amp_env.b (4); mix (2); main (1); mod_env.1, mod_env.2 (4); tempo (1); lfo.1, lfo.2 (5); mod.mod_env_1, mod.mod_env_2, mod.lfo_1, mod.lfo_2 (2 + 2); mod.misc_1a … mod.misc_2b (2 + 3); voice (5); arp (56: the seven controls, the switch, the 48 step rows); fx.distortion (4), fx.phaser (9), fx.chorus (8), fx.eq (6), fx.reverb (6), fx.delay (11), fx.comp (5).

### Table 2: torn loads

A paced audio thread at 48 kHz playing a held chord; the message thread loads two random patches in turn (193 rows and most menus differ), 300 loads, 0–20 ms apart. A host listener on each notification costing nothing, or 5 µs (a host updating its display and automation for each one).

| Delivery | Block | Host's cost per notification | Blocks that began torn | Loads | Median time on the message thread (µs) |
|---|---|---|---|---|---|
| message thread, row by row | 64 | 0 | 11 | 300 | 28.4 |
| message thread, row by row | 64 | 5 µs | 189 | 300 | 997.8 |
| message thread, row by row | 512 | 0 | 12 | 300 | 28.7 |
| message thread, row by row | 512 | 5 µs | 24 | 300 | 994.2 |
| snapshot, ramped | 64 | 0 | 0 | 300 | 8.8 |
| snapshot, ramped | 64 | 5 µs | 0 | 300 | 8.7 |
| snapshot, ramped | 512 | 0 | 0 | 300 | 9.0 |
| snapshot, ramped | 512 | 5 µs | 0 | 300 | 9.3 |
| snapshot, immediate | 64 | 0 | 0 | 300 | 8.6 |
| snapshot, immediate | 64 | 5 µs | 0 | 300 | 8.9 |
| snapshot, immediate | 512 | 0 | 0 | 300 | 9.2 |
| snapshot, immediate | 512 | 5 µs | 0 | 300 | 9.5 |

Row by row, with a free host, 11 or 12 blocks in 300 loads start torn (about 4% of loads). With a host that spends 5 µs per notification, the load takes about 1 ms, three quarters of a 64-sample block: 189 torn blocks in 300 loads at 64, and 24 at 512. A snapshot never tears. Its message-thread time is the resolve and the copy; the host's notifications move to the timer.

### Table 3: the sound across a load

Block 64; 20 random patches made playable (polyphony 8, the arpeggiator off, Main Volume and the mixes at their defaults; 18 of them sounded), loaded over the init patch about 27 ms into a held chord, or before a chord that starts at the load. Each against the immediate snapshot, in dB re the immediate's RMS over its first 100 ms.

| Measure (dB) | Median | Range |
|---|---|---|
| held chord, ramped against immediate, first 10 ms | +13.2 | −3.6 to +52.5 |
| held chord, ramped against immediate, 10–100 ms | +1.1 | −18.0 to +6.9 |
| held chord, row by row against immediate, first 10 ms | +13.2 | −3.6 to +52.5 |
| a chord at the load, ramped against immediate, first 10 ms | −2.9 | −29.7 to +36.5 |
| a chord at the load, ramped against immediate, 10–100 ms | −1.7 | −31.7 to +3.6 |
| held chord, the largest step in the 2 ms after the load, re the larger of each patch's own largest step: immediate | −3.8 | −30.7 to +23.3 |
| … ramped | +13.8 | −12.4 to +33.0 |

Row by row here is ramped by another route (the rows go through the dirty bits to events at the block's start), so the two agree; in this single-threaded render it never tears. A ramped load is not the new patch for its first 10 ms, and its effects then carry those 10 ms on (the delay's and the reverb's tails): +1.1 dB of difference over the next 90 ms. Its transition is also **an edge neither patch has** (median +13.8 dB over the larger of their own edges): for 10 ms the smoothed controls (cutoff, resonance, the mixes, the LFO gain and offset, the effects' knobs) slide from the old patch while every other control is already the new one, a mixture that is neither patch. An immediate load changes from one patch to the other in a sample; in the median it makes no edge either patch lacks, and in the worst case one 23 dB above them.

### Table 4: cost

Block 512, a held chord, 193 rows changed per load; median of 200.

| Delivery | Message thread, one load (µs) | Audio thread, the block that takes it (µs) | The block after (µs) | Rows changed |
|---|---|---|---|---|
| message thread, row by row | 6.6 | 886.4 | 730.5 | 193 |
| snapshot, ramped | 2.9 | 888.3 | 744.5 | 193 |
| snapshot, immediate | 2.8 | 841.7 | 691.8 | 193 |

The block that takes a load costs about 150 µs more than the next, whatever the delivery: the engine reacting to 193 changes. Taking the snapshot itself is a few µs. (The message-thread times here have no host listener; Table 2's include one that returns at once.)

### Table 5: the locks in the session

The session without locks is 6,186 bytes.

| Locks | Names | Bytes added |
|---|---|---|
| none (an empty section) | 0 | 8 |
| five rows (the bottom bar's) | 5 | 118 |
| part A, as a part | 1 | 21 |
| part A, expanded to its rows | 35 | 703 |
| the seven effects, as panels | 7 | 159 |
| everything, expanded | 240 | 5,514 |

### Table 6: a patch with the arpeggiator on

Block 64, a held chord, 0.5 s; the arpeggiator counts as heard if the render differs from the same patch with it off.

| How the patch arrives | Arpeggiator heard |
|---|---|
| a restored session (the plugin as built) | **no** |
| a load, row by row | yes |
| a load, snapshot, ramped | yes |
| a load, snapshot, immediate | yes |

## What the build found

- **A restored session with the arpeggiator on plays without it** (Table 6), until something resets the engine (a transport start does). The rebuild sets the switch with `setImmediately()` after `prepare()`, and the engine's documented rule is that the switch set that way takes effect at the next `prepare()` or `reset()`. A host that reopens a project and plays live hears no arpeggiator. The prototype's immediate load doesn't hit this: the block's own event for the switch, sent because the plugin's outputs weren't told, applies it at sample 0. This is a bug in task 4's as built, found here; recommendation 9 fixes it.
- **A first click metric measured the patch, not the click.** The largest step after the load against the 10 ms before put the immediate load at +0.6 dB and the ramped at +18.1; with the effects off the immediate rose to +12.4, because the measure was the new patch's own waveform edges against the old's. Measured against the larger of both patches' own edges (Table 3), it is −3.8 and +13.8.
- **The resonance was not the cause** of the ramped load's edge, though F30's overshoot under a fast sweep was the first suspect: with every resonance at 0 the ramped load measured +20.7 dB on the first metric (against +18.1). Both variants were runs of an earlier version of the report, which keeps only the fair metric.

## Recommendations

| # | Question | Recommendation | Why | The alternative | Questions |
|---|---|---|---|---|---|
| 1 | **What can be locked** *(choice for the owner)* | **Every row, every modulation menu, each part (its 35 rows), and each panel (33, the table's ID prefixes; the arpeggiator's steps in `arp`).** Interface state (Solo, Part select, the step page) and the instance's settings are not in a preset, so nothing loads them and there is nothing to lock. | v3.053's "all parameters and parts"; the demo's arpeggiator panel's Lock; the user's 2016 and 2017 requests (the arp, the effects, a part). A part lock is one click for a layer; a panel lock one for an effect or the arpeggiator. | Rows and parts only (v3.053's words, no panels). Or rows only (v3.031). | LK1 |
| 2 | **How scopes combine** | **Flags**: a row is locked if it, its part or its panel is. Persisted as the scopes the user chose. | Unlocking a part gives back what the user locked on its own (the test); a part saves in 21 bytes instead of 703 (Table 5). | Expand. | |
| 3 | **What a lock acts on** *(choice for the owner)* | **Loads only**: a preset load, a program change, Init, Randomize, Copy to Part, a panel's Paste and Init (M1.10's). **Never** the host's automation, a CC (task 5's question: a CC is an edit and moves a locked knob), the user's own edits, or a session restore, which restores everything as saved, the locks with it. | Every product found locks against preset changes only. A row that refused the host's value would leave the host's lane, its display and JUCE's cached value disagreeing with the sound. | Freeze: a locked row ignores every change. | LK4, LK5 |
| 4 | **Where the locks live** *(choice for the owner)* | **In the session**, a `locks` section of names (row IDs, menu names, `part.a`, `part.b`, `panel.<panel>`); **a new instance starts from the user's default locks** in the per-user settings file (none until the user saves some), as task 4 decided for the instance's settings. | Each instance browses on its own (a lock on one track's arpeggiator isn't another's); a project reopens with its locks; a user who always keeps the bend range locked sets it once (Softube's "remembered for new instances", Minimal Audio's defaults). A section the plugin as built skips loads in it unchanged (the test). | The per-user file alone (every instance shares, live); the session alone (a new instance unlocked). | LK3 |
| 5 | **The load** | **One snapshot**: every row's host value and the 20 menus, resolved over the locks into masks on the message thread, handed to the audio thread through one slot (a newer load replaces one not yet taken), taken whole before a block. A snapshot no block takes within two timer ticks (about 66 ms) the message thread applies itself. Every load (preset, program, Init, Randomize, Copy to Part, Paste) builds a patch and calls it. | Never torn (no torn block in 2,400 loads, against 11 to 189 torn blocks in 300 loads row by row, Table 2); the audio thread never reads a lock; no allocation; a few µs on either thread. | Row by row on the message thread (torn whenever a block starts mid-load; slower with a real host). | |
| 6 | **How the engine takes it** | **Immediately**: `setImmediately()` for each output that changed, before the block. The switches and anything `setImmediately()` defers go as the block's events at sample 0. | The same to the bit as a restored session (the test); no 10 ms of neither patch (+13.8 dB median edge ramped against −3.8 immediate, Table 3); and it is what M1.7's hand-offs already ask of preset loads ("the `…Immediately()` forms"). | Ramped (the host's path). | |
| 7 | **The host** | **Each changed row, once, from the message thread's timer, by a notification alone** (task 5's path); locked and unchanged rows not at all. | The host's display and JUCE's cache follow the load; no notification on the audio thread; a load costs the host 193 notifications, not 220. JUCE's VST3 wrapper sends each as `performEdit()` outside a gesture, so a host recording automation may record a preset change (M1.12 checks, with MC5). | Notify every row; or none, and let M1.10's program parameter's `kParamValuesChanged` do it (it exists only with a program list). | LK6 |
| 8 | **Where it is built** | **`libs/interop`**: a generic patch (rows' host values, cells), a lock set (rows, cells, and named groups of them the plugin gives), the resolve, and the snapshot slot with its timer fallback. **`plugin/`**: the parts and panels from the table, the lock names on a tracked list (`tests/golden/parameters/lock_names.txt`: `part.a`, `part.b` and each `panel.<panel>`; row IDs and menu names are already tracked), the `locks` session name (`session_names.txt`), and the immediate application through `EngineOutputs`. | The library knows nothing about Brutalis; the names are permanent once released, like every ID. | | |
| 9 | **The restored session's arpeggiator** | **Fix it in stage 2**, test first: the rebuild applies the switch so it takes effect (the block's event at sample 0, as the immediate load does, or a reset of the fresh engine after `setImmediately()`). | A reopened project with the arpeggiator on plays without it until the transport starts (Table 6). | Leave it to M1.10. | |
| 10 | **The AmpEnv link (task 7) and Copy to Part** | **A load leaves a locked row of a linked envelope alone even if the other part's takes the preset's value** (AL7: the link mirrors edits, not loads), so a linked pair can differ after a load; task 7 decides whether its next edit re-equalises them. **Copy to Part leaves the target part's locked rows alone** (the test). | One rule for every load. | The link overriding the lock at load. | AL7, LK7 |
| 11 | **The demo** | LK1–LK7 for the demo (inventory §17). | Sylenth1's sources say almost nothing about locks after v3.053. | | |

**Choices for the project owner:** 1 (what can be locked: with panels or without), 3 (loads only, or freeze), 4 (where the locks live).

## The project owner's decision (2026-12-07)

The project owner chose every recommendation ("do recommended"; Decisions log):
- **What can be locked (1):** every row, every modulation menu, each part (its 35 rows) and each of the 33 panels.
- **How scopes combine (2): flags**, saved as the scopes the user chose.
- **What a lock acts on (3): loads only**: a preset load, a program change, Init, Randomize, Copy to Part, a panel's Paste and Init. Never the host's automation, a CC, the user's own edits or a session restore.
- **Where the locks live (4): in the session**, a `locks` section of names; a new instance starts from the user's default locks in the per-user settings file.
- **The load (5): one snapshot** resolved over the locks on the message thread, taken whole before a block, the timer applying one no block takes within two ticks.
- **The engine (6): set immediately**, a switch's change as the block's event at sample 0.
- **The host (7):** each changed row told once, from the message thread's timer, by a notification alone.
- **The code (8):** the generic patch, lock set, resolve and snapshot slot in `libs/interop`; the parts, panels, lock names (a tracked list) and the immediate application in `plugin/`.
- **The restored arpeggiator (9):** fixed in stage 2, test first.
- **The link and Copy to Part (10):** a load leaves a locked row alone whatever the link; Copy to Part leaves the target part's locked rows alone.
- **The demo (11):** LK1–LK7 for M1.13.

## As built

Stage 2 (2026-12-07) built the decision, with the tests written before the code was compiled. The plugin's load is the stage-1 prototype's immediate snapshot to the bit (three random patches over a row, a part, a panel and a menu locked, a chord held across the load).

All 18 deliberate breaks were caught:
- the row masks ignored;
- the menu masks ignored (no test caught it at first: the random patch's value for the locked menu was its own; the test now makes every menu differ);
- the engine not set at once;
- the host never told of a load;
- no timer fallback;
- a load applied on the message thread as it is posted;
- the rebuild's switch event not sent;
- the locks not saved in the session;
- the locks not restored;
- a restored name this build doesn't know not counted;
- no default locks at construction;
- the default locks not written;
- rows already at the patch's value set again (and the host told of them);
- a group's unlock clearing what its rows had locked on their own (expand);
- a short patch's missing rows taken;
- a load applied twice;
- no patience;
- Copy to Part copying the wrong way.

**In `libs/interop`** (`anoesis::interop`, [presets/patch_load.hpp](../../libs/interop/anoesis_interop/presets/patch_load.hpp)), knowing nothing about Brutalis:
- `Patch`: every row's host value and every lockable cell's value (the plugin's cells are its menus).
- `LockLayout` and `LockGroup`: what the plugin gives: each row's and cell's persisted name, and named groups of rows and cells (a part, a panel).
- `LockSet`: rows, cells and groups locked, **combined as flags**. A row is locked if it is, or if a locked group holds it; each row and cell counts the locked groups holding it, so two overlapping groups unlock it only when both are off, and unlocking a group gives back what was locked on its own.
  - `names()` lists the scopes chosen (rows, cells, then groups, in the layout's order); `setNames()` replaces the set from names and returns how many it didn't know, which it skips. `text()` and `setText()` are the same names separated by spaces.
  - Not thread-safe: the plugin guards it.
- `resolve()`: a patch over the locks into masks, reusing the output's storage. A row or cell the patch doesn't hold (an older preset) is kept, as a locked one is.
- `LoadSlot`: one load at a time from the message thread to the audio thread, as a four-state atomic (idle, writing, ready, applying).
  - `post()` (the message thread) claims the slot when it is idle or holds a load no block has taken (which it replaces), resolves into it and marks it ready. It waits, yielding, while the audio thread applies.
  - `take()` (the audio thread, before a block) applies a ready load whole; `tick()` (the message thread's timer) applies one that has waited past its patience (two ticks). A compare-and-swap gives each load to one of them.
  - Allocates only at construction (and in `post()` for a layout larger than it was made for); `take()` and `tick()` never.
  - *Since M1.12 task 2 ([validators-and-state.md](../plugin/validators-and-state.md#as-built)):* `overlay()` lays a waiting load (or one being applied) over a patch without taking it, the locked rows and cells kept: what a save must hold before the block.

**In `plugin/`**:
- [locking.hpp](../../plugin/source/locking.hpp): the parts (a row's part from its ID's prefix: `osc.a1.`, `osc.a2.`, `filter.a.`, `amp_env.a.`, `mix.a`, and B's), the panels (an ID up to its last `.`, the arpeggiator's rows in `arp`), each part row's counterpart, the patch's 20 cells (the 16 destination menus, then the 4 misc sources, by their session names; since task 7 a 21st, the AmpEnv link's switch, `amp_env.link`, on no part or panel: [amp-envelope-link.md](amp-envelope-link.md#as-built)), and `lockLayout()`: the rows, the cells, and 35 groups, `part.a`, `part.b` and `panel.<panel>` for each of the 33 panels. `initPatch()` and `copyToPart()` build the patches Init and Copy to Part load. The group names, the session's section and the settings key are in the tracked list [lock_names.txt](../../tests/golden/parameters/lock_names.txt).
- [instance_settings.hpp](../../plugin/source/instance_settings.hpp): `SettingsStore::defaultLocks()` and `saveDefaultLocks()`, the default locks as text under `default_locks` in the per-user file, written at once.
- [plugin_processor.hpp](../../plugin/source/plugin_processor.hpp):
  - `locks()` and `setLocks()`: a copy of the instance's locks and its replacement, under a mutex (a host may save the session on any thread). A new instance starts from the user's default locks; `saveLocksAsDefault()` writes the instance's.
  - **`load()`** (the message thread) posts the patch over the locks to the slot. **The audio thread takes it first thing in `processBlock()`**: each unlocked row whose host value differs is set (`setValue()`) and flagged for the host, as a CC's move is; each unlocked menu is set; and the outputs the rows change are set in the engine at once (`setImmediately()`), from a second `EngineOutputs` brought up to the outputs as sent. The block then drains the rows as changes, and its events at sample 0 change nothing the engine already holds but the arpeggiator's switch, which the engine takes only as an event.
  - `messageTick()` tells the host of each flagged row once (task 5's path) and applies a load that has waited past two ticks (the host isn't running the audio), there by `setValueNotifyingHost()`.
  - `patch()`: the instance's patch now.
  - **The session saves the locks** as a `locks` section, one entry per name (value 1), empty when nothing is locked. A restore takes them as saved; a session with no section (from before locking) keeps the instance's. A name the build doesn't know is skipped and counted in `lastLoad().unknown`.
  - **The restored arpeggiator (recommendation 9):** `rebuildEngine()` still sets every output away from the init patch with `setImmediately()`, and now also queues the arpeggiator's switch as the next block's first event, so a reopened project (or a new oversampling factor) plays the arpeggiator at once.

**The tests.**
- [tests/interop/locking_test.cpp](../../tests/interop/locking_test.cpp) (`[locks]`, 7 cases): flags with overlapping groups; names and text, unknown names skipped; the resolve, a short patch kept; the slot (one load, a newer replacing one not taken), the timer after its patience, no allocation in `take()`, and a load taken whole while another thread posts.
- [tests/plugin/locking_test.cpp](../../tests/plugin/locking_test.cpp) (`Locking:`, 11 cases): the layout and the tracked list; a load leaving locked rows and menus alone and moving nothing until a block; **the prototype to the bit**; automation, a CC, an edit and a session restore moving a locked row; the locks in the session and the default locks; Copy to Part and Init; the host told once from the message thread; the timer's fallback; never torn under threads; no allocation; the arpeggiator after a load and after a restore.
- The stage-1 prototype's session test now finds the plugin's own (empty) `locks` section.

The load's work on either thread is the prototype's, line for line, so stage 1's costs stand (Table 4): about 150 µs more for the block that takes a 193-row load, a few µs to post one. The lock tests are clean under ThreadSanitizer.

## What this pushes on

- **Task 7 (the AmpEnv link):** a locked row of a linked envelope keeps its value through a load while the other part's takes the preset's (recommendation 10); the link switch is a row like any other, lockable (AL7's "a locked link switch keeps the link's state").
- **M1.10 (presets):** every load (a preset, a program change, Init, Randomize, Copy to Part, a panel's Paste and Init) builds a patch and calls this task's load (`PluginProcessor::load()`; `initPatch()` and `copyToPart()` build two of them already); nothing sets rows one by one. A program change the host sends on the audio thread must reach `load()` on the message thread. Softube excludes locked controls when it decides whether a preset has been edited; M1.10 decides ours.
- **M1.11 (the GUI):** Lock and Unlock in each control's right-click menu and in each panel's menu, a part's lock, how a locked control looks, "unlock all", and "save locks as default".
- **M1.12 (validation):** what hosts record when a load notifies them (LK6, MC5).

## References

- LennarDigital, [version history](https://lennardigital.com/sylenth1/whatsnew.php): v3.031 (12 May 2017), v3.053 (25 March 2019), v3.063 and v3.066 (Copy to Part); read 2026-12-07.
- KVR forum, LennarDigital: [t=484599](https://www.kvraudio.com/forum/viewtopic.php?p=6782687) (dune_rave, 13 May 2017: what v3.031 locked); the Ideabox thread, [p=6493904](https://www.kvraudio.com/forum/viewtopic.php?p=6493904) (dune_rave, 19 June 2016: "lock arpeggiator, effects, oscillators, modulation").
- KVR news, [LennarDigital updates Sylenth1 to v3.053](https://www.kvraudio.com/news/lennardigital-updates-sylenth1-to-v3-053-44678) (27 March 2019); rekkerd.org, [v3.053](https://rekkerd.org/lennardigital-improves-sylenth1s-audio-engine-in-v3-053-update/) (28 March 2019).
- Softube, [Parameter Value Lock](https://www.softube.com/uk/user-manuals/parameter-value-lock); Minimal Audio, Current, [Parameter locking](https://manual.minimal.audio/current-manual/additional-settings/parameter-locking); Output, Portal, [Tips & tricks](https://support.output.com/en/articles/10297859-tips-tricks) (27 October 2025).
- JUCE 9.0.5: `juce_audio_plugin_client_VST3.cpp` (`paramChanged`, `beginGesture`, `Param::setNormalized`, `setComponentState`, `audioProcessorChanged`), `juce_audio_plugin_client_AU_1.mm` (the program-changed flag).
- Inventory: [§4, AmpEnv A/B link](../reference/sylenth1-features.md#ampenv-ab-link) (AL7), [§9](../reference/sylenth1-features.md#the-arpeggiator-what-is-known) (AR20), [§17, Locking](../reference/sylenth1-features.md#locking-what-is-known) (LK1–LK7).
