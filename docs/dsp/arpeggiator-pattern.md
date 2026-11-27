# The arpeggiator's pattern

M1.6 task 2. [arpeggiator.md](arpeggiator.md) splits an arpeggiator into three parts: the held-note set, the pattern and the clock. This page covers the first two. Given the keys held and a step number, the pattern says which notes to play: the 10 modes, Octave, Wrap, Random's draw, the step modes' base note, and what happens when the keys change mid-sequence. The clock (Time, Gate, Swing) is task 3, and the step sequencer's velocities and ties are task 4.

- **Theory:** a mode as a function of a position in a cycle; what "the next note" means when the set changes, and why "the next higher pitch" isn't it once the keys span more than an octave; Wrap as a restart against a cap; three kinds of random; when an empty set ends a sequence.
- **Sylenth1:** what is known, from the inventory ([§9](../reference/sylenth1-features.md#the-arpeggiator-what-is-known), AR1–AR9, AR16; AR21 is new).
- **Stage 1:** a prototype with every candidate as a setting, measured on its own and rendered through the real `VoiceAllocator`; the recommendations. Chosen by the project owner on 2026-11-27, every one ([The decision](#the-decision)).
- **Stage 2:** built in `libs/dsp` as `anoesis::dsp::sequencing` (`HeldNotes`, the mode registry, `Pattern`), bit for bit the prototype as decided, with its tests, deliberate breaks and CPU ([As built](#as-built)).

Read [arpeggiator.md](arpeggiator.md) first. Its theory section introduces the modes, the Up/Down variants, the octave orders and the three rules for a changing set, and this page builds on them.

## Theory

### A mode is a walk over a cycle

Expand the held keys over the Octave range into n notes. Every mode except Random and the step modes then plays a fixed cycle of positions, and each position names one of the n notes:

| Mode | Cycle length | Note at position p |
|---|---|---|
| Up | n | p |
| Down | n | n − 1 − p |
| Up/Down, ends once | 2n − 2 (1 for n = 1) | p, then 2n − 2 − p |
| Up/Down, ends twice | 2n | p, then 2n − 1 − p |
| Down/Up (either) | as Up/Down | n − 1 minus Up/Down's |
| Ordered | n | p, in press order |
| Step | 16 (Wrap 0) | the base key + Transpose[p] |
| Chord | 16 (Wrap 0) | every key + Transpose[p] |

So a mode is three small functions: the cycle's length for n notes, the note at a position, and whether a position is on the way up (by pitch needs this). The pattern's only state is **which position comes next**. That state decides everything this page measures: how Wrap works, and what happens when the set changes.

Two orders are possible for the expansion. **Note-major** plays every key, then every key an octave up (C3 E3 G3 C4 E4 G4). **Octave-major** plays each key in every octave before the next key (C3 C4 E3 E4 G3 G4). They give the same notes in a different order.

### The next position, when the set changes

There are four candidates:

- **By counter.** The position is the step counter modulo the cycle's length. This makes the pattern a pure function of the set and the step number. But when the length changes, where the pattern lands depends on how long the sequence has been running: step 5 of a 4-note cycle is position 1, and step 6 is position 2.
- **By index.** The position goes on from where it was (the old position + 1, modulo the new length). This is the reading [arpeggiator.md](arpeggiator.md) calls "continue by index". It keeps the rhythm, but a key added below the current note makes that note repeat, and a key released below it makes the next note skip.
- **By pitch.** The next note is the one after the last note played, on its way up or down. If the last note's key is still held, that is its successor. If it isn't, it is the first note beyond where it was. This needs the last note and a search.
- **Restart.** Play the cycle's first note at the first step after any change.

**"After the last note" must mean after its *place*, not above its pitch.** Note-major with keys spread wider than an octave isn't monotonic in pitch. D3 F4 G#4 over 2 octaves is D3 F4 G#4 D4 F5 G#5. After G#4, "the next higher pitch" is F5, which skips D4. The prototype's first by-pitch rule compared sounding pitches, and in 18.6% of random changes (Up, Octave 2) it left a held key unplayed for more than a cycle. Comparing places, (octave, key) for note-major and (key, octave) for octave-major, is the cycle's own order. That is the same as pitch whenever the keys span less than an octave, and it never skips. The test "by pitch follows the cycle's order across octaves" pins it.

### Wrap: a restart or a cap

"When Wrap is set to 8 … the arranged sequence will be restarted every 8 notes" (manual p. 21). There are two ways to read that when the pattern is shorter than N:

- **Restarts:** go back to position 0 every N steps, whatever the length. Three keys at Wrap 8 play C E G C E G C E | C E G …, an 8-step figure that fits a bar of 16.
- **Shortens only:** Wrap is a cap. Three keys at Wrap 8 play C E G C E G …, and Wrap does nothing.

The two agree whenever N is at most the pattern's length, which includes the developer's example (4 keys at Wrap 4 never reach Up/Down's way down).

### Three kinds of random

With n notes, an **independent draw** repeats the last note at 1/n of steps, and some note can go unheard for a long time. A **no-repeat draw** (uniform among the others) never repeats. A **shuffle** plays every note once per cycle in a random order, and repeats only across a cycle's boundary (about 1 step in n², 6.25% at n = 4). A **walk** moves one place up or down. All four are reproducible when they draw from the seeded generator ([white-noise.md](white-noise.md)).

### When an empty set ends a sequence

Hosts send a quantised chord change as note-offs and note-ons at the same sample, and most send the offs first. If the arpeggiator checks for an empty set after each event, the set is empty for an instant, so the sequence ends and restarts. The chord change then resets the pattern, but only when the offs happen to come first. Checking **after every event at a sample** removes that dependence on event order. A further option keeps a sequence alive **until the next step**: keys that come back before then continue on the old grid, as if no gap had happened.

## Sylenth1: what is known

From the inventory ([§9](../reference/sylenth1-features.md#the-arpeggiator-what-is-known)), the parts that bear on the pattern:

- **The 10 modes, in the menu's order** (AR1, settled by the demo's popup): Up, Down, Up/Down, Up/Down2, Down/Up, Down/Up2, Random, Ordered, Step, Chord.
- **Wrap** counts notes from the sequence's start. The developer: "If you wrap at 4 and hold 4 notes, it'll wrap before it can even reach the down part of the sequence, so those will all sound as Up." Its bottom value reads "-" (AR4), and it is the step modes' only length control (AR14).
- **The sequence** runs while any key is held, restarts "at the start of the next note" after silence, and starts "at the moment you press a key". Key changes are "aligned to the arp's own sequence" (the developer, 2009 and 2017).
- **Step modes:** "Playing a series of single notes transposes the pattern"; Chord transposes chords (a tutorial).
- **Unknown:** what the "2" variants change (AR2); Octave in each mode (AR3); Wrap above a pattern's length (AR4); Random's draw (AR5); Ordered's order on a re-press (AR6); Step's base note (AR7); the rule for a changing set and the end of a sequence (AR8); a loose chord (AR9); and, new here, notes past the MIDI range (AR21).

## The prototype

[arp_pattern_candidates.hpp](../../tests/dsp/sequencing/arp_pattern_candidates.hpp) has every candidate as a setting:

- **`HeldNotes`:** one entry per MIDI key, in a 128-bit set (pitch order, the i-th lowest by popcount) and a press-order list, with each key's velocity. A key pressed again while held moves to the end of the press order. `sameAs()` compares keys and order, so a velocity change isn't a set change.
- **The registry:** the 10 modes as `constexpr` rows placed by their enum values (a `static_assert` checks the placement), as the modulation registries are. Each row has a kind (a walk in pitch order, a walk in press order, random, step or chord) and the three functions above.
- **`Pattern`:** the position, under Wrap and each continuation rule, plus Random's four draws and the step modes' base note. `next(held, settings, out)` is called once per step, and `start()` begins a sequence (R1's reset).
- **`Arp`:** a stand-in clock, which task 3 replaces. Step k of a sequence is at its start + k × 6000 samples (1/16 at 120 BPM, 48 kHz), and each note goes off at its gate. At each sample the order is: gate ends, then the key events, then the empty-set check, then the step. It sends `VoiceEvent`s to the real `VoiceAllocator` at exact samples.

Nothing in it allocates. The tests ([arp_pattern_candidates_test.cpp](../../tests/dsp/sequencing/arp_pattern_candidates_test.cpp), 14 cases) pin each mode's cycle under each reading, Wrap, the four draws, the step modes, the four rules on the theory's example, the end and restart rules, a loose chord, notes past the range, and the clock into the allocator (the same at host blocks of 1, 37 and 4096, with no allocation). The report ([arp_pattern_report.cpp](../../tests/dsp/sequencing/arp_pattern_report.cpp), hidden, `"[arp-pattern-report]"`) prints the tables below.

## What they measured

### 1. The modes and the Up/Down readings

C3 E3 G3 held, pressed G3, C3, E3. Reading **(a)**: the plain variant plays the ends once and "2" plays them twice. Reading **(b)** is the reverse.

| Mode | (a), one cycle | (b), one cycle |
|---|---|---|
| Up | C3 E3 G3 | (the same) |
| Down | G3 E3 C3 | (the same) |
| Up/Down | C3 E3 G3 E3 (4) | C3 E3 G3 G3 E3 C3 (6) |
| Up/Down2 | C3 E3 G3 G3 E3 C3 (6) | C3 E3 G3 E3 (4) |
| Down/Up | G3 E3 C3 E3 (4) | G3 E3 C3 C3 E3 G3 (6) |
| Down/Up2 | G3 E3 C3 C3 E3 G3 (6) | G3 E3 C3 E3 (4) |
| Ordered | G3 C3 E3 | (the same) |

- **Cycle lengths under (a)**, for n = 1 to 4 keys: Up/Down 1, 2, 4, 6, and Up/Down2 2, 4, 6, 8. So only the "2" variant fits bars when n is a power of 2.
- **Two keys:** Up/Down plays C G C G, the same as Up, and Up/Down2 plays C G G C.
- **One key:** every mode plays it.
- **The developer's example** (4 keys at Wrap 4): Up, Up/Down and Up/Down2 give one sequence between them under either reading, so his remark doesn't tell (a) from (b).

**Octave 2:** note-major against octave-major.

| Mode | note-major | octave-major |
|---|---|---|
| Up | C3 E3 G3 C4 E4 G4 | C3 C4 E3 E4 G3 G4 |
| Up/Down | C3 E3 G3 C4 E4 G4 E4 C4 G3 E3 | C3 C4 E3 E4 G3 G4 G3 E4 E3 C4 |
| Ordered | G3 C3 E3 G4 C4 E4 | G3 G4 C3 C4 E3 E4 |

The mean interval between consecutive notes over an Up cycle (the return included) is 6.3, 6.9 and 7.2 semitones note-major at Octave 2, 3 and 4. Octave-major's is 12.0, 16.0 and 18.0: it leaps an octave or more at almost every step.

### 2. Wrap

C3 E3 G3 at Octave 2 (6 notes). The two readings differ only when Wrap is longer than the pattern:

| Mode | Wrap | restarts every N | shortens only |
|---|---:|---|---|
| Up | 4 | C3 E3 G3 C4 \| C3 E3 G3 C4 … | (the same) |
| Up | 7 | C3 E3 G3 C4 E4 G4 C3 \| C3 … | C3 E3 G3 C4 E4 G4 \| C3 … |
| Up | 8 | C3 E3 G3 C4 E4 G4 C3 E3 \| C3 … | C3 E3 G3 C4 E4 G4 \| C3 … |
| Up/Down2 | 8 | C3 E3 G3 C4 E4 G4 G4 E4 \| C3 … | (the same: the cycle is 12) |

- **3 keys at Wrap 8, Octave 1, over a 16-step bar.** Restarts gives C E G C E G C E \| C E G C E G C E, which is two bars of the same 8-step figure. Shortens only gives a plain 3-step cycle that crosses the bar line.
- **Step, Transpose 0–15:** Wrap 0 and 16 both repeat every 16 steps, and Wrap 8 repeats every 8.

### 3. Random

C3 E3 G3 C4 (n = 4), 4000 steps, means over 10 seeds; for the longest absence, the worst seed:

| Draw | immediate repeats | largest share | longest absence (steps) | mean move (places) | same twice from one seed |
|---|---:|---:|---:|---:|---|
| independent | 25.0% | 25.7% | 38 | 1.25 | yes |
| no repeat | 0.0% | 25.5% | 29 | 1.67 | yes |
| shuffle | 6.2% | 25.0% | 7 | 1.56 | yes |
| walk | 0.0% | 33.8% | 58 | 1.00 | yes |

These numbers are the statistics AR5's protocol measures in the demo. At Octave 3, an independent draw gives each octave 32.4–33.9% of the steps. Wrap can also restart the draws, which turns Random into a repeating random riff (E3 C4 C3 C3 \| E3 C4 C3 C3 …). That is a candidate for Phase 2, not a reading of Sylenth1.

### 4. Step: the base note

A legato melody of 200 random keys, each pressed 5 ms before its step. The share of steps that play the newest key (the melody's note):

| Base | previous key released before the step (2 ms overlap) | 10 ms overlap | 60 ms overlap |
|---|---:|---:|---:|
| newest (last pressed) | 100% | 100% | 100% |
| lowest | 100% | 52.5% | 52.5% |
| highest | 100% | 49.0% | 49.0% |
| oldest | 100% | 1.5% | 1.5% |

The bases differ only while two keys overlap at a step. Then only the newest key follows a legato line. With C2 held as a pedal tone under a melody, newest and highest follow the melody, while lowest and oldest stay on C2.

### 5. A changing set

Scripted cases, 10 steps with the change before step 6 (step 5 for Ordered); the change is marked \|:

| Case | by counter | by index | by pitch | restart |
|---|---|---|---|---|
| Up C3 E3 G3, D3 added after E3 | \| D3 E3 G3 C3 D3 | \| **E3** G3 C3 D3 E3 | \| G3 C3 D3 E3 G3 | \| C3 D3 E3 G3 C3 |
| Up C3 E3 G3, A3 added after E3 | \| **E3** G3 A3 C3 E3 | \| G3 A3 C3 E3 G3 | \| G3 A3 C3 E3 G3 | \| C3 E3 G3 A3 C3 |
| Up, E3 released while it plays | \| G3 C3 G3 … | \| C3 G3 C3 … (skips G3) | \| G3 C3 G3 … | \| C3 G3 C3 … |
| Up, C3 released after E3 | \| G3 E3 G3 … | \| **E3** G3 E3 … | \| G3 E3 G3 … | \| **E3** G3 E3 … |
| Up C3 E3 G3 → D3 F3 A3, legato | \| A3 D3 F3 … | \| A3 D3 F3 … | \| F3 A3 D3 … | \| D3 F3 A3 … |
| Up/Down C3 E3 G3 C4, D3 added on the way down | \| G3 E3 D3 C3 … | \| G3 E3 D3 C3 … | \| E3 D3 C3 D3 … | \| C3 D3 E3 G3 … |

(Bold: a repeat of the note before the change. The note before the change is E3 in the first four rows, and G3 in the Up/Down row.)

**2000 random changes per row.** Each trial holds 3–5 keys from C3–C5, plays 4–11 steps, then adds or releases one key (at least 2 stay held). It then plays two of the new cycles. The columns:

- **Repeat:** the note after the change is the note before it.
- **Unheard:** a key held throughout goes unplayed for more than a cycle (the longer of the two).
- **Off course:** the note after the change isn't the one after the last note played, on its way. This is by pitch's note by definition, so by pitch always scores 0%.

| Mode | Rule | repeat | unheard | off course |
|---|---|---:|---:|---:|
| Up, Octave 1 | by counter | 30.8% | 73.5% | 85.0% |
| | by index | 17.4% | 23.6% | 36.0% |
| | by pitch | 0.0% | 0.0% | 0.0% |
| | restart | 25.4% | 57.5% | 70.4% |
| Up, Octave 2 | by counter | 22.4% | 73.9% | 95.2% |
| | by index | 27.6% | 44.5% | 71.2% |
| | by pitch | 0.7% | 0.0% | 0.0% |
| | restart | 11.0% | 33.5% | 85.5% |
| Up/Down, Octave 1 | by counter | 29.6% | 53.5% | 77.1% |
| | by index | 34.5% | 17.7% | 56.1% |
| | by pitch | 2.2% | 0.0% | 0.0% |
| | restart | 17.5% | 20.4% | 76.5% |
| Up/Down, Octave 2 | by counter | 23.4% | 22.6% | 87.9% |
| | by index | 24.5% | 16.2% | 82.7% |
| | by pitch | 1.4% | 0.0% | 0.0% |
| | restart | 4.3% | 0.0% | 95.2% |
| Up/Down2, Octave 1 | by counter | 31.1% | 15.6% | 82.4% |
| | by index | 38.7% | 6.0% | 56.5% |
| | by pitch | 22.9% | 0.0% | 0.0% |
| | restart | 22.6% | 3.5% | 67.9% |
| Up/Down2, Octave 2 | by counter | 27.6% | 12.5% | 92.5% |
| | by index | 27.6% | 12.5% | 92.5% |
| | by pitch | 12.2% | 0.0% | 0.0% |
| | restart | 0.5% | 0.0% | 95.2% |

- **By pitch never leaves a key unheard**, once it compares places (with sounding pitches it left 18.6% unheard in Up at Octave 2, above). It repeats a note only at the turns. Up/Down2's repeats there are the variant's own: it plays both ends twice, 2 of every 2n steps, which is 20–33% for 3–5 keys.
- **By index repeats or skips** at 17–39% of changes, and it is "off course" at 36–93%.
- **By counter is the worst of the four.** Where it lands depends on how long the sequence has run. It equals by index until the sequence has played a whole cycle, which is why the Up/Down2, Octave 2 rows are identical: the runs before the change are shorter than its cycle.
- **Restart** puts every change at the cycle's start, so the figure stumbles at each chord change.

### 6. The end of a sequence

Up, C3 E3 G3 from sample 0, then D3 F3 A3 near step 4 (24000), by index. The table gives the first step of the new chord: its sample, and its index in the sequence (#0 is a restart).

| Style | after each event | after each sample | until the next step |
|---|---|---|---|
| quantised, offs then ons on the step | 24000, **#0** | 24000, #4 | 24000, #4 |
| quantised, ons then offs on the step | 24000, #4 | 24000, #4 | 24000, #4 |
| legato, 10 ms overlap across the step | 24000, #4 | 24000, #4 | 24000, #4 |
| a 20 ms gap, the new chord 3 ms late | 24144, #0 | 24144, #0 | 24144, #0 |
| a 50 ms gap, the new chord 5 ms late | 24240, #0 | 24240, #0 | 24240, #0 |
| a 20 ms gap, the new chord 3 ms early | 23856, #0 | 23856, #0 | **24000, #4** |
| a rest of 2 steps, then 3 ms late | 36144, #0 | 36144, #0 | 36144, #0 |

- **After each event**, a quantised chord change restarts the pattern only when the host sends the offs first. After each sample, the event order doesn't matter.
- **Until the next step** differs only when the keys come back before the next step. Then the sequence goes on, on its own grid, which corrects a player's early chord. A late one already follows the restart. Under the developer's rule ("restart its sequence at the start of the next note"), every real gap restarts at the press.
- **The last note:** one key released at 30% of its step at Gate 80%. At its gate, it sounds until 105.0 ms (the 100 ms gate plus the 5 ms release). Ended at the release, it sounds until 42.5 ms.

### 7. A loose chord

C3 E3 G3 pressed one after another, `spread` apart, in each of the 6 orders; Up. *Gather*: the first step waits that long for more keys. The columns:

- **Lowest first:** the first note is C3.
- **Whole first cycle:** the first 3 steps play each key once.

| Spread | gather | delay | lowest first | whole first cycle (counter / index / pitch / restart) |
|---:|---:|---:|---:|---|
| 0 ms | 0 | 0 | 6/6 | 6 / 6 / 6 / 6 |
| 1–40 ms | 0 | 0 | 2/6 | 2 / 2 / 6 / 2 |
| 2 ms | 5 ms | 5 ms | 6/6 | 6 / 6 / 6 / 6 |
| 5 ms | 5 ms | 5 ms | 4/6 | 4 / 4 / 6 / 0 |
| 10 ms | 20 ms | 20 ms | 6/6 | 6 / 6 / 6 / 6 |
| 20 ms | 10 ms | 10 ms | 2/6 | 2 / 2 / 6 / 2 |

- **With no gather, a loose chord starts on whichever key came first**, as AR9 hypothesises: the lowest only when it was pressed first, 2 of 6 orders.
- **A gather window helps only when it is longer than the spread**, and it delays every phrase by its whole length, including phrases played exactly on the grid. That contradicts the developer's "at the moment you press a key".
- **By pitch makes every first cycle whole**, at no delay: after a first note of G3 it continues C3, E3. By index and restart replay or skip a key in 4 of the 6 orders.

### 8. Notes past the MIDI range

Today the allocator clamps a note to 0–127, so a note past the range plays at the wrong pitch:

| Case | clamp | skip | fold |
|---|---|---|---|
| Up, Octave 4, C7 E7 | … C9 E9 **G9 G9** | … C9 E9 – – | … C9 E9 C9 E9 |
| Step from C9 (120), Transpose 0, +12, +24, −24 | C9 G9 G9 C7 | C9 – – C7 | C9 C9 C9 C7 |
| Step from A#-1 (10), Transpose 0, +12, +24, −24 | … **C-1** | … – | … A#-1 |

At 48 kHz, G9 is 12.5 kHz, and a note an octave above it is past Nyquist, where the oscillators fade it out anyway ([oscillator-range.md](oscillator-range.md)). Clamping replaces a note that would be inaudible with a wrong G9.

### 9. Renders, block sizes and allocation

A script with a chord, a key added and one released, silence, and a loose chord (76000 samples), rendered through the real `VoiceAllocator` on `dsp::Voice` (a sine per note, filters bypassed). Each candidate is diffed against the first of its group:

| Question | Candidate | first difference (sample) | peak |
|---|---|---:|---:|
| Up/Down's reading | (b) against (a) | 37001 | +3.0 dBFS |
| Octave order | octave-major against note-major | 7001 | +3.0 dBFS |
| A changing set | by index against by counter | identical | |
| | by pitch / restart against by counter | 25001 | +3.0 dBFS |
| The last note | at the release against at its gate | 50000 | −3.0 dBFS |
| A loose chord | gathered 5 ms against at the press | 1001 | +3.0 dBFS |

(+3.0 dBFS is two different unit sines on a centred voice. By counter and by index agree here because the script's changes come before the first cycle ends.)

- **Block sizes:** every mode × every changing-set rule × Octave 1 and 3 (Wrap 5) renders the same to the bit at host blocks of 1, 37 and 4096: 80 of 80.
- **Allocation:** none.

### CPU

One step of the pattern (`tools/bench.sh "[arp-pattern]"`, four runs, medians; [baselines](../performance/baselines.md#2026-11-27-m16-the-arpeggiators-pattern-stage-1)):

| Benchmark | ns per step |
|---|---:|
| Up, 3 keys | 18.5 |
| Up, 128 keys, Octave 4 | 35.6 |
| Ordered, 128 keys, Octave 4 | 17.2 |
| Random shuffle, 128 keys, Octave 4 | 39.1 |
| Chord, 128 keys (128 notes) | 1784 |
| by index, a change every step, Up/Down, 128 keys, Octave 4 | 38.5 |
| by pitch, a change every step, Up/Down, 128 keys, Octave 4 | 4369 |
| a key pressed and released (16 held) | 4.6 |
| the stand-in clock, keys held, no event, per 512-sample block | 3 |

A step comes at most once every 900 samples (1/64 at 200 BPM, 48 kHz). So even by pitch's worst case, its search over a 1022-step cycle after a change at every step, is under 5 ns per sample. A held chord costs nothing between steps. The Chord row is O(n²) in the set's select (each `sorted(i)` clears i bits), and stage 2 can walk the bits once instead.

## Recommendations

*Stage 1's recommendations, as written. Chosen by the project owner on 2026-11-27, every one ([The decision](#the-decision), [As built](#as-built)).*

| # | Question | Recommendation | Why | Alternatives | Settled by |
|---|---|---|---|---|---|
| 1 | **Where it lives** | A new area, **`libs/dsp/include/anoesis/dsp/sequencing/`**, namespace `anoesis::dsp::sequencing`: `held_notes.hpp`, `arp_modes.hpp` (the registry) and `arp_pattern.hpp`. Task 3's clock goes beside them. | The arpeggiator works on notes, not audio, so it belongs in neither `voice/` nor `control/`. The Rack modules (R1) reuse the pattern on its own. | `voice/arpeggiator/`; `control/`. | (ours) |
| 2 | **The mode interface** | **A `constexpr` registry of rows placed by their enum values**, checked by `static_assert`, as the modulation registries are: a key, a kind (pitch-order walk, press-order walk, random, step, chord), and for the walks the cycle's length, the note at a position, and the direction at a position. The menu's order is the enum's (AR1). | A Phase 2 walk is one row. A new kind is one branch in `Pattern`. It needs no RTTI and can be tested at compile time, and a step costs nanoseconds either way. | A `switch` over the enum (Phase 2 edits it); a virtual interface. | AR1; CLAUDE.md's registry rule |
| 3 | **The held-note set** | **One entry per MIDI key (128)**: a 128-bit set for pitch order, a press-order list and each key's velocity, fixed size and with no allocation. A key pressed again while held moves to the end of the press order and takes its new velocity. A velocity change alone isn't a set change. | Every key can be held, so the set has no limit to reach (AR17's v1.21 limit). Pressing and releasing a key costs 4.6 ns. | A sorted array (a shift per press); a smaller limit. | AR6, AR17 |
| 4 | **Up/Down and Up/Down2** | **Reading (a): the plain variant plays the top and bottom once (2n − 2 steps); "2" plays them twice (2n).** Down/Up likewise, from the top. One key plays the key. | It is the common convention (Novation, Steinberg). It also gives "2" the bar-friendly length of 2n. If AR2 finds the reverse, the swap is one flag in each row. | (b), the reverse. | AR2 |
| 5 | **Octave** | **Note-major.** Up/Down turns at the top of the top octave. Ordered repeats the press order in each octave. Random draws from the expanded set (a third per octave at Octave 3). **Ignored in the step modes**, whose Transpose spans ±2 octaves. | It is the common order and what "range" suggests. Its mean interval is 6.3–7.2 semitones, against octave-major's 12–18 (a leap at almost every step). | Octave-major; a pass per octave in the step modes. | AR3 |
| 6 | **Wrap** | **Restarts the pattern at its first position every N steps, counting steps as played, whatever the pattern's length.** 0 ("-") is off: each mode's own length, 16 steps in the step modes. **Wrap doesn't apply to Random**, which has no position. | It is the manual's "restarted every 8 notes". It agrees with the developer's example, and it is the only reading under which Wrap fits a short pattern to a bar (3 keys at Wrap 8). | Shortens only (Wrap above the length does nothing); Wrap repeats Random's draws (a Phase 2 riff). | AR4, AR5 |
| 7 | **Random** | **An independent uniform draw over the expanded set at each step**, from the arpeggiator's own `Random`. It is seeded from the instance's seed, reset at `prepare()`/`reset()`, and continues across sequences, so the same MIDI from the same reset renders the same notes. | AR5's hypothesis, and the plainest reading of "Random will play random sequences". Its 25% repeat rate is the demo's test. | No repeat; a shuffle (every note once per cycle, never absent more than 7 steps at n = 4); a walk. | AR5 |
| 8 | **Step and Chord** | **Step plays from the newest key held** (the last pressed), plus each step's Transpose. **Chord plays every held key** plus the Transpose. A key change doesn't restart the pattern: the position goes on (rule 9). | Only the newest key follows a legato line (100% of steps, against 1.5–52.5% for the other bases), and with no overlap all four bases are the same. That fits "playing a series of single notes transposes the pattern". | Lowest, highest or oldest (a pedal tone holds the pattern); a restart at each key. | AR7 |
| 9 | **A changing set** | **By index**: the position goes on from where it was, modulo the new cycle. Keep the rule as one function in `Pattern` that chooses the position after a change, so M1.13 can switch it to by pitch at little cost. | It is the hypothesis (AR8), and it fits the developer's "aligned to the arp's own sequence". It keeps the pattern's rhythm and Wrap's phase, and it needs no search. | **By pitch, measured as the best:** no key ever unheard, repeats only at the turns, a loose chord's first cycle always whole. It costs state, the search above and the "place" rule. By counter (worst on every measure); restart (stumbles at every change). | AR8 |
| 10 | **When a sequence ends** | **After every event at a sample**, an empty set ends the sequence, and the next key restarts it at its press (step 0 there). Key events at a sample come before that sample's step, so a quantised change plays the new chord on time. | A quantised chord change no longer restarts the pattern just because the host sent the offs first. Every real gap restarts at the press, as the developer describes. | After each event (depends on the host's event order); until the next step (keeps the grid when keys come back before it). | AR8 |
| 11 | **The last note** | **Every note ends at its gate**, including after the last key goes up: key releases change only the set. | "The arp plays its own sequence, not the MIDI sequence." A note doesn't get shorter because of when a key went up. | End at the release (42.5 ms against 105 ms in the case above). | AR8 |
| 12 | **A loose chord** | **No gather window:** the first step plays at the first press, with the keys held then. The others join at the next step. | It is the developer's "at the moment you press a key", and a window delays every phrase, on the grid or not, by its whole length. Quantised MIDI is unaffected either way. | A 5–20 ms window (right only when it is longer than the spread). | AR9 |
| 13 | **Notes past 0–127** | **Skipped:** the step plays nothing (a rest) for that note. In Chord, only that note is dropped. | A clamp plays a wrong note (G9 repeated, or C-1), and a fold repeats notes. Above G9 the note would be past Nyquist anyway. | Clamp (the allocator today); fold by octaves. | AR21 (new) |
| 14 | **Velocity** | Each note carries its own key's velocity (Key mode). The other four modes are task 4's. | The set already holds each key's velocity. | (none) | AR13 (task 4) |

### What the library needs (stage 2)

- **`sequencing::HeldNotes`**, `sequencing::ArpMode` (the enum in the menu's order), `sequencing::modeRows` and **`sequencing::Pattern`**, as decided. The settings Mode, Octave and Wrap are read at each step. The step modes' 16 transposes are a fixed array here, and task 4 owns their parameters.
- **Stage 2 isn't wired into the engine yet.** Task 3's clock calls `next()`, and task 5 puts it before the allocator. Until then it is a library piece with its own tests.
- **Tests first:** bit for bit the prototype's notes as decided, for every mode × Octave 1–4 × Wrap 0–16 over random sets, and for random set changes; the same at host blocks of 1, 37 and 4096 through the stand-in clock and the real allocator; no allocation; reproducible Random; `start()` as an external reset (R1).
- **CPU:** a step stays in tens of nanoseconds for a held chord; walk the set's bits once for Chord.

### What this pushes on to later tasks

- **Task 3 (the clock):** it calls `Pattern::next()` once per step and `start()` at a sequence's start. At each sample it applies, in order: gate ends, then the key events, then the empty-set check (recommendation 10), then the step. A gate-0 or 100% step is the clock's question.
- **Task 4 (the step sequencer):** in the step modes, the step's velocity and Hold are read at the same position as its Transpose. In the note modes with a Step velocity mode, which counter drives the step row (and whether a rest consumes a note) is AR12's question.
- **Task 5 (into the voices):** skipped notes never reach the allocator, so its clamp is no longer reached. The switch, the pedal and the limit are AR16 and AR17.
- **M1.9:** Mode's 10 entries in the menu's order, Octave 1–4, Wrap 0–16 with 0 shown as "-".
- **The inventory:** AR2–AR9 annotated with stage 1's findings, and AR21 new (notes past the range). AR5's protocol adds Random at Wrap 4 (does it repeat?).

## The decision

Chosen by the project owner on 2026-11-27: every recommendation (Decisions log).

- **Where and how:** a new `sequencing` area in `libs/dsp` (`anoesis::dsp::sequencing`: `held_notes.hpp`, `arp_modes.hpp`, `arp_pattern.hpp`); the 10 modes as a `constexpr` registry placed by their enum values, in the menu's order.
- **The held set:** one entry per MIDI key, in pitch order and press order with each key's velocity. A re-pressed key moves to the end of the press order, and a velocity change alone isn't a set change.
- **The modes:**
  - plain Up/Down and Down/Up play the ends once (2n − 2 steps), and the "2" variants twice (2n);
  - octaves note-major, and ignored in the step modes;
  - Wrap restarts every N steps, whatever the pattern's length; 0 is off (16 steps in the step modes), and Wrap doesn't apply to Random;
  - Random is an independent draw from the arpeggiator's own seeded generator, reset at `prepare()`/`reset()`;
  - Step plays from the newest key held, and Chord from every key.
- **A changing set:** by index, as one replaceable function in `Pattern`, so M1.13 can switch it to by pitch (in the cycle's own order).
- **The sequence:** the empty-set check runs after every event at a sample, and a key after silence restarts the sequence at its press. Every note ends at its gate. There is no gather window.
- **Notes past 0–127** are skipped: that note is a rest.
- **Hand-offs:** to tasks 3, 4 and 5 and M1.9, as listed under [What this pushes on to later tasks](#what-this-pushes-on-to-later-tasks).

**The inventory:** AR2–AR9 and AR21 keep their hypotheses, and the demo settles them in M1.13.

## As built

Stage 2 (2026-11-27) built the decision in a new area of `libs/dsp`, [sequencing/](../../libs/dsp/include/anoesis/dsp/sequencing/), namespace `anoesis::dsp::sequencing`. It is the stage-1 prototype in its default settings (which are the decided ones) to the bit, and nothing in it allocates. It isn't wired into anything yet: task 3's clock calls it, and task 5 puts it before the allocator.

### The structure

- **[held_notes.hpp](../../libs/dsp/include/anoesis/dsp/sequencing/held_notes.hpp), `HeldNotes`:** one entry per MIDI key (`keyCount`, 128). Pitch order is two 64-bit words: `sorted(i)` finds the i-th lowest key by popcount, and **`forEachSorted(f)` walks the bits once**, lowest first. Press order is a list (`pressed(i)`, `newest()`). A key pressed again while held moves to the end of the press order and takes its new velocity. Velocities are held to 1–127, and keys outside 0–127 are ignored. `sameAs()` compares the keys and their press order, so a velocity change alone isn't a set change. 280 bytes.
- **[arp_modes.hpp](../../libs/dsp/include/anoesis/dsp/sequencing/arp_modes.hpp), the registry:** `ArpMode` in the menu's order (up, down, upDown, upDown2, downUp, downUp2, random, ordered, step, chord). `modeEntries` lists each row with its enum value, `modeRows` places them by it, and two `static_assert`s check that every mode has exactly one row and that every row has its functions. A row is a key (the prototype's, for presets), a `ModeKind` (pitch-order walk, press-order walk, random, step, chord) and three functions of n, the number of notes in the expanded set: `length(n)`, `index(p, n)` and `ascending(p, n)`. The plain Up/Down and Down/Up have `turnOnceLength` (2n − 2, 1 for n = 1) and the "2" variants `turnTwiceLength` (2n), so AR2's swap, if the demo asks for it, is in four rows. Unlike the modulation registries, the rows carry their keys: the mode menu's saved values are the arpeggiator's own, and a test pins them to the prototype's.
- **[arp_pattern.hpp](../../libs/dsp/include/anoesis/dsp/sequencing/arp_pattern.hpp), `Pattern`:** `Pattern(seed)`, `reset()` (as prepared: a new sequence, and Random's stream from its seed), `start()` (a new sequence; also R1's external reset; Random's stream goes on), `next(held, settings, out)` once per step, and `steps()`. `PatternSettings` carries only the decided controls: `mode`, `octaves` (held to 1–4), `wrap` (0–16, above 16 is 16) and the 16 `transpose`s. The settings are read at every step. `StepNotes` holds up to 128 notes, each a key and its velocity; `add()` drops a note outside 0–127, which is the skip.
  - **The walks:** n = keys × octaves, the position from Wrap and the continuation, the expanded index from the row, and then note-major: the key `e mod keys` (in pitch or press order) and the octave `e / keys`.
  - **Random:** `uniform(n)`, Lemire's multiply-shift of `nextUint32()` (the high 32 bits of 32 random bits times n), from the pattern's own `dsp::Random`. It has no position, so Wrap doesn't touch it.
  - **Step and Chord:** a 16-step position under Wrap; Step adds the step's transpose to `newest()`, and Chord to every key, through `forEachSorted()`. That makes Chord O(n), not stage 1's O(n²) (each `sorted(i)` cleared i bits).
  - **Wrap:** a count of steps since the last restart. When it reaches Wrap, the position goes back to 0, whatever the cycle's length.
  - **A changing set: `continued(length)`,** one private function, is the only place the rule lives. By index, it is the old cycle's next position, modulo the new cycle's length. For an unchanged set that is simply the next position. M1.13 would replace this one function to continue by pitch, which needs the last note's place in the cycle's own order and its direction.
  - **An empty set** plays nothing and leaves the pattern where it was. The prototype never sees one, because its clock ends the sequence first, and task 3's clock will do the same.

Everything is `noexcept`, with fixed sizes, no allocation, no exceptions, RTTI or OS calls. It uses C++20 (`<bit>`, `<span>`, `std::cmp_less`, designated initializers) and nothing from C++23, so R0's Rack build can include it if its standard reaches C++20.

### What differs from the prototype, and why

Nothing in what it plays. The library drops what the decision didn't choose: the other candidates' settings and state, and the copy of the held set the prototype made at every step to detect a change, which by index doesn't need. One reading is worth stating, because the plan's shorthand for by index ("the old position + 1, modulo the new cycle") could be read two ways. The prototype keeps the next position modulo the *old* cycle, and then takes it modulo the new one. So when the old cycle has just ended, a longer new cycle starts at its position 0, not at old + 1 (C3 E3 G3, A3 added after G3: C3 E3 G3 A3, not A3 first). The library does the same, and a test pins it.

### Tests (stage 2)

[arp_pattern_test.cpp](../../tests/dsp/sequencing/arp_pattern_test.cpp), 20 cases (`[sequencing]`), with [arp_library_clock.hpp](../../tests/dsp/sequencing/arp_library_clock.hpp), a copy of the stand-in clock with only the decided rules, driving the library:

- **The pieces on their own:**
  - `HeldNotes`: both orders, a re-press, a release, both 64-bit words, keys and velocities past the range, all 128 keys held, `forEachSorted()`, and `sameAs()` (a velocity change alone is the same set; order, fewer keys or another key isn't);
  - the registry: placement (each entry's row at its enum value, and `static_assert`s on the kinds), the menu's order, the keys unique and the prototype's; each walk's length, index and direction for n = 1–6;
  - each mode's cycle on C3 E3 G3, one and two keys; Octave note-major (Up/Down turning at the top of the top octave, Ordered repeating the press order, 0 counting as 1 and 9 as 4, Random a third per octave at Octave 3, the step modes ignoring it); Wrap restarting shorter and longer than the pattern, the developer's example, above 16, the step modes at 0, 16 and 5, Random untouched; Step from the newest key and Chord from every key, with their velocities; a changing set by index on the doc's cases; notes past the range (Up at Octave 4, Step from C9 and from A#-1, Chord dropping only the one note); each note's velocity; an empty set; Random reproducible from its seed, `reset()` repeating the draws and `start()` continuing them, and `start()` mid-sequence playing as a fresh pattern, Wrap's count included.
- **Bit for bit the prototype**, every step's notes and velocities, side by side from the same seed:
  - every mode × Octave 1–4 × Wrap 0–16 over random sets of 1–40 keys (some anywhere in 0–127) with random velocities and transposes (some past ±24), each from its own seed: 190,400 steps;
  - the same 680 settings with keys pressed, re-pressed and released at random between steps (48,999 changes over 97,920 steps);
  - the mode, Octave and Wrap changed at random between steps;
  - the transposes and notes past the range, at Octave 4.
- **Through the real `VoiceAllocator`:** the library's clock at host blocks of 1, 37 and 4096 against the prototype's `Arp`, to the bit, with no allocation (`AllocationCounter`), on stage 1's scripts: the busy script (every mode, at Octave 1 Wrap 0 and at Octave 3 Wrap 5 with transposes), a quantised chord change and a gap shorter than a step (Octave 4, Wrap 16, transposes up to ±24) and a legato melody, for six modes. 96 library renders, every one the prototype's.

The prototype is unchanged: its 14 cases pass, and its report prints the same tables.

**Red first.** Against inert headers, the registry's `static_assert`s failed to compile. With those set aside, 19 of the 20 cases failed. The empty-set case passed, since an inert pattern plays nothing; a deliberate break below covers it.

**Deliberate breaks:** 22 single mutations, each tried alone and reverted. All 22 are caught, by 1–10 failing cases each:

- **the modes:** the Up/Down variants swapped (8 cases); an off-by-one in the turn's index, so the plain variant repeats the top (8); Ordered in pitch order (7);
- **Octave:** octave-major (10); Octave not held to 4 (1, after a fix below); Random ignoring Octave (8);
- **Wrap:** shortening only (5); applying to Random by restarting its draws (7); the step modes 8 steps long at Wrap 0 (5);
- **a changing set:** by counter (9); by index read as the old position + 1 modulo the new cycle (5); a restart when the length changes (2);
- **the step modes and the range:** Step from the lowest key (7); a clamp in place of the skip (5); Chord's notes all at the newest key's velocity (4);
- **the held set:** a re-pressed key keeping its place in the press order (5); `sameAs()` ignoring the press order (1); a walk's note taking the velocity of the sounding note instead of its key's (5);
- **Random and the sequence:** `reset()` keeping Random's stream (1); `start()` restarting it (3); a draw by modulo in place of multiply-shift (6); an empty set counting as a step (1).

One survived its first run: Octave not held to 4. The test compared 8 steps at Octave 9 with 8 at Octave 4, and two keys over 4 octaves are exactly 8 notes, so the steps agreed. The test now plays 10 steps: the ninth must be C3 again, not C7. With that, it fails. One break first didn't compile (an unused parameter), and was rewritten to compile.

### CPU (stage 2)

One step (`tools/bench.sh "[arp-pattern]"`, four runs, medians, ns per step; [baselines](../performance/baselines.md#2026-11-27-m16-the-arpeggiators-pattern-as-built)). The prototype runs again beside the library in the same build:

| Benchmark | prototype | library |
|---|---:|---:|
| Up, 3 keys | 18.6 | 6.1 |
| Up, 128 keys, Octave 4 | 35.5 | 21.7 |
| Ordered, 128 keys, Octave 4 | 17.2 | 6.6 |
| Chord, 128 keys (128 notes) | 1,880 | 125 |
| Random (independent), 128 keys, Octave 4 | 40.1 | 31.3 |
| by index, a change every step, Up/Down, 128 keys, Octave 4 | 38.3 | 27.5 |
| a key pressed and released, 16 held | 4.6 | 4.7 |
| the stand-in clock, keys held, no event, per 512-sample block | 3 | 4 |

- **Every step is cheaper.** The prototype copied the held set (280 bytes) at every step to detect a change, which by index doesn't need. That copy was most of a small set's step (18.6 → 6.1 ns).
- **Chord is 15× cheaper** (1,880 → 125 ns for 128 notes), because it walks the set's bits once instead of calling `sorted(i)` for each key (O(n²)).
- **A key press and release costs what it did.** A first version, with hand-written loops in place of `std::ranges::find` and `std::copy`, cost 6.9 ns and was changed back.
- **The clock rows** are the tests' stand-in clock on each pattern, a few nanoseconds per block between steps either way.

A step comes at most once every 900 samples (1/64 at 200 BPM, 48 kHz), so even Chord over all 128 keys is under 0.2 ns per sample.

## References

- [arpeggiator.md](arpeggiator.md) and its references (the manual pp. 20–22; the developer on KVR; the preset template; Novation's and Steinberg's Up/Down 2).
- Inventory §9, [The arpeggiator: what is known](../reference/sylenth1-features.md#the-arpeggiator-what-is-known), AR1–AR21.
- D. Lemire, "Fast Random Integer Generation in an Interval", *ACM TOMACS* 29(1), 2019: the multiply-shift map from 32 random bits to [0, n) used for the draws.
