# The preset and panel actions

M1.10 task 4: the actions that change a patch or the bank, short of loading a file. These are Clear, Randomize, Reset, Rename, Copy to Part and the further Copy To options, the bank's Copy, Paste, Insert and Delete, and the panel menus' Copy, Paste and Init. This page covers:

- **Theory:** why every action is a patch built and loaded, not rows set one by one; what a random patch draws, and why a uniform draw over every control is often silent or loud; what "edited" can mean once locks exist; what Reset can go back to; shifting a list in a bank that the session saves as differences; and where a clipboard can live.
- **The evidence:** Sylenth1's manual (pp. 12–13 and 20), the changelog, the demo's panel menu (AR20), the decisions earlier tasks handed on (M29, AL6, AL7), and JUCE 9.0.5's system clipboard.
- **The prototype:** a generic randomizer, the bank's edits, an edited test, a panel codec and two clipboards on a toy table, and Brutalis's scopes, panels, twins and two Reset references in front of task 3's processor.
- **What it measured**, **the recommendations** for the project owner (five of them choices), the decision, **what was built**, and what this pushes on.

**Status:** done (2026-12-11). Stage 1 gathered the evidence, the project owner chose every recommendation the same day ([the decision](#the-project-owners-decision-2026-12-11)), and stage 2 built it ([as built](#as-built)).

## Theory

### Every action is one load

Since M1.9 task 6, a patch changes in one of two ways:
- **An edit:** one row moved by the editor, the host or a CC. The host hears it as that row's change, and the AmpEnv link mirrors it.
- **A load:** a whole `Patch` posted to `PluginProcessor::load()`. It is resolved over the locks, taken whole before a block, and set in the engine at once. The host is told of each row it changed, and the link mirrors none of it.

An action that changes many rows at once, such as Clear, Randomize, Reset, Copy to Part or a panel's Paste, is a load by this rule. Setting its rows one by one would make the host hear 220 edits. The link would mirror half of them. A block could start with half the patch, and locked rows would move. So each action **builds** a patch from the one playing and **loads** it. `initPatch()` and `copyToPart()` already build two of them (M1.9 task 6).

What differs between actions is only how the patch is built. Each is a pure function from the patch playing (plus a bank, a clipboard or a seed) to a new patch. So each can be tested without the engine.

### A random patch

A synthesizer's Randomize sets controls to random values. Three choices decide what comes out:

- **Which controls.** Some controls aren't the sound: Main Volume, Polyphony, Bend Range, and Sync (a timing switch). Drawing Polyphony 0 or Main Volume near 0 silences a patch. Drawing Bend Range changes how the user's wheel plays.
- **Over what range.** A knob drawn uniformly over its host value is drawn uniformly along its travel, which is what a user perceives. A menu must be drawn over its **real entries**. Five of Brutalis's menus keep spare host steps for Phase 2 (M1.9 task 2), and a value drawn there isn't a menu entry.
- **Guards.** A uniform draw over a synth's controls gives patches that are often silent: an oscillator with no voices, a filter with no input, an attack of many seconds. It also gives patches that are often far louder than the init patch: four oscillators of eight unison voices each, resonance, drive and distortion. Guards narrow some ranges so that a draw stays audible and its level stays near the init patch's.

A random patch also needs a **source of randomness**. A seeded generator makes Randomize repeatable for tests and the same on every compiler. The standard library's distributions are implementation-defined, so the draw maps the generator's raw bits itself.

### Edited, and what Reset goes back to

A preset browser usually marks a preset that has been changed since it was loaded ("edited", often an asterisk). Reset undoes those changes. Both need a **reference**: the patch the slot is compared against, and the patch Reset loads.

- **The bank file's preset**: what the slot holds in the bank as saved. This needs no new state: task 2 already keeps the bank file's patches to work out the changed slots. But a preset file dropped on the slot isn't the reference. Reset after a drop goes back to the slot's preset from before the drop, so the dropped preset is lost.
- **The preset last loaded into the slot**: from the bank, from a preset file, or by a paste. This needs a reference per slot. The session must hold the references that differ from the bank file, beside the changed slots.

Locks complicate "edited". A locked row keeps its value across a load, so right after loading a preset, the patch can differ from the preset in exactly the rows the user locked. Counting those rows makes every preset look edited the moment it loads. Softube's products count only unlocked controls (M1.9 task 6's evidence).

### Shifting a list the session saves as differences

Task 2 decided that the session holds the bank file's name, the slot playing, and **the slots this instance changed** (each a whole preset, about 8 KB). It is cheap when few slots change. An Insert or a Delete in a list moves every slot after it, though. Every slot it moves is then a changed slot, and the session grows by the presets moved. How far the shift goes is the question: to the end of the whole bank (512 slots), or to the end of the slot's sub-bank (128 slots, the length of the popup list the user sees).

### Where a clipboard lives

Copy puts something on a clipboard, and Paste reads it. There are three places a clipboard can be:

- **The instance:** each plugin instance has its own clipboard. A panel can't move between tracks.
- **The process:** a static shared by the instances in one host. A panel can move between tracks, but not between hosts.
- **The system clipboard**, as text: a panel can move between tracks, hosts and machines, and the text can be pasted into an email or a text editor. Then the clipboard may hold anything, so the paste must refuse what isn't ours, whole.

## The evidence

### Sylenth1

From the manual (v2.5):
- **p. 13, "Editing presets":**
  - "You can copy a preset to another program number by clicking the *Copy* option from the *Preset* menu and using the *Paste* or *Insert* options at a different program number afterwards. *Delete* will delete a preset from the list."
  - "If you want to create your own presets and start with a clean setting, you can choose the *Clear* option that will initialize all parameters of the currently selected preset. The *Randomize* option allows you to randomize all parameter settings which can be useful if you want to create new sound effects."
  - "With the *Reset* option you can reset the parameters of the currently selected preset to its original state. This way you can undo all parameter changes you made to the selected preset."
- **p. 12, "Renaming presets":** "The name of a preset can be changed by clicking the small dot on the left side of the preset name. To cancel editing, press the *Esc* key or click anywhere outside the edit box. To apply the changes press *Enter*."
- **p. 20:** "Effect settings can be copied and pasted to different patches using the *C* and *P* buttons in the right upper corner of each effect panel."

From the changelog ([whatsnew.php](https://lennardigital.com/sylenth1/whatsnew.php), read 2026-12-11), every line on these actions:

| Version | Line |
|---|---|
| v3.031 (2017) | "Added lock function in right-mousebutton menu for certain parameters (when switching presets)." |
| v3.053 (2019) | "Added locking options for all parameters and parts." |
| v3.063 (2019) | "Added 'Copy to part A/B' menu options." |
| v3.066 (2020) | "Added more 'Copy To' menu options." |

No line mentions Randomize, Clear, Reset, Insert, Delete, rename, a clipboard, undo, or an edited mark.

From the demo (the project owner's screenshots, 2026-11-23; AR20): the arpeggiator's panel has a ▼ menu of Copy, Paste, Init, a separator, and Lock, where v2.5 had C and P buttons.

From earlier tasks' decisions (the hand-offs in PLAN.md):
- **M29:** Copy to Part leaves the modulation slots alone, because they belong to no part.
- **AL6:** with the link on, Randomize draws part A's envelope and mirrors it. As a load mirrors nothing (M1.9 task 7), the patch Randomize builds must hold the equal pair.
- **AL7:** Copy to Part copies the envelope like any part control, and the link then keeps the copy in step.
- **AR20 and the effects' hand-offs (M1.6, M1.7):** each panel menu's Copy and Paste carry the panel's settings, not its on/off checkbox. Init sets the arpeggiator's steps to Transpose 0, Velocity 127 and Hold off.
- **M1.9 task 6 (LK4):** every load but a session restore keeps to the locks: Clear, Randomize, Copy to Part, and a panel's Paste and Init included.

What they add up to:
- **The bank's edits work on a list:** Copy, then Paste (overwrite) or Insert at "a different program number"; Delete removes "from the list". The manual doesn't say whether the list is the 128 of the popup or the 512 of the bank, or what fills the slot a Delete frees.
- **Clear initializes "the currently selected preset"**, so it is an edit of the current slot. Whether it renames the slot isn't said.
- **Randomize randomizes "all parameter settings"**. Whether that includes Main Volume, Polyphony or the switches isn't said, and nothing describes how often it gives silence.
- **Reset undoes "all parameter changes you made"**, back to "its original state". That implies a reference per slot. Whether a preset file loaded into the slot becomes the original isn't said.
- **"More 'Copy To' options"** (v3.066) aren't named anywhere found.

Inventory §11 now holds these, with PA1–PA8.

### JUCE 9.0.5

Read in `external/JUCE` (tag 9.0.5):
- **`SystemClipboard`** (`juce_gui_basics/keyboard`) has two calls: `copyTextToClipboard()` and `getTextFromClipboard()`. It is text only.
  - On **macOS** it writes `NSPasteboard`'s general pasteboard.
  - On **Windows** it writes `CF_UNICODETEXT`, opening the clipboard with no owner window.
  - On **Linux** it owns X11's `CLIPBOARD` and `PRIMARY` selections from JUCE's message window and serves the text from memory. So the text lasts only while the host process runs, unless a clipboard manager copies it. It needs an X display, so a headless test can't use it.
  - All three are `juce_gui_basics`, for the message thread. `libs/interop` depends only on `juce_audio_processors`.
- **`updateHostDisplay(ChangeDetails().withProgramChanged(true))`** is the only way to tell a host that a program's name changed (task 2). The AU wrapper re-reads the present preset's name. VST3's program list names aren't re-read unless the index changes.

### The plugin as built

- `load(patch)`, `patch()`, `initPatch()` and `copyToPart()` exist. Each load is resolved over the locks.
- `renameProgram(slot, name)` and `changeProgramName()` rename a slot; the host is told when the slot is the current one (task 2).
- The bank lives in `programs`, the bank file's version in `programBase`, and the audio thread's copy in `ProgramSwitch` (task 3). Task 3 asked that every action that changes a slot holds the switch, collects the kept edits first, and updates the switch.
- Nothing yet draws a random patch, marks a preset edited, keeps a reference for Reset, shifts the bank, or copies a panel.

## The prototype

**The generic part** ([tests/interop/action_candidates.hpp](../../tests/interop/action_candidates.hpp)) knows nothing about Brutalis:
- **`Draws`**: SplitMix64, seeded. It gives a float in [0, 1) as k / 2^24 and an index by a 32-bit multiply, the same on every compiler.
- **`randomize(from, rows, cells, mirrors, draws)`**:
  - Each row is kept, or drawn from a list of its legal host values, or drawn uniformly over a range of host values.
  - Each cell is kept or drawn over its entries.
  - Then each mirror copies one row onto another (a link's pair).
  - **Every row and cell consumes one draw whether drawn or kept.** So the same seed gives a row the same value in every scope that draws it.
- **The bank's edits:** `pasteSlot()`; `insertSlot()` and `deleteSlot()` with a `Shift` (across the bank, or within the slot's sub-bank). An insert drops the range's last preset. A delete fills the range's last slot with a blank. Each returns the slots it changed.
- **`differences(now, reference, locks)`**: rows and cells that differ bit for bit, every one or only those no lock holds.
- **A panel's text:** `copyPanel()` writes the preset format's document (D7) under a root of its own: a `panel` section naming the panel, then `rows` and `menus` holding only the panel's entries. `pastePanel()` refuses the text whole if:
  - it isn't that root;
  - it names another panel;
  - it lacks any of the panel's entries;
  - or the preset codec refuses it (a cut file, a bad value).

  Otherwise it decodes the text alone, as a preset, so its format's migrations would run. Then it takes only the panel's rows. `initPanel()` sets the panel's rows to their defaults. `copyRows()` copies rows by pairs (Copy To).
- **Two clipboards:** `InstanceClipboard` and `ProcessClipboard` (a static behind a mutex).

**On Brutalis** ([tests/plugin/preset_action_candidates.hpp](../../tests/plugin/preset_action_candidates.hpp)), in front of task 3's processor, unchanged:
- **Randomize's five scopes:**
  - **everything:** every row over its legal values, every menu over its keys;
  - **the sound:** the same, but Main Volume, Polyphony, Bend Range and Sync kept;
  - **guarded:** the sound with ranges that keep it audible. The oscillators' volumes are at least 3, A1 and B1 have at least one voice, and each part's Mix is at least 4. The attacks are at most 3 and the releases at most 6. The cutoffs are at least 3, resonance at most 8 and drive at most 6. Neither filter's input is "-". Distortion is at most 6, and the effects' feedback at most 70 %;
  - **levelled:** guarded, with the levels and gains capped as well. The oscillators' volumes are from 3 to 6 and Mix is at most the init patch's. Resonance is at most 6, drive at most 3 and distortion at most 4. The EQ's boosts are at most 6 dB, and feedback at most 50 %;
  - **balanced:** levelled, then the volumes of the oscillators sounding (a voice or more) are scaled alike so they total at most 10, the init patch's one oscillator at full volume.

  In every scope, the link's switch is never drawn. With it on, part B's amp envelope takes part A's draw.
- **The eight panel menus** (the arpeggiator's and the seven effects'): each panel's rows less its switch. The text's root is `brutalis_panel`. Init sets the rows to the init patch's values.
- **Copy To between twins:** oscillator to oscillator (any of the four), filter A and B, AmpEnv A and B, ModEnv 1 and 2, LFO 1 and 2, row by row on the IDs' suffixes.
- **A front for Reset and edited**, with one of two references: the bank file's preset (taken from the bank at construction), or the preset last loaded into the slot (updated by the slots a preset file fills). Reset loads the reference with part A winning. Edited compares `patch()` with the reference, by every row or by the unlocked rows.

**The tests:**

[tests/interop/action_candidates_test.cpp](../../tests/interop/action_candidates_test.cpp) (`[interop][actions]`, 6 cases, on a toy table of 9 rows and a menu):
- Randomize repeating from its seed, a draw the preset codec takes back exactly, every menu entry reached and none of the spare steps, a kept row not moving the other rows' draws, a range, a mirror;
- paste, insert and delete across the bank and within the sub-bank, and insert then delete giving the bank back but for the slot dropped;
- edited by every row and by the unlocked ones, and -0 not equal to 0;
- a panel's Copy carrying only its rows (not its switch, not another panel's), Paste over another patch, a menu by key, and a paste refused whole for another panel's text, a cut text, another root, empty text, a missing row and a bad value; Init;
- Copy To by pairs;
- the instance's clipboard unseen by another instance, the process's shared.

[tests/plugin/preset_action_candidates_test.cpp](../../tests/plugin/preset_action_candidates_test.cpp) (`[plugin][actions]`, 7 cases, on the processor):
- Clear as the init patch with a locked row kept; Copy to Part B leaving the modulation menus and, with the link on, an equal pair;
- every scope repeatable, 200 draws each taken back exactly by the preset codec, the link's switch never drawn, the setup rows kept, the guards held, a Phase 2 menu drawn over its real entries only, the link's pair equal;
- Randomize through `load()` with the arpeggiator's panel locked;
- Copy To's pairs for every twin, and nothing else changed;
- the eight panels' rows (the arpeggiator 55, distortion 3, phaser 8, chorus 7, EQ 5, reverb 5, delay 10, compressor 4), none with its switch; a delay panel copied in one instance and pasted in another through the process's clipboard; refused through an instance's own clipboard and for another panel; the arpeggiator's Init;
- **Reset to each reference** after a preset file dropped on the slot and an edit; Randomize and Clear undone by Reset; an edit kept across a selection still an edit;
- **edited with Main Volume locked apart from the preset**: edited by every row, not by the unlocked rows, and Reset unable to change it either way.

The report ([tests/plugin/preset_actions_report.cpp](../../tests/plugin/preset_actions_report.cpp), hidden, `[preset-actions-report]`, relwithdebinfo) prints tables 1 to 5.

## What it measured

### Table 1: Randomize's scopes over 300 draws each

Each draw is loaded and rendered at 48 kHz: C4 at velocity 100 held 0.5 s, then released for 0.5 s. The peak is over both channels.

| Scope | Silent (peak below −60 dBFS) | Past full scale (peak above 0 dBFS) | Not finite | Median peak (dBFS) | 90th percentile (dBFS) | Building a draw (µs, median) |
|---|---|---|---|---|---|---|
| the init patch (one patch) | no | no | no | −3.9 | | |
| everything | 14.3 % | 9.7 % | 0 | −18.9 | −0.5 | 5.7 |
| the sound | 13.3 % | 26.0 % | 0 | −10.5 | 9.0 | 5.6 |
| the sound, guarded | 0.0 % | 67.3 % | 0 | 3.4 | 17.6 | 5.4 |
| the sound, guarded and levelled | 0.7 % | 39.7 % | 0 | −3.0 | 8.1 | 5.9 |
| the sound, guarded, levelled and balanced | 2.3 % | 27.0 % | 0 | −6.6 | 5.7 | 8.1 |

### Table 2: what the silent draws had

A draw may have several of these.

| Scope | Polyphony 0, Mono Legato off | No part heard | Both filters' input "-" | Both amp attacks past 5 | Main Volume below 1 | None of these |
|---|---|---|---|---|---|---|
| everything | 9 | 0 | 25 | 13 | 8 | 1 |
| the sound | 0 | 0 | 34 | 14 | 0 | 4 |
| guarded | 0 | 0 | 0 | 0 | 0 | 0 |
| levelled | 0 | 0 | 0 | 0 | 0 | 2 |
| balanced | 0 | 0 | 0 | 0 | 0 | 7 |

### Table 2b: what the draws past full scale had

| Scope | Past full scale | Oscillators sounding past 15 of Volume in all | A Mix above the init patch's | Resonance past 8 | Drive past 5 | Distortion on, past 5 | EQ on, a boost past 6 dB | None of these |
|---|---|---|---|---|---|---|---|---|
| everything | 29 | 18 | 14 | 9 | 23 | 7 | 9 | 1 |
| the sound | 78 | 56 | 43 | 29 | 62 | 25 | 26 | 0 |
| guarded | 202 | 196 | 170 | 0 | 68 | 17 | 68 | 0 |
| levelled | 119 | 99 | 0 | 0 | 0 | 0 | 0 | 20 |
| balanced | 81 | 0 | 0 | 0 | 0 | 0 | 0 | 81 |

- **A uniform draw is silent one time in seven.** In "everything", Polyphony 0 and Main Volume near 0 are part of the cause. In both unguarded scopes, the commonest cause is **both filters' input set to "-"**, the way a part is muted. The next is **two attacks past 5**, which don't open within the half second held.
- **Guarding audibility alone makes it loud.** With the oscillators and Mix forced up, the median draw is 3.4 dBFS, 7 dB above the init patch, and one in ten is 17.6 dBFS or more.
- **The level is mostly the oscillators' volumes added up.** Capping each knob still leaves 40 % past full scale, 99 of them with the oscillators totalling more than 15. Scaling the oscillators to the init patch's total brings the median to −6.6 dBFS, 2.7 dB below the init patch. The 90th percentile is 5.7 dBFS, against 9.0 for the unguarded sound.
- **The 81 balanced draws still past full scale have none of the causes counted.** They are peaks of unison, pan, the filters' and effects' own responses and modulation, each a few dB. A random patch past 0 dBFS doesn't clip in a host that mixes in floating point, but it is loud. Guarding further means guarding modulation, which Randomize exists to explore.
- **No draw was ever non-finite** (1,500 draws), and building one takes 6–8 µs.

### Table 3: the bank's edits on a bank of 512 random presets

Each edit is applied to the bank as its file holds it. The timing covers the edit and updating task 3's switch for the slots changed.

| Edit | Slot | Slots changed | The session's changed slots (KB) | The edit and the switch updated (ms, median of 21) |
|---|---|---|---|---|
| paste | 1, 201 or 512 | 1 | 8.0 | 0.000 |
| insert, across the bank | 1 | 512 | 3971.5 | 0.020 |
| insert, across the bank | 201 | 312 | 2420.5 | 0.011 |
| insert, within the sub-bank | 1 | 128 | 992.8 | 0.005 |
| insert, within the sub-bank | 201 | 56 | 434.8 | 0.002 |
| insert, either | 512 | 1 | 8.0 | 0.000 |
| delete, across the bank | 1 | 512 | 3970.2 | 0.019 |
| delete, across the bank | 201 | 312 | 2419.1 | 0.011 |
| delete, within the sub-bank | 1 | 128 | 991.5 | 0.005 |
| delete, within the sub-bank | 201 | 56 | 433.5 | 0.002 |
| delete, either | 512 | 1 | 6.7 | 0.000 |

- **The edit itself is free.** Moving 512 presets and updating the switch takes 20 µs.
- **The session pays for every slot moved.** An insert at the bank's first slot moves all 512 presets, and the session holds 3.9 MB. That is task 2's whole bank in the session, which the session's design exists to avoid. Within the sub-bank, the worst is 128 slots and 1 MB, and a quarter of that on average. Saving the bank resets the changed slots to none, as task 2 built.

### Table 4: edited at once after a selection, with a lock

128 slots of a random bank are selected in turn, each after the lock is set with a value apart from every preset's.

| Locked | Edited by every row | Edited by the unlocked rows | Rows differing (median, every row) |
|---|---|---|---|
| nothing | 0 % | 0 % | 0 |
| Main Volume | 100 % | 0 % | 1 |
| the arpeggiator's panel | 100 % | 0 % | 46 |
| part A | 100 % | 0 % | 31 |

- **By every row, any lock makes every preset look edited the moment it loads.** Reset can't clear the mark, because the lock holds the row (the plugin test).
- **By the unlocked rows, a preset is edited only by what the user changed after loading it.**

### Table 5: the panel menus' Copy and Paste as text

200 random patches each, every paste over another random patch.

| Panel | Rows | Text (bytes, median) | Copy (µs, median) | Paste (µs, median) | Exact round trips |
|---|---|---|---|---|---|
| arp | 55 | 2099 | 407.0 | 56.6 | 200 of 200 |
| fx.distortion | 3 | 249 | 369.2 | 18.8 | 200 of 200 |
| fx.phaser | 8 | 430 | 380.7 | 21.9 | 200 of 200 |
| fx.chorus | 7 | 378 | 379.9 | 21.1 | 200 of 200 |
| fx.eq | 5 | 293 | 368.4 | 19.1 | 200 of 200 |
| fx.reverb | 5 | 309 | 378.1 | 19.9 | 200 of 200 |
| fx.delay | 10 | 486 | 380.2 | 22.6 | 200 of 200 |
| fx.comp | 4 | 271 | 378.8 | 19.2 | 200 of 200 |

- **Every paste is exact**: each row of the panel takes the copied value to the bit, and every other row keeps its own.
- **The text is small**: 250 bytes to 2 KB. A whole preset is about 8 KB.
- **Copy costs 0.4 ms**, almost all of it encoding the whole patch before the panel's entries are picked out. Stage 2 can encode the panel's rows alone. It runs on the message thread either way.

## What the build found

- **A menu of note values has no labels.** The phaser's LFO rate is a menu whose entries are the sync note list, with `labels` empty and `steps` set. The first randomizer drew it as a knob, and the preset codec then snapped the value to a step, so the draw didn't come back exactly. A menu's entries are its labels, or its steps when it has none.
- **The silence of a random patch is mostly the filter input.** Before measuring, the expected causes were Polyphony and the oscillators' voices. Table 2 shows that "-" on both filters' inputs, the way a part is muted, silences more draws than everything else together.

## Recommendations

| # | Question | Recommendation | Why | Alternatives | Questions |
|---|---|---|---|---|---|
| 1 | **Each action** | **One patch built from the patch playing, and one `load()`**, over the locks. These are Clear (`initPatch()`), Randomize, Reset, Copy to Part (`copyToPart()`), Copy To, and a panel's Paste and Init. Each is an edit of the current slot, kept in it when another is selected (task 2), and undone by Reset. Each holds task 3's switch only as `load()` already does. | M1.9 task 6's rule; the locks, the link and the host each behave as for a preset (LK4, AL6, AL7). | | LK4 |
| 2 | **Clear** | **The init patch**, its name "Init" (the init preset's). | "start with a clean setting"; the init bank's slots are named "Init" (task 2). | The name kept. | PA1 |
| 3 | **Randomize** *(a choice for the owner)* | **The balanced scope**: every row and menu but **Main Volume, Polyphony, Bend Range and Sync**, never the link's switch, each menu over its real entries. With the guards and caps above, the oscillators sounding are scaled to total one oscillator at full volume. With the link on, part B's envelope takes part A's draw. The name is kept. Seeded: one generator per instance, seeded from the instance's seed, a new draw at each Randomize; a test passes its own seed. | 2.3 % silent and a median 2.7 dB below the init patch (table 1), against 13 % silent and a 90th percentile of +9 dBFS for the unguarded sound. The guards keep every control in play over most of its range, so Randomize still explores. | **The sound**, unguarded: closest to "randomize all parameter settings", but one draw in seven is silent and one in four loud. **Everything**: also Polyphony 0 and Main Volume. | PA2, AL6 |
| 4 | **Reset** *(a choice for the owner)* | **The preset last loaded into the slot**: by the bank (loaded or opened), a preset file dropped or loaded into it, or the bank's Paste or Insert. A bank saved makes every slot's reference what was saved. Reset loads the reference with part A winning, its name included. Clear, Randomize, Copy to Part, Copy To, a panel's actions and every edit are undone by it. **The session holds the references that differ from the bank file**, as it holds the changed slots. | A preset file dropped on a slot is what the user then works from. Under the bank file's reference, Reset after a drop silently gives back the preset the drop replaced (the plugin test). | **The bank file's preset**: no new state, but a dropped or pasted preset can't be reset to. | PA3, BK1 |
| 5 | **Edited** *(a choice for the owner)* | **Only rows and menus no lock holds**, compared bit for bit with the slot's reference (as `partAWins()` loads it). `edited()` is a processor call for the GUI's mark (M1.11). The host is told nothing more: each row a load or edit changes is already told. | Any lock otherwise marks every preset edited the moment it loads, and Reset can't clear it (table 4). Softube does the same (M1.9 task 6). | **Every row and menu.** | PA7 |
| 6 | **The bank's edits** *(a choice for the owner)* | **Copy** puts the current slot's preset, with its edit, on the clipboard. **Paste** overwrites the current slot with it. **Insert** puts it at the current slot and shifts the rest of **the slot's sub-bank** one later, its last preset dropped. **Delete** removes the current slot's preset and shifts the rest of the sub-bank one earlier, the sub-bank's last slot then the init preset. After Paste, Insert and Delete, the current slot plays its new preset as one load. The host is told with `withProgramChanged`. Each holds the switch, collects the kept edits and updates the slots it changed (task 3). | The user sees a sub-bank's 128 as the list (the popup). An insert across the bank moves 512 presets and puts 3.9 MB in the session; within the sub-bank, at most 1 MB (table 3). | **Across the bank**: one list of 512, the session up to 3.9 MB. | PA4 |
| 7 | **The clipboard** *(a choice for the owner)* | **The system clipboard, as text in D7's format**: a preset as its file's text, a panel as a `brutalis_panel` document. A paste refuses whole any text that isn't ours, or is another panel's, or is damaged, and loads nothing. Copy and Paste reach it through an interface: the plugin's uses `juce::SystemClipboard` on the message thread, and the tests use a fake. | A panel or a preset moves between tracks, hosts and machines, and can be mailed as text; it is exact (table 5). | **The process's**: shared by one host's instances, lost when it quits, never another app's text. **The instance's**: a panel can't move between tracks. | PA5 |
| 8 | **The panel menus** | **Copy, Paste and Init** on the arpeggiator's panel and the seven effects': each carries the panel's rows less its on/off switch (the hand-offs' lists, the tests' counts). **Init** sets them to the init patch's values (the arpeggiator's steps to 0, 127 and off) and leaves the switch. A paste of another panel's text is refused. | AR20 and the M1.6 and M1.7 hand-offs; the switch is whether the effect runs, not its settings. | Init also turning the effect off. | PA8, AR20 |
| 9 | **Copy To** | **Copy to Part A/B** as built (M29: the modulation slots stay), **and Copy To between twins**: an oscillator onto any other, a filter, an amp envelope, a mod envelope or an LFO onto its twin. Nothing else changes. | v3.066's "more 'Copy To' menu options", read as the twins a part already has; each is one load. | Copy to Part only. | PA6, M29 |
| 10 | **Rename** | As built (`renameProgram()`), with a rule: surrounding spaces trimmed, control characters replaced by spaces, at most 64 characters cut at a character's start, an empty name refused. The host is told when it is the current slot (task 2). | A name must fit the LCD and a menu; Sylenth1's file holds 28 bytes of name (task 1). The file-name rule (task 1) cuts at 100 bytes. | No limit. | |
| 11 | **Names** | `brutalis_panel`, its `panel` section and `name` entry, and the eight panel names, on a new tracked list `action_names.txt`. | Clipboard text from one build pastes in every later one. | | |
| 12 | **The code's split** | **`libs/interop`**: the generator and the randomizer over row and cell draws and mirrors; the bank's edits with their shift; `differences()`; the panel codec; `copyRows()`; the clipboard interface. **`plugin/`**: the scope's kept rows, guards and balance; the panels; the twins; the references and the session's section for them; the processor's calls (`clear()`, `randomize()`, `reset()`, `edited()`, `copyToPart()`, `copyTo()`, `copyPreset()`, `pastePreset()`, `insertPreset()`, `deletePreset()`, `copyPanel()`, `pastePanel()`, `initPanel()`); the system clipboard. | `libs/interop` knows nothing about Brutalis; its tests use the toy table. | | |
| 13 | **The tests stage 2 keeps** | The prototype's cases against the processor as built; a session with references and a bank's edits, saved and restored to the bit; tsan with Paste, Insert and Delete on the message thread while program changes arrive; the clipboard's text from a fixed corpus pasting the same in every later build. | The invariants (compatibility, the audio thread, one load). | | |
| 14 | **The demo** | PA1–PA8 (inventory §11). | The manual leaves the list's length, Clear's name, Randomize's controls, Reset's reference, Copy To's entries and the clipboard unsaid. | | |

**Choices for the project owner:**
- 3, Randomize: the balanced scope, the sound unguarded, or everything;
- 4, Reset: to the preset last loaded into the slot, or to the bank file's;
- 5, Edited: by the unlocked rows only, or by every row;
- 6, the bank's edits: shifting within the sub-bank, or across the bank;
- 7, the clipboard: the system's, the process's, or the instance's.

## The project owner's decision (2026-12-11)

The project owner chose every recommendation ("do recommended"; Decisions log), the five choices included:
- **Each action (1): one patch built from the patch playing, and one `load()`** over the locks, an edit of the current slot. **Clear (2): the init patch, named "Init".**
- **Randomize (3): the balanced scope.** Every row and menu but Main Volume, Polyphony, Bend Range and Sync, never the link's switch; each menu over its real entries; the guards and caps; the sounding oscillators scaled to total one at full volume; part B's amp envelope taking part A's draw with the link on; the name kept; one generator per instance, seeded from the instance's seed.
- **Reset (4): to the preset last loaded into the slot**, by the bank, a preset file, or the bank's Paste or Insert; a bank saved makes every slot's reference what was saved. Loaded with part A winning, its name included. The session holds the references that differ from the bank file.
- **Edited (5): by the rows and menus no lock holds**, bit for bit against the reference.
- **The bank's edits (6): Insert and Delete shift within the slot's sub-bank**, Insert dropping the sub-bank's last preset, Delete leaving the init preset at its end.
- **The clipboard (7): the system clipboard, as text in D7's format**, reached through an interface; a paste refused whole if the text isn't ours, is another panel's, or is damaged.
- The panel menus (8), Copy To (9), the rename rule (10), the names (11), the split (12), the tests (13) and the demo (14) as recommended.

## What stage 2 needs

- **`libs/interop`**, knowing nothing about Brutalis:
  - **a seeded generator and a randomizer** over row and cell draws and mirrors, each row and cell consuming one draw whether drawn or kept;
  - **the bank's edits**: paste, insert and delete on a bank, shifting within a range;
  - **`differences()`** between two patches, leaving out the locked rows and cells;
  - **the panel codec**: a panel's rows and cells as a D7 document under a root the caller names, read back through the preset codec's checks, refused whole on any problem; `copyRows()` between pairs of rows;
  - **the clipboard interface**, and a rename rule for a preset's name.
- **`plugin/`**: Randomize's kept rows, guards, caps and balance; the eight panels and their rows; the twins; the references per slot and the session's section for them; the processor's calls (`clear()`, `randomize()`, `reset()`, `edited()`, `copyToPart()`, `copyTo()`, `copyPreset()`, `pastePreset()`, `insertPreset()`, `deletePreset()`, `copyPanel()`, `pastePanel()`, `initPanel()`, the rename rule in `renameProgram()`); a system clipboard over `juce::SystemClipboard`; `action_names.txt`, tracked.
- **Tests**, each run first against an inert stub: the generic parts on the toy table; the prototype's cases against the processor as built; a session with references and edits saved and restored to the bit; `tsan` with the bank's edits on the message thread while program changes arrive; the names on the tracked list.

## As built

Stage 2 (2026-12-11) built the decision. Each test ran first against an inert stub and failed:
- **the library's:** 7 of the 8 cases (51 assertions). The eighth, the clipboard in memory, tests a two-line holder defined in the header, with nothing to stub.
- **the plugin's:** 10 of the 11 cases (47 assertions). The eleventh, the bank's edits racing program changes, passed against the stub, as task 3's how-to warns a property test will: a stub that pastes nothing races with nothing. It now first requires that every Insert and Paste took the clipboard's preset.

Then the real code went in. Twelve deliberate breaks, each failing the tests that pin it, are listed with the tests below.

**What the build found.**
- **Reset can't be called `reset()`.** `AudioProcessor::reset()` is the host's call to clear the audio state, and the processor already overrides it. The action is `resetPreset()`.
- **Two breaks no test caught.**
  - **A panel's name refused nothing.** Every one of Brutalis's panels has its own rows, so another panel's text is already refused for lacking this panel's rows. The name is the only check when two panels share rows, which the library allows. A library test now gives one panel's rows a second name.
  - **The first trim of a name counted only toward the cap.** The second trim removes leading spaces anyway, so dropping the first changed nothing until a name with leading spaces runs past 64 characters. A test now has one.
- **A Clear test that expected the wrong thing.** The test bank's slots differ from the init patch only in the row the test locks. Clear keeps that row, so the slot's preset plays unchanged, and by rule 5 nothing is edited. The test now says so, then clears with the row unlocked and expects an edit.

**What changed from the plan.**
- **The names.** `differences()` is `patchDifferences()`, Reset is `resetPreset()`, and Init is `copyPanelValues()` from the init patch.
- **A preset file loaded into the playing slot** (`loadPreset()`) now also names the slot and makes the preset its reference, and tells the host. Before, it loaded the patch only, so Reset gave back the preset the file replaced.

**In `libs/interop`** (`anoesis::interop`), knowing nothing about Brutalis, in [presets/preset_actions.hpp](../../libs/interop/anoesis_interop/presets/preset_actions.hpp):
- **`RandomDraws`**: SplitMix64 from a seed (`next()`, `unit()`, `below(n)` by Lemire's multiply), the same numbers on every compiler.
- **`randomizePatch(from, rows, cells, mirrors, draws)`**: each row and cell consumes one draw whether drawn or kept, so a kept row never shifts the others' draws. A drawn row takes one of its legal values, or a value between its guard's ends. A drawn cell takes one of its real entries. Last, each mirror copies one row onto another.
- **The bank's edits**: `pasteSlot()`, `insertSlot()` and `deleteSlot()`, each returning the slots it changed (`SlotRange`). Insert and Delete shift within the slot's sub-bank (`subBankEnd()`), and `insertShift()` and `deleteShift()` shift any per-slot list the same way.
- **`patchDifferences(now, reference, excluding)`**: the rows and cells that differ bit for bit, leaving out those a `LockSet` holds.
- **The panel codec**: a `PanelLayout` (a name, rows and cells). `encodePanel()` writes them as a D7 document under a root the caller names, with a `panel` section naming the panel. `decodePanel()` reads it back through the preset codec's checks onto a patch, refusing it whole if the root, the panel's name, any of its rows or cells, or any value is wrong. `copyPanelValues()` copies a panel's rows and cells from one patch onto another, and `copyRows()` copies pairs of rows.
- **`Clipboard`**, an interface (`put()`, `get()`), and `MemoryClipboard`.
- **`presetName()`**: control characters and bytes that aren't UTF-8 become spaces, then the name is trimmed, cut to 64 characters at a character's start, and trimmed again. Nothing left gives none.

**In `plugin/`**:
- [preset_actions.hpp](../../plugin/source/preset_actions.hpp):
  - **Randomize's balanced scope** (`rowDraws()`, `cellDraws()`, `ampMirrors()`, `randomize()`): the setup rows kept, the link's cell never drawn, the guards, and the sounding oscillators' volumes scaled to total one at full volume; with the link on, part B's amp envelope mirrors part A's. `randomSeed()` derives the instance's generator from its engine seed.
  - **The eight panels** (`Panel`, `panelLayout()`, `panelName()`, under the root `brutalis_panel`), each its rows less the on/off switch.
  - **The twins** (`twins`, `twinPairs()`, `copyTo()`).
- [system_clipboard.hpp](../../plugin/source/system_clipboard.hpp): `SystemClipboard` over `juce::SystemClipboard`, the processor's clipboard unless `Options::clipboard` names another.
- [plugin_processor.hpp](../../plugin/source/plugin_processor.hpp):
  - **The actions:** `clear()`, `randomize()`, `resetPreset()`, `edited()`, `reference()`, `copyToPart()`, `copyTo()`, `copyPreset()`, `pastePreset()`, `insertPreset()`, `deletePreset()`, `copyPanel()`, `pastePanel()`, `initPanel()`, and the rename rule in `renameProgram()`. Each that loads a patch holds the program lock and the switch, then posts one load. Paste, Insert and Delete first collect the kept edits (Insert keeps the playing edit, so it moves with its preset), then update the slots they changed, and tell the host.
  - **Each slot's reference**, none where it is the bank file's preset, so a reference equal to the bank file's is never stored. A shift first gives each slot in the range its own reference, moves them, then drops those equal to the bank file's again. A bank loaded, opened or saved makes every reference the bank file's.
  - **The session's `references`** ([session_layout.hpp](../../plugin/source/session_layout.hpp)): a `brutalis_bank` section holding each slot whose reference isn't the bank file's, written only when there is one. A restore takes each slot the section holds whole and that differs from the bank file's; a slot it refused keeps the bank file's. The session's version stays 2.
- [action_names.txt](../../tests/golden/parameters/action_names.txt), tracked: `brutalis_panel`, `panel`, `name`, the eight panel names, and the session's `references`.

**The tests.**
- [tests/interop/preset_actions_test.cpp](../../tests/interop/preset_actions_test.cpp) (`[actions]`, 8 cases, on stage 1's toy table):
  - the draws from seeds 0 and 1, against SplitMix64's published numbers;
  - Randomize: only legal values, one draw per row whether drawn or kept, a mirror;
  - Paste, Insert and Delete, shifting within the sub-bank, and the per-slot shifts;
  - edited by the rows and menus no lock holds;
  - a panel's text exact, and refused whole (another panel's, by its rows or by its name alone; cut; another root; a preset; empty; oversized; a row missing; a bad value);
  - Copy To by pairs;
  - the clipboard in memory;
  - the name rule.
- [tests/plugin/preset_actions_test.cpp](../../tests/plugin/preset_actions_test.cpp) (`[actions]`, 11 cases and a hidden one, on the processor):
  - Clear over a lock, named "Init", and Reset giving the slot back;
  - Randomize from the instance's seed: the same seed the same patch, another seed another, the setup rows and the link kept, the guards, the balance, the link's equal pair, a locked panel kept;
  - Reset to the bank's preset after edits and a selection away and back, to a preset file or a preset's bytes loaded into the slot, and to every slot's preset after a bank is saved or loaded;
  - edited by the unlocked rows;
  - Copy, Paste, Insert and Delete within the sub-bank, with their references; an edit moving with the slot an Insert moves; a MIDI program change selecting what a slot holds after the edit; text that isn't a preset pasting nothing;
  - the panel menus: each panel's row count, its switch left out, Copy and Paste, another panel's text refused, a locked panel, Init;
  - Copy to Part and Copy To between twins;
  - the rename rule;
  - **the references in the session, saved and restored to the bit**, and both instances' sessions the same byte for byte after a Reset; a session with none restoring the bank file's presets;
  - the names on the tracked list;
  - under `tsan`, Paste, Insert, Delete and Randomize on the message thread while program changes arrive;
  - hidden (`[.system-clipboard]`, run by hand): a preset's text through the real system clipboard, the user's text put back after.
- Stage 1's prototype tests still run, unchanged.
- **Deliberate breaks**, each restored:

  | Broken | Tests that failed |
  |---|---|
  | A kept row consumes no draw | 1: Randomize (library) |
  | Insert and Delete shift across the bank | 2: the bank's edits (library); Copy, Paste, Insert and Delete (plugin) |
  | `patchDifferences()` counts the locked rows | 2: edited (library and plugin) |
  | `edited()` passes no locks | 1: edited (plugin) |
  | A panel's name isn't checked | 1: the panel's text (library), once a test gave two panels the same rows |
  | A name's leading spaces count toward the cap | 1: the name rule (library), once a test had one |
  | Randomize draws only Main Volume | 1: Randomize (plugin) |
  | Part B mirrors part A with the link off, not on | 1: Randomize (plugin) |
  | Clear keeps the name | 1: Clear (plugin) |
  | Paste doesn't make the preset the slot's reference | 1: Copy, Paste, Insert and Delete (plugin) |
  | Insert doesn't shift the references | 2: Copy, Paste, Insert and Delete; the references in the session (plugin) |
  | The session holds no references | 1: the references in the session (plugin) |

## What this pushes on

- **The session (task 2's version 2):** the references that differ from the bank file, as a section beside the changed slots. *Built: `references`, optional on load, so the version stays 2.*
- **Task 5 (the init patch):** Clear and Randomize start from `initPatch()`. When task 5 changes the init patch, the guards' ranges are re-measured (table 1's init row).
- **M1.11 (the GUI):** the preset menu (Copy, Paste, Insert, Delete, Clear, Randomize, Reset), the rename box, the edited mark, the panel ▼ menus and the Copy To menus. Each is a processor call already tested headless.
- **M1.12 (validation):** whether REAPER, Live, Logic, Cubase and Bitwig re-read the program names after Insert and Delete (VST3 reads them only when the index changes); the system clipboard in a sandboxed AU host.

## References

- LennarDigital, *Sylenth1 User Manual*, v2.5, 2015, pp. 12–13 (3.8 Loading, Saving and Editing Presets), p. 20 (4.4 The Master Effects Section).
- LennarDigital, [What's new](https://lennardigital.com/sylenth1/whatsnew.php), read 2026-12-11: v3.031, v3.053, v3.063, v3.066.
- The demo's arpeggiator panel (the project owner's screenshots, 2026-11-23), inventory §9, AR20.
- JUCE 9.0.5: `juce_SystemClipboard.h`, `juce_Windowing_mac.mm`, `juce_Windowing_windows.cpp`, `juce_XWindowSystem_linux.cpp` (`copyTextToClipboard`, `getTextFromClipboard`).
- S. Vigna, *SplitMix64* (public domain): the generator `Draws` uses.
- D. Lemire, "Fast Random Integer Generation in an Interval", *ACM Transactions on Modeling and Computer Simulation* 29(1), 2019: the multiply that maps 32 bits to an index.
- [locking.md](locking.md), [banks.md](banks.md), [program-change.md](program-change.md), [amp-envelope-link.md](amp-envelope-link.md): what this builds on.
