# The init patch and the factory content

M1.10 task 5: what a new instance and Clear play, and the presets Brutalis ships. This page covers:

- **Theory:** what an init patch is for and what it must hold; why a default is a compatibility promise; what factory content is, where it can live, and how a test patch and a factory preset can share one source.
- **The evidence:** what is known of Sylenth1's init patch (V9, V10, E14, F26, X2, X11, CN6, the chorus's Dual), with five tutorials and a course read for this task; and the table's 220 defaults checked against it, row by row.
- **The prototype:** the init patch's candidates, the six representative patches of `tests/render/` turned into presets through the table's own laws, and the factory bank, on task 4's processor.
- **What it measured**, **the recommendations** for the project owner, the decision, **what was built**, and what this pushes on.

**Status:** done. Stage 1 (2026-12-12): the evidence gathered and the candidates measured. Decided (2026-12-12): every recommendation. Stage 2 (2026-12-12): [built](#as-built).

## Theory

### What an init patch is

An **init patch** is the patch a synthesizer starts from: a new instance, a preset menu's Init or Clear, and a slot no preset fills. It has two jobs:

- **A blank page.** It sounds, so a user hears something at the first key. It holds as little as possible, so every sound built from it is built on purpose. One oscillator on a plain waveform, a filter at a neutral setting, an envelope that opens and closes at once, no modulation and no effects is the common shape (Sylenth1's, by every tutorial below).
- **The value every missing thing takes.** Brutalis's preset format loads a row a file doesn't hold at the init patch's value (task 1), and a bank slot a file doesn't hold as the init preset (task 2). A host's "reset" of a parameter sets its default. Randomize starts from it, and its guards are measured against its level (task 4).

In Brutalis the init patch is **the parameter table's defaults** (M1.9 task 2): a row's default is the init patch's value, sent to the engine at construction, and `initPatch()` reads the same defaults with every modulation menu at None and the link off. So the init patch isn't a preset file: it is a column of the table.

### A default is a promise

Changing a default after release changes:
- **what a file missing that row loads.** A preset or bank of format 1 that lacks a row loads it at the init patch's value. If the value moves, the file's sound moves, which the format's invariant forbids ("every format version's files load to the same patch in every later build"). Brutalis writes every row, so only a damaged or hand-made file lacks one, but the tracked corpus pins exactly such files.
- **what a new instance, Clear and a host's reset play**, and so what users remember as "Init".
- **the init bank's slots**, and every saved session that names no bank file (task 2): a session holds only the slots that differ from its bank, so an init bank whose patch moves moves the slots the session didn't hold.

Before release, a default can change freely. Once released, a change of a default needs a format step for the files that lack the row, which is why task 5 settles the defaults now, before M1.12's release builds.

### Factory content

**Factory content** is the presets a synthesizer ships with. Three questions decide how:

- **Where it lives.** In the binary (compiled in as data), installed as files in the user's folder at first run, or built in code at run time. Files the user can see can also be deleted, moved or edited. Data in the binary is always there, can't be changed, and costs the binary its size.
- **How it is selected.** A new instance opens a bank (task 2: the user's default bank, else the factory bank). A session remembers which bank it was on by the bank file's name. A bank no file holds needs a name of its own in the session.
- **Who writes it.** A real factory bank is sound design. Before release, M1.10 ships only examples: the init patch and the six representative patches the CPU baselines already define (M1.8 task 7), all our own (the clean-room rule: no Sylenth1 preset, name or bank is copied).

### One source for a test patch and a factory preset

The six representative patches are defined in code in `tests/render/`, in **the engine's own units** (seconds, gains, enum values), and played by the engine with no JUCE. A factory preset is **host values** in D7's format, played through the parameter table's laws. The two are one source only if one is made from the other:

- **The preset made from the code:** each engine setting turned back into a host value by inverting its row's law. A law that reaches the value to the bit gives the same sound; a value no host value reaches (a detune in semitones that no knob position gives exactly) gives the nearest; a setting no row reaches (master tuning, a global setting) can't be in a preset at all.
- **The code made from the preset:** the render tool would read D7 files. It would need an XML reader and the table's laws, both outside `libs/dsp`, in a tool built to need neither.

## The evidence

### Sylenth1

Read for this task (2026-12-12), each a tutorial that starts from Sylenth1's init patch:

| Source | What it says |
|---|---|
| *Learning Sylenth* (Lynda.com, a video course; its transcript as a search engine shows it) | "Okay, I've initialized a patch and you can see that the default number of voices on our oscillator is one, the others are turned off for right now, and polyphony is set to three." On the chorus: "And I am also going to disable dual mode, which is its default state." |
| MusicRadar, "How to create stacked chords in Sylenth1" (13 Oct 2014) | "Begin by initialising a new instance of the plugin… The initialised synth currently only plays back three sawtooth notes at a time, so increase the Polyphony to maximum (16)." |
| Attack Magazine, "Synth Secrets: Detuned Pad" (2 Apr 2015) | "Create a new sound in Sylenth by selecting Init Preset under Menu." Then "Under Polyphony (top left), increase the number of voices to 10"; "tick the box alongside Chorus", with "Dual Mode: Off" among its settings; "select and tick Distort"; "Click/tick EQ". |
| Attack Magazine, "Synth Secrets: Sylenth Supersaw" (17 Jul 2015) | "select Init Preset… so we have a blank slate". "Oscillator A1 is set to a sawtooth by default". "check the box next to EQ to turn on the EQ section… Keep the Bass and Bassfreq controls as they are, but let's push up the Treble control to three quarters of the way round, and bring down the Treblefrequency to a quarter of the way round". "Now turn on the Reverb and Compr (compressor) effects. On the compressor, bring the attack down all the way to 0.10ms, and on the Reverb bring the Size setting down to half way. The rest of the settings for both of these effects can stay as they are." |
| ModeAudio, "Programming a Pad in Sylenth1" (5 Aug 2016) | "In Osc B1, I've dialled the default sawtooth down by one octave"; "to round out the abrupt level changes of the default settings" (the amp envelope); "I've dialled the frequency down a little from the default". |
| ModeAudio, "Programming a Riser in Sylenth1" (16 Sep 2016) | "The default wave shape is a Saw wave". |
| MusicRadar, "How to master Sylenth1's filters and amplitude envelopes" (26 Nov 2015) | "Each Part - A and B - has its own filter, which by default is fed only the output of the two oscillators in that Part." |
| MusicRadar, "How to create a morphing string sound in Sylenth1" (5 Feb 2015) | "click the Menu button, and select Init Preset. This gives a basic sawtooth-based patch". |

Already in the inventory: V9 (A1 a saw at Volume 10, the others off, LP24 on their own parts), V10 and E14 (velocity reaches nothing in the init patch: three user threads), F26 (every cutoff knob at 5: two users), CN6 (no effect on), the chorus's "Dual's default" (Low, a search summary), X2 and X11 (Mix and the level: unknown).

What they add up to:
- **Polyphony is 3 in the init patch** (IP1). Three sources agree, two of them independent of the course: MusicRadar hears three notes, and Attack Magazine "increases" Polyphony to 10. Brutalis's table has 16.
- **A1 sounds with one voice, the other three are off** (IP2), as V9 assumed.
- **Every effect is off** (IP3, CN6): every tutorial turns its effects on.
- **Every oscillator is a saw** (IP4): A1 by two sources, B1's "default sawtooth" by ModeAudio.
- **Each filter is fed by its own part** (IP5), as V9 assumed.
- **The amp envelope opens and closes at once** (IP6): "abrupt level changes". No value.
- **The chorus is in Dual** (IP7): the course turns Dual off as "its default state"; Attack Magazine lists "Dual Mode: Off" in a setting made from Init. Brutalis's table has Single.
- **The reverb's Size is above half** (IP8): "bring the Size setting down to half way". No value. Brutalis's table has 5.
- **Consistent with the table, no value** (IP9): the compressor's attack above 0.10 ms, the EQ's Treble below three quarters and its frequency above a quarter, Bass and Bassfreq "as they are".
- **v3 names the action "Init Preset"** in its menu (three tutorials); the v2.5 manual calls it Clear (PA1).

Nothing found gives the init patch's Volume, Mix, Main Volume, Warm Drive, envelope times, LFO or mod envelope settings, Bend Range, portamento or the arpeggiator's settings. Those stay hypotheses for the demo (M1.13).

### The plugin as built (task 4)

- **The init patch is the table's defaults** (`initPatch()` in [locking.cpp](../../plugin/source/locking.cpp)), every menu at None, the link off. A new instance starts on it (`EngineOutputs::applyDefaults()`), and Clear loads it named "Init" (task 4).
- **The bank a new instance opens** is the user's `default_bank`, else **the init bank** (every slot the init preset): task 2 left "the factory bank" to this task.
- **A session names its bank by the file's path** (`bank_file`), empty for a bank no file holds, and holds only the slots that differ from that bank (task 2). The session corpus's `programs` session (version 2) names none, and pins the restored bank as the init bank with two changed slots.
- **The six representative patches** are code in [tests/render/bench_patches.cpp](../../tests/render/bench_patches.cpp): engine settings over a fresh `Synth`, its keys and its host automation. The golden renders' 30 cases are code too ([tests/render/cases.cpp](../../tests/render/cases.cpp)).
- **The fresh engine isn't the init patch in four inputs beyond the oscillators' Voices** (found by this task's prototype, below): the arpeggiator's and the delay's Sync are on in a fresh `Synth` (the table's one Sync is off), the phaser's LFO is at the note list's entry 12 (the table's 16), and the delay's times at entry 8 (the table's 9). M1.9 task 2 recorded only the Voices ([parameter-table.md](parameter-table.md)): the arpeggiator and the effects are off in the init patch, so its chord couldn't hear the rest. The benchmark patches, which leave these unset, lean on the fresh engine's values.

## The prototype

[tests/plugin/init_patch_candidates.hpp](../../tests/plugin/init_patch_candidates.hpp), on task 4's processor, unchanged:
- **The row-by-row check** (`defaultChecks()`): the table's 220 rows in 26 groups by ID pattern, each with the default's verdict and its sources. A test requires every row to fall in exactly one group.
- **The init patch's candidates** (`initCandidates()`): **as built** (the table's defaults, V9's hypothesis) and **the evidence** (as built, with Polyphony 3 and the chorus in Dual), each a patch built from `initPatch()` with rows set in their own units.
- **Engine settings back to host values** (`invert()`): each engine setting goes through the row its output reads. A discrete row tries every step; a continuous row is found by bisection on its host value, then the neighbouring floats are searched for one the law turns into the setting to the bit. The filter's response and bypass both read Type and 12/24 dB, so the pair is chosen so that both give what they must. The modulation's destinations and misc sources go to the patch's cells. Each setting ends **exact**, **the nearest** (no host value gives it to the bit), **moved** (a later setting moved a row it shares), or **no row** (master tuning).
- **The representative patches as presets** (`benchAsPreset()`): the fresh engine's context (`freshContext()`: the four inputs above), then the patch's settings, inverted over the init patch as built. One Sync switch feeds the LFOs, the delay and the arpeggiator, and the fresh engine has the LFOs' off and the others on, so the context puts last the one the patch uses: the LFOs' if any route reads an LFO.
- **Two renders compared:** the engine alone, as the CPU baselines set it up (a fresh `Synth`, the settings before `prepare()`, drift 0, 1×, seed 1), against the processor at seed 1 with the preset loaded before its first block and a host at the patch's tempo.
- **The factory bank** (`factoryBank()`, `bankText()`): sub-bank 1 named "Examples" holding the init patch and five of the six, every other slot the init preset, written whole or with only the slots that aren't the init preset.

The six representative patches are `init`, `pad`, `arp-bass`, `effects`, `modulation` and `everything`. The first is the tests' stand-in for the init patch (one saw on A1, Main Volume 1 for 16 keys), so the examples take **the init patch itself** in its place: Init, Pad, Arp Bass, Effects, Modulation and Everything.

**The tests** ([tests/plugin/init_patch_candidates_test.cpp](../../tests/plugin/init_patch_candidates_test.cpp), `[plugin][init-patch]`, 8 cases):
- every row in exactly one group of the check, every group used;
- a new instance's patch is `initPatch()`, and Clear gives it back from another patch;
- the evidence's candidate: Polyphony 3 and the chorus in Dual; a chord of four notes sounds three (the Voices readout), against four as built;
- the init patch's own 227 engine inputs, inverted from a patch with every row moved away, give every input back to the bit;
- settings to rows by hand: a cutoff, a filter response, a destination, master tuning (no row), the delay's Sync turning the one Sync on;
- each example through the preset codec exactly;
- the factory bank, whole and with only its examples, loading the same presets;
- the examples playing the benchmark patches' sound: `init` to the bit, `pad`, `arp-bass` and `effects` within −100 dB, `modulation` within −55 dB, `everything` apart.

The report ([tests/plugin/init_patch_report.cpp](../../tests/plugin/init_patch_report.cpp), hidden, `[init-patch-report]`, relwithdebinfo) prints tables 1 to 5.

## What it measured

### Table 1: the table's defaults, row by row

| Rows | Count | Default (the first row's) | Verdict | Sources |
|---|---|---|---|---|
| `osc.*.wave` | 4 | Saw | confirmed | IP4: A1 a saw (Attack Magazine 2015), B1's "default sawtooth" (ModeAudio 2016) |
| `osc.a1.voices` | 1 | 1 | confirmed | IP2: one voice (*Learning Sylenth*); V9 |
| `osc.a2.voices osc.b1.voices osc.b2.voices` | 3 | 0 | confirmed | IP2: "the others are turned off" (*Learning Sylenth*); V9 |
| `osc.*.volume` | 4 | 10.00 | a hypothesis | V9 (A1 at 10, Attack Magazine), O4, O5 |
| `osc.*.retrig` | 4 | On | ours | on at Phase 0 ([oscillator-phase.md](../oscillators/oscillator-phase.md)); no source |
| `osc.*.octave osc.*.note osc.*.fine osc.*.pan osc.*.detune osc.*.stereo osc.*.phase osc.*.invert` | 32 | 0 | ours | the neutral value; no source says otherwise |
| `filter.*.input` | 2 | A (B) | confirmed | IP5: each fed by its own part "by default" (MusicRadar 2015) |
| `filter.*.type filter.*.slope` | 4 | Lowpass, 24 dB | a hypothesis | V9 |
| `filter.*.cutoff filter_control.cutoff` | 3 | 5.00 | confirmed | F26: 5 (two users); "down a little from the default" (ModeAudio 2016) |
| `filter.*.resonance filter_control.resonance filter_control.keytrack filter.*.drive` | 6 | 0.00 | a hypothesis | F26: 0; no source |
| `filter_control.warm_drive` | 1 | On | a placeholder | V9: the engine's fresh state |
| `amp_env.*.attack amp_env.*.decay amp_env.*.sustain amp_env.*.release` | 8 | 0, 0, 10, 0 | a hypothesis, supported | IP6: "the abrupt level changes of the default settings" (ModeAudio 2016); E1, E4 |
| `mix.*` | 2 | 6.67 (internal 10) | a placeholder | X1, X2 |
| `main.volume` | 1 | 10.00 | a placeholder | X6 |
| `mod.*.*` | 16 | 0.00 | confirmed | every amount 0: velocity reaches nothing until routed (V10, E14) |
| `mod_env.*.* lfo.*.* tempo.sync` | 19 | as the amp envelopes; Sine, Gain 10; Sync off | ours | routed nowhere in the init patch, so unheard; E1–E4, L6, S1 |
| `voice.polyphony` | 1 | 16 | **changed by the evidence** | IP1: 3 (*Learning Sylenth*; MusicRadar 2014; Attack Magazine 2015) |
| `voice.bend_range` | 1 | 2 | a placeholder | K13 |
| `voice.*` (the rest) | 3 | Mono Legato off, Portamento 0, Normal | ours | no source |
| `arp.* arp.*.*` | 56 | Off, Up, Key, 1/16, 50 %, the steps 0, 127, off | ours | M1.6 task 5 (AR20) |
| `fx.*.on` | 7 | Off | confirmed | CN6, IP3: every tutorial turns its effects on from Init (Attack Magazine 2015, twice) |
| `fx.chorus.mode` | 1 | Single | **changed by the evidence** | IP7: Dual ("disable dual mode, which is its default state", *Learning Sylenth*; "Dual Mode: Off" from Init, Attack Magazine 2015) |
| `fx.reverb.size` | 1 | 5.00 | **questioned by the evidence** | IP8: "bring the Size setting down to half way" from Init (Attack Magazine 2015): above 5; no value |
| `fx.comp.attack fx.eq.treble fx.eq.treble_freq` | 3 | 10 ms; 0 dB; the knob's centre | consistent | IP9: from Init, the attack "down … to 0.10ms", the Treble "up" to 3/4, its frequency "down" to 1/4 (Attack Magazine 2015) |
| `fx.chorus.*` (the rest) | 6 | 16 ms, 50 %, 0.22 Hz, 12 %, 50 %, 60 % | ours | Attack Magazine's setting "from the init patch" (2015), a pad's; CH2, CH4 |
| `fx.*.*` (the rest) | 31 | the values M1.7's write-ups used | ours | DS2, PH6, RV2, RV6, DL1, DL2 |

220 rows. 56 carry a placeholder (a law or a default), as M1.9 task 2 left them.

- **Two defaults change by the evidence:** Polyphony and the chorus's mode. Nine groups (73 rows) are confirmed, among them every effect off.
- **One is questioned with no value to change it to:** the reverb's Size.
- **The rest are hypotheses or ours,** each named. None of them is heard in the init patch except the oscillator's Volume, the filter, Warm Drive, the amp envelope, Mix and Main Volume, which X1–X11 and V9 measure on the demo.

### Table 2: the init patch's candidates

At 48 kHz, 1×, drift 0, seed 1; held 1 s, then 0.5 s released.

| Candidate | A2 alone: peak (dBFS) | RMS (dBFS) | C3 E3 G3 C4: peak | RMS | 16 keys: a block of 512 (µs, median) |
|---|---|---|---|---|---|
| as built | −3.4 | −9.8 | 8.1 | −3.0 | 1,074.7 |
| the evidence | −3.4 | −9.8 | 5.5 | −5.3 | 209.5 |

- **One note is the same in both** (the chorus is off): −3.4 dBFS, X11's −3.41.
- **A chord of four plays three under the evidence.** The oldest note is stolen, so a four-note chord is 2.6 dB lower at its peak, and a 16-key chord costs a fifth.
- Task 4's Randomize keeps Polyphony (a setup row), and its init row (C4, −3.9 dBFS) is one note, so neither candidate moves table 1 of [preset-actions.md](preset-actions.md).

### Table 3: the representative patches as presets

Each played with all its keys held 1 s, then 0.5 s released, at 48 kHz, 1×, drift 0, seed 1, at its tempo: the processor with the preset loaded against the engine with the patch.

| Patch | Settings (with the context) | Exact | Nearest | Moved | Samples differing (of 72,000) | Largest difference | Difference (dB re the sound) | Peak, all keys (dBFS) | Peak, first key | Preset (bytes) |
|---|---|---|---|---|---|---|---|---|---|---|
| init | 19 | 18 | 0 | 1 | 0 | 0 | −∞ | −0.5 | −23.3 | 7,539 |
| pad | 47 | 40 | 6 | 1 | 0 | 0 | −∞ | −4.9 | −20.0 | 7,658 |
| arp-bass | 42 | 36 | 5 | 1 | 0 | 0 | −∞ | −7.9 | −8.2 | 7,650 |
| effects | 63 | 57 | 4 | 1 | 71,111 | 1.3 × 10⁻⁶ | −116.3 | −16.4 | −17.9 | 7,597 |
| modulation | 100 | 71 | 27 | 2 | 66,207 | 4.0 × 10⁻⁴ | −62.1 | −7.9 | −20.0 | 7,852 |
| everything | 153 | 121 | 30 | 1 | 71,999 | 0.049 | −0.3 | −23.6 | −29.2 | 7,942 |

What was missed:
- **Moved:** in every patch, one of the context's Syncs. The fresh engine's three Syncs disagree (the LFOs' off, the others on), and Brutalis has one. In each patch but `everything`, the Sync moved is one the patch doesn't use.
- **The nearest:** envelope times (`ampAttack`, `ampDecay`, `ampRelease`, `modAttack`, `modDecay`, `modRelease`), Detune, the 16 route amounts, the chorus's Rate, the EQ's treble frequency, the compressor's attack and release, Main Volume 0.12. Each is a round number in the engine's units (0.3 s, 4.0, 6000 Hz) that no host value gives to the bit: the nearest is one or two floats off (0.300000042 for 0.3, 3.99999976 for 4). `pad` and `arp-bass` miss values whose difference never reaches the output's bits; `modulation`'s 16 amounts reach it at −62 dB.
- **`everything` can't be held by one Sync.** It syncs the delay and routes two LFOs that the fresh engine runs free. Its preset syncs both, so the LFOs read their knobs as note values, and the sound is another (−0.3 dB, the difference as loud as the sound).

Before the context was found, the first measurement had `arp-bass` 2.6 dB apart (the fresh arpeggiator is synced: 1/16 at 128 BPM, not 125 ms) and `effects` 1.3 dB apart (the phaser's LFO and the delay's times).

### Table 4: the golden renders' cases through the table

The same inversion over the 28 golden render cases' settings ([tests/render/cases.cpp](../../tests/render/cases.cpp)), from the init patch as built, without the fresh context.

| | Settings | Exact | No row | Missed |
|---|---|---|---|---|
| **all 28 cases** | 641 | 530 | 1 | 110 |

**One case of 28 is reached whole by the table**: `init`, which sets nothing. Every other case sets at least one value no host value gives to the bit, or two inputs one row feeds. `tuning` sets master tuning, which no preset holds.

### Table 5: the factory bank

| Written | Bytes | Encode (ms, median of 5) | Decode (ms) | Slots held |
|---|---|---|---|---|
| every slot | 4,364,232 | 86.9 | 120.2 | 512 |
| only the slots that aren't the init preset | 52,987 | 1.25 | 1.48 | 6 |

The six presets as files: 46,668 bytes. The Init slot differs from the init preset in its metadata (its author, category and comment), so the bank file holds it too.

- **Written whole, the factory bank is 4.4 MB** (506 copies of the init preset) and takes 120 ms to decode. **Written with only its examples it is 53 KB** and decodes in 1.5 ms. Both load the same 512 presets.

## What the build found

- **The fresh engine isn't the init patch, in more than the Voices.** M1.9 task 2 found that a fresh `Synth` sounds four oscillators. This task found four more inputs where it differs from the table: the arpeggiator's and the delay's Sync, the phaser's LFO entry and the delay's times. The init patch can't hear them because the arpeggiator and the effects are off. The benchmark patches leave them unset, so they play what the fresh engine has. The first measurement of `arp-bass` came out 2.6 dB from the engine because of that, and `effects` 1.3 dB. [parameter-table.md](parameter-table.md)'s table 6 note ("every other default is the engine's own fresh value") is right about what a chord hears and wrong about those inputs. It is corrected there. *Stage 2 found 21 more, the effects' own settings, each heard only with its effect on ([as built](#as-built)).*
- **One Sync row, three engine Syncs.** The fresh engine has the LFOs free and the delay and arpeggiator synced. No preset gives that, so `everything` plays differently as a preset.
- **A round engine value is often not a host value.** `valueAt()` is `min + (max − min) × n`, and for many round values (0.3 s, 4.0, 6000 Hz) no float `n` lands on the value exactly. The nearest is one or two floats off. That is inaudible here (`pad`, `arp-bass`), but it is why no golden case setting such values can become a preset to the bit (table 4).
- **Changing the defaults breaks the M1.9 prototype comparisons.** With Polyphony 3 and the chorus in Dual set in the table (tried, then reverted), 8 of 419 plugin tests fail. Two are this task's own, which pin the as-built defaults. The other six compare the plugin with M1.9's prototype table ([table_candidates.hpp](../../tests/plugin/table_candidates.hpp)), which has its own copy of the defaults: "the table is the prototype's at the decided settings, row for row and law for law", the two "renders as the prototype … to the bit, at any host block", "every row over its range reaches the engine as the prototype's did", and the two block-splitting cases. A changed default has to change in the prototype too. No corpus file breaks: every preset, bank and session in the corpora holds both rows.

## Recommendations

| # | Question | Recommendation | Why | Alternatives | Questions |
|---|---|---|---|---|---|
| 1 | **The defaults** *(a choice for the owner)* | **The table's, with two changed by the evidence: Polyphony 3 and the chorus in Dual.** The reverb's Size stays at 5: the evidence says above half, but gives no value. Every other default stays, with its verdict and source in table 1. The changed defaults go into M1.9's prototype table as well. | Polyphony 3 has three sources, two of them independent (IP1). Dual has two (IP7). Both are heard: a four-note chord plays three notes (table 2), and the chorus plays in Dual when it is switched on. Part 1's goal is parity, and the defaults are still free to change before release. | **As built** (16, Single): every chord sounds, but it isn't Sylenth1's. **Polyphony 3 only**: Dual has the weaker evidence. | IP1, IP7, IP8 |
| 2 | **A new instance and Clear** | **The same patch**, `initPatch()`, as built (the test). | | | |
| 3 | **The effect switches** | **All off**, as built (CN6). | Confirmed (IP3). | | CN6 |
| 4 | **The engine's fresh state** | **Unchanged.** The table's defaults are sent at construction (M1.9 task 2), so the plugin always starts on the init patch. `libs/dsp` doesn't change. | The table owns the init patch. | Making the fresh `Synth` the init patch (copies the defaults into `libs/dsp`). | |
| 5 | **The factory content** | **A bank named "Factory"**, author "Anoesis Audio". Sub-bank 1 is named "Examples" and holds, in slots 1–6, **Init** (the init patch), **Pad**, **Arp Bass**, **Effects**, **Modulation** and **Everything**, each with a category and a one-line comment. Each of the last five is its representative patch inverted through the table (table 3). Every other slot is the init preset. | The project owner's content (2026-12-07). Everything is our own (clean room). | **Everything** left out because it can't be held to its sound (table 3); kept, it is still a fair example of every section on. | |
| 6 | **Where it lives** *(a choice for the owner)* | **In the binary.** A tracked D7 bank file (`plugin/factory/factory.brutalisbank`) holding only the slots that aren't the init preset (53 KB), embedded with `juce_add_binary_data` and decoded once (1.5 ms). `libs/interop` adds a bank encode that takes the slots to write, as `bankSection` does. Decoding already reads a missing slot as the init preset. | It is always there, nobody can change it, and it is the same on every system. 53 KB adds little to the binary, and 4.4 MB with every slot written would add a lot (table 5). | **Installed as files** in the user's banks folder at first run: the user sees them and can delete or edit them, and a plugin writing files on first run is a side effect. **Built in code** at each start (the inversion): 200+ settings per patch, and the code would be the content. | |
| 7 | **The session** *(a choice for the owner)* | **A new entry, `program factory_bank`**: the factory bank's version (1), with `bank_file` empty. A session on the factory bank keeps only the slots that differ from it, as for a file. A later factory bank gets a new version, and the binary keeps every released one so old sessions still restore what they had. | Changed slots and Reset work as for a bank file. The session stays small. The corpus's `programs` session (no file, no entry) still restores over the init bank. | **The examples as changed slots over the init bank**: no new name, but every session carries about 50 KB of examples, and Reset's references carry them again. **No version**: a later factory bank moves the slots of every old session. | |
| 8 | **The bank a new instance opens** | **The user's `default_bank`, else the factory bank**, slot 1 (Init) playing, as task 2 recommended. A new instance still plays the init patch. | Task 2's recommendation 9. | The init bank (as built until now). | |
| 9 | **The test patches** | **Code, as now.** The golden renders' cases and the six representative patches stay in `tests/render/`. The five examples are **generated from them** by the inversion, so there is one source, and the tracked factory file is checked against that output: a test requires it to load to exactly the generated presets and to play each patch within table 3's bounds. Once the factory bank is released, any change to it is a new version (7). | Only 1 of the 28 cases can be reached whole through the table (table 4), and `everything` can't be held by one Sync (table 3). D7 files would move the goldens. The render tool would also need an XML reader and the table, which it was built without. | **D7 files for both**: one format, but every golden render changes and the render tool needs JUCE-side code. | |
| 10 | **The baselines' new `init` row** | **A seventh patch, `init-patch`**, in `tests/render/`: a fresh `Synth` plus the settings that make it the init patch as decided (the three Voices at 0, the Syncs, the phaser's and the delay's entries, and, if chosen, Polyphony 3 and Dual). A plugin test requires every engine input after these settings to equal what `applyDefaults()` sends, to the bit. It is timed with `init`'s 16 keys at 1× and 2×. `init` itself stays unchanged (M1.8 task 7). | "`init` gets a new row, not a changed one." Sixteen keys on the init patch measure what a user's chord costs: 3 voices under Polyphony 3, 210 µs against 1,075 (table 2). | Keys held equal to the polyphony (3). | |
| 11 | **Names** | `factory_bank` (the session's `program` section), on [session_names.txt](../../tests/golden/parameters/session_names.txt). The bank's, the sub-bank's and the presets' names are content, not identifiers. | Permanent, as every session name is. | | |
| 12 | **The code's split** | **`libs/interop`**: the bank encode for chosen slots. **`plugin/`**: the two defaults; the factory file and its binary data; `banks::factoryBank(version)`; the new instance's bank; the session's entry, saved and restored. **`tests/`**: the generator (this prototype's inversion and examples), the `init-patch` bench patch, its baseline rows. | `libs/interop` knows nothing about Brutalis. | | |
| 13 | **The tests stage 2 keeps** | The prototype's cases against the build; the factory file against its generator; a session on the factory bank, saved and restored to the bit, with a changed slot; a session naming a factory version that doesn't exist (restored over the init bank, and reported); the corpora unchanged; pluginval and auval. | The invariants. | | |
| 14 | **The demo** | IP1–IP9 (inventory §11). | Nothing found gives Volume, Mix, Main Volume, Warm Drive, the envelope times, the LFOs, Bend Range, portamento or the arpeggiator. | | |

**Choices for the project owner:**
- 1, the defaults: Polyphony 3 and Dual, Polyphony 3 only, or as built;
- 6, the factory bank: in the binary, installed as files, or built in code;
- 7, the session: a versioned `factory_bank` entry, the examples held as changed slots, or an entry with no version.

## The project owner's decision (2026-12-12)

The project owner chose every recommendation (Decisions log), the three choices included:
- **The defaults (1): Polyphony 3 and the chorus in Dual**, in the table and in M1.9's prototype table. The reverb's Size stays 5. Every other default stays as table 1 gives it.
- **A new instance and Clear (2)** give the same patch; **every effect off (3)**; **the engine's fresh state unchanged (4)**.
- **The factory content (5): a bank "Factory"** by Anoesis Audio, sub-bank 1 "Examples" holding Init, Pad, Arp Bass, Effects, Modulation and Everything in slots 1–6, every other slot the init preset.
- **Where it lives (6): in the binary**, a tracked D7 bank file of its examples only, embedded with `juce_add_binary_data`.
- **The session (7): `program factory_bank`, the factory bank's version (1)**, with `bank_file` empty; every released version kept in the binary.
- The bank a new instance opens (8), the test patches as code (9), the `init-patch` benchmark patch (10), the names (11), the split (12), the tests (13) and the demo (14) as recommended.

## What stage 2 needed

- **`libs/interop`**, knowing nothing about Brutalis: **a bank encode for chosen slots** (the slots not chosen read back as the init preset), tested on the toy table.
- **`plugin/`**:
  - **the two defaults**, Polyphony 3 and Dual, and the same two in the M1.9 prototype table;
  - **the factory bank**: `plugin/factory/factory.brutalisbank`, embedded as binary data; `banks::factoryBank(version)`, decoded once, `nullptr` for a version the binary doesn't hold;
  - **a new instance** opening `default_bank`, else the factory bank, slot 1 playing;
  - **the session**: `program factory_bank` written when the bank is the factory's; on restore, the factory bank of that version as the base, else (an unknown version) the init bank, reported; `factory_bank` on [session_names.txt](../../tests/golden/parameters/session_names.txt).
- **Tests**, each run first against an inert stub: the generator (this prototype's examples) against the tracked file, preset for preset, and its sound against each patch's; the processor's new instance on the factory bank playing the init patch; a session on the factory bank with a changed slot, saved and restored to the bit; an unknown version; the corpora unchanged; the `init-patch` benchmark patch's engine inputs equal to `applyDefaults()`'s, and its baseline rows.

## As built

Stage 2 (2026-12-12) built the decision. Each test ran first against an inert stub and failed:
- **the library's:** the one new case, 512 of its 525 assertions (the stub wrote every slot whatever the mask).
- **the plugin's:** all 9 new cases, 18 assertions, most stopping at a `REQUIRE`. The stubs: `banks::factoryBank()` null, `factoryBankVersion()` 0, the defaults as before, no `init-patch` patch.

Then the real code went in, and ten deliberate breaks each failed at least one test, each built alone:
- **`factoryBank()` decoding the file at every call:** 1 init-patch case.
- **`factoryBank()` serving any version:** 2 init-patch cases.
- **a new instance on the init bank:** 4 init-patch cases, 2 bank, 1 state.
- **the session's names without `factory_bank`:** 3 init-patch cases, 1 bank, 1 state.
- **a restore ignoring `factory_bank`:** 2 init-patch cases, 1 bank.
- **`loadBank()` keeping the factory version:** 2 init-patch cases.
- **`saveBank()` keeping the factory version:** 1 init-patch case.
- **an unknown version not reported:** 1 init-patch case.
- **`init-patch` without its chorus mix:** 1 init-patch case.
- **a session without `factory_bank` restored onto the factory bank:** 1 state case (the session corpus).

No break went uncaught, so no test was added for one. A first run of the breaks restored each file with a time older than its build, so Ninja kept the break compiled in and later breaks ran over earlier ones; each restore now marks its file as changed ([how-to](../how-to/interop.md)).

**What the build found.**
- **The engine as constructed differs from the table's init patch in 21 more inputs, the effects' own settings.** Stage 1 compared them over a chord with every effect off, where none of these is heard, and found four. The `init-patch` test also renders with every effect on, and failed at 0.7 dB. Finding the differences one output at a time found eight: five mixes and the compressor's threshold, ratio and attack. Matching those made thirteen more audible (the distortion's amount, the phaser's spread, feedback and LFO gain, the chorus's delay, depth, rate, feedback and width, the reverb's damp, the delay's two times and feedback). A third pass found none. No benchmark patch hears them: each patch that turns an effect on sets all of that effect's settings (`everyEffect`). So the examples are unchanged, and stage 1's `freshContext()` stays complete for the benchmark patches; its comment says so. [parameter-table.md](parameter-table.md)'s table 6 note and V9 in the inventory now say so too.
- **The init patch is louder than full scale with a chord.** At its own Main Volume, three notes peak at +4.3 dBFS with `init`'s 16 keys and +5.4 with C3 E3 G3 C4 (table 2's 5.5 through the processor). The benchmark patches' "without clipping" test now takes a per-patch allowance: `init-patch` under +6 dBFS, the others under full scale as before. Sylenth1's Main Volume default is unknown (inventory §11, "what nothing says").
- **A restore keeps its own seed while another instance holds the session's** ([session-state.md](session-state.md)). A save, restore and save in one test differed in the engine's seed alone. The saving instance now goes out of scope first, as a reopened project's would.
- **JUCE's generated header for the embedded file failed clang-tidy**, which checks every header under `plugin/`, the build folder's included. `.clang-tidy` now leaves out `JuceLibraryCode/`, where JUCE writes its generated headers.

**What changed from the plan.**
- **The file is `plugin/factory/factory_1.brutalisbank`**, its version in its name, not `factory.brutalisbank`: each released version keeps its own file in the binary.
- **`init-patch` sets 28 inputs over `init`'s voices**, not recommendation 10's six: the voicing, the Syncs and the delay's note entries, and 21 effect settings. The values no host value gives exactly (the chorus's rate, the delay's times, the compressor's threshold, ratio and attack) are written as the floats the table's laws give, in hex.
- **The `as built` candidate of stage 1** now sets Polyphony 16 and Single explicitly, so it stays the stage-1 table; the evidence's candidate is the init patch.

**In `libs/interop`**, knowing nothing about Brutalis: `encodeBank(bank, preset, b, only = {})` ([preset_bank.hpp](../../libs/interop/anoesis_interop/presets/preset_bank.hpp)), writing only the slots `only` marks, as `bankSection()` already could. A slot not written reads back as the init preset; an empty mask, or one marking every slot, writes the whole bank as before.

**In `plugin/`**:
- [parameter_table.hpp](../../plugin/source/parameter_table.hpp): `voice.polyphony` defaults to 3 and `fx.chorus.mode` to Dual (1). M1.9's prototype table ([table_candidates.hpp](../../tests/plugin/table_candidates.hpp)) has the same two.
- [plugin/factory/factory_1.brutalisbank](../../plugin/factory/factory_1.brutalisbank), tracked: the factory bank with only its six examples written (52,987 bytes). `.gitattributes` keeps its bytes. `juce_add_binary_data` embeds it as `brutalis_factory_data`, which `brutalis_plugin_common` links ([plugin/CMakeLists.txt](../../plugin/CMakeLists.txt)).
- [bank_layout.hpp](../../plugin/source/bank_layout.hpp): `banks::factoryVersion` (1) and `banks::factoryBank(version)`: the bank decoded once on first use and shared, `nullptr` for a version this build doesn't hold.
- [plugin_processor.hpp](../../plugin/source/plugin_processor.hpp):
  - **a new instance** opens `default_bank` if it is set and read, else the factory bank. Its first slot is the init patch the instance already holds, so nothing is posted. A missing or refused default is reported, as before.
  - **`factoryBankVersion()`**: the factory bank's version while the bank is the factory bank's, else 0. `loadBank()` and `saveBank()` set it to 0: the bank is then a file's.
  - **the session**: `program factory_bank`, the version, written only when it isn't 0 (with `bank_file` empty). A restore with no file and a version takes that factory bank as the base under the session's slots. A version this build doesn't hold gives the init bank, reported as "unknown factory bank", and the version is kept, so the session saves it again. A session with neither (the corpus's `programs`) is on the init bank, as before; the version stays 2.
- [session_layout.hpp](../../plugin/source/session_layout.hpp): `session::factoryBankName`, on the tracked [session_names.txt](../../tests/golden/parameters/session_names.txt).

**In `tests/`**:
- [bench_patches.cpp](../../tests/render/bench_patches.cpp): the seventh patch, `init-patch`, with `init`'s 16 keys, after `everything`, so the other patches keep their indices.
- [init_patch_candidates.cpp](../../tests/plugin/init_patch_candidates.cpp): the fresh context gains Polyphony 16 and Single (the engine's, now the table's no longer), and `bankText()` uses the library's encode.

**The tests.**
- [tests/interop/preset_bank_test.cpp](../../tests/interop/preset_bank_test.cpp), "written with only the slots it marks, the rest read back as the init preset": three slots of a random bank, under a fiftieth of the whole bank's size, every other slot the init preset, the bank's metadata kept; a mask of every slot equal to no mask.
- [tests/plugin/init_patch_test.cpp](../../tests/plugin/init_patch_test.cpp) (`[init-patch]`, 9 cases):
  - the defaults (Polyphony 3, Dual, the reverb's Size 5, every effect off), and a new instance playing three notes of four;
  - the factory bank's contents: its name, author, sub-bank names, the six examples' metadata, Init the init patch, every other slot the init preset, decoded once, no version 0 or 2;
  - **the tracked file against the generator**: the file decodes with no refusal and no unknown name, holds only the six, equals the embedded bank, and each example's rows are within 10⁻⁶ of the generator's (exact on macOS; a compiler's contraction may move a law's last bits). `ANOESIS_UPDATE_GOLDEN=1` writes the file; once released, a change is a new version;
  - each example plays its patch's sound: Init the `init-patch` patch to the bit, Pad, Arp Bass and Effects within −100 dB, Modulation −55 dB, Everything apart (table 3);
  - **`init-patch` against every input the table sends** (227), rendered as is, with every effect on and with the arpeggiator on: not a sample differs;
  - a new instance on the factory bank, its session naming version 1 and holding no slot; a missing default bank giving the factory bank, reported;
  - a session on the factory bank with an edited slot, restored into an instance on another bank's file, saved again to the bit;
  - a session naming version 99: its slots over the init bank, "unknown factory bank", the version kept;
  - a bank file loaded, and the factory bank saved as a file: the version 0, the session naming none.
- [tests/render/bench_patches_test.cpp](../../tests/render/bench_patches_test.cpp): `init-patch` in the order; three notes and three voices sounding of 16 keys, under its allowance.
- Changed: two checks in [bank_test.cpp](../../tests/plugin/bank_test.cpp) (a new instance's bank is "Factory"); the stage-1 test of the evidence's candidate (it is the init patch now).

### The baselines' new rows

`tools/bench.sh "[engine-patches]"`, three runs, each row's median ([baselines.md](../performance/baselines.md) has each run):

| Patch | 1×, 16 keys held | 2×, 16 keys held | 2×, none held | 2×, per sounding note |
|---|---:|---:|---:|---:|
| `init-patch` | 215 µs (2.0%) | **420 µs (3.9%)** | 17 µs | 134 µs |
| `init`, for comparison | 1,066 µs (10.0%) | 2,024 µs (19.0%) | 17 µs | 125 µs |

The init patch costs a fifth of `init`'s 16 notes: Polyphony 3 plays the last three keys. A sounding note costs about what one of `init`'s does, the voice being the same saw. [engine-baselines.md](../performance/engine-baselines.md#the-baselines-as-built) has the row; `init` is unchanged.

## What this pushes on

- **M1.11 (the GUI):** a new instance's bank menu shows "Factory" with no file; Save Bank writes it as a file, which then is the bank's. The bank list (`bankFiles()`) doesn't list the factory bank: the UI offers it on its own.
- **Before release (Distribution):** the project owner's sound-designed factory bank is a new version's file (`factory_2.brutalisbank`) and a new `factoryVersion`; version 1's file stays in the binary for the sessions that name it, and `factoryBank()` serves each version.
- **M1.13 (the demo):** IP1–IP9 and the defaults nothing gives (inventory §11): Volume, Mix, Main Volume, Warm Drive, the envelope times, the LFOs, Bend Range, portamento, the arpeggiator. A changed default changes the init patch, Clear and the factory file's Init slot (a new version once released).
- **Phase 3:** `init-patch` at 2× is a row Phase 3 keeps no slower.

## References

- LennarDigital, *Sylenth1 User Manual*, v2.5, 2015, p. 13 (Clear); Polyphony and the chorus as the inventory gives them (§7, §10).
- *Learning Sylenth*, Lynda.com (a video course; read through a search engine's transcript, 2026-12-12).
- MusicRadar: "How to create stacked chords in Sylenth1" (13 Oct 2014); "How to create a morphing string sound in Sylenth1" (5 Feb 2015); "How to master Sylenth1's filters and amplitude envelopes" (26 Nov 2015).
- Attack Magazine, "Synth Secrets": "Detuned Pad" (2 Apr 2015); "Sylenth Supersaw" (17 Jul 2015).
- ModeAudio: "Programming a Pad in Sylenth1" (5 Aug 2016); "Programming a Riser in Sylenth1" (16 Sep 2016).
- JUCE 9.0.5: `juce_add_binary_data` (`extras/Build/CMake/JUCEUtils.cmake`).
- [parameter-table.md](parameter-table.md), [banks.md](banks.md), [preset-actions.md](preset-actions.md), [engine-baselines.md](../performance/engine-baselines.md), [golden-renders.md](../dsp/golden-renders.md): what this builds on.
