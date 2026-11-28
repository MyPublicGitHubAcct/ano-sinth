# The step sequencer, velocity and Step Velocity

The arpeggiator's step sequencer gives each of 16 steps a **transpose**, a **velocity** and a **Hold**. The arpeggiator reads them at its steps: a velocity of "-" is a rest, a Hold is a tie into the next step, and five **velocity modes** decide how loud each note is. The same steps also make **Step Velocity**, a global modulation source that runs with the arpeggiator on or off: the manual's gater. This page covers M1.6 task 4, stage 1:

- **Theory:** which step a clock step reads; what a rest does to the pattern; ties, and why one onto the same key needs care; velocity modes and mixing two velocities; a step sequencer as a modulation source (its shape, its edges, what clocks it).
- **Sylenth1:** what is known about the steps, the velocity modes and Step Velocity, and what isn't.
- **The prototype** and **what it measured**, candidate by candidate.
- **Recommendations** for the project owner's decision, what the library needs in stage 2, and what this pushes on to later tasks.

Read [arpeggiator.md](arpeggiator.md) (where the step sequencer sits), [arpeggiator-pattern.md](arpeggiator-pattern.md) (Wrap and the step modes' position) and [arpeggiator-clock.md](arpeggiator-clock.md) (steps and gate ends at exact samples) first, and [modulation-sources.md](modulation-sources.md#the-decision) for Step Velocity's stand-in.

## Theory

### Which step a clock step reads

The clock counts steps from the sequence's start (k = 0, 1, 2, …). The pattern turns k into notes. In the step modes (Step and Chord) the pattern's position *is* the step: position p reads step p's transpose, and Wrap restarts the position every N steps (task 2). The note modes (Up, Down, …) walk the held keys, so their position counts notes in the cycle, not steps.

A step's velocity and Hold need an index too, and there are two natural ones:

- **the pattern's own count, restarted by Wrap**: the step modes' position, used in every mode. A Wrap of 8 makes an 8-step loop of velocities and ties in Up as well as in Step.
- **the clock's step modulo 16**, whatever Wrap says. The velocity row always runs over 16 steps, and Wrap shortens only the notes.

In the step modes the first keeps a step's transpose, velocity and Hold together. The second splits them as soon as Wrap is below 16.

### A rest

A rest takes its step's time and plays nothing. In the step modes there is nothing more to say, since the step is the pattern's position. In a note mode with step velocities, a rest can either **consume** the note that step would have played (one counter drives both; the pattern moves on) or **keep** it (the pattern waits, and the next played step plays it). Consuming keeps the notes locked to the steps: with Wrap 8, the output repeats every 8 steps. Keeping makes sure every key is heard, but the notes slide against the step row, and the output repeats far less often.

### Ties

A tie (Hold) means that the note gets no note-off at its gate. It runs into the next step, and the next note overlaps it. The order of the two events at the next onset decides what a mono voice does with them. If the **next note's on comes first**, a Mono Legato voice sees a key pressed while another is held: a legato change with no new attack, which glides under portamento (the 303's slide). If the **tied note's off comes first**, it is a retrigger, which is what Gate 100% already does (task 3).

Two cases need a rule of their own:

- **A tie onto the same key.** The next step plays the key that is already sounding. An on and then an off for the same key would ask the allocator to start a second voice and then release *every* voice on that key, the new one too ([voice-allocation.md](voice-allocation.md)). So the sound would stop. The tied note has to **continue**: no events at all, just a later end.
- **A tie into a rest.** The note can end at the rest's onset (the rest is silent), at the rest's own gate end, or carry on across the rest into the next played note.

### Velocity modes, and mixing two velocities

Key gives each note its key's velocity. Hold gives every note one velocity, from the last key. Step gives each note its step's velocity. The mixed modes combine a key's (or Hold's) velocity a with the step's s (both 1–127):

| Mix | formula | a step at 127 | a soft key under a soft step |
|---|---|---|---|
| product | a × s / 127 | leaves the key as it is | softer still (64 × 32 → 16) |
| mean | (a + s) / 2 | lifts the key halfway to 127 | in between (64, 32 → 48) |
| minimum | min(a, s) | leaves the key as it is | the softer of the two (32) |

The product is the usual reading of "scaled by": the step is a gain on the key. The minimum keeps a key's velocity up to the step and clips it there, so keys above the step all play at one velocity.

### A step sequencer as a modulation source

The step row is also a signal: a value per step. [arpeggiator.md](arpeggiator.md#a-step-sequencer-as-a-modulation-source) introduces three questions:

- **The shape.** The value can last the whole step, or only the step's gate and then drop to 0 (a held step running on to the next onset). Only the gate shape gates a sustained sound by itself, and only the gate shape gives a Hold something to change.
- **The edges.** A gain that jumps clicks: the audio is multiplied by a step function. A short linear ramp removes most of the click and softens the gate. A ramp that starts from where the value stands, read at absolute samples, is M1.5's controller ramp. Its two ends still bound it, so the voices' skip test stays exact.
- **What clocks it.** The arpeggiator's own clock, started at a key, even with the arpeggiator off; that clock running on after the keys go up; restarted at every key; or free-running from reset. With the arpeggiator on, only a clock that follows the arpeggiator's sequence keeps the source's edges on the notes'.

## Sylenth1: what is known

The full table, with sources and ratings, is in the inventory: [§9, The arpeggiator: what is known](../reference/sylenth1-features.md#the-arpeggiator-what-is-known) (AR11–AR13, AR18, AR25) and [§6](../reference/sylenth1-features.md#the-sources-in-detail) (M23). In short:

- **The steps** (the manual, pp. 21–22, and the v2.x preset template): 16 steps, each a Transpose (−24 to +24, "used only when the arpeggiator Mode is set to Step Seq or Step Chord"), a Velocity (0–127; "If Velocity is set to "-", the note will not be played at all") and a Hold ("The length of each note can furthermore be extended using the Hold buttons. These can be used to create portamento sliding effects for example"). The demo's panel shows a held step as an arrow and velocities as plain integers. No "-" step appeared in either preset the project owner captured, so whether "-" is 0 is still a hypothesis (AR12).
- **When the steps are used.** The developer, 2008: "The arp does not need the step values (it will only use the step sequencer if the Arp Mode is set to step and/or the Arp Velocity is set to Step (+ Key/Hold)." That is the only statement on where rests and holds apply.
- **The velocity modes** (the manual): "If Velocity is set to Key, all different velocities of each of the pressed notes on the keyboard are used in the sequence. In Hold mode, all sequenced notes will have the same velocity, which is the velocity held by the note you pressed last. It is also possible to use the velocity from the step sequencer by setting the Velocity mode to Step. Then there are two more modes, namely Step+Key and Step+Hold. When either of these modes is selected, the velocity from the pressed keys will be mixed with the velocity from the step sequencer." The demo's menu has the five in that order (AR13). **"Mixed" is not defined anywhere.**
- **One preset is evidence about the mix, weakly.** The project owner's second preset runs Up in Step + Key with every step at Velocity 127 (and Holds on steps 4 and 8, Wrap 8). A preset author would use flat 127 steps in Step + Key only if 127 is neutral, which holds for the product and the minimum, and not for the mean.
- **Step Velocity** (the manual p. 22): "The step sequencer also outputs its velocity and hold values as a signal that can be used as a modulation source… select Step Vlcty as a modulation source and Mix AB as destination. Then set the Mix A and B sliders to 0". The developer, 2008: "The gate is indeed always on (unless you don't use it of course)"; "You can use the step velocity and the hold buttons on the step sequencer to design a gating pattern"; "Velocity set to '-' will skip the step, any other value will modulate the destination with that exact value". A user in the same thread: "Make sure you don't activate the arp though as this will add an arp on top of the gater." So the source runs whether the arpeggiator is on or not, and its value is the step's velocity. "Outputs its velocity *and hold values*" and "the hold buttons… design a gating pattern" only make sense if a Hold changes the signal, so the signal must drop between steps unless a step is held (AR18).
- **Not found:** what a tie into a rest does, whether a rest consumes the pattern's note (AR12), what "mixed" means (AR13), the edges' shape, whether Step Velocity runs after the keys go up or without any key (M23), and what Hold's velocity is once the last key pressed is released (AR25, new).

## The prototype

[arp_step_candidates.hpp](../../tests/dsp/sequencing/arp_step_candidates.hpp) is one arpeggiator loop with every candidate as a setting:

- **`StepArp`**: the library's `Arpeggiator` loop (task 3) on the library's `HeldNotes`, `Pattern` and `ArpClock`, with the steps, the velocity modes, rests, ties and Step Velocity added. Two clocks run in it, one for the notes and one for Step Velocity, so the source can follow a clock rule of its own. At each sample the order is task 3's: a tempo change, a reset, untied gate ends, the keys, the empty-set checks (notes and source), a tick, tied ends where no step plays, Step Velocity's gate end, the notes' step, the source's step. It writes `VoiceEvent`s and Step Velocity's values (`LevelEvent`: at most one per sample, the last, and only a change) into the caller's buffers.
- **The settings** (`StepSettings`):
  - the step index (the Wrap count or modulo 16);
  - where rests and holds apply (wherever the sequencer is used, always, the step modes only, the Step velocity modes only);
  - a rest consumed or kept;
  - a tie: legato (the next note's on, then the tied note's off; a tied key played again continues), legato without the merge (a break), or on to the next step's gate end;
  - into a rest: it ends at the rest's onset, at its gate, or ties across it;
  - the mix (product, mean, minimum) and Hold's velocity (the newest key held, or the last key pressed);
  - Step Velocity's shape (a gate, the whole step, the whole step with "-" holding), its clock (the sequence, the sequence running on, restarted at every key, free from reset) and its value while stopped (0 or the last).
- **`StepEngine`**: the real `VoiceAllocator` on `dsp::Voice`, with the engine's Step Velocity as M1.5 built it: a patch of one route, Step Velocity to Mix AB at +10 with both Mix knobs at 0 (the manual's gater). Each block is split at its voice events and Step Velocity's values. The edges are the engine's: a hard step, or a linear ramp from where the value stands (`LevelRamp`, `ControllerRamp`'s closed form with its own length), delivered sample by sample while it moves.

With the steps neutral (Velocity Key, no "-", no Hold) the prototype is the library's arpeggiator to the bit, so every difference below is the step sequencer's. Nothing in it allocates. The tests ([arp_step_candidates_test.cpp](../../tests/dsp/sequencing/arp_step_candidates_test.cpp), 15 cases, `[arp-steps]`) pin each candidate. The report ([arp_step_report.cpp](../../tests/dsp/sequencing/arp_step_report.cpp), hidden, `"[arp-steps-report]"`) prints the tables below, and the benchmark is `"[arp-steps]"` ([arp_step_benchmark.cpp](../../tests/dsp/benchmarks/arp_step_benchmark.cpp)).

## What they measured

### 1. Velocity

**The mixes**, each cell product / mean / minimum:

| key \ step | 127 | 96 | 64 | 32 | 1 |
|---|---|---|---|---|---|
| 127 | 127 / 127 / 127 | 96 / 112 / 96 | 64 / 96 / 64 | 32 / 80 / 32 | 1 / 64 / 1 |
| 100 | 100 / 114 / 100 | 76 / 98 / 96 | 50 / 82 / 64 | 25 / 66 / 32 | 1 / 51 / 1 |
| 64 | 64 / 96 / 64 | 48 / 80 / 64 | 32 / 64 / 64 | 16 / 48 / 32 | 1 / 33 / 1 |
| 32 | 32 / 80 / 32 | 24 / 64 / 32 | 16 / 48 / 32 | 8 / 32 / 32 | 1 / 17 / 1 |
| 1 | 1 / 64 / 1 | 1 / 49 / 1 | 1 / 33 / 1 | 1 / 17 / 1 | 1 / 1 / 1 |

**Over all 127 × 127 pairs:**

| Mix | a step at 127 leaves the key (of 127) | a key at 127 gives the step (of 127) | monotonic in both | keys 1–127 at step 64 | keys 65–127 at step 64: distinct values |
|---|---:|---:|---|---|---:|
| product | 127 | 127 | yes | 1–64 | 32 |
| mean | 1 | 1 | yes | 33–96 | 32 |
| minimum | 127 | 127 | yes | 1–64 | 1 |

**The demo protocol's cases**, through the prototype:

| Case | product | mean | minimum |
|---|---|---|---|
| Step+Key, key 64, steps 127, 64, 32 | 64, 32, 16 | 96, 64, 48 | 64, 64, 32 |
| Step+Hold, keys 100 then 50, steps 127, 64, 32 | 100, 25, 13 | 114, 57, 41 | 100, 50, 32 |
| The second preset: Step+Key, every step 127, keys 30, 64, 100 | 30, 64, 100 | 79, 96, 114 | 30, 64, 100 |

- **Only the product and the minimum leave a key alone under a step at 127**, which is what the second preset's flat 127s need. The mean lifts every key halfway to 127, so 30 plays as 79.
- **The minimum flattens every key above the step to the step's value**: at step 64, keys 65–127 all play at 64. The product keeps them apart (32 values), so a step scales the player's dynamics rather than replacing them.
- The Step+Hold row has two keys: Hold's velocity is the last key's (50), and the first note is 100 because 50 hadn't been pressed yet at step 1.

**Hold's velocity.** The two readings differ only when the last key pressed has been released and an older key is still held:

| Keys | the newest key held | the last key pressed |
|---|---:|---:|
| C3 at 100, then E3 at 40, both held | 40 | 40 |
| C3 at 100, then E3 at 40 released before the step | 100 | 40 |
| C3 at 100 and E3 at 40 held, C3 pressed again at 70 | 70 | 70 |

With the newest key held, releasing a key can change every note's velocity at once (from 40 to 100 here). With the last key pressed, only a press changes it, which is what "all sequenced notes will have the same velocity, which is the velocity held by the note you pressed last" describes.

### 2. Rests

**Up over C3 E3 G3, Velocity Step, step 2 a rest:**

| Rule | steps 1–8 |
|---|---|
| consumed | C3 – G3 C3 E3 G3 C3 E3 |
| kept | C3 – E3 G3 C3 E3 G3 C3 |

**A rest every third step** (steps 3, 6, 9 and 12, Wrap 12) over the same three keys:

| Rule | steps 1–12 | G3 plays |
|---|---|---:|
| consumed | C3 E3 – C3 E3 – C3 E3 – C3 E3 – | 0 times in 48 steps |
| kept | C3 E3 – G3 C3 – E3 G3 – C3 E3 – | 10 times in 48 steps |

**Over 4000 random patterns** (Up, Down, Up/Down, Up/Down2, Down/Up and Ordered; 2–6 keys; Octave 1–2; Wrap 0–16; each step a rest with probability 1/4; 512 steps). "A key never heard" counts a key that plays without the rests but never with them (Wrap can cut keys out by itself). The period is that of the output after the first 64 steps.

| Rule | a key never heard | period ≤ 16 steps | period divides Wrap (Wrap ≥ 1) | median period | longest |
|---|---:|---:|---:|---:|---:|
| consumed | 27.6% | 96.5% | 100.0% | 9 | 176 |
| kept | 0.0% | 35.4% | 26.5% | 36 | > 224 |

- **Consumed, the output is a loop of Wrap steps in every case** (or of the cycle against 16 at Wrap 0), so what the user sets in the step row repeats as set. The cost is that a rest can fall on the same note every time: in 27.6% of these random patterns a key never sounds. The user hears that at once, and moving the rest fixes it.
- **Kept, every key sounds**, but the notes slide against the step row: only 26.5% of outputs repeat within Wrap, and the median takes 36 steps to come round (more than two bars at 1/16).
- **In the step modes a rest always takes its step** under both rules, because the step is the pattern's position (tested).

### 3. Ties

**The events at the next onset** (Step over C3, 1/8 at 120 BPM, Gate 50%, transposes 0 and +12, Hold on step 1):

| Rule | at 6000 (step 1's gate) | at 12000 (step 2) | at 18000 (step 2's gate) |
|---|---|---|---|
| legato | nothing | on C4, off C3 | off C4 |
| legato without the merge | nothing | on C4, off C3 | off C4 |
| on to the next step's gate end | nothing | on C4 | off C3, off C4 |

**Through the allocator, C3 to C4 at step 2.** A sine with Retrig on, attack 0 and release 5 ms, so a new note restarts the oscillator's phase. The click is filters.md's measure at the onset: energy above 1 kHz, re a unit step.

| Step 1 | Mono Legato, Portamento 50 ms | Mono Legato, no portamento | poly |
|---|---:|---:|---:|
| Gate 100%, no Hold (a retrigger) | −3.4 dB | −3.4 dB | −15.4 dB |
| Hold, legato | **−86.7 dB** | −32.6 dB | −15.4 dB |
| Hold, on to the next gate end | −86.7 dB | −32.6 dB | −20.0 dB |

- **In Mono Legato a tie is a slide**: no retrigger, and a glide under portamento (83 dB less click than Gate 100%'s retrigger). That is what the manual's "portamento sliding effects" needs, and it comes from the allocator as built: a key pressed while another is held is legato ([legato-portamento.md](legato-portamento.md)).
- **In poly a tie sounds like Gate 100%** (−15.4 dB both): a new voice starts as the old one releases. Holding the old note to the next gate end overlaps two voices instead (−20.0 dB, since neither releases at the onset).

**A tied key played again** (transposes 0 and 0). Step 2's level re step 1's, and whether the render is the key itself held from 0 to 18000:

| Rule | poly: step 2 | Mono Legato: step 2 | poly: one held note, to the bit |
|---|---:|---:|---|
| legato (a tied key continues) | 0.0 dB | 0.0 dB | yes |
| legato without the merge | **−∞** | **−∞** | no |
| on to the next step's gate end | +1.6 dB | 0.0 dB | no |
| (Gate 100%, no Hold: a retrigger) | 0.0 dB | – | – |

- **Without the merge, a tie onto the same key is silence.** The allocator's note-off releases every voice on that key, the new one too, so step 2 dies after the 5 ms release. This isn't a choice. Any tie has to continue a key that the next step plays again.
- **With the merge, the tie is the key held**, to the bit: one note from step 1's onset to step 2's gate end.
- On to the next gate end, a poly voice doubles the key (+1.6 dB here, from two sines in different phases).

**Into a rest, and chains** (Step, 1/16, 6000 samples; each note as on–off):

| Steps | ends at the rest | at the rest's gate | across the rest |
|---|---|---|---|
| Hold 1, 2 "-", 3 +7 | C3 0–6000, G3 12000–15000 | C3 0–9000, G3 12000–15000 | C3 0–12000, G3 12000–15000 |
| Hold 1–3, all 0 (a chain) | C3 0–21000 | C3 0–21000 | C3 0–21000 |
| Hold 1–3, 0 +7 +12 +7 | C3 0–6000, G3 6000–12000, C4 12000–18000, G3 18000–21000 | the same | the same |
| Hold 2, 3 "-" held, 4 +5 | C3 0–3000, C3 6000–12000, F3 18000–21000 | C3 0–3000, C3 6000–18000, F3 18000–21000 | the same as at the rest's gate |

- **A chain of holds on one key is one note** (0–21000, four steps). A chain over different keys is a legato line, each note ending where the next begins.
- **Into a rest**, the three rules give a note that ends at the rest (6000), one that takes the rest's own gate (9000), or one tied across the rest into G3 (12000, legato). A held rest carries the tie on under the last two.

**Where holds apply** (Hold on step 1):

| Mode, Velocity | wherever the sequencer is used | always | the step modes only | the Step velocity modes only |
|---|---|---|---|---|
| Up, Key | not tied | tied | not tied | not tied |
| Up, Step | tied | tied | not tied | tied |
| Step, Key | tied | tied | tied | not tied |

The rests follow the same rule (tested). "Wherever the sequencer is used" is the developer's sentence: the step modes, or a Step velocity mode.

- **A held step plays at Gate 0** (the tie sets its length to the step, tested), and **a tie's end moves with a tempo step**, as every gate end does (task 3; tested at 120 → 60 BPM).

### 4. The step a clock step reads

| Case | the Wrap count | modulo 16 |
|---|---|---|
| Step, Wrap 5, 64 steps: notes whose velocity comes from a different step than their transpose | 0 | 59 |
| Up, Step+Key, Wrap 8, Hold on 4 and 8 (the second preset): the steps tied in 32 | 4, 8, 12, 16, 20, 24, 28, 32 | 4, 8, 20, 24 |
| … the tie pattern's period | 4 steps | 32 steps |

- **Modulo 16 splits a step in the step modes**: at Wrap 5, 59 of 64 notes take their velocity from another step than their transpose.
- **The second preset loops at 8 only under the Wrap count.** Under modulo 16 its holds come back after 16 steps, and steps 9–16 (page 2, not captured) would decide the rest.

### 5. Step Velocity's shape, through dsp::Voice

The arpeggiator off, the gater (Step Vlcty to Mix AB at +10, the Mix knobs at 0), a sine held, 1/8 at 120 BPM, Gate 50%, steps 100, "-", 50 and 100 with Hold (Wrap 4). Each half step's level in velocity units (127 × the gain), from its RMS re the ungated note's:

| Shape | 1a | 1b | 2a | 2b | 3a | 3b | 4a | 4b |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| a gate (Gate; Hold to the next onset) | 100.0 | 0.0 | 0.0 | 0.0 | 50.0 | 0.0 | 100.0 | 100.0 |
| the whole step | 100.0 | 100.0 | 0.0 | 0.0 | 50.0 | 50.0 | 100.0 | 100.0 |
| the whole step, "-" keeps the last | 100.0 | 100.0 | 100.0 | 100.0 | 50.0 | 50.0 | 100.0 | 100.0 |

The voice's gain is the source's value exactly: the plumbing of M1.5 carries it, Mix's law is linear, and the levels land on the velocities to the first decimal.

**What the 16 Hold buttons can do to the signal** (256 random Hold patterns, every velocity 127):

| Shape | different signals (of 256) |
|---|---:|
| a gate | 256 |
| the whole step | 1 |
| the whole step, "-" keeps the last | 1 |

Only the gate shape lets the Hold buttons shape the signal, which the developer's "use the step velocity and the hold buttons… to design a gating pattern" and the manual's "outputs its velocity and hold values" both need. At Gate 100% the gate shape is the whole step, so nothing is lost by choosing it.

### 6. Step Velocity's edges

**The click of each edge.** The gater, every step 127 at Gate 50%, 1/8 at 120 BPM: an edge every 6000 samples, alternately 0 → 1 and 1 → 0. The click is averaged over 8 edges.

| Edges | sine 110 Hz | sine 440 Hz | 90% reached after |
|---|---:|---:|---:|
| hard | −3.0 dB | −8.3 dB | 0 |
| 1 ms ramp | −24.0 dB | −19.8 dB | 0.9 ms |
| 2 ms ramp | −29.9 dB | −25.2 dB | 1.8 ms |
| 5 ms ramp | −36.7 dB | −34.0 dB | 4.5 ms |

**A ramp on a short gate.** Every step 127, Gate 50%: the notes' energy re the hard gate's. A ramp reaches the full level whenever the gate is at least as long as the ramp.

| Time | gate length | 1 ms | 2 ms | 5 ms |
|---|---:|---:|---:|---:|
| 1/16 at 120 BPM | 62.5 ms | 0.0 dB | −0.1 dB | −0.1 dB |
| 1/32 at 174 BPM | 21.6 ms | −0.1 dB | −0.1 dB | −0.3 dB |
| 1/64 at 174 BPM | 10.8 ms | −0.1 dB | −0.3 dB | −0.7 dB |

- **A hard edge clicks almost as loud as a unit step** on a low sine (−3.0 dB). It is the stand-in's behaviour today.
- **2 ms takes 27 dB off at 110 Hz** and costs 0.3 dB on the shortest gate measured. 5 ms takes 34 dB off, the wheel's ramp (M1.5's −38.1 dB on Mix for a full step), but it costs 0.7 dB on a 10.8 ms gate and puts 4.5 ms between a note's onset and its gate reaching 90%. With the arpeggiator on, the notes start on their sample, so the gater would trail every note by that much.
- Each ramp is linear from where the value stands, so its two ends bound it, and the skip test stays exact (`linearEnds`, as the controllers have).

### 7. What clocks Step Velocity with the arpeggiator off

**A release tail.** The gater, every step 127 at 1/16 and Gate 50%; a sine with a 0.5 s release; the key released in step 3's gate (15000) or after it (16500). The tail's level over 0.25 s after the release, re the ungated tail's:

| Clock | released in the gate | after the gate | the tail gated |
|---|---:|---:|---|
| the sequence, 0 when stopped | −∞ | −∞ | no |
| the sequence, the last value when stopped | 0.0 dB | −∞ | no |
| the sequence, running on | −7.8 dB | −4.0 dB | yes |
| restarted at every key | −∞ | −∞ | no |
| free from reset | −7.8 dB | −4.0 dB | yes |

- **A clock that stops at the last key-up cuts the release** (Mix goes to 0 with the gater). Holding the last value instead leaves the tail either open or shut, depending on where in the step the key went up.
- **Running on, the tail keeps gating**, as a gate effect on the output would.

**A loose chord, and legato playing off the grid.** 1/16 at 120 BPM, the shape "the whole step", steps alternating 127 and 1. The chord: C3, E3 and G3 pressed 2 ms apart, with step 2's onset. Legato: 16 keys an eighth apart with ±30 ms of random timing, each held 20 ms into the next; the clock's starts, and the steps cut short (under 90% of a step) while keys are held.

| Clock | chord: starts | chord: step 2 at | legato: starts | legato: steps cut short |
|---|---:|---:|---:|---:|
| the sequence | 1 | 6000 | 1 | 0 |
| the sequence, running on | 1 | 6000 | 1 | 0 |
| restarted at every key | 3 | 6192 | 16 | 5 |
| free from reset | 1 | 6000 | 1 | 0 |

Restarting at every key follows the player instead of the tempo: three starts for one chord, and five steps cut short in a legato line.

**A free clock's first gate** (1000 presses at random samples, Gate 50%, 1/16 at 120 BPM): how long after the press the gate first opens.

| Clock | open at the press | median wait | longest wait |
|---|---:|---:|---:|
| the sequence | 100.0% | 0.0 ms | 0.0 ms |
| free from reset | 47.4% | 2.7 ms | 62.3 ms |

**With the arpeggiator on**: Up over a changing chord with two gaps, Gate 60%, Swing 80, a tempo step, every step a different velocity. The share of Step Velocity's changes, while keys are held, that fall on a note's onset or end:

| Clock | on a note's edge |
|---|---:|
| the sequence | 100.0% (29 of 29) |
| the sequence, running on | 100.0% (29 of 29) |
| restarted at every key | 6.9% (2 of 29) |
| free from reset | 60.0% (18 of 30) |

- **Only the arpeggiator's own sequence keeps the gater on the notes**, with or without running on. A free clock opens the gate at a press only about half the time, and a press can wait a whole step (62 ms) for the first sound.
- **Running on keeps that alignment** (it is the sequence while keys are held) and adds the gated tail. A key after silence restarts it at the press, as the arpeggiator does.

### 8. Renders, block sizes and allocation

- **Host blocks:** all 192 settings tried (every rule, with the gater and 2 ms edges, the arpeggiator on and off, a tempo step) render the same events, Step Velocity values and audio to the bit at host blocks of 1, 37 and 4096.
- **Allocation:** none, over all 576 renders.
- **Neutral steps:** 120 of 120 renders (10 modes × 4 rules of where steps apply × 3 host blocks, with swing and a tempo step) are the library's arpeggiator's events, to the bit.
- **The invariant** (the arpeggiator off, no route reading Step Velocity): stage 1 changes nothing in `libs/dsp`, so today's output is unchanged by construction.

### Deliberate breaks

Sixteen single edits to the prototype, each built and run alone against the tests (14 cases at first; 15 after the case added below):

| Mutation | failing cases |
|---|---:|
| a tied key played again not merged | 1 of 14 |
| a tie ending at its own gate | 4 of 14 |
| the tied note's off before the next note's on | 3 of 14 |
| into a rest, the rest's gate end taken as its onset | 1 of 14 |
| a kept rest consuming the note | 1 of 14 |
| the step index ignoring Wrap | 3 of 15 |
| rests and holds only in the step modes (the Step velocity modes left out) | 2 of 14 |
| Hold's velocity always the newest key held | 1 of 14 |
| the product rounded down | caught at compile time, after a test was strengthened |
| Step Velocity's gate end never handled | 2 of 14 |
| a held step's value dropping at its gate | 1 of 14 |
| Step Velocity not stopped at the last key-up (the sequence) | 2 of 14 |
| running on, not restarted at a key after silence | 2 of 14 |
| every key not restarting the clock | 1 of 15 |
| two values sent at one sample | 1 of 15, after a case was added |
| the free clock never started | 1 of 14 |

All 16 are caught. Two needed work first:
- **The product rounded down survived its first run.** Every tested pair rounded the same way down as to nearest. A pair that differs (100 × 96 / 127 = 75.6, so 76) is now a `STATIC_REQUIRE`, and the break fails to compile.
- **Two values at one sample survived.** At Gate 100% the gate end's 0 and the next onset's value fell on one sample, and the voices heard only the last, so no render changed. A case now pins one value per sample, sent only when it changes.

### CPU

`tools/bench.sh "[arp-steps]"`, four runs, medians ([baselines](../performance/baselines.md#2026-11-28-m16-the-step-sequencer-stage-1)). A 512-sample block with a step every 24 samples (Time 0.5 ms with Sync off) and one key:

| Benchmark | ns a block |
|---|---:|
| the library's arpeggiator | 1,482 |
| the prototype, neutral steps | 2,870 |
| the prototype, Step+Key, rests and ties | 2,376 |
| the prototype, the arpeggiator off (Step Velocity alone) | 1,182 |
| 16 voices under the gater, no change in the block | 117,787 |
| 16 voices under the gater, 4 hard edges in the block | 119,049 |

- **The prototype runs two clocks**, so its events cost about twice the library's. With one clock for the notes and the source (recommendation 14), the step sequencer adds a few reads per step to the library's 36 ns an event.
- **Rests and ties make the notes cheaper**: fewer note-ons and gate ends.
- **A Step Velocity edge costs the voices a split** of their block: 4 edges in a block cost 16 voices about 1% (1,262 ns, within the runs' spread). A step comes at most every 110 samples, so at most about 10 edges a block.
- A ramp read per sample in the voice is the controllers' path, measured in M1.5 at 1–5 ns per voice while it moves ([modulation-sources.md](modulation-sources.md#question-3-modwheel-and-aftertouch-smoothing)).

## Recommendations

*Stage 1's recommendations, as written. Where only the demo can settle a question, the recommendation is the working hypothesis, and the measurement is what makes it the safer default. Chosen by the project owner on 2026-11-28, every one ([The decision](#the-decision)).*

| # | Question | Recommendation | Why | Alternatives | Settled by |
|---|---|---|---|---|---|
| 1 | **The step a clock step reads** | **The pattern's own count, restarted by Wrap** (Wrap 0: 16 steps), in every mode. | It is the step modes' position, so a step's transpose, velocity and Hold stay together (0 of 64 split at Wrap 5, against 59). A Wrap-8 pattern loops its velocities and ties at 8, as the second preset (Wrap 8, holds on 4 and 8) suggests. | Modulo 16, whatever Wrap. | AR4, AR12 |
| 2 | **Where rests and holds apply** | **Wherever the step sequencer is used: Mode Step or Chord, or a Step velocity mode**, for both. | The developer's own sentence: "it will only use the step sequencer if the Arp Mode is set to step and/or the Arp Velocity is set to Step (+ Key/Hold)". | Always; the step modes only; the Step velocity modes only. | AR11, AR12 |
| 3 | **A rest** | **"-" is velocity 0. It takes its step's time and plays nothing, and in a note mode it consumes the note that step would have played** (one counter drives both). | The output is a loop of Wrap steps in 100% of random patterns (96.5% within 16 steps), so the step row repeats as set. Kept, only 26.5% repeat within Wrap (median 36 steps). The cost: a rest can fall on the same note each cycle (a key silenced in 27.6% of random patterns), which is heard at once and fixed by moving it. | Kept: the pattern waits for the next played step (every key heard, the notes slide against the steps). | AR12 |
| 4 | **Velocity Hold** | **The velocity of the last key pressed**, held or not, until the next press. | "the velocity held by the note you pressed last"; with the newest key held instead, releasing a key can change every note's velocity at once (40 to 100). | The newest key still held. | AR25 (new) |
| 5 | **Step+Key and Step+Hold** | **The product**: a × s / 127, rounded, at least 1. | A step at 127 leaves a key unchanged (all 127), as the second preset's flat 127s in Step + Key suggest; it scales a key's dynamics rather than clipping them (32 distinct values above step 64, against the minimum's 1). The mean lifts every note halfway to 127. | The mean; the minimum. | AR13 |
| 6 | **A tie** | **No note-off at its gate. At the next played onset, the next note's on, then the tied note's off, at the same sample. A tied key that the next step plays again continues as one note** (no events; its end becomes that step's). | In Mono Legato a tie is a slide with no retrigger (−86.7 dB of click under portamento, against −3.4 for Gate 100%), as the manual's "portamento sliding effects" needs. The merge is required: without it, a tie onto the same key is silent (the allocator's note-off ends both voices). With it, the tie is the key held, to the bit. In poly, a tie sounds like Gate 100%: a new voice. | The tied note on to the next step's gate end (two voices on one key in poly). | AR11 |
| 7 | **A tie into a rest** | **It ends at the rest's onset.** A rest is silent, whatever came before it. | It is the simplest rule, and it keeps the notes and Step Velocity's gate the same shape (a held step lasts its whole step, a rest is 0). | The rest's own gate end; tied across the rest into the next played note (AR11's first reading). | AR11 |
| 8 | **A held step at Gate 0, and under a tempo change** | **It plays**, its length the step; **its end moves with the tempo**, as every gate end does. | A Hold sets the note's length, not Gate. Task 3's positional ends apply unchanged. | Silent at Gate 0 like an unheld step. | (ours) |
| 9 | **Step Velocity's value** | **The current step's velocity / 127 (0–1)**, from the step row whatever the velocity mode, at the step index of row 1. | The developer: "any other value will modulate the destination with that exact value"; "The arp does not need the step values", so the row is the source's own. | (none) | M23 |
| 10 | **Step Velocity's shape** | **A gate: the step's velocity until its gate ends, then 0. A held step runs on to the next onset, and "-" is 0.** Gate and Swing are the arpeggiator's. | Only this shape lets the Hold buttons shape the signal (256 of 256 hold patterns distinct, against 1), which "use the step velocity and the hold buttons… to design a gating pattern" and "outputs its velocity and hold values" need. At Gate 100% it is the whole step. | The whole step; the whole step with "-" holding the last value (M23's first hypothesis). | AR18, M23 |
| 11 | **Step Velocity's edges** | **A linear ramp over 2 ms from where the value stands**, read at absolute samples: `ControllerRamp`'s closed form with its length as a parameter (the wheel's stays 5 ms). One constant, so the demo can change it. | 26.9 dB less click than a hard edge at 110 Hz (−29.9 against −3.0 dB), 0.3 dB lost on a 10.8 ms gate, 1.8 ms to 90%. 5 ms clicks 6.8 dB less but trails every arpeggiated note by 4.5 ms and costs 0.7 dB on short gates. Its two ends bound it, so the skip test stays exact. | Hard (the stand-in's: −3.0 dB); 1 ms (−24.0); 5 ms (the wheel's). | AR18 |
| 12 | **What clocks Step Velocity** | **The arpeggiator's own clock and steps**: started at a key after silence with step 0 at the press, the same steps the arpeggiator plays, **running on after the keys go up** until the next key after silence restarts it. With the arpeggiator off it runs the same way. Before the first key since reset it is 0. | With the arpeggiator on, 100% of its edges are the notes' onsets and ends (a free clock: 60%; every key: 6.9%). Running on keeps a release tail gated (−7.8 / −4.0 dB) where stopping cuts it (−∞) or leaves it open or shut by chance (holding the last value). One start per phrase (a loose chord: 1, against 3; a legato line: 1 and no step cut, against 16 and 5). A free clock opens at a press only 47.4% of the time and can wait 62 ms. | The sequence, stopping (0 or the last value); restarted at every key; free from reset. | M23 |
| 13 | **Event order at a sample** | **Task 3's order, with Step Velocity's gate end before its onset, and one value per sample** (the last), sent only when it changes. | At Gate 100% the value then steps straight from one velocity to the next with no dip, and a split is spent only on a real change. | (none) | (ours) |
| 14 | **Where it lives** | **`sequencing::Arpeggiator` with the steps added** (`StepSettings` or the like: the 16 steps, the velocity mode; an on/off): **one clock and one step counter** for the notes and Step Velocity, the notes only while the sequence holds keys and the arpeggiator is on, and a second output of Step Velocity's values at samples. Off, it takes the keys for the clock alone, and the engine sends them to the allocator. | Running on makes the source's clock the arpeggiator's, so one clock serves both and halves the prototype's cost. The steps are read in one place, so the notes and the source can't disagree. | A separate `StepSequencer` with its own clock (the prototype's two). | (ours) |
| 15 | **Step Velocity in the voices** | **`SourceContext::stepVelocity` becomes a pointer to the engine's ramp** (null reads 0), read at absolute samples like the wheel's, and **`constantOver()` asks the ramp**, as for the controllers. The engine sets the ramp at each value's sample and splits the voices' blocks there. | It replaces the stand-in as M1.5 asked. With no route reading Step Velocity, nothing reads it, so the voice is unchanged (the invariant). An edge costs the voices a split (about 1% for 4 in a block over 16 voices). | Keep the float, set per split (hard edges only). | (ours) |

### What the library needs (stage 2)

- **`sequencing::Arpeggiator`**, as recommendation 14 says. It needs:
  - the 16 steps (transpose, velocity 0–127, Hold) and the velocity mode, with the transposes going to the pattern;
  - an on/off: off, no notes, and the keys still drive the clock;
  - the step index of recommendation 1, the rests and ties of recommendations 2–8 and the velocities of 4–5;
  - Step Velocity's values (recommendations 9–13) into a second caller's buffer, with the count written and dropped.
- **`ControllerRamp` with a length**, 5 ms by default so the wheel and pressure stay bit for bit, 2 ms for Step Velocity.
- **`SourceContext::stepVelocity`** as a `const ControllerRamp*`, with `dsp::Voice`'s three reads of it changed to the ramp's (`valueAt()`, `isSteadyFrom()` and the bound from its two ends).
- **Tests first:** bit for bit this prototype in its decided settings at host blocks of 1, 37 and 4096 (the events, Step Velocity's values, and the audio through the gater), with no allocation. The library's arpeggiator unchanged with neutral steps. The voice unchanged with no route reading Step Velocity (the init patch and the M1.5 renders), and the wheel's renders unchanged. The cases above, and the deliberate breaks.
- **CPU:** about the library's cost per event, plus a few reads per step.

### What this pushes on to later tasks

- **Task 5 (into the voices):**
  - the arpeggiator's notes go to the allocator, a tie as a legato overlap (measured here through the allocator: a slide in Mono Legato, a new voice in poly);
  - the on/off switch moves the keys between the arpeggiator's notes and the allocator, while the clock keeps running for Step Velocity;
  - the hold pedal (AR17) decides whether a sustained key keeps the sequence, and with it Step Velocity, going.
- **M1.8 (the engine):**
  - every key goes to the arpeggiator, on or off, for the clock, and to the allocator only while it is off;
  - the engine owns Step Velocity's ramp, sets it at each value's sample, and splits the voices there;
  - a global destination reading Step Velocity (M1.7) reads the same ramp.
- **M1.9 (the parameters):** the 48 step parameters (Transpose −24 to +24; Velocity 0–127, shown as "-" at 0; Hold on/off) and the Velocity menu (Key, Hold, Step, Step + Key, Step + Hold, in that order). Which of them are automatable is M1.9's.
- **M1.10 (presets):** the steps and the velocity mode are saved. Init sets every step to Transpose 0, Velocity 127 and Hold off (AR20's hypothesis).
- **M1.11 (the panel):** the velocity row shows "-" at 0. A held step shows a tie mark.
- **The inventory:** AR11, AR12, AR13, AR18 and M23 annotated; AR25 (Hold's velocity once the last key is released) new.

## The decision

Chosen by the project owner on 2026-11-28: every recommendation (Decisions log).

- **Where:** `sequencing::Arpeggiator` gains the 16 steps (transpose, velocity 0–127, Hold), the velocity mode and an on/off, with **one clock and one step counter** for the notes and Step Velocity, and a second output of Step Velocity's values at samples. Off, it plays no notes and the keys drive the clock alone.
- **The steps:** read at the pattern's own count, restarted by Wrap (Wrap 0: 16), in every mode; rests and holds **wherever the step sequencer is used** (Mode Step or Chord, or a Step velocity mode).
- **A rest:** "-" is velocity 0; it takes its step and plays nothing, and in a note mode it consumes that step's note.
- **Velocity:** Key; **Hold the last key pressed**, held or not; Step; Step+Key and Step+Hold **as a product**, a × s / 127 rounded, at least 1.
- **A tie:** no note-off at its gate; at the next played onset the next note's on, then the tied note's off; **a tied key played again continues as one note**; a tie **ends at a rest's onset**; a held step plays at Gate 0, and its end moves with the tempo.
- **Step Velocity:** the current step's velocity / 127, **a gate** (until the step's gate ends, then 0; a held step runs on to the next onset; "-" is 0), with **2 ms linear edges** from where it stands, on the arpeggiator's own clock and steps, **running on after the keys go up** until a key after silence restarts it; 0 before the first key. At a sample its gate end comes before its onset, and one value per sample is sent, only when it changes.
- **In the voices:** `SourceContext::stepVelocity` becomes a pointer to the engine's ramp (a `ControllerRamp` with its length as a parameter, 5 ms by default for the wheel and pressure), read at absolute samples; `constantOver()` and the bound ask the ramp.
- **Hand-offs:** as listed under [What this pushes on to later tasks](#what-this-pushes-on-to-later-tasks).

**The inventory:** AR11–AR13, AR18, AR25 and M23 keep their hypotheses (AR11's into-a-rest and M23's run-on are ours), and the demo settles them in M1.13.

## As built

Stage 2 (2026-11-28) built the decision in `libs/dsp`: [sequencing/arp_steps.hpp](../../libs/dsp/include/anoesis/dsp/sequencing/arp_steps.hpp) (new), the steps in [sequencing/arpeggiator.hpp](../../libs/dsp/include/anoesis/dsp/sequencing/arpeggiator.hpp), the ramp's length in [modulation/controller_ramp.hpp](../../libs/dsp/include/anoesis/dsp/modulation/controller_ramp.hpp), and Step Velocity as a ramp in [modulation/source_context.hpp](../../libs/dsp/include/anoesis/dsp/modulation/source_context.hpp) and [voice/voice.hpp](../../libs/dsp/include/anoesis/dsp/voice/voice.hpp). Its events and Step Velocity's values are the stage-1 prototype's in its decided settings, to the bit. Nothing in it allocates. It isn't wired in yet: task 5 puts the arpeggiator before the allocator, and M1.8 feeds it and owns the ramp.

### The structure

- **`arp_steps.hpp`**, plain values and `constexpr` rules:
  - `VelocityMode` (Key, Hold, Step, Step+Key, Step+Hold, in the menu's order);
  - `ArpStep` (a velocity 0–127 and a Hold) and `ArpSteps` (the 16 steps, the velocity mode, on/off). The transposes stay the pattern's (`PatternSettings::transpose`, task 2);
  - `stepsApply()` (Mode Step or Chord, or a Step velocity mode), `stepVelocityOf()` (held to 0–127), and `mixVelocities()` (a × s / 127 rounded half up, at least 1);
  - `StepCounter`: `Pattern`'s position over 16 steps, restarted by Wrap.
- **`Arpeggiator`**:
  - `setSteps()`, read at each step;
  - a second `process()` that also writes `StepVelocityEvent`s (an offset and a value 0–1) into a second caller's buffer, counted in `ArpWritten::values` and `valuesDropped`. The four-argument `process()` is the same notes with no values;
  - **one clock and one step counter**. A sequence (`running`) runs while keys are held, from a key after silence. The clock (`clockRunning`) starts with the first sequence and runs on after it ends, until a key after silence restarts both. Notes play only while a sequence runs and the arpeggiator is on;
  - at each step, the step at the Wrap count is read. The notes: the pattern's, a "-" taking its note wherever the steps apply, then the next note's on and the due tied notes' off (a tied key that plays again keeps its note and takes this step's end), the velocity from the mode. Step Velocity: the step's velocity / 127, its gate end kept as a position like the notes' ends (moved by a tempo change), a Hold running it on to the next onset;
  - at each sample, the order of recommendation 13. Step Velocity's value is written once per sample (the last) and only when it changes.
- **`ControllerRamp`** takes its length in ms (`ControllerRamp{ms}`; the default is still 5 ms, so the wheel and pressure are unchanged), and `stepVelocityRampMilliseconds` is 2. A length of 0 is a hard step.
- **`SourceContext::stepVelocity`** is a `const ControllerRamp*` (null reads 0). `dsp::Voice` reads it at absolute samples where it read the float: the grid's values, the per-sample value, and `constantOver()` (`isSteadyFrom()`), as it reads the wheel's. The bound is still the value at its two ends.
- **`public_headers.cpp`** now compiles `arp_steps.hpp`, and the task-3 headers it missed (`arp_clock.hpp`, `arpeggiator.hpp`, `math/wide.hpp`).

Everything is `noexcept`, with fixed sizes, no allocation, no exceptions, RTTI or OS calls, and nothing from C++23.

### What differs from the prototype, and why

- **One clock, not two.** The prototype ran a second clock for Step Velocity so that it could follow other rules. Under the decided rule (running on), the two start at the same samples and see the same tempo, so one clock gives the same positions (tested: every event and value to the bit).
- **A fix to the prototype: one reset.** With an external clock, a reset taken while the keys are up (by Step Velocity's clock) left the notes' clock armed in the prototype, so it would have restarted the pattern a second time at the next sequence's first tick. With one clock there is one flag. The prototype now clears both, which changes none of stage 1's renders (the report prints the same).
- **The voices read the ramp per sample.** The prototype delivered a ramp as one-sample calls of a constant. The library's voices read the engine's `ControllerRamp` within their chunks, and blocks split only at values. The audio is the prototype's to the bit with hard edges, and with ramps whenever no part goes silent (tested with the Mix knobs a hair above 0). With Mix at 0 the two differ only in the 64 samples after each rise from 0 (tested). A silent part is skipped, and the voice re-tests it at each call's start: the prototype's first one-sample call still reads 0, so its part comes back a sample later. Stage 1's click figures, measured again through the library:

  | Edges | sine 110 Hz: stage 1 | library | sine 440 Hz: stage 1 | library |
  |---|---:|---:|---:|---:|
  | hard | −3.0 dB | −3.0 dB | −8.3 dB | −8.3 dB |
  | 1 ms | −24.0 dB | −24.3 dB | −19.8 dB | −19.8 dB |
  | 2 ms | −29.9 dB | −29.9 dB | −25.2 dB | −25.2 dB |
  | 5 ms | −36.7 dB | −37.1 dB | −34.0 dB | −34.1 dB |

  Nothing in the decision changes.
- **The task-3 arpeggiator's clock now runs on** after the keys go up (`stepClock().isRunning()` stays true). Its notes are unchanged: every task-2 and task-3 test passes as before.
- **Only the decided rules**: no other step index, rest, tie, mix, Hold, shape or clock.
- **Since task 5 (2026-11-28), an overrun ends at the onset.** A note still sounding at a step that plays, and not tied into it, ends before the ons. That happens after a key after silence within the last gate, or after an external clock's early tick ([as built](arpeggiator-voices.md#as-built)). This prototype takes the rule as an option, `StepSettings::endOverruns`. It is off for the figures above and on in the comparisons below, which hold to the bit.

### Tests (stage 2)

[arp_steps_test.cpp](../../tests/dsp/sequencing/arp_steps_test.cpp), 11 cases (`[arp-steps-library]`), with [arp_steps_library.hpp](../../tests/dsp/sequencing/arp_steps_library.hpp), which drives the library as the prototype's harness drives `StepArp`, and gives the voices the engine's ramp as M1.8 will:

- **The pure rules:** `mixVelocities()` against the prototype's product on all 127 × 127 pairs (and 100 × 96 → 76 at compile time); `stepsApply()` against the prototype's on every mode and velocity mode; `StepCounter` against the prototype's Wrap count over 20,000 steps of random Wraps.
- **The ramp:** 5 ms is still 240 and 221 samples at 48 and 44.1 kHz; 2 ms is 96 and 88; 0 ms is a hard step.
- **Bit for bit the prototype**, the voice events and Step Velocity's values: 6 modes × the 5 velocity modes × on and off × Gate 0, 55% and 100%, with Swing 120, a tempo step, Octave 2, Wrap 7, and steps with rests, holds and transposes, at host blocks of 37 and 4096 (and 1 for Up/Down2 and Chord); and a chord in ms with Sync off. 180 settings, 423 renders, no allocation.
- **The audio through the gater**, as above.
- **Each rule on its own:**
  - a tie as on, then off;
  - a tied key played again as the key held, to the bit;
  - a tie ending at a rest, playing at Gate 0, and moving with a tempo step;
  - a rest consuming its note;
  - Up with Key ignoring "-" and Hold;
  - Hold as the last key pressed, and Step+Key as the product;
  - Step Velocity's gate, its Hold, its gate end moved by a tempo step, and its running on after the keys and restarting at a key after silence, one value per sample and only changes;
  - with the arpeggiator on, its edges on the notes'.
- **The voice:** over 200 blocks of random values, its Step Velocity at every sample (102,400) is the ramp's, inside the bound it took. With no route reading Step Velocity, a moving ramp renders the same to the bit as none.
- **No allocation;** a full value buffer drops and counts; the four-argument `process()` writes the same notes; and off, the arpeggiator writes no notes while Step Velocity runs.

**The M1.5 harnesses** (`LibraryEngine`, `DestEngineOf`, the single-voice cases, two benchmarks) now give the voices a 0 ms ramp set at the same samples as the float was. That is the stand-in's hard step, and every M1.5 test passes unchanged, bit for bit with its prototypes.

**Red first.** The voice's change was made first, under the existing M1.5 tests (604 passing). The new cases were then written against an inert `setSteps()` and a `process()` that wrote no values: 8 of the 11 failed. The three that passed can't fail on an inert arpeggiator: the pure rules (written with their header), the ramp's lengths, and the voice reading the ramp.

**Deliberate breaks:** 18 single edits to the library, each built and run alone against the library's suites (the step sequencer's, the clock's and the pattern's, and M1.5's modulation cases: 80 cases):

| Mutation | failing cases (of 80) |
|---|---:|
| a tied key played again not merged | 2 |
| a tie ending at its own gate | 3 |
| the tied note's off before the next note's on | 2 |
| a held step silent at Gate 0 | 2 |
| a rest playing its note | 3 |
| rests and holds only in the step modes | 4 |
| Hold's velocity the key's | 2 |
| the product rounded down | caught at compile time (a `STATIC_REQUIRE`) |
| the step index ignoring Wrap | 2 |
| the clock not running on after the keys | 3 |
| Step Velocity's gate end never handled | 5 |
| Step Velocity's gate end not moved by a tempo change | 1, after a test was strengthened |
| a held step's value dropping at its gate | 3 |
| a "-" step's value not 0 | 2 |
| two values at one sample | 1 |
| notes played with the arpeggiator off | 2, after a test was strengthened |
| the voice holding Step Velocity over a chunk (the stand-in's reading) | 1 |
| the ramp's length ignored (5 ms always) | 7 |

All 18 are caught. Two survived their first run:
- **Step Velocity's gate end under a tempo change.** No case changed the tempo during a Step Velocity gate (the notes' ends were tested, the source's weren't). The gate case now steps 120 → 60 BPM a quarter step into a gate and checks the end moves to 5500.
- **Notes with the arpeggiator off.** The harness sends the keys to the voices itself when the arpeggiator is off, so notes it wrongly wrote were never heard. The buffer case now checks that an arpeggiator that is off writes no voice events while its values still run.

### CPU (stage 2)

`tools/bench.sh "[arp-steps]"`, four runs, medians ([baselines](../performance/baselines.md#2026-11-28-m16-the-step-sequencer-as-built)). The prototype runs again beside the library in the same build. A 512-sample block with a step every 24 samples and one key:

| Benchmark | prototype | library |
|---|---:|---:|
| neutral steps | 3,015 | 2,100 |
| Step+Key, rests and ties | 2,469 | 1,661 |
| the arpeggiator off (Step Velocity alone) | 1,268 | 1,190 |

16 voices under the gater, a 512-sample block, each case on a fresh engine:

| Benchmark | ns |
|---|---:|
| the prototype's delivery, no change in the block | 119,206 |
| the prototype's delivery, 4 hard edges | 120,695 |
| the library (the voices read the 2 ms ramp), no change in the block | 118,642 |
| the library, 4 ramped edges | 136,803 |

- **One clock** makes the library about a third cheaper than the prototype. Against task 3's arpeggiator (1,482 ns for the same block), every step now also writes Step Velocity's value and its gate end, about 15 ns an event. A step comes at most every 110 samples, so that is under 0.3 ns a sample.
- **A steady ramp costs the voices nothing**: it is one term per chunk, as the float was (118,642 against the prototype's 119,206, within the runs' spread).
- **A moving ramp costs about 3.0 ns per voice per sample while it moves** (4 ramps of 96 samples in a 512-sample block: 18,161 ns over 16 voices), the controllers' cost in M1.5.

## References

- [arpeggiator.md](arpeggiator.md), [arpeggiator-pattern.md](arpeggiator-pattern.md), [arpeggiator-clock.md](arpeggiator-clock.md) and [modulation-sources.md](modulation-sources.md), and their references (the manual pp. 20–22; the developer on KVR; the preset template).
- Inventory §9, [The arpeggiator: what is known](../reference/sylenth1-features.md#the-arpeggiator-what-is-known) (AR11–AR13, AR18, AR25), and §6 (M23).
- Lennard (the developer), KVR "Where's the gate sequencer?", [t=236247](https://www.kvraudio.com/forum/viewtopic.php?p=3367390) (16 Dec 2008): the gater always on, the step velocity and the hold buttons, "-" skipping the step, when the arp uses the step values.
- [voice-allocation.md](voice-allocation.md) (a note-off releases every voice on its key) and [legato-portamento.md](legato-portamento.md) (a key pressed while another is held is legato).
- [filters.md](filters.md): the click measure (energy above 1 kHz in a Hann window of 4096, re a unit step).
