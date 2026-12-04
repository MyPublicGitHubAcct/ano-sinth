# The master effects, the global destinations and the at-rest check

M1.8 task 4. M1.7 built the seven master effects and their chain. This task puts the chain into the engine. It also settles where a modulation source gets its value when the destination belongs to no voice, and when the engine is silent. This page covers:
- why an effect's knob can't simply read a voice's source;
- what the sources say about Sylenth1 (little);
- the prototype and its candidates;
- what they measured, and the recommendations.

**Status:** done (2026-12-04). The project owner chose every recommendation ([the decision](#the-decision)), and stage 2 built it in `libs/dsp` ([as built](#as-built)).

Read [effects-chain.md](effects-chain.md), [modulation.md](modulation.md), [modulation-sources.md](modulation-sources.md) and [engine-modulation.md](engine-modulation.md) first.

## Theory

### One effect, many voices

Two destinations belong to the whole instrument: Distortion Amount and the phaser's CenterFreq. The sources mostly belong to voices: each of 16 notes has its own mod envelope, velocity and keytrack. An effect runs once, so it needs one value.

- **The newest voice's value** jumps when that voice is stolen or ends.
- **A sum or an average over the voices** changes with the number of notes.
- **A copy of the source that belongs to the engine** has neither problem. M1.5 decided on this. The copy needs its own rules for when its envelope opens, and whose velocity it holds. Those rules are this task's.

### Two kinds of split

An engine that takes events at their samples has to cut its block there. Cutting costs a little each time, so a cut should reach only what the event changes. The effects run in series, and none of them depends on how its block is cut (M1.7). So effect 3's block can be cut at effect 3's knob while effects 1 and 2 have already run the whole block.

### At rest

"Silent" can mean two things:
- **Exact rest:** every state is exactly 0, so silence in gives exact silence out, for ever.
- **Quiet for a while:** the output has stayed under a level for some time. That time must be longer than the longest gap in a tail (the delay's 4 s, plus the reverb's pre-delay), or a late echo is cut off.

## What is known about Sylenth1

- The manual lists both destinations and says nothing about where a global value comes from.
- An [AudioTent tutorial](https://audiotent.com/blogs/production-tips/5-things-you-need-to-know-about-sylenth1) shapes Distortion Amount with an envelope, "this way only a certain part of the sound such as transients will be affected". So an envelope there starts with the notes. Chords aren't covered.
- Three searches (2026-12-04) found nothing on chords, MIDI channels, the arpeggiator, or what the effects do during silence. A [KVR thread](https://www.kvraudio.com/forum/viewtopic.php?p=3187717) on version 2's idle CPU is about one patch and a Windows color setting.

The open questions are EN13–EN16 in [the inventory](../reference/sylenth1-features.md), with the test that would answer each.

## The prototype

- [`GlobalSources`](../../tests/dsp/engine/global_sources.hpp) is the sources' global copies. It is told every event at its absolute sample, and gives the two sums at each absolute 32-sample grid point.
- [`EffectsEngine`](../../tests/dsp/engine/effects_candidates.hpp) runs task 3's prototype engine, then the library's `MasterEffects`, then Main Volume, the meter and the guard. It has a parameter for every knob and switch of every effect.

The [tests](../../tests/dsp/engine/effects_candidates_test.cpp) pin down the following:
- With every effect off, the output is the engine's without them, to the bit.
- Busy scripts give the same bits in host blocks of 1, 37, 64, 512 and 4,096, at 44.1 and 48 kHz.
- Cutting one effect's block gives the same bits as cutting the whole chain's.
- The source rules below hold.

## Measurements

From the [report](../../tests/dsp/engine/effects_report.cpp) (`[engine-effects-report]`).

### 1. Host blocks

Busy scripts, four seeds, 4 s with a 2 s silence: those whose output in blocks of 1 and 37 matches that in 4,096 to the bit, and the RMS difference from the recommended settings.

| Candidate | blocks of 1 | of 37 | difference, dB |
|---|---|---|---|
| recommended | 4/4 | 4/4 | none |
| events split the whole chain | 4/4 | 4/4 | none |
| the effect's 10 ms ramp, aimed again | 4/4 | 4/4 | −3.8 |
| the played keys gate | 4/4 | 4/4 | −3.2 |
| the latest wheel | 4/4 | 4/4 | −7.9 |
| the highest wheel | 4/4 | 4/4 | −10.8 |

The skip candidates never slept in these scripts, because the phaser is on (table 6). Table 7 tests them.

### 2. An LFO on the phaser's CenterFreq

LFO 1, a free sine, amount 4: how much of its ±2 units the center makes.

| LFO | 32-sample ramp | the effect's own 10 ms ramp, aimed again |
|---|---|---|
| 1 Hz | 100% | 100% |
| 5 Hz | 100% | 96% |
| 10 Hz | 100% | 85% |
| 20 Hz | 100% | 64% |
| 50 Hz | 100% | 31% |
| 100 Hz | 99% | 16% |

### 3. A new note's velocity

Mono Legato, a sine. A second key at velocity 127 follows one at 1, with Velocity on CenterFreq at 6. The values are the energy above 1 kHz around the second key, in dB re an instant unit step's.

| | click |
|---|---|
| no route | −68.1 |
| over 5 ms | −13.2 |
| over one segment (32 samples) | −2.7 |

### 4. One value out of 16 channels

Mod wheel on Distortion Amount at 10, the knob at 0: the Amount after each event, in order.

| Event | last note's channel | latest moved | highest |
|---|---|---|---|
| channel 1's wheel to 127 | 10.0 | 10.0 | 10.0 |
| a note on channel 1 | 10.0 | 10.0 | 10.0 |
| a note on channel 2, whose wheel is at 0 | 0.0 | 10.0 | 10.0 |
| channel 2's wheel to 32 | 2.5 | 2.5 | 10.0 |
| another note on channel 1 | 10.0 | 2.5 | 10.0 |
| channel 1's wheel to 0 | 0.0 | 0.0 | 2.5 |

On one channel, all three are the same.

### 5. The arpeggiator and the envelopes

Two keys held for 2 s, the arpeggiator at 1/16 and 120 BPM, Mod Env 1 on CenterFreq: the envelope's attacks.

| Arp Gate | the notes that sound | the keys played |
|---|---|---|
| 50%, 90%, 100% | 16 | 1 |

### 6. To silence

Seconds from a note's end (release 0) until the output stays below a level, and until exact rest.

| On | −90 dBFS | −120 dBFS | exact rest |
|---|---|---|---|
| nothing | 0.00 | 0.00 | 0.02 |
| distortion | 0.01 | 0.01 | 0.04 |
| phaser | 0.04 | 0.06 | **never** (0.58 since stage 2) |
| chorus | 0.10 | 0.13 | 0.74 |
| EQ | 0.01 | 0.02 | 0.12 |
| reverb, Size 0.4 | 2.74 | 3.62 | 5.28 |
| delay, 125/188 ms, Feedback 40% | 1.88 | 2.44 | 7.75 |
| compressor | 0.00 | 0.00 | 1.37 |
| every effect but the phaser | 2.68 | 3.62 | 9.44 |
| the longest reverb and delay (4 s, Feedback 100%) | 376 | 500 | 792 |

**A flaw in the phaser.** It never rests in the engine. With denormals flushed to zero, as they are on the audio thread, its allpass and highpass states stop decaying just above the threshold they are flushed at: each step toward 0 is itself a denormal, so it is lost. M1.7's tests ran with denormals on, where the decay goes on. Nothing is audible (about −700 dB). Stage 2 fixed it ([as built](#the-phaser-at-rest)).

### 7. Asleep at rest

Every effect but the phaser on; a note, 20 s of silence, the same note again.

| The chain sleeps | not run | second note's difference from no skip, dB | same in any host block |
|---|---|---|---|
| from an absolute 64-sample point | 51% | 0.2 | yes |
| per host block | 50% | 0.4 | **no** |

The difference is as loud as the note, because the chorus's and reverb's LFOs stood still during the silence and the second note met them elsewhere in their cycles.

### 8. The loudest output

16 notes of the pad, every effect but the EQ and the compressor on. The meter reads above 0 dBFS, nothing clips, and the guard counts 0.

| Main Volume | largest sample, dBFS | meter, dBFS | guard |
|---|---|---|---|
| 1 | 5.5 | 5.5 | 0 |
| 2 | 11.6 | 11.6 | 0 |

### CPU

[The benchmark](../../tests/dsp/benchmarks/engine_effects_benchmark.cpp), stereo blocks of 512 at 48 kHz, no note sounding, the median of three runs.

| | µs / block | % of a core |
|---|---:|---:|
| every effect off | 6.8 | 0.06 |
| every effect on | 229.9 | 2.16 |
| + a chorus knob every 32 samples, splitting the chorus | 232.1 | 2.18 |
| + the same, splitting the chain | 238.1 | 2.23 |
| + LFO 1 on CenterFreq, splitting the phaser | 230.3 | 2.16 |
| + the same, splitting the chain | 233.8 | 2.19 |
| + four global routes | 232.9 | 2.18 |
| at rest, all but the phaser on, no skip | 157.6 | 1.48 |
| at rest, the same, asleep | 7.1 | 0.07 |

A global route costs about 1% of the chain at most.

## Recommendations

Settled by the measurements or by earlier decisions:

1. **Each event splits only its own effect.** It gives the same bits as splitting the chain, and costs a quarter as much.
2. **A modulated knob moves by a 32-sample ramp to each grid point's value.** The effect's own 10 ms ramp loses a third of a 20 Hz LFO.
3. **The engine owns the knob's 10 ms ramp while it is modulated.** The effect takes it back once the routes are gone and the knob has arrived. With no global route, nothing is split and no copy runs.
4. **The envelopes open with the first note and close with the last** (M1.5). The pedal's notes count as held. A second note doesn't start them again.
5. **Velocity and keytrack are the last note's.** They move over 5 ms, or over Portamento's time when the note glides, and keytrack follows the bend. In Mono Legato they return to the key still held.
6. **A free LFO is the engine's free instance; any other restarts with the phrase.** It is exact under Sync. A route to its Rate or Gain also acts on the copy, so "mod wheel brings in the phaser's LFO" works.

For the project owner to choose:

7. **The wheel, pressure and Step Velocity, out of 16 channels: the last note's channel.** This matches the voices, which read their own channel. The alternatives are the last controller moved on any channel, or the highest of the 16.
8. **With the arpeggiator on, its notes gate the envelopes.** An envelope on the phaser then moves with every step. The alternative is the played keys, one sweep per chord.
9. **At rest means exact rest.** It never cuts off an echo and needs no settings. Typical tails take about 9 s. The alternative is a quiet threshold (−120 dBFS held for 4.5 s): about 8 s for the same tails, with a small risk to late echoes.
10. **No skip at rest.** An idle engine with every effect on costs 2.2% of a core. Sleeping on the grid would save nearly all of it, but notes after a silence would then sound different. An exact skip, with the effects' clocks moved on in closed form, stays in Phase 3.

## The decision

The project owner chose every recommendation on 2026-12-04 (Decisions log):
- **The mod wheel, channel pressure and Step Velocity (row 7): the last note's channel.**
- **The envelopes with the arpeggiator on (row 8): its notes gate them**, so they start at each arpeggiated note.
- **At rest (row 9): exact silence**, with nothing left in any voice or effect.
- **During silence (row 10): the effects keep running.** An exact skip stays in Phase 3.

Rows 1–6 follow from the measurements and earlier decisions. The prototype's default settings are the decision. EN13–EN16 stay open for what Sylenth1 does.

## As built

Stage 2 (2026-12-04) built the decision in `libs/dsp`. It is bit for bit the prototype's default settings at host blocks of 1, 37 and 4,096 and at 44.1, 48 and 96 kHz.

### The engine

- **[engine_event.hpp](../../libs/dsp/include/anoesis/dsp/engine/engine_event.hpp)** holds the engine's events and `Param`s, which were in synth.hpp. It gains 50 `Param`s for the effects, in the chain's order. `effectOf()` gives a parameter's effect.
- **[`GlobalSources`](../../libs/dsp/include/anoesis/dsp/engine/global_sources.hpp)** is the sources' global copies. It sees the notes exactly as the voices' allocator gets them, the arpeggiator's included. For each absolute 32-sample grid point it writes the two destinations' sums. With no global route it only follows the notes and moves the free LFOs on, which the engine did before.
- **[`EffectsStage`](../../libs/dsp/include/anoesis/dsp/engine/effects_stage.hpp)** runs `MasterEffects` one effect at a time over the block. Each effect's block is cut at its own events and, while one of its knobs is modulated, at the grid.
- **`Synth`** runs the voices, then the effects, then Main Volume. `isAtRest()` is true when no voice sounds, no note is to come (the arpeggiator holding keys, or an empty block's keys), and no effect has anything left.
- **The controllers** now also cut the voices' block while only a global route reads them, so the copies read them at the right sample.
- **`prepare()` now allocates**, for the effects' buffers. Nothing allocates after it.

Smaller additions:
- `LinearSmoother::setTargetOver()`, a ramp with its own length. `Distortion::rampAmount()` and `Phaser::rampCenter()` use it.
- `modulation::compileGlobal()`, the routes the engine evaluates, and `modulation::blend()`, the routes' crossfade, which the voice now shares.

### The phaser at rest

With denormals flushed to zero, a decaying state stops where its next step would be a denormal. That is above the smallest normal number by a factor of 1/g, where g is the filter's coefficient, up to about 2^-106 in the phaser. The phaser now sets its states to 0 below 2^-100 (−602 dB). It rests 0.58 s after a note, and every effect together after 9.2 s.

### CPU and memory

The same setup as stage 1's table, µs a block of 512, the median of three runs.

| | prototype | library |
|---|---:|---:|
| every effect off | 6.8 | 4.7 |
| every effect on | 229.5 | 229.7 |
| + a chorus knob every 32 samples | 233.7 | 231.5 |
| + LFO 1 on CenterFreq | 232.8 | 230.0 |
| + four global routes | 233.7 | 231.9 |
| at rest, all but the phaser on | 160.2 | 156.7 |

With 16 voices sounding and every effect off, the engine costs about what it did before this task (1,068 against 1,058 µs, one run).

**Memory:** 1,448 KiB as constructed (before: 1,434), and 2,523 KiB more at `prepare()` for blocks of 512 at 48 kHz. Those are the effects' buffers.

### The tests

[synth_effects_test.cpp](../../tests/dsp/engine/synth_effects_test.cpp) (`[engine][synth][effects]`), driven by the prototype's scripts:
- **bit for bit the prototype** on busy scripts with a silence, with no allocation, nothing dropped and the guard at 0;
- **each rule on its own:** every source on a global destination; Mono Legato; the arpeggiator; the LFOs free, synced and modulated; a route that comes and goes while its wheel moves; `setImmediately()`, `reset()`, and the at-rest check.

The phaser's rest, the new ramp and the routing helpers have tests beside their own.

**Red against an inert stage:** with the effects stage doing nothing, 8 of the 10 `Synth` cases failed. The other two don't need it: one has every effect off, and one is the arpeggiator's and an empty block's part of the at-rest check.

**28 deliberate breaks.** Two survived at first. One was a gap in the at-rest test, now closed. The other showed a line with no effect, now removed.

**The prototype changed first in one place:** a new note on another channel moves only the controllers a route reads over 5 ms. Stage 1's report, re-run, prints the same tables but for the phaser's rest.

## What this pushes on

- **M1.9:** the 50 effect `Param`s mapped from their host parameters, in library units.
- **M1.12:** `isAtRest()` is exact, so it comes about 9 s after typical tails and minutes after the longest. The tail length reported to the host is that milestone's question.
- **Phase 3:** the effects cost 2.2% of a core in silence. An exact skip has to move their clocks on in closed form.

## Trade-offs and alternatives considered

- **A copy of the sources against the newest voice's.** Copies need their own envelopes and LFOs, but they run only while a global route reads them.
- **An effect's ramp aimed again every 32 samples** needs no change to the effects, but acts as a lowpass on the modulation (table 2).
- **Skipping per host block** is simpler than sleeping on a grid, but the output depends on the host's block size (table 7). That breaks M1.8's first invariant.

## Tests

- [`effects_candidates_test.cpp`](../../tests/dsp/engine/effects_candidates_test.cpp): the prototype, as listed above.
- [`synth_effects_test.cpp`](../../tests/dsp/engine/synth_effects_test.cpp): the engine [as built](#the-tests).

## References

- PLAN.md, M1.8 task 4, and the hand-offs from M1.5 and M1.7 under M1.8.
- [effects-chain.md](effects-chain.md): the chain, its levels, and why it has no skip.
- [engine-modulation.md](engine-modulation.md): the controllers per channel, the free LFOs.
- AudioTent, ["5 things you need to know about Sylenth1"](https://audiotent.com/blogs/production-tips/5-things-you-need-to-know-about-sylenth1).
