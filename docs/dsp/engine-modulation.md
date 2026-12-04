# The modulation state, and the modulation knobs

M1.8 task 3. M1.5 built the modulation system: a patch of 16 slots, the sources and destinations, and a `SourceContext` that each voice reads. This task gives the engine the state the voices read, and settles how it changes over time. This page covers:
- what has to be at a sample, and what can be taken later;
- what the sources say about Sylenth1 (very little);
- the prototype and its candidates;
- what they measured, and the recommendations.

**Status:** done (2026-12-04). The project owner chose every recommendation ([the decision](#the-decision)), and stage 2 built it in `libs/dsp` ([as built](#as-built)).

Read [modulation.md](modulation.md), [modulation-sources.md](modulation-sources.md#as-built), [tempo-sync.md](tempo-sync.md) and [engine-midi.md](engine-midi.md) first.

## Theory

### Who reads what, and when

A voice renders on its own 32-sample grid, counted from its note-on. At each grid point it reads the modulation knobs and the patch. It reads the controllers (the mod wheel, channel pressure, Step Velocity) at absolute samples. So there are three kinds of change:

- **Read at absolute samples** (a controller): exact, provided no voice reads past the event before the event is applied. The voices' call has to end there.
- **Read at grid points** (a knob, a slot): up to 31 samples late, differently for each voice. A *step* in what is heard is a click; a *ramp* isn't.
- **Run by the voice** (an envelope, an LFO): changing its rate changes the future, not the present. Its output stays continuous, whether the knob steps or ramps.

That predicts which knobs need a ramp. A time or a rate doesn't. A gain or an offset multiplies or adds to the output directly, so it does.

### A free LFO and its copies

A free LFO has one global instance. A voice copies it at a note-on from silence and then runs its copy. While nothing changes, the copies stay in phase, so the notes move together. When the Rate knob moves, the global instance changes at the event's sample, and each voice at its next grid point. The difference is a phase error that the next change adds to.

### Tempo sync

A synced LFO needs an exact phase increment (`notePhaseIncrement()`), because a rate in hertz rounded to a `float` drifts ([tempo-sync.md](tempo-sync.md)). Free ignores Sync (manual p. 20; decided 2026-11-14). So PLAN's "a synced free instance's rate" has nothing to settle: a free LFO runs in hertz.

## Sylenth1: what is known

Four searches found nothing on these four subjects: the wheel or pressure on one channel and notes on another, a synced LFO's Rate while it is modulated, zipper noise from the mod envelopes' or LFOs' knobs, or MPE. The inventory has the gap as questions EN10–EN12 ([§16](../reference/sylenth1-features.md#16-the-engine-m18)). Everything below that isn't a decided hand-off is ours.

## The prototype

`StateEngine` ([state_candidates.hpp](../../tests/dsp/engine/state_candidates.hpp)) wraps task 2's MIDI prototype with the modulation state. It splits each host block at the events that change what the voices read.

**One departure from the brief.** Task 3 was to prototype on task 2's stage-2 `Synth`. The `Synth` can't pass its voices sources, and stage 1 doesn't change `libs/dsp`. So the voices run in task 1's frame prototype (`BasicEngineCandidate`), behind task 2's MIDI prototype. With no modulation, the result is the library's `Synth` to the bit, at host blocks of 1, 37 and 4,096 and at 44.1, 48 and 96 kHz. With modulation it is M1.5's `LibraryEngine`, to the bit, at the same blocks. None of the `Synth`'s code runs in it, so a stub can't silence both sides of stage 2's comparison.

Each voice is the library's `dsp::Voice`, given its own copy of the context (its note's channel's controllers, and the knobs as they stand there). A test reaches the voice's private LFO state to prototype a synced LFO and a ramped Offset ([voice_internals.cpp](../../tests/dsp/engine/voice_internals.cpp)).

The candidates, with the recommended one first:

| Question | Candidates |
|---|---|
| Mod envelope knobs, LFO Rate | step (the value from the voice's next grid point, as today); a 10 ms ramp |
| LFO Gain, LFO Offset | a 10 ms ramp; step |
| The wheel and channel pressure | a ramp per channel, each voice reading its note's; one global ramp |
| A voice taken to another channel (a steal, a legato note) | glide to the new channel's value over 5 ms; step |
| Where a controller's value ends the voices' call | while any voice may still read it; while the patch has a route; always |
| A patch change | at its sample; at the block's start |
| Rate modulation on a synced LFO | scales the exact increment; moves along the list of note values |
| A free LFO's copies after a Rate change | copied again from the global instance; left to run |

## What they measured

Run: `build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[engine-state-report]"`. Clicks are the energy above 1 kHz relative to an instant unit step, in dB, so lower is better.

### Host blocks

Six busy scripts of 2 s with a 0.5 s silence: how many of the six render the same to the bit in blocks of 1 and 37 as in 4,096, with the average number of engine calls at 4,096.

| Candidate | blocks of 1 | of 37 | calls |
|---|---|---|---|
| the recommended settings | 6/6 | 6/6 | 439 |
| controllers split only while the patch has a route | **3/6** | **3/6** | 434 |
| controllers always split | 6/6 | 6/6 | 488 |
| a patch change at the block's start | **0/6** | **0/6** | 383 |
| every other alternative | 6/6 | 6/6 | 439 |

*Found:* splitting "only while a route reads it", as the hand-off says, must count the voices still crossfading off a removed route. They read the wheel for up to 20 ms more. A call that runs past the wheel's event then depends on the host's block.

### Knobs: step against ramp

A1 a sine at A3, filters bypassed, the source on Mix A at +5. *Click:* one jump over the range. *Zipper:* a slow 7-bit sweep, average of 15 points. *Still:* the knob left alone.

| Knob | still | click: step | click: ramp | zipper: step | zipper: ramp |
|---|---|---|---|---|---|
| Mod Env Attack 0.5 to 5 s, while attacking | −87.8 | −87.8 | −87.8 | −87.8 | −87.8 |
| Mod Env Decay 1 to 5 s, while decaying | −91.3 | −91.2 | −91.2 | −91.0 | −91.0 |
| Mod Env Sustain 0 to 1 | −91.4 | −50.2 | −59.8 | −86.0 | −88.3 |
| LFO Rate 2 to 6 | −90.6 | −73.3 | −77.3 | −90.1 | −90.1 |
| LFO Gain 0 to 10 | −91.4 | −33.2 | **−57.9** | −73.2 | **−89.5** |
| LFO Offset −10 to 10 | −96.2 | −24.9 | **−50.2** | −51.8 | **−79.4** |

The envelopes' times and the LFO's Rate sound the same either way. Sustain already has a 10 ms ramp of its own in `Adsr`. **Only Gain and Offset need a ramp.** The hand-off from M1.5 says all of them are ramps, so this is a change to put to the project owner.

### A patch change

A route made at sample 24,013 of a held note is first heard at sample 24,035 at every host block size. Taken at the block's start, it is first heard at 24,003, 23,555 or 20,483 (blocks of 64, 512, 4,096): up to 3,552 samples early. A preset's 16 slots sent at one sample are the same to the bit as one `Patch::set(all)`. Sent a slot every 3 samples, they differ by −17.8 dB, because the voices crossfade to a half-loaded patch first. So a preset must arrive at one sample.

### Tempo sync

A quarter-note LFO at 173 BPM is within 6 × 10⁻¹⁴ cycles of the beats after 60 s. With the Rate knob set to the same frequency it is 8 × 10⁻⁶ cycles out, and growing. Through a tempo ramp (120 to 173 BPM over 2 s) the synced LFO ends 3.5 × 10⁻⁴ cycles from the beats, because a voice takes a tempo at its next grid point. That error doesn't accumulate.

What a Rate modulation of `sum` knob units does to a synced quarter note:

| Sum | scales the increment | moves along the list |
|---|---|---|
| −2 | ×0.251 | ×0.250 |
| −0.1 | ×0.933 | ×1.000 |
| +0.1 | ×1.072 | ×1.000 |
| +0.5 | ×1.413 | ×1.333 |
| +1 | ×1.995 | ×2.000 |
| +2 | ×3.981 | ×4.000 |

### The wheel and pressure, per channel or global

A note held on channel 2, and the wheel (to Mix A) moved on channel 3. Then a legato note and a steal onto channel 3, whose wheel is at 0 while channel 2's is at 127.

| Controllers | another channel's wheel | legato across channels | steal across channels |
|---|---|---|---|
| **per channel, gliding 5 ms** | **unchanged, to the bit** | **−37.5** | −3.4 |
| per channel, stepping | unchanged, to the bit | −14.5 | −5.2 |
| global | −6.0 dB of difference | −36.4 | −3.4 |

The steal's own retrigger dominates its column. Per channel without a glide, a legato note across channels clicks 23 dB louder than it does today.

**Memory:** a `ControllerRamp` is 32 bytes. Per channel, the wheels and pressures take 1,024 bytes, against 64 for two global ones. The engine is about 829 KiB already.

### The free LFOs

Four notes started 1,013 samples apart on a free LFO, then its Rate moved. The largest distance between a voice's phase and the global instance's, 2 s in:

| Rate changes | copied again | left to run |
|---|---|---|
| 0 or 1 | 0 | 0 |
| 100 | 0 | 0.06 cycles |
| 1,000 | 0 | 0.48 cycles |

Left to run, a fast automated sweep takes the notes fully out of phase with each other. A voice whose LFO Rate is modulated per voice keeps its own copy, as decided in M1.5 (its phase is its own from then on).

## CPU

16 sounding voices, stereo blocks of 512 at 48 kHz, medians of three runs of `tools/bench.sh "[engine-state]"`:

| Case | µs a block |
|---|---|
| no modulation | 1,029 |
| the wheel every 32 samples, no route reading it | 1,044 |
| the same, splitting anyway | 1,107 |
| the wheel on Cutoff, still | 1,035 |
| the wheel on Cutoff, every 32 samples | 1,164 |
| 16 channels' wheels on Cutoff, each every 128 samples | 1,103 |
| the same, one global wheel | 1,106 |
| LFO 1 on Pitch, still | 1,097 |
| the same, Gain every 32 samples: ramp / step | 1,198 / 1,190 |
| the same, Offset every 32 samples: step | 1,190 |
| the same, synced | 1,192 |

Per-channel controllers cost what global ones do. Skipping the splits while nobody reads the wheel saves 6%. The prototype's Offset ramp costs 2,977 µs because it renders an LFO again for every sample. In the library, Offset would use Gain's arithmetic. The synced figure includes rendering each LFO twice, so it is an upper bound.

## Recommendations

| # | Question | Recommendation | Why | Alternatives |
|---|---|---|---|---|
| 1 | **The mod wheel and channel pressure** (the open question) | **Per MIDI channel.** A ramp for each on every channel, each voice reading its note's. A voice taken to another channel glides to that channel's value over 5 ms. | Matches the project owner's choice for the bend and the pedal. Another channel's wheel leaves a note unchanged to the bit, where a global wheel moves it by −6 dB. It costs nothing measurable and 1 KiB. | One global wheel. Per channel without the glide, which clicks on a legato note across channels (−14.5 dB against −37.5). |
| 2 | **The modulation knobs** (changes the hand-off) | **LFO Gain and Offset as global 10 ms ramps. The mod envelopes' knobs and LFO Rate stay steps** at the voice's next grid point. | Ramps make no audible difference to times, rates and levels that are already smoothed, and add state to every voice. | Every knob a ramp, as the hand-off says. |
| 3 | **Rate modulation on a synced LFO** | **It scales the note's increment**, as it scales a free-running rate. | Required by the hand-off. Continuous, and the same law as with Sync off. | It moves along the list of note values: always in time, but in steps. |
| 4 | **Free LFOs after a Rate change** | **Each voice copies the global instance again**, at its next grid point. | Otherwise an automated Rate takes the notes out of phase with each other. | Left to run. |
| 5 | **Where a controller splits the voices** | **While any voice may read it**, crossfades off removed routes included. | Splitting only while the patch has a route isn't block-independent. | Always split (+6%). |
| 6 | **A patch change** | **At its sample, and a preset as one `Patch::set(all)`** at one sample. | Required by the hand-off. Sent piecemeal, a preset is crossfaded twice. | — |
| 7 | **What else follows the channel** | **Only the wheel, pressure and Step Velocity.** The patch, the knobs, the free LFOs and Sync stay global. | One preset, one set of knobs. The free LFOs are one instance because the notes move together. | — |

Rows 1, 2 and 4 are put to the project owner. Rows 3, 5, 6 and 7 follow from the hand-offs or from the measurements.

## The decision

The project owner chose every recommendation on 2026-12-04 (Decisions log):
- **The mod wheel and channel pressure (row 1): per MIDI channel, gliding.** A voice taken to another channel glides to its values over 5 ms.
- **The modulation knobs (row 2): only LFO Gain and Offset are ramps.** The mod envelopes' knobs and LFO Rate stay steps. This replaces M1.5 task 3's hand-off, which made all of them ramps.
- **The free LFOs (row 4): they stay in phase.** Each voice copies the global instance again after a Rate or waveform change. A voice whose LFO Rate a route has ever modulated keeps its own phase.

Rows 3, 5, 6 and 7 follow from the hand-offs and the measurements. The prototype's default settings are the decision. EN10–EN12 stay open for what Sylenth1 does.

## What the library needs (stage 2)

- **`VoiceKnobs`** carries the note's MIDI channel, which the allocator already knows when it gives each voice its `PitchBend`. The wheel, pressure and Step Velocity ramps become one per channel, and the context points at the first of each.
- **`SourceContext`** gains the ramps that Gain and Offset are read from, and a synced LFO's exact increment.
- **`dsp::Voice`:**
  - Offset runs linearly between grid points, as Gain does;
  - a voice taken to another channel glides between the two channels' controller values;
  - a free LFO is copied again when the global instance's Rate or waveform has changed;
  - a synced LFO's increment is scaled by its Rate modulation at each grid point.
- **`Synth`:** the state itself, and `Param`s for the mod envelopes, the LFOs, Sync and the 16 slots (source, destination and amount each). CC 1, channel pressure and CC 121 go to their channel's ramps.
- **Merge Step Velocity's values by sample.** The routers return them channel by channel. Splitting the voices at each in turn applies a later channel's values late. The prototype had this fault; the block-size test caught it.

## As built

Stage 2 (2026-12-04) built the decision in `libs/dsp`. It is bit for bit the prototype's default settings at host blocks of 1, 37 and 4,096 and at 44.1, 48 and 96 kHz.

### The engine

[synth.hpp](../../libs/dsp/include/anoesis/dsp/engine/synth.hpp) and [synth.cpp](../../libs/dsp/src/synth.cpp) gain:
- **14 `Param`s**, after task 2's:
  - the mod envelopes' Attack, Decay, Sustain and Release;
  - the LFOs' Waveform, Rate, Gain, Offset, Free and synced Rate, and Sync for both;
  - a slot's source, destination and amount. A preset is its 48 slot `Param`s at one sample. Outside `process()`, `setPatch()` sets all 16 slots.
- **The modulation state**, allocated with the engine: the patch, the `SourceContext`, 16 `ChannelControllers` (wheel, pressure, Step Velocity), the two free LFOs, and Gain's and Offset's ramps.
- **Controllers that split only while they are read.** CC 1, channel pressure and CC 121 end the voices' call at their sample while a route reads the source, and for as long after a route is removed as a voice may still be crossfading off it. Otherwise each is set at its own sample without ending the call. The tempo does the same while an LFO is synced.
- **Step Velocity** works the same way. While it is read, a router piece's values wait, sorted by sample, and each ends the voices' call at its sample. The router doesn't run on while any waits, nor past a change of the routes, which decides whether they wait.
- **An event past the block's end:** the wheel, pressure and the LFOs' tempo take effect after the last sample, as the voice knobs do. Notes, the pedal, the bend and the arpeggiator's tempo keep task 2's rule (at the last sample).

### The voice

[voice.hpp](../../libs/dsp/include/anoesis/dsp/voice/voice.hpp), where a caller that passes no channel controllers, ramps or Sync renders as before, to the bit:
- **Its channel's controllers** come through `VoiceKnobs::controllers`, which the allocator sets from the note's channel, as it does the bend.
- **A change of channel while it sounds** starts a 5 ms `ControllerRamp::glide()` for each controller it reads. The glide ends at the first grid point after it.
- **Offset runs linearly between grid points**, as Gain does, and the skip test's bound covers both ends.
- **A synced LFO** takes `LfoSettings::syncIncrement`, scaled by `syncedLfoIncrement()`.
- **A free LFO** copies the global instance again when `SourceContext::freeChanges` moved, while its copy is still in step.

### CPU and memory (stage 2)

The same setup as stage 1's table: medians of three runs of `tools/bench.sh "[engine-state]"`, µs a block of 512, 16 voices sounding.

| Case | prototype | library |
|---|---:|---:|
| no modulation | 1,058 | 1,058 |
| the wheel every 32 samples, no route reading it | 1,065 | 1,058 |
| the wheel on Cutoff, still | 1,073 | 1,064 |
| the wheel on Cutoff, every 32 samples | 1,203 | 1,179 |
| 16 channels' wheels on Cutoff, each every 128 samples | 1,143 | 1,133 |
| LFO 1 on Pitch, still | 1,142 | 1,139 |
| the same, Gain every 32 samples | 1,241 | 1,215 |
| the same, Offset every 32 samples | 3,163 | **1,213** |
| the same, synced | 1,242 | **1,134** |

Task 2's benchmark of the library, against the commit before: 1,105 µs with the keys through (before: 1,100) and 458 with a busy arpeggiator (before: 452). That is 0.5% and 1.3% more with no modulation in use.

**Memory:** the engine, voices included, goes from 1,397 to 1,434 KiB. Of the 37 KiB added, 32 is the room for 1,024 waiting Step Velocity values, 2 is the 16 voices' new state, and 1.5 is the 48 controller ramps (16 of which task 2 already had).

### What differs from the prototype, and why

- **The prototype changed first in two places.** A voice that changes channel glides only the controllers it reads, and a free LFO's copy counts as in step until its Rate is modulated, it is retriggered, or Free goes off. Stage 1's report, re-run, prints the same tables.
- **A part that an Offset ramp lifts from silence starts one sample earlier in the library.** The prototype renders a moving Offset a sample at a time, so its skip test sees only the first sample, where the part is still silent. The library sees the whole segment. That one test checks the output itself, not the prototype.

### The tests

[synth_modulation_test.cpp](../../tests/dsp/engine/synth_modulation_test.cpp) (`[engine][synth][modulation]`), driven by the prototype's scripts converted to the library's events ([state_events.hpp](../../tests/dsp/engine/state_events.hpp)):
- **bit for bit the prototype** on the busy script, with a long silence, at host blocks 1, 37 and 4,096 and at three rates; no allocation, nothing dropped, the output guard at 0;
- **each rule on its own**, on channels other than 0 and mostly at 44.1 kHz: the wheel, pressure and CC 121 per channel; the glide between channels; Step Velocity (two arpeggiators, 16 at one sample, a 1.5 ms step); a removed route still read; sync and the tempo; the free LFOs; a preset at one sample; `setImmediately()`, `setPatch()`, `reset()` and an empty block;
- the two new helpers, `ControllerRamp::glide()` and `syncedLfoIncrement()`.

**Red first:** all 11 `Synth` cases written before the code failed against parameters that did nothing. The prototype runs none of the `Synth`'s code, so the stub couldn't silence it.

**54 deliberate breaks.** The first run caught 35, and one break's pattern didn't match the code (caught once fixed). 18 survived:
- **13 were gaps in the tests**, now closed. Most needed a value to arrive while an older ramp was still moving, a rate above 48 kHz, or an event exactly on a voice's grid point.
- **4 showed code with no effect**, now removed: a second restart of the free LFOs, a channel check in the legato path, an early mark on a free copy, and Step Velocity applied before a hand-over that can't hear it.
- **1 changes nothing:** `reset()` clearing a flag that every LFO start sets.

Three of the caught breaks never finished and were stopped by a time limit.

## What this pushes on

- **Task 4:** a global destination (Distortion Amount, Phaser CenterFreq) driven by the wheel needs one wheel out of 16 channels. Which one is task 4's to ask. The latest event on any channel is the simplest rule.
- **M1.9:** the new `Param`s mapped from their host parameters. CC 1 and channel pressure are left to the engine.
- **M1.10:** a preset load is its slots' 48 `Param`s at one sample, or `setPatch()` outside `process()`.
- **Phase 3:** the free LFOs run even when neither is Free, so that one switched to Free is in phase.
- **MPE (Phase 2):** per-channel wheels and pressure are most of what MPE needs; its master channel, which acts on every note, is not.

## Stage 1's tests

- [state_candidates_test.cpp](../../tests/dsp/engine/state_candidates_test.cpp): 8 cases, `[engine-state]`. The wiring against the `Synth` and `LibraryEngine`; the host's blocks, allocation and the output guard; per-channel controllers on channels other than 0; CC 121; the split rule; sync; the free LFOs' phase.
- [state_report.cpp](../../tests/dsp/engine/state_report.cpp): the tables (hidden).
- [state_benchmark.cpp](../../tests/dsp/benchmarks/state_benchmark.cpp): CPU (`"[engine-state]"`, a `[!benchmark]`).

## References

- *Sylenth1 User Manual* v2.5, pp. 12 (Sync) and 20 (Free).
- MIDI Manufacturers Association, RP-015 (Reset All Controllers).
- [modulation-hand-offs.md](modulation-hand-offs.md), [engine-events.md](engine-events.md) and [engine-midi.md](engine-midi.md): the hand-offs this absorbs.
