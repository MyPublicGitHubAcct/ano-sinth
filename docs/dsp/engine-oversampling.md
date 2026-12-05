# The oversampling options: real-time and render

M1.8 task 5. Sylenth1 v3.050 added two oversampling settings, one for real-time playback and one for offline rendering. This page covers:
- what running a whole synth at N times the host's rate does, and what it costs;
- what the developer has said about Sylenth1's options, including one fact that changes an earlier decision of ours;
- the prototype and its candidates;
- what they measured, and the recommendations.

**Status:** done (2026-12-04). The project owner chose every recommendation ([the decision](#the-decision)), and stage 2 built it in `libs/dsp` ([as built](#as-built)).

Read [oversampling.md](oversampling.md), [engine.md](engine.md) and [filters.md](filters.md) first.

## Theory

### Why a synth needs no upsampler

Oversampling an effect means upsampling its input, processing, and filtering back down. A synth has no input: its oscillators are band-limited at whatever rate they run. So the whole engine can simply run at N times the rate, and only the way back needs a filter, the **decimator**.

The voices are summed first, and decimation is linear, so one stereo decimator serves every voice.

### The decimator

Going from 16× to 1× in one step would need a long, steep filter. Halving the rate four times is cheap, because only the last halving is close to the audible band. The library's halfbands cover the two lowest ([oversampling.md](oversampling.md)). Two more come from the same design script:

| Halving | Coefficients | Rejection |
|---|---:|---:|
| 16× to 8× | 2 | 129 dB |
| 8× to 4× | 3 | 140 dB |
| 4× to 2× | 4 | 125 dB |
| 2× to 1× | 8 | 104 dB |

### What should not change with N

Anything set in seconds or hertz is the same at any rate. Two kinds of thing are not:
- **What counts samples.** A voice updates its filter every 32 samples, so at 16× it does so 16 times as often.
- **White noise.** Its power spreads evenly up to half the sample rate. At N×, only 1/N of it is in the audible band, and the decimator removes the rest.

## What is known about Sylenth1

The developer, on KVR:
- **What is oversampled at the default setting** ([27 Feb 2019](https://www.kvraudio.com/forum/viewtopic.php?p=7328282)): "at the default 1x oversampling setting, Sylenth1 already uses 2x oversampling in the filters, 4x oversampling in the distortion effect and 2x oversampling in the chorus and phaser effects."
- **The factors** ([28 Mar 2019](https://www.kvraudio.com/forum/viewtopic.php?p=7355287)): 1, 2, 4, 8 and 16. At 16, "it will oversample those parts up to 64x internally".
- **The reverb** ([2 Feb 2021](https://www.kvraudio.com/forum/viewtopic.php?p=8020108)), asked whether the option improves it: "Yes it does improve the reverb too."
- **The settings** are one line in Settings.xml, `<Oversampling realtime="1" render="1"/>`. He recommends 1 or 2 for real time and 4 to 16 for rendering.
- **Changing the factor** ([28 Mar 2019](https://www.kvraudio.com/forum/viewtopic.php?p=7355408)) means to "close and re-initialize the entire plugin".

Two things follow:
- **The whole engine runs at N×, the reverb included**, not only the voices.
- **The filters run at 2× at the default setting.** Until now we assumed 1× (inventory F10), and M1.3 chose 1× as our default for that reason.

Nothing was found on latency.

**How a host says it is rendering** (JUCE 9.0.5, read in `external/JUCE`): the AU and AUv3 wrappers set the mode and call `prepareToPlay()`. VST3's interface asks the host to set the processing up again before it switches. So the mode is known at every prepare.

## The prototype

[`OversampledSynth`](../../tests/dsp/engine/oversampling_candidates.hpp) is the library's `Synth`, prepared at N× with its events' offsets multiplied by N, then the decimator, then Main Volume, the meter and the guard at the host's rate. Its candidates:

| Axis | Candidates (the recommendation first) |
|---|---|
| Factor | 1, 2, 4, 8, 16 |
| What runs at N× | the voices and every effect; the voices and the first three effects (the ones that oversample themselves); the voices alone |

The [tests](../../tests/dsp/engine/oversampling_candidates_test.cpp) pin down the following:
- At 1× it is the `Synth`, to the bit.
- Busy scripts give the same bits in host blocks of 1, 37 and 4,096, at 2×, 4× and 16×, with no allocation.
- The decimator passes 20 kHz and rejects what folds below it by 100 dB.
- Silence is exact, and the engine comes to rest.

## Measurements

From the [report](../../tests/dsp/engine/oversampling_report.cpp) (`[engine-oversampling-report]`).

### 1. The decimator's delay

Group delay in host samples, at 44.1 kHz.

| Factor | 30 Hz | 10 kHz | 15 kHz | 19 kHz |
|---|---:|---:|---:|---:|
| 2× | 1.34 | 1.87 | 3.02 | 6.19 |
| 4× | 1.78 | 2.34 | 3.54 | 6.76 |
| 8× | 1.93 | 2.50 | 3.70 | 6.92 |
| 16× | 1.97 | 2.53 | 3.74 | 6.96 |

At most 2 samples (0.05 ms) at low frequencies. The chain's own delay of up to 10.67 samples is already unreported (M1.7).

### 2. Aliasing in the voice

One voice playing 2,489 Hz through LP24 at 15 kHz, at 44.1 kHz: everything up to 20 kHz that isn't a harmonic, in dB relative to the harmonics.

| Source | Drive | 1× | 2× | 4× | 8× | 16× |
|---|---:|---:|---:|---:|---:|---:|
| saw, filter bypassed | – | −98 | −110 | −119 | −121 | −121 |
| sine | 1 | −106 | −139 | −139 | −137 | −135 |
| sine | 4 | −40 | −86 | −136 | −134 | −131 |
| sine | 16 | −25 | −47 | −90 | −133 | −131 |
| saw | 1 | −44 | −59 | −66 | −73 | −80 |
| saw | 4 | −28 | −35 | −41 | −47 | −53 |
| saw, Resonance 7 | 4 | −16 | −27 | −43 | −50 | −57 |
| saw, Warm Drive off | 4 | −27 | −34 | −40 | −46 | −52 |

- The oscillator is clean at 1×. The aliasing comes from the filter's saturation.
- 2×, where Sylenth1's filters start, is 7 to 46 dB cleaner than 1×.

### 3. Aliasing in the distortion

The same measure on a sine, Amount 7.

| Type | Effects | 1× | 2× | 4× | 8× | 16× |
|---|---|---:|---:|---:|---:|---:|
| Overdrive | at N× | −75 | −119 | −125 | −126 | −126 |
| Overdrive | at the host's rate | −75 | −75 | −76 | −75 | −75 |
| Foldback | at N× | −27 | −34 | −53 | −62 | −77 |
| Foldback | at the host's rate | −27 | −27 | −27 | −27 | −27 |
| Clip | at N× | −45 | −56 | −76 | −87 | −99 |
| Clip | at the host's rate | −45 | −45 | −45 | −45 | −45 |

With only the voices at N×, the setting does nothing for the distortion.

### 4. What else changes with the factor

The same notes against the 16× render, at 48 kHz, 20 Hz to 10 kHz, aligned in time: the difference in dB relative to the signal.

| Patch | 1× | 2× | 4× | 8× |
|---|---:|---:|---:|---:|
| saw through a half-open filter | −48 | −55 | −57 | −58 |
| + Resonance 5 | −35 | −45 | −56 | −49 |
| + a mod envelope on the cutoff | −39 | −46 | −53 | −63 |
| + LFO 1 on the cutoff | −35 | −40 | −41 | −45 |
| distortion | −42 | −51 | −56 | −65 |
| phaser | −40 | −47 | −53 | −57 |
| chorus | −39 | −46 | −52 | −56 |
| EQ | −48 | −56 | −59 | −60 |
| reverb | −31 | −33 | −42 | −44 |
| delay | −42 | −47 | −53 | −55 |
| compressor | −48 | −55 | −57 | −58 |

A render sounds like the playback, "slightly different", as the developer says of his. The voices' finer grid needs no correction.

### 5. Noise

**A flaw, now fixed.** The Noise waveform lost 3 dB with each doubling, also when the host itself ran at 96 kHz. This table is from before the fix; the report now prints about 0 dB. The level of one voice, in dB relative to 1×:

| Filter, band | 2× | 4× | 8× | 16× |
|---|---:|---:|---:|---:|
| open, 100–2,000 Hz | −3.0 | −6.0 | −9.5 | −12.9 |
| open, 2–15 kHz | −3.0 | −6.0 | −9.5 | −12.9 |
| Drive 8, 100–2,000 Hz | −3.2 | −6.1 | −9.0 | −12.2 |
| Drive 8, 2–15 kHz | −2.5 | −5.3 | −8.2 | −11.4 |

Four ways to make the noise, through LP24 at 2 kHz, in dB relative to 1×. The last column has no filter.

| Noise | Drive 1, 4× | Drive 1, 16× | Drive 8, 4× | Drive 8, 16× | 10–20 kHz, 16× |
|---|---:|---:|---:|---:|---:|
| drawn at N× (before stage 2) | −6.1 | −12.1 | −6.1 | −12.1 | −12.1 |
| the same, times √N | −2.7 | −7.1 | −5.8 | −11.7 | 0.0 |
| **drawn at the host's rate, each value held N samples** | 0.0 | 0.0 | 0.0 | 0.0 | −1.5 |
| drawn at the host's rate, upsampled | −0.4 | −0.4 | −0.6 | −0.6 | 0.0 |

Louder noise is no cure, because it saturates the filter. Holding keeps the level exactly and costs nothing, for a slightly softer top octave.

### CPU and memory

[The benchmark](../../tests/dsp/benchmarks/oversampling_options_benchmark.cpp), stereo blocks of 512 at 48 kHz, % of one core, the median of three runs. Memory is what `prepare()` allocates.

| | 1× | 2× | 4× | 8× | 16× |
|---|---:|---:|---:|---:|---:|
| 16 voices, every effect off | 10.1 | 18.8 | 33.1 | 62.4 | 123.1 |
| the effects, all at N× | 2.2 | 4.4 | 9.1 | 19.4 | 39.5 |
| the effects, the first three at N× | | 3.7 | 6.9 | 13.2 | 25.5 |
| the effects, all at the host's rate | | 2.3 | 2.5 | 3.0 | 3.8 |
| memory, all at N×, MiB | 2.5 | 4.9 | 9.9 | 19.7 | 39.4 |

The last three rows of effects include the idle engine and the decimator. Filters alone at 2× would cost about what the whole voice at 2× does: a filter takes 98 ns a sample at 1× and 202 inside its own oversampler ([filters.md](filters.md)).

## Recommendations

Settled by the measurements or by earlier decisions:

1. **One decimator, after everything that runs at N×**, made of the library's halfbands and the two new ones.
2. **Every event at its host sample times N.** Ramps and times are in seconds already, and the voices' 32-sample grid counts voice samples (table 4). The arpeggiator and the global grid run at N× with the rest.
3. **Main Volume, the meter and the guard at the host's rate**, so they see what the host gets.
4. **No latency reported**, as decided in M1.7 (table 1).
5. **The engine has one factor, taken at `prepare()`**, which allocates for it and silences what sounds, as Sylenth1's re-initialization does. The plugin holds the two settings and picks one each time it is prepared, because the host says then whether it is rendering.
6. **At 1×, the engine is exactly what it is today.**

For the project owner to choose:

7. **What runs at N×: the whole engine.** It is what Sylenth1 does (the reverb improves), and the distortion then improves too. At 2× it costs 2.1% of a core more than the voices alone. The alternatives: the first three effects (no improvement in the reverb), or the voices alone (none in any effect).
8. **The defaults: 2× in real time, 4× for rendering.** Sylenth1's filters run at 2× even at its default setting, so 2× is our match for it. The cost is real: 16 voices go from 10% of a core to 19%. The alternative is 1× in real time, as M1.3 decided before this evidence.
9. **Noise: each value held**, for as many samples as the rate is above 44.1 or 48 kHz. The level is then the same at every factor and host rate. Renders at 44.1 and 48 kHz don't change. Upsampled noise has a flatter top octave, and needs filters in every noise slot.

## The decision

The project owner chose every recommendation on 2026-12-04 (Decisions log):
- **What runs at N× (row 7): the whole engine**, the voices and every effect.
- **The defaults (row 8): 2× in real time, 4× for rendering.** This replaces M1.3's 1×.
- **Noise (row 9): each value is held**, so its level doesn't depend on the rate. Nothing changes at 44.1 and 48 kHz.

Rows 1–6 follow from the measurements and earlier decisions. The prototype's default settings are the decision. EN17–EN19 stay open for what Sylenth1 does.

## As built

Stage 2 (2026-12-04) built the decision in `libs/dsp`. It is bit for bit the prototype at 2×, 4×, 8× and 16× and at host blocks of 1, 37 and 4,096. At 1× the engine is what it was, but for the noise at host rates of 88.2 kHz and above.

### The engine

- **`Synth::setOversampling()`** takes 1, 2, 4, 8 or 16 and applies at the next `prepare()`. The engine itself starts at 1×. The 2× and 4× defaults are the plugin's, which picks one each time it is prepared.
- **Everything before the decimator is prepared at N×.** Event offsets are multiplied by N as they are read, so the host still gives them in its own samples.
- **[`Decimator`](../../libs/dsp/include/anoesis/dsp/resampling/decimator.hpp)** halves the rate once to four times. It is one channel, so the engine has two.
- **`isAtRest()`** now waits for the decimators too, so silence is still exact.

### The noise

[`HeldNoise`](../../libs/dsp/include/anoesis/dsp/generators/held_noise.hpp) replaces `WhiteNoise` in the oscillator slots. It holds each value for the largest power of two of samples that keeps new values at 44.1 kHz or above: 2 samples at 96 kHz, 4 at 192 kHz. Below 88.2 kHz it gives `WhiteNoise`'s values to the bit. Below 1 kHz, the level is within 0.004 dB at every factor and rate.

### CPU and memory as built

Stage 1's setup, µs a block of 512 at 48 kHz (a block lasts 10,667 µs), the median of three runs.

| | 1× | 2× | 4× | 8× | 16× |
|---|---:|---:|---:|---:|---:|
| 16 voices, prototype | 1,034 | 1,923 | 3,408 | 6,478 | 12,790 |
| 16 voices, library | 1,040 | 1,984 | 3,382 | 6,506 | 12,789 |
| every effect on, prototype | 224 | 455 | 952 | 2,018 | 4,102 |
| every effect on, library | 225 | 451 | 946 | 1,997 | 4,088 |

- 16 voices take 19% of a core at 2×, the default in real time, and 120% at 16×, which is for rendering only.
- A noise slot costs 1.96 ns a sample at 48 kHz (before: 2.16) and 1.20 at 192 kHz.
- `prepare()` allocates what stage 1's table says, 2.5 MiB at 1× to 39.4 MiB at 16×.

### The tests

- [`synth_oversampling_test.cpp`](../../tests/dsp/engine/synth_oversampling_test.cpp): the prototype's busy scripts to the bit, with no allocation, nothing dropped and the guard at 0; the factor taken at `prepare()`; exact rest; the meter; the noise's level.
- [`decimator_test.cpp`](../../tests/dsp/resampling/decimator_test.cpp): the passband and the rejection, any block size, exact rest.
- [`held_noise_test.cpp`](../../tests/dsp/generators/held_noise_test.cpp): the hold at each rate, and a skip in the middle of one.

**Red against a stub:** 8 cases failed before the engine was built.

**21 deliberate breaks.** The tests caught 14 at first. Six got through, and each now has a test: preparing again while a note rings, the meter's fall, a removed route's crossfade at N×, the decimator's flush grid after `reset()`, and the noise's `reset()` and `setSeed()` in the middle of a hold. The last one changes nothing, because the guard doesn't use the sample rate.

## What this pushes on

- **M1.9 and M1.12:** the two settings, global or per preset. Sylenth1's are global. The developer said in 2019 that they might become per instance.
- **Task 6:** golden renders fix the factor along with the sample rate.
- **Task 7 and Phase 3:** the default factor decides what a voice costs.

## Trade-offs and alternatives considered

- **Oversampling inside each filter, as Sylenth1 does,** costs what the whole voice at 2× costs, and adds two resamplers to every voice. It would keep a 1× setting like Sylenth1's.
- **A linear-phase decimator** would delay all frequencies equally, by tens of samples at every factor.
- **Switching factors without a re-prepare** needs both engines allocated, and nothing sends that switch mid-note.

## References

- PLAN.md, M1.8 task 5. The inventory's [F10](../reference/sylenth1-features.md) and EN17–EN19.
- The developer's posts on KVR, linked above.
- [oversampling.md](oversampling.md): the halfbands.
