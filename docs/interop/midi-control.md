# MIDI control: the default CC map, MIDI learn and forget

M1.9 task 5: how a MIDI controller's knobs and faders move the synth's knobs. This page covers:

- **Theory:** what a control change is and what 7 bits can say about a knob; the centre problem of a bipolar knob; steps and menus from a CC; jumping or picking up a knob that is somewhere else; learn and forget; and what the host may hear of a knob a CC moved.
- **The evidence:** Sylenth1's default map (manual pp. 31–32, all 80 entries), its learn and forget, its `MidiLearn.dat` and the `<MIDI>` switches of its `Settings.xml`, the changelog's MIDI lines through v3.077 (November 2026); what JUCE 9.0.5's wrappers do with CCs and with a parameter set on the audio thread; what the plugin as built does with a CC (nothing, unless the engine reads it).
- **The prototype:** a front end before task 4's plugin, unchanged, that turns each CC its map knows into the knob's host point at the CC's sample, with every candidate as a setting: three continuous laws, two step laws, two menu laws, three default maps, two learn rules, three takeovers, five ways for the host to learn of a move.
- **What it measured**, what the build found, **the recommendations** for the project owner (four of them choices), **the project owner's decision** (every recommendation), and **as built**: the map, the laws and pickup in `libs/interop`, the default map and the wiring in the plugin, and what the tests and the deliberate breaks pinned down.

**Status:** stage 1 done (2026-12-07). The project owner chose every recommendation the same day ([the decision](#the-project-owners-decision-2026-12-07)). Stage 2 built it the same day, so task 5 is done ([as built](#as-built)).

## Theory

### A control change

A MIDI 1.0 control change (CC) is three bytes: a status byte with the channel (1–16), a controller number (0–127) and a value (0–127). Some numbers have meanings the MIDI specification gives: 0 and 32 select a bank (MSB and LSB); 1 is the mod wheel; 6, 38 and 96–101 carry RPN and NRPN data; 7 is channel volume, 10 pan, 11 expression; 64 the sustain pedal; 91 and 93 the reverb and chorus sends (General MIDI); 120–127 are the channel mode messages (All Sound Off, Reset All Controllers, All Notes Off, Omni, Mono, Poly). The rest are free for a device to use.

Numbers 0–31 may pair with 32–63 as most- and least-significant bytes, 14 bits in all (CC 1 with CC 33 for the wheel). Few controllers send the pair, and a receiver that takes only the first gets the same 7 bits.

A plugin host has already parsed the bytes and timed each message to a sample of the block. A CC that moves a knob is then the same kind of thing as a host's automation point: a value for one control, at one sample.

### What 7 bits can say about a knob

A knob has a range, a law, and perhaps steps. A CC has 128 values. The **law** from CC to knob decides which knob values a controller can reach.

- **Linear:** v/127 of the range. Both ends are reached (0 and 127). A bipolar knob (−10 to +10, Pan, an amount) has its zero at 63.5, so no CC reaches it: 63 is just below, 64 just above. A user centring a modulation amount from a fader meets exactly this (inventory M30).
- **Centred:** 0–64 onto the lower half, 64–127 onto the upper (MIDI 2.0's up-scaling of a 7-bit value works the same way: 64 is exactly the centre). The halves' slopes differ by 1.6% (64 values against 63), which nobody hears. Applied to a knob that isn't bipolar it puts a kink at 64 for no reason.
- **Steps** (Octave, a step count) and **menus** (a waveform): the CC's 128 values are divided among the steps. *Nearest* (the continuous law, then the nearest step) gives the two end steps half-width bands; *equal bins* (step ⌊v·n/128⌋) gives every step the same width. A menu with room for Phase 2's entries (16 host steps, 4–11 real ones; [parameter-table.md](parameter-table.md)) can be divided over its host steps, as the host's own value is, or over the entries it has. Over host steps, the CC values past the last entry play and show the last entry ("dead travel").
- **A switch:** on at 64 and above, the MIDI convention (the pedal's too).

### A knob somewhere else: jump or pick up

When a CC arrives for a knob that isn't where the controller is (the preset set it, the host automated it, the user dragged it), the knob can **jump** to the controller's value at once, or wait to **pick it up** ("soft takeover"): ignore the CC until the controller reaches the knob, then follow. Jumping is simple and always does what the controller says, at the price of a step in the sound. Picking up has no step, at the price of a controller that seems dead until it crosses the knob.

"Reaches" needs care. A controller moves in steps of 1/127, and a law may never give the knob's value exactly (Pan's 0 under the linear law; any default off the CC's grid). A pickup that waits for an equal value can wait forever. A pickup that waits for the controller to **cross** the knob (the last CC on one side, this one on the other or on it), or to come within half a step, always takes over.

### Learn and forget

MIDI learn binds a CC to a control by example: the user arms a control, moves a controller, and the first CC that arrives becomes the control's. Forget removes the binding. The design questions:

- **What can be learned:** every control, or some; and whether a learn may take a CC the synth already reads for something else (the wheel, the pedal). If it may, the CC does both.
- **One to one or many:** whether a CC may drive several controls, and a control be driven by several CCs. One to one means a learn takes the CC from its old control, and the control's old CC is freed.
- **The channel:** a binding for the CC on any channel (omni), or on the channel it was learned on.
- **Where the map lives:** per user (every project, every instance), per project, or per preset; read at start or shared live by running instances.
- **The defaults:** a map a new user starts with, which learn and forget then edit, or a fixed map with learned bindings on top.
- **Targets that aren't knobs:** the bend wheel, the program and the bank (Sylenth1 learns all three since v3.063 and v3.072).

### What the host hears

A plugin may tell the host that a parameter changed (`setValueNotifyingHost()` in JUCE; VST3's `performEdit()`, AU's parameter listener notification). The host then updates its own display and, if it is recording automation, records the change. A knob moved by a CC raises three questions:

- **Whether** to tell the host at all. If it isn't told, its display and its idea of the value are stale until it reads the state. If it is, a host recording automation records the knob, and the MIDI track still has the CC: on playback both drive the knob.
- **From which thread.** JUCE's notification takes a lock (`AudioProcessorParameter::listenerLock`) and calls the wrapper's listener in the caller's thread. On the audio thread, that breaks the real-time rules. The VST3 wrapper then queues the value and hands it to the host as an output parameter change **at offset 0 of the block**. The AU wrapper calls `AUEventListenerNotify()` in that thread.
- **How**, from the message thread: by setting the value again (`setValueNotifyingHost(value read)`), which can overwrite a newer value the audio thread wrote between the read and the set; or by a notification alone (`sendValueChangedMessageToListeners()`), which changes nothing.

## The evidence

### Sylenth1

| What | Source |
|---|---|
| "Most knobs on Sylenth1 can be controlled by MIDI Control Changes (CC). Each knob has a default CC parameter, listed in the appendix. You can also very easily assign CCs to knobs by clicking them with the right mousebutton. A menu will pop up where you can Learn or Forget a MIDI controller." "Click Midi Learn and turn a knob on your MIDI controller. The knob will instantly be linked to the controller. Sylenth1 will store the CC parameters it learned permanently, so they will still be active after you close and restart your host." "Click Midi Forget to undo the learned value and release the controller." | Manual v2.5, pp. 10–11 |
| **The default map:** 80 entries (table below), CC 1–127. Three are MIDI's own (Modwheel 1, Hold Pedal 64, All Notes Off 123); 77 are knobs. 124, 125 and 127, which MIDI reserves for mode messages, are the compressor's Threshold, Attack and Release. No modulation amount, menu or Mod Envelope knob (M1.5 task 5). | Manual pp. 31–32 |
| **The default map and learned CCs are one map, in `MidiLearn.dat`.** Deleting the file "the next time you load Sylenth1, it will setup the default MIDI mapping" (a user, 2017). The developer's empty `MidiLearn.dat` clears "all midi mappings… so Sylenth1 will not respond to any CC or NRPN values. It will only respond to ProgramChanges, pitchbend and modwheel" (2019). A user's controller found its two knobs "automatically assigned to the global cutoff and resonance controls" (CC 74 and 71, the default map's Filter Ctrl). | KVR [t=479436](https://www.kvraudio.com/forum/viewtopic.php?t=479436): aumordia, [p=6711400](https://www.kvraudio.com/forum/viewtopic.php?p=6711400) (2017); Lennard, [p=7370162](https://www.kvraudio.com/forum/viewtopic.php?p=7370162) (2019) |
| **Every control is learnable** ("Every knob/control on Sylenth1 can be automated either through host automation or midi automation… just right-click the knob and select 'Midi Learn'"), including by CC and NRPN ("direct midi (CC/(N)RPN) automation"). v2.0: "Rebuilt MIDI learn functionality for ALL controls including support for RPN and NRPN messages." | Lennard, KVR [p=7826542](https://www.kvraudio.com/forum/viewtopic.php?p=7826542) (2020); [oldnews3.php](https://www.lennardigital.com/home/oldnews3.php) (2008) |
| **A learned knob jumps.** A user (v2.01): "when assigning a midi-cc to a knob, it reverts to the controller's value immediately". The developer, 2008: "MIDI learn value pickup will be available in the upcoming update." It appears in the changelog 18 years later: v3.077 (25 Nov 2026), "Added MIDI learn value pickup option." | KVR [t=227515](https://www.kvraudio.com/forum/viewtopic.php?t=227515); [changelog](https://lennardigital.com/sylenth1/whatsnew.php) |
| **The switches.** `Settings.xml` has `<MIDI controlchanges="0" programchanges="0" pitchbend="1" autoswitchonlearn="0"/>` in the developer's instructions to stop unwanted MIDI changes: CCs, program changes and the bend each switch off; `autoswitchonlearn` is v3.050's "midi learn autoswitch control option", which no source explains. The troubleshooting page: "Sylenth1 responds to MIDI Program Change and Bank Select messages… Change the 'programchanges' value in the MIDI section to '0'". | Lennard, KVR [p=9210569](https://www.kvraudio.com/forum/viewtopic.php?p=9210569) (2026); LennarDigital, [troubleshooting](https://lennardigital.com/support/osx/trouble.php) |
| **The changelog's MIDI lines.** v3.000: "Added MIDI-Learn menu via right mouse-button on each control." v3.008: "Ctrl-click on parameters for MidiLearn added." "MidiLearn not saving parameters bug fixed." v3.050: "Added midi learn autoswitch control option." v3.063: "Added Midi learn for bank- and program selection." v3.064: "Midi bank select bug fixed." v3.072: "Added MidiLearn for PitchBend." v3.073: "Fixes pitch wheel midi link bug." v3.075: "Fixes automation deactivation issue in Ableton." v3.077: "Added MIDI learn value pickup option." "Added MIDI bankselect (CC0) option." | [Official changelog](https://lennardigital.com/sylenth1/whatsnew.php), v3.000 (2015) to v3.077 (25 Nov 2026) |
| **The preset is learnable too:** right-click the preset name on the LCD and choose Midi Learn; CC 0 selects the sub-bank. | KVR [t=621425](https://www.kvraudio.com/forum/viewtopic.php?t=621425) (a user, 2025) |
| **The bipolar law:** a user mapping a CC to a modulation amount found 63 just below 0 and 64 just above. | KVR (inventory M30) |
| **General MIDI files:** a user found a sequenced file's CCs driving Sylenth1, which maps a knob to nearly every CC rather than following General MIDI. | Cakewalk forum (a user; low confidence) |

Nothing found on: the channel a learned or default CC listens on; whether learning a CC that is another knob's default takes it from that knob; whether a CC's move reaches the host's automation; CC 33 (M20's hypothesis: ignored); what `autoswitchonlearn` switches.

**The default map,** manual pp. 31–32, with our row for each knob:

| CC | Manual | Row | CC | Manual | Row |
|---|---|---|---|---|---|
| 1 | Modwheel | *the engine's* | 77 | AmpEnv A Decay | `amp_env.a.decay` |
| 5 | Portamento | `voice.portamento` | 78 | AmpEnv A Sustain | `amp_env.a.sustain` |
| 7 | Main Volume | `main.volume` | 79 | AmpEnv A Release | `amp_env.a.release` |
| 8 | Mix A | `mix.a` | 80–83 | AmpEnv B A, D, S, R | `amp_env.b.*` |
| 9 | Mix B | `mix.b` | 84 | LFO 1 Rate | `lfo.1.rate` |
| 10–14 | Osc A1 Volume, Phase, Detune, Stereo, Pan | `osc.a1.*` | 85 | LFO 1 Gain | `lfo.1.gain` |
| 15–19 | Osc A2 (the same five) | `osc.a2.*` | 86 | LFO 1 Offset | `lfo.1.offset` |
| 20–24 | Osc B1 | `osc.b1.*` | 87–89 | LFO 2 Rate, Gain, Offset | `lfo.2.*` |
| 25–29 | Osc B2 | `osc.b2.*` | 91 | Reverb Dry/Wet | `fx.reverb.mix` |
| 64 | Hold Pedal | *the engine's* | 92 | Delay Dry/Wet | `fx.delay.mix` |
| 65 | Chorus Delay | `fx.chorus.delay` | 93 | Distortion Amount | `fx.distortion.amount` |
| 66 | Chorus Dry/Wet | `fx.chorus.mix` | 94 | Distortion Dry/Wet | `fx.distortion.mix` |
| 67 | Filter A Drive | `filter.a.drive` | 95 | Phaser Dry/Wet | `fx.phaser.mix` |
| 68 | Filter B Drive | `filter.b.drive` | 96 | Phaser CenterFreq | `fx.phaser.center` |
| 69 | Filter A Resonance | `filter.a.resonance` | 97 | Phaser Spread | `fx.phaser.spread` |
| 70 | Filter B Resonance | `filter.b.resonance` | 102–105 | Reverb Predelay, Damp, Size, Width | `fx.reverb.predelay`, `.damp`, `.size`, `.width` |
| 71 | Filter Ctrl Resonance | `filter_control.resonance` | 106–113 | Delay Time Left, Time Right, LowCut, HighCut, Smear, Spread, Feedback, Width | `fx.delay.time_l`, `.time_r`, `.low_cut`, `.high_cut`, `.smear`, `.spread`, `.feedback`, `.width` |
| 72 | Filter A Cutoff | `filter.a.cutoff` | 114–118 | Phaser LR Offset, Width, LFO Rate, LFO Gain, Feedback | `fx.phaser.offset`, `.width`, `.lfo_rate`, `.lfo_gain`, `.feedback` |
| 73 | Filter B Cutoff | `filter.b.cutoff` | 119 | EQ Bass | `fx.eq.bass` |
| 74 | Filter Ctrl Cutoff | `filter_control.cutoff` | 123 | All Notes Off | *the engine's* |
| 75 | Filter Ctrl Keytrack | `filter_control.keytrack` | 124, 125, 127 | Comp Threshold, Attack, Release | `fx.comp.threshold`, `.attack`, `.release` |
| 76 | AmpEnv A Attack | `amp_env.a.attack` | | | |

Every one of the 77 knobs is a row already (tested: `MIDI candidates: the manual's map names a row for every knob`).

### JUCE 9.0.5

- **CCs keep their samples and channels** in VST3, AU and AUv3. On VST3 the host delivers CCs as hidden parameters (`JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS`, 16 × 130 of them), and the wrapper turns every point of their queues into a MIDI message at its offset (`juce_audio_plugin_client_VST3.cpp`, `processParameterChanges`). Its `IMidiMapping::getMidiControllerAssignment()` answers every CC with one of those hidden parameters, so a host never maps a CC to a real parameter itself.
- **A parameter set on the audio thread** with `setValueNotifyingHost()`: `AudioProcessorParameter::sendValueChangedMessageToListeners()` takes `listenerLock` and calls the processor's listeners in that thread. The VST3 wrapper's `paramChanged()` sees it isn't the message thread, caches the value (`CachedParamValues`), and at the end of `process()` writes every cached value to `outputParameterChanges` **at offset 0**. On the message thread it calls `performEdit()` at once. The AU wrapper calls `AUEventListenerNotify()` in whatever thread it is called on.
- **Gestures** (`beginChangeGesture()`) reach the VST3 host only from the message thread; a `performEdit()` outside a gesture is sent anyway.

### The plugin as built

The processor hands every MIDI message to the engine at its sample (task 1). The engine reads CC 1 (the wheel), 64 (the pedal), 120, 121 and 123 (M1.8 task 2) and ignores every other CC. No knob moves from a CC. The per-user settings file (task 4) holds numbers only; the MIDI learn map was given a home there by task 4's decision ("later the MIDI learn map").

## The prototype

`tests/plugin/midi_candidates.hpp/.cpp`: **a front end in front of task 4's plugin, unchanged.** Before each block it reads the block's MIDI. A CC its map gives to a row becomes that row's host point at the CC's sample through `PluginProcessor::hostPoint()`, the path task 3's shims feed, so the engine takes it at its sample exactly as it takes the host's automation. The row's parameter is then set to the block's last value, as a host sets a parameter before the block. The processor renders the block with the MIDI as it came. A CC learned to the bend is replaced by a pitch-bend message at its sample. Every candidate is a setting:

| Axis | Candidates |
|---|---|
| Continuous law | **linear** (v/127); **centred for bipolar rows** (64 the row's zero, linear for others); **centred for every row** |
| Step law | **nearest** (the continuous law, then the nearest step); **equal bins** (⌊v·n/128⌋) |
| Menu law | **over the host steps** (Phase 2's room included); **over the real entries** |
| Default map | **the manual's** (77 knobs); **GM-safe** (the manual's without 7, 10, 11, 91 and 93, which General MIDI files and DAW tracks send by themselves); **none** |
| Learnable | **all** CCs; **not the engine's** (1, 64, 120, 121, 123) |
| Takeover | **jump**; **pickup** (when the controller crosses the knob or comes within half a step); **pickup by equality** |
| The host's view | **engine only** (the point; the row keeps its value); **row** (set, the host not told); **audio thread** (`setValueNotifyingHost()` there); **timer, set again** (a 30 ms message-thread timer calls `setValueNotifyingHost(value read)`); **timer, notify only** (`sendValueChangedMessageToListeners(value read)`) |
| Respond to CCs | on; off (Sylenth1's `controlchanges`) |

**The map** (`CcMap`): 128 atomic targets, a row's index or a special (bend, program, bank), and an armed target. The message thread arms, forgets and loads; **only the audio thread ever writes a target** (a learn completed by the next CC), so a target can never end up on two CCs (tested across threads). A learn is one to one: the CC forgets its old target and the target its old CC. The map is text for the settings file (`74=filter_control.cutoff;…`, by permanent row ID; unknown IDs skipped). Two fronts can share one map (one per process, live) or each hold a copy of the file's.

The tests (`midi_candidates_test.cpp`, 16 cases, tag `[midi]`) pin each candidate: the map names a row for every knob; every law reaches both ends in order; centred reaches a bipolar knob's zero, linear never does; a menu over its real entries never lands past them; the bend at rest; **a CC is the host's point at its sample, to the bit** (a CC sweep on Filter Ctrl Cutoff against the same values as host points); who hears a move under each view; learn and forget (the pedal refused and the learn still armed; the old links dropped; the text round trip with specials and junk); a learned engine CC does both; a shared map is live in every instance and copies aren't; the three takeovers; a knob moved another way waits to be picked up again; the bend at 64; a General MIDI track's opening CCs; the program target; learn and forget across threads. The measurements are a hidden test (`midi_report.cpp`, `[midi-report]`), run in relwithdebinfo on the development Mac.

## What it measured

### Table 1: the laws over the parameter table (220 rows, 51 bipolar)

| Law | Step law | Bipolar rows whose 0 a CC reaches | Rows whose default a CC reaches | Stepped rows: CCs per step (min–max) | Steps no CC reaches |
|---|---|---|---|---|---|
| linear | nearest | 24 of 51 | 159 of 220 | 1–42 | 0 |
| linear | equal bins | 24 of 51 | 159 of 220 | 1–32 | 0 |
| centred (bipolar rows) | nearest | **51 of 51** | 186 of 220 | 1–42 | 0 |
| centred (bipolar rows) | equal bins | **51 of 51** | 186 of 220 | **1–32** | 0 |
| centred (every row) | nearest | 51 of 51 | 207 of 220 | 1–42 | 0 |
| centred (every row) | equal bins | 51 of 51 | 207 of 220 | 1–32 | 0 |

Under the linear law, the 24 bipolar rows that reach 0 are the stepped ones (Note, Octave, a step's Transpose), which snap to it; **no continuous bipolar knob (Pan, the amounts, LFO Offset, Fine, the phaser's LR Offset) can be centred from a controller.** Nearest gives a 4-step row's end steps 21 CC values and its middle ones 42; equal bins give each 32. With more than 64 steps some steps get one value; no row has more than 128.

### Table 2: menus over their host steps

| Menu | Entries | Host steps | CC values past the last entry |
|---|---|---|---|
| `osc.*.wave` (4 menus) | 8 | 16 | 64 of 128 |
| `filter.*.type` (2) | 4 | 16 | 96 of 128 |
| `lfo.*.wave` (2) | 11 | 16 | 40 of 128 |
| `arp.mode` | 10 | 16 | 48 of 128 |
| `fx.distortion.type` | 5 | 16 | 88 of 128 |

Over the host steps, a third to three quarters of a controller's travel plays and shows the last entry. Over the real entries, none does (tested), at the price that a menu's bands move when Phase 2 adds entries.

### Table 3: a CC learned to the bend, at rest (64)

| Bend range | Linear | Centred |
|---|---|---|
| 2 semitones | +1.56 cents | 0 |
| 12 | +9.38 cents | 0 |
| 24 | +18.75 cents | 0 |

A spring-loaded wheel or a centre-detented knob sends 64 at rest. Under the linear law every note is then sharp, by 19 cents at Bend Range 24. Centred, a render with the CC at 64 is the render without it, to the bit (tested).

### Table 4: a General MIDI track's opening CCs on the init patch, one note

The CCs a General MIDI file, and many DAWs' MIDI tracks, send at the start: volume 100, pan 64, expression 127, reverb send 40, chorus send 0.

| CC | Knob (manual map) | Default | After the CC |
|---|---|---|---|
| 7 = 100 | Main Volume | 10.00 | 7.87 |
| 10 = 64 | Osc A1 Volume | 10.00 | 5.04 |
| 11 = 127 | Osc A1 Phase | 0.00 | 360.00 |
| 91 = 40 | Reverb Dry/Wet | 25.00 | 31.50 |
| 93 = 0 | Distortion Amount | 5.00 | 0.00 |

The output against the note alone: **−4.4 dB difference** with the manual's map, and **the level falls from −8.1 to −16.0 dBFS**; identical with the GM-safe map or with CCs off (tested). Sylenth1 has the same exposure; its `controlchanges` switch is its users' way out.

### Table 5: takeover, the 77 default-CC knobs at their defaults, a controller swept up from 0

| Takeover | Law | Knobs never picked up | First move (host value): mean | max |
|---|---|---|---|---|
| jump | either | 0 | 0.387 | 1.000 |
| pickup (crossing) | either | 0 | 0.001 | 0.004 |
| pickup (equal) | linear | **32** | — | — |
| pickup (equal) | centred (bipolar) | **25** | — | — |

A jump moves a knob by 39% of its travel on average, and Main Volume from 10 to 0 when a fader at the bottom is first touched. A crossing pickup never moves a knob by more than half a CC step. **A pickup that waits for an equal value never takes 25–32 of the 77 knobs**, whose defaults no CC gives exactly. A knob moved another way (host, GUI, a load) after a CC engaged it waits again (tested).

### Table 6: the host's view, recorded and then played back with the host's lane

Main Volume (CC 7) swept 0 → 127 → 0 over 1 s, a CC every 5 ms, one note. A host records each notification at its play position, as a host writing automation does; then it plays the lane back with the same MIDI.

| View | Notifications | On the audio thread | Playback against the recording |
|---|---|---|---|
| engine only | 0 | 0 | identical |
| row set, host not told | 0 | 0 | identical |
| host told, audio thread | 95 | 95 | **−19.5 dB** |
| host told, timer sets the value again | 32 | 0 | identical |
| host told, timer notifies only | 32 | 0 | identical |

Told on the audio thread, the host records each block's last value at the block's start (VST3 hands it over at offset 0), ahead of the CCs that produced it. On playback each block starts at its last CC's value and then steps back through the CCs: −19.5 dB of difference, a zipper at the block rate. Told by a timer, the host records the knob's value at the time it hears it, which is what the CCs have also made it by then, so on playback the lane repeats what the CCs already did and the timeline drops it.

### Table 7: the timer against the audio thread

Blocks of 16 samples, a CC on Mix A in each, the timer on another thread as fast as it runs; after the last CC and the timer's last pass, the row against the last CC.

| View | Runs | Row left at a stale value (three runs of the report) |
|---|---|---|
| timer sets the value again | 200 | **4, 7, 3** |
| timer notifies only | 200 | 0, 0, 0 |

`setValueNotifyingHost(value read)` writes back the value it read. If a CC lands between the read and the write, the knob goes back, the dirty bit sends the old value to the engine, and the next pass notifies the old value again, so the knob stays wrong until the controller moves. A notification alone writes nothing.

### Table 8: cost (blocks of 512, one note, median of 2000 interleaved)

| Block | The CCs ignored (as MIDI) | The same moves as host points | Through the front | The front's own part |
|---|---|---|---|---|
| 0 CCs | 68.8 µs | 68.8 µs | 68.8 µs | 0.0 µs |
| 16 CCs | 68.4 µs | 62.1 µs | 62.9 µs | 0.8 µs |
| 64 CCs | 70.5 µs | 95.9 µs | 103.6 µs | 7.8 µs |

The front costs about 0.12 µs a CC. What a CC costs beyond that is the engine moving the knob, the same as the host's automation of it (64 cutoff moves in a block: +25 µs). The manual's map is 1,422 bytes of text and reads back in 6.6 µs.

## What the build found

- **Choices over their host steps lose most of a controller.** Table 2: 40–96 of 128 values land past the menu's real entries. The capacity task 2 gave the five extensible menus for automation's sake is wrong for a CC.
- **A pickup by equality is the obvious one, and it fails** on a third of the default knobs (table 5). The test for it first placed the knob at host value 0.5, which is exactly half a CC step from CC 63. Whether "within half a step" included 63 then depended on float rounding. The test now puts the knob at 0.3, between two CCs.
- **The first cost table charged the engine's work to the front.** With 64 mapped CCs a block cost 33.5 µs more through the front than with the CCs ignored, but the difference was the engine reacting to 64 cutoff moves. Measured against the same moves as host points, the front's own part is 7.8 µs.
- **A notification can be sent without setting the value.** `sendValueChangedMessageToListeners()` is public (documented `@internal`) in JUCE 9.0.5, and it is what `setValueNotifyingHost()` calls after `setValue()`. The plugin's own `Parameter` could wrap it as `notifyHost()`.

## Recommendations

| # | Question | Recommendation | Why | Alternatives |
|---|---|---|---|---|
| 1 | **How a CC reaches the engine** | **As the row's host point at the CC's sample**, through the automation timeline (task 3), the row's parameter set to the block's last value on the audio thread (`setValue()`, lock-free: an atomic and a dirty bit). Never as MIDI the engine reads. | The same path as the host's automation, to the bit (tested); sample-accurate; the knob, the GUI and the session agree; 0.12 µs a CC. | A `Param` event of its own: a second path to keep equal to the first. |
| 2 | **The default map** *(choice for the owner)* | **The manual's**, 77 knobs (table above), with a per-user **"respond to CCs"** switch (Sylenth1's `controlchanges`), on by default. | Parity: the manual documents the map, and controllers' layouts are built around it (a user's CC 74 and 71 landed on Filter Ctrl Cutoff and Resonance). The switch is Sylenth1's own answer to table 4. | **GM-safe** (the manual's without 7, 10, 11, 91, 93): a General MIDI track can't halve Osc A1 or set its phase (table 4), but five documented defaults differ. **None**: learn only. |
| 3 | **The default map and learned CCs** | **One map**, which learn and forget edit, and a **"reset to defaults"** action. | Sylenth1's model (`MidiLearn.dat`: deleting it restores the defaults; emptying it silences every CC). Forget works on a default CC like any other. | Defaults fixed with learned CCs on top: a forgotten default needs a mark of its own. |
| 4 | **The law for bipolar knobs** *(choice for the owner; M30)* | **Centred at 64** for bipolar rows (64 exactly the row's zero), linear for the rest. | All 51 bipolar knobs can be centred from a controller (table 1: 24 of 51 linear, none of the continuous ones). The bend learned to a CC rests at 0 cents (table 3: +18.75 at range 24 linear). | **Linear**, as Sylenth1 appears to be (M30: 63 just below 0, 64 just above): parity, and Sylenth1's users' complaint. Centred for every row: no reason for a kink at 64 on a unipolar knob. |
| 5 | **Steps, menus and switches** | **Equal bins** for stepped rows and menus; menus **over their real entries**; switches on at 64 and above. | Every step gets the same share of a controller (32 CC values for 4 steps, against 21/42 nearest); no dead travel (table 2). When Phase 2 adds entries a menu's bands move, which only a learned controller's position feels. | Nearest; menus over host steps (a third to three quarters dead). |
| 6 | **What can be learned** | **Every row** (the 220 host parameters, menus and switches included), and three targets that aren't rows: **the bend**, **the program** and **the bank** (v3.063, v3.072), the last two acted on by M1.10. Not the modulation menus (preset state by key, M1.5) or the interface state (Solo, Part select: not MIDI-mapped, PS4). | Sylenth1: "Every knob/control". The specials need no new parameter: the bend becomes a bend at the CC's sample (centred, 4), the program and bank are values M1.10 takes. | Rows only. |
| 7 | **The CCs a learn takes** | **Any CC but the five the engine reads** (1, 64, 120, 121, 123): a learn armed for a knob waits through them. One to one: the CC forgets its old target and the target its old CC. | A learned pedal would also hold notes, and a learned wheel also modulate (tested: the CC does both). One to one is what a user expects from "learn": the knob follows this controller and only this one. | All CCs (the CC does both). Many to many. |
| 8 | **The channel** | **Omni**: a CC moves its knob on any channel. | The knobs are global, every channel plays (EN4), and nothing says Sylenth1 does otherwise (MC2 for the demo). | The channel learned on: two controllers could share CC numbers, but a default map needs a channel too. |
| 9 | **Jump or pick up** *(choice for the owner)* | **Jump by default; pickup as a per-user setting**, off by default; pickup by **crossing or within half a step**, re-armed whenever the knob moves another way. | Sylenth1 jumps, and added pickup only as an option (v3.077). A crossing pickup always takes over within half a step (table 5); one by equality never takes 25–32 of the 77 default knobs. | Pickup by default: no step when a controller is far off, but a controller that seems dead until it crosses. |
| 10 | **What the host hears** *(choice for the owner)* | **The row set on the audio thread, and the host told from a message-thread timer with a notification alone** (`Parameter::notifyHost()` around `sendValueChangedMessageToListeners()`), no gesture. Never on the audio thread; never by setting the value again. | The host's display and its idea of the value follow the knob; a recorded lane replays what the CCs did (table 6: identical). On the audio thread it is a lock and −19.5 dB on playback; setting the value again leaves a knob stale (table 7: 3–7 of 200). | **Not told** (the row set, the host not told): the simplest and also identical on playback, but the host's display and generic editor are stale until it reads the state. M1.12 checks what real hosts record (MC5). |
| 11 | **Where the map lives** | **Per user, in task 4's settings file** (`midi_map` as text by row ID, the specials by name, `midi_respond`, `midi_pickup`), written at once on a learn or forget from the message thread; **one map per process, live in every instance** (the store is already one per process); a new instance in another process reads the file. Not in the session or the preset. | The manual: learned CCs "persist" across sessions; task 4 decided the file. A learn in one instance working in the next one opened is what a user expects; sandboxed hosts' other processes see it at their next instance (as Sylenth1 sees `MidiLearn.dat` only at start, SS6). | A copy per instance read at creation (Sylenth1's model): a learn doesn't reach the instances already open. |
| 12 | **CC 33 and the wheel** (M20) | **Ignored as an LSB**: CC 1 alone drives the wheel, 7-bit, through the engine's 5 ms ramp (M1.5); CC 33 is learnable like any other CC. | M20's hypothesis for Sylenth1; few controllers send it; the ramp already hides the wheel's steps (modulation-sources.md). Taking it would change `libs/dsp`'s wheel. | 14-bit wheel: an engine change for few controllers. |
| 13 | **Not now** | NRPN and RPN learn (Sylenth1 v2.0), 14-bit CC pairs, and `autoswitchonlearn` (meaning unknown, MC7). | Each needs evidence or a use; recorded as gaps. | — |
| 14 | **Where the code goes** (stage 2) | In `libs/interop`, knowing nothing about Brutalis: the map (`CcMap`: targets as numbers, text through a name lookup the plugin supplies), the laws on a `ParameterSpec` (bipolar from its range), the pickup state, `Parameter::notifyHost()`, and text values in `UserSettingsFile`. In `plugin/`: the default map (tracked as `tests/golden/parameters/default_ccs.txt`), the specials, the CCs turned into points in `processBlock()` before the timeline builds, the settings, and the timer. | The library's rule: generic, configured by the plugin. | — |
| 15 | **Questions for the demo** | MC1–MC9 (inventory §17): the bipolar law (M30), the channel, a learned CC that was another knob's default, Forget across a restart, menus' bands, a CC's move in the host, the pickup option, `autoswitchonlearn`, learning the wheel or the pedal. | They say how far ours differs from Sylenth1's. | — |

## The project owner's decision (2026-12-07)

The project owner chose every recommendation ("do recommended"; Decisions log):
- **How a CC reaches the engine (1):** as the row's host point at the CC's sample, through the automation timeline, the row's parameter set to the block's last value on the audio thread.
- **The default map (2): the manual's**, 77 knobs, with a per-user **"respond to CCs"** switch, on by default.
- **One map (3)** that learn and forget edit, with a "reset to defaults".
- **The bipolar law (4): centred at 64** for bipolar rows, linear for the rest; the bend learned to a CC centred too.
- **Steps, menus and switches (5):** equal bins, menus over their real entries, switches on at 64 and above.
- **What can be learned (6):** every row, the bend, the program and the bank (the last two held for M1.10).
- **The CCs a learn takes (7):** any but 1, 64, 120, 121 and 123; one to one.
- **The channel (8):** omni.
- **Jump or pick up (9): jump by default; pickup a per-user setting**, off by default, by crossing or within half a step, re-armed when the knob moves another way.
- **What the host hears (10): the host told from a message-thread timer with a notification alone**, no gesture; never from the audio thread, never by setting the value again.
- **Where the map lives (11):** per user, in task 4's settings file (`midi_map`, `midi_respond`, `midi_pickup`), written at once from the message thread; one map per process, live in every instance.
- **CC 33 (12)** ignored as an LSB; **not now (13):** NRPN and RPN, 14-bit pairs, `autoswitchonlearn`.
- **The code (14):** the generic parts in `libs/interop`, the map's contents and the wiring in `plugin/`.
- **The demo (15):** MC1–MC9 for M1.13.

## As built

Stage 2 (2026-12-07) built the decision, with the tests written before the code was compiled. At the decided settings the plugin is the stage-1 prototype to the bit: 120 CCs over 12 CC numbers and CC 1, the rows, the output and the count of moves alike. All 22 deliberate breaks were caught:
- the CCs never taken;
- a moved knob not re-armed for pickup;
- the row not set at its last value;
- the host never told;
- a learn not saved;
- a bend CC passed on as a CC;
- "respond to CCs" off ignored;
- a learn not taking its knob under pickup (no test caught it at first; the pickup test now learns a knob too);
- the program's value not kept;
- bipolar rows linear;
- menus over their host steps;
- a switch on from 63;
- the bend linear;
- pickup by equality;
- pickup without crossing;
- links not one to one;
- the engine's CCs learned;
- a learn not reported;
- no default map for a new user;
- a forget not saved;
- the pickup setting not saved;
- `notifyHost()` silent.

One break can't be caught by any test, and isn't built: a mapped CC also passed to the engine. The engine reads only CCs 1, 64, 120, 121 and 123, and the map never holds them, so the output is the same either way.

**In `libs/interop`** (`anoesis::interop`, [midi/](../../libs/interop/anoesis_interop/midi/)), knowing nothing about Brutalis:
- [cc_map.hpp](../../libs/interop/anoesis_interop/midi/cc_map.hpp): `CcMap`, what each of the 128 CCs drives, as a number the plugin gives meaning to (a row's index, or a negative number of its own), or nothing.
  - It is one map for defaults and learned CCs alike.
  - Links are one to one. The CCs it is made with as reserved are never mapped or learned.
  - The message thread arms a learn. The audio thread completes it with the next CC that isn't reserved (a compare-and-swap, so only one learn takes an armed target), and `takeLearned()` tells the message thread to save.
  - `toText()` and `fromText()` write and read `cc=name;…`, with each name from a lookup the caller supplies. A load clears the map first and skips what it can't read. Lock-free, and it allocates only in `toText()`.
- [cc_laws.hpp](../../libs/interop/anoesis_interop/midi/cc_laws.hpp): `hostValueForCc()`, a CC value as a row's host value from its `ParameterSpec`:
  - a switch is on at 64 and above;
  - a menu is in equal bins over its labels (not its host steps);
  - a stepped row is in equal bins;
  - a continuous row is centred at 64 if `isBipolar()` (minimum below 0, maximum above), else value / 127.

  `bendForCc()` is the bend centred: 64 is 8192 and 127 is 16383.
- [cc_pickup.hpp](../../libs/interop/anoesis_interop/midi/cc_pickup.hpp): `CcPickup`, per row: whether a CC takes the knob.
  - With pickup off, it always does.
  - With pickup on, it takes the knob within half a step (0.5 / 127) or once the controller crosses the knob, and follows from then on.
  - The knob moving to anything the CCs didn't set (the host, the editor, a load) re-arms it.
  - Sized at construction; the audio thread's alone.
- [parameter.hpp](../../libs/interop/anoesis_interop/parameters/parameter.hpp): `Parameter::notifyHost()` tells the host and the listeners the value the parameter holds (`sendValueChangedMessageToListeners()`). It doesn't set the value again, doesn't mark it dirty and starts no gesture.
- [user_settings_file.hpp](../../libs/interop/anoesis_interop/state/user_settings_file.hpp): `text()` and `setText()` for text values beside the numbers.

**In `plugin/`**:
- [midi_control.hpp](../../plugin/source/midi_control.hpp):
  - the targets that aren't rows: `Target::bend` (−2), `program` (−3) and `bank` (−4);
  - the engine's CCs (`engineCcs`: 1, 64, 120, 121, 123), which the map reserves;
  - `defaultCcs()`, the manual's 77 knobs by row ID, checked against the tracked list [default_ccs.txt](../../tests/golden/parameters/default_ccs.txt);
  - the map's text by row ID, with the specials by name (`bend`, `program`, `bank`).
- [instance_settings.hpp](../../plugin/source/instance_settings.hpp): `SettingsStore` holds the process's one map and the two switches, under `midi_map`, `midi_respond` and `midi_pickup` in `Anoesis Audio/Brutalis.settings`.
  - A file with no map gives the default map; an empty map stays empty.
  - `forget()`, `resetMidiMap()`, `setRespondToCcs()` and `setPickup()` save at once (the switches only when they change).
  - `saveMidiMap()` saves after a learn.
- [plugin_processor.hpp](../../plugin/source/plugin_processor.hpp):
  - **Each block takes its CCs before the timeline builds** (`takeControlChanges()`), but only if "respond to CCs" is on. A CC first completes an armed learn, which takes its knob at once, pickup or not.
  - A CC mapped to a row and taken by pickup becomes the row's host point at its sample (ramp 0), exactly as the host's automation does. The row is set to the block's last value (`setValue()`, on the audio thread) and flagged for the host.
  - Program and bank CCs keep their value (`learnedProgram()`, `learnedBank()`). Since M1.10 task 3 each is also a program change or a bank select, two more targets step the program (`program_next`, `program_previous`), and CC 0 and CC 32 are taken before the map while bank select is on ([program-change.md](program-change.md#as-built)).
  - When MIDI goes to the engine, a CC mapped to anything isn't passed on. A CC learned to the bend becomes a pitch-bend message at its sample (`forward()`).
  - **`messageTick()`** runs on the message thread from a `juce::TimedCallback` at 30 Hz, started only where a message manager exists (tests call it themselves). It calls `notifyHost()` once for each flagged row and saves the map after a learn.
- The stage-1 prototype's processor turns "respond to CCs" off (its own store in a temporary file), because the prototype maps CCs before the processor sees them.

**The tests.**
- [tests/interop/midi_control_test.cpp](../../tests/interop/midi_control_test.cpp) (`[midi]`, 10 cases):
  - the map: one to one, reserved CCs, out of range, a learn taking the first CC that isn't reserved once, the text round trip and a tolerant load;
  - the laws: centred at 64 on three bipolar ranges, every value rising, the ends reached; bins for steps; menus over their labels; switches; the bend;
  - pickup: jump, within half a step, crossing, re-armed when the knob moves;
  - `notifyHost()`, which tells the listeners and changes nothing;
  - text in the settings file;
  - the map on two threads.
- [tests/plugin/midi_control_test.cpp](../../tests/plugin/midi_control_test.cpp) (`MIDI control:`, 11 cases and a hidden report):
  - **the plugin is the prototype to the bit at the decided settings**;
  - the default map: the prototype's manual map less the engine's CCs, and the tracked list;
  - the laws: the prototype's for every row and every value;
  - learn and forget:
    - the engine's CCs skipped;
    - one to one;
    - live in a second instance;
    - on any channel;
    - saved;
    - forgotten and reset;
  - a tolerant load, and an emptied map staying empty;
  - the bend at rest and at 127, and program and bank;
  - "respond to CCs" off;
  - jump, pickup, pickup re-armed after the host moves a knob, and a learn under pickup;
  - the host told only from `messageTick()`, once per row;
  - no allocation in a block with CCs, learns, the bend and pickup;
  - the threads: two instances' audio threads learning and moving knobs while the message thread arms, forgets, resets, switches settings and ticks.
- ThreadSanitizer: the new tests in both executables are clean.

**Measured** (relwithdebinfo on the development Mac, `"[midi-control-report]"`):
- a block of 512 with 64 mapped CCs costs 223.1 µs against 215.0 µs for the same moves as host points (median of 2000), so 0.13 µs a CC;
- the default map is 1,422 bytes of text and loads in 25 µs;
- a save of the settings file takes 408 µs, and the file is 1,648 bytes.

The first run of the report gave −8.7 µs a CC. The host's side was timed with the test's own lookups (each row found by its ID, as text), so it was charged for work a host doesn't do. With them prepared outside the timing, the figure is stage 1's (0.12 µs).

**Not yet seen:**
- what real hosts record and show when a CC moves a knob, and whether one needs a gesture (M1.12, MC5);
- Linux and Windows (Version CI at the next `vX.Y.0`);
- the GUI's Learn, Forget and reset, and the two settings (M1.11);
- program and bank acted on: done in M1.10 task 3 ([program-change.md](program-change.md#as-built)).

## What this pushes on

- **Task 6 (locking):** a locked knob ignores a CC as it ignores a load? (AL7's rule is about loads; a CC is an edit.) Task 6 decides. *Decided 2026-12-07: no; a lock acts on loads only, and a CC moves a locked knob ([locking.md](locking.md#the-project-owners-decision-2026-12-07)).*
- **Task 7 (the AmpEnv link):** CCs 76–83 and learned CCs are among the edit paths that mirror (decided 2026-11-22); with this recommendation a CC is a host point, so the link must mirror points too.
- **M1.10 (presets):** the program and bank targets; Sylenth1's `programchanges` switch and v3.077's bank select by CC 0.
- **M1.11 (the GUI):** Learn and Forget in each control's menu, the armed state shown, "reset to defaults", the three settings.
- **M1.12 (validation):** what real hosts record when a CC moves a knob, and whether a host needs a gesture to record it (MC5).

## References

- LennarDigital, *Sylenth1 User Manual* v2.5 (2015), pp. 10–11 (MIDI control) and 31–32 (6.1 MIDI Control Changes).
- LennarDigital, [version history](https://lennardigital.com/sylenth1/whatsnew.php), v3.000–v3.077 (read 2026-12-07); [troubleshooting](https://lennardigital.com/support/osx/trouble.php).
- KVR forum, LennarDigital: [t=227515](https://www.kvraudio.com/forum/viewtopic.php?t=227515) (2008, knob pickup); [t=479436](https://www.kvraudio.com/forum/viewtopic.php?t=479436) (2017–2019, `MidiLearn.dat`, the default mapping); [t=475393](https://www.kvraudio.com/forum/viewtopic.php?t=475393) (2016–2018, learn in v3); [t=548712](https://www.kvraudio.com/forum/viewtopic.php?t=548712) (2020, every control learnable, CC and (N)RPN); [p=9210569](https://www.kvraudio.com/forum/viewtopic.php?p=9210569) (2026, the `<MIDI …/>` line); [t=621425](https://www.kvraudio.com/forum/viewtopic.php?t=621425) (a user: the preset learnable, CC 0 for the sub-bank).
- MIDI Association, *MIDI 1.0 Detailed Specification* (control change numbers, channel mode messages) and *MIDI 2.0 Bit Scaling and Resolution* (the min-centre-max up-scaling of 7-bit values).
- JUCE 9.0.5: `juce_AudioProcessorParameter.cpp` (`sendValueChangedMessageToListeners`), `juce_audio_plugin_client_VST3.cpp` (`paramChanged`, `CachedParamValues`, `getMidiControllerAssignment`, `processParameterChanges`), `juce_audio_plugin_client_AU_1.mm` (`sendAUEvent`).
