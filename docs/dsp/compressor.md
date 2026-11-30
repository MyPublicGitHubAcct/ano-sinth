# The compressor: detectors, gain computers and ballistics; linking, lookahead and make-up

The seventh and last master effect (M1.7 task 7). Sylenth1's compressor is a "Stereo compressor with attack, release, threshold and ratio settings, which can be used to increase punch, drive, warmth and analog feel of your sounds" (manual p. 6). It has four knobs, Ratio (1:1 to 100:1), Threshold (−30 to 0 dB), Attack (0.1–300 ms) and Release (1–500 ms), and an on/off checkbox (p. 28; the preset template).

This page covers:
- what a compressor computes: the static curve (threshold, ratio, knee, make-up) and the gain reduction in dB;
- level detection: the peak, the RMS, and what a sampled peak misses;
- ballistics: attack and release as one-pole smoothing, where the smoothing sits (on the level in the linear domain, or on the gain reduction in dB), branching against decoupled, and what an attack time means;
- what a moving gain does to the sound: distortion at a fast release, sidebands and aliasing;
- stereo linking, lookahead, and a limiter's overshoot;
- a gain reduction that decays in float, and where flushing it changes nothing;
- what is known about Sylenth1's compressor;
- what stage 1 prototyped and measured, and what it recommends.

**Stage 1 is done (2026-11-29), and the project owner chose every recommendation the same day** ([The decision](#the-decision)). **Stage 2 built it** ([As built](#as-built)): `anoesis::dsp::effects::Compressor`, its detector behind the `CompressorDetector` interface.

## Theory

### The static curve

A compressor is a gain that depends on the level of its input. Its **static curve** says what the gain is for a steady level. In dB, with the input level L, the threshold T and the ratio R:
- below the threshold the output is the input: L_out = L;
- above it the output rises 1 dB for every R dB the input rises: L_out = T + (L − T)/R.

The **gain reduction** is the difference: G = (1 − 1/R)·(L − T) dB above T, 0 below. So 1 − 1/R, the *slope*, is how many dB are taken off for each dB over the threshold: 0 at 1:1 (no compression), 0.75 at 4:1, 0.99 at 100:1. As R grows the output stops rising at T: a **limiter**.

A **hard knee** bends the curve at T. A **soft knee** of width W bends it gradually over T ± W/2, with the quadratic G = (1 − 1/R)·(L − T + W/2)²/(2W) inside the knee. It meets both lines with matching slopes, and at L = T it already takes (1 − 1/R)·W/8 dB off (Giannoulis, Massberg and Reiss 2012).

**Make-up gain** adds a fixed gain after the reduction, to bring the level back up. An automatic make-up adds what the curve takes off a 0 dBFS level, (1 − 1/R)·(−T) dB. Then a 0 dBFS signal stays at 0 dBFS, and everything quieter comes up by as much as that: at T = −30 dB and 100:1, by 29.7 dB.

### Detecting the level

The curve needs "the level". Two classic readings:
- **The peak:** |x| at each sample. It follows the waveform, so a limiter built on it holds the waveform's peaks at the threshold.
- **The RMS:** the square root of a mean square taken over a few milliseconds. It follows loudness more closely than peaks. A sine's RMS is 3 dB under its peak, so an RMS limiter at 100:1 lets a sine's peaks 3 dB past the threshold, and a drum hit's further.

A **sampled peak** misses the peaks between samples. A sine at f, sampled at fs, has its true peak up to π·f/fs radians from the nearest sample, so the largest sample is cos(π·f/fs) of the peak at worst: 0.9 dB low at 7 kHz at 48 kHz, 5.1 dB at 15 kHz. Worse, the miss changes from cycle to cycle as the sine slides past the samples. The detected level, and so the gain, then wobbles at the beat between the sine and the sample grid. That wobble puts tones in the output that are not harmonics of the input (table 4b). At 2× the miss is about a quarter as large.

### Ballistics: attack and release

The gain must not follow the level instantly. Otherwise it would reshape every cycle, which is a waveshaper, not a compressor. So it is smoothed, usually by a one-pole filter y ← α·y + (1 − α)·x with α = e^(−1/(τ·fs)), which reaches 1 − 1/e (63%) of a step in τ seconds and 90% in τ·ln 10 = 2.3τ. A compressor uses two of them, **branching** between them: the **attack**'s while the reduction grows, the **release**'s while it shrinks.

*Where* the smoothing sits changes what the knobs mean (Giannoulis, Massberg and Reiss 2012):
- **On the level, in the linear domain** (the analog way: a rectifier into an RC network, then the gain computer). The follower approaches the new level exponentially *in amplitude*. Seen in dB, through the gain computer, a rise of 30 dB reaches 63% of its dB change long before 63% of its amplitude change, and a fall takes longer. So the measured attack shortens and the release lengthens as the level goes further over the threshold: 10.3 → 3.3 ms and 76 → 221 ms for one setting (table 3).
- **On the gain reduction, in dB** (the log domain: the gain computer on the instantaneous level, its output smoothed). The smoothing is linear in the quantity the ear hears as level, so 63% of any change takes the knob's time, at every level and every ratio (table 3: exactly 10.0 and 98.9 ms in every row).

In the log domain the branching can also be **decoupled**: the release's pole first, held up by the target (a peak hold that decays), then the attack's pole on its output. The corners where attack meets release are rounder, but the release passes through the attack's pole too, so it is slower than the knob (109 against 99 ms, table 3).

What an "attack time" *means* is a convention. Here it is either the time constant τ (63%) or the time to 90%. A knob marked 10 ms gives 10 ms to 63% under the first and 4.4 ms to 63% under the second.

### What a moving gain does to the sound

A gain that changes within a cycle of the waveform modulates it, which is distortion:
- **A fast release follows the waveform.** At a 1 ms release, a 50 Hz sine (a 20 ms period) gets its gain partly restored between peaks, and comes out 31% distorted (table 4). That is the "drive" and "warmth" of a fast compressor, and the pumping of a slow one. Lower notes and faster releases distort more.
- **An RMS detector averages over its window** and distorts less (7.4% in the same case).
- **The products are sidebands** of the input's harmonics, as wide as the gain's own movement. Near Nyquist they fold back (aliasing), and the sampled peak's wobble (above) adds tones of its own.

### Stereo linking

Two channels compressed independently each get their own gain. A loud sound on the left then turns the left down and not the right, and everything centred in the mix moves right: the image shifts (17.9 dB in table 6). **Linking** uses one detector for both channels and one gain:
- on max(|L|, |R|), the louder channel, so a one-sided sound is compressed as hard as if it were in both channels;
- or on the channels' average power, (L² + R²)/2, which reads a one-sided sound 3 dB lower and so compresses it less.

### Lookahead, and a limiter's overshoot

Even at 0.1 ms the attack takes time, and a transient passes while the gain comes down. A drum hit's first millisecond comes out 6 dB over a 100:1 limiter's threshold (table 5). **Lookahead** delays the audio by a few milliseconds but not the detector, so the gain is already down when the transient arrives. The cost is latency: the host must compensate for the delay, and every note plays that much later.

### A gain reduction that decays in float

After the input stops, the gain reduction decays exponentially towards 0 dB and, in float, never reaches it: α·y for the smallest subnormal y rounds back to y. Unflushed, every state sits in subnormals for good (table 10: up to 11.5 million of the 11.5 million samples in 240 s). Flushing it to 0 below a threshold ends that. A useful threshold here: below 2^−22 dB, the gain 10^(−G/20) already rounds to exactly 1.0f, so flushing the reduction there changes no output sample at all (tested).

## Sylenth1: what is known

The evidence is in the inventory, [The compressor: what is known](../reference/sylenth1-features.md#the-compressor-what-is-known), with questions CP1–CP15. In short:

- **The manual** (pp. 6, 9, 18, 20, 28, 32):
  - "Stereo compressor with attack, release, threshold and ratio settings, which can be used to increase punch, drive, warmth and analog feel of your sounds." (p. 6)
  - Last in the chain: "reverb, delay and finally the compressor" (p. 9).
  - "The compressor can be used to limit loud or peaky sounds like a high resonance peak caused by a filter for example. It can also be used to accentuate softer sounds like reverb or delays in between pauses of the notes, or to add extra punch to sounds with a sharp attack for example." (p. 28)
  - "A compressor is basically a variable gain device, where the amount of gain used depends on the level of the input. The gain will be reduced more when the signal level is higher, so that it reduces the dynamic range of the sound." (p. 28)
  - Ratio: "a ratio of 4:1 means that the input level would have to increase by 4 dB to create a 1 dB increase in the output. When the ratio is set to 1:1, no compression is applied. When the ratio is set to 100:1, the compressor works like a limiter."
  - Threshold: "the minimum amplitude level above which the compressor starts working. If the threshold is set to 0dB, it will compress close to nothing, since the input level doesn't exceed 0dB. Setting the threshold to -30dB means everything louder than -30dB will be compressed."
  - Attack: "If set to a small value, the compressor will reduce the gain immediately after the threshold has been exceeded. If set to a higher value, the compressor will only slowly turn down the gain."
  - Release: "the compressor will take some time to increase the gain until it reaches its uncompressed value… A short time will make the gain increment very fast."
  - "The output of Sylenth1 is not clipped" (p. 18). "If an effect is turned off, it will stop processing" (p. 20).
  - Default CCs: Comp Threshold 124, Comp Attack 125, Comp Release 127. Nothing at 126, and no CC for Ratio (p. 32).
- **The template:** `CompThreshold` "−30 → 0", `CompRatio` "1.00:1 → 100.00:1" ("logarithmic"), `CompAttack` "0,1 → 300", `CompRelease` "1 → 500", `XSwCompOnOff`. No make-up, knee, dry/wet or detector field. The converter gives Ratio's display as 189 bins of the host value, under "there is a very exponential curve going on but i did not manage to find out the calculation". **Every entry is 1/(1 − 0.99·v) within 0.8%** (our fit). It prints Attack, Release and Threshold with its generic linear reading.
- **The changelogs:** no line, from v1.0 (2006) to v3.077 (25 Nov 2026), names the compressor.
- **Users:** almost nothing about the compressor itself: "pretty straightforward" (a course, search summary only); credited for the presets' "fat, punchy" sound (search summary only).
- **Nothing** gives the detector, the ballistics, the knee, the link, a make-up, the attack's and release's laws, or what their times mean.

Six readings follow from the sources:
- **The detector is a peak.** "Peaky sounds like a high resonance peak", "the minimum *amplitude* level" and "works like a limiter" all describe a peak reading. An RMS reading would let a resonance peak through by 3 dB or more (tables 2 and 5).
- **The knee is hard.** "The minimum amplitude level above which the compressor starts working", and there is no knee knob.
- **There is no make-up gain.** "A variable gain device… The gain will be reduced", no field for one, and Threshold 0 "will compress close to nothing", which holds with or without one. "Accentuate softer sounds like reverb or delays in between pauses" needs only that the loud parts come down: the echoes then rise against the notes (table 11), and Main Volume brings the whole back up.
- **There is no lookahead.** "Reduce the gain immediately *after* the threshold has been exceeded."
- **Ratio's law is the converter's**: the gain reduction per dB over the threshold is 0.99·v, linear in the knob.
- **It is linked.** It is a "stereo compressor" last in a stereo chain, and an unlinked one moves the image (table 6). This reading is weaker than the others: nothing says so.

## The prototype

[compressor_candidates.hpp](../../tests/dsp/effects/compressor_candidates.hpp) has one stereo processor, `Compressor`, on the library's `LinearSmoother`, `DelayLine` (the lookahead) and `Oversampler` (2×), with every candidate as a setting. It takes the knobs in their own units: Threshold in dB, Ratio as R, Attack and Release in seconds. The knobs' laws (`thresholdDbFor()`, `ratioFor()`, `attackSecondsFor()`, `releaseSecondsFor()`) are M1.9's, measured in table 1.

| Axis | Candidates (the default first) |
|---|---|
| The detector | the peak, \|x\| each sample; the RMS, a 5 ms mean square (a placeholder) |
| The ballistics | **log branching**: the gain computer on the instantaneous level, its reduction (dB) smoothed by the attack's pole while it rises and the release's while it falls; **log decoupled**: the release's pole held up by the target, then the attack's pole; **linear level**: a branching follower on the linear level, then the gain computer |
| The knee | hard; soft, 6 dB wide (a placeholder) |
| Stereo | one detector on max(\|L\|, \|R\|); one on √((L² + R²)/2); each channel its own |
| What a time means | the one-pole's time constant (63%); the time to 90% (τ = t/ln 10) |
| Make-up | none; automatic, (1 − 1/R)·(−T) dB |
| Lookahead | none; 1 ms (the audio delayed, the detector not) |
| Oversampling | 1×; 2× through the library's `Oversampler` |
| The ramps | Threshold (dB) and Ratio (as the slope 1 − 1/R) 10 ms linear at host samples, or 50 ms, or steps; Attack and Release at once |
| The switch | a 10 ms crossfade, the detector starting empty; skip |
| Denormals | the reduction flushed below 2^−22 dB (the gain 1 to the bit), the levels below 2^−30, the mean square below 2^−60; every state below FLT_MIN; never |

The gain computer takes no logarithm below the threshold (or the knee's lower edge): it compares the linear level with the threshold's amplitude, cached while Threshold stands still. The gain is exactly 1 when the reduction and the make-up are 0. So at 1:1, or under the threshold with a hard knee and no make-up, the output is the input to the bit. A fade-out stops the effect at its last sample above 0, its ramps with it (the chorus's finding). Switched on again it starts empty. There is no dry/wet: Sylenth1 has none. **At rest** means every detector state exactly 0, the lookahead lines silent and the oversampler at rest.

The tests, [compressor_candidates_test.cpp](../../tests/dsp/effects/compressor_candidates_test.cpp) (13 cases), pin each law to its definition and check the following:
- Threshold's, Ratio's (the converter's entries at 0.5 and 0.9; the slope 0.99·v), Attack's and Release's laws; the gain computer below, above and inside the knee; **the gain exactly 1 at 0 dB, and at 2^−22 dB of reduction, but not at 2^−21**; the poles for both meanings of a time;
- **1:1 is the input to the bit**, for every setting without a latency, and so is a level under the threshold;
- **the static curve**: a steady level settles on T + (L − T)/R within 0.001 dB under every ballistics at 2:1, 4:1 and 100:1, and automatic make-up keeps 0 dBFS at 0 dBFS; the RMS detector reads a sine 3 dB under its peak;
- **the times**: log branching reaches 63% of a 19.8 dB rise in the attack's τ and of the fall in the release's, within 1%; the time-to-90% reading reaches 90% in the knob's time; decoupled releases slower than the knob;
- the link: linked, a loud left turns the right down by the left's reduction; unlinked, the right is untouched;
- the lookahead delays the audio by exactly 48 samples at 48 kHz and reports it;
- stable at the extremes at 44.1, 96 and 192 kHz on +12 dBFS noise: finite, never louder than the input (or the make-up);
- silence gives exact silence and the compressor at rest; at rest within 60 s of a loud tone at Release 500 ms; a mono input stays mono;
- the switch: off is the input to the bit, skip is a fresh processor, a crossfade is the input after its fade;
- **every setting is bit for bit the same at host blocks 1, 37 and 4096**, with a switch and every knob moving, and with a ramp across the switch off and on;
- nothing allocates, and the lifecycle contract holds.

Writing them found two things:
- **A max-linked detector reads two different sines as louder than either.** The RMS test first fed a stereo sine (different frequencies on each side), and max(|L|, |R|) has a larger mean square than either channel: 1.6 dB more reduction than expected. The test now feeds a mono sine.
- **The 2× round trip raises noise peaks.** On +12 dBFS white noise at a slow attack, the 2× output peaked at 7.7, against the input's 4: band-limiting full-band noise makes it Gaussian-like, with higher peaks. The gain never passed 1. The stability test bounds the RMS at 2×, and the peak at 1×.

[compressor_report.cpp](../../tests/dsp/effects/compressor_report.cpp) (`[compressor-report]`, about 3 s in relwithdebinfo) prints the tables below. Everything is at 48 kHz.

## What they measured

### 1. The laws

Ratio at the knob (the gain reduction per 10 dB over the threshold in brackets), and the share of the knob under each ratio.

| Law | 0 | 2.5 | 5 | 7.5 | 9 | 10 | under 2:1 | under 4:1 | under 10:1 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 / (1 − 0.99 v) (the converter's) | 1.00:1 (0.0) | 1.33:1 (2.5) | 1.98:1 (5.0) | 3.88:1 (7.4) | 9.17:1 (8.9) | 100.0:1 (9.9) | 51% | 76% | 91% |
| 100^v | 1.00:1 (0.0) | 3.16:1 (6.8) | 10.0:1 (9.0) | 31.6:1 (9.7) | 63.1:1 (9.8) | 100.0:1 (9.9) | 15% | 30% | 50% |

Attack (0.1–300 ms) and Release (1–500 ms), ms at the knob, and the share of the knob under 1, 10 and 100 ms.

| Knob | Law | 0 | 2.5 | 5 | 7.5 | 10 | under 1 ms | under 10 ms | under 100 ms |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Attack | exponential | 0.10 | 0.74 | 5.48 | 40.5 | 300.0 | 29% | 58% | 86% |
| Attack | linear | 0.10 | 75.1 | 150.1 | 225.0 | 300.0 | 0% | 3% | 33% |
| Release | exponential | 1.00 | 4.73 | 22.4 | 105.7 | 500.0 | 0% | 37% | 74% |
| Release | linear | 1.00 | 125.8 | 250.5 | 375.2 | 500.0 | 0% | 2% | 20% |

- **The converter's Ratio law spreads the reduction evenly**: 2.5, 5.0, 7.4 and 8.9 dB per 10 dB over at the quarters and at 9, because 1 − 1/R = 0.99·v. Ratio reads as a "soft" knob, half of it under 2:1, and climbs to 100:1 in its last tenth. 100^v puts 70% of the knob past 4:1, where every ratio sounds like a limiter.
- **Linear time laws crowd the useful range into a sliver**: 3% of a linear Attack is under 10 ms, where drums are shaped; 58% of an exponential one is.

### 2. The static curve

The output's peak (dBFS) against a 1 kHz sine's peak: Threshold −20 dB, Attack 1 ms, Release 200 ms, the last 100 ms of 1 s.

| Input | 4:1, peak, hard | 100:1, peak, hard | 100:1, peak, soft 6 dB | 100:1, RMS, hard | 100:1, peak, automatic make-up |
|---:|---:|---:|---:|---:|---:|
| −40 | −40.00 | −40.00 | −40.00 | −40.00 | −20.20 |
| −30 | −30.00 | −30.00 | −30.00 | −30.00 | −10.20 |
| −23 | −23.00 | −23.00 | −23.00 | −23.00 | −3.20 |
| −20 | −20.00 | −20.00 | −20.70 | −20.00 | −0.20 |
| −17 | −19.16 | −19.85 | −19.85 | −17.05 | −0.05 |
| −10 | −17.34 | −19.69 | −19.69 | −16.98 | 0.11 |
| 0 | −14.81 | −19.55 | −19.55 | −16.88 | 0.25 |
| 6 | −13.30 | −19.48 | −19.48 | −16.82 | 0.32 |

- **The peak detector holds a sine within 0.3 dB of the curve at 100:1** (−19.85 to −19.48 against the curve's −19.97 to −19.74). That 0.1–0.3 dB is the 1 ms attack catching each peak and the release letting go between them.
- **The RMS detector lets a sine's peaks 3 dB past the limit** (−16.9 at 100:1): it is reading 3 dB low.
- **The soft knee** takes 0.7 dB off at the threshold, and agrees with the hard knee from 3 dB above it.
- **Automatic make-up lifts everything under the threshold by 19.8 dB** at T −20, 100:1: a −40 dBFS input comes out at −20.2.

### 3. The times

A constant level stepping from −40 dBFS to 10, 20 or 30 dB over Threshold −20 dB and back: ms to 63% and 90% of the gain reduction's change (Attack 10 ms, Release 100 ms, the knobs' times as time constants).

| Ballistics | Ratio | over | attack 63% | attack 90% | release 63% | release 90% |
|---|---:|---:|---:|---:|---:|---:|
| log, branching | 4:1 | 10 dB | 10.0 | 23.0 | 98.9 | 224.4 |
| log, branching | 4:1 | 20 dB | 10.0 | 23.0 | 98.9 | 224.4 |
| log, branching | 4:1 | 30 dB | 10.0 | 23.0 | 98.9 | 224.4 |
| log, branching | 100:1 | 10 dB | 10.0 | 23.0 | 98.9 | 224.4 |
| log, branching | 100:1 | 20 dB | 10.0 | 23.0 | 98.9 | 224.4 |
| log, branching | 100:1 | 30 dB | 10.0 | 23.0 | 98.9 | 224.4 |
| log, decoupled | 4:1 | 10 dB | 10.0 | 23.0 | 109.2 | 234.3 |
| log, decoupled | 4:1 | 20 dB | 10.0 | 23.0 | 109.2 | 234.3 |
| log, decoupled | 4:1 | 30 dB | 10.0 | 23.0 | 109.2 | 234.3 |
| log, decoupled | 100:1 | 10 dB | 10.0 | 23.0 | 109.2 | 234.3 |
| log, decoupled | 100:1 | 20 dB | 10.0 | 23.0 | 109.2 | 234.3 |
| log, decoupled | 100:1 | 30 dB | 10.0 | 23.0 | 109.2 | 234.3 |
| linear level | 4:1 | 10 dB | 10.3 | 21.9 | 76.3 | 109.8 |
| linear level | 4:1 | 20 dB | 5.5 | 15.7 | 148.9 | 214.5 |
| linear level | 4:1 | 30 dB | 3.3 | 12.3 | 220.9 | 317.9 |
| linear level | 100:1 | 10 dB | 10.3 | 21.9 | 76.3 | 109.8 |
| linear level | 100:1 | 20 dB | 5.5 | 15.7 | 148.9 | 214.5 |
| linear level | 100:1 | 30 dB | 3.3 | 12.3 | 220.9 | 317.9 |
| log, branching, the times as the time to 90% | 100:1 | 20 dB | 4.4 | 10.0 | 43.4 | 100.0 |

- **In the log domain the times are the knobs', at every level and ratio**: 10.0 ms to 63% of the attack and 98.9 ms of the release in all six rows. (The release's 1% short is the measure's: 0.7% of the reduction is still left at the window's end, so 63% of the change it sees comes 1% early.)
- **Decoupled releases 10% slower** (109.2 ms): the release passes through the attack's pole as well.
- **In the linear domain the times depend on the level**: from 10 to 30 dB over, the attack shortens from 10.3 to 3.3 ms and the release lengthens from 76 to 221 ms. The same knob would feel different on every sound.
- Read as the time to 90%, the same knob is 2.3 times faster to 63% (4.4 ms).

### 4. Distortion and aliasing

THD (%) of a 0 dBFS sine: Threshold −20 dB, 100:1, Attack 0.1 ms, by Release.

| Detector | Ballistics | Release | 50 Hz | 200 Hz | 1 kHz |
|---|---|---:|---:|---:|---:|
| peak | log, branching | 1 ms | 31.14 | 20.22 | 6.36 |
| peak | log, branching | 10 ms | 12.12 | 4.42 | 0.97 |
| peak | log, branching | 100 ms | 2.08 | 0.55 | 0.11 |
| peak | log, decoupled | 1 ms | 30.36 | 19.20 | 4.43 |
| peak | log, decoupled | 10 ms | 12.04 | 4.30 | 0.59 |
| peak | log, decoupled | 100 ms | 2.08 | 0.52 | 0.06 |
| peak | linear level | 1 ms | 29.05 | 15.74 | 4.33 |
| peak | linear level | 10 ms | 8.65 | 2.78 | 0.59 |
| peak | linear level | 100 ms | 1.26 | 0.32 | 0.07 |
| RMS | log, branching | 1 ms | 7.41 | 1.36 | 0.08 |
| RMS | log, branching | 10 ms | 3.31 | 0.26 | 0.01 |
| RMS | log, branching | 100 ms | 0.46 | 0.03 | 0.00 |

Aliasing: non-harmonic power below 20 kHz re the harmonics, dB (a 0 dBFS sine, Threshold −20 dB, 100:1, Attack 0.1 ms, the peak detector, log branching).

| Sine | Release | 1× | 2× | 1× worst tone |
|---:|---:|---:|---:|---:|
| 2.5 kHz | 1 ms | −55.8 | −59.4 | −61.9 at 4.48 kHz |
| 2.5 kHz | 10 ms | −63.6 | −73.9 | −66.6 at 4.48 kHz |
| 2.5 kHz | 100 ms | −68.0 | −78.6 | −72.6 at 4.48 kHz |
| 7.0 kHz | 1 ms | −41.4 | −50.1 | −44.9 at 0.99 kHz |
| 7.0 kHz | 10 ms | −53.1 | −66.2 | −55.8 at 13.00 kHz |
| 7.0 kHz | 100 ms | −63.0 | −66.5 | −69.0 at 8.99 kHz |
| 15.0 kHz | 1 ms | −39.6 | −45.7 | −40.8 at 2.99 kHz |
| 15.0 kHz | 10 ms | −49.3 | −54.0 | −55.9 at 15.05 kHz |
| 15.0 kHz | 100 ms | −45.4 | −71.6 | −48.7 at 14.96 kHz |

- **A fast release is a distortion**: 31% THD on a 50 Hz sine at 1 ms, 12% at 10 ms, 2% at 100 ms. It falls with frequency, as the period shortens against the release. This is the manual's "drive, warmth and analog feel", and it needs no waveshaper.
- **The ballistics barely change it** (29–31% at 1 ms). The RMS detector distorts four times less at 50 Hz, and 15 to 80 times less at 200 Hz and 1 kHz.
- **At 1× the non-harmonic tones reach −39.6 to −49.3 dB at 15 kHz**, and they stay at −45.4 dB at a 100 ms release, where the gain hardly moves. The cause is the sampled peak's wobble (theory above): the 15.05 and 14.96 kHz tones sit beside the input. 2× takes them to −45.7 to −71.6 dB.
- On the low and middle sines that a compressor mostly works on (2.5 kHz), 1× is at −56 to −68 dB.

### 5. Transients

A drum hit (noise, 1 ms rise, 60 ms decay, 0 dBFS peak), Threshold −20 dB, 100:1, Release 100 ms: the output's peak, dBFS (the curve's −19.8), and in brackets the time it stays more than 1 dB over the curve's level, ms.

| Detector | Lookahead | Attack 0.1 ms | 1 ms | 10 ms | 30 ms |
|---|---|---:|---:|---:|---:|
| peak | none | −13.8 (0.6) | −6.0 (3.4) | −1.2 (21.2) | −0.4 (40.2) |
| peak | 1 ms | −18.5 (0.1) | −11.2 (2.7) | −2.1 (21.0) | −0.8 (40.0) |
| RMS | none | −2.8 (10.5) | −0.9 (11.1) | −0.2 (20.1) | −0.1 (34.8) |
| RMS | 1 ms | −9.3 (10.1) | −5.6 (10.6) | −1.0 (19.7) | −0.4 (34.4) |

- **At the fastest attack a hit's first 0.6 ms passes 6 dB over the limit** (−13.8 dBFS). The rest is held. That is what "works like a limiter" can mean without lookahead.
- **A 1 ms lookahead holds it within 1.3 dB** (−18.5) at a latency of 48 samples. At slower attacks it helps less, as the attack, not the detection, lets the hit through.
- **A slow attack lets the hit through on purpose**: at 10–30 ms the peak is within 1.2 dB of the input's for 21–40 ms. That is the manual's "extra punch to sounds with a sharp attack".
- **The RMS detector barely limits a transient** (−2.8 dBFS at 0.1 ms).

### 6. Stereo

A 1 kHz sine at −30 dBFS in both channels, and a 200 Hz sine at 0 dBFS on the left only from 0.5 to 1.5 s; Threshold −20 dB, 10:1, Attack 1 ms, Release 100 ms. The 1 kHz sine's level in each channel while the left is loud, dB re its level before, and its image (L − R).

| Link | left | right | image, L − R |
|---|---:|---:|---:|
| linked, max | −17.9 | −17.8 | −0.1 |
| linked, power | −15.2 | −15.1 | −0.1 |
| unlinked | −17.9 | 0.0 | −17.9 |

- **Unlinked, a loud left moves the centre 17.9 dB to the right.** Linked, the image holds (0.1 dB).
- **Power-linking compresses a one-sided sound less** (15.2 against 17.9 dB): it reads the sound 3 dB lower than on both sides.

### 7. Level and make-up

A sustained 0 dBFS 110 Hz saw's level (RMS over its last second), and a pluck with three echoes (−6, −12, −18 dB, 250 ms apart): the pluck's level and the third echo's (RMS over 100 ms from each onset), dB re the dry, and the pluck-to-echo range (the dry's 18.1 dB); Attack 1 ms, Release 100 ms.

| Make-up | Threshold | Ratio | saw | pluck | echo 3 | range |
|---|---:|---:|---:|---:|---:|---:|
| none | −10 | 4:1 | −6.8 | −4.3 | −0.0 | 13.8 |
| none | −10 | 100:1 | −8.9 | −5.6 | −0.0 | 12.5 |
| none | −20 | 4:1 | −14.2 | −9.8 | −0.5 | 8.8 |
| none | −20 | 100:1 | −18.7 | −12.3 | −0.7 | 6.5 |
| none | −30 | 4:1 | −21.6 | −14.2 | −5.6 | 9.5 |
| none | −30 | 100:1 | −28.5 | −16.6 | −7.3 | 8.8 |
| automatic | −10 | 4:1 | 0.7 | 3.2 | 7.5 | 13.8 |
| automatic | −10 | 100:1 | 1.0 | 4.3 | 9.9 | 12.5 |
| automatic | −20 | 4:1 | 0.8 | 5.2 | 14.5 | 8.8 |
| automatic | −20 | 100:1 | 1.1 | 7.5 | 19.1 | 6.5 |
| automatic | −30 | 4:1 | 0.9 | 8.3 | 16.9 | 9.5 |
| automatic | −30 | 100:1 | 1.2 | 13.1 | 22.4 | 8.8 |

The onset under automatic make-up: a 0 dBFS saw from silence, Threshold −30 dB, 100:1, Release 100 ms: the output's peak in its first 20 ms, dBFS.

| Attack | 0.1 ms | 1 ms | 10 ms | 100 ms | 300 ms |
|---|---:|---:|---:|---:|---:|
| peak | 24.1 | 29.1 | 29.6 | 29.7 | 29.7 |

- **Without make-up, compression turns the sound down**: a full-scale saw by 28.5 dB at Threshold −30, 100:1. The pluck-to-echo range shrinks from 18.1 to 6.5–13.8 dB, because the loud parts come down and the echoes don't. That is "reduces the dynamic range".
- **Automatic make-up keeps a sustained full-scale sound within 1.2 dB** and raises everything quieter: the echoes by up to 22.4 dB. The range is the same as without it. Make-up changes only the level.
- **But it raises the onset too.** A sound that starts at full scale passes before the attack catches it, so it comes out with the whole make-up: +24 to +29.7 dBFS in the first 20 ms at Threshold −30, 100:1. Nothing after the compressor clips (p. 18), so the host gets a +30 dBFS spike on every note that starts abruptly. Sylenth1's amp envelope at Attack 0 makes exactly such notes (p. 17).

### 8. A knob step

The click (as every effect's: the render less a 50 ms crossfade between the steady renders, its energy above 1 kHz re a unit step's, dB): a 220 Hz sine at −6 dBFS, the step at 0.8 s, from Threshold −20 dB, 10:1, Attack 10 ms (or 0.1 ms), Release 100 ms (12.6 dB of reduction).

| Step | Attack | stepped | 10 ms ramp | 50 ms ramp |
|---|---:|---:|---:|---:|
| Threshold −20 → −10 dB | 10.0 ms | −63.5 | −62.8 | −62.1 |
| Threshold −20 → −30 dB | 10.0 ms | −56.6 | −58.5 | −69.0 |
| Ratio 10:1 → 2:1 | 10.0 ms | −63.1 | −63.4 | −65.7 |
| Ratio 10:1 → 100:1 | 10.0 ms | −71.9 | −73.6 | −81.9 |
| Attack → 1 ms | 10.0 ms | −49.3 | −49.3 | −49.3 |
| Release 100 → 20 ms | 10.0 ms | −57.8 | −57.8 | −57.8 |
| Threshold −20 → −10 dB | 0.1 ms | −50.0 | −49.9 | −49.7 |
| Threshold −20 → −30 dB | 0.1 ms | −37.9 | −36.2 | −42.1 |
| Ratio 10:1 → 2:1 | 0.1 ms | −50.3 | −50.3 | −50.2 |
| Ratio 10:1 → 100:1 | 0.1 ms | −42.5 | −46.3 | −56.6 |
| Attack → 1 ms | 0.1 ms | −55.7 | −55.7 | −55.7 |
| Release 100 → 20 ms | 0.1 ms | −42.1 | −42.1 | −42.1 |

- **The ballistics smooth a stepped knob already.** At a 10 ms attack a stepped Threshold or Ratio is −56.6 dB or below, and a 10 ms ramp changes it by at most 2 dB. A step that *raises* the reduction is smoothed by the attack, and one that lowers it by the release.
- **At a 0.1 ms attack the gain follows the knob in steps at the waveform's peaks.** The peak detector updates the reduction only near each peak, so a 10 ms ramp becomes four or five steps and clicks as much as one step (−36.2 against −37.9 dB for Threshold −20 → −30). **A 50 ms ramp** spreads it over 22 peaks: −42.1, and −56.6 for Ratio 10 → 100. It is up to 10 dB better than 10 ms, and never more than 0.7 dB worse.
- **Attack and Release need no ramp**: a time changes no level. Their rows are the change of the steady ripple, not a click: the "after" render distorts differently (table 4), and the measure counts the difference while it crossfades.

### 9. The switch

The click at a toggle (as table 8; Threshold −20 dB, 10:1, Release 100 ms, 12.6 dB of reduction), against a 50 ms crossfade to or from the compressor running all along.

| Switching | Attack | on → off | off → on |
|---|---:|---:|---:|
| skip | 0.1 ms | −26.0 | −24.9 |
| skip | 10.0 ms | −26.4 | −47.2 |
| 10 ms crossfade | 0.1 ms | −50.0 | −48.9 |
| 10 ms crossfade | 10.0 ms | −50.2 | −49.7 |

- **Skipping clicks** (−24.9 to −26.4 dB): a 12.6 dB gain jumps. The one exception is switching on at a 10 ms attack (−47.2), which fades itself in.
- **A 10 ms crossfade** is −48.9 to −50.2, starting the detector empty. A switched-on compressor then attacks from 0 dB of reduction, which is the knob's own behaviour.

### 10. Silence

After 1 s of a 200 Hz sine at 0 dBFS (Threshold −30 dB, 100:1, 29.7 dB of reduction): the time to rest (every state exactly 0), s, and the samples with a subnormal state on the way (no FTZ).

| Detector | Ballistics | Release | Flushed | at rest | subnormal samples |
|---|---|---:|---|---:|---:|
| peak | log, branching | 1 ms | gain 1 to the bit (2^−22 dB; levels 2^−30) | 0.02 | 0 |
| peak | log, branching | 1 ms | FLT_MIN | 0.09 | 0 |
| peak | log, branching | 1 ms | never | > 240 | 11515658 |
| peak | log, branching | 100 ms | gain 1 to the bit (2^−22 dB; levels 2^−30) | 1.86 | 0 |
| peak | log, branching | 100 ms | FLT_MIN | 9.07 | 0 |
| peak | log, branching | 100 ms | never | > 240 | 11084589 |
| peak | log, branching | 500 ms | gain 1 to the bit (2^−22 dB; levels 2^−30) | 9.32 | 0 |
| peak | log, branching | 500 ms | FLT_MIN | 45.36 | 0 |
| peak | log, branching | 500 ms | never | > 240 | 9342542 |
| peak | linear level | 1 ms | gain 1 to the bit (2^−22 dB; levels 2^−30) | 0.02 | 0 |
| peak | linear level | 1 ms | FLT_MIN | 0.09 | 0 |
| peak | linear level | 1 ms | never | > 240 | 11515834 |
| peak | linear level | 100 ms | gain 1 to the bit (2^−22 dB; levels 2^−30) | 2.08 | 0 |
| peak | linear level | 100 ms | FLT_MIN | 8.73 | 0 |
| peak | linear level | 100 ms | never | > 240 | 11100953 |
| peak | linear level | 500 ms | gain 1 to the bit (2^−22 dB; levels 2^−30) | 10.39 | 0 |
| peak | linear level | 500 ms | FLT_MIN | 43.66 | 0 |
| peak | linear level | 500 ms | never | > 240 | 9424086 |
| RMS | log, branching | 1 ms | gain 1 to the bit (2^−22 dB; levels 2^−30) | 0.20 | 0 |
| RMS | log, branching | 1 ms | FLT_MIN | 0.43 | 0 |
| RMS | log, branching | 1 ms | never | > 240 | 11514326 |
| RMS | log, branching | 100 ms | gain 1 to the bit (2^−22 dB; levels 2^−30) | 1.87 | 0 |
| RMS | log, branching | 100 ms | FLT_MIN | 9.08 | 0 |
| RMS | log, branching | 100 ms | never | > 240 | 11499207 |
| RMS | log, branching | 500 ms | gain 1 to the bit (2^−22 dB; levels 2^−30) | 9.29 | 0 |
| RMS | log, branching | 500 ms | FLT_MIN | 45.33 | 0 |
| RMS | log, branching | 500 ms | never | > 240 | 11499207 |

- **Flushed where the gain is already 1, the compressor rests 9.3 s after the longest release**, against 45 s at FLT_MIN, and the output is the same to the bit either way: the last 2^−22 dB is below float's resolution of a gain of 1.
- **Unflushed it never rests**: a state sits in subnormals for 9.3 to 11.5 million of the 11.5 million samples in 240 s.
- The output itself is exact zero the moment the input is: x·g = 0. At rest matters only so the engine can skip the compressor (task 8).

### 11. After the delay

A 110 Hz saw pluck (0 dBFS, 50 ms decay) every 2 s through the delay (1/8 at 120 BPM, Dry/Wet 30%, [delay.md](delay.md)), then the compressor (Threshold −20 dB, Attack 1 ms, Release 100 ms): the echoes' level between the plucks (RMS from 0.3 to 1.9 s after each) re the pluck's (RMS over its first 50 ms), dB.

| Feedback | Ratio | the delay's output | compressed | the echoes raised by |
|---:|---:|---:|---:|---:|
| 50% | 4:1 | −24.5 | −17.6 | 6.9 |
| 50% | 100:1 | −24.5 | −15.9 | 8.6 |
| 100% | 4:1 | −13.6 | −9.7 | 4.0 |
| 100% | 100:1 | −13.6 | −9.0 | 4.6 |

- **The manual's tip works without make-up**: the echoes between the notes come up by 4.0–8.6 dB against the notes. "Accentuate softer sounds like reverb or delays in between pauses" is a matter of the range, not of a gain added after the compressor.

## CPU

A stereo 512-sample block at 48 kHz: a 110 Hz saw at full scale, Threshold −20 dB, 4:1, Attack 5 ms, Release 100 ms. Measured in relwithdebinfo on the M1 Ultra, the median of three runs ([baselines.md](../performance/baselines.md)). "% of a core" is the block's time over its 10.67 ms.

| Candidate | µs | % of a core |
|---|---:|---:|
| **The defaults** (peak, log branching, hard knee, max-linked, no make-up, no lookahead, 1×) | **8.05** | **0.075** |
| the RMS detector | 9.30 | 0.087 |
| log decoupled / linear level | 8.13 / 8.09 | 0.076 |
| a soft knee | 7.95 | 0.075 |
| power-linked / unlinked | 8.45 / 11.77 | 0.079 / 0.110 |
| automatic make-up | 7.68 | 0.072 |
| a 1 ms lookahead | 8.67 | 0.081 |
| 2× | 32.04 | 0.300 |
| Threshold and Ratio moving every block | 8.86 | 0.083 |
| a quiet input (under the threshold) | 7.55 | 0.071 |
| off (skip) / off (crossfade finished) | 0.06 / 0.06 | 0.00 |

- **The compressor costs 0.075% of a core**, about what the EQ does (7.9 µs a block as built): a logarithm and an exponential per sample while the level is over the threshold.
- **A quiet input costs almost as much** (7.55 µs): the prototype's per-sample overhead (the knob frames, the dry copy, the branches) dominates, not the logarithm. Stage 2 can trim it.
- **2× quadruples the cost** (32.0 µs) for the round trip, and adds 3.18 samples of latency.
- **Unlinked costs 46% more**: two detectors and two gains.
- **Off costs nothing measurable.**

## Recommendations

*Stage 1's recommendations, as written. Where only the demo can settle a question, the recommendation is the working hypothesis, and the measurement is what makes it the safer default. Chosen by the project owner on 2026-11-29, every one ([The decision](#the-decision)).*

| # | Question | Recommendation | Why | Alternatives | Settled by |
|---|---|---|---|---|---|
| 1 | **The detector** | **The peak**, \|x\| each sample. | "Peaky sounds like a high resonance peak", "minimum amplitude level", "works like a limiter". It holds a sine within 0.3 dB of the curve at 100:1 (table 2), and a drum hit to −13.8 dBFS where RMS lets it to −2.8 (table 5). | RMS: 3 dB over on a sine; 4 to 80 times less distortion at fast releases (table 4). | CP5 |
| 2 | **The ballistics** | **In the log domain, branching**: the gain computer on the instantaneous level, its reduction in dB smoothed by one pole, the attack's while it rises and the release's while it falls. | The knobs' times at every level and ratio, exactly (table 3). | Linear level (attack 10.3 → 3.3 ms and release 76 → 221 ms with the level). Log decoupled (rounder corners; the release 10% slower than the knob). | CP4 |
| 3 | **What a time means** | **The one-pole's time constant**: 63% of a change in the knob's time. | The usual convention. The 90% reading makes every knob 2.3 times faster to 63% (table 3). | The time to 90%. | CP4 |
| 4 | **The knee** | **Hard.** | "The minimum amplitude level above which the compressor starts working"; no knee knob. A soft knee takes 0.7 dB off at the threshold (table 2). | A 6 dB soft knee (a Phase 2 knob). | CP6 |
| 5 | **Stereo** | **Linked: one detector on max(\|L\|, \|R\|), one gain for both.** | The image holds (0.1 dB), where unlinked moves it 17.9 dB; a one-sided sound is compressed as hard as a centred one (table 6). Unlinked costs 46% more. | Power-linked (one-sided sounds 3 dB less compressed). Unlinked. | CP7 |
| 6 | **The knobs' laws** (for M1.9) | **Threshold linear in dB, −30 to 0. Ratio 1/(1 − 0.99·v)**, so 1 − 1/R = 0.99·v. **Attack 0.1·3000^v ms and Release 1·500^v ms**, exponential. | Ratio is the converter's table, within 0.8% of every entry; its reduction spreads evenly over the knob (table 1). Exponential times put 58% of Attack under 10 ms, linear 3% (table 1). | Ratio 100^v (70% of the knob past 4:1). Linear times (the converter's generic printing). | CP1–CP3 |
| 7 | **Make-up** | **None**: the compressor only turns down. **A choice for the owner.** | The manual describes a gain that only goes down, the template has no gain field, and the echoes still rise against the notes without one (table 11). Automatic make-up raises abrupt onsets to +24 to +29.7 dBFS, with nothing after it to clip them (table 7). | Automatic make-up, (1 − 1/R)·(−T): a sustained sound's level kept within 1.2 dB, everything quieter raised by up to 29.7 dB. A make-up knob (Phase 2). | CP8 |
| 8 | **Lookahead** | **None**, so no latency. **A choice for the owner.** | "Reduce the gain immediately *after* the threshold has been exceeded." The other host-rate effects add no latency. | 1 ms: a hit held to −18.5 dBFS against −13.8 (table 5), at 48 samples of latency. | CP9 |
| 9 | **Oversampling** | **None** (1×). **A choice for the owner.** | The manual gives 2× or 4× to three effects, not this one. On the middle of the spectrum 1× is at −56 to −68 dB (2.5 kHz, table 4b). 2× costs four times the CPU (32.0 against 8.05 µs) and 3.18 samples of latency. | 2×: a 0 dBFS 15 kHz sine's non-harmonic tones from −39.6 to −49.3 dB down to −45.7 to −71.6. | CP10 |
| 10 | **The ramps** | **Threshold (in dB) and Ratio (as the slope 1 − 1/R) 50 ms linear ramps at host samples; Attack and Release at once.** **A choice for the owner**: the other effects' knobs are 10 ms. | A fast attack turns a 10 ms ramp into four or five steps at the waveform's peaks (−36.2 dB); 50 ms is −42.1, up to 10 dB better than 10 ms and never more than 0.7 dB worse (table 8). A time changes no level. | 10 ms (as the other effects). Steps (the ballistics smooth them at slow attacks: −56.6 dB or below at 10 ms). | CP11 |
| 11 | **The switch** | **A 10 ms crossfade**, the detector starting empty. Faded out, it stops at the fade's last sample above 0, its ramps with it. | −48.9 to −50.2 dB against −24.9 to −26.4 skipped (table 9). "It will stop processing" (p. 20). | Skip. | CP12 |
| 12 | **Denormals and at rest** | **The reduction flushed below 2^−22 dB, the levels below 2^−30, the mean square (if any) below 2^−60. At rest when every state is 0.** | Below 2^−22 dB the gain is 1 to the bit, so the flush changes no output sample (tested). At rest 9.3 s after a release of 500 ms, against 45 s at FLT_MIN; unflushed, never (table 10). | FLT_MIN. | CP15 |
| 13 | **Colour, dry/wet, modulation, CCs** | **No colour of its own** (under the threshold, the input to the bit), **no dry/wet, not a modulation destination**; the CCs 124 (Threshold), 125 (Attack) and 127 (Release), **none for Ratio**. | The "warmth" is a fast release's own distortion (31% at 50 Hz, table 4). Sylenth1 has no dry/wet and no destination; the CC table skips 126 (p. 32). | A saturation stage. Parallel compression (Phase 2). | CP13, CP14 |
| 14 | **The interface** | **The level detector and its ballistics behind one interface** (a type that prepares at a rate, takes the attack's and release's poles, steps on the detector's input, the threshold and the slope to give a reduction in dB, resets and reports at rest), so Phase 2 can add RMS, a feedback or program-dependent detector, or an opto model as a type. `effects/compressor.hpp`. | The pattern every effect follows (the shelves, the tank, the smear). | A registry of modes. | — |

### What the library needs (stage 2)

- **`effects/compressor.hpp`**: `effects::Compressor`, a stereo `BlockProcessor` (prepare, reset, process) with:
  - the knobs in their units: `setThresholdDb()` (clamped to −30 to 0), `setRatio()` (1 to 100, held as the slope), `setAttackSeconds()` and `setReleaseSeconds()` (clamped; the poles at once), each with an `…Immediately()` form;
  - Threshold and Ratio as `LinearSmoother`s at the decided ramp;
  - the threshold's amplitude cached while Threshold stands still, so the gain computer takes no logarithm under it;
  - the gain exactly 1 when the reduction is 0;
  - the switch; `latencySamples()` (0) and `isAtRest()`.
- **The detector behind one interface** (recommendation 14). `BasicCompressor<PeakLogDetector>` is the decided one.
- **The laws as plain functions:** `compressorThresholdDbFor()`, `compressorRatioFor()`, `compressorAttackSecondsFor()`, `compressorReleaseSecondsFor()`, `compressorSlopeFor()`, `compressorGainReductionDb()`, `compressorPoleFor()`. M1.9, the Rack module and Phase 2 reuse them.
- **Tests first:**
  - bit for bit the prototype's decided settings at host blocks 1, 37 and 4096 at three rates, three knob sets, through a script of events: every knob moving, out-of-range values, a change during its own ramp, the switch off with knobs moved during its fade and on again; with no allocation;
  - the lifecycle contract; silence gives silence; 1:1 and a level under the threshold the input to the bit; the static curve; the times; the link; at rest;
  - each law to its definition;
  - deliberate breaks, each caught: the RMS detector, log decoupled, linear level, the time to 90%, a soft knee, power-linked, unlinked, automatic make-up, a lookahead, 2×, 10 ms ramps, steps, a skip switch, a FLT_MIN flush.
- **CPU:** the prototype's per-sample overhead (7.55 µs a block on a quiet input) is mostly the setting's branches and the dry copy; the library has neither.

### What this pushes on

- **M1.7 task 8 (the chain):** the compressor is last, after the delay, at the host rate with no latency (unless the owner chooses lookahead or 2×). Its at-rest time is short: 9.3 s after 30 dB of reduction at Release 500 ms (table 10), against the delay's 52.5 s. It sees the delay's wet, which rises by up to 3.8 dB at Feedback 100% ([delay.md](delay.md), table 3).
- **M1.8 (the engine):** the engine owns one `effects::Compressor` seventh in the chain, then `MainVolume`, `StereoPeakMeter` and `OutputGuard`. It takes no modulation (it is no destination). Its switch is `setEnabled()` at the parameter's sample. Without make-up it can only lower the level; with automatic make-up, the meter and the guard see onsets up to +30 dBFS (table 7).
- **M1.9 (the parameters):** five, persisted:
  - Threshold −30 to 0 dB, linear (CC 124);
  - Ratio 1:1 to 100:1, 1/(1 − 0.99·v), shown with two decimals (no CC);
  - Attack 0.1–300 ms, exponential (CC 125); Release 1–500 ms, exponential (CC 127);
  - on/off, automatable.
- **M1.10 (presets):** Copy and Paste carry the four knobs, not the checkbox, as the other effects' do.
- **M1.11 (the panel):** the checkbox and four knobs; Ratio reads "n.nn:1", the times ms, Threshold dB. Sylenth1 shows no gain-reduction meter; one is a Phase 2 addition.
- **R1 (the Rack module):** a stereo in and out, a sidechain input, CV on Threshold and Ratio, and a gain-reduction CV out (0–10 V for 0–30 dB, say).
- **Phase 2:** a sidechain input, a make-up and a dry/wet knob (parallel compression), a knee knob, RMS, feedback and opto detectors as types, a lookahead limiter mode, a gain-reduction meter.

## The decision

Chosen by the project owner on 2026-11-29: every recommendation and the hand-offs (Decisions log). The four choices put to the owner went to the recommendations: no make-up, no lookahead, no oversampling, and 50 ms ramps for Threshold and Ratio. The prototype's `Settings{}` is the decision; its ramp default moved from 10 to 50 ms with it, and the report's 10 ms column and the benchmark's moving row now name 10 ms, so their numbers are unchanged.

- **The detector:** the peak, |x| each sample.
- **The ballistics:** in the log domain, branching: the gain computer on the instantaneous level, its reduction in dB smoothed by one pole, the attack's while it rises and the release's while it falls. **The times are time constants** (63%).
- **The gain computer:** a hard knee; the slope 1 − 1/R; no logarithm under the threshold.
- **Stereo:** one detector on max(|L|, |R|), one gain for both.
- **The laws (M1.9):** Threshold linear in dB, −30 to 0; Ratio 1/(1 − 0.99·v); Attack 0.1·3000^v ms; Release 1·500^v ms.
- **No make-up, no lookahead, no oversampling (no latency), no dry/wet, no colour of its own, not a modulation destination.** The CCs 124, 125 and 127; none for Ratio.
- **The ramps:** Threshold (dB) and Ratio (the slope) 50 ms linear at host samples; Attack and Release at once.
- **The switch:** a 10 ms crossfade, the detector starting empty; faded out, it stops at the fade's last sample above 0, its ramps with it.
- **Denormals:** the reduction flushed below 2^−22 dB, the level below 2^−30; at rest when every state is 0.
- **`effects/compressor.hpp`**, the detector behind one interface.
- **The hand-offs** to task 8, M1.8, M1.9, M1.10, M1.11 and R1 as listed under [What this pushes on](#what-this-pushes-on).

## As built

Stage 2 (2026-11-29) built the decision in `libs/dsp`, test first.

- **[compressor.hpp](../../libs/dsp/include/anoesis/dsp/effects/compressor.hpp)** has:
  - the laws as plain functions, the same expressions as the prototype's: `compressorThresholdDbFor()`, `compressorRatioFor()`, `compressorAttackSecondsFor()`, `compressorReleaseSecondsFor()` (M1.9's), `compressorSlopeFor()`, `compressorGainReductionDb()` (the hard knee), `compressorQuietBelow()`, `compressorPoleFor()` and `compressorGainFor()` (exactly 1 at 0 dB); the decided constants (the ranges, `compressorRatioSlopeAtTop`, `compressorRampSeconds` 50 ms, `compressorFadeSeconds`, `compressorReductionFlushDb` 2^−22);
  - **the `CompressorDetector` concept**: a detector's `quietBelow(thresholdDb)` (the amplitude its computer starts at, which the compressor caches while Threshold stands still), `setPoles(attack, release)`, `step(x, thresholdDb, slope, quiet)` returning the reduction in dB, `reductionDb()`, `reset()` and `isClear()`. A Phase 2 RMS, feedback or opto detector, or a soft knee, is a type meeting it;
  - **`PeakLogDetector`**, the decided detector: the peak through the hard-knee computer, the reduction smoothed in dB, branching, flushed below 2^−22 dB;
  - **`BasicCompressor<Detector>`**, with `Compressor = BasicCompressor<PeakLogDetector>`: the knobs in their units (`setThresholdDb()`, `setRatio()`, `setAttackSeconds()`, `setReleaseSeconds()`, clamped), max-linked, the switch, `latencySamples()` (0), `gainReductionDb()` (for a meter or a CV out) and `isAtRest()` (switched off and faded out, or the detector's every state 0). It allocates nothing at all, `prepare()` included.
- **[compressor.cpp](../../libs/dsp/src/compressor.cpp)** holds the implementation, explicitly instantiated for `PeakLogDetector`.
- **What differs from the prototype**, each to the bit: one loop per block where the prototype had three (the knobs' frames, the compression, the crossfade), with no dry copy, no chunking and no frames array; only the decided path. Each sample computes the same expressions in the same order.

**Tests** ([compressor_test.cpp](../../tests/dsp/effects/compressor_test.cpp), 13 cases):
- the prototype's `Settings{}` is the decision, field by field, and the library's constants are its values;
- the laws are the prototype's to the bit over 201 values of each knob, the gain computer over levels, thresholds and slopes, the poles at three rates; **the gain is exactly 1 at the flush threshold**;
- `PeakLogDetector` meets `CompressorDetector`, and is the prototype's detector to the bit over 80,000 samples, loud then silent through the flush;
- **bit for bit the prototype's decided settings** at host blocks 1, 37 and 4096, at 44.1, 48 and 96 kHz, three knob sets (the defaults, every knob at its top, every knob at its bottom), through a script of 22 events: every knob moved; Threshold and Ratio during their own ramps; values past both ends of every range; the switch off with Threshold, Attack and Ratio moved during its fade, and on again;
- **13 deliberate breaks, each told apart in the output**, after the decided setting is required to match on the same input and to compress it: RMS, log decoupled, linear level, a soft knee, power-linked, unlinked, the time to 90%, automatic make-up, a 1 ms lookahead, 2×, 10 ms ramps, stepped knobs, a skip switch. **The two other flushes** (FLT_MIN, never) change no output sample by design (the gain is 1 to the bit below 2^−22 dB), so the test requires their output to equal the library's and tells them apart by when the compressor comes to rest: the library and the decided prototype by 9.5 s after 30 dB at Release 500 ms, the others not;
- off, 1:1 at the lowest threshold, and 100:1 with everything under the threshold are the input to the bit (and over it, it compresses);
- the static curve within 0.001 dB at 2:1, 4:1 and 100:1; 63% of a rise in the attack's time constant and of a fall in the release's, within 1%; a loud left turns the right down by the same gain;
- silence gives silence; after 30 dB of reduction at Release 500 ms, at rest within 9.4 s, the reduction 0 and the output exactly 0; the knobs clamp (and the top setting compresses, so the clamps compare something); no latency; a mono input stays mono; nothing allocates; the lifecycle contract; a knob moved during the switch-off's fade doesn't make the output depend on the blocks.

The bit-for-bit test and every break passed on the first run. One test of the test failed: the detector's own case gave 30,000 silent samples to a 40 ms release falling from 15 dB, which needs 34,000 to reach the flush; it now gives 60,000.

**Red first.** The cases were written before the header existed, so the first build failed to compile. That only shows the code was missing. Afterwards they were run against an inert `process()` (a pass-through): 8 of the 13 failed. The other 5 pin what a pass-through also has: the decided defaults, the laws, the detector's own interface, no allocation and the lifecycle. The breaks, clamps, mono and at-rest cases carry the reverb's guards (the decided setting must match and compress first, the top setting must change the input, the compressor must not be at rest after a loud tone), so none passed against the stub.

### CPU (stage 2)

The library beside the prototype's decided settings in the same runs, the same block as the stage-1 CPU table, the median of three runs ([baselines.md](../performance/baselines.md)).

| Benchmark | the library, µs | the prototype, µs |
|---|---:|---:|
| the decided settings | 6.33 | 7.89 |
| Threshold and Ratio moving every block | 6.48 | 9.22 |
| a quiet input (under the threshold) | 6.17 | 7.73 |
| off | 0.06 | — |

- **20% cheaper than the prototype**, 0.059% of a core: one loop with no dry copy and no settings' branches.
- **A moving Threshold costs 0.15 µs** (6.48 against 6.33): the threshold's amplitude is one `exp2` per sample while it ramps. The prototype spent 1.3 µs more while moving, with the same `exp2`; not investigated.
- **A quiet input still costs 6.17 µs**: the per-sample work under the threshold is the ramps, the fade, the max and the crossfade, not the logarithm. The crossfade's arithmetic runs even at a gate of 1 (to stay bit for bit the prototype); skipping it outside a fade is Phase 3's.

## References

- D. Giannoulis, M. Massberg and J. D. Reiss, "Digital dynamic range compressor design — a tutorial and analysis", J. Audio Eng. Soc. 60(6), 2012 (the gain computer and soft knee, peak detectors in the linear and log domains, branching and decoupled ballistics).
- U. Zölzer (ed.), *DAFX: Digital Audio Effects*, 2nd ed., Wiley, 2011, ch. 4 (nonlinear processing: dynamics processing, limiters, lookahead).
- J. O. Smith, *Introduction to Digital Filters*, "One-pole filters" (online, CCRMA: the time constant of y = αy + (1 − α)x).
- ITU-R BS.1770-4, *Algorithms to measure audio programme loudness and true-peak audio level*, 2015, Annex 2 (inter-sample peaks, and true-peak detection by oversampling).
- The Sylenth1 manual v2.5, pp. 6, 9, 17, 18, 20, 28, 32; the changelogs; the preset template and its converter; the forum threads and tutorials cited in the inventory.
