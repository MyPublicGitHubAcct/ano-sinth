# The parameter table

M1.9 task 2: Brutalis's full list of host parameters, what each one does to the engine, the text a host shows for it, and where it starts. This page covers:

- **Theory:** what a table has to settle beyond task 1's binding: rows against engine inputs, laws, synced knobs, menus as host values, text, and defaults.
- **The evidence:** the decisions already taken in M1.1–M1.8, the inventory's questions, and a third-party preset template and converter that give every control's range and every menu's stored values.
- **The prototype:** the whole table on task 1's layer, with three axes, in `tests/plugin/`.
- **What it measured**, the **recommendations** for the project owner (three of them choices), the decision, **what was built**, and what this pushes on.

**Status:** done (2026-12-06). Stage 1 was decided by the project owner ([the decision](#the-decision)), every recommendation, and stage 2 built it ([as built](#as-built)).

## Theory

### Rows and outputs

Task 1 built a binding that delivers each host parameter's value in its own range (the knob's units). The table then has to turn those values into the engine's inputs: one `EngineEvent` per (`engine::Param`, index), in library units. The two lists are not the same shape:

- **One knob can feed several inputs.** The global Sync switch drives three engine inputs (the LFOs', the delay's and the arpeggiator's). A synced knob with one host parameter feeds both its free input (Hz, ms) and its synced input (a note-value index).
- **One input can need several knobs.** Detune's semitones depend on the oscillator's Voices (the unison spread's g(N), [oscillator-unison.md](../dsp/oscillator-unison.md)). A filter's response depends on both Type and Slope, and the type "Bypass" sets the engine's separate bypass input.
- **Some inputs are not host parameters at all:** Solo and Part select (interface state), master tuning (a global setting), the modulation menus (preset state, decided in M1.5 task 5).

So the table has two lists:

```
rows    (host parameters: ID, name, kind, range, steps, default, text)
outputs (engine inputs: Param, index, law(a, b), the one or two rows it reads)
```

An output is recomputed when a row it reads changes, and sent only if its value changed. The same change can then never reach the engine twice, and a change that a law maps to the same value (Voices 4 → 5 with Detune at 0) sends nothing.

**Coverage** is the table's main invariant. Every (`Param`, index) the engine has is reached by exactly one output or is listed as excluded, with a reason. That can be checked at compile time: the table is built by a `constexpr` function, and a `static_assert` counts each input's outputs. It also counts each row's readers, so a row that reaches nothing fails too. A new `Param` in `libs/dsp` then fails the plugin's build until the table says what it is.

### A row's range

A row's range is whatever makes the binding's snapping and the host's display honest:

- **If the panel's value is linear in the host value** (0–10 knobs, −10 to +10, 0–100%, −30 to 0 dB, steps, menus), the row uses the panel's range. The binding then delivers the panel's value, and two-decimal text is the LCD's.
- **If it isn't** (times, frequencies, the compressor's ratio), the row is 0–1, and both the engine value and the text go through the law. A row in seconds with a 0–25 range would make the binding's linear snapping and the host's linear display wrong.

### Synced controls

Sylenth1 has one global Sync switch (S2). The LFO Rates, the delay's two times and the arpeggiator's Time each show Hz or ms with Sync off and a note value with it on. Two shapes are possible for the host:

- **One knob:** one host parameter, read through the free law or as a list entry depending on Sync. Toggling Sync keeps the knob's position and changes what it means (S14's hypothesis). That is one row per control, as the panel has one knob.
- **Two rows:** a free row and a synced row per control. Toggling Sync switches which one sounds, and each keeps its own value. Five more host parameters, and automation recorded on the row that isn't sounding does nothing.

With one knob, the free law decides where each note value falls: the same host value read with Sync off and with Sync on at 120 BPM are either close (the laws are aligned) or not.

### Menus as host values

A host stores and automates 0–1. A menu of n entries needs two things:

- **The mapping** from host value to entry. *Rounded:* entry k at k/(n−1), a host value picking the nearest (JUCE's `AudioParameterChoice`, the binding's snapping). *Bands:* floor(v·n), each entry a band of 1/n (HP2's hypothesis, VST2's usual reading).
- **The capacity.** If n is the menu's real length, appending an entry in Phase 2 moves every entry's host value (k/(n−1) becomes k/n), and recorded automation then picks other entries. A fixed capacity (16, say) keeps every host value where it was, at the cost of "dead travel": host values past the last real entry, which play and show the last entry.

The menus Phase 2 extends are the oscillator's waveform, the LFO's, the filter's type, the arpeggiator's mode and the distortion's type (M1.6 task 5 and M1.7 task 1 already asked for a fixed capacity on the last two). The modulation menus are preset state stored by key, so they need no host value.

### Text

A host shows `getText(v)` and may parse text back (`getValueForText`). Two things matter: that it reads like the LCD, and that the round trip host value → text → host value lands close to where it started. A law-shaped row shown with two decimals loses resolution where its law is steep: 0.01 Hz to 0.02 Hz is a large step of the host value.

### Defaults

A row's default is what a fresh instance holds, what Init (M1.10) restores, and what a host's "reset" sets. It also sets the engine at construction, so the first block sounds like the init patch, not like the engine's own fresh state.

## The evidence

### What was already decided

Most laws are already decided in the write-ups of M1.1–M1.7 and are only gathered here. The table calls a `libs/dsp` law where one exists (`eqBassHzFor()`, `compressorRatioFor()`, `compressorAttackSecondsFor()`, `delayLowCutHzFor()`, `reverbDecaySecondsFor()`, `lfoRateHz()`, the filter's `FilterControlLaw`, …) and holds the rest. The hand-offs listed under task 2 in [PLAN.md](../../PLAN.md) are each one row or a group of rows; every one is in the prototype.

### The third-party template and converter

The inventory already uses a third-party template of the v2.x preset ([FXPSylenth1Preset.bt](https://github.com/perivar/AudioVSTToolbox/blob/master/PresetConverter/Assorted/FXPSylenth1Preset.bt), §6, §9). Its sibling, a converter in the same repository ([Sylenth1Preset.cs](https://github.com/perivar/AudioVSTToolbox/blob/master/PresetConverter/Sylenth1Preset.cs)), gives each field's display range and a few fitted display laws. **Clean-room note:** as before, we take only what a user sees: ranges, labels and the menus' order. Our IDs, enum values and format stay our own (D7).

What they add for this task (inventory [§17](../reference/sylenth1-features.md#17-the-parameter-layer-m19)):

- **Every menu is stored as k/(n−1)**, entry k of n: the oscillator's waveform at sevenths (Sine 0, Saw 1/7, Triangle 2/7, Pulse 3/7, HPulse 4/7, QPulse 5/7, TriSaw 6/7, Noise 1), the filter type at thirds (Bypass, Lowpass, Bandpass, Highpass), the arpeggiator's mode at ninths, the distortion's type at quarters, Voices at eighths, the velocity modes at quarters, the misc sources at elevenths. These give each menu's order (W9, and each already settled by the demo for the others) and are the rounded mapping's values. They don't settle HP2: bands decode the same stored values to the same entries, and only a host value *between* entries tells the two apart.
- **The LFO waveform has 11 entries, at tenths**: Sine, Saw, Ramp, Triangle, Pulse, HPulse, QPulse, TriSaw, Lorenz, SmpHold, Random. The template's "Ramp2" is 0.2 with its bytes swapped (a duplicate of Ramp, whose own value is garbled), so the 11th entry is **Random** (L1). Whether Random is stepped or smoothed is still for the demo; our 11th, smoothed random, keeps its place.
- **The destinations are stored at 32nds**, not 27ths: entry k at k/32, the last (Distortion Amount) at 27/32. Sylenth1 itself appears to have left room in that menu, the only one stored that way.
- **The LFO's free rate** (the converter's fit): f = 0.0417·e^(8.4352·x), 0.0417 Hz to 192 Hz. Those ends are exactly the synced list's ends at 120 BPM: 8/1D is 24 s (0.0417 Hz), 1/256T is 5.21 ms (192 Hz). So in Sylenth1 one knob position may mean about the same rate with Sync off as on at 120 BPM (L6, S14). The fit is a third party's, and the range is wider than L6's 0.1–100 Hz placeholder. The converter shows Hz when the LFO's **Free** is on, as the manual says: a free LFO "will not … sync to the host tempo" (L8).
- **Bend Range** 1–24 (K13 decided 0–24).
- **Ranges that confirm the hand-offs:** the chorus 1–40 ms and 0.01–27.5 Hz, the compressor 0.1–300 ms, 1–500 ms and −30 to 0 dB, the delay's cuts 3.23 Hz–26.5 kHz and 21.12 kHz down to 82.5 Hz, Pan and the LFO Offset −10 to +10, Arp Gate 0–100, Octave 1–4, Wrap 0–16.

## The prototype

[table_candidates.hpp](../../tests/plugin/table_candidates.hpp) builds the whole table in a `constexpr` function, `makeTable(Settings)`, for each setting of three axes; the expected recommendation is each default:

| Axis | Candidates |
|---|---|
| Synced knobs | **oneKnob**: one row per synced control, read through the free law or as a list entry by Sync. **twoRows**: a free row and a synced row each. |
| Menus | **rounded**: entry k at k/(n−1), the nearest. **bands**: floor(v·n). |
| Capacity of the five extensible menus | **sixteen**: 16 entries, the spare ones playing and showing the last real one. **exact**: the menu's length. **thirtyTwo**. |

In it:

- **220 rows** (225 with two rows per synced control): 115 continuous, 48 stepped, 38 toggles, 19 choices. **227 outputs.** **262 engine inputs**, 35 of them excluded: Solo and Part select (interface state, M1.4 task 5), master tuning (a global setting), the misc sources and the 16 destinations (menus stored by key; the other sources fixed by `slotOwners`). A `static_assert` checks that every input is an output exactly once or excluded.
- **IDs** dotted by section, in task 1's alphabet: `osc.a1.wave`, `filter.a.cutoff`, `filter_control.warm_drive`, `amp_env.a.attack`, `mix.a`, `main.volume`, `mod_env.1.attack`, `tempo.sync`, `lfo.1.rate`, `mod.lfo_1.amount_1`, `voice.bend_range`, `arp.step_01.transpose`, `fx.delay.time_l`, `fx.comp.ratio`, …
- **Laws** `float(*)(float a, float b) noexcept`, reading one or two rows. Each row whose law or default is still a hypothesis names the inventory question it waits on (56 rows; table 1).
- **Text and parsing** (`toText()`, `fromText()`): two decimals and the unit for rows linear in the host value; four significant digits for a law's Hz, ms or ratio; note labels ("1/4D") for synced rows with Sync on; the menu's labels; On and Off; "-" at 0 for Wrap and a step's Velocity. Parsing is case-insensitive; a law's text is inverted by bisection.
- **The persisted keys** of the menus stored by key ([menu_keys.hpp](../../plugin/source/menu_keys.hpp), moved to `plugin/` in stage 2): the destinations', sources' and velocity modes' keys, labels and groups, each tied to its enum by `static_assert`s (one row per value, in order; keys unique and in `a-z0-9._`); the arpeggiator's modes' and the distortion's types' keys read from `libs/dsp`'s registries.
- **A processor** ([table_processor.hpp](../../tests/plugin/table_processor.hpp)): task 1's plugin processor with the table bound by `anoesis::interop::ParameterBinding`. Each block, each changed row marks the outputs that read it (a compressed list per row); each marked output, in table order, is recomputed and sent at offset 0 if it changed; then the MIDI. The engine is set to every output's default at construction.
- **A reference** (`renderReference()`): the `Synth` alone, every output recomputed from every row at each block's start, in table order, and sent if changed.

The tests ([table_candidates_test.cpp](../../tests/plugin/table_candidates_test.cpp), [menu_keys_test.cpp](../../tests/plugin/menu_keys_test.cpp), `[table]`) and a hidden report that prints the tables below ([table_report.cpp](../../tests/plugin/table_report.cpp)):

```sh
cmake --build --preset relwithdebinfo --target brutalis_plugin_tests
build/relwithdebinfo/tests/plugin/brutalis_plugin_tests_artefacts/RelWithDebInfo/brutalis_plugin_tests "[table-report]"
```

## What it measured

Apple M-series, macOS, Apple Clang, `relwithdebinfo`; medians of 15 runs.

### Correctness (the tests)

18 tests pass, in debug and under ASan/UBSan:

- coverage in four settings, and the check failing on a missing output, a doubled one and a row no output reads;
- every ID valid and unique, every name unique; every default inside its range and on its steps;
- every law equal to its definition (or the library's function) at host values 0, 0.3, 0.77 and 1;
- every menu reaching every enum value it names; the stored k/(n−1) values decoding to entry k under both mappings; rounded equal to the binding's snapping;
- capacity 16 keeping every entry's host value when an entry is appended, and exact moving them;
- the text round trip of every row at 201 host values, within table 3's bounds;
- an output sent only when its value changes: Main Volume moved to 10 (its default) sends nothing, to 5 sends one event; Voices 4 sends one (Detune's g(N) moves), Detune 5 one; Voices 8 two; Sync three (LFO, delay, arpeggiator), not the free outputs; Slope one; Type to Highpass one; Type to Bypass two (the response and the bypass);
- the processor equal to the reference to the bit at host blocks 1, 37 and 4096, over four settings, with every row moved to 0, 1, a random value and its default under the busy script's notes;
- no allocation in `processBlock()` with every row changed in one block (more than 150 events);
- the menus' keys equal M1.5's model's, the registries' keys valid and unique, a lookup by key finding each entry and by label none.

### Table 1: the table's size

| Group | Rows | Continuous | Stepped | Toggles | Choices | Outputs |
|---|---|---|---|---|---|---|
| Oscillators | 48 | 24 | 12 | 8 | 4 | 48 |
| Filters | 16 | 9 | 0 | 1 | 6 | 16 |
| Envelopes | 8 | 8 | 0 | 0 | 0 | 8 |
| Mixer | 3 | 3 | 0 | 0 | 0 | 3 |
| Modulation | 35 | 30 | 0 | 3 | 2 | 39 |
| Voicing | 5 | 1 | 2 | 1 | 1 | 5 |
| Arpeggiator | 56 | 3 | 34 | 17 | 2 | 57 |
| Effects | 49 | 37 | 0 | 8 | 4 | 51 |
| **All** | **220** | 115 | 48 | 38 | 19 | **227** |

262 engine inputs: 227 outputs, 35 excluded. 56 rows name a placeholder: E1 and E4 (the envelopes), K9 (Portamento), O3, O6 and O13 (the oscillators' Octave, Pan and Detune), F8 (Drive), X1, X2 and X6 (Mix and Main Volume), L6 and S1 (the LFO Rate), S1 and S4 (the arpeggiator's Time), AR15, DL1 and DL2 (the delay's times), CH2 and CH4 (the chorus), DS2, RV2 and RV6, PH6, K13 (Bend Range's default) and V9 (Warm Drive's default). With two rows per synced control: 225 rows.

### Table 2: each law at five host values

| Row | Library units | 0 | 0.25 | 0.5 | 0.75 | 1 | Waits on |
|---|---|---|---|---|---|---|---|
| osc.a1.volume | gain | 0 | 0.25 | 0.5 | 0.75 | 1 | O4, O5 |
| osc.a1.pan | −1..1 | −1 | −0.5 | 0 | 0.5 | 1 | O6 |
| osc.a1.detune | st, 2 voices | 0 | 0.2076 | 0.8305 | 1.869 | 3.322 | O13 |
| osc.a1.detune | st, 8 voices | 0 | 0.1375 | 0.55 | 1.238 | 2.2 | O13 |
| amp_env.a.attack | s | 0 | 0.04021 | 1.003 | 6.58 | 25 | E1 |
| filter.a.drive | dB | 0 | 6 | 12 | 18 | 24 | F8 |
| mix.a | internal | 0 | 3.75 | 7.5 | 11.25 | 15 | X1, X2 |
| main.volume | gain | 0 | 0.25 | 0.5 | 0.75 | 1 | X6 |
| voice.portamento | s | 0 | 0.04021 | 1.003 | 6.58 | 25 | K9 |
| lfo.1.rate | Hz (Sync off) | 0.1 | 0.5623 | 3.162 | 17.78 | 100 | L6, S1 |
| fx.delay.time_l | ms (Sync off) | 1 | 5.623 | 31.62 | 177.8 | 1000 | DL1, DL2 |
| arp.time | ms (Sync off) | 2000 | 707.1 | 250 | 88.39 | 31.25 | S1, S4 |
| fx.chorus.rate | Hz | 0.01 | 0.07242 | 0.5244 | 3.798 | 27.5 | CH4 |
| fx.comp.ratio | R | 1 | 1.329 | 1.98 | 3.883 | 100 | decided |
| fx.comp.attack | ms | 0.1 | 0.7401 | 5.477 | 40.54 | 300 | decided |
| fx.eq.bass_freq | Hz | 13.75 | 38.89 | 110 | 311.1 | 880 | decided |

The arpeggiator's free law is new: 2000 ms · 64^−x, the synced list's 1/1 to 1/64 at 120 BPM, so its ends are the synced ends. Its shortest step, 31.25 ms, is 1,378 samples at 44.1 kHz, far above the router's bound of 22 (M1.6 task 5).

### Table 3: the text, and what reads back

| Row | 0 | 0.5 | 1 |
|---|---|---|---|
| osc.a1.wave | Sine | Noise | Noise |
| osc.a1.octave | -3 | 0 | +3 |
| osc.a1.fine | -1.00 | 0.00 | 1.00 |
| osc.a1.phase | 0.00 deg | 180.00 deg | 360.00 deg |
| filter.a.type | Bypass | Highpass | Highpass |
| lfo.1.rate | 0.1000 Hz (8/1D) | 3.162 Hz (1/2T) | 100.0 Hz (1/64T) |
| arp.time | 2000 ms (1/1) | 250.0 ms (1/8) | 31.25 ms (1/64) |
| arp.wrap | - | 8 | 16 |
| fx.delay.time_l | 1.000 ms (1/64) | 31.62 ms (1/16D) | 1000 ms (1/2) |
| fx.chorus.rate | 0.01000 Hz | 0.5244 Hz | 27.50 Hz |
| fx.comp.ratio | 1.000:1 | 1.980:1 | 100.0:1 |

A synced row's text with Sync on is in brackets. The waveform and the filter type are shown at capacity 16, so host value 0.5 is past their last real entry.

The round trip host value → text → host value, worst over 2,001 host values, for the rows whose text is a law's:

| Row | Two decimals: worst error | Four significant digits |
|---|---|---|
| fx.chorus.rate | **0.0510** | 0.000059 |
| lfo.1.rate | 0.0070 | 0.000067 |
| fx.comp.attack | 0.0060 | 0.000062 |
| fx.comp.ratio | 0.0050 | 0.000500 |
| fx.comp.release | 0.0008 | 0.000078 |
| fx.delay.time_l | 0.0007 | 0.000067 |
| arp.time | 0.0000 | 0.000117 |
| fx.eq.bass_freq, treble_freq, delay cuts | ≤ 0.0001 | ≤ 0.000115 |

Two decimals of a law's Hz lose up to 5.1% of the chorus Rate's travel (0.01 and 0.015 Hz both print "0.01"). Every row linear in the host value round-trips within 0.0025 of its range with two decimals (Fine, −1.00 to 1.00); steps, toggles and menus exactly.

### Table 4: reading a menu's host value

| Entries | Rounded and bands disagree (share of the host range) | Rounded against JUCE's `AudioParameterChoice` (host values out of 100,001) |
|---|---|---|
| 2 | 0.0% | 1 |
| 3 | 16.7% | 1 |
| 4 | 16.7% | 0 |
| 5 | 20.0% | 2 |
| 8 | 21.4% | 0 |
| 11 | 22.7% | 5 |
| 16 | 23.3% | 2 |
| 32 | 24.2% | 0 |

Rounded and bands decode every stored value k/(n−1) alike; between entries they disagree on about a fifth of the range. Rounded matches JUCE's own choice parameter except at exact ties (k + ½)/(n−1), where float rounding differs.

### Table 5: the menus Phase 2 extends

| Menu | Entries | Dead travel: exact | 16 | 32 | Entries moved when one is appended: exact | 16 |
|---|---|---|---|---|---|---|
| Oscillator waveform | 8 | 0% | 53% | 77% | 7 of 8 | 0 |
| LFO waveform | 11 | 0% | 33% | 68% | 10 of 11 | 0 |
| Filter type | 4 | 0% | 80% | 90% | 3 of 4 | 0 |
| Arpeggiator mode | 10 | 0% | 40% | 71% | 9 of 10 | 0 |
| Distortion type | 5 | 0% | 73% | 87% | 4 of 5 | 0 |

Dead travel is host values past the last real entry: in a host's generic slider, the filter type's four entries sit in its first fifth. Our own UI shows the menu's entries, not the slider.

### Table 6: the defaults against the engine's fresh state

A C major chord at velocity 100 held for 0.5 s, 48 kHz.

| Defaults applied | Peak (dBFS) | RMS (dBFS) | Against the fresh `Synth` |
|---|---|---|---|
| none (the fresh `Synth`) | 16.22 | 7.72 | — |
| Oscillators | 5.05 | −3.77 | −2.6 dB |
| every other group, each alone | 16.22 | 7.72 | identical |
| every group | 5.05 | −3.77 | −2.6 dB |

Rows whose default alone changes the chord: `osc.a2.voices`, `osc.b1.voices` and `osc.b2.voices` (0: off), −12.4 dB each. The fresh `Synth` sounds all four oscillators, the init patch (V9) only A1. Every other default is the engine's own fresh value as a chord hears it. *M1.10 task 5 ([init-patch.md](init-patch.md#what-the-build-found)) found four more inputs where the fresh `Synth` differs, none heard by the init patch: the arpeggiator's and the delay's Sync (on in the engine, the table's one Sync off), the phaser's LFO entry (12, the table's 16) and the delay's times (8, the table's 9). Its stage 2 found 21 more, the effects' own settings, each heard only with its effect on ([as built](init-patch.md#as-built)), and changed two defaults: Polyphony 3 (was 16) and the chorus in Dual (was Single).* Warm Drive's default is on (the engine's fresh state, a placeholder for V9): set off, it alone makes the chord 22.3 dB quieter.

### Table 7: what the table costs

A block of 512 at 48 kHz, no notes (the engine idle), the processor's `processBlock()`:

| Rows changed before the block | Events sent | µs a block | Over nothing changed |
|---|---|---|---|
| 0 | 0 | 5.34 | — |
| 1 | 1 | 5.47 | 0.1 µs |
| 16 | 16 | 15.74 | 10.4 µs |
| 220 | 222 | 339.63 | 334 µs |

The `Synth` alone given every output as an event each block: 335.8 µs; with none, 120.4 µs. So of the 334 µs that 220 changed rows add, the table (marking, recomputing, comparing) is about 4 µs and the rest is the engine's handling of 222 events (filters, ramps, the effects' recomputed coefficients). Construction: 0.15 ms and 1,035 allocations for 220 parameters.

### Table 8: one knob per synced control, read both ways

At 120 BPM:

| Control | Host value | Sync off | Sync on |
|---|---|---|---|
| lfo.1.rate | 0 / 0.5 / 1 | 0.1 / 3.162 / 100 Hz | 8/1D / 1/2T / 1/64T (0.042 / 1.5 / 48 Hz) |
| fx.delay.time_l | 0 / 0.5 / 1 | 1 / 31.62 / 1000 ms | 1/64 / 1/16D / 1/2 (31.25 / 187.5 / 1000 ms) |
| arp.time | 0 / 0.5 / 1 | 2000 / 250 / 31.25 ms | 1/1 / 1/8 / 1/64 (2000 / 250 / 31.25 ms) |

The arpeggiator's two readings agree by construction. The LFO's placeholder (L6) and the delay's (DL2) don't: toggling Sync on a delay at 1 ms jumps to 31 ms; an LFO at 100 Hz to 48 Hz.

### What the build found

- **The fresh `Synth` isn't the init patch.** Every oscillator sounds at construction. The table sends every default at construction, so the plugin starts on the init patch; the engine's own defaults don't need to change.
- **A row's text can depend on other rows.** A synced knob's text reads Sync, and an LFO's also its Free switch (a free LFO ignores Sync, as the engine already does). The prototype reads only Sync; libs/interop's text hook must be able to read other rows.
- **`libs/dsp` needs nothing new.** Every law the table needs is either already there or a function of the table's own.

## Recommendations

| # | Question | Recommendation | Why | Alternatives |
|---|---|---|---|---|
| 1 | **The table's shape** | **Rows and outputs**, as prototyped: each output a (`Param`, index) with a law reading one or two rows, sent only when its value changes (bitwise); each changed row marks its outputs. **Coverage checked by `static_assert`**: every engine input an output exactly once or excluded with a reason. | Detune, the filter's response and bypass, and Sync each need an input built from two rows or a row feeding several inputs. The check makes a new `Param` fail the build until the table places it. | One row per input, the engine combining (moves Detune's g(N) and the filter's Type × Slope into `libs/dsp`). |
| 2 | **A row's range** | **The panel's range when linear in the host value; else 0–1** with text and engine value through the law. | Keeps the binding's snapping and the host's display linear where they are and honest where they aren't. | Every row 0–1. |
| 3 | **Synced knobs** *(choice for the owner)* | **One knob per synced control** (the LFO Rates, Delay L and R, Arp Time): 220 rows. Toggling Sync keeps the position and changes its meaning (S14's hypothesis). | One host parameter per panel knob, as Sylenth1 has; recorded automation follows the knob the user turned. | **Two rows** (225): each keeps its own value across a toggle, but automation on the silent row does nothing, and a host lists five knobs the panel doesn't have. |
| 4 | **The free laws of synced knobs** *(choice for the owner)* | **Keep L6's 0.1–100 Hz and DL2's 1–1000 ms as placeholders**, and make the arpeggiator's free law **2000 ms·64^−x**, the synced list's ends at 120 BPM. | The LFO and delay placeholders are decided and wait for the demo; the arpeggiator had none. | **Align the LFO and the delay too:** the LFO 0.0417·e^(8.4352x), 0.042–192 Hz (the converter's fit, the synced list's ends at 120 BPM: one knob position about one rate either way), the delay 31.25–1000 ms. Changes two decided placeholders on a third party's fit. |
| 5 | **The menus' order and mapping** | **Sylenth1's order** (the template's stored values; W9 and L1 answered: the 11th LFO entry is Random) and **the rounded mapping**: entry k at k/(n−1). | Rounded is what JUCE's choice parameter and our binding already do, and the stored values are k/(n−1). HP2 stays for the demo: bands disagree on about a fifth of the range, between entries only. | Bands (HP2's hypothesis). |
| 6 | **Capacity of the extensible menus** *(choice for the owner)* | **16** for the oscillator's and the LFO's waveforms, the filter's type, the arpeggiator's mode and the distortion's type, the spare entries playing and showing the last real one. | Recorded automation never moves when Phase 2 appends an entry (as M1.6 task 5 and M1.7 task 1 asked for two of them). Costs dead travel in a host's slider: 33–80%. | **Exact** (no dead travel; appending moves n−1 entries' host values and breaks automation); **32** (68–90% dead travel). |
| 7 | **Text** | **The LCD's text**: two decimals and the unit for linear rows; **four significant digits** for a law's Hz, ms or ratio; note labels with Sync on (Sync off, or Free on, for an LFO: Hz); menu labels; On/Off; "-" at 0 for Wrap and a step's Velocity. Parsing case-insensitive, a law's text inverted by bisection. **`ParameterSpec` gains text and parse hooks** that may read other rows' values. | Two decimals lose up to 5.1% of a law row's travel; four digits keep every round trip within 0.0005. Synced text needs Sync and Free. | Two decimals everywhere (the binding's present text). |
| 8 | **What is a host parameter** | **Every row automatable**; excluded, with reasons in the table: Solo and Part select (interface state), master tuning (global), the misc sources and destinations (preset state by key; the other sources fixed). | As decided in M1.4 and M1.5; Sylenth1 automates every control (§17). | — |
| 9 | **The defaults** | **The init patch's values per row**, from the evidence where there is some (V9: A1 a saw at 10, the others' Voices 0, the filters LP24 on their own parts), else the engine's fresh value; each hypothesis named. **Sent to the engine at construction**; M1.10's Init reads the same defaults. | The fresh `Synth` sounds four oscillators (table 6); the table, not `libs/dsp`, owns the init patch. | Change the engine's fresh state to the init patch (duplicates the defaults in `libs/dsp`). |
| 10 | **The menus' keys** | **In the plugin's table**, as prototyped: the destinations', sources' and velocity modes' key, label and group, tied to the enums by `static_assert`s; the arpeggiator's modes and the distortion's types keyed by `libs/dsp`'s registries. The keys join task 1's tracked list. | M1.5 task 2's requirement; `libs/interop` stays generic. | — |

Every row's law, text, range and default as prototyped is in [table_candidates.hpp](../../tests/plugin/table_candidates.hpp); stage 2 moved it into `plugin/` with the decided settings ([as built](#as-built)).

## The decision

The project owner chose every recommendation on 2026-12-06 (Decisions log):
- **The table's shape (row 1): rows and outputs**, each output a (`Param`, index) with a law reading one or two rows, sent only when its value changes; coverage checked by `static_assert`.
- **A row's range (row 2): the panel's range when linear in the host value**, else 0–1 with text and engine value through the law.
- **Synced knobs (row 3, a choice): one knob per synced control**, 220 rows. Toggling Sync keeps the position and changes its meaning.
- **The free laws (row 4, a choice): L6's 0.1–100 Hz and DL2's 1–1000 ms stay placeholders**, waiting for the demo; **the arpeggiator's free Time is 2000 ms·64^−x**.
- **The menus (row 5): Sylenth1's order, entry k at k/(n−1).** HP2 stays open for the demo.
- **Capacity (row 6, a choice): 16** for the oscillator's and the LFO's waveforms, the filter's type, the arpeggiator's mode and the distortion's type; the spare entries play and show the last real one.
- **Text (row 7): the LCD's text, four significant digits for a law's Hz, ms or ratio**; `ParameterSpec` gains text and parse hooks that may read other rows.
- **Host parameters (row 8): every row automatable**; the five excluded `Param`s (35 inputs) named with their reasons.
- **Defaults (row 9): the init patch's, sent to the engine at construction**; M1.10's Init reads the same.
- **The menus' keys (row 10): in the plugin's table**, tied to the enums, on the tracked list.

## As built

Stage 2 (2026-12-06) wrote the tests first. The plugin is checked against the stage-1 prototype at the decided settings (one knob per synced control, the rounded mapping, a capacity of 16): it matches row for row and law for law, and renders the same audio to the bit.

**In `libs/interop`** ([parameter_spec.hpp](../../libs/interop/anoesis_interop/parameters/parameter_spec.hpp)), still knowing nothing about Brutalis:
- `ParameterSpec` gains `text` and `parse`: a row's own text for its value and its own parsing back, each given a `RowValues`, every row's current value. A row without them keeps its kind's text. Text that `parse` can't read leaves the parameter's value as it is.
- `ParameterBinding` is that `RowValues`: `rowValue(row)` reads the row's atomic, on any thread.

**In `plugin/`**:
- [parameter_laws.hpp](../../plugin/source/parameter_laws.hpp): the menus' labels in Sylenth1's order; `extensibleMenuSteps` (16); the note lists of the synced controls; and every law, each calling the library's own law where one exists.
- [parameter_table.hpp](../../plugin/source/parameter_table.hpp): `Row` and `Output`; the exclusions with their reasons; a `constexpr` `makeTable()` building 220 rows and 227 outputs; and `coverageErrors()` with its `static_assert`. `parameterTable()` builds the table once. `parameterSpecs()` gives the binding its rows, each with text and parse functions that read the Sync row and, for an LFO's Rate, its Free row.
- [parameter_text.hpp](../../plugin/source/parameter_text.hpp): `toText()` and `fromText()`. Numbers are read whatever the host's locale. `showsNote()` is true with Sync on and, for an LFO's Rate, Free off, as the engine reads them.
- [engine_outputs.hpp](../../plugin/source/engine_outputs.hpp): `EngineOutputs`, the table on the audio thread. A received row marks the outputs that read it. `send()` computes each marked output in the table's order and passes it on only when its value changed. `applyDefaults()` sends the init patch, and the modulation slots' fixed sources, to the engine at construction. The engine starts at each default exactly, as the prototype does. A host reading a row it has never set gets the default through its normalised value, which for five rows (Mix A and B, the chorus's Mix, the delay's Feedback, the compressor's Threshold) is one ULP away; the engine only sees that value once the host sets the row.
- [menu_keys.hpp](../../plugin/source/menu_keys.hpp): the destinations', sources' and velocity modes' keys, labels and groups, tied to the enums by `static_assert`s.
- [plugin_processor.hpp](../../plugin/source/plugin_processor.hpp): the binding's changed rows go to `EngineOutputs`, and its events go to the feed at offset 0. The feed holds at least one event more than the table has outputs, so a block's parameter events always fit in its first piece. `receivedValue()`, `sentOutput()` and `parameterEvents()` are for tests.

**The tracked lists.** [ids.txt](../../tests/golden/parameters/ids.txt) gains 212 IDs, one per new row, in the table's order. [menu_keys.txt](../../tests/golden/parameters/menu_keys.txt) holds every persisted menu key: the 28 destinations, the 12 sources, the 5 velocity modes, and the registries' 10 arpeggiator modes and 5 distortion types. Both are edited by hand, never regenerated.

**The tests.**
- [parameter_table_test.cpp](../../tests/plugin/parameter_table_test.cpp) (`[plugin][table]`):
  - the table is the prototype's, row for row, with each law bit-identical over each row's range;
  - coverage, and the check catching a missing, a doubled and an unread input;
  - the IDs' form, unique IDs and names, legal defaults;
  - the five extensible menus at 16 steps, a spare entry playing and showing the last;
  - every row's text reading back with Sync off and on;
  - `showsNote()` with Sync and Free;
  - the text a host sees through `getText()` and `getValueForText()`;
  - the engine starting at the init patch;
  - an output sent only when its value changes;
  - the plugin rendering as the prototype's processor, to the bit, at host blocks 1/37/4096.
- [plugin_engine_test.cpp](../../tests/plugin/plugin_engine_test.cpp): task 1's tests, now against the table's prototype processor, plus a block's parameter events fitting in its first piece. The sweep and the threading test check every row's received value and every output's law. The sweep ([render_script.cpp](../../tests/plugin/render_script.cpp)) now spaces its changes so all 220 rows fit inside the render: at task 1's one change every 97 samples it reached only the first 20, and the test checks that its last change is rendered.
- [menu_keys_test.cpp](../../tests/plugin/menu_keys_test.cpp) (`[plugin][menu-keys]`): the keys M1.5's, the labels the table's, and every key in the tracked list.
- [parameter_binding_test.cpp](../../tests/interop/parameter_binding_test.cpp): a row's own text and parsing, reading another row.
- The stage-1 prototype stays in `tests/plugin/` as the reference, with the report `"[table-report]"`.

## What this pushes on

- **`libs/interop`:** `ParameterSpec` gains a text function and a parse function, each given access to other rows' values (recommendation 7). The binding is otherwise unchanged.
- **The tracked lists:** `tests/golden/parameters/ids.txt` has gained 212 IDs, and `menu_keys.txt` sits beside it.
- **M1.10:** Init restores the table's defaults; the modulation menus are stored by key.
- **M1.11:** the UI shows menus' real entries, never the spare ones; it reads text from the same functions.
- **The demo's protocol:** HP2 (bands or rounded) and S14 (what toggling Sync does) decide recommendations 3–5; L6 and DL2 their laws; V9 the init patch.

## References

- PLAN.md, M1.9 task 2: the hand-offs it absorbs.
- [parameters.md](parameters.md): task 1's binding and processor.
- P. I. Nerseth, [FXPSylenth1Preset.bt](https://github.com/perivar/AudioVSTToolbox/blob/master/PresetConverter/Assorted/FXPSylenth1Preset.bt) and [Sylenth1Preset.cs](https://github.com/perivar/AudioVSTToolbox/blob/master/PresetConverter/Sylenth1Preset.cs): ranges, menus' stored values, fitted display laws.
- JUCE 9.0.5: `juce_AudioParameterChoice.cpp` (the rounded mapping), `juce_NormalisableRange.h` (snapping).
- Inventory [§17](../reference/sylenth1-features.md#17-the-parameter-layer-m19), HP2, L1, L6, S1, S14, W9, K13, V9.
