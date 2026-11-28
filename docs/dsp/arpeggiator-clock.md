# The arpeggiator's clock

The clock tells the arpeggiator **when**: the sample at which each step starts, the sample at which each note's gate ends, and the step number it hands to the pattern ([arpeggiator-pattern.md](arpeggiator-pattern.md)). This page covers M1.6 task 3, stage 1:

- **Theory:** a step's position as an exact number; a 64-bit phase against an exact ratio; what a tempo change and a ramp do to a running sequence; the gate; swing and its laws; the onset's fraction of a sample; the order of events at one sample; an external clock.
- **Sylenth1:** what is known about Time, Gate and Swing, and what isn't.
- **The prototype** and **what it measured**, candidate by candidate.
- **Recommendations** for the project owner's decision, what the library needs in stage 2, and what this pushes on to later tasks.

Read [tempo-sync.md](tempo-sync.md) (exact note values, `HostTempo`, the three-hour test) and [arpeggiator.md](arpeggiator.md) (the clock's place) first.

## Theory

### A position, not a sum

A sequence starts at a sample t₀ (the key press, S7). With a step of L samples, step k starts at the first sample at or after t₀ + k·L, so its sample is t₀ + ⌈k·L⌉. L is rarely a whole number: 1/8T at 93 BPM and 44.1 kHz is 294000/31 samples. Adding a rounded L to the last onset drifts by the rounding error at every step, and tempo-sync.md measured a float accumulator 5 s out after three hours. So every event is a **position** (a number of steps from the sequence's start) turned into a sample by one rounding, never by adding rounded lengths. The same rule makes the output independent of the host's block size: a position doesn't know where a block starts.

There are two exact ways to turn a position into a sample:

- **An exact ratio.** Keep L as a fraction num/den of integers (60 · fs · the note value's quarter notes over the tempo), and compute ⌈p · num / den⌉ for a position p in integers. It is exact for any rational tempo, but a tempo change means a new fraction, and keeping the position within a step across the change makes the denominators grow without bound. So it can only re-anchor at an onset, where it rounds once.
- **A 64-bit phase.** Keep the position as whole steps plus a fraction in units of 2⁻⁶⁴, advanced by an integer increment ≈ 2⁶⁴ / L per sample (the LFO's phase, one level up). The sample of a target position is the current sample plus ⌈distance / increment⌉, which needs a 128-bit by 64-bit division. A tempo change only changes the increment, so the position is continuous at the change, at any tempo, even one the host reports as an arbitrary double.

The increment is rounded, and the direction matters. Where a position falls exactly on a sample (step 31 at 1/8T, 93 BPM; every step at 1/16, 120 BPM, 48 kHz), an increment rounded down never quite reaches the target, and that step lands one sample late. Rounded up, the phase runs ahead by at most n · 2⁻⁶⁴ of a step after n samples (about 10⁻¹⁰ of a sample in three hours), which can't move an onset unless the exact time is within that distance above a whole sample.

### Tempo changes and ramps

A tempo **step** in the middle of a step leaves three choices: keep the fraction of the step already played and play the rest at the new rate (the LFO's rule, S9), let the step in progress finish at the old rate, or start a new step at the change. Only the first keeps the rhythm's phase. The second delays the change by up to a step, and the third plays a short step (a stumble).

A tempo **ramp** is reported once per host block, as the tempo at the block's start. A clock that holds that tempo for the block lags behind the host's grid by about half a block's tempo change per block, as tempo-sync.md measured for the LFOs. A clock can correct the lag by reading the host's position (quarter notes) at each block and nudging its rate so it meets the position at the block's end, but then it follows the position, including small locates, which the arpeggiator otherwise ignores (S11).

### The gate

Gate is the note's length as a fraction of a step. Its end is a position too (onset + Gate × length), turned into a sample by the same rounding, so a gate end never drifts either. At Gate 100% the end and the next onset are the same position, so they fall on the same sample, and the order of events decides whether the note retriggers (the off first) or overlaps (the on first). Gate 0 needs a rule: no note, or a note of one sample. A tempo change while a note sounds can move its end (the end is a position, and keeps its share of the step) or not (the end was fixed as a sample at the onset).

### Swing

Swing delays every second step of each pair by a fraction d of a step. The pair's ratio is (1 + d)/2: 50% is straight, 66.7% a triplet shuffle, 75% a dotted feel. A knob value s maps to d through a law. Three questions follow the law:

- **Which steps swing.** The odd steps counted from the sequence's start, the same count restarted at each Wrap restart (which, at an odd Wrap, puts two straight steps together), or the odd slots of the host's grid (which needs the position).
- **The gate under swing.** A fraction of each step's own (swung) length keeps the duty: a long step's note is long. A fraction of the straight length keeps every note the same, but at a high Gate the short step's note runs past the next onset.
- **Other note values.** The delay is a fraction of the step, so it applies the same way to dotted and triplet values.

### The onset's fraction of a sample

The exact time of step k usually falls between samples. The note starts on the next one, so the onset is up to a sample late, and the lateness has a pattern (at 1/8T, 93 BPM, 44.1 kHz it cycles through the 31 fractions j/31). `OscillatorSlot::noteOn(since)` already exists for this ([oscillator-range.md](oscillator-range.md)): it starts the oscillators as if the note-on had come `since` samples earlier. But `dsp::Voice`'s note-on doesn't pass it, and the amp envelope (`Adsr`) has no sub-sample start.

### Events at one sample

A sample can hold a gate end, key events, the end of a sequence and a step. Task 2 fixed the order (gate ends, then keys, then the empty-set check, then the step) so that a quantised chord change neither restarts the pattern nor depends on the host's order of offs and ons. The clock adds two kinds: a tempo change (first, so every event at that sample sees the new rate) and, for an external clock, a reset and a tick.

### An external clock

A VCV Rack module (R1) has no tempo: a clock input sends ticks, and a reset input restarts the pattern. Each tick is a step. A gate needs a length, and the clock can only know the past: the last interval between ticks, or a tempo set elsewhere. A third option ignores Gate and ends each note at the next tick.

## Sylenth1: what is known

The full table, with sources and ratings, is in the inventory: [§9, The arpeggiator: what is known](../reference/sylenth1-features.md#the-arpeggiator-what-is-known) (AR10, AR15, AR22–AR24) and [§8](../reference/sylenth1-features.md#8-tempo-sync-pp-12-20) (S1, S4, S7–S10). In short:

- **Time.** The manual: "sets the duration between two successive notes". The template's synced range is 1/1 to 1/64 (S1; the full list isn't known). With Sync off, users say Time shows milliseconds (2011; and a user of another synth, 2017, who used Sylenth1's "arp sync off" to set the speed in ms, read in a search summary only). Whether ms is absolute or tempo-relative is S4.
- **Gate.** "When the Gate is set halfway this means the length of each note is half of the time between two successive notes." The demo's LCD reads "50.00 %" at the centre, so Gate is continuous to two decimals. A 2022 preset recipe gives "Gate - 50%". What 100% and 0 do is unknown (AR10).
- **Swing.** Added in v3.050 (15 January 2019); a user saw it in the demo by 17 January ("never noticed the swing control in the arp"). In the v3.050 beta thread users only welcome it, and the developer says nothing about it there. The knob is marked 0, 100 and 200, and both presets the project owner saw sit at 0. A 2022 preset recipe writes "Swing - 0" beside "Time - 1/8" and "Gate - 50%": a bare number where Gate has a %. In 2009 a user suggested a swing that "could just use whatever time interval value the arp is set to", which is a request, not a description. **Nothing says what 100 or 200 means, which steps it moves, or how the LCD shows it** (AR15, AR22).
- **The sequence's clock.** The developer: the arpeggiator "locks to host tempo, but not to song position", and "It'll start the arpeggiator at the moment you press a key" (2017, S7). Key changes are "aligned to the arp's own sequence" (2009). v3.040 "Fixes Arpeggiator host tempo sync problem" (2018), with no detail.
- **Not found:** the transport stopped (S8), a tempo change mid-step (AR23) or a ramp (S10), sub-sample timing (AR24), or anything about an external clock (Sylenth1 has none).

**Screenshots that would narrow these down** (the project owner's, recorded as text in the inventory): Swing's LCD at 0, 100 and 200 and at its smallest step (AR15; 62.50 % at 100 means law (a), 66.67 % means (b), 50 % means (c)); Wrap's field at "-" and at its top (AR4); Time's LCD with Sync off at its bottom, centre and top (S4); Time's LCD with Sync on at its two ends (S1); and Gate's LCD at 0 and 100 (AR10).

## The prototype

[arp_clock_candidates.hpp](../../tests/dsp/sequencing/arp_clock_candidates.hpp) has every candidate as a setting of one clock and one arpeggiator loop:

- **`StepClock`**, plain C++ with no notes: a position for every event in integer units of 1/1.2·10⁹ of a step (1/120000 for swing × 1/10000 for gate, so both are exact), and the sample of a position by the 64-bit phase (`Position::phase64`, the increment rounded up, to nearest or down) or by the exact ratio (`Position::exactRatio`, the tempo in thousandths of a BPM), with two breaks (`accumulated`: the last onset plus a rounded length; `floorRounded`: the sample at or before). It takes tempo changes under three rules, and ramps per block or corrected from the host's position. Its 128-bit arithmetic is the compiler's where it has one (Clang, GCC), else a portable shift-and-subtract division for MSVC, and a test checks the two agree on 20,000 random cases.
- **`ClockArp`**: task 2's loop on the library's `Pattern` and `HeldNotes` with the clock in place of the stand-in. At each sample: a tempo change, a reset, gate ends, key events, the empty-set check, a tick, the step. It sends `VoiceEvent`s to the real `VoiceAllocator` and can log each note (onset, end, step, the onset's fraction).
- **The settings:** Gate (0–1, kept to 0.01%), Gate 0 (silent or one sample), the gate's rounding (from the exact position, or added: a break), its length under swing (own or straight), its end under a tempo change (moves or fixed); Swing (0–200, kept to 0.01) under three laws and four parities (one a break); the source (the tempo, ms, or external ticks with three gates).
- **`HostTimeline`**: the host's tempo (constant, a step at a sample, or a linear ramp) and its position, the exact integral, with a locate. The host sends its tempo once per block, or sample-accurately (at a step's sample, and every 32 samples of a ramp).

Nothing in it allocates. The tests ([arp_clock_candidates_test.cpp](../../tests/dsp/sequencing/arp_clock_candidates_test.cpp), 17 cases, `[arp-clock]`) pin each candidate against exact integer oracles, and the report ([arp_clock_report.cpp](../../tests/dsp/sequencing/arp_clock_report.cpp), hidden, `"[arp-clock-report]"`) prints the tables below. The benchmark is `"[arp-clock]"` ([arp_clock_benchmark.cpp](../../tests/dsp/benchmarks/arp_clock_benchmark.cpp)).

## What they measured

### 1. Step positions

**Three hours at 1/8T, 93 BPM, 44.1 kHz:** 50,220 steps of 294000/31 samples, each onset and gate end against the oracle ⌈position × 294000/31⌉ in integers. Straight is Gate 50%. Swung is Swing 50 under law (a) (the odd steps 1/8 of a step late) with Gate 37.5% of each step's own length (27/64 or 21/64 of a step).

| Position | Increment | straight: onsets wrong | gate ends wrong | swung: onsets wrong | gate ends wrong | worst (samples) |
|---|---|---:|---:|---:|---:|---:|
| 64-bit phase | rounded up | 0 | 0 | 0 | 0 | 0 |
| 64-bit phase | nearest | 0 | 0 | 0 | 0 | 0 |
| 64-bit phase | rounded down (break) | 1,619 | 1,620 | 1,619 | 0 | 1 |
| exact ratio | | 0 | 0 | 0 | 0 | 0 |
| a rounded length added (break) | | 50,212 | 50,212 | 50,212 | 50,213 | 6,479 |
| the floor, not the ceiling (break) | rounded up | 50,220 | 50,221 | 50,220 | 50,221 | 1 |
| 64-bit phase, the gate's length added (break) | rounded up | 0 | 3,240 | 0 | 3,240 | 1 |

**The increment's rounding where every position is a whole sample** (one minute of 1/16 at 48 kHz, Gate 50%). The fraction is that of 2⁶⁴ / samples per step: nearest rounding goes up above 0.5 and down below it.

| Tempo | Increment | fraction | onsets wrong | ends wrong |
|---|---|---:|---:|---:|
| 120 (6000 samples) | up | 0.6027 | 0 | 0 |
| 120 | nearest | 0.6027 | 0 | 0 |
| 120 | down | 0.6027 | 479 | 480 |
| 150 (4800 samples) | up | 0.2533 | 0 | 0 |
| 150 | nearest | 0.2533 | 599 | 600 |
| 150 | down | 0.2533 | 599 | 600 |

So nearest passes the three-hour test only by luck: at 150 BPM and 48 kHz every step after the first is a sample late. Only rounding up is exact.

**Every Time value from 1/1D to 1/64T** (22 values) at 93, 93.75, 120, 128.5 and 174 BPM and at 44.1, 48 and 96 kHz, two minutes each with Gate 33.33% and Swing 37.5: the 64-bit phase and the exact ratio agree on all **368,259** onsets and gate ends.

### 2. A tempo step

1/16 at 48 kHz, a key held from 0 (steps at 0, 6000, 12000, 18000). The tempo steps at sample 19800, 0.3 of the way into step 3. The ideal keeps that 0.3 and plays the remaining 0.7 at the new rate.

| Step | Rule | step 4 | step 5 | step 6 | step 3's length | off the ideal (samples) |
|---|---|---:|---:|---:|---:|---:|
| 120 → 140 | phase kept (re-anchored at the change) | 23400 | 28543 | 33686 | 5400 | 0 |
| 120 → 140 | taken at the next step | 24000 | 29143 | 34286 | 6000 | +600 |
| 120 → 140 | a restart at the change | 19800 | 24943 | 30086 | 1800 | −3600 |
| 120 → 140 | exact ratio, re-anchored at the next onset | 24000 | 29143 | 34286 | 6000 | +600 |
| 120 → 60 | phase kept | 28200 | 40200 | 52200 | 10200 | 0 |
| 120 → 60 | taken at the next step | 24000 | 36000 | 48000 | 6000 | −4200 |
| 120 → 60 | a restart | 19800 | 31800 | 43800 | 1800 | −8400 |
| 120 → 240 | phase kept | 21900 | 24900 | 27900 | 3900 | 0 |
| 120 → 240 | taken at the next step | 24000 | 27000 | 30000 | 6000 | +2100 |
| 120 → 240 | a restart | 19800 | 22800 | 25800 | 1800 | −2100 |

The exact ratio can only take the change at the next onset, so it lands with the next-step rule. Every rule gives the same samples at host blocks of 1, 37 and 4096 when the host splits its block at the change (tested).

### 3. A tempo ramp

1/16 at 48 kHz, a key pressed on a beat at 0. The tempo ramps over 6 s from 1 s in and is then held for 2 s. The lag of each onset behind the host's grid (step k where the host's position reaches k sixteenths), in ms, positive late: the worst, and at the ramp's end. "Events" is a host that sends the ramp sample-accurately, every 32 samples.

| Ramp | Delivery | Block | per block: worst | at the end | corrected: worst | at the end |
|---|---|---:|---:|---:|---:|---:|
| 120 → 160 | per block | 32 | 0.100 | 0.100 | 0.021 | 0.017 |
| 120 → 160 | per block | 512 | 1.333 | 1.330 | 0.023 | 0.017 |
| 120 → 160 | per block | 4096 | 10.646 | 10.538 | 0.202 | 0.163 |
| 120 → 160 | events | 512 | 0.100 | 0.100 | 0.023 | 0.017 |
| 160 → 120 | per block | 32 | 0.109 | −0.109 | 0.020 | 0.016 |
| 160 → 120 | per block | 512 | 1.771 | −1.734 | 0.021 | 0.016 |
| 160 → 120 | per block | 4096 | 14.167 | −13.859 | 0.178 | −0.171 |
| 160 → 120 | events | 512 | 0.109 | −0.109 | 0.021 | 0.016 |

(A falling ramp runs ahead of the grid, hence the negative lag.) Per block is the LFOs' staircase again, of the size tempo-sync.md measured for them (1.78 ms after a 6 s ramp at blocks of 512), and it grows with the block. Corrected from the position, the lag is the onset's rounding plus one block's curvature.

**A locate under the correction (S11).** 120 BPM, blocks of 512; the host's position jumps by the amount shown at sample 100000. The onsets after it, against the same run without the jump:

| Jump | per block: onsets moved | corrected: onsets moved | corrected: the largest move (samples) |
|---|---:|---:|---:|
| 16 quarter notes | 0 | 0 | 0 |
| 0.25 | 0 | 0 | 0 |
| 0.1 | 0 | 0 | 0 |
| 0.025 (a tenth of a step) | 0 | 31 | 600 |
| −0.1 | 0 | 0 | 0 |

The correction re-anchors on a jump of more than a quarter of a step, so it ignores loops and locates. A smaller jump looks like drift, and it follows it: the arpeggiator moves by the jump. Per block never reads the position, so nothing moves it.

### 4. The gate

**Gate 100%: off before on.** Up over C3 E3 G3, and one key held, 1/16 at 120 BPM, Swing 0 and 120: at all 28 samples that hold both a note-off and a note-on, the note-off comes first. So every step retriggers, and a tie stays task 4's Hold.

**Gate 0 and the shortest gates.** One key, 1/16 at 120 BPM, the sine patch (instant attack, 5 ms release), over 1 s:

| Gate | Gate 0 rule | notes | each note (samples) | peak |
|---|---|---:|---:|---:|
| 0.00% | silent | 0 | 0 | silence |
| 0.00% | one sample | 8 | 1 | −17.4 dBFS |
| 0.01% | | 8 | 1 | −17.4 dBFS |
| 0.10% | | 8 | 6 | −16.1 dBFS |
| 1.00% | | 8 | 60 | −4.7 dBFS |

Because the end is rounded up from the exact position, any Gate above 0 plays at least one sample, so the one-sample rule only matters at exactly 0. There, the note is a click per step at −17.4 dBFS: the attack plus the release's tail. Silent at 0 still advances the pattern (the prototype calls `Pattern::next()` and drops the notes).

**The gate's rounding.** Above, "the gate's length added" (the onset's sample plus a rounded Gate × L) puts 3,240 of 50,220 gate ends on the wrong sample in three hours.

**A tempo change under a sounding note.** Gate 50% at 1/16; the tempo steps 1000 samples into step 1 (onset 6000, end 9000 at 120):

| Step | end moves | end fixed | step 2 | the note's share of its step, moves / fixed |
|---|---:|---:|---:|---:|
| 120 → 60 | 11000 | 9000 | 17000 | 45.5% / 27.3% |
| 120 → 240 | 8000 | 9000 | 9500 | 57.1% / 85.7% |

When the end moves, the note keeps close to its share of the step it sits in. When it's fixed, a faster tempo can push the end close to the next onset (85.7%), and a slower one cuts the note short.

### 5. Swing

**The laws.** The swung step's delay as a fraction of a step, the pair's ratio, and the delay in ms at 1/16 and 120 BPM:

| Swing | (a) s/400: delay | pair | ms | (b) s/300: delay | pair | ms | (c) (s − 100)/200: delay | pair | ms |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 0 | 0 | 50.0% | 0 | 0 | 50.0% | 0 | −0.5 | 25.0% | −62.5 |
| 25 | 0.0625 | 53.1% | 7.8 | 0.0833 | 54.2% | 10.4 | −0.375 | 31.2% | −46.9 |
| 50 | 0.125 | 56.2% | 15.6 | 0.1667 | 58.3% | 20.8 | −0.25 | 37.5% | −31.3 |
| 100 | 0.25 | 62.5% | 31.3 | 0.3333 | 66.7% | 41.7 | 0 | 50.0% | 0 |
| 150 | 0.375 | 68.8% | 46.9 | 0.5 | 75.0% | 62.5 | 0.25 | 62.5% | 31.3 |
| 200 | 0.5 | 75.0% | 62.5 | 0.6667 | 83.3% | 83.3 | 0.5 | 75.0% | 62.5 |

Law (c) puts straight at the knob's top mark, so its 0, where both presets sit, would be a 25% "rushed" pair. That contradicts the presets and the recipe's "Swing - 0" beside an ordinary 1/8 pattern. Laws (a) and (b) both make 0 straight. They differ only in where the top mark falls (62.5% against a 66.7% triplet feel) and how far 200 goes (75%, an MPC's usual top, against 83.3%, 5:1).

**Which steps swing.** Swing 200 under (a), 1/16 at 120 BPM, a key pressed one sixteenth after the bar (sample 6000), Wrap 3. Onsets from the press:

| Parity | steps 0–7 |
|---|---|
| by the sequence's step | 0, 9000, 12000, 21000, 24000, 33000, 36000, 45000 |
| reset at each Wrap restart | 0, 9000, 12000, **18000**, 27000, 30000, 36000, 45000 |
| by the host's grid | 3000, 6000, 15000, 18000, 27000, 30000, 39000, 42000 |

With the count reset at an odd Wrap, two straight steps meet at each restart (12000, 18000), so the pairs flip every cycle. By the host's grid, a key pressed on an off-beat swings its first note, and the grid needs the position, which isn't there with the transport stopped.

**Dotted and triplet values** (Swing 100 under (a), 120 BPM, 48 kHz). The delay is a fraction of the step, so every value swings the same way, exactly:

| Value | step (samples) | onsets | pair (ms) |
|---|---:|---|---|
| 1/8 | 12000 | 0, 15000, 24000, 39000 | 312.50 + 187.50 |
| 1/8D | 18000 | 0, 22500, 36000, 58500 | 468.75 + 281.25 |
| 1/8T | 8000 | 0, 10000, 16000, 26000 | 208.33 + 125.00 |
| 1/16T | 4000 | 0, 5000, 8000, 13000 | 104.17 + 62.50 |
| 1/16D | 9000 | 0, 11250, 18000, 29250 | 234.38 + 140.62 |

**The gate under swing.** 1/16 at 120 BPM, one key. The long and short steps' note lengths in samples, and how many notes end after the next one starts (an overlap, which Mono Legato would play as a legato change):

| Swing | Gate | own length: long, short | overlaps | straight length: long, short | overlaps |
|---:|---:|---|---:|---|---:|
| 100 | 50% | 3750, 2250 | 0/7 | 3000, 3000 | 0/7 |
| 100 | 90% | 6750, 4050 | 0/7 | 5400, 5400 | 3/7 |
| 100 | 100% | 7500, 4500 | 0/7 | 6000, 6000 | 3/7 |
| 200 | 50% | 4500, 1500 | 0/7 | 3000, 3000 | 0/7 |
| 200 | 90% | 8100, 2700 | 0/7 | 5400, 5400 | 3/7 |
| 200 | 100% | 9000, 3000 | 0/7 | 6000, 6000 | 3/7 |

A straight length overlaps after every short step once Gate × L is longer than the short step, at 90% Gate already with Swing 100. That is a tie the user didn't ask for. The own length never overlaps, and at 100% every note ends exactly at the next onset, as it does unswung.

### 6. The onset's fraction of a sample

1/8T at 93 BPM, 44.1 kHz, one minute: 279 steps, 9 of them on a whole sample. The onset sample follows the exact time by 0.484 samples on average and 0.968 at most (21.9 µs). The clock knows this fraction exactly at no cost (`sinceOf()`), and a test checks it against (31 − k · 294000 mod 31)/31.

What passing it to the oscillators would change: a note from silence (Retrig on, Phase 0), started at the onset sample with and without `since`, for each of the 30 fractions:

| Waveform | Pitch | without: time error | the difference (RMS, re the note) | with: residual time error |
|---|---:|---:|---:|---:|
| sine | 440 Hz | 21.9 µs | −24.3 dB | 0.0000 µs |
| sine | 880 Hz | 21.9 µs | −18.3 dB | 0.0000 µs |
| sine | 3520 Hz | 21.9 µs | −6.4 dB | 0.0000 µs |
| saw | 440 Hz | 21.9 µs | −10.6 dB | 0.0000 µs |
| saw | 880 Hz | 21.9 µs | −7.6 dB | 0.0000 µs |
| saw | 3520 Hz | 21.9 µs | −1.5 dB | 0.0000 µs |

With `since`, the oscillators' phase is exactly where a note started at the exact time would have it. Without it, the note is the same note up to 21.9 µs later. The RMS difference is large at high pitches only because a sub-sample delay of a bright waveform is a large sample-by-sample difference. It isn't a change in sound: timing differences under about a millisecond aren't heard as rhythm, and the note's envelope still starts on the sample either way. `noteOn(since)` costs what `noteOn()` costs (143 against 147 ns with 32 samples, within the noise), and `noteOn(0)` is `noteOn()` to the bit (tested), so adding it would keep the invariant with the arpeggiator off.

### 7. Event order at one sample

Gate 100%, Swing 200 under (a), 1/16 at 120 BPM; C3 E3 held from 0; at step 2's sample (12000) the chord changes to G3 C4.

| Host order | events at 12000 | the whole run the same |
|---|---|---|
| offs first | off E3, on G3 | yes |
| ons first | off E3, on G3 | yes |

The swung step 1's note ends at the next onset, the step plays the new chord by index (position 2 of a 2-note cycle is G3), and neither the swing nor Gate 100% changes task 2's order.

### 8. An external clock (R1)

Up over C3 E3 G3, 48 kHz, 24 ticks; the host tempo (120 BPM, 1/16: 6000 samples) as a fallback. Overlaps: notes still sounding at the next note-on. Gate's error: |the note's length − Gate × the interval to the next tick|, in % of that interval, for the first note (which has no interval before it) and the worst of the rest.

| Ticks | Gate | last interval: overlaps | first | rest | tempo's length: overlaps | first | rest | until the next tick: overlaps | first | rest |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| steady, 6000 | 50% | 0 | 0.0% | 0.0% | 0 | 0.0% | 0.0% | 0 | 50.0% | 50.0% |
| steady, 6000 | 90% | 0 | 0.0% | 0.0% | 0 | 0.0% | 0.0% | 0 | 10.0% | 10.0% |
| speeding up, 6000 → 3000 | 50% | 0 | 0.0% | 2.1% | 0 | 0.0% | 45.5% | 0 | 50.0% | 50.0% |
| speeding up | 90% | 0 | 0.0% | 3.7% | 18 | 0.0% | 82.0% | 0 | 10.0% | 10.0% |
| slowing down, 3000 → 6000 | 50% | 0 | 50.0% | 2.1% | 0 | 50.0% | 45.8% | 0 | 50.0% | 50.0% |
| slowing down | 90% | 1 | 90.0% | 3.7% | 19 | 90.0% | 82.5% | 0 | 10.0% | 10.0% |
| jittered, 4000 ± 400 | 50% | 0 | 29.9% | 10.1% | 0 | 29.9% | 33.1% | 0 | 50.0% | 50.0% |
| jittered | 90% | 6 | 53.9% | 18.2% | 23 | 53.9% | 59.6% | 0 | 10.0% | 10.0% |

The last interval follows the ticks within a few percent once it has one (its error is how much the next interval differs from the last: up to 18% on the jittered train at Gate 90%, where 6 notes overlap). The tempo's length is wrong as soon as the ticks don't match it, and overlaps at a high Gate (18–23 notes). Until the next tick never overlaps but ignores Gate. Every rule's first note is a guess: the one overlap on the slowing train under "last interval" is its first note, given the tempo's 6000 samples where the ticks were 3000 apart.

A reset arms the pattern, and the next tick plays step 0 (tested). A key pressed between ticks waits for the next tick.

### 9. The transport and the position

- **The first step at the press (S7):** 200 of 200 random presses play their first note at the press's sample, and the next step 6000 samples later.
- **The transport stopped, and the position anywhere or jumping (S8, S11):** 8 of 8 renders are the same to the bit as with the transport playing from 0 (both positions, Swing 80 by the sequence's step or reset at Wrap). Only the host-grid parity and the correction read the position.
- **No tempo yet (S13):** 120 BPM through `HostTempo`, so 6000 samples a 1/16 step at 48 kHz; bad reports are ignored (tested).
- **Sync off (S4):** Time in ms (in µs, exactly) runs at its own rate through a tempo change from 120 to 60 BPM (tested).

### 10. Renders, block sizes and allocation

- **Block sizes:** all 144 settings (2 positions × 3 tempo rules × 2 gate-tempo rules × 3 laws × 2 gate lengths, at Swing 140 and Gate 80%), under a tempo step at a sample inside a block and under a ramp sent sample-accurately, render the same to the bit at host blocks of 1, 37 and 4096.
- **The stand-in clock:** all 216 renders at straight swing (0, or 100 under law (c)), Gate 50%, 120 BPM and 48 kHz are task 2's stand-in clock on the library ([arp_library_clock.hpp](../../tests/dsp/sequencing/arp_library_clock.hpp)) to the bit, and so is every position × tempo rule × gate rule at host blocks of 1, 37 and 4096 in the tests.
- **A ramp reported once per block** depends on the block size, as it does for the LFOs: blocks of 1 and 4096 first differ at sample 12979.
- **Allocation:** none, over every render.
- **The invariant (the arpeggiator off, no route reading Step Velocity):** stage 1 changes nothing in `libs/dsp`, so today's output is unchanged by construction. Nothing recommended below touches `dsp::Voice` or the allocator.

### Deliberate breaks

Five breaks are settings of the prototype, and each is caught by the same oracles the candidates pass: a rounded length added, the floor in place of the ceiling, the increment rounded down (and to nearest, at 150 BPM), the gate's length added, and the even steps swung. Twelve more are single edits to the prototype's code, each built and run alone against the 17 tests:

| Mutation | failing cases (of 17) |
|---|---:|
| the phase's sample by the floor, not the ceiling | 13 |
| the exact ratio's sample by the floor | 2 |
| the even steps swung, not the odd | 5 |
| law (a) as s/300 | 3 |
| the increment rounded down | 12 |
| the gate of the straight step, not the own | 4 |
| no re-anchor at a tempo step | 3 |
| the gate ends handled after the step, not before the keys | hangs |
| the ends never moved by a tempo change | 1 |
| an external clock's last interval never kept | 1 |
| Wrap's reset of the pairs ignored | 1 |
| Gate 0 playing | 1 |

Every mutation is caught. One of them is caught by a hang rather than a failure: with the gate ends skipped at their sample, the loop finds the same next event forever. Stage 2's loop should guard against that (each pass must consume an event or move on a sample), and a test should pin the guard.

### CPU

`tools/bench.sh "[arp-clock]"`, four runs, medians ([baselines](../performance/baselines.md#2026-11-27-m16-the-arpeggiators-clock-stage-1)):

| Benchmark | ns |
|---|---:|
| one onset's sample, 64-bit phase | 10.0 |
| one onset's sample, exact ratio | 7.4 |
| a 128-bit division, native (Clang) | 4.2 |
| a 128-bit division, portable (the MSVC fallback) | 114 |
| the stand-in clock, one key, no event (a 512-sample block) | 5 |
| 64-bit phase, one key, no event (a 512-sample block) | 38 |
| exact ratio, one key, no event (a 512-sample block) | 30 |
| 64-bit phase, a step every 24 samples, one key (a 512-sample block: 21 steps, 21 ends) | 2,662 |
| exact ratio, the same | 2,007 |
| 64-bit phase, a step every 24 samples, Chord over 16 keys, ends that move | 15,076 |
| 64-bit phase, the same, ends fixed | 3,345 |
| `OscillatorSlot::noteOn()` and 32 samples | 143 |
| `OscillatorSlot::noteOn(since)` and 32 samples | 147 |

- **An event costs about 60 ns** on the phase (2,662 ns for 42 events, less the empty block) and 47 ns on the ratio. A step comes at most every 110 samples (1/64T at 999 BPM, 44.1 kHz), so either is under 1 ns per sample. Between events the clock costs 0.07 ns per sample.
- **Ends that move are recomputed at every event**, once per sounding note: 16 notes cost 4.5× fixed ends. Stage 2 can keep each end as a sample and recompute them only at a tempo change, which makes the two the same cost.
- **The portable division is 27× the native one.** MSVC has `_umul128` and `_udiv128` for x64, which stage 2 can use there, with the portable loop as the last fallback.

## Recommendations

*Stage 1's recommendations, as written. Chosen by the project owner on 2026-11-27, every one ([The decision](#the-decision)).*

| # | Question | Recommendation | Why | Alternatives | Settled by |
|---|---|---|---|---|---|
| 1 | **Step positions** | **A 64-bit phase**: whole steps and a 2⁻⁶⁴ fraction, advanced by an integer increment, **rounded up**; every event a position, its sample ⌈distance / increment⌉ from the last anchor. Swing and Gate as exact integer fractions of a step (1/120000, 1/10000). | Exact: 0 of 50,220 steps or gate ends wrong in three hours, with and without swing, and identical to the exact ratio on 368,259 notes over 22 values, 5 tempos and 3 rates. Unlike the ratio it takes any tempo the host reports and keeps the phase through a tempo change (row 2). 60 ns an event. | The exact ratio (7.4 ns, but only rational tempos, and a tempo change only at an onset); nearest rounding (late at every step at 150 BPM, 48 kHz). | (ours) |
| 2 | **A tempo step (S9)** | **Keep the phase within the step**: re-anchor at the change's sample, the rest of the step at the new rate. | The only rule that lands on the ideal (0 samples off). Taking it at the next step is up to 4200 samples late at 120 → 60, and a restart plays an 1800-sample step. It is the LFOs' rule (S9). | Next step; restart. | S9, AR23 |
| 3 | **A tempo ramp (S10)** | **The tempo per block**, as the LFOs decided: the clock reads no position. Keep the correction from the position as the measured alternative. | It is the developer's "locks to host tempo, but not to song position", and the LFOs' decided model. Its lag is 1.3 ms at blocks of 512 over a 6 s ramp (10.6–14.2 ms at 4096). The correction removes it (0.02–0.2 ms) but reads the position, which the standalone build doesn't have, and follows small locates (a tenth of a step moved 31 notes). | Corrected from the position. | S10 |
| 4 | **The gate** | **A fraction of the step, 0–100% in steps of 0.01%**, its end the first sample at or after the exact position (onset + Gate × length), never the onset's sample plus a rounded length. | Exact in three hours, where adding the length puts 3,240 ends on the wrong sample. The LCD's "50.00 %" is two decimals. | (none measured better) | AR10 |
| 5 | **Gate 100%** | **The note-off before the next note-on at the same sample: a retrigger.** A tie is task 4's Hold. | It is the order task 2 fixed (gate ends first), and it holds at all 28 shared samples, with swing and chords. | On first (an overlap, legato in Mono Legato). | AR10 |
| 6 | **Gate 0** | **Silent: no note, the pattern still advancing.** Every Gate above 0 plays at least one sample, through the rounding. | A one-sample note at 0 is a −17.4 dBFS click at every step. At 0.01% the note is already one sample, so "minimal" adds nothing a user can't reach by turning the knob up. | One sample at 0. | AR10 |
| 7 | **A tempo change under a sounding note** | **The end moves**: it stays a position, and the note keeps its share of the step. Stage 2 caches each end as a sample and recomputes it only at a tempo change. | A fixed end can be cut to 27% of its step or run to 86%. The cost difference (4.5× with 16 notes) goes away with the cache. | Fixed at the onset. | AR23 |
| 8 | **Swing's law** | **(a): the delay is s/400 of a step**, so 100 is a 62.5% pair and 200 a 75% pair, as one function whose constant AR15's LCD can change. | Both presets and a recipe sit at 0, which (c) would make a 25% rushed pair, so 0 is straight. Between (a) and (b) the evidence is silent. Roger Linn, whose MPC60 gave swing as this pair ratio, puts its useful range at about 50–70%, which (a) covers with its top at 75%; (b) spends its last quarter past 75%, up to 83% (5:1). If the LCD reads 66.67% (or "triplet") at 100, (b) is one constant away. | (b) 100 a triplet, 200 83.3%; (c) 100 straight. | AR15 |
| 9 | **Which steps swing** | **The odd steps counted from the sequence's start**, and Wrap doesn't reset the count. | The sequence starts at the press and ignores the position (S7, S11), so its own count is its only grid. A reset at an odd Wrap puts two straight steps together at each restart and flips the pairs. The host's grid needs the position (none when stopped) and swings an off-beat press's first note. | Reset at Wrap; the host's grid. | AR22 |
| 10 | **The gate under swing** | **A fraction of each step's own (swung) length.** | It keeps the duty, and it never overlaps: at Gate 100% each note ends at the next onset, as unswung. A straight length overlaps after every short step from Gate 90% at Swing 100, which is an unwanted tie. | The straight length. | AR10, AR22 |
| 11 | **Swing at dotted and triplet values** | **The same law at every value**, a fraction of the step. | Exact at 1/8D, 1/8T, 1/16T and 1/16D with no special case. | (none) | AR22 |
| 12 | **The onset's fraction (`noteOn(since)`)** | **Don't add it in stage 2.** The clock still reports each onset's fraction (it's free), so `NoteStart::since` can be added later if M1.13 or Phase 3 asks for it. | The jitter is at most a sample (21.9 µs at 44.1 kHz), far below what is heard as rhythm. Passing it would make the oscillators' phase exact, but the envelope would still start on the sample, so fixing it properly also means a sub-sample `Adsr` start. It costs nothing measurable either way, and `noteOn(0)` is `noteOn()` to the bit, so adding it later keeps the invariant. | Add `NoteStart::since` and a `VoiceEvent` field now, passed to the slots. | AR24 |
| 13 | **Event order at one sample** | **A tempo change, a reset, gate ends, key events, the empty-set check, a tick, the step.** | Task 2's order with the clock's two kinds in front. A quantised chord change at a swung, Gate 100% step plays the same whichever order the host sends. | (none) | (ours) |
| 14 | **Sync off (S4)** | **Time in ms, absolute**: the same clock, its increment from the time in µs. | The users' "milliseconds", and tempo-sync's decision for Sync off. The tempo doesn't move it (tested). | Tempo-relative (v1.21's LFOs). | S4 |
| 15 | **The synced list (S1)** | **The clock takes any `NoteValue`.** The Time knob's list (1/1 to 1/64 in the template, with T and D) is M1.9's, a sub-range of `syncNoteValues`. | Every value from 1/1D to 1/64T is exact (row 1). | (none) | S1 |
| 16 | **The transport and the position (S7, S8, S11, S13)** | **The first step at the press; the transport stopped changes nothing; the position is never read; 120 BPM until the host reports a tempo** (`HostTempo`). | The developer's "at the moment you press a key" and "not to song position". Stopped, located and jumping renders are the same to the bit. | Wait for the next grid point (needs the position). | S7, S8, S11, S13 |
| 17 | **An external clock and reset (R1)** | **Each tick a step; a reset arms the pattern, and the next tick plays step 0; a key pressed between ticks waits for the next tick. Gate × the last interval between ticks**, the first note using the tempo's length (or a fixed default in Rack); swing delays the odd ticks by the same fraction of that interval. | Within 2–4% of Gate on a ramping clock, 10–18% on a jittery one, against the tempo's length (up to 82% out, and overlapping) and until-the-next-tick (which ignores Gate). | The tempo's length; until the next tick. | (ours, R1) |
| 18 | **Where it lives** | **`sequencing/arp_clock.hpp`** (the clock: positions, samples, tempo, swing, gate; an external tick and reset) and **`sequencing/arpeggiator.hpp`** (the loop: the held set, the pattern and the clock into `VoiceEvent`s, in the order of row 13), both plain C++ in `anoesis::dsp::sequencing`. The 128-bit arithmetic in a small header (`math/wide.hpp`), native where the compiler has it, `_umul128`/`_udiv128` on MSVC x64, else portable. | The clock knows no notes, so R1 can drive the pattern with its own ticks, and the clock can be tested alone. | One class for both. | (ours) |

### What the library needs (stage 2)

- **`sequencing::ArpClock`** as decided: `prepare(sampleRate)`, `setTempo(bpm, at)`, `start(at)`, `stop()`, the sample of step k's onset and of its gate end, `stepped(k, at)`, the onset's fraction, the Time source (a `NoteValue`, or ms with Sync off), and the external mode's `tick(at)` and `reset()`. Gate and Swing are plain values kept to 0.01% and 0.01. Nothing allocates.
- **`sequencing::Arpeggiator`**: the held set, the pattern and the clock, keys and tempo in, `VoiceEvent`s out, in the order of recommendation 13, with the ends cached as samples. It isn't wired in yet: task 5 puts it before the allocator, and M1.8 feeds it.
- **The 128-bit helpers** (`mul`, `divMod`), with a test that the native and portable paths agree.
- **Tests first:** bit for bit the prototype's decided settings, on every onset and gate end of the three-hour test (straight and swung), every Time value at five tempos and three rates, tempo steps under the decided rule, and the external clock's cases; through the real `VoiceAllocator` at host blocks of 1, 37 and 4096 against the prototype; the stand-in clock's renders; no allocation; and the deliberate breaks above.
- **CPU:** tens of nanoseconds per event, nothing measurable between events.
- **A guard in the loop:** every pass consumes an event or advances, so a broken event can't hang the audio thread (the prototype's one mutation that hung instead of failing).

### What this pushes on to later tasks

- **Task 4 (the step sequencer, Step Velocity, Hold):** each step's velocity and Hold are read at the clock's step k, the same index the pattern gets. A held step sends no note-off at its gate (the end is skipped, not moved), so the note runs to the next onset, which overlaps it: a tie. Step Velocity's value changes at each onset, and, if AR18 holds, drops at each gate end: both are the clock's events at their samples, so its bound stays exact. With the arpeggiator off, Step Velocity still needs the clock (M23: "the gate is indeed always on"), so the clock must run on its own, started at a key press.
- **Task 5 (into the voices):** the clock's events go into `VoiceAllocator` as played notes. The on/off switch and the pedal (AR16, AR17) start and stop the clock like a key.
- **M1.8 (the engine):** report the host's tempo once per block (`setTempo(bpm, 0)`), and, where a host gives a tempo change at a sample, at that sample. Nothing reads the transport or the position.
- **M1.9 (the parameters):** Time's list (S1; a sub-range of `syncNoteValues` from about 1/1 to 1/64) and its ms range with Sync off (S4); Gate 0–100% shown to two decimals, kept to 0.01%; Swing 0–200 to two decimals, with the law of recommendation 8 behind it. Whether Time, Gate and Swing are automatable, and how Time moves between steps, are M1.9's.
- **R1 (the Rack module):** a clock input as `tick()`, a reset input as `reset()`, and a gate length from the last interval. Rack's clocks are 10 V gates, and the voltage mapping is R1's plain-C++ layer.
- **The inventory:** AR10, AR15, S1, S4 and S7–S10 annotated; AR22 (which steps swing), AR23 (a tempo change mid-step and mid-note) and AR24 (the onset's fraction) are new.

## The decision

Chosen by the project owner on 2026-11-27: every recommendation (Decisions log).

- **Where and how:** `sequencing/arp_clock.hpp` (the clock, no notes) and `sequencing/arpeggiator.hpp` (the loop) in `anoesis::dsp::sequencing`, plain C++; the 128-bit helpers native where the compiler has them, `_umul128`/`_udiv128` on MSVC x64, else portable.
- **Positions:** a 64-bit phase, its increment rounded up; every onset and gate end a position turned into a sample once, never a sum.
- **Tempo:** a step keeps the phase within the step (re-anchored at the change's sample); a ramp is followed per block; no position read; 120 BPM until the host reports one; Sync off in absolute ms.
- **Gate:** 0–100% kept to 0.01%, a fraction of each step's own (swung) length, its end the first sample at or after its exact position; off before on at 100%; silent at 0 with the pattern advancing; a sounding note's end moved by a tempo change, cached as a sample.
- **Swing:** 0–200, the delay s/400 of a step (200 a 75% pair) as one constant, on the odd steps counted from the sequence's start, not reset by Wrap, at every Time value.
- **No sub-sample onsets yet:** the clock reports each onset's fraction, and `NoteStart::since` waits for M1.13 or Phase 3.
- **Event order at a sample:** a tempo change, a reset, gate ends, key events, the empty-set check, a tick, the step.
- **The first step at the press;** the transport and the song position ignored.
- **An external clock:** each tick a step; a reset arms the pattern for the next tick; a key between ticks waits for the next tick; Gate × the last interval, the first note using the tempo's length; swing on the odd ticks by the same fraction of that interval.
- **Hand-offs:** as listed under [What this pushes on to later tasks](#what-this-pushes-on-to-later-tasks).

**The inventory:** AR10, AR15 and AR22–AR24 keep their hypotheses, and the demo settles them in M1.13.

## As built

Stage 2 (2026-11-27) built the decision in `libs/dsp`: [math/wide.hpp](../../libs/dsp/include/anoesis/dsp/math/wide.hpp), and in [sequencing/](../../libs/dsp/include/anoesis/dsp/sequencing/) [arp_clock.hpp](../../libs/dsp/include/anoesis/dsp/sequencing/arp_clock.hpp) and [arpeggiator.hpp](../../libs/dsp/include/anoesis/dsp/sequencing/arpeggiator.hpp). It is the stage-1 prototype in its decided settings, to the bit, after one fix to the prototype (below). Nothing in it allocates. It isn't wired in yet: task 5 puts the arpeggiator before the allocator, and M1.8 feeds it.

### The structure

- **`UInt128`** (`math/wide.hpp`): `mulWide`, `addWide`, `subWide`, and `divModWide` / `divCeilWide` for a 128-bit value over a 64-bit one whose quotient fits 64 bits. The division is the compiler's 128-bit integer on Clang and GCC, `_udiv128` on MSVC x64, and otherwise `divModPortable`, a shift-and-subtract loop that the tests check against the others.
- **`ArpClock`** (`arp_clock.hpp`), no notes:
  - `prepare(sampleRate)`, `reset()` (stopped, 120 BPM, no tick), `setSettings(settings, at)` (Time, Gate, Swing and the source; a new Time keeps the phase), `setTempo(bpm, at)` (through `HostTempo`), `start(at)` and `stop()`;
  - the positions, in units of 1/1.2·10⁹ of a step: `onsetUnits(k)`, `lengthUnits(k)` (each step's own), `gateEndUnits(k)`, with Swing kept to 0.01 (`swingDelay()`, in 1/120000 of a step: s × 100 × 3, so s/400) and Gate to 0.01% (`gate()`, in 1/10000);
  - their samples: `sampleOf(units)`, `onsetSample(k)`, `gateEndSample(k, onset)`, and `fractionOf(units)`, the onset's fraction of a sample (reported, not passed to the voices, as decided);
  - the 64-bit phase: an anchor (a sample and a position as whole steps and a 2⁻⁶⁴ fraction) and an increment, 2⁶⁴ / samples per step **rounded up**, computed exactly from the tempo's double (its mantissa and exponent: `bpm = m · 2^(e−53)`, so the increment is ⌈m · qd · 2^(64+e−53) / (60 · fs · qn)⌉) or from the time in microseconds. A new increment re-anchors at its sample, so the position is continuous there;
  - a step never shorter than `minimumStep` (2 samples), which keeps the increment at or below 2⁶³;
  - an external clock: `tick(at)` keeps the interval since the last tick and, while a sequence runs, makes a step due at the tick (a swung step later by its fraction of the interval), with its gate at Gate × the interval (the tempo's step before there are two ticks); `stepped()` clears it.
- **`Arpeggiator`** (`arpeggiator.hpp`): `HeldNotes`, `Pattern` and `ArpClock` together. `prepare()`, `reset()`, `setPattern()`, `setClock()` (from the next block's first sample), and `process(n, keys, input, out)`: keys (`ArpKey`), the host's tempo at sample offsets (`ArpTempo`), and the external clock's ticks and resets (`ArpInput`) in, `VoiceEvent`s into the caller's buffer out, with the count written and dropped (`ArpWritten`). At each sample: a tempo change, a reset, gate ends, key events, the empty-set check, a tick, the step. Each sounding note keeps its end as a sample and its position; while its sequence runs, a change of the clock's rate recomputes the sample from the position (`refreshEnds()`), and a new sequence freezes the old one's ends.

Everything is `noexcept`, with fixed sizes, no allocation, no exceptions, RTTI or OS calls, and nothing from C++23.

### What differs from the prototype, and why

- **The tempo, exactly (a fix to the prototype).** Stage 2 found that the prototype took the host's tempo to 0.001 BPM, in two places: the increment was computed from the tempo rounded to thousandths, and a report counted as "the same tempo" when its thousandths matched. At the round tempos stage 1 measured, that changes nothing. But it isn't the decision's "any tempo the host reports": at 128.4567 BPM it runs 1.6 ms behind the host's grid every ten minutes, and under a ramp sent sample by sample it skips the changes smaller than 0.001 BPM (the library's first comparison caught it: an onset one sample apart at host blocks of 1). The library computes the increment exactly from the double. The prototype's 64-bit phase (rounded up) now does the same, and compares increments, so the two agree to the bit. Stage 1's report was run again with the fix, and every table prints the same figures to the digits shown, so nothing above changes.
- **Ends cached** (as decided), the same output as the prototype's recomputation at every event (tested), at the cost of fixed ends.
- **The settings can change while a sequence runs** (the prototype was configured once). A change takes effect at the next block's first sample. A new Time keeps the phase within the step, as a tempo change does. A new Gate or Swing applies to steps not yet played, and a sounding note keeps the end its Gate gave it.
- **The shortest step is 2 samples.** The prototype assumed a step longer than a sample, and below that its increment overflowed.
- **The loop's guard.** Every event at or before the current sample is handled, the current sample never goes back (a floor that starts at the block's first sample), and every pass either plays a step or moves the floor on a sample. So no state can stop a block from finishing, and no event lands before the block. In correct code this changes nothing (the prototype's renders are reproduced). Two things need it: a setting changed between blocks can put the next step's position in the past (Swing lowered while a swung step waits), and then the step plays at the block's first sample, which the prototype, configured once, never met; and a fault in the loop that leaves an event behind, like stage 1's one mutation that hung the prototype, now lets the block finish (below).
- **The output is the caller's buffer**, with the events that don't fit dropped and counted, where the prototype had a fixed 1024-event array.
- **Only the decided rules:** no exact ratio, no other tempo, gate or swing rules, no position correction, no log.
- **Since task 5 (2026-11-28), an overrun ends at the onset.** A note still sounding at a step that plays, and not tied into it, ends before the ons. That happens after a key after silence within the last gate, or after an external clock's early tick ([as built](arpeggiator-voices.md#as-built)). This prototype takes the rule as an option, `ClockSettings::endOverruns`. It is off for the figures above and on in the comparisons below, which hold to the bit.

### Tests (stage 2)

[arp_clock_test.cpp](../../tests/dsp/sequencing/arp_clock_test.cpp), 16 cases (`[arp-clock-library]` and `[wide]`), with [arp_clock_library.hpp](../../tests/dsp/sequencing/arp_clock_library.hpp), which drives the library exactly as the prototype's harness drives `ClockArp`:

- **The 128-bit helpers:** 20,000 random divisions by the native and the portable paths and the prototype's, each quotient × divisor + remainder the dividend again; the edge cases at compile time.
- **The clock's units:** Swing to 0.01 (s/400 in 1/120000), held to 0–200; Gate to 0.01%, held to 0–1; the odd steps swung and each step's own length; 120 BPM until reported and bad reports ignored; the 2-sample minimum (the increment held to 2⁶³ at 1 and 1.5 samples, exact at 6); `reset()`.
- **Against exact oracles:** three hours at 1/8T, 93 BPM, 44.1 kHz, straight (Gate 50%) and swung (Swing 50, Gate 37.5%), all 50,220 onsets and gate ends; every whole-sample step on its sample at 120 and 150 BPM (the increment rounded up); a tempo step keeping the phase (step 4 at 23400) and moving a note's end (to 11000), at host blocks of 1, 37 and 4096; Gate 100% off before on; Gate 0 silent and still advancing the pattern; the first step at the press for 50 random presses; Time in ms through a tempo change; the external clock (steps at the ticks, a reset at the next tick, Gate × the last interval, swing on the odd ticks); the event order at a shared sample in either host order; the onset's fraction.
- **Bit for bit the prototype**, the voice events and the audio through the real `VoiceAllocator`: 23 settings (Gate 0–100%, Swing 0–200, 1/8T, 1/16D and ms) × a steady tempo, a step at a sample inside a block, and a ramp × sample-accurate and per-block delivery × host blocks of 1, 37 and 4096 on the busy script (Up/Down at Octave 2); and every Time value from 1/1D to 1/64T at five tempos and three rates.
- **Settings between blocks:** a new Time keeping the phase (step 2 at 15000), and a new Gate applying to the next note only; Swing lowered while a swung step waits, the step at the next block's first sample and no offset outside the block (the guard).
- **The loop always ends:** the shortest step (2 samples), Gate 100%, Swing 200 and Chord over 20 keys, 109,900 note-ons, each with its note-off, the same at host blocks of 1, 37 and 4096. A full output buffer drops and counts what doesn't fit.
- **No allocation** at host blocks of 1, 37 and 4096; no events without keys.

**Red first.** Against inert headers for `ArpClock` and `Arpeggiator`, 13 of the 14 cases written first failed. The one that passed can't fail on an inert loop: no allocation, and no events without keys. The 128-bit header was written first, and its case passed from the start. The guard's case was added after the breaks below.

**Deliberate breaks:** 20 single mutations of the library, each tried alone and reverted, against the 16 cases:

| Mutation | failing cases (of 16) |
|---|---:|
| a position's sample by the floor, not the ceiling | 10 |
| the increment rounded down (synced) | 10 |
| the increment rounded down (ms) | 2 |
| the tempo's exponent off by one | 11 |
| the even steps swung, not the odd | 7 |
| law (b), s/300 | 6 |
| Gate truncated to 0.01%, not rounded | 1 |
| the gate of the straight step, not the own | 7 |
| no re-anchor at a rate change | 3 |
| the 2-sample minimum not kept (1 sample) | 1, after a test was strengthened |
| an external clock's interval never kept | 1 |
| ends never moved by a tempo change | 2 |
| the gate ends never handled | 10 of the other 14; see below |
| the empty-set check before the keys | 7, and the run stopped after 10 cases |
| Gate 0 playing | 2 |
| an external reset ignored | 1, after a test was strengthened |
| no pattern start at a new sequence | 1 |
| a new Time not keeping the phase | 3 |
| the clamp to the block's start removed (the guard) | 1, the guard's own case |
| the onset's fraction from the wrong side | 1 |

All 20 are caught. Three needed work first:
- **Two survived their first run.** The 2-sample minimum was tested only at a time so short that the clamp fired either way; the test now checks a step of 1.5 samples. And the external reset sat where an ignored reset plays the same note (step 6 of a 3-note cycle is its step 0); it now comes a step earlier.
- **The guard was first written wrongly.** It held the floor while any note's end was due, so with the gate ends never handled, the loop hung, as the prototype had. It now moves on a sample after every pass that plays no step, and the loop ends. That makes the three-hour case run one pass per sample, longer than the 400 s limit, so that mutation is counted on the other 14 cases.
- **A first break of the guard removed only the floor's advance**, which correct code never needs. It survived, so the table breaks the clamp instead, and a case was added for it.

The break of the 128-bit header (the portable division) is covered by its own case, which compares it with the native one on 20,000 random divisions.

### CPU (stage 2)

`tools/bench.sh "[arp-clock]"`, four runs, medians ([baselines](../performance/baselines.md#2026-11-27-m16-the-arpeggiators-clock-as-built)). The prototype runs again beside the library in the same build:

| Benchmark | prototype | library |
|---|---:|---:|
| one onset's sample | 10.0 | 9.6 |
| one key, no event (a 512-sample block) | 37 | 23 |
| a step every 24 samples, one key (a block: 21 steps, 21 ends) | 2,700 | 1,522 |
| a step every 24 samples, Chord over 16 keys | 14,790 (ends recomputed) / 3,235 (fixed) | 2,945 |

- **An event costs about 36 ns**, against the prototype's 63. The library carries only the decided rules, so each pass of its loop has fewer settings to branch on, and it keeps no log.
- **Cached ends cost what fixed ends cost**: 16 notes sounding are 2,945 ns a block, against 14,790 when every end was recomputed at every event.
- A step comes at most every 110 samples, so the arpeggiator stays under 0.5 ns per sample even then.

## References

- [arpeggiator.md](arpeggiator.md), [arpeggiator-pattern.md](arpeggiator-pattern.md) and [tempo-sync.md](tempo-sync.md), and their references (the manual pp. 20–22; the developer on KVR; the preset template).
- Inventory §9, [The arpeggiator: what is known](../reference/sylenth1-features.md#the-arpeggiator-what-is-known) (AR10, AR15, AR22–AR24), and §8 (S1, S4, S7–S11, S13).
- KVR, "Sylenth1 v3.050 Beta", [t=518048](https://www.kvraudio.com/forum/viewtopic.php?t=518048) (January–March 2019): fluffy_little_something, [p=7287454](https://www.kvraudio.com/forum/viewtopic.php?p=7287454) (17 Jan 2019); Echoes in the Attic, [p=7324924](https://www.kvraudio.com/forum/viewtopic.php?p=7324924) and [p=7328580](https://www.kvraudio.com/forum/viewtopic.php?p=7328580). "arpeggiator swing?", [t=236039](https://www.kvraudio.com/forum/viewtopic.php?t=236039) (2008–2018), Echoes in the Attic, [p=3417994](https://www.kvraudio.com/forum/viewtopic.php?p=3417994) (19 Jan 2009). "Berlin school presets for Sylenth?", [t=576986](https://www.kvraudio.com/forum/viewtopic.php?t=576986), Boy Wonder (24 Jul 2022).
- ROLI forum, [a request for ms arpeggiator timing](https://support.roli.com/support/discussions/topics/36000005780) (read in a search summary only).
- R. L. Graham, D. E. Knuth and O. Patashnik, *Concrete Mathematics*, 2nd ed., Addison-Wesley, 1994, ch. 3: ⌈k · n / d⌉ and integer positions.
- H. S. Warren, *Hacker's Delight*, 2nd ed., Addison-Wesley, 2012, ch. 9: dividing a double-word by a word, the portable fallback.
- Roger Linn, interviewed in *Attack Magazine*, ["Roger Linn on swing, groove & the magic of the MPC's timing"](https://www.attackmagazine.com/features/interview/roger-linn-swing-groove-magic-mpc-timing/) (2 July 2013): swing as the ratio of the first sixteenth's length to the pair's, 50% straight, with the groove between 50% and about 70% (read through excerpts and a summary; the page's comments, not Linn, give the MPC60's settings up to 75%).
- B. C. J. Moore, *An Introduction to the Psychology of Hearing*, 6th ed., Brill, 2012, ch. 5 and 6: temporal resolution (gaps and order judgements in the millisecond range).
