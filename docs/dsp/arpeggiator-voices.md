# The arpeggiator into the voices, and the hand-offs

The arpeggiator (tasks 2–4) turns held keys into notes at exact samples. This page covers how those notes reach the voices: what sits between the keys and the `VoiceAllocator`, what happens when the arpeggiator is switched on or off while keys are held, where the hold pedal acts, and what to do with a note that is still sounding when the next one starts. It ends with what the engine, the parameters, the presets, the panel and the Rack module take from M1.6. This is M1.6 task 5, stage 1:

- **Theory:** notes as played notes; switching a note processor in a live stream without hanging notes; latch and the hold pedal; one note-off for every voice on a key; overruns.
- **Sylenth1:** what is known (AR16, AR17, F18), and what isn't.
- **The prototype** and **what it measured**, candidate by candidate.
- **Recommendations** for the project owner's decision, what the library needs in stage 2, and the hand-offs to M1.8, M1.9, M1.10, M1.11 and R1.

Read [arpeggiator.md](arpeggiator.md) (where an arpeggiator sits), [arpeggiator-clock.md](arpeggiator-clock.md) (steps and gate ends at exact samples, an external clock) and [arpeggiator-steps.md](arpeggiator-steps.md) (ties, Step Velocity, the arpeggiator off) first, and [legato-portamento.md](legato-portamento.md) and [voice-allocation.md](voice-allocation.md) for what the allocator does with the notes.

## Theory

### Played notes

An arpeggiator that sits *before* the voice allocator produces notes, not sound. If the allocator can't tell its notes from a player's, everything the allocator does applies to them unchanged: Polyphony and stealing, Mono Legato's key stack, portamento, velocity, and anything that follows a voice's pitch, such as filter keytracking. A tie is then just a note-on that arrives before the previous note's note-off, which is what a legato player does. The alternative, an arpeggiator that drives voices directly, has to re-implement each of those and drifts from them.

Two consequences need checking, though. First, "another key is held" now means *another arpeggiated note is sounding*. Normal portamento glides only while another key is held ([legato-portamento.md](legato-portamento.md)), so with the arpeggiator on, Normal glides only where notes overlap, at a tie. Slide glides everywhere. The other reading, the physical keys, would make Normal glide on every step whenever two keys are held, and never with one. Second, the allocator's note-off releases *every* voice on its key ([voice-allocation.md](voice-allocation.md)), so the arpeggiator must never start a key while an earlier note on that key is still waiting for its end. Task 4 met this for ties (a tied key played again continues as one note). This page looks for any other way it can happen.

### Switching a note processor in a live stream

Turning an arpeggiator on or off while keys are held changes who owns the notes that are sounding. Each switch has two halves:

- **What was sounding ends.** Switched on, the keys' own notes (the "dry" notes) must be released, including any the pedal holds, or they hang. Switched off, the arpeggiator's notes can be released at the switch or left to end at their own gates. If they are left, a key pressed again before that gate ends gets cut by the arpeggiator's late note-off, because one note-off ends every voice on the key.
- **What sounds next.** Switched on with keys held, the arpeggiator can join a clock that is already running (as ours is, for Step Velocity, task 4), restart its sequence at the switch, or wait for the next key after silence (as Mono Legato's switch does, K6). Switched off, the held keys can sound at once, or when next pressed.

Joining keeps the arpeggiator's notes on the grid its clock started at the first key, and leaves Step Velocity alone, but the first note waits for the next step. Restarting plays at once but moves the grid and Step Velocity's gate pattern. Waiting is silent while the keys stay down.

### Latch and the hold pedal

Many arpeggiators have a latch: released keys stay in the held set until new keys replace them. Hardware synths often let the sustain pedal act as that latch while the arpeggiator is on. Novation's manuals say so for the Nova ("the sustain pedal always latches the Arpeggiator while it is enabled. If the Arpeggiator is not enabled, the sustain pedal will act as a normal sustain") and the Bass Station II. The pedal can act at three places:

- **on the input keys** (a latch): a key released under the pedal stays in the held set until pedal-up, so the pattern plays on;
- **on the output notes**: the pedal goes to the allocator, which sustains each step's note past its gate. A key played again under the pedal takes a new voice, so the notes pile up, and the sequence still stops when the keys go up;
- **ignored** while the arpeggiator is on.

### Overruns

An untied note should end at or before the next onset: Gate is at most 100% of a step, and at 100% the note-off comes first at the shared sample (task 3). But a note can still be sounding at an onset it wasn't tied into, an *overrun*, in two ways:

- **A new sequence while the last note rings.** Each note ends at its gate even after its keys go up (task 3). A key pressed after silence starts a new sequence at the press (S7). If that press comes before the last note's gate end, the two overlap.
- **An external clock.** With ticks instead of a tempo, a gate end is estimated as Gate × the last interval after the tick (task 3). If the next tick comes early (jitter, a sudden speed-up), the note is still open when it arrives.

On another key, an overrun is a legato overlap the player never played: Mono Legato takes it as a slide, and Normal portamento glides. On the same key, the old note's late note-off ends the new note too.

## Sylenth1: what is known

The full table is in the inventory ([§9, The arpeggiator: what is known](../reference/sylenth1-features.md#the-arpeggiator-what-is-known): AR16, AR17, AR26; [§7](../reference/sylenth1-features.md#mono-legato-portamento-pitch-bend-and-the-hold-pedal): the pedal, K17–K19; [§3](../reference/sylenth1-features.md): F18). In short:

- **No dry signal.** The developer, asked for a dry/wet knob, pointed to Step Velocity as the way to keep a dry part. So with the arpeggiator on, the keys sound only through it.
- **The 303 tutorial** (Attack Magazine, 2015) is new evidence for played notes: one key held for two bars, Mode Step, holds on some steps. Then "click and highlight the button to the right of Mono Legato… As soon as you switch this on you can hear the effect of the hold steps activated in the arpeggiator section", and "To further reinforce the glide, turn the Portamento dial to halfway." So the holds are heard as slides only once Mono Legato is on (in poly a tie is a new voice), and with one key held, portamento glides into tied steps. With one key held there is no other physical key, so Normal's "another key held" must count the arpeggiator's own sounding notes. This holds if the tutorial's patch used Normal, the default; it names no mode. Neither article mentions the pedal, Polyphony or switching off.
- **The pedal:** nothing found on the arpeggiator and the pedal. The pedal itself is CC 64, and its history is §7's (v1.21's "Correct implementation of Midi CC's 64", v3.023's "Sustain pedal issue fixed").
- **The note limit:** v1.21 "Fixed arpeggiator note limit." What the limit is, is not said.
- **Not found:** what the switch does with keys held (AR16), where the pedal acts (AR17), and whether a new sequence ends the last one's ringing note (AR26, new).

## The prototype

[arp_voice_candidates.hpp](../../tests/dsp/sequencing/arp_voice_candidates.hpp) is a router between the keys and the real `VoiceAllocator`, around the library's `sequencing::Arpeggiator` (unchanged), with every candidate as a setting:

- **`ArpRouter`** takes the keys, the pedal and the on/off switch at sample offsets, plus the host's tempo (or an external clock's ticks), and writes the allocator's `VoiceEvent`s and Step Velocity's values into the caller's buffers.
  - The keys always reach the arpeggiator: Step Velocity runs with it off (task 4).
  - With the arpeggiator off, the keys and the pedal also go straight to the allocator.
  - The router splits the arpeggiator's block at each switch (and, while waiting for a key, where the held set empties). The arpeggiator doesn't depend on its block size, so the split changes nothing else.
  - At a shared sample the arpeggiator's events come before the router's own, so a gate end and a pedal-down at one sample release the note rather than sustain it.
- **The settings** (`RouterSettings`):
  - **the switch turned on**: join the running clock, restart at the switch, or wait for a key after silence. In every rule the dry notes end first: the allocator's pedal goes up, then each held key's note-off;
  - **the switch turned off**: release the arpeggiator's notes and let the held keys sound when next pressed; release them and sound the held keys at once (at their own velocities); or let the notes end at their gates, the keys sounding when next pressed. A released note's own end, when it comes, is dropped;
  - **the pedal while on**: a latch on the arpeggiator's keys (the allocator's pedal kept up), the allocator's pedal, or ignored. With the arpeggiator off the pedal always goes to the allocator, and a setting decides whether it also latches the arpeggiator's keys, which only Step Velocity hears;
  - **an overrun**: as sent; a same-key guard (a key started while its note is open: that note ended just before); or every overrun ended at the onset, before the ons, as Gate 100% does.
- **The restart is emulated** with the library's `reset()`, then the held keys pressed again in press order and the tempo sent again. Its side effects (Random's stream from its seed, Hold's velocity from the re-pressed keys) belong to the emulation.
- **The overrun check runs only where no step can tie.** A tie that continues on its key sends no event, so from the events alone it looks like an overrun. The arpeggiator itself knows its ties, so a library version has no such limit.
- **The renders** go through the real `VoiceAllocator` on `dsp::Voice`, as task 4's `LibraryStepEngine` does (Step Velocity on the engine's 2 ms ramp), with Polyphony, Mono Legato and portamento set. A pitch trace records, per sample, how far any held voice's pitch is from its key, which shows a glide.

Nothing in it allocates. The tests ([arp_voice_candidates_test.cpp](../../tests/dsp/sequencing/arp_voice_candidates_test.cpp), 14 cases, `[arp-voices]`) pin each candidate. The report ([arp_voice_report.cpp](../../tests/dsp/sequencing/arp_voice_report.cpp), hidden, `"[arp-voices-report]"`) prints the tables below, and the benchmark is `"[arp-voices]"` ([arp_voice_benchmark.cpp](../../tests/dsp/benchmarks/arp_voice_benchmark.cpp)).

Two baselines hold to the bit:

- **With the arpeggiator off, the router is the keys straight to the allocator.** The same audio, to the bit, under each pedal rule, at host blocks 1, 37 and 4096, with no allocation.
- **With it on, and no pedal or switch, the router sends the library's events**, at those blocks, in Up/Down, Random, Step and Chord with Octave 2, Wrap 5, Gate 100%, Swing, a hold and a rest. Every overrun rule gives the same events, since none occurs.

## What they measured

### 1. Played notes

**Polyphony** (Up over C3 E3 G3 at Gate 100%, release 0.3 s, 10 steps):

| Polyphony | note-ons | steals | most voices busy |
|---:|---:|---:|---:|
| 1 | 10 | 9 | 1 |
| 2 | 10 | 8 | 2 |
| 4 | 10 | 0 | 4 |
| 16 | 10 | 0 | 4 |

Each step's note is a new note. Below the release tail's depth it steals the oldest released voice, exactly as a key does.

**Which onsets glide.** This is the 303 tutorial's patch: Step mode, one key held, holds on steps 2 and 5 of 8, Gate 50%, Portamento 20 ms, over 16 steps. A note counts as gliding if, 24 samples after its onset, its voice is more than 0.05 semitone from its key.

| Voicing | Portamento | tied-into onsets that glide | other onsets that glide |
|---|---|---:|---:|
| Mono Legato | Normal | 4 of 4 | 0 of 11 |
| Mono Legato | Slide | 4 of 4 | 11 of 11 |
| poly | Normal | 4 of 4 | 0 of 11 |
| poly | Slide | 4 of 4 | 11 of 11 |

With the arpeggiator's notes as the allocator's "keys", Normal glides exactly into the tied steps, which is the tutorial's slide. Counted on the physical keys instead, one held key would never glide in Normal, and the tutorial's "reinforce the glide" would do nothing. With two or more keys held, every step would glide, as Slide does. In poly a tie is a new voice that glides from the tied note (Normal: the tied note is still down at the onset).

**Keys, velocities, keytrack.** In Step mode with transposes of +7, −12 and +24 and Velocity Step, each note-on carries the key plus its step's transpose and the step's velocity. In Mono Legato with Portamento 0 the voice's pitch is the note's key at every sample, and that is what keytrack follows (F18: the voice's pitch, the glide and the bend). So F18 (d) needs nothing more.

**Every key.** With all 128 keys held, Up plays 0 to 127 in order, with nothing dropped.

### 2. The switch turned on with keys held

C3, E3 and G3 held with the arpeggiator off (500 renders, the switch uniform over steps 1–5 after the press; Up, Gate 50%). In every rule the dry chord ends at the switch, before anything else there. The delay runs from the switch to the first arpeggiated note.

| Rule | first note: mean delay (samples) | max delay | on the first key's grid | Step Velocity as without the switch | notes in the 4 steps after |
|---|---:|---:|---:|---:|---:|
| join the running clock | 3075 | 5994 | 100% | 100% | 4.00 |
| restart at the switch | 0 | 0 | 0% | 0% | 4.00 |
| wait for a key after silence | none while held | – | – | 100% | 0.00 |

- **Join** waits for the clock's next step: half a step on average (62.5 ms at 1/16, 120 BPM), at most one step. Everything stays on the grid the first key set, and Step Velocity's values are those of the render without the switch, to the bit.
- **Restart** plays at the switch, but the grid moves by the switch's phase, and so does Step Velocity, whose gater pattern jumps mid-bar for anything routed from it.
- **Wait** keeps everything, but is silent until the chord is released and a key comes after silence (at 40000 in the test).

With the pedal down and the dry chord sustained, the switch sends the allocator's pedal-up first. Under each pedal rule the sustained notes are released at the switch and are silent 10 ms later. Under the output rule the pedal goes down again after them.

### 3. The switch turned off mid-sequence

Up over C3 E3 G3, a hold on step 3, Step+Key (500 renders): the switch uniform over steps 1–5, then one of the three keys lifted 50 samples after it and pressed again 0–6000 samples later.

| Rule | arpeggiated sound after the switch (mean samples) | held keys sound at the switch | a key pressed again cut short | notes left open | voices busy at the end |
|---|---:|---:|---:|---:|---:|
| release; keys when pressed | 0 | 0% | 0% | 0 | 0 |
| release; keys sound now | 0 | 100% | 0% | 0 | 0 |
| end at gates; keys when pressed | 1232 | 0% | 8.2% | 0 | 0 |

Ending at the gates lets the last note finish (1232 samples on average). In 8.2% of the renders, though, the key pressed again is the one still sounding, and the arpeggiator's late note-off ends it at once. Releasing at the switch never cuts a key. Sounding the keys at once keeps sound under a held chord with no gap. Neither leaves a note open or a voice busy.

### 4. The hold pedal

Up over C3 E3 G3; the pedal down at half a step, the keys up at step 10, the pedal up at step 14; release 10 ms.

| Rule | Polyphony | steps after the keys go up | most voices busy | steals | pedal events to the allocator | voices busy at the end |
|---|---:|---:|---:|---:|---:|---:|
| input (a latch) | 16 | 4 | 1 | 0 | 0 | 0 |
| input (a latch) | 4 | 4 | 1 | 0 | 0 | 0 |
| output (sustain) | 16 | 0 | 9 | 0 | 2 | 0 |
| output (sustain) | 4 | 0 | 4 | 5 | 2 | 0 |
| ignored | 16 | 0 | 1 | 0 | 0 | 0 |
| ignored | 4 | 0 | 1 | 0 | 0 | 0 |

- **The latch** plays on until pedal-up (4 more steps) with one voice at a time, as with the keys held. The allocator never sees the pedal.
- **Sustaining the output** stops the sequence when the keys go up. Every note under the pedal rings on, each in a new voice: 9 voices at Polyphony 16, and 5 steals at Polyphony 4. The pattern's notes smear into a cluster.
- **Ignoring** it loses the pedal altogether while the arpeggiator is on.

None leaves a voice busy after pedal-up.

**The latch with the arpeggiator off.** C3 is pressed and released under the pedal, then E3 pressed at 9000. The allocator's events are the same either way, since the pedal sustains the dry C3 as it does today. Only Step Velocity differs:

- With the latch, C3 stays in the arpeggiator's set, so E3 joins C3's running sequence: the next step is at 12100.
- Without it, E3 is a key after silence and restarts the sequence at its press: the next step is at 15000.

The latch keeps the gater's pattern going under sustained notes, as it does under held ones. It also means that switching on under the pedal arpeggiates the sustained keys.

### 5. A note still open at an onset it wasn't tied into

**The internal clock.** 800 random patches (random Mode, Octave, Wrap, Gate 0–100%, Swing 0–200, velocity mode, rests and transposes; four keys pressed and released at random):

- **No note-on ever came for a key whose note was open:** 0 of 11,899 notes with holds, 0 of 11,432 without.
- **4 of the 11,432 notes without holds were open at an onset they weren't tied into.** All four are the same case: a key after silence starting a new sequence before the last note's gate end.

That case, set up deliberately (Up, Gate 50%; C3 pressed at 0 and lifted at 100, so its note ends at 3000; E3 pressed at d):

| d | Voicing (Normal, 20 ms) | as is: C3 open at E3's onset | E3 glides | ended at the onset: E3 glides |
|---:|---|---:|---:|---:|
| 500 | Mono Legato | yes | yes | no |
| 500 | poly | yes | yes | no |
| 1500 | Mono Legato | yes | yes | no |
| 1500 | poly | yes | yes | no |
| 2900 | Mono Legato | yes | yes | no |
| 2900 | poly | yes | yes | no |
| 3100 | Mono Legato | no | no | no |
| 3100 | poly | no | no | no |

A player who lifts C3 and then presses E3 hears, through the arpeggiator as it is, a slide from C3 they never played legato. Without the arpeggiator the same keys don't glide. Pressing *C3* again within the gate is worse: the old C3's end at 3000 releases the new C3 too (a test pins it). Ending the old note at the new onset gives what the keys alone would give, at the cost of the old note's last part.

**External clocks** (64 ticks; Up, no holds). Here "open at the next tick" means a note whose estimated end (Gate × the last interval) falls after a tick that came early. On the same key, the allocator's next note-off ends both notes, and the next column gives the share of the new note's own length lost. Under the rule that ends overruns at the onset, none is left in any row.

| Ticks | keys | Gate | notes | open at the next tick | its own key started again | length lost (mean) |
|---|---|---:|---:|---:|---:|---:|
| steady | C3 or C3 E3 G3 | 50% or 90% | 64 | 0 | 0 | – |
| jittered ±10% | C3 | 90% | 64 | 3 | 3 | 92.2% |
| jittered ±10% | C3 E3 G3 | 90% | 64 | 3 | 0 | – |
| speeding up 120→240 BPM over 64 ticks | any | any | 64 | 0 | 0 | – |
| slowing down 240→120 BPM | C3 | 90% | 64 | 1 | 1 | 11.1% |
| slowing down 240→120 BPM | C3 E3 G3 | 90% | 64 | 1 | 0 | – |
| a step 120→240 BPM at tick 32 | C3 | 90% | 64 | 1 | 1 | 11.1% |
| a step 120→240 BPM at tick 32 | C3 E3 G3 | 90% | 64 | 1 | 0 | – |
| (every case at Gate 50%) | | 50% | 64 | 0 | 0 | – |

A smooth speed-up of 1.5% a tick never overruns at Gate 90%: the gate's 10% margin absorbs it. Jitter and steps do, and on one key the new note loses almost all of itself. With three keys, the overrun is a legato overlap. In Mono Legato (C3 E3 G3, Gate 90%, Normal 20 ms) that overlap is a glide: 3 notes glide under jitter, and 1 each under the slow-down and the step. Ending overruns at the onset leaves 0 in every case.

The same-key guard alone fixes the lost notes but not the overlaps. Ending every overrun at the onset fixes both, and it is the rule Gate 100% already follows.

### 6. Voice events in one host block

The engine (M1.8) needs a fixed buffer for the arpeggiator's events. Each note is one on and one off, so a block holds at most 2 × (notes a step) × (steps starting in it) + the notes already sounding at its start (at most 256). A block of n samples has at most ⌈n / L_min⌉ + 1 step starts, with L_min the shortest step (half a step under Swing 200). Measured with the library's arpeggiator over 40 blocks (Gate 50%):

| Keys | Mode | Time | BPM | step (samples) | block | most events in a block | bound |
|---:|---|---|---:|---:|---:|---:|---:|
| 3 | Up | 1/16 | 120 | 6000 | 512 | 1 | 6 |
| 3 | Up | 1/16 | 120 | 6000 | 4096 | 2 | 6 |
| 10 | Chord | 1/16 | 120 | 6000 | 512 | 10 | 60 |
| 10 | Chord | 1/16 | 120 | 6000 | 4096 | 20 | 60 |
| 10 | Chord | 1/64, Swing 200 | 300 | 600 | 512 | 30 | 80 |
| 10 | Chord | 1/64, Swing 200 | 300 | 600 | 4096 | 150 | 320 |
| 128 | Chord | 1/64 | 300 | 600 | 512 | 256 | 768 |
| 128 | Chord | 1/64 | 300 | 600 | 4096 | 1792 | 2304 |
| 128 | Chord | 1/64, Swing 200 | 999 | 180.2 | 512 | 896 | 2048 |
| 128 | Chord | 1/64, Swing 200 | 999 | 180.2 | 4096 | 6016 | 12288 |

The bound holds in every row. A whole host block of 4096 at the extreme needs 12,288 entries. Pieces of at most 64 samples need only 2 × 128 × (⌈64 / L_min⌉ + 1) + 256 entries, which a 2048-entry buffer covers for any L_min of 11 samples or more. The router's own events at a switch (at most 256 note-offs, 128 note-ons and two pedal events) come on top. Dropped events are counted, never silent, and every test requires 0.

### Deliberate breaks

Fourteen single edits to the prototype, each built and run alone against the tests:

| Mutation | caught |
|---|---|
| switched on, the dry notes not released | yes |
| join restarting the sequence | yes |
| wait playing at once | yes |
| released notes' own ends not dropped | yes |
| no latch | yes |
| output: the pedal kept from the allocator | yes |
| an overrun ended without dropping its own end | after a test was strengthened |
| the router's events before the arpeggiator's at a shared sample | yes |
| switched on, the allocator's pedal left down | after a test was strengthened |
| keys sounding at the switch without their velocities | after a test was strengthened |
| a restart without the tempo sent again | after a test was strengthened |
| pedal-up keeping the latched keys | yes |
| the same-key guard off | yes |
| switched off, the arpeggiator playing on | yes |

All 14 are caught. Four survived their first run:

- **An overrun ended without dropping its own end** sent a second, harmless note-off later. A check now requires one note-off per note.
- **The allocator's pedal left down at switch-on** is harmless under the latch and under ignored, because the pedal-up sent right after releases the notes anyway. Under output it leaves the dry chord sustained, so the case now covers output.
- **Keys sounding without their velocities** went unnoticed because no check read the velocity. The case now checks each key's velocity.
- **A restart without the tempo** was invisible at 120 BPM, which is also the arpeggiator's default. A case at 100 BPM now pins it.

### CPU

`tools/bench.sh "[arp-voices]"`, three runs, medians ([baselines](../performance/baselines.md#2026-11-28-m16-into-the-voices-stage-1)). A 512-sample block with a step every 24 samples (Time 0.5 ms with Sync off) and three keys:

| Benchmark | ns a block |
|---|---:|
| the library's arpeggiator alone | 2,361 |
| the router, arpeggiator on, overruns as is | 4,524 |
| the router, arpeggiator on, the same-key guard | 4,448 |
| the router, arpeggiator on, overruns ended at the onset | 4,657 |
| the router, arpeggiator off (keys through, Step Velocity) | 1,488 |

- **The router's bookkeeping** costs about 2.2 µs a block at 21 steps a block, about 100 ns an onset, with the rule's own cost within the noise. Most of that is the prototype's scan of all 128 keys at every onset. A library version scans only the notes sounding, as `Arpeggiator` already does. At 1/16 and 120 BPM a block has at most one step, so the cost is tens of nanoseconds. Next to 16 voices (about 118 µs a block, task 4), it is under 2% even at this rate.
- **With the arpeggiator off** the router passes the keys through and runs the clock for Step Velocity: 1.5 µs a block at this extreme rate.

## Recommendations

*Stage 1's recommendations, as written. Where only the demo can settle a question, the recommendation is the working hypothesis, and the measurement is what makes it the safer default. Chosen by the project owner on 2026-11-28, every one ([The decision](#the-decision)).*

| # | Question | Recommendation | Why | Alternatives | Settled by |
|---|---|---|---|---|---|
| 1 | **The notes in the voices** | **Played notes, unchanged**: the arpeggiator's `VoiceEvent`s go into `VoiceAllocator` as keys do. Normal portamento's "another key held" is the allocator's own: **the arpeggiator's sounding notes**. A tie stays a legato overlap. | Polyphony and stealing, Mono Legato, both portamento modes, velocity and keytrack apply with no new code (§1). Normal then glides exactly into tied steps (4 of 4, 0 of 11 others), which is the 303 tutorial's slide with one key held. On the physical keys it would never glide with one key, and with two it would glide on every step. | Normal counting the physical keys (an allocator change). | AR17, F18 |
| 2 | **Where the routing lives** | **A new plain-C++ piece in `libs/dsp`, `sequencing::ArpRouter`** (name open): the keys, the pedal and the on/off switch at samples in; the allocator's events and Step Velocity's values out; it owns the `Arpeggiator`, splits its block at a switch, and applies recommendations 3–6. | It keeps the engine thin (M1.8) and testable without JUCE, and every rule here is about notes, not audio. The R1 module drives `Arpeggiator` directly (no pedal, no allocator). | The rules in M1.8's engine; in `Arpeggiator` itself. | (ours) |
| 3 | **Switched on with keys held** | **The dry notes end at the switch** (the allocator's pedal up first, then each held key's note-off). The arpeggiator then **joins its running clock**: its first note at the clock's next step. | Step Velocity runs on its clock with the arpeggiator off (task 4), so joining leaves the gater's pattern, and every note's grid, as they were (100%). Restarting moves both (0% unchanged), and waiting is silent while the chord is held. The cost is up to a step's delay (half a step on average). | Restart at the switch (no delay; needs a library `restart()`); wait for a key after silence (K6's rule). | AR16 |
| 4 | **Switched off** | **The arpeggiator's sounding notes are released at the switch** (their own ends dropped), and **the held keys sound when next pressed**, as Mono Legato's switch does (K6). | Releasing never cuts a key pressed again (0% against 8.2% when notes end at their gates) and leaves nothing open. Waiting for a press matches K6, decided for the same kind of switch. | The held keys sound at once (no gap, also 0% cut); the notes end at their gates. | AR16 |
| 5 | **The hold pedal** | **On the input keys (a latch) while the arpeggiator is on**: a key released under the pedal stays in the held set until pedal-up, and the allocator's pedal is kept up. **With the arpeggiator off**, the pedal sustains as today and also latches the arpeggiator's keys, so Step Velocity follows the sustained notes, and switching on under the pedal arpeggiates them. | The latch plays on with one voice at a time (4 steps after the keys, 1 voice), where sustaining the output smears the pattern into a cluster (9 voices, 5 steals at Polyphony 4) and still stops it. It is the hardware convention (Novation). | Output (sustain); ignored. With the arpeggiator off: no latch, so Step Velocity restarts at a key after the sustained ones. | AR17 |
| 6 | **A note still open at an onset it wasn't tied into** | **`Arpeggiator` ends it at that onset, before the step's note-ons**, as Gate 100% already does: any untied note whose end lies past the onset, whether from the last sequence (a key after silence) or from an external clock's estimate. | It removes the slides nobody played (a key after silence within the last gate glides from the old note in Mono Legato and in poly Normal) and the lost notes (the same key after silence loses the new note at the old end; under jitter, 92% of its length). The internal clock's steady state never overruns (0 of 11,432 notes outside that case), so nothing else changes. | The same-key guard only (fixes the lost notes, not the overlaps); as is. | AR26 (new); R1 for the external clock |
| 7 | **The event buffer** (M1.8) | **The engine calls the router in pieces of at most 64 samples with a buffer of 2048 events**, which the bound covers for any step of 22 samples or more under Swing 200 (11 samples at the shortest). **M1.9's shortest Time must keep that**, at the lowest sample rate the plugin runs at. | The bound is exact and the measured worst cases sit under it. Pieces keep the buffer small whatever the host's block, and the output doesn't depend on the split. | A buffer sized for the host's largest block (12,288 at the extreme). | (ours) |

### What the library needs (stage 2)

- **`sequencing::ArpRouter`** (recommendation 2), from the prototype's `ArpRouter` in its decided settings: the keys, pedal and switch events; the dry notes; the latch; the switch's rules; the merge at a shared sample (the arpeggiator's events first).
- **`Arpeggiator`** ends an untied note at an onset it overruns, before the ons (recommendation 6). That means a check of the sounding notes at each step, with tied notes left to task 4's rules. Today's renders are unchanged wherever nothing overruns.
- **Tests first:**
  - the router bit for bit the prototype's events in its decided settings, at host blocks of 1, 37 and 4096, with no allocation;
  - with the arpeggiator off, the router is the keys straight to the allocator, to the bit;
  - with it on, and no pedal or switch, the router sends the library's events (and today's library events wherever nothing overruns);
  - the overrun cases, which are now the library's, with the overrun check no longer limited to patches without ties;
  - the cases above, and the deliberate breaks.
- **CPU:** the router's bookkeeping a few reads per event, not a 128-key scan per onset.

### What this pushes on

- **M1.8 (the engine):**
  - MIDI goes to the router: the keys and CC 64 always, the on/off switch as an event at its sample (from the parameter, sample-accurate). Pitch bend, Polyphony and Mono Legato go to the allocator directly, merged by sample.
  - The tempo is reported with each block (task 3). There is no transport: the arpeggiator reads no song position (S7).
  - Step Velocity's values go to the engine's `ControllerRamp` (task 4).
  - The router is called in pieces of at most 64 samples with a 2048-event buffer (recommendation 7), and the tests require 0 dropped.
  - All Notes Off (CC 123) clears the router's keys and latch and releases the arpeggiator's notes, as switching off does, then the allocator's. *Built in M1.8 task 2 as `RouterInput::allNotesOff` ([below](#later-all-notes-off-m18-task-2)).*
- **M1.9 (the parameters):**
  - **Mode** (the 10, in the menu's order; persisted by the registry's keys, `"up"` … `"chord"`) and **Velocity** (Key, Hold, Step, Step + Key, Step + Hold);
  - **Time**: the synced list from 1/1 to 1/64 with T and D, and an ms range with Sync off (S4) whose shortest step keeps recommendation 7's bound;
  - **Gate** 0–100% to 0.01; **Swing** 0–200 to 0.01; **Octave** 1–4; **Wrap** 0–16, shown as "-" at 0; **on/off**;
  - the **48 step parameters**: Transpose −24 to +24; Velocity 0–127, "-" at 0; Hold.
  - **Recommended:** every one host-automatable (the developer's "all its controls"), with no default CC (the manual's map has no arpeggiator control).
  - **Mode differs from M1.5's menus.** It is a performance control, so make it an automatable choice with a fixed capacity, Phase 2's modes appended after the 10 so recorded automation never moves. The alternative is M1.5's rule: preset state by key, not automatable.
  - The switch is applied at its sample, under recommendations 3 and 4.
- **M1.10 (presets):**
  - every parameter above is saved, Mode and Velocity by key;
  - the page shown isn't saved (AR19);
  - the panel menu's **Copy and Paste** carry Mode, Velocity, Octave, Wrap, Time, Swing, Gate and the 16 steps, not the on/off checkbox (ours; AR20 asks);
  - **Init** sets every step to Transpose 0, Velocity 127 and Hold off, and the controls to the init patch's values;
  - **Lock** is v3's locking (M1.9, AL7).
- **M1.11 (the panel):**
  - the checkbox on the LCD, as for the effects;
  - Mode and Velocity menus; Octave and Wrap steppers (Wrap's "-"); Time, Swing and Gate knobs;
  - the 16 steps in **two pages of 8** with a page menu (AR19), each with Transpose, Velocity ("-" at 0) and Hold (a tie mark);
  - a **panel menu with Copy, Paste, Init and Lock** in place of the manual's C and P (AR20).
- **R1 (the Rack module):**
  - **Clock and reset** inputs become `ArpInput::ticks` and `resets`: a tick at each rising edge (Rack's Schmitt-trigger convention), at its sample;
  - **polyphonic gate and V/Oct in** become keys: a channel's gate rising is a press at round(12 × V) + 60, falling is a release, with velocity from an optional 0–10 V input;
  - **out:** a gate (10 V while a note sounds, with a one-sample low where an off and an on share a sample, so a retrigger shows), V/Oct and velocity of the newest note, and Step Velocity at 0–10 V. Chord mode needs the outputs polyphonic, a channel per note (up to 16): a question for R1;
  - recommendation 6's overrun rule matters most here, where every clock is external.
  - The voltage and channel mapping stays plain C++, tested by Catch2.
- **The inventory:** AR16 and AR17 annotated, with the 303 tutorial in "what is known"; F18 (d) answered for ours; AR26 (a key after silence while the last note rings) new.

## The decision

Chosen by the project owner on 2026-11-28: every recommendation and the hand-offs (Decisions log).

- **The notes:** the arpeggiator's `VoiceEvent`s go into `VoiceAllocator` as played notes, unchanged. Normal portamento's "another key held" is the allocator's own, the arpeggiator's sounding notes. A tie stays a legato overlap.
- **Where:** a new `sequencing::ArpRouter` in `libs/dsp`. The keys, the pedal and the on/off switch go in at their samples, and the allocator's events and Step Velocity's values come out. It owns the `Arpeggiator`, splits its block at a switch, and at a shared sample sends the arpeggiator's events before the dry ones.
- **Switched on with keys held:** the allocator's pedal goes up first, then each held key's dry note is released. The arpeggiator **joins its running clock**, its first note at the clock's next step.
- **Switched off:** the arpeggiator's sounding notes are released at the switch (their own ends dropped), and **the held keys sound when next pressed**.
- **The pedal:** while the arpeggiator is on, **a latch on the input keys** (a key released under the pedal stays held until pedal-up), and the allocator's pedal stays up. With it off, the pedal sustains as today and also latches the arpeggiator's keys, so Step Velocity follows the sustained notes and switching on under the pedal arpeggiates them.
- **Overruns:** `Arpeggiator` ends any untied note whose end lies past an onset at that onset, before the step's note-ons, whether it comes from the last sequence or from an external clock's estimate.
- **The event buffer:** the engine calls the router in pieces of at most 64 samples with a 2048-event buffer, and M1.9's shortest Time must keep that bound at the lowest sample rate the plugin runs at.
- **Hand-offs:** as listed under [What this pushes on](#what-this-pushes-on), including Mode as an automatable choice with a fixed capacity (Phase 2's modes appended after the 10) and every arpeggiator control automatable with no default CC.

**The inventory:** AR16, AR17 and AR26 keep their hypotheses, and the demo settles them in M1.13.

## As built

Stage 2 (2026-11-28) built the decision in `libs/dsp`: [sequencing/arp_router.hpp](../../libs/dsp/include/anoesis/dsp/sequencing/arp_router.hpp) (new), and the overrun rule and `releaseNotes()` in [sequencing/arpeggiator.hpp](../../libs/dsp/include/anoesis/dsp/sequencing/arpeggiator.hpp). In its decided settings, the router's voice events, Step Velocity's values and the audio are the stage-1 prototype's, to the bit, wherever the prototype checked overruns (no step can tie). Nothing in it allocates. It isn't wired in yet: M1.8's engine feeds it MIDI and the switch, and calls it in pieces.

### The structure

- **The inputs:** `RouterInput` (a key, the pedal, the arpeggiator's switch) and `RouterEvent` (an offset, the kind, `on`, a key and a velocity), sorted by offset. An offset past the block counts as its last sample.
- **`ArpRouter(seed)`:**
  - `setPattern()`, `setSteps()` and `setClock()` go to the arpeggiator it owns. `setSteps()` ignores `enabled`, because the switch is the router's. `setSwitchAtReset()` is where `prepare()` and `reset()` put it; otherwise it moves only by switch events, at their samples.
  - `process(n, inputs, host, events, values)` returns `ArpWritten`, as `Arpeggiator::process()` does.
  - Its state per key is three flags: down, latched (released under the pedal, still held for the arpeggiator) and dry (sounding in the allocator as the key itself). Counts of latched and dry keys skip the 128-key scans at pedal-up and switch-on when there is nothing to find. It keeps no count of the arpeggiator's notes, which the arpeggiator already knows.
  - **The block in pieces:** a piece ends at each switch after its first sample. It also ends where its scratch would fill: each input's worst case is one key for the arpeggiator and one dry event, or every latched key at pedal-up. It also ends where a host list (the tempo, ticks or resets) would pass 64 entries. Inputs already handled at the sample where a piece ends are carried into the next piece, so the arpeggiator gets them at that sample. If a switch follows them there, the dry events among them go out before it.
  - **The merge:** the arpeggiator writes straight into the caller's buffer, and the piece's dry events (at most 512) are merged into it in place, from the back, the arpeggiator's first at a shared sample. The router holds about 37 KB, 10 KB of it the arpeggiator. The prototype's 8192-event scratch alone was 196 KB.
  - `pieceSamples` (64) and `pieceEvents` (2048) are recommendation 7's piece and room, for the engine.
- **`Arpeggiator`:**
  - **Overruns:** at a step that plays notes, every sounding note that isn't due here as a tie ends before the step's note-ons, lowest key first.
  - **`releaseNotes(offset, out)`:** every sounding note ends now, in key order, and its own end is dropped. The sequence, the clock and Step Velocity run on.

Everything is `noexcept`, with fixed sizes, no allocation, no exceptions, RTTI or OS calls.

### What differs from the prototype, and why

- **The overrun check is the arpeggiator's, with ties.** The prototype's router could check only where no step can tie, because a tie that continues sends no event. The arpeggiator knows its ties. A tie due at the onset continues or ends after the ons (task 4). Any other note still sounding is an overrun, including a tie from the last sequence whose next onset never came, since it wasn't tied into this one. A case pins this with ties possible.
- **A fix to the prototype: an input at a switch's sample, listed before the switch.** The prototype handled it in the piece that ended at the switch. The arpeggiator never got the key, because it drops a key at its block's end, and a dry note-on went out after the switch's note-off for it, so the note hung. The prototype now handles such inputs in the next piece, and its dry events go out before the switch. The library carries them over. None of the stage-1 tests' scripts had one, and they pass as before.
- **Only the decided rules:** join; released, and the keys when pressed; the latch, also while off. The router has no counters.
- **An equivalent rule: the arpeggiator's events first at a shared sample.** Under the decided rules a piece never holds both arpeggiator events and dry events. With the switch on there are no dry events (the allocator's pedal stays up). With it off the arpeggiator writes no notes (its notes were released at the switch). So the order can't be heard yet. It is kept for M1.8's inputs (All Notes Off), and its deliberate break below is equivalent.

### What changes for tasks 3 and 4, and for stage 1

- **The task-3 and task-4 prototypes take the overrun rule as an option** (`ClockSettings::endOverruns` and `StepSettings::endOverruns`). It is off for their stage-1 figures and on in the library comparisons, and every task-3 and task-4 comparison holds to the bit with it. Two overran. One was task 3's external clock under Swing 100, where a swung note's estimated gate passed an early tick after a reset. The other was task 4's busy script: a key after silence within an on-beat note's gate of 1.3 steps, at Swing 120.
- **Three of stage 1's candidate tests** pinned the overruns the library no longer makes: a key after silence, the same key, and an external clock. They now pin that every rule renders alike with none left, and the report's section 5 prints 0. Stage 1's figures above were measured at fc61cc2.

### Tests (stage 2)

[arp_router_test.cpp](../../tests/dsp/sequencing/arp_router_test.cpp), 11 cases (`[arp-router]`), with the prototype's `render()`, which now takes either router:

- **Bit for bit the prototype** in its decided settings, on 10 scripts: the busy script, with the switch on and off at the start; Chord at Gate 100% with switches at a step and at a 4096 block's edge, and the pedal; inputs at a switch's sample in both orders; keys after silence, poly and in Mono Legato with Normal portamento; an external clock that speeds up, one key and three; Random in Step+Key with rests through the gater; and every key held. The events, the values and the audio, at host blocks 1, 37 and 4096 (the audio at 37), with no allocation and nothing dropped.
- **With the switch off**, the keys straight to the allocator, to the bit, poly and Mono Legato, under the pedal. **With it on**, and no pedal or switch, the arpeggiator's own events, in Up, Chord and Random.
- **Each rule on its own:** switched on, the pedal up, then the dry notes' offs in key order, then the first note at the running clock's next step. Switched off, the notes' offs in key order and the allocator's pedal down, then a key sounding only when pressed again, at its velocity. An input at a switch's sample, in each order. The latch, on and with the switch off then on. `setSteps()` leaving the switch alone.
- **The overrun rule in `Arpeggiator`:** a key after silence; the same key keeping its new note; with ties possible (a tie from the last sequence ending, one within a sequence continuing); two overruns ending in key order where they sound in another; an external clock's early ticks.
- **Any block and input count:** 1000 key events in one block, and 300 ticks in one block, each the same at host blocks 1 and 4096, nothing dropped; an offset past the block.
- **The bound:** every key in Chord, a 22-sample step at Swing 200, in 64-sample pieces: at most 2048 events, nothing dropped.

**Red first, in part.** The router's header and its tests were written together, so no router case was seen failing before the code existed. The deliberate breaks below are the evidence that each case can fail. The overrun rule did go in under the existing suites: five of their cases failed, which showed where the old renders overran. They were then handled as described above.

**Deliberate breaks:** 22 single edits to the library, each built and run alone against the router's, the step sequencer's, the clock's and the stage-1 router's suites:

| Mutation | caught |
|---|---|
| no overrun rule | yes |
| the overrun rule ending ties due at the onset | yes |
| overruns ended in the order they sound | after a test was strengthened |
| overruns ended only where the step isn't tied | yes |
| `releaseNotes()` writing nothing | yes |
| switched on, the dry notes kept | yes |
| switched on, the allocator's pedal left down | yes |
| switched off, the allocator's pedal left up | yes |
| no latch | yes |
| the latch only while on | yes |
| the keys kept from the arpeggiator while off | yes |
| the dry events first at a shared sample | no: equivalent (above) |
| no carry-over at a piece's end | yes |
| the inputs before a switch not sent before it | yes |
| an offset past the block clamped to the block's end | yes |
| no limit for the host lists | yes |
| no split when the scratch would fill | after a test was strengthened |
| Step Velocity's offsets not re-based | yes |
| the arpeggiator's offsets not re-based | yes |
| `setSteps()` taking `enabled` | after a test was strengthened |
| pedal-up keeping the latched keys | yes |
| a dry note's velocity changed | yes |

21 are caught, and one is equivalent. Three survived their first run:
- **The overruns' order.** Only a tie can make the sounding list differ from key order: a continued note keeps its place and the new one goes after it. A Chord case with a tie now does that.
- **The split when full.** The case also sent 300 ticks, which split the block every 64 ticks, so no piece filled. The keys and the ticks are now separate cases.
- **`setSteps()` taking `enabled`.** Every render set the steps before `prepare()`, which puts the switch back. A case now calls `setSteps()` with `enabled` off after `prepare()`.

### CPU (stage 2)

`tools/bench.sh "[arp-voices]"`, three runs, medians ([baselines](../performance/baselines.md#2026-11-28-m16-into-the-voices-as-built)). The prototype runs again beside the library in the same build. A 512-sample block with a step every 24 samples and three keys held:

| Benchmark | ns |
|---|---:|
| the library's arpeggiator alone | 2,319 |
| the prototype router, arpeggiator on, overruns ended at the onset | 4,575 |
| the library router, arpeggiator on | 2,267 |
| the prototype router, arpeggiator off (keys through, Step Velocity) | 1,484 |
| the library router, arpeggiator off | 1,441 |

- **The library router costs nothing measurable over the arpeggiator alone** (2,267 against 2,319, within the runs' spread). It does no work per onset: it doesn't scan the keys, and the overrun check reads only the notes sounding.
- **Against the prototype** it saves about 2.3 µs a block at this rate, the 128-key scan per onset.

### Later: MIDI channels (M1.8 task 2)

With per-channel notes (the project owner, 2026-12-03, [engine-midi.md](engine-midi.md#the-decision)), `RouterEvent::channel` (0–15, clamped; 0 by default) is a key's MIDI channel:
- **Dry notes** carry their channel to the allocator, and a note-off ends only its own channel's note. Switching on releases each dry note on its channel, in key order and then channel order.
- **The arpeggiator's key is held while any channel holds it**: a second channel's note-on is a re-press, and only the last channel's note-off releases the key (or latches it under the pedal). Its own notes are on channel 0; they never sound beside dry notes, since the switch releases one set before the other starts. (The engine relabels each router's events to the router's channel, below.)
- **The pedal and the switch act on every channel.**
- **The engine runs one router per channel** (the project owner's revision, [engine-midi.md](engine-midi.md#revised-everything-per-channel)): each gets the switch and only its own channel's keys, pedal and All Notes Off, and its events are relabelled to its channel. So the engine never uses the two rules above across channels; they stand for a host with one router for every channel.
- One channel is unchanged to the bit (every earlier case passes, the bit-for-bit comparison with the prototype included). The new cases in [arp_router_test.cpp](../../tests/dsp/sequencing/arp_router_test.cpp) (`[channels]`): dry notes on their channels and released on them at the switch; two channels on one key as one channel re-pressed; the latch once no channel holds a key. The router's cost is as before (2,313 ns a block with the arpeggiator on, 1,398 off; three runs, medians).
- **The room** (4 × 128 dry events and 4 × 128 keys per piece at one sample) was sized for one channel's keys pressed and released at one sample. Sixteen channels can exceed it; past it, events are dropped and counted, as before. It is unchanged (no controller sends 512 notes at one sample); MPE (Phase 2) should revisit it.

### Later: All Notes Off (M1.8 task 2)

`RouterInput::allNotesOff` is task 5's rule (recommendation 6), as M1.8 task 2 built it ([engine-midi.md](engine-midi.md#as-built)):
- every key held is released on its channel, channel by channel and in key order within each (a dry note ends; an arpeggiator key is released, or latched while the pedal is down);
- the pedal goes up: the latch is released, and with the switch off the allocator's sustain;
- with the arpeggiator on, its notes end at once and it joins its running clock with no keys (the switch off and on again);
- if the pedal was down, it goes down again, so it sustains what is played next.

Like the switch, it takes effect at a piece's first sample, after the inputs before it at its sample. The engine sends it for CC 120 and CC 123. Three cases (`[all-notes-off]`): it equals the stage-1 prototype's emulation (those inputs at its sample), to the event, with keys on three channels, a latch and the pedal down, and every note ends at its sample; switched off, it ends the dry notes channel by channel and lifts, then restores, the allocator's sustain; with nothing held it changes nothing.

## Tests

- [arp_voice_candidates_test.cpp](../../tests/dsp/sequencing/arp_voice_candidates_test.cpp): the 14 cases above (`[arp-voices]`).
- [arp_voice_report.cpp](../../tests/dsp/sequencing/arp_voice_report.cpp): the tables (`"[arp-voices-report]"`, hidden).
- [arp_voice_benchmark.cpp](../../tests/dsp/benchmarks/arp_voice_benchmark.cpp): CPU (`"[arp-voices]"`, a `[!benchmark]`), the prototype and, since stage 2, the library router.
- [arp_router_test.cpp](../../tests/dsp/sequencing/arp_router_test.cpp) (stage 2): the router and the overrun rule as built, 11 cases (`[arp-router]`).

## References

- *Sylenth1 User Manual* v2.5 (LennarDigital, 2015), pp. 20–22 (the arpeggiator), 29 (Mono Legato and portamento), 31–32 (the default CCs).
- Attack Magazine, [303-Style Arpeggiator in Sylenth](https://www.attackmagazine.com/technique/synth-secrets/tb-303-acid-arpeggiator-sylenth/) (12 Mar 2015), steps 3 and 5: the holds heard once Mono Legato is on, Portamento to "reinforce the glide"; and [Vintage Arpeggio in Sylenth](https://www.attackmagazine.com/technique/synth-secrets/vintage-arpeggio-in-sylenth/) (17 Jun 2015): the checkbox.
- The developer on the dry/wet question and Step Velocity: KVR [t=236247](https://www.kvraudio.com/forum/viewtopic.php?p=3367390) (2008) and t=251340 (2009), as cited in [arpeggiator.md](arpeggiator.md#references).
- The pedal as an arpeggiator latch, for the convention only: Novation's [Nova manual](https://www.manualslib.com/manual/741389/Novation-Nova.html?page=49) ("the sustain pedal always latches the Arpeggiator while it is enabled") and [Bass Station II: sustain pedal behaviour using the Arp](https://support.novationmusic.com/hc/de/articles/207561445-Sustain-pedal-behaviour-using-the-Arp-on-Bass-Station-II).
