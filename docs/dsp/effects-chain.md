# The master effects chain: seven effects in series, their latency, silence and the host's blocks

The last task of the master effects (M1.7 task 8). Sylenth1's seven effects are "stacked in series. The first effect applied is distortion, followed by the phaser, chorus, equalizer, reverb, delay and finally the compressor" (manual p. 9), and each has a checkbox: "If an effect is turned off, it will stop processing and free up CPU time" (p. 20). Tasks 1–7 built the seven as separate library processors. This task puts them in one chain and settles what the chain itself adds:
- how the chain holds its effects: typed members, or type-erased slots;
- whether the three oversampled effects share an oversampled domain, and what their latency is;
- whether the plugin tells the host about that latency, and what a switch does to it;
- whether the chain skips an effect over silence;
- the levels between the stages, and when the chain comes to rest;
- a flaw stage 1 found in four of the effects: they flush their states once per host block, so after a long silence their output depends, below FLT_MIN, on where the host's blocks fall.

It covers the theory first, then what is known about Sylenth1's chain, then the prototype, what it measured, and what stage 1 recommends.

**Stage 1 is done (2026-11-29), and the project owner chose every recommendation on 2026-11-30** ([The decision](#the-decision)). **Stage 2 built it** ([As built](#as-built)): `anoesis::dsp::effects::MasterEffects`, and the flush on a 64-sample grid in the `Oversampler`, the phaser and the EQ.

## Theory

### A chain of block processors

Each effect is a `BlockProcessor` ([processor-lifecycle.md](processor-lifecycle.md)): `prepare()`, `reset()` and an in-place `process(block)`. A chain in series is the simplest composition: each effect processes the block in place, in order, so the block that leaves one is the block the next one sees. Nothing is copied between stages, and the chain needs no buffer of its own.

There are two ways to hold the effects:
- **Typed members:** a fixed list of concrete types (a `std::tuple`), processed with a fold. Every call is resolved at compile time and can be inlined. The order is the type list, so changing it means changing the code.
- **Type-erased slots:** an abstract interface with virtual functions, and an array of pointers in order. Each call goes through a vtable, and the order is data, so it could change at run time (a reorderable chain, as some synths offer). The library allows virtual functions; it forbids only RTTI and exceptions.

At one call per effect per block, either costs nanoseconds against an effect's microseconds. The difference is in what each makes possible, and what each makes easy to get wrong.

### Latency, and what oversampling adds

An oversampled effect runs its input through an upsampler, processes it at the higher rate, and comes back through a downsampler. The library's `Oversampler` uses polyphase IIR halfbands ([oversampling.md](oversampling.md)), which are cheap and flat, but not linear-phase: the round trip delays the signal by **3.18 samples at 2× and 4.30 at 4×** at low frequencies, and by more near the top of the band. Three effects are oversampled (the distortion 4×, the phaser and the chorus 2×), each through its own round trip, so with all three on the chain delays its output by 10.67 samples (0.22 ms at 48 kHz).

A plugin can report a latency to the host (in JUCE, `setLatencySamples()`). The host then plays the plugin's track that much earlier (*plugin delay compensation*), so it lines up with the others. Three points matter here:
- **The report is a whole number of samples**, and the delay isn't: it is fractional, and it rises with frequency. So no report is exact.
- **A report that changes with a switch** needs the host to notice and realign. Hosts re-query the latency at different times: some at once, some only when playback stops, some only when the plugin is reloaded. A realignment during playback is a jump in time.
- **Off is the input to the bit** only if switching an effect off removes its delay. Keeping the latency constant means inserting a delay where an off effect was.

### Sharing an oversampled domain

Two neighbouring oversampled effects could share one round trip: upsample once, run both at the high rate, downsample once. That saves one up/down pair: CPU, and 3.18 samples of latency. But the effects then can't own their oversamplers. Their switches have to work inside the shared domain, and a domain that turns itself on or off when its first member switches on or its last switches off needs a crossfade of its own. Each effect would also be prepared at the high rate, so anything it receives per host sample (an LFO increment from the tempo, a coefficient update "every host sample") changes meaning.

### Silence, at rest, and skipping

A recursive effect (a feedback loop, a filter, a reverb tank) keeps ringing after its input stops, and decays towards zero. `isAtRest()` is true when every state is exactly zero, so silence in gives exact silence out. It is tempting to skip an effect that is at rest over a silent block: its output would be silence anyway. But an effect has clocks as well as states. The phaser's LFO, the chorus's sine, the reverb's modulation, the knobs' ramps and the delay's crossfades all advance with every sample processed. A skipped block stops them. Whether a block is skipped depends on where the host's blocks fall around the silence, so skipping makes the output depend on the host's blocks unless the effect can advance its clocks over the skipped samples without processing them.

### Flushing, and when it happens

In float, a decaying state passes through the subnormal numbers, below FLT_MIN (1.18·10⁻³⁸), which are slow on some processors ([denormals.md](denormals.md)). Every effect here flushes its decaying states to exactly zero below a threshold. *When* it flushes matters too. A flush applied at every sample, or at fixed absolute sample positions, gives the same result whatever the host's blocks. A flush applied **once per block** zeroes a state at the end of whichever block it falls in, so two renders with different block sizes zero the same state at different samples, and the outputs differ by the zeroed state's tiny contribution.

### Gain staging in float

In floating point nothing clips between stages: a value of 8 is as exact as 0.5. So a chain of float effects needs no headroom management between its stages. What it needs to know is the largest level it can produce, for the meter and the output guard after it (M1.8), and whether anything downstream depends on the level (the compressor).

## Sylenth1: what is known

The inventory's [The chain: what is known](../reference/sylenth1-features.md#the-chain-what-is-known) (CN1–CN6) holds the sources. In short:
- **The order** is fixed and given: "seven sound effects stacked in series. The first effect applied is distortion, followed by the phaser, chorus, equalizer, reverb, delay and finally the compressor" (p. 9). The master effects are "applied at the end of the audio path" (p. 20), and "the Main Volume knob sets the volume of Sylenth1's audio output after the master effects have been applied" (p. 9). No source mentions reordering them.
- **The switch:** "If an effect is turned off, it will stop processing and free up CPU time" (p. 20), and "Switch off any effects that you don't use or need" (p. 30). The manual says nothing about what an effect that is on costs over silence.
- **The oversampling:** the distortion 4×, the phaser and the chorus 2× (p. 6; v1.20's "4 stage chorus/flanger effect with 2x oversampling"). Nothing says whether they share a domain.
- **Latency:** no changelog line from v1.0 to v3.077 mentions latency, delay compensation or PDC (whatsnew.php, oldnews1.php, oldnews2.php, read 2026-11-29). The v3.050 (2019) line "Added oversampling options for realtime playback and render mode" is the engine-wide factor (F10, M1.8).
- **Levels:** "it is in general not a problem when the red LEDs are lighting because the output of Sylenth1 is not clipped" (p. 9).
- **Copy and paste** are per effect (p. 20), M1.10's.

Reading: nothing about the chain is a parity question except the order. Latency, sharing, skipping and the flush are questions about our own implementation, with the demo able to settle the latency (CN1, CN2) and the CPU on silence (CN3).

## The prototype

[chain_candidates.hpp](../../tests/dsp/effects/chain_candidates.hpp) has `Chain`, built on the seven **library** effects (tasks 1–7, as built), and `Front`, the first three on the **effect prototypes**, because sharing a domain needs effects that don't own their oversamplers. [chain_support.hpp](../../tests/dsp/effects/chain_support.hpp) has the probe, the knobs ("moderate": every effect doing something), the renderer that splits the host's blocks at a script's events, and the script.

| Axis | Candidates (the default first) |
|---|---|
| Structure | typed members (a tuple, a fold); an array of virtual slots in order |
| Latency | unreported (the host is told 0); the current sum, rounded (changing with the switches); constant (an off oversampled effect replaced by a delay of its latency in whole samples, 4, 3 and 3, its switch a 10 ms crossfade at the chain between that delay and the effect) |
| Silence | every effect that is on processes every block; an effect at rest skips a block of exact silence |
| Domains (`Front`) | separate round trips (4×, 2×, 2×, as built); the phaser and the chorus sharing one 2×; all three sharing one 4× |

A fresh chain has every effect off (the library's effects default to on).

**Its tests** ([chain_candidates_test.cpp](../../tests/dsp/effects/chain_candidates_test.cpp)):
- a fresh chain is every effect off, and the input to the bit (constant latency: the input 10 samples late, to the bit);
- the chain is the library's seven in Sylenth1's order, to the bit, and differs with the reverb and the delay swapped;
- typed and slots render the same, to the bit, through the script;
- the output doesn't depend on the host's blocks (1/37/4096, every setting but the skip, every switch toggled with knobs moved during the fades);
- across a long silence, the blocks change the output only below 10⁻³⁶, and only in the four effects that flush once per block (a finding, pinned: table 6; since stage 2, a regression test that every effect is exact);
- skipping an effect at rest makes the output depend on the host's blocks (a finding, pinned: table 7);
- the latency: the measured phase delay at 100 Hz is `latencySamples()` within 0.01 samples, what each candidate reports, and constant within 0.67 of 10 samples whatever is on;
- silence gives exact silence; at rest within 8 s after a signal (short tails); no allocation through the script; the lifecycle contract;
- the shared domains: off is the input to the bit, the output doesn't depend on the host's blocks, the latencies, and separate is the three prototypes one after another.

**A flaw the tests found in a candidate.** The constant-latency switch first let the effect process its whole block and then cut it off at the fade's end, at the chain. The effect's own knobs' ramps then ran on past the fade to the block's end, so a ramp moved during the fade resumed from a block-dependent point when switched on again: blocks of 37 and 4096 differed by up to 0.14 (−16.9 dBFS), from sample 6005, just after the distortion came back on. This is the chorus's "ramps ran on past the fade" again ([effects.md](../how-to/effects.md#pitfalls-to-avoid)), one level up. The fix: a switch outside an effect must end the effect's block at the fade's last sample above 0.

## What they measured

[chain_report.cpp](../../tests/dsp/effects/chain_report.cpp) prints these tables (3 s in relwithdebinfo):

```sh
cmake --build --preset relwithdebinfo --target anoesis_dsp_tests
build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[chain-report]"
```

### 1. Latency

The oversampled effects at Dry/Wet 0, so each is its round trip and the chain is linear. Samples at 48 kHz: `latencySamples()`, the phase delay at 100 Hz, and the group delay across the band; then the low-frequency latency in ms at three rates.

| On | latencySamples() | phase delay 100 Hz | group 1 kHz | 5 kHz | 10 kHz | 15 kHz | 19 kHz | ms at 44.1 | 48 | 96 kHz |
|---|---|---|---|---|---|---|---|---|---|---|
| none | 0.00 | 0.00 | 0.00 | -0.00 | 0.00 | -0.00 | 0.00 | 0.000 | 0.000 | 0.000 |
| distortion | 4.30 | 4.30 | 4.31 | 4.51 | 5.22 | 6.98 | 10.68 | 0.098 | 0.090 | 0.045 |
| phaser | 3.18 | 3.18 | 3.19 | 3.37 | 4.05 | 5.73 | 9.34 | 0.072 | 0.066 | 0.033 |
| chorus | 3.18 | 3.18 | 3.19 | 3.37 | 4.05 | 5.73 | 9.34 | 0.072 | 0.066 | 0.033 |
| phaser + chorus | 6.37 | 6.37 | 6.38 | 6.74 | 8.09 | 11.46 | 18.69 | 0.144 | 0.133 | 0.066 |
| all three | 10.67 | 10.67 | 10.69 | 11.25 | 13.32 | 18.44 | 29.36 | 0.242 | 0.222 | 0.111 |

- **With all three on, the chain is 10.67 samples late at low frequencies**: 0.22 ms at 48 kHz, 0.24 ms at 44.1. The round trips' latencies add, and `latencySamples()` is exact against the measured phase delay.
- **The delay rises with frequency**: 13.3 samples at 10 kHz, 29.4 at 19 kHz with all three. So no whole-sample report lines the chain up at every frequency. The phase is non-linear only in the top octave ([oversampling.md](oversampling.md)), and inside each effect the dry and the wet share it.
- In samples the latency is the same at every rate: the halfbands are fixed designs. In time it halves at 96 kHz.

### 2. The domains

The first three on (the prototypes at their decided settings but for their factor). A linear setting (the distortion at Dry/Wet 0, the phaser's LFO Gain 0, the chorus's Depth 0, both at Dry/Wet 50%) compared with separate; and Overdrive at Amount 5 on a −6 dBFS 1.5 kHz sine, everything but the harmonics re them.

| Domains | latency | max magnitude difference 20 Hz–20 kHz, dB | group delay difference at 10 kHz, samples | at 18 kHz | non-harmonic re harmonics, dB |
|---|---|---|---|---|---|
| separate (as built) | 10.67 | 0.0e+00 | 0.00 | 0.00 | -136.9 |
| phaser + chorus share 2x | 7.49 | 4.3e-05 | -4.05 | -8.04 | -137.1 |
| all three share 4x | 4.30 | 2.6e-01 | -8.12 | -16.11 | -134.6 |

- **Sharing 2× between the phaser and the chorus changes the sound by nothing audible**: 4.3·10⁻⁵ dB of magnitude, the middle round trip's group delay removed, and 3.18 samples of latency saved.
- **Sharing 4× among all three changes the decided phaser and chorus**: 0.26 dB, because they then run at 4× instead of the 2× their stage-1 measurements decided (the phaser's highest stage and the chorus's interpolation move with the rate). It saves 6.37 samples.
- **The aliasing is the same either way** (−134.6 to −137.1 dB): the distortion's harmonics above 20 kHz are removed by its own downsampler in separate, and by the shared one at the end otherwise.
- The CPU is below (the domains cost more, not less, as prototyped).

### 3. What is reported, and what a switch does

Each latency candidate's report (samples) against the chain's delay measured at 1 kHz (48 kHz; the oversampled effects at Dry/Wet 0):

| Latency | On | reported | measured at 1 kHz | error |
|---|---|---|---|---|
| unreported | none | 0 | 0.00 | -0.00 |
| unreported | distortion | 0 | 4.31 | -4.31 |
| unreported | phaser + chorus | 0 | 6.37 | -6.37 |
| unreported | all three | 0 | 10.68 | -10.68 |
| current | none | 0 | 0.00 | -0.00 |
| current | distortion | 4 | 4.31 | -0.31 |
| current | phaser + chorus | 6 | 6.37 | -0.37 |
| current | all three | 11 | 10.68 | 0.32 |
| constant | none | 10 | 10.00 | -0.00 |
| constant | distortion | 10 | 10.31 | -0.31 |
| constant | phaser + chorus | 10 | 10.37 | -0.37 |
| constant | all three | 10 | 10.68 | -0.68 |

Every effect off, the input to the bit: unreported **yes**, current **yes**, constant **no** (it is the input 10 samples late).

The distortion switched on at Dry/Wet 0 during a −6 dBFS sine: the level 5 ms in (the middle of the 10 ms crossfade) re the steady level, dB, over the 96 samples around it:

| Latency | 1 kHz | 5.58 kHz | 10 kHz | 15 kHz | 19 kHz |
|---|---|---|---|---|---|
| unreported (and current) | -0.32 | -30.26 | -0.08 | -12.39 | -4.17 |
| constant | -0.00 | -0.09 | -0.67 | -5.73 | -4.51 |

- **Unreported, the host is out by up to 10.68 samples (0.22 ms)**, but only while effects that oversample are on. Off is the input to the bit, and no host interaction is needed.
- **Current is within 0.37 samples at 1 kHz**, but its report changes whenever one of the three is switched. A host that realigns during playback jumps the track by up to 11 samples. One that realigns later is wrong until then.
- **Constant is within 0.68 samples, and never changes**, but it breaks M1.7's first invariant: with every effect off the engine is no longer what it would be without the effects, but that 10 samples late. It costs 2.6 µs a block with every effect off (below).
- **A switch's crossfade combs.** For 10 ms it mixes the undelayed dry with the 4.3-sample-late round trip, so the middle of the fade has a notch at 48000/(2 × 4.3) = 5.58 kHz (−30.3 dB) and a partial one at 15 kHz (−12.4). That is a passing comb inside a 10 ms fade, already part of the switch clicks the effects measured (−47 dB for the distortion, [distortion.md](distortion.md)). The constant candidate's whole-sample dry takes the notch at 5.58 kHz to −0.09 dB, but leaves −5.7 dB at 15 kHz, where the group delay (7.0 samples, table 1) is far from the 4-sample delay.

### 4. Levels through the chain

A 110 Hz saw at −3.4 dBFS (the init patch's peak, inventory O5) for 2 s, then 2 s of silence. The peak and the RMS (dBFS) after each stage, with every effect on. "Moderate" is the tests' knobs. "Hot" is each effect at its loudest by its own stage-1 tables (Amount 10 and Dry/Wet 100%; the phaser's and the chorus's Feedback 100%, the chorus at 3 ms; Bass and Treble +15 dB; Size 10; the delay's Feedback 100%; the compressor at −10 dB, 100:1).

| After | moderate: peak | RMS | hot: peak | RMS |
|---|---|---|---|---|
| the input | -3.4 | -11.2 | -3.4 | -11.2 |
| distortion | 1.6 | -6.0 | 2.7 | -3.1 |
| phaser | 3.2 | -9.2 | 12.2 | -3.9 |
| chorus | 3.7 | -11.1 | 15.0 | -4.8 |
| EQ | 1.6 | -13.2 | 8.0 | -10.8 |
| reverb | 0.1 | -12.6 | 7.6 | -7.4 |
| delay | 0.4 | -13.8 | 9.2 | -4.3 |
| compressor | -8.0 | -19.7 | -3.0 | -15.0 |

- **The chain's stages pass +15.0 dBFS peaks** at their hottest: the phaser's and the chorus's feedback peaks (+14.8 and +20 dB in their own tables) on top of the distortion's drive. In float that is exact, and the EQ's peak normalization and the compressor bring it back down.
- **Without the compressor, the output reaches +9.2 dBFS**, and nothing clips it ("the output of Sylenth1 is not clipped", p. 9). The meter and the output guard (M1.8) must read levels well above 0 dBFS. No stage needs headroom control.
- Each stage sees the level its predecessors left. The compressor's threshold is relative to what arrives, which is the manual's intent: it can "limit loud or peaky sounds like a high resonance peak" (p. 28).

### 5. At rest

Seconds from the end of a 1 s signal until `isAtRest()` (512-sample blocks, 48 kHz): each effect alone and the whole chain, with the moderate knobs and with long tails (every feedback at its top, Size 10, the chorus at 40 ms).

| On | moderate | long tails |
|---|---|---|
| distortion | 0.0 | 0.0 |
| phaser | 0.4 | 1.4 |
| chorus | 0.8 | 35.0 |
| EQ | 0.1 | 0.1 |
| reverb | 5.0 | 28.4 |
| delay | 7.5 | 40.9 |
| compressor | 1.1 | 1.1 |
| the chain | 8.9 | 42.2 |

- **The chain comes to rest about when its slowest effect does**: 42.2 s with long tails against the delay's 40.9, not the sum of the tails. Each effect's tail falls below the next one's flush threshold long before it reaches exact zero itself.
- An engine that skips the chain once it is at rest (M1.8's question) waits up to 42 s after the last note with long tails, and 9 s with moderate ones.

### 6. The flush across blocks

The probe with 0.625 s of silence in its middle, each effect alone with the moderate knobs, rendered in host blocks of 37 and of 1 against 4096: the largest difference, and the first sample that differs.

| On | max difference, 37 | 1 | first differing sample (37) | where it flushes |
|---|---|---|---|---|
| distortion | 1.3e-38 | 2.7e-38 | 10397 | the Oversampler, once a block |
| phaser | 4.1e-38 | 4.4e-37 | 35484 | the Oversampler and its stages, once a block |
| chorus | 1.9e-37 | 1.9e-37 | 28568 | the Oversampler, once a block |
| EQ | 5.1e-39 | 5.7e-39 | 14393 | its shelves, once a block |
| reverb | 0.0e+00 | 0.0e+00 | - | every write and state |
| delay | 0.0e+00 | 0.0e+00 | - | every write and state |
| compressor | 0.0e+00 | 0.0e+00 | - | every sample |

- **A finding about tasks 1–4.** The library's `Oversampler` flushes its halfbands' states once per block, to keep the compare out of their serial recursion ([halfband.hpp](../../libs/dsp/include/anoesis/dsp/resampling/halfband.hpp); +50% on the round trip if per sample, measured). The EQ's shelves and the phaser's own stages do the same (stage 1 named only the `Oversampler` for the phaser; stage 2 found its stages too). So in a decay to silence a state is zeroed at the end of whichever block it falls in, and the distortion, the phaser, the chorus and the EQ give outputs that depend on the host's blocks: by at most 4.4·10⁻³⁷ (−727 dBFS), first in the silence.
- **It is inaudible by 600 dB, but it breaks the invariant** that the output doesn't depend on the host's block size, to the bit. Each effect's stage-2 test at blocks 1/37/4096 passed, because no script decayed into the subnormals. Golden renders compared to the bit (M1.8) would see it whenever a render's block size changes.
- The reverb, the delay and the compressor flush every write and state at every sample, and are exact.

### 7. Skipping at rest

The phaser alone (Feedback 0, its LFO at 0.7 Hz), the probe of table 6: the largest difference between host blocks of 37 and 4096, and the samples skipped.

| Silence | max difference | skipped at 37 | at 4096 |
|---|---|---|---|
| process | 1.5e-38 | 0 | 0 |
| skip at rest | 1.9e-01 | 8547 | 4096 |

- **Skipping makes the output depend on the host's blocks by 0.19 (−14 dB)**: at blocks of 37 the phaser skipped 8,547 samples of the silence, at 4096 only one block, so its LFO stood still for different times and came back at a different phase. The same holds for every effect with a clock or a ramp: the chorus's sine, the reverb's modulation, the delay's crossfades, any knob still moving.
- A skip that keeps the output exact needs each effect to advance its clocks over the skipped samples in closed form (`skip(n)`), and to skip only when that advance is all that processing would have done. That is a Phase 3 optimisation, measured below at 2% of a core.

## CPU

A stereo 512-sample block at 48 kHz, a 110 Hz saw at −3.4 dBFS, the moderate knobs. Measured with `tools/bench.sh "[chain]"` in relwithdebinfo on the M1 Ultra, the median of three runs ([baselines.md](../performance/baselines.md)). "% of a core" is the block's time over its 10.67 ms. Every row includes refilling the buffer (the floor).

| Benchmark | µs | % of a core |
|---|---:|---:|
| the floor (refilling the buffer) | 0.05 | 0.000 |
| every effect off: typed / slots | 0.08 / 0.10 | 0.001 |
| every effect off, constant latency | 2.6 | 0.025 |
| **every effect on: typed** | **226.6** | **2.124** |
| every effect on: slots | 224.1 | 2.101 |
| every effect on, constant latency | 228.6 | 2.143 |
| the distortion / phaser / chorus alone | 42.3 / 72.6 / 37.0 | 0.397 / 0.680 / 0.347 |
| the EQ / reverb / delay / compressor alone | 8.3 / 49.3 / 12.8 / 6.2 | 0.078 / 0.462 / 0.120 / 0.058 |
| every effect on, silence at rest: processed | 222.3 | 2.084 |
| every effect on, silence at rest: skipped | 2.5 | 0.024 |
| the first three (prototypes): separate | 190.9 | 1.790 |
| the first three: the phaser and the chorus sharing 2× | 202.2 | 1.896 |
| the first three: all three sharing 4× | 334.5 | 3.136 |
| one round trip at 2× / 4× | 17.0 / 28.0 | 0.159 / 0.262 |

- **The chain adds nothing measurable.** Every effect on costs 226.6 µs, and the seven alone sum to 228.5. With every effect off it costs 24 ns a block over the floor (typed), 51 ns in slots. "Off frees the CPU" holds.
- **Typed and slots cost the same with the effects on** (226.6 against 224.1, within the runs' spread). The virtual calls are 7 a block.
- **Every effect on costs 2.12% of a core, and as much over silence** (2.08%): an effect that is on processes its silence. Skipping would save 2.06% of a core on silence, but not correctly (table 7).
- **A shared domain saves at most one round trip: 17.0 µs (0.16% of a core) at 2×.** As prototyped it costs 11.3 µs more instead, because the phaser and the chorus then do every host-sample update at every oversampled sample. All three at 4× costs 75% more: two effects at twice the rate cost more than two round trips save.
- **Constant latency costs 2.6 µs a block with every effect off**: the three delays, which run whatever is on.

## Recommendations

*Stage 1's recommendations. Where only the demo can settle a question, the recommendation is the working hypothesis, and the measurement is what makes it the safer default.*

| # | Question | Recommendation | Why | Alternatives | Settled by |
|---|---|---|---|---|---|
| 1 | **The order** | **Sylenth1's, fixed**: distortion, phaser, chorus, EQ, reverb, delay, compressor. | The manual (p. 9). The chain is the library's seven in this order to the bit (its test), and differs with any two swapped. | A reorderable chain (Phase 2). | — |
| 2 | **The structure** | **Typed members**: a variadic `BasicEffectsChain<Effects...>` over a concept every effect meets (prepare, reset, process, the switch, `latencySamples()`, `isAtRest()`), processed with a fold, and `using MasterEffects = BasicEffectsChain<Distortion, Phaser, Chorus, Equalizer, Reverb, Delay, Compressor>`. Phase 2 adds an effect by adding a type. | Zero overhead and every type known (24 ns a block off; on, the same as slots). The engine reaches each effect by type with no cast. The order is the type list, as Sylenth1's is fixed. | Virtual slots: 51 ns a block off, the same on, and the order as data. The way to a reorderable chain, if Phase 2 wants one. | — |
| 3 | **The oversampled domains** | **Separate, as built**: each effect its own round trip. | Sharing 2× saves at most 17.0 µs (0.16% of a core) and 3.18 samples (0.066 ms), and changes the sound by nothing audible (table 2). But the phaser and the chorus would no longer own their oversamplers: their switches, their per-host-sample updates and the phaser's tempo increment would all change meaning, and as prototyped it costs 11.3 µs more. Each effect stays usable on its own, as R1's Rack modules need. All three at 4× changes the decided phaser and chorus (0.26 dB) and costs 75% more. | The phaser and the chorus sharing 2×, built into both effects (an "inner" mode). All three at 4×. | CN4 |
| 4 | **The latency** | **Unreported**: the plugin tells the host 0. The chain's `latencySamples()` gives the current sum for information. **A choice for the owner.** | Off stays the input to the bit (M1.7's first invariant), and no host has to realign mid-playback. The delay is at most 10.68 samples (0.22 ms at 48 kHz, the time sound takes to travel 7.6 cm), and only while the oversampled effects are on. It is frequency-dependent (13.3 samples at 10 kHz, 29.4 at 19 kHz, table 1), so no whole-sample report is exact anyway. No Sylenth1 changelog line mentions latency. | Current: within 0.37 samples, but its report changes with every switch of three effects, and hosts realign at different times (table 3). Constant: within 0.68, never changing, but every effect off is the input 10 samples late, and the three delays cost 2.6 µs a block. | CN1, CN2 |
| 5 | **Silence** | **Every effect that is on processes every block**; no skip in the chain. A correct skip (each effect advancing its clocks in closed form) goes to Phase 3. **A choice for the owner.** | A skip makes the output depend on the host's blocks by 0.19 (table 7). The manual promises that *off* frees the CPU, not *on and silent*. | Skip at rest: 2.06% of a core saved on silence (222.3 → 2.5 µs a block), at the cost of block-dependent output. | CN3 |
| 6 | **The flush across blocks** (tasks 1–4, found here) | **Flush on a grid of absolute samples**: the `Oversampler`'s halfbands and the EQ's shelves flushed every 64 host samples counted from `reset()`, not at the end of each block. Fixed in the library and in the prototypes that use them, so the tasks' bit-for-bit tests still hold; each effect's stage-2 test gains a long silence at blocks 1/37/4096. **A choice for the owner.** | It makes the output independent of the host's blocks to the bit again (table 6). The cost is a counter per host sample, against the per-sample flush's measured +50% on the round trip. | Flush every sample (+50% on the round trip). Accept it, and write the invariant as "to the bit above 10⁻³⁶". | — |
| 7 | **Gain staging** | **None between the stages**: float carries the levels, and nothing clips anywhere in the chain. | The hottest stages pass +15.0 dBFS and the output reaches +9.2 without the compressor (table 4). Sylenth1's output "is not clipped" (p. 9). | A soft clip or a limiter between stages, or at the end (a Phase 2 option). | CN5 |
| 8 | **The switches** | **Each effect's own**, at the parameter's sample, as built: the engine splits its block there (M1.8) and calls the effect's `setEnabled()`. The chain holds no switch of its own. | Every effect's 10 ms crossfade is already measured and click-free. A switch at the chain has to end the effect's block at the fade's end, or the effect's ramps run on (the flaw the prototype found). | A switch at the chain (needed only by constant latency). | — |
| 9 | **At rest** | **`isAtRest()` is every effect's.** Whether the engine skips the chain at rest is M1.8's. | The chain comes to rest with its slowest effect: 8.9 s moderate, 42.2 s with long tails (table 5). | — | — |
| 10 | **A fresh chain** | **Every effect off.** The init patch's switches are M1.10's. | A new chain is the input to the bit, as the engine with no effects is. The library's effects each default to on, which suits each on its own (a Rack module). | Each effect's own default (on). | CN6 |
| 11 | **The files** | `effects/effects_chain.hpp`: the concept, `BasicEffectsChain<Effects...>` and `MasterEffects`, header-only. | The pattern of the other effects (a template over an interface, the decided one an alias). | — | — |

### What the library needs (stage 2)

- **`effects/effects_chain.hpp`**, header-only:
  - a concept every effect meets (prepare, reset, process, `setEnabled()`, `setEnabledImmediately()`, `enabled()`, `latencySamples()`, `isAtRest()`), checked with `static_assert` for each of the seven;
  - `BasicEffectsChain<Effects...>`, a `BlockProcessor` that holds the effects in a tuple, switches each off at construction, and processes them in order with a fold; `get<I>()` and `get<T>()`; `latencySamples()` (the sum over the effects that are on) and `isAtRest()` (every effect's);
  - `using MasterEffects = BasicEffectsChain<Distortion, Phaser, Chorus, Equalizer, Reverb, Delay, Compressor>`.
- **The flush on a grid** (if chosen): `Oversampler` and the EQ's shelves flushed every 64 host samples counted from `reset()`. The prototypes that use them change with them.
- **Tests first:**
  - bit for bit the prototype's `Chain` in its default settings (the library's seven in order, typed) at host blocks 1, 37 and 4096, at 44.1, 48 and 96 kHz, through a script of events: every switch toggled, knobs moved during fades, out-of-range values; with no allocation;
  - a fresh chain off and the input to the bit; silence gives silence; at rest; the latency's sum; the lifecycle contract;
  - with the flush on a grid: each of the four effects, and the chain, bit for bit at 1/37/4096 across a long silence;
  - deliberate breaks, each told apart: the delay before the reverb (any swap), constant latency, the skip at rest, an effect left out, the effects' own default (on) at construction. Slots render the same by design (a test pins that), so they are no break.
- **CPU:** the chain beside the prototype's `Chain` in the same runs.

### What this pushes on

- **M1.8 (the engine):** the engine owns one `effects::MasterEffects` instead of seven effects, and reaches each by type to set its knobs and switch (the hand-offs on M1.8 from tasks 1–7 stand). It sets the global destinations (Distortion Amount, Phaser CenterFreq) on the 32-sample grid, splitting its blocks there. The chain's `isAtRest()` comes 9–42 s after the last note (table 5). Every effect on costs 2.1% of a core, over silence too. The meter and the output guard see up to +9.2 dBFS from the chain (+15 dBFS inside it). `latencySamples()` is there, unreported (if chosen).
- **M1.12 (the plugin):** `setLatencySamples(0)` (if chosen), stated in the docs, with the latency each effect adds.
- **M1.10 (presets):** the init patch's seven switches; Copy and Paste per effect.
- **M1.13 (parity):** CN1–CN6.
- **Phase 3:** a correct skip at rest (`skip(n)` per effect, advancing its clocks in closed form): 2.06% of a core on silence. Sharing the phaser's and the chorus's 2× domain: at most 0.16% of a core.
- **Phase 2:** a reorderable chain (virtual slots, recommendation 2's alternative); new effects as types; the filters in series (MusicRadar's gap) is the voice's, not the chain's.
- **R1:** each effect stays its own module, with its own oversampling.

## The decision

Chosen by the project owner on 2026-11-30: every recommendation and the hand-offs (Decisions log). The three choices put to the owner went to the recommendations: the latency unreported, no skip at rest, and the flush on a grid of absolute samples. The prototype's `Settings{}` is the decision (typed, unreported, every block processed); the flush grid is a change to the library's `Oversampler` and EQ, and so to the prototypes that use them.

- **The order:** Sylenth1's, fixed: distortion, phaser, chorus, EQ, reverb, delay, compressor.
- **The structure:** typed members. `BasicEffectsChain<Effects...>` over a concept every effect meets, processed in order with a fold; `using MasterEffects = BasicEffectsChain<Distortion, Phaser, Chorus, Equalizer, Reverb, Delay, Compressor>`. **A fresh chain has every effect off.**
- **The oversampled domains:** separate, as built: each effect its own round trip.
- **The latency:** unreported (the plugin tells the host 0). The chain's `latencySamples()` gives the current sum of the effects that are on, for information.
- **Silence:** every effect that is on processes every block. A correct skip at rest (each effect advancing its clocks in closed form) goes to Phase 3.
- **The flush:** the `Oversampler`'s halfbands and the EQ's shelves flushed on a grid of 64 host samples counted from `reset()`, not at the end of each block, in the library and in the prototypes that use them; every effect's block-size test gains a long silence.
- **No gain staging between the stages**; nothing clips.
- **The switches:** each effect's own, at the parameter's sample (the engine splits its block there). The chain holds none.
- **At rest:** `isAtRest()` is every effect's.
- **`effects/effects_chain.hpp`**, header-only.
- **The hand-offs** to M1.8, M1.10, M1.12, M1.13, Phase 2, Phase 3 and R1 as listed under [What this pushes on](#what-this-pushes-on).

## As built

Stage 2 (2026-12-03) built the decision in `libs/dsp`, bit for bit the prototype's decided settings (`Settings{}` in [chain_candidates.hpp](../../tests/dsp/effects/chain_candidates.hpp)).

### The chain

[effects_chain.hpp](../../libs/dsp/include/anoesis/dsp/effects/effects_chain.hpp), header-only:
- **`ChainEffect`**, the concept every effect meets: a `BlockProcessor` with `setEnabled()`, `setEnabledImmediately()`, `enabled()`, `latencySamples()` and `isAtRest()`. All seven meet it (`STATIC_REQUIRE` in the tests).
- **`BasicEffectsChain<Effects...>`**: the effects in a `std::tuple`, each switched off at construction, processed in order with a fold. `get<I>()` and `get<E>()` reach each one, by position or by type. `latencySamples()` is the sum over the effects that are on, `isAtRest()` every effect's. Phase 2 adds an effect by adding a type to the list.
- **`MasterEffects`** = `BasicEffectsChain<Distortion, Phaser, Chorus, Equalizer, Reverb, Delay, Compressor>`, Sylenth1's order.

The chain holds no switch, no latency report and no buffer of its own. The engine (M1.8) sets each effect's knobs and switch through `get<E>()`, at the parameter's sample.

### The flush on a grid

`flushGridSamples` (64, in [denormals.hpp](../../libs/dsp/include/anoesis/dsp/core/denormals.hpp)) is the grid on which a structure that doesn't flush every sample flushes its states, counted in host samples from its `reset()` (or its restart when switched on):
- **`Oversampler`** ([oversampler.cpp](../../libs/dsp/src/oversampler.cpp)): `upsample()` and `downsample()` each keep a count, and process each channel in pieces that end at the grid points, flushing the halfbands' states there. The distortion, the phaser and the chorus use it.
- **The phaser's stages and loop highpass** ([phaser.cpp](../../libs/dsp/src/phaser.cpp)) and **the EQ's shelves** ([eq.cpp](../../libs/dsp/src/eq.cpp)): flushed after every 64th host sample since the effect started, inside the sample loop.
- **The prototypes** that use them changed with them: the distortion's, the phaser's and the chorus's through the library's `Oversampler`, and the phaser's and the EQ's own flushes in [phaser_candidates.hpp](../../tests/dsp/effects/phaser_candidates.hpp) and [eq_candidates.hpp](../../tests/dsp/effects/eq_candidates.hpp). So the four effects' bit-for-bit tests against their prototypes still hold.
- **What moved:** only silence. Re-running the four effects' stage-1 reports and comparing every table, the only rows that changed are the silence tables' flushed rows: the phaser's times to zero by at most 55 ms (1,287 → 1,276 ms at Feedback 50%), the EQ's by at most 18 ms, the chorus's by 3 ms in one row, all with fewer subnormal outputs on the way (the flush comes sooner). The write-ups' tables are re-measured, with the old figures noted.
- **Stage 1 missed the phaser's own flush.** Table 6 put the phaser's dependence on the `Oversampler`; with the `Oversampler` fixed, the phaser still differed between blocks of 37 and 4096, from its stages' once-a-block flush. The chain's long-silence test found it, and the table is corrected.

The chain's table 6, re-measured: every effect alone, at blocks of 37 and 1 against 4096, now differs by **0**. Table 7's "process" row is 0, and the skip still differs by 0.18.

### What differs from the prototype and why

Nothing in the output. The chain is the prototype's `Chain` in its decided settings: the same effects, called in the same order, with nothing between them. Where the prototype's `latencySamples()` sums the first three, the library's sums all seven, of which only those three are ever non-zero.

### The tests

[effects_chain_test.cpp](../../tests/dsp/effects/effects_chain_test.cpp), with the prototype's accessors on the library's chain (`Library`), so one script and one set of knobs drive both:
- the prototype's `Settings{}` is the decision (typed, unreported, every block processed);
- every effect meets `ChainEffect`, the chain is a `BlockProcessor` of seven, and `get<I>()` is `get<E>()` in Sylenth1's order;
- a fresh chain is every effect off, at rest, with no latency, and the input to the bit; and each effect switched on alone changes it;
- **bit for bit the prototype's decided settings at host blocks 1, 37 and 4096, at 44.1, 48 and 96 kHz**, over three knob sets (moderate, every knob at or past its top, every knob at or past its bottom), through the script: every switch toggled, knobs moved during a fade, the phaser switched back on during its own fade-out;
- **every effect alone, and the chain, exact across a long silence at blocks of 1, 37, 64 and 4096** (the flush on the grid), each effect heard;
- **the undecided candidates told apart**, after the decided setting is required to match on the same input: constant latency; the skip at rest (on a long silence); the delay before the reverb; the compressor left out; and the effects' own default (on) at construction. Slots render the same by design, and a test pins that;
- silence gives exact silence; at rest after a signal, and not before the delay's lines empty; the latency, the sum of the oversampled effects that are on; no allocation through the script; the lifecycle contract.

[oversampler_test.cpp](../../tests/dsp/resampling/oversampler_test.cpp) gains "a decay to silence is the same at any block size" (blocks of 1, 37, 64, 100 and 256, at 2× and 4×, the upsampled view and the output). With the old once-a-block flush it fails 6 of its 16 assertions.

**Red first, and against an inert `process()`.** The tests were written against the intended interface; the long-silence test failed (11 of its assertions) until the flush was on the grid, and then failed on the phaser alone, which is how its stages' flush was found. Against a `process()` that returns at once, 3 of the 7 cases failed at first: "a fresh chain is the input" and "exact across a long silence" passed because a pass-through has both properties. They were strengthened (each effect switched on must change the output; each long-silence render must differ from the input), and then 5 of 7 failed. The 2 that pass pin what a stub has: the decided settings, and the concept.

The stage-1 tests changed with the decision: "across a long silence, the blocks don't change the output" now requires every effect exact, where it pinned the flaw.

### CPU (stage 2)

`tools/bench.sh "[chain]"`, three runs, each row's median; the stage-1 block (a stereo 512-sample block at 48 kHz, a 110 Hz saw at −3.4 dBFS, the moderate knobs).

| Benchmark | µs | % of a core |
|---|---:|---:|
| the prototype, decided, every effect on | 225.3 | 2.112 |
| **the library, every effect on** | **228.2** | **2.140** |
| the prototype, decided, every effect off | 0.08 | 0.001 |
| the library, every effect off | 0.09 | 0.001 |
| one round trip at 2× / 4× (the grid flush) | 17.8 / 27.8 | 0.167 / 0.261 |

- **The library is the prototype**, within the runs' spread (225.8–230.1 against 225.3–229.8 µs): the same calls, in the same order.
- **The grid flush costs at most 0.8 µs a round trip** (2×: 17.8 against stage 1's 17.0; 4×: 27.8 against 28.0), within noise. Each effect alone is within 3% of stage 1.

## References

- Sylenth1 manual v2.5 (2015), pp. 6, 8–9, 20, 30.
- LennarDigital, [What's new](https://lennardigital.com/sylenth1/whatsnew.php), [oldnews1](https://www.lennardigital.com/home/oldnews1.php), [oldnews2](https://www.lennardigital.com/home/oldnews2.php) (read 2026-11-29).
- Steinberg, VST 3 SDK: `IAudioProcessor::getLatencySamples()` and `IComponentHandler::restartComponent(kLatencyChanged)`, how a plugin reports a latency and a change of it.
- Apple, Audio Unit `kAudioUnitProperty_Latency`.
- [oversampling.md](oversampling.md), [denormals.md](denormals.md), [processor-lifecycle.md](processor-lifecycle.md), and the seven effects' write-ups.
