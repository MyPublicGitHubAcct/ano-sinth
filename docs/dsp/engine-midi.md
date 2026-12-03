# MIDI in: the arpeggiator router, the allocator's events and the tempo

M1.8 task 2. Task 1 built the engine's frame, which takes notes and parameters at samples. This task puts MIDI in front of it. The keys, the hold pedal and the arpeggiator's switch go through the library's `sequencing::ArpRouter` (M1.6). Pitch bend, Polyphony and Mono Legato go to the allocator directly. The host's tempo reaches the arpeggiator, and Step Velocity's values reach a `ControllerRamp`. This page covers:
- what a synth must do with a MIDI stream: channels, velocity 0, the channel mode messages (CC 120, 121, 123), and the tempo;
- what Sylenth1's sources say, and what JUCE 9.0.5 hands a plugin;
- the prototype, built on task 1's library engine, and its candidates;
- what they measured, and the recommendations.

**Status:** stage 1 done (2026-12-03); decided by the project owner the same day ([the decision](#the-decision)): every recommendation, except that notes are kept per MIDI channel now, which the allocator and the router then gained. Stage 2 next.

## Theory

### A MIDI stream, parsed

A MIDI 1.0 stream carries channel messages, each on one of 16 channels: note-on and note-off with a key and a velocity, control changes (CC 0–127), pitch bend (14 bits), channel pressure, polyphonic key pressure, program change. A plugin host has already parsed the bytes and timed each message to a sample in the block. What is left is to decide what each message means to this synth.

- **Channels.** A receiver in *omni* mode plays every channel; one in *omni off* listens to one. Software instruments are usually omni: the host routes a track to the instrument, and the channel rarely matters. It does matter when two parts on different channels play the same key at once. A synth that knows only keys can't tell which part a note-off belongs to, so the first part to lift ends both notes.
- **Velocity 0.** MIDI 1.0 defines a note-on at velocity 0 as a note-off. Running status makes it common: a device sends `90 3C 64 … 3C 00` and never sends the `80` status. A synth that plays it as a quiet note leaves every note hanging.
- **Channel mode messages.** CCs 120–127 aren't controllers. **All Sound Off (120)** silences "as quickly as possible". **Reset All Controllers (121)** returns the controllers to their defaults; RP-015 lists the pitch bend centred, the pedals up, the wheel and pressure at 0. **All Notes Off (123)** releases every note, and the MIDI 1.0 text keeps the notes the hold pedal sustains until the pedal goes up. Hosts send 123 (often with 64 = 0 and 121) when the transport stops, as a panic.
- **The tempo** isn't MIDI. The host reports it with each block, through its transport. A few formats (CLAP) can report a change within the block.

### Two kinds of note event at one sample

The arpeggiator router (M1.6 task 5) turns the keys, the pedal and the switch into the allocator's events. Some of the allocator's events bypass it: the bend, Polyphony and Mono Legato. When a router event and a direct one share a sample, one goes first. That matters wherever the allocator's state changes what a note does: Mono Legato switched on releases every sounding note (K6), and Polyphony decides whether a note steals.

### The router in pieces

The router writes into a fixed buffer. M1.6 measured the bound on what one call can write: 2048 events for a piece of at most 64 samples, at the shortest step it allows (22 samples under Swing 200). A host block of 4096 at that extreme needs 12,288. So the engine calls the router in pieces of 64 samples (decided in M1.6). The question here is what those pieces do to task 1's walk: the router's output can join the one event list, so a piece splits nothing, or each piece can be its own call to the voices.

## Sylenth1: what is known

The inventory's [§16, MIDI in](../reference/sylenth1-features.md#midi-in-what-is-known) (EN4–EN9):
- **The pedal and All Notes Off, 2007.** v1.21: "Correct implementation of Midi CC's 64 (hold pedal) and 123 (all notes off)." In August 2007 a user reported notes hanging in Sonar after a stop, and another that a panic "sent to all midi channels" from an EMU keyboard "doesn't shut Sylenth1 up either". In October the developer fixed it: "The note-off events for the 'all notes off' and sustain pedal messages were sometimes sent to the wrong midi channel. I've also implemented better behavior of the sustain pedal (it should only kill notes that are not being pressed)." So by 2007 Sylenth1 honoured CC 123, and the fix suggests its notes carried a channel, an All Notes Off ending only the notes on its own channel.
- **Program change.** A user in 2009 found five instances in Live 8 resetting to the first preset of the bank at every play. Another user: "the program change is in the midi file", set in Live's clip properties, and "you can also use this to change to different sylenth presets and banks on each clip". So Sylenth1 changes its preset on a program change (M1.10's question).
- **The default CC map** (manual p. 32) puts the compressor's Threshold, Attack and Release on CCs 124, 125 and 127, which MIDI reserves for Omni Off, Omni On and Poly On. So Sylenth1 treats those as knobs, not as mode messages. It lists 123 as All Notes Off. 120 and 121 aren't in the map.
- **Nothing found** on the channel Sylenth1 listens to, a note-on at velocity 0, CC 120, CC 121, or a tempo change within a block. These are questions for the demo (EN4–EN8).

### What JUCE 9.0.5 delivers

Read in `external/JUCE` (9.0.5):
- **MIDI keeps its sample offsets and channels** in every wrapper. On VST3, the CCs, the pitch bend and channel pressure arrive as hidden parameters (`JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS`, on by default), 16 channels × every controller; `processParameterChanges()` turns **every point** of their queues into a MIDI message at its offset (`addParameterChangeToMidiBuffer`), unlike an ordinary parameter, whose last point alone is kept (task 1).
- **Velocity 0:** VST3's float velocity becomes a 7-bit one (`denormaliseToMidiValue`, rounded), so a VST3 note-on under 0.5/127 arrives as a note-on at velocity 0. `MidiMessage::isNoteOn()` returns false for it by default and `isNoteOff()` true.
- **The tempo** comes once per block, from `AudioPlayHead::getPosition()`: VST3's `ProcessContext::tempo` (when `kTempoValid`), AU's `CallHostBeatAndTempo`, AUv3's transport block. No wrapper in 9.0.5 reports a tempo change within a block. (9.0.5 has no CLAP wrapper.)

## The prototype

[midi_candidates.hpp](../../tests/dsp/engine/midi_candidates.hpp): `MidiEngine`, every candidate a setting. It is built **on the library**, as the plan asks (each task's prototype on the previous task's stage 2): it owns task 1's `dsp::engine::Synth`, the library's `sequencing::ArpRouter` and a `ControllerRamp` for Step Velocity, and copies none of them. Its inputs are parsed MIDI (`Midi`: a kind, a channel, a number, a value), task 1's parameters, task 2's new ones (`Ctl`: Polyphony, Mono Legato, the switch, the arpeggiator's settings and steps), and the tempo, each at a sample. For each host block it:
1. turns MIDI into the router's inputs (keys, the pedal), the direct events (the bend), and the channel mode messages into their effects;
2. runs the router over the block in pieces, applying the arpeggiator's settings at their samples (a piece ends there);
3. merges the router's events, the direct ones and the Synth's parameters into one sorted list;
4. calls `Synth::process()`, once or in parts. The Synth's output doesn't depend on its blocks (task 1), so the parts change nothing but the cost.

| Axis | Candidates (the default first) |
|---|---|
| **The router's pieces** | stream (pieces of at most 64 samples run ahead of the voices, their output joining the one list); splitVoices (each piece also a separate call to the voices); wholeBlock (one router call per host block, 2048 events of room) |
| **Direct events at one sample** (bend, Polyphony, Mono Legato) | first (before the router's events); last |
| **The switch at a key's sample** | first (as task 1's parameters, before the notes); listed (the router's own rule: the list's order) |
| **Channels** | perChannel (decided, added after the decision: a note is its channel and key in the router and the allocator); omni (keys merged, as the router and the allocator were); single (channel 1; the rest ignored); omniCounted (a key's off passed on only when no channel still holds it) |
| **Velocity 0** | a note-off; velocity 1 (the router's lowest, what it does with 0 today) |
| **All Notes Off (CC 123)** | released (decided in M1.6 task 5: the keys and the latch cleared, the arpeggiator's notes released at once, then the allocator's; the pedal stays down if it is); pedalHonoured (the keys released; the pedal's notes sound on to pedal-up); ignored |
| **All Sound Off (CC 120)** | asAllNotesOff (each note through its release); cut (every voice stopped at the sample); ignored |
| **Reset All Controllers (CC 121)** | rp15 (the bend centred, the pedal up; the wheel and pressure are task 3's); ignored |
| **The tempo** | atSample; blockStart (from the next block's start, as a host reports it) |
| **Step Velocity** | split (each value splits the voices' call at its sample, as M1.6 task 4 handed on); unsplit (set at its call's start) |

The router can't yet take All Notes Off (it becomes a router input in stage 2). The prototype emulates it with inputs the router already takes: each held key's release, the pedal up, the switch off and on again (which releases the arpeggiator's notes at once), the pedal down again. The router can't run a block of 0 samples either, so the prototype carries an empty block's inputs to the next block's first sample.

[midi_support.hpp](../../tests/dsp/engine/midi_support.hpp) holds the input builders, the renders, and the **busy script**: every input at random for 1.4 s (keys, some released by a note-on at velocity 0, the pedal, the bend, Polyphony, Mono Legato, the switch, every arpeggiator setting at fast Time values, the tempo, CC 123 and 121 now and then, and task 1's Cutoff and Mix), then 0.5 s with no input, then a last key.

Its tests ([midi_candidates_test.cpp](../../tests/dsp/engine/midi_candidates_test.cpp), `[engine-midi]`, 15 cases):
- with the arpeggiator off, the keys, the pedal and the bend reach task 1's Synth as the notes it would be given, to the bit, on two patches at host blocks 1, 37 and 4096;
- with it on, the engine renders as M1.6's router-and-allocator harness (`render<seq::ArpRouter>`): the allocator's events, Step Velocity's values and the audio, to the bit, on three scripts at blocks 1, 37 and 4096;
- every candidate but the block-start tempo is the same at blocks 1, 37 and 4096 over the busy script, with no allocation, nothing dropped and the guard at 0;
- stream, splitVoices and wholeBlock render alike; a dense block overflows wholeBlock and never the pieces;
- each candidate's rule on its own: the order at one sample, the switch, the channels, velocity 0, CC 123, 120 and 121, the tempo, an empty block.

Two deliberate breaks of the prototype (the tempo always at the block's start; the switch's "on" dropped) each fail several cases.

## What they measured

[midi_report.cpp](../../tests/dsp/engine/midi_report.cpp) prints tables 1–8 in 8 s (relwithdebinfo, `"[engine-midi-report]"`).

**Table 1: the wiring: the prototype against what it must reproduce**

| Reference | Script | Host block 1 | 37 | 4096 |
|---|---|---|---|---|
| task 1's Synth, given the notes | keys, pedal, bend, arpeggiator off (init) | to the bit | to the bit | to the bit |
| task 1's Synth, given the notes | keys, pedal, bend, arpeggiator off (pad) | to the bit | to the bit | to the bit |
| M1.6's router and allocator (`render<seq::ArpRouter>`) | Up, keys under the pedal | to the bit | to the bit | to the bit |
| M1.6's router and allocator | Chord, Gate 100%, switched on and off | to the bit | to the bit | to the bit |
| M1.6's router and allocator | Random, Step+Key, a rest and a tie, Mono Legato | to the bit | to the bit | to the bit |

- **The wiring is exact.** With the arpeggiator off, MIDI through the router is the keys straight to task 1's engine. With it on, the engine is M1.6's assembly, events, Step Velocity and audio alike. The Synth's knobs at their init values (Mix 10, Solo off, the filter ramps) change no sample of the harness's voices.

**Table 2: the output against the same inputs in host blocks of 4096 (pad patch, the busy script: every input at random for 1.4 s, then 0.5 s with none, then a last key), 48 kHz, 2 s: the largest sample difference, and the events the allocator got**

(The default is the decision: perChannel, no Step Velocity split. Stage 1 measured it before the decision, as omni with the split; the rows "omni" and "Step Velocity split" were added then. Every row was and is 0.000.)

| Candidate | Host block 1 | 37 | 512 | Events the same at every block | Dropped |
|---|---|---|---|---|---|
| stream (default) | 0.000 | 0.000 | 0.000 | yes | 0 |
| splitVoices | 0.000 | 0.000 | 0.000 | yes | 0 |
| wholeBlock | 0.000 | 0.000 | 0.000 | yes | 0 |
| direct last | 0.000 | 0.000 | 0.000 | yes | 0 |
| switch listed | 0.000 | 0.000 | 0.000 | yes | 0 |
| omni | 0.000 | 0.000 | 0.000 | yes | 0 |
| omniCounted | 0.000 | 0.000 | 0.000 | yes | 0 |
| Step Velocity split | 0.000 | 0.000 | 0.000 | yes | 0 |
| tempo at block start | 1.875 | 1.926 | 1.811 | no | 0 |

(The script: 337 inputs; the allocator got 132 events, 42 note-ons; Step Velocity 81 values.)

- **Every candidate that takes each input at its sample is the same at every block size**, through the long silence: the router, its pieces, the merge and the Synth together. (0.000 is exactly 0: the tests compare the bits.)
- **The tempo taken at the block's start isn't:** the arpeggiator's steps move with the host's blocks, by up to 1.9 in the output.

**Table 3: two events at one sample, in each order (pad patch, a host block of 37): the difference over the next 10 and 100 ms, dB re the decided order's**

| Events at sample 1000 | Decided order | The other | First 10 ms | First 100 ms |
|---|---|---|---|---|
| a 3-note chord, Mono Legato on | direct first | direct last | 0.0 | 0.0 |
| a 3-note chord, Polyphony 16 → 1 | direct first | direct last | 4.1 | 7.4 |
| a note during a chord, Polyphony 16 → 2 | direct first | direct last | 1.7 | -1.1 |
| a note, the bend to +2 semitones (range 2) | direct first | direct last | to the bit | to the bit |
| a key, the arpeggiator switched on | switch first | listed (key first) | -0.5 | 2.4 |
| a key, the arpeggiator switched off | switch first | listed (key first) | -12.2 | -1.2 |

0.0 dB means the difference is as loud as the decided render: one of the two is silent.

- **Mono Legato after the notes silences them.** The switch releases every sounding note (K6), so a chord that arrives with the switch, ahead of it, is cut at its first sample. Before them, the chord plays as one mono note, as a note played with any parameter does (task 1).
- **Polyphony after the notes lets them past the new limit**: the chord sounds as three voices for its whole length, where the limit at the sample makes them steal (+7.4 dB over 100 ms).
- **The bend is the same in either order**, to the bit. `PitchBend` starts its 5 ms ramp at the event's sample, and a note reads the bend at its samples, so which comes first at one sample can't be heard.
- **The switch after a key plays a note nobody meant.** Switched on, the key first sounds dry and is released at the switch: a 0-sample note that rings through its release (+2.4 dB over 100 ms). Switched off, the key first goes to the arpeggiator, whose notes the switch then releases, and the key, held, sounds only when pressed again: the key is lost. With the switch first, the key is arpeggiated, or sounds dry, as the switch says.

**Table 4: the router's buffer: every key held in Chord at a 22-sample step under Swing 200, 48 kHz, 2 s, 2048 events of room per router call, Step Velocity splitting the voices' call**

| Pieces | Host block | Events dropped | Synth calls per block |
|---|---|---|---|
| stream | 512 | 0 | 47.6 |
| stream | 4096 | 0 | 373.7 |
| splitVoices | 512 | 0 | 54.6 |
| splitVoices | 4096 | 0 | 436.7 |
| wholeBlock | 512 | 732,928 | 47.6 |
| wholeBlock | 4096 | 1,068,800 | 373.7 |

- **64-sample pieces never drop**, as M1.6 measured for the router alone. **One call per host block drops** at this extreme, even at 512: the arpeggiator's notes are lost.
- **Step Velocity's values split the voices' call at each value's sample** (two values a step: the onset and the gate's end), so the calls per block follow the step rate: about 48 per block of 512 at a 22-sample step. splitVoices adds one call per piece on top.

**Table 5: two parts on MIDI channels 1 and 2 sharing keys (random notes over one octave, each part never overlapping itself, 60 s): each note's end in the allocator against its own note-off**

| Channels | Notes played | Ignored | Ended early | Mean early (ms) | Held late | Mean late (ms) |
|---|---|---|---|---|---|---|
| perChannel (decided, measured after the decision) | 1299 | 0 | 0 | 0 | 0 | 0 |
| omni | 1299 | 0 | 91 | 36 | 0 | 0 |
| single (1) | 650 | 649 | 0 | 0 | 0 | 0 |
| omniCounted | 1299 | 0 | 0 | 0 | 93 | 37 |

- **Omni ends 7% of the notes early** (91 of 1299, by 36 ms on average): a part's note-off releases the other part's note on the same key, because the allocator releases every voice on a key.
- **One channel** plays its part exactly and loses the other.
- **Counting the channels** never ends a note early, but holds about as many late, by as much: the first part's note runs on until the second lets go. Neither omni rule is right; only notes keyed by channel and key would be (an allocator change). **Per channel**, as decided and then built in the allocator and the router, every note ends at its own note-off.

**Table 6: a host's stop: a chord held, a note under the pedal, the bend at +2 semitones, the arpeggiator on or off; the host sends the messages at 0.2 s; a key (C4) plays at 1.0 s (pad patch, 0.3 s release, 48 kHz)**

| Arpeggiator | The host sends | Rule | Level 0.6–0.8 s after the stop (dBFS) | C4 against the same history unbent (dB) | Largest step at the stop (dBFS) |
|---|---|---|---|---|---|
| off | CC 123 | the defaults (released, asAllNotesOff, rp15) | silent | 2.8 | -43.0 |
| off | CC 123 | CC 123 pedalHonoured | 0.4 | 3.0 | -43.0 |
| off | CC 123 | all ignored | 0.4 | 3.0 | -43.0 |
| off | CC 120 | the defaults | silent | 2.8 | -43.0 |
| off | CC 120 | CC 120 cut | silent | 2.8 | -2.1 |
| off | CC 120 | all ignored | 0.4 | 3.0 | -43.0 |
| off | CC 121, then CC 123 | the defaults | silent | to the bit | -43.0 |
| off | CC 121, then CC 123 | all ignored | 0.4 | 3.0 | -43.0 |
| on | CC 123 | the defaults | silent | 2.7 | -37.3 |
| on | CC 123 | CC 123 pedalHonoured | -4.8 | 2.7 | -37.3 |
| on | CC 123 | all ignored | -4.8 | 2.7 | -37.3 |
| on | CC 120 | the defaults | silent | 2.7 | -37.3 |
| on | CC 120 | CC 120 cut | silent | 2.7 | -27.8 |
| on | CC 121, then CC 123 | the defaults | silent | to the bit | -37.3 |
| on | CC 121, then CC 123 | all ignored | -4.8 | 2.7 | -37.3 |

(The report prints every rule against every message; the rows where a rule can't act, such as the cut against CC 123, repeat the defaults' and are left out here.)

- **All Notes Off as decided silences everything**, the pedal's note and the arpeggiator's included. **Honouring the pedal** (the MIDI 1.0 text) leaves the sustained note sounding at +0.4 dBFS, and the arpeggiator's latched keys playing, as if nothing had been sent: a stop that sends CC 123 alone leaves the synth playing. That is the hang the 2007 Sonar thread reported.
- **All Sound Off as a cut clicks**: a step of −2.1 dBFS (−27.8 with the arpeggiator) at the stop, against −43 dBFS for the notes' own release. Both rules are silent 0.6 s later.
- **Reset All Controllers centres the bend**: the next note is the unbent history's to the bit. Without it the bend stays at +2 semitones for the next song.

**Table 7: 200 notes whose note-offs are note-ons at velocity 0 (running status), init patch**

| Velocity 0 | Notes left open | Voices busy at the end |
|---|---|---|
| a note-off | 0 | 0 |
| velocity 1 | 400 | 16 |

- **Velocity 0 as a quiet note hangs every note**: each "release" plays another note, and all 16 voices are stuck at the end.

**Table 8: a tempo ramp, 120 → 180 BPM over 10 s with a value every 100 samples, an arpeggiator at 1/16: each note-on against the ramp's own sample-accurate one**

| Tempo | Host block | Notes | Mean (samples) | Largest | Mean (ms) |
|---|---|---|---|---|---|
| at its sample | 64 | 100 | 0.0 | 0 | 0.00 |
| at its sample | 512 | 100 | 0.0 | 0 | 0.00 |
| at its sample | 4096 | 100 | 0.0 | 0 | 0.00 |
| at the next block's start | 64 | 100 | 5.9 | 10 | 0.12 |
| at the next block's start | 512 | 100 | 50.4 | 84 | 1.05 |
| at the next block's start | 4096 | 100 | 405.8 | 678 | 8.45 |

- **A tempo taken at its sample follows a ramp exactly, at any block.** Taken once a block, the steps fall behind by about half a block (1.05 ms at 512, 8.45 at 4096), as M1.6 task 3 found for the arpeggiator alone (1.33 ms). Today's JUCE delivers the second; the engine can take the first from anything that can give it.

## CPU

[midi_benchmark.cpp](../../tests/dsp/benchmarks/midi_benchmark.cpp): stereo blocks of 512 at 48 kHz, the init saw. **Keys through:** the arpeggiator off, a 16-note chord held. **A busy arpeggiator:** Chord over 8 keys, a step every 24 samples, Gate 50%, Velocity Step (Step Velocity changes at every onset and gate end). The floor is task 1's Synth holding the chord, or replaying the notes the prototype sent, block for block. The median of three runs (`tools/bench.sh "[engine-midi]"`), Apple M1 Ultra (virtual), Apple Clang 21, relwithdebinfo.

| Benchmark | µs / block | % of a core |
|---|---:|---:|
| keys through: task 1's Synth alone (floor) | 1,084.7 | 10.17 |
| keys through: stream | 1,086.0 | 10.18 |
| keys through: splitVoices | 1,087.4 | 10.19 |
| busy arpeggiator: task 1's Synth replaying its notes (floor) | 443.9 | 4.16 |
| busy arpeggiator: stream | 451.3 | 4.23 |
| busy arpeggiator: stream, Step Velocity unsplit | 446.1 | 4.18 |
| busy arpeggiator: splitVoices | 458.1 | 4.30 |
| busy arpeggiator: wholeBlock | 450.2 | 4.22 |

- **MIDI through the router costs nothing measurable** over the Synth given the same notes (1,086.0 against 1,084.7 µs with 16 voices held).
- **Step Velocity's splits cost about 5 µs a block** at a step every 24 samples (451.3 against 446.1), about 43 splits: +1.2%. The floor replays the notes in one call per block, so it is the unsplit row's equal (443.9 against 446.1).
- **A call to the voices per router piece costs about 7 µs more** (458.1 against 451.3, +1.5%) and changes no sample.
- The busy rows are cheaper than the chord because its voices end within a step (Release 0).

## Recommendations

| # | Question | Recommendation | Why | Alternatives | Settled by |
|---|---|---|---|---|---|
| 1 | **What the engine takes** | **Parsed MIDI at samples, as a new `EventKind::midi`**: a kind (note-on, note-off, controller, pitch bend, channel pressure, poly pressure, program change), a channel, a number and a value. Parsing bytes is the plugin's (JUCE's `MidiBuffer` already parses). **The engine interprets the messages MIDI defines**: the notes, CC 64, 120, 121 and 123, the bend, and (task 3) CC 1 and channel pressure. **Every other CC is M1.9's**: a CC mapped to a knob (the default map, MIDI learn) reaches the engine as that knob's `Param` event at its offset. Poly pressure is ignored (M21); program change is M1.10's. | MIDI's own meanings belong with the engine, so the plugin, the render tool and R1 share them. A knob's CC is the parameter layer's mapping (decided in M1.5 and M1.9). | Semantic events only (the plugin decides what CC 64 or a velocity 0 means: three callers to keep in step). | — |
| 2 | **The new parameters** | **Polyphony, Mono Legato and the arpeggiator's switch become `Param`s**, at their samples, before the notes there (task 1's rule): Polyphony and Mono Legato reach the allocator as its events, the switch the router as its input. **The arpeggiator's settings** (Mode, Octave, Wrap, Gate, Swing, Time, Velocity, and each step's Velocity, Transpose and Hold) **are `Param`s that split only the router** (task 1's per-stage rule): a router piece ends at each, so each takes effect at its sample. Portamento, its mode and the bend range are task 1's `Param`s already. | Each is a host parameter in Sylenth1 (Polyphony and Mono Legato on the panel, the arpeggiator's every control, M1.6), so each is automatable and sample-accurate as task 1 decided. Table 3: after the notes, Mono Legato silences them and Polyphony lets them past the limit. | Polyphony and Mono Legato as note events in the list's order (task 1's today). | — |
| 3 | **The merge at one sample** | **The parameters, then the direct MIDI (the bend), then the router's events.** | The parameters first is task 1's rule. The bend in either order is the same to the bit (table 3), so putting it first equals the list's order for every audible purpose, and needs no tag on the router's output. | The direct events last (table 3); the list's order exactly (the router would have to tag its output with its inputs). | — |
| 4 | **The router's pieces** | **stream:** the router runs ahead of the voices in pieces of at most 64 samples with 2048 events of room, and its output joins the voices' walk, so a piece splits nothing. In the library the walk asks for the next piece when it reaches its start, so the buffer stays 2048, whatever the host's block. | Exact (tables 1, 2) and never drops (table 4); costs nothing over the Synth (CPU). | splitVoices (the same output, +1.5%); wholeBlock (drops at the extreme, table 4). | — |
| 5 | **Step Velocity** | **The engine owns `ControllerRamp{stepVelocityRampMilliseconds}` and sets it at each value's sample (decided). It splits the voices there only while a route reads Step Velocity**, which is task 3's to wire; until then (task 2) each value is set at its own sample with no split. | No voice reads the ramp until task 3 points `SourceContext::stepVelocity` at it, and the splits cost +1.2% at a fast step (about 48 calls per block at the extreme, table 4). Set at its own sample, the ramp's state after each block is exact. | Always split (the hand-off as written: the same output, +1.2%). | (ours) |
| 6 | **The tempo** | **A tempo event at its sample** (`EventKind::tempo`, a `double` BPM), to the arpeggiator (`ArpTempo`) at that sample. An invalid tempo is ignored and the last valid one kept (`HostTempo`). The plugin sends the host's tempo at offset 0 of every block. Task 4's phaser and delay take the latest tempo once a block (decided). | Exact at any block (tables 2 and 8), and free: JUCE 9.0.5 delivers once a block, so the plugin's events are at 0, but the render tool, R1 and a future CLAP wrapper can give the sample. Taken once a block, a ramp's steps lag by half a block (1.05 ms at 512). | The tempo only at the block's start (block-dependent, table 2). | — |
| 7 | **The channel** | **Omni, with keys merged across channels, as the router and the allocator are.** No channel setting. Per-channel notes (a note keyed by its channel and key) wait for EN4 on the demo and for Phase 2 (MPE would need them). | Instruments in a DAW receive one track, so channels rarely share keys. Where they do, omni ends 7% of notes early and counting holds as many late (table 5): neither is right, and the exact fix is a change to the router and the allocator. Sylenth1's 2007 fix suggests it kept a note's channel then. | One channel (loses every other channel); omniCounted (late instead of early); per-channel notes now. | EN4 |
| 8 | **A note-on at velocity 0** | **A note-off**, in the engine. | MIDI 1.0; JUCE's default; as a quiet note it hangs every note (table 7). Today the router would play it at velocity 1. | — | EN5 |
| 9 | **All Notes Off (CC 123)** | **As decided in M1.6 task 5, as a new router input:** the router's keys and latch cleared, the arpeggiator's notes released at once, the allocator's pedal sustain released, every key's note-off. **The pedal's state is kept**: still down, it sustains what is played next. | Table 6: it silences everything, the arpeggiator's and the pedal's notes included. Honouring the pedal leaves a stop sounding, the hang users reported in 2007. | pedalHonoured (the MIDI 1.0 text); ignored. | EN6 |
| 10 | **All Sound Off (CC 120)** | **As All Notes Off**: every note through its release. | A cut clicks (−2.1 dBFS against −43 for the release, table 6), and both are silent 0.6 s later. The effects' tails (task 4) are not cut. | Cut every voice at once (MIDI's "as quickly as possible"); ignored. | EN7 |
| 11 | **Reset All Controllers (CC 121)** | **RP-015's subset that exists here**: the bend centred and the pedal up now; the wheel and channel pressure at 0 in task 3. Knobs aren't controllers: nothing else changes. | The next note is unbent to the bit (table 6). Hosts and panics send it with CC 123. | Ignored (the bend stays for the next song). | EN8 |
| 12 | **The router's seed** | **Derived from the engine's one seed** (`voiceSeed(seed, maxVoices)`, one past the voices'), so a render is the same on every run. | The invariant: one seed. | A second constructor argument. | — |
| 13 | **An empty block** | **Its MIDI takes effect at the next block's first sample**; its parameters as task 1 decided (at once). | The router can't run 0 samples; nothing is lost (tested). | Dropping it. | — |

## The decision

Chosen by the project owner on 2026-12-03 (Decisions log). Every recommendation, with one change:
- **Step Velocity (row 5) as recommended**: each value is set at its own sample, and the voices split there only once task 3 has a route reading it. This replaces M1.6 task 4's hand-off. *Found while building it:* stage 1's unsplit mode set each value at its call's start, not its sample; nothing read the ramp, so no table moved, but the ramp stood wrong between calls. Corrected in the prototype, and a test now requires the ramp at every block's end to equal the split mode's, to the bit, at host blocks 1/37/4096 (a deliberate break fails it).
- **CC 120 (row 10) as recommended**: as All Notes Off, each note through its release.
- **The channel (row 7): per-channel notes now**, not omni with keys merged. A note is its MIDI channel and its key, in the allocator and in the router:
  - **The allocator:** a note-off releases only the voices of its channel's note on that key; Mono Legato's stack holds (channel, key); Portamento's Normal mode glides while another note (another channel or key) is held. A note's channel is `VoiceEvent::channel`, 0 by default, so everything played on one channel renders as before, to the bit.
  - **The router:** a dry note carries its channel to the allocator and is released only by its own channel's note-off; switching the arpeggiator on releases each dry note on its channel. The arpeggiator's key is held while any channel holds it (and the latch), so its key set is the keys, as before. Its own notes are on channel 0: they never sound beside dry notes, since the switch releases one set before the other starts.
  - **Everything else stays omni:** every channel is played; the hold pedal, the bend, CC 120, 121 and 123 and the arpeggiator's switch act on every note, whatever channel they arrive on. Per-channel controllers are MPE's, in Phase 2.
  - **Built before stage 2** (2026-12-03): the allocator and the router gained the channel, test-first, with every earlier test unchanged ([voice-allocation.md](voice-allocation.md#later-midi-channels-m18-task-2), [arpeggiator-voices.md](arpeggiator-voices.md#later-midi-channels-m18-task-2)); the prototype gained `Channels::perChannel`, its default, measured in table 5 (every note ends at its own note-off) and table 2 (the same at any host block).
- **Everything else as recommended** (rows 1–4, 6, 8, 9, 11–13).

The prototype's `Settings{}` is the decision: stream, direct first, switch first, released, asAllNotesOff, rp15, atSample, no Step Velocity split, perChannel. EN4 stays open for what Sylenth1 does.

## What the library needs (stage 2)

- **`engine::Synth`** ([synth.hpp](../../libs/dsp/include/anoesis/dsp/engine/synth.hpp)) gains: `EventKind::midi` and `EventKind::tempo`, a `MidiMessage` in `EngineEvent` and a `double` tempo; the `Param`s `polyphony`, `monoLegato`, `arpSwitch`, `arpMode`, `arpOctave`, `arpWrap`, `arpGate`, `arpSwing`, `arpTime` (an index into `syncNoteValues`), `arpTimeMilliseconds`, `arpSync`, `arpVelocity`, `stepVelocity`, `stepTranspose`, `stepHold` (index the step), appended after `mainVolume` so task 1's order is kept; an owned `ArpRouter` seeded from the engine's seed; the router run in 64-sample pieces as the voices' walk reaches them, its output merged at a sample after the parameters and the direct events; Step Velocity's `ControllerRamp` set at each value's sample with no split; the channel mode messages and velocity 0 as decided; an empty block's MIDI carried.
- **`sequencing::ArpRouter`** gains `RouterInput::allNotesOff` with the rule decided in M1.6 task 5, in place of the prototype's emulation, and the channel (`RouterEvent::channel`, built before stage 2).
- **`VoiceAllocator`** gains the channel (`VoiceEvent::channel`, built before stage 2).
- **Tests first** (`tests/dsp/engine/synth_midi_test.cpp`): bit for bit the prototype's decided setting at host blocks 1/37/4096 and three rates over the busy script; with the arpeggiator off, task 1's renders; with it on, M1.6's harness; every new parameter; each rule both ways round (the order at a sample, the switch); the channel mode messages, velocity 0, the tempo, an empty block; the router's `allNotesOff` against the prototype's emulation; no allocation, the guard at 0, nothing dropped; every case run against an inert stub first.

## What this pushes on

- **Task 3:** CC 1 and channel pressure to their `ControllerRamp`s, and CC 121 resetting them; `SourceContext::stepVelocity` pointed at the engine's ramp, and its values splitting the voices only while a route reads it.
- **Task 4:** the phaser's LFO and the delay's times take the latest tempo once a block.
- **M1.9:** every new `Param` (rows 2) mapped from its host parameter; the default CC map's knobs (CC 5 Portamento, 7 Main Volume, …) sent as their `Param`s at their offsets, never as MIDI the engine reads; CC 1, 64, 120, 121 and 123 left to the engine. Whether MIDI learn may take a CC the engine reads is M1.9's to decide.
- **M1.10:** Sylenth1 changes its preset on a program change (EN9, a user's report): decide whether Brutalis does, and how a bank select pairs with it.
- **M1.12:** the plugin turns `MidiBuffer` messages into engine events at their offsets, with their channels (velocity 0 untouched: the engine handles it), and sends the host's tempo at offset 0 of every block when `AudioPlayHead` reports one.
- **The inventory:** §16 gains MIDI in (EN4–EN9).

## Tests

- [midi_candidates_test.cpp](../../tests/dsp/engine/midi_candidates_test.cpp): the cases above, and since the decision Step Velocity's ramp against the split mode's (16 cases, `[engine-midi]`).
- [midi_report.cpp](../../tests/dsp/engine/midi_report.cpp): the tables (`"[engine-midi-report]"`, hidden).
- [midi_benchmark.cpp](../../tests/dsp/benchmarks/midi_benchmark.cpp): CPU (`"[engine-midi]"`, a `[!benchmark]`).

## References

- MIDI Manufacturers Association, *MIDI 1.0 Detailed Specification* (channel voice and channel mode messages: note-on at velocity 0, All Notes Off and the hold pedal, All Sound Off, Reset All Controllers, Omni); RP-015, *Response to Reset All Controllers*.
- Lennard and users, KVR, ["stuck notes in Sonar, unresponsive to panic button (fixed)"](https://www.kvraudio.com/forum/viewtopic.php?t=189597) (the fix: [p=2769347](https://www.kvraudio.com/forum/viewtopic.php?p=2769347)), Aug–Oct 2007; ["Strange reset problem"](https://www.kvraudio.com/forum/viewtopic.php?t=271876), Dec 2009.
- Lennar Digital, [old news](https://www.lennardigital.com/home/oldnews2.php) (v1.21, 7 Apr 2007); *Sylenth1 User Manual* v2.5, pp. 31–32 (the default CCs).
- JUCE 9.0.5: `juce_audio_plugin_client_VST3.cpp` (`processParameterChanges`, `addParameterChangeToMidiBuffer`, `ProcessContext` tempo), `juce_VST3Common.h` (`denormaliseToMidiValue`), `juce_MidiMessage.cpp` (`isNoteOn`, `isNoteOff`), `juce_audio_plugin_client_AU_1.mm` (`CallHostBeatAndTempo`).
- [engine-events.md](engine-events.md) (task 1), [arpeggiator-voices.md](arpeggiator-voices.md) (the router), [arpeggiator-clock.md](arpeggiator-clock.md) (the tempo), [arpeggiator-steps.md](arpeggiator-steps.md) (Step Velocity), [legato-portamento.md](legato-portamento.md) (the bend and the pedal).
