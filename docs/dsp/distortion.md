# The distortion: five types, Amount, Dry/Wet and 4× oversampling

The first master effect (M1.7 task 1). Sylenth1's distortion has a Type menu (Overdrive, Foldback, Clip, Decimate, Bitcrush), an Amount knob and a Dry/Wet knob. It runs "in full stereo" and "uses 4x oversampling to minimize aliasing artifacts" (manual p. 6). This page explains how each type works and why a distortion needs oversampling. It then records what is known about Sylenth1's distortion, what stage 1 prototyped and measured, and what it recommends. **Stage 1 is done (2026-11-28), the project owner chose every recommendation the same day** ([The decision](#the-decision)), **and stage 2 built it** ([As built](#as-built)): `anoesis::dsp::effects::Distortion`.

## Theory

### Waveshaping, and why it aliases

A **waveshaper** maps each sample through a fixed curve, y = f(x). If the curve isn't a straight line, a sine in comes out as the sine plus harmonics. A polynomial of degree n makes harmonics up to the n-th. tanh and a hard clip have infinitely many, falling as their curve's smoothness allows: a corner (a hard clip, a triangle fold) gives harmonics falling as 1/k², and a smooth curve falls faster.

In a sampled system, every harmonic above Nyquist (fs/2) folds back to |k·f₀ − m·fs|. That is **aliasing**: inharmonic tones that move against the note when it bends, and a grainy noise floor under chords. Running the shaper at r times the rate puts Nyquist r times higher. Harmonics up to there are then real harmonics, which the downsampler's lowpass removes, and only those beyond r·fs/2 still fold. [oversampling.md](oversampling.md) covers the halfband filters that make this cheap. The library's `Oversampler` does 2× and 4× with a latency of 3.18 and 4.30 samples.

How much oversampling a shape needs depends on how fast its harmonics fall and on how hard it is driven. Driving a curve harder sharpens it: tanh(g·x) at g = 63 is nearly a hard clip.

### Soft and hard saturation; odd and even harmonics

- **tanh** is the classic soft saturator: linear near 0, smoothly flattening to ±1. tanh(x) ≈ x − x³/3, so a sine of amplitude a gets a third harmonic of about a²/12 of itself ([voice-architecture.md](voice-architecture.md)).
- **A cubic soft clip**, x − (4/27)x³ up to |x| = 1.5 and ±1 beyond, is the filter's saturator with Warm Drive off. It is cheaper than tanh, closer to linear near 0, and has a corner in its second derivative where it meets ±1.
- **A hard clip**, clamp(x, −1, 1), is perfectly linear until the threshold, then flat. It has a corner at the threshold, so its harmonics fall slowly and it aliases more than any smooth curve.

A curve that is odd, f(−x) = −f(x), makes only odd harmonics. **Asymmetry**, such as a bias before the curve (tanh(x + b) − tanh(b)), adds even harmonics, and also a DC component that follows the signal's level. That DC has to be removed with a highpass, the DC blocker, which is a recursive filter with a slow tail. Even harmonics are what "tube" usually means.

### Foldback

A **wavefolder** reflects the signal back when it passes a threshold instead of flattening it. A sine driven past ±1 folds over once, then again, and so on, so the waveform gains new peaks as the drive rises. Its harmonics grow with the drive and its fundamental can vanish, which a clipper's never does.

- **The triangle fold** reflects at ±1. Below the threshold it is exactly linear, and above it each fold is a corner. It is the textbook "foldback".
- **The sine fold**, sin(π/2·x), is the triangle's fundamental. It has the same fold points with no corners, but it is never linear: it saturates gently from 0.

### Decimation: sample-rate reduction

**Decimate** holds every n-th sample for n samples. That is a sample-and-hold (S&H) at a hold rate R, followed by a zero-order hold. Its spectrum is the input's spectrum repeated about every multiple of R (images at k·R ± f), shaped by the hold's sinc. That is the effect: the images are inharmonic, gritty and metallic.

Two clocks can set R:
- **Whole samples.** A hold of N samples gives R = fs/N. It is exact, so the images are pure, but R depends on the host rate (Amount 10 at 44.1 kHz and at 96 kHz sound different), and it moves in jumps (N = 1, 2, 3 is fs, fs/2, fs/3).
- **A hold in seconds.** R is the same at every host rate and can take any value. A hold that isn't a whole number of samples alternates between ⌊T·fs⌋ and ⌈T·fs⌉, though. That **jitter** spreads energy between the images, and it shrinks as the rate the hold runs at rises.

### Bitcrushing: quantisation

**Bitcrush** rounds each sample to one of L levels per unit: q(x) = Q(x·L)/L with L = 2^(bits − 1). The error is quantisation noise, about Δ²/12 in power for a step Δ = 1/L, spread up to the rate the crusher runs at. At a few bits it is no longer noise but harmonic distortion of the signal, with harmonics far above Nyquist that alias.

The rounding Q matters:
- **Mid-tread** (round) has a level at 0. Silence stays silence, and a symmetric signal gets no DC.
- **Mid-rise**, (⌊x·L⌋ + ½)/L, has no zero level. Silence becomes a constant half a step away from 0.
- **Truncation** (floor) is what a plain integer cast does. It adds half a step of DC under any signal.

Inside an oversampler, the noise spreads over r times the band, and the downsampler removes all but 1/r of it: about 10·log₁₀ r dB less noise in band. The harmonics above the host's Nyquist that would alias are filtered too.

### Drive laws and make-up gain

A shaper's Amount usually sets a **drive**, a gain before the curve. The drive's law decides where on the knob things happen:
- **Linear in dB** (0 dB to +D dB) spends equal knob travel per dB.
- **Linear in gain** (1 to 10^(D/20)) spends most of its travel near the top gain, where the curve is already saturated.

**Make-up** is a gain after the curve:
- **None** lets loudness rise with the drive, but peaks stay at the curve's ±1, as hardware does.
- **1/g** keeps the small-signal gain at 1, so the output falls as the drive rises.
- **Between the two**, 1/√g.

### Dry/wet around a resampler

Dry/Wet mixes the input with the effect: y = (1 − w)·x + w·s at a **linear** law, or cos(w·π/2)·x + sin(w·π/2)·s at **equal power**. Equal power keeps the sum's power constant only for uncorrelated signals. A distortion's output is strongly correlated with its input, so equal power is 3 dB too loud at 50%.

Where the mix happens matters more. The oversampler delays the wet path by 4.30 samples at 4×, and that delay is frequency-dependent near the top of the band (an IIR halfband isn't linear-phase). Mixing an undelayed dry with it is a comb filter, with notches at odd multiples of fs/(2·4.30) = 5.58 kHz. Delaying the dry by a whole 4 samples still leaves 0.3 of a sample and the halfband's phase. **Mixing inside the oversampled domain** sends both paths through the same filters, so they line up exactly at any frequency.

### Switching an effect in a live stream

Sylenth1's effects have on/off checkboxes, and "if an effect is turned off, it will stop processing and free up CPU time" (p. 20). Skipping the effect at a sample switches the output between two different signals: the effect's output, 4.3 samples late, and the input, on time. Switching on also starts its filters from zero. Both are clicks. A short crossfade between the input and the effect hides both. The effect then stops once the fade ends, and it is reset so that it starts fresh when switched on again.

## Sylenth1: what is known

The evidence is in the inventory, [The distortion: what is known](../reference/sylenth1-features.md#the-distortion-what-is-known), with questions DS1–DS13. In short:

- **The manual** (pp. 6, 20, 22–23, 31) gives the five types and says that "each type has a different sound and harmonic content". Amount "sets the harshness of the distortion. A low amount will produce a soft distortion effect which can be used to add warmth to a sound, much like a tube amplifier does." Dry/Wet runs from "0 means only the original signal" to "10 means only the distorted signal". The effect is "full stereo, uses 4x oversampling". The default CCs are Amount 93 and Dry/Wet 94.
- **The changelog:**
  - v1.1 (2006) "Added bitcrusher and decimator distortion types", so the first three are the originals.
  - v1.20 (2007) "Added distortion amount as a modulation parameter" and "**Fixed DC offset in bitcrush distortion**", which points to a quantiser that doesn't add DC.
  - v3.023 (2016) "Overdrive Distortion bug fixed". Before that, users reported Overdrive alone going "HEAVY" and pushing CPU past 100% on reopened projects (2011, 2015). That could mean Overdrive has state that misbehaved, but it is weak evidence.
- **The third-party preset template:** Type as k/4 in the menu's order, Amount 0–10, Dry/Wet 0–100.
- **Tutorials** (from search summaries, not yet checked against the pages): Overdrive at Amount 0.3 and Dry/Wet 20% for a little grit on a pad; Amount 3.0 fully wet on a kick; Bitcrush at 8.6 and 100% for hiss and grunge.
- **Nothing** gives a curve, a drive range, a hold or bit law, a make-up, or whether the crushers are oversampled.

## The prototype

[distortion_candidates.hpp](../../tests/dsp/effects/distortion_candidates.hpp) has one stereo processor, `Distortion`, on the library's `Oversampler` and `LinearSmoother`, with every candidate as a setting:

| Axis | Candidates (the default first) |
|---|---|
| Overdrive's shape | tanh (the library's `fastTanh`); the cubic; asymmetric tanh(v + 0.3) − tanh(0.3) with a 10 Hz DC blocker |
| Foldback's shape | triangle fold; sine fold |
| Clip | hard at ±1 |
| Amount's drive (the shapers) | 0 to +36 dB linear in dB; 1 to 63.1 linear in gain |
| Make-up | none; 1/g; 1/√g |
| Decimate's hold | (2^(0.8 A) − 1) / 48 kHz in seconds, so every sample passes at 0 and 188 Hz at 10; round(2^(0.8 A)) whole host samples |
| Bitcrush | 16 − 1.5 A bits, continuous or whole; mid-tread, floor or mid-rise |
| Where the crushers run | inside the oversampler; at the host rate |
| Oversampling | 4×; 2×; 1× |
| Dry/Wet | mixed inside; at the host rate, the dry unaligned or delayed by round(latency); linear or equal power |
| The switch | a 10 ms crossfade; skip |
| Knob ramps | Amount and Dry/Wet as 10 ms linear ramps at host samples (each host sample's value held over its oversampled samples); steps |

The 36 dB, the 0.8 octaves per unit and the 1.5 bits per unit are placeholders for the demo to measure (DS5, DS8, DS9). The questions below compare laws and mechanisms, which the placeholders don't change.

The tests, [distortion_candidates_test.cpp](../../tests/dsp/effects/distortion_candidates_test.cpp) (9 cases), pin each shape and law to its definition and check:
- Dry/Wet 0 at the host rate is the input to the bit, delayed by 4 samples when aligned, and inside it is the `Oversampler`'s round trip to the bit.
- Clip and Decimate at Amount 0 are the round trip to the bit, and Bitcrush at 0 is within a 16-bit step of it.
- Silence gives exact silence for every type and setting, except mid-rise, whose silence is DC.
- Truncation's DC is −½ a step on a sine, and mid-tread's is under 1% of a step.
- Off is the input to the bit, skip switched on is a fresh processor from that sample, and a crossfade gives the input to the bit after its fade.
- **Every setting and type is bit for bit the same at host blocks 1, 37 and 4096**, with a switch and a knob move inside.
- Nothing allocates, and the lifecycle contract holds.

[distortion_report.cpp](../../tests/dsp/effects/distortion_report.cpp) (`[distortion-report]`, about 25 s in relwithdebinfo) prints the tables below. All renders are at 48 kHz, wet, with the decibel law and 4× unless a table says otherwise.

## What they measured

### 1. The shapes: THD against Amount

THD of a 220 Hz sine at −6 dBFS (harmonics to 80), the 2nd harmonic re the fundamental, and the DC, at Amount 3:

| Shape | 0 | 0.3 | 1 | 2 | 3 | 5 | 7.5 | 10 | H2 at 3 | DC at 3 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Overdrive tanh | 1.96% | 2.48% | 4.18% | 8.31% | 14.7% | 30.0% | 41.4% | 45.8% | −181 dB | 0 |
| Overdrive cubic | 0.95% | 1.23% | 2.27% | 5.69% | 15.6% | 33.4% | 42.9% | 46.4% | −185 | 0 |
| Overdrive asymmetric | 6.80% | 7.58% | 9.60% | 13.1% | 17.7% | 30.5% | 41.5% | 45.9% | **−19.0** | 0 (blocked) |
| Foldback triangle | 0 | 0 | 0 | 11.6% | 70.9% | 196% | 280% | 455% | −169 | 0 |
| Foldback sine | 2.67% | 3.47% | 6.46% | 17.0% | 59.8% | 181% | 295% | 442% | −176 | 0 |
| Clip | 0 | 0 | 0 | 5.49% | 19.6% | 35.3% | 43.6% | 46.6% | −181 | 0 |

- **The three Overdrives converge at high Amounts.** Driven hard, every curve becomes a square wave (THD → 48%). They differ at low Amounts, where the manual's "warmth" is. tanh is already 2% distorted at Amount 0, because at −6 dBFS the signal sits on its knee. The cubic is half that, and the asymmetric shape is 6.8%, with an H2 of −19 dB.
- **Clip and the triangle fold are exactly linear below the threshold**, which a −6 dBFS sine reaches at a drive of +6 dB: Amount 1.67 under the decibel law. A fold's THD passes 100% because the fundamental shrinks as the folds multiply.
- **Only the asymmetric shape makes even harmonics.** Its DC is removed by its blocker.

### 2. Amount's law: where the knob bites

The Amount at which the same signal's THD first reaches 1%, 10% and 30%, and the THD at the tutorial's Amount 0.3:

| Shape | Law | 1% | 10% | 30% | THD at 0.3 |
|---|---|---:|---:|---:|---:|
| Overdrive tanh | dB | 0 | 2.30 | 5.05 | 2.48% |
| Overdrive tanh | linear | 0 | 0.30 | 1.15 | 11.5% |
| Overdrive cubic | dB | 0.10 | 2.60 | 4.50 | 1.23% |
| Overdrive cubic | linear | 0.05 | 0.35 | 0.90 | 9.83% |
| Foldback triangle | dB | 1.75 | 2.00 | 2.45 | 0 |
| Foldback triangle | linear | 0.20 | 0.25 | 0.30 | 36.1% |
| Clip | dB | 1.75 | 2.30 | 4.15 | 0 |
| Clip | linear | 0.20 | 0.30 | 0.75 | 13.8% |

**The linear law spends 90% of the knob above 30% THD**: tanh reaches 30% at Amount 1.15. The decibel law spreads the same range over half the knob, from 10% at 2.3 to 30% at 5.05. "A low amount will produce a soft distortion… high amounts… a raw heavy distorted sound" describes a knob whose bottom is soft, which the decibel law has and the linear one doesn't. The tutorial's Amount 0.3 at 20% wet (a little grit) is 2.5% THD under it.

### 3. Level against Amount: the make-up

Output RMS re input, in dB, for a band-limited 110 Hz saw at full scale (one oscillator's level, [voice-architecture.md](voice-architecture.md)) and a 1 kHz sine at −12 dBFS, with the output's peak at Amount 10. The cubic and asymmetric rows are within 0.6 dB of tanh's.

| Shape | Make-up | Signal | 0 | 2.5 | 5 | 7.5 | 10 | Peak at 10 |
|---|---|---|---:|---:|---:|---:|---:|---:|
| Overdrive tanh | none | saw | −1.1 | +3.9 | +5.5 | +5.9 | +6.1 | 1.45 |
| Overdrive tanh | none | sine −12 | −0.1 | +8.0 | +13.1 | +14.5 | +14.9 | 1.28 |
| Overdrive tanh | 1/√g | saw | −1.1 | −0.6 | −3.5 | −7.6 | −11.9 | 0.18 |
| Overdrive tanh | 1/g | saw | −1.1 | −5.1 | −12.5 | −21.1 | −29.9 | 0.02 |
| Clip | none | saw | 0 | +4.8 | +5.7 | +6.0 | +6.1 | 1.45 |
| Clip | 1/g | saw | 0 | −4.2 | −12.3 | −21.0 | −29.9 | 0.02 |
| Foldback triangle | none | saw | 0 | +0.8 | +1.1 | +1.3 | +1.2 | 1.34 |
| Foldback triangle | none | sine −12 | 0 | +9.0 | +9.2 | +10.6 | +9.7 | 1.73 |
| Foldback sine | none | saw | +2.3 | +2.6 | +2.9 | +3.1 | +3.0 | 1.63 |

- **Without make-up, the shapers get louder by at most 6 dB on a full-scale saw**, and by 15 dB on a quiet sine, as a square wave of the same peak does.
- **1/g is unusable**: −30 dB at Amount 10. 1/√g is still −12 dB.
- **The peak passes 1** by up to 3.2 dB at Amount 10 without make-up. That is the downsampler's Gibbs overshoot on a near-square wave, not the curve. Nothing clips the output ([mixer.md](mixer.md): `OutputGuard` only replaces NaN and inf), so this is a level for the effects after it to take.

### 4. Aliasing against oversampling

The non-harmonic power below 20 kHz re the harmonics, in dB, for a 2.5 kHz sine at −6 dBFS. Its 9th harmonic is past the host's Nyquist.

| Type | Amount | 1× | 2× | 4× |
|---|---:|---:|---:|---:|
| Overdrive tanh | 3 | −87.7 | −145.8 | −145.9 |
| Overdrive tanh | 5 | −45.3 | −105.6 | **−130.2** |
| Overdrive tanh | 10 | −17.6 | −27.4 | −44.1 |
| Overdrive cubic | 5 | −42.7 | −61.7 | −82.0 |
| Overdrive asymmetric | 5 | −43.2 | −107.6 | −123.1 |
| Foldback triangle | 5 | −19.6 | −32.9 | −44.7 |
| Foldback triangle | 10 | +5.0 | +2.7 | −18.0 |
| Foldback sine | 5 | −66.9 | −131.2 | −131.3 |
| Foldback sine | 10 | +4.5 | +2.2 | −75.7 |
| Clip | 5 | −33.4 | −44.1 | −57.2 |
| Clip | 10 | −16.6 | −25.0 | −39.4 |
| Bitcrush | 5 | −47.5 | −51.3 | −54.3 |
| Bitcrush | 10 (1 bit) | +22.8 | +22.8 | +13.6 |

(Decimate isn't in this table: its images are the effect. See 6.)

- **4× is what the smooth shapes need.** tanh at Amount 5 goes from −45 dB at 1× to −130 at 4×, and the sine fold at 10 from +4.5 to −76.
- **The shapes with corners alias even at 4×**: Clip at −39 to −57 dB, and the triangle fold at −18 to −45. Their harmonics fall as 1/k², so each doubling of the rate buys only about 12 dB. Antiderivative anti-aliasing (ADAA, Parker et al. 2016) is the standard remedy, at roughly two shape evaluations a sample. It wasn't prototyped here, and it stays an option for Phase 2 or 3.
- **At high drive every shape is a near-square**, and 4× leaves −40 to −44 dB. That is the manual's "minimize", not remove.

### 5. Dry/Wet: where the mix happens

The response at 50% of Clip at Amount 0 to a sine at 0.1 (linear there, so the wet path is the oversampler's round trip). Magnitude in dB re the input:

| Placement | Law | 1 kHz | 5 kHz | 10 kHz | 15 kHz | 20 kHz | Deepest dip below 20 kHz |
|---|---|---:|---:|---:|---:|---:|---:|
| **inside** | linear | 0.00 | 0.00 | 0.00 | 0.00 | 0.00 | none (0.0) |
| inside | equal power | +3.01 | +3.01 | +3.01 | +3.01 | +3.01 | none |
| host, unaligned | linear | −0.35 | −17.1 | −0.08 | −12.3 | −21.2 | **−65.8 at 5.48 kHz** |
| host, delayed 4 | linear | 0.00 | −0.06 | −0.66 | −5.76 | −0.86 | −19.6 at 17.6 kHz |

- **Mixing inside is flat to 0.00 dB.** The unaligned dry makes a comb filter, with its first notch at 5.48 kHz, as the theory predicts. Delaying by 4 samples leaves a −19.6 dB notch at 17.6 kHz from the remaining 0.3 of a sample and the halfband's phase.
- **Equal power is 3 dB too loud at 50%** on a signal correlated with its input, which a distortion's always is.
- Inside costs nothing extra (CPU below). The price is that a Dry/Wet of 0 is the round trip, not the input to the bit: flat to 10⁻⁴ dB and 4.3 samples late, as the effect's wet path is.

### 6. Decimate: the clock

The hold rate in Hz under the two clocks:

| Amount | seconds, any rate | whole samples at 44.1 kHz | at 48 kHz | at 96 kHz |
|---:|---:|---:|---:|---:|
| 1 | 64,769 | 22,050 | 24,000 | 48,000 |
| 2 | 23,629 | 14,700 | 16,000 | 32,000 |
| 3 | 11,220 | 8,820 | 9,600 | 19,200 |
| 5 | 3,200 | 2,756 | 3,000 | 6,000 |
| 7.5 | 762 | 689 | 750 | 1,500 |
| 10 | 188 | 172 | 188 | 375 |

The hold's jitter: for a 1 kHz sine, the power below 20 kHz that isn't at an image k·R ± f, re the images, in dB:

| Amount | hold rate (seconds / samples) | seconds, 4× | seconds, 1× | whole samples, 4× | whole samples, 1× |
|---:|---:|---:|---:|---:|---:|
| 3 | 11,220 / 9,600 | −35.9 | −22.0 | −107.7 | −106.8 |
| 4 | 5,861 / 5,333 | −32.4 | −19.6 | −100.8 | −100.4 |
| 6 | 1,787 / 1,714 | −31.3 | −18.9 | −90.1 | −90.1 |
| 7 | 1,010 / 980 | −40.9 | −28.5 | −88.0 | −88.1 |

- **Whole samples tie the sound to the host rate**: Amount 10 is 172 Hz at 44.1 kHz and 375 Hz at 96 kHz. They also make the knob's first unit jump from no effect to half the rate. The developer's v3 engine is meant to sound the same at every rate ([filters.md](filters.md), F14).
- **A hold in seconds jitters**, by −19 to −29 dB at the host rate. **At 4× the jitter is 12–14 dB lower** (−31 to −41 dB), because the hold's edges fall on a grid four times finer. It is an inharmonic grain under a sound that is already inharmonic by design. A band-limited S&H (the hold's steps placed by minBLEP, as the oscillators' are) would remove it. That is an option for later.
- Whole-sample holds are jitter-free at either rate, and their residue is the measurement's floor.

### 7. Bitcrush: the quantiser and where it runs

The DC under a 441 Hz sine at −6 dBFS, and under silence, at the host rate, in steps of 1/L:

| Quantiser | Amount 4 (10 bits) | 8 (4 bits) | 10 (1 bit) | silence at 8 |
|---|---:|---:|---:|---:|
| **mid-tread (round)** | 0.043 | 0.001 | 0.000 | 0 |
| floor (truncate) | −0.457 | −0.499 | −0.500 | 0 |
| mid-rise | 0.043 | 0.001 | 0.000 | **+0.500** |

**Truncation adds half a step of DC under every signal**, which at 4 bits is −24 dBFS of DC. That is most likely what v1.20's "Fixed DC offset in bitcrush distortion" was. Mid-rise turns silence into DC. Mid-tread has neither.

The non-harmonic power below 20 kHz re the harmonics (a 1 kHz sine at −6 dBFS), in dB:

| Amount | bits | inside 4× | at the host rate |
|---:|---:|---:|---:|
| 2 | 13.0 | −80.6 | −74.9 |
| 5 | 8.5 | −53.2 | −47.5 |
| 8 | 4.0 | −37.4 | −25.6 |
| 9.5 | 1.75 | −32.0 | −19.4 |

**Inside, the in-band noise and aliasing are 6–13 dB lower**: 6 dB (10·log₁₀ 4) where the error is noise, more at few bits, where it is aliased harmonics. At the host rate the crusher is the classic lo-fi one, aliasing included. The manual's "uses 4x oversampling to minimize aliasing artifacts" is said of the effect as a whole (DS10).

### 8. A knob step at a sample

The click, as the energy above 1 kHz re a unit step's (filters.md's measure), of a step of Amount 2 → 6 (or Dry/Wet 0 → 100%) on a constant input of 0.3. The output is then constant on both sides, so only the transition is heard. "Output step" is the size of the change.

| Type | Step | output step | stepped | 32-sample ramp | 10 ms ramp |
|---|---|---:|---:|---:|---:|
| Overdrive tanh | Amount 2 → 6 | 0.402 | −8.1 | −16.9 | **−43.4** |
| Overdrive cubic | Amount 2 → 6 | 0.361 | −9.0 | −13.6 | −41.5 |
| Overdrive asymmetric | Amount 2 → 6 | 0.017 | −12.5 | −21.0 | −47.0 |
| Foldback triangle | Amount 2 → 6 | −1.080 | +0.5 | +1.3 | −19.6 |
| Foldback sine | Amount 2 → 6 | −1.461 | +3.1 | +2.3 | −23.9 |
| Clip | Amount 2 → 6 | 0.313 | −10.3 | −12.5 | −34.0 |
| Clip | Dry/Wet 0 → 100% at Amount 6 | 0.700 | −3.3 | −18.2 | −41.3 |
| Bitcrush | Amount 2 → 6 | −0.003 | −50.1 | −46.4 | −35.0 |

- **A 10 ms ramp takes the shapers' and Dry/Wet's clicks down by 24–38 dB**, as it does for every other knob ([parameter-smoothing.md](parameter-smoothing.md)).
- **Foldback stays at −20 to −24 dB.** A moving drive sweeps the output through every fold in between, so the output itself swings fast. That is the fold's nature, and a longer ramp only slows it.
- **Bitcrush's ramp is worse than its step**: on its way, the level crosses several quantiser steps, each a small step of its own. On a real signal the steps are buried in the quantisation noise.
- **The 32-sample ramp is the global modulation grid's** (M1.5). It is a modulation's interpolation, not a knob's ramp, and the table shows why the knob needs the 10 ms one.

### 9. The switch

The click at a toggle. For the sine, it is measured on the difference from a 50 ms crossfade of the two steady outputs. At Amount 0 the effect's own output has little above 1 kHz, so the toggle's transient dominates. For the constant input it is the plain measure.

| Input | Amount | Switching | on → off | off → on |
|---|---:|---|---:|---:|
| 110 Hz sine, −6 dBFS | 0 | skip | −29.2 | −4.8 |
| 110 Hz sine, −6 dBFS | 0 | **10 ms crossfade** | **−69.0** | **−46.8** |
| constant 0.3 | 0 | skip | −41.2 | −9.0 |
| constant 0.3 | 0 | 10 ms crossfade | −79.4 | −50.4 |
| constant 0.3 | 2 | skip | −10.6 | −4.8 |
| constant 0.3 | 2 | 10 ms crossfade | −48.7 | −42.8 |
| constant 0.3 | 6 | skip | −3.1 | −1.0 |
| constant 0.3 | 6 | 10 ms crossfade | −41.3 | −38.5 |

- **Skipping clicks even where the effect changes nothing.** At Amount 0, switching off jumps the output 4.3 samples earlier (−29 dB on the sine), and switching on starts the halfbands from zero (−4.8 dB).
- **The crossfade takes both down by 38–42 dB**, including at Amount 6, where the sound itself changes.
- The crossfade costs the effect's CPU for 10 ms after a switch-off, and nothing once it has faded out (CPU below).

### 10. Silence

The time from the input's end to exact zero at the output, with no flush-to-zero, at Amount 5:

| Type | 4× | 1× |
|---|---:|---:|
| Overdrive tanh, cubic; Clip | 31.8 ms | 0 |
| Overdrive asymmetric | **1,372 ms** | 1,372 ms |
| Foldback triangle, sine | 31.0, 32.0 ms | 0 |
| Decimate | 30.2 ms | 0 |
| Bitcrush | 28.8 ms | 0 |

The memoryless shapes are silent as soon as the halfbands are, in 29–32 ms, since their states are flushed below FLT_MIN on a 64-sample grid (oversampling.md; once a block when this was measured). **The asymmetric shape's DC blocker keeps a decaying tail for 1.4 s**. It would hold up the engine's "the effects are at rest" check (M1.8) for that long after every note.

### CPU

A stereo 512-sample block at 48 kHz, a 110 Hz saw at full scale, Amount 5, wet, in relwithdebinfo on the M1 Ultra, the median of three runs ([baselines.md](../performance/baselines.md)). "% of a core" is the block's time over its 10.67 ms.

| Candidate | µs / block | % of a core |
|---|---:|---:|
| The `Oversampler`'s 4× round trip alone | 27.9 | 0.26 |
| **Overdrive tanh, 4×** | **49.2** | **0.46** |
| Overdrive cubic, 4× | 41.0 | 0.38 |
| Overdrive asymmetric, 4× | 52.4 | 0.49 |
| **Foldback triangle, 4×** | 40.2 | 0.38 |
| Foldback sine, 4× | 49.2 | 0.46 |
| **Clip, 4×** | 38.5 | 0.36 |
| **Decimate, 4×** | 47.7 | 0.45 |
| **Bitcrush, 4×** | 40.7 | 0.38 |
| Overdrive, 2× | 30.0 | 0.28 |
| Overdrive, 1× | 9.0 | 0.08 |
| Decimate at the host rate | 8.7 | 0.08 |
| Bitcrush at the host rate | 5.8 | 0.05 |
| Overdrive, mixed at the host rate (delayed) | 49.9 | 0.47 |
| Overdrive, equal-power mix | 48.8 | 0.46 |
| Overdrive, 4×, an Amount ramp every block | 47.2 | 0.44 |
| Off (skip) / off (crossfade finished) | 0.06 / 0.07 | 0.00 |

- **The round trip is 57–72% of the cost at 4×.** The shapes add 11–24 µs: tanh 21, the sine fold's `std::sin` 21, Decimate's per-sample clock 20. The prototype is scalar, recomputes the per-sample laws, and runs Decimate's clock in double.
- **The whole effect at 4× is under half a percent of a core.** The global voice cost is far larger, so 4× isn't worth trading away.
- **Off costs nothing measurable**, as the manual says.

## Recommendations

*Stage 1's recommendations, as written. Where only the demo can settle a question, the recommendation is the working hypothesis, and the measurement is what makes it the safer default. Chosen by the project owner on 2026-11-28, every one ([The decision](#the-decision)).*

| # | Question | Recommendation | Why | Alternatives | Settled by |
|---|---|---|---|---|---|
| 1 | **The types** | **The five in the menu's order**, behind one interface (a registry of shapes, one function per type), so Phase 2 can add types; persisted by key (M1.9), `"overdrive"`, `"foldback"`, `"clip"`, `"decimate"`, `"bitcrush"`. | The manual and the template agree on the order (k/4). A registry is CLAUDE.md's rule for Phase 2. | A switch over an enum (no Phase 2 hook). | DS1 |
| 2 | **Overdrive** | **tanh(g·x)** (the library's `fastTanh`): symmetric, no state. | Soft from the bottom (2% THD at Amount 0 on a −6 dBFS sine, 2.5% at the tutorial's 0.3), the cleanest at 4× (−130 dB at Amount 5, against the cubic's −82), and memoryless, so it is silent with the halfbands (32 ms, against the asymmetric blocker's 1.4 s). | The cubic: 17% cheaper, but 48 dB more aliasing at Amount 5. Asymmetric: even harmonics (H2 −19 dB) for the manual's "tube", but a DC blocker, a 1.4 s tail and +7% CPU. The shape stays one function, so M1.13 can switch. | DS4, DS12 |
| 3 | **Foldback** | **The triangle fold**: linear below ±1, reflected beyond. | It is what "foldback" names, and it is linear below the threshold, as Clip is, so the two read as one family on the knob (0% THD to Amount 1.75). | The sine fold: 58–87 dB less aliasing at 4× and no corners, but never linear (2.7% THD at Amount 0, +2.3 dB louder), and `std::sin` costs +22%. If aliasing weighs more than the name, choose it. ADAA for the triangle, later. | DS7 |
| 4 | **Clip** | **Hard at ±1** after the drive. | The only reading of "Clip". It aliases at −39 to −57 dB at 4×: ADAA is the later remedy. | — | — |
| 5 | **Amount's drive law** (the shapers) | **Linear in dB, 0 to +36 dB** (36 a placeholder). Amount plus its modulation is clamped to 0–10 before the law (M1.5). | The decibel law spreads 10–30% THD over Amount 2.3–5 and keeps the bottom soft. The linear law puts 90% of the knob past 30%. | Linear in gain. | DS5 |
| 6 | **Make-up** | **None**: the curve's output as it is. | Loudness rises by at most 6 dB on a full-scale saw, and peaks stay at the curve's ±1 (1.45 after the downsampler's overshoot). 1/g loses 30 dB at Amount 10, 1/√g 12 dB. | 1/g, 1/√g; an RMS-tracking make-up (adaptive, not measured). | DS6 |
| 7 | **Decimate** | **A sample-and-hold whose hold is set in seconds**, (2^(0.8 A) − 1) / 48 kHz (a placeholder), **run inside the 4× domain**, its clock shared by both channels. Every sample passes at Amount 0. | The same sound at every host rate and a continuous knob. At 4× the hold's jitter is 12–14 dB lower than at the host rate (−31 to −41 dB). | Whole host samples: jitter-free, but tied to the host rate (172 Hz against 375 Hz at Amount 10) and jumping at the first unit. A minBLEP S&H, later. | DS8, DS10 |
| 8 | **Bitcrush** | **A mid-tread quantiser, 16 − 1.5 A bits** (a placeholder), **continuous**, **inside the 4× domain**. | Mid-tread adds no DC and keeps silence silent: the v1.20 fix. Inside cuts in-band noise and aliasing by 6–13 dB. Continuous bits sweep without steps. | Floor (½ a step of DC); mid-rise (silence becomes DC); whole bits; at the host rate (classic lo-fi aliasing, 5.8 µs). | DS9, DS10 |
| 9 | **Oversampling** | **4× for every type**, through the library's `Oversampler` (latency 4.30 samples). | The manual's. tanh at Amount 5: −45 dB at 1×, −130 at 4×. The whole effect costs 0.46% of a core. | 2× (−106 dB, 39% cheaper). | DS10 |
| 10 | **Dry/Wet** | **Mixed inside the oversampled domain, linear**: (1 − w)·x + w·s. Its knob shows 0–100% (the template). | Flat to 0.00 dB at 50%, against a −66 dB notch at 5.5 kHz unaligned and −20 dB at 17.6 kHz delayed. Linear keeps a correlated mix's level; equal power is +3 dB. No extra cost. | At the host rate, unaligned or delayed; equal power. | DS3 |
| 11 | **Knob ramps** | **Amount and Dry/Wet as 10 ms linear ramps at host samples**, each host sample's value held over its four oversampled samples. Amount's global modulation is added on the 32-sample grid, as M1.5 decided. | A 10 ms ramp takes clicks down by 24–38 dB, like every other knob. Holding per host sample keeps the output independent of the block. | Steps (−3 to −10 dB clicks); per-oversampled-sample ramps (4× the reads, no audible gain). | — |
| 12 | **The switch** | **A 10 ms linear crossfade** between the input and the effect. Once faded out the effect stops and is reset; switched on, it starts fresh and fades in. | Skipping clicks even at Amount 0 (−4.8 dB switching on, from the halfbands' start and the 4.3-sample jump); the fade takes it to −47 dB. Off costs nothing. | Skip at the sample. | DS11 |
| 13 | **Stereo** | **Two channels, the same settings**, processed independently; Decimate's clock shared. A mono input stays mono. | "Full stereo" (p. 6), and a shared clock keeps the image. | Independent clocks (a wider, unstable image). | DS13 |

### What the library needs (stage 2)

- **A new `effects` area** in `libs/dsp`, namespace `anoesis::dsp::effects`:
  - `effects/waveshapers.hpp`: the decided shapes and laws as pure `float` functions, reusable by Phase 2 and the Rack module;
  - `effects/distortion.hpp`: `Distortion`, a `BlockProcessor` (prepare, reset, process), stereo, with its own `Oversampler` at 4×, the knobs as `LinearSmoother`s, the on/off switch and its crossfade, and `latencySamples()`.
- **Types behind a registry** (recommendation 1), placed by their enum values and checked by `static_assert`s, as the arpeggiator's modes are.
- **Tests first:**
  - bit for bit the prototype in its decided settings at host blocks 1, 37 and 4096, with no allocation;
  - the lifecycle contract;
  - silence gives silence;
  - every type's shape and law to its definition;
  - the decided rows of tables 4, 5, 8 and 9 as bounds;
  - deliberate breaks (a mix outside the domain, truncation, skipped ramps, a hold in samples), each caught.
- **CPU:** the per-sample laws computed once per host sample (as the prototype does), and Decimate's clock in a 32.32 fixed-point phase, not a double, as the LFO's ([lfos.md](lfos.md)).

### What this pushes on

- **M1.7 task 8 (the chain):**
  - each effect's oversampler adds its own latency: 4.30 samples here, then 3.18 for each of the phaser and the chorus, 10.7 samples (0.22 ms) in all if each has its own;
  - whether neighbours share one oversampled domain, and whether the plugin reports the latency, is task 8's question;
  - every effect's switch is a crossfade (recommendation 12), so a switched effect's latency doesn't jump.
- **M1.8 (the engine):**
  - the engine sets Amount from its knob plus the global modulation (`Target::distortionAmount`) on the 32-sample grid, clamped to 0–10 (M1.5);
  - its "the effects are at rest" check reads the distortion's `isAtRest()`, the `Oversampler`'s;
  - v3's oversampling options multiply the 4× (F10).
- **M1.9 (the parameters):**
  - **Type**, the five in the menu's order, persisted by key. **Recommended: an automatable choice with a fixed capacity**, Phase 2's types appended after the five so recorded automation never moves, as the arpeggiator's Mode (a performance control: the manual's "dragging the type display up and down"). The alternative is M1.5's rule for its menus: preset state by key, not automatable;
  - **Amount** 0–10, linear, CC 93;
  - **Dry/Wet** 0–100%, CC 94;
  - **on/off**, automatable, switched at its sample;
  - the defaults come from the init patch (M1.10).
- **M1.10 (presets):** the four parameters are saved, Type by key; the panel's Copy and Paste carry Type, Amount and Dry/Wet, not the on/off checkbox, as the arpeggiator's do (AR20 asks).
- **M1.11 (the panel):** the checkbox on the LCD; the Type display (an arrow, or drag up and down: p. 22); the Amount and Dry/Wet knobs.
- **R1 (the Rack module):** a stereo audio in and out (±5 V scaled to ±1), Type as a switch, Amount and Dry/Wet with CV inputs (0–10 V to 0–10 and 0–100%), all from `libs/dsp`. Rack calls once per sample, so the module processes the 4× domain one host sample at a time: the per-host-sample hold of the knobs (recommendation 11) already fits that.
- **Phase 2 and 3:** ADAA for Clip and the triangle fold; a minBLEP sample-and-hold for Decimate; the sine fold as a type of its own.

## The decision

Chosen by the project owner on 2026-11-28: every recommendation and the hand-offs (Decisions log).

- **The types:** the five in the menu's order behind a registry, persisted by key.
- **The shapes:** Overdrive tanh, Foldback the triangle fold, Clip hard at ±1.
- **Amount:** a drive linear in dB, 0 to +36 dB (a placeholder for DS5), with no make-up. Amount plus its modulation is clamped to 0–10 before the law.
- **Decimate:** a hold in seconds, (2^(0.8 A) − 1) / 48 kHz (a placeholder for DS8), its clock shared by both channels.
- **Bitcrush:** a mid-tread quantiser with continuous bits, 16 − 1.5 A (a placeholder for DS9).
- **Oversampling:** every type at 4×.
- **Dry/Wet:** mixed inside the oversampled domain, linear, shown 0–100%.
- **Ramps:** Amount and Dry/Wet as 10 ms linear ramps at host samples.
- **The switch:** a 10 ms crossfade; faded out, the effect stops and is reset.
- **Stereo:** both channels the same settings, processed independently.
- **The library:** a new `anoesis::dsp::effects`, with `effects/waveshapers.hpp` and `effects/distortion.hpp`.
- **The hand-offs** to task 8, M1.8, M1.9 (Type an automatable choice with a fixed capacity), M1.10, M1.11 and R1, as listed above.

## As built

*Amended 2026-12-03 (M1.7 task 8, [effects-chain.md](effects-chain.md#as-built)): The `Oversampler`'s states are flushed every 64 host samples counted from the start (`flushGridSamples`), not once a block. Once a block, a decay to silence depended on the host's blocks below FLT_MIN; the chain's stage-1 test found it. The prototype changed with the library, so the bit-for-bit tests still hold; no table moved.*

Stage 2 (2026-11-28) built the decision in `libs/dsp`, bit for bit the prototype's decided settings (`Settings{}` in [distortion_candidates.hpp](../../tests/dsp/effects/distortion_candidates.hpp)).

### The structure

- [waveshapers.hpp](../../libs/dsp/include/anoesis/dsp/effects/waveshapers.hpp): the decided shapes and laws as pure `float` functions: `overdrive()` (tanh), `foldback()` (the triangle fold), `hardClip()`, `quantise()` (mid-tread); `distortionDrive()` (0 to `maxDriveDb` = 36 dB, linear in dB), `bitcrushLevels()` (2^(15 − 1.5 A), at least 1), `decimateHoldSeconds()`. A measurement of DS5, DS8 or DS9 changes a constant here.
- [distortion.hpp](../../libs/dsp/include/anoesis/dsp/effects/distortion.hpp): `DistortionType` in the menu's order and its registry (`distortionTypeEntries`, each row with its key and its `DistortionKind`: shaper, sample-and-hold, quantiser), placed by enum value and checked by a `static_assert`, as the arpeggiator's modes are. Then `Distortion`, a `BlockProcessor`:
  - `setType()`, `setAmount()` (0–10, clamped), `setDryWet()` (0–1, clamped), each with an `…Immediately()` form for preset loads;
  - `setEnabled()` (a 10 ms crossfade) and `setEnabledImmediately()`;
  - `latencySamples()` (4.30 at 4×) and `isAtRest()`: off and faded out, or the halfbands' states and Decimate's held samples all exactly zero (M1.8's check).
- [distortion.cpp](../../libs/dsp/src/distortion.cpp): `process()` reads the three ramps once per host sample, upsamples, runs one loop per type (a template instantiated per `DistortionType`, so each shape inlines), mixes inside, downsamples, and crossfades with the input. A Phase 2 type is an enum value appended after the five, a row, and a case in that dispatch.

### What differs from the prototype, and why

- **Decimate's clock is a 32.32 fixed-point phase in oversampled samples**, not a double, as "What the library needs" asked: a single-precision FPU (STM32) has no fast double. The prototype was moved to the same clock first, and the report's tables were unchanged to the printed digit.
- **No settings:** the library has only the decided path. The prototype's other candidates stay in `tests/` as the evidence, and as the deliberate breaks below.
- **The make-up multiply is gone** (none is ×1, exact), so the shapers' loops are one multiply shorter.
- **A Type change takes effect at its sample with no crossfade**, as in the prototype: the decision didn't ask for one. It is a click like any abrupt change of sound. A menu choice made while playing is M1.9's question (Type as an automatable choice).
- **The ramps stop where a fade-out ends** (fixed 2026-11-29, found by the chorus's stage 2: [chorus.md](chorus.md#what-differs-from-the-prototype-and-why)). Amount and Dry/Wet ran on to the end of the host's block in which the switch-off's fade ended, and then stood still while off. A knob moved during the fade therefore resumed, when the effect was switched on again, from a point that depended on the blocks. Both the library and the prototype now hold them from the fade's last sample above 0. The output there is the input either way, the report is unchanged, and [distortion_test.cpp](../../tests/dsp/effects/distortion_test.cpp) has the case.

### Tests (stage 2)

[distortion_test.cpp](../../tests/dsp/effects/distortion_test.cpp) (11 cases):
- **The registry:** the five keys in the menu's order, the kinds, and an out-of-range value reading Overdrive's row.
- **The shapes and laws are the prototype's to the bit**, over 8,001 inputs and 1,001 Amounts.
- **Bit for bit the prototype's decided settings at host blocks 1, 37 and 4096**, for every type at Amounts 0, 3 and 10. A script of events runs through each: Amount and Dry/Wet moves (one past 10 and one below 0, so the clamps are exercised), and a switch off and on again.
- **13 deliberate breaks, every one told apart:** the cubic, the sine fold, a gain-linear drive, a make-up, truncation, whole bits, Bitcrush at the host rate, a hold in samples, 2×, the mix at the host rate, equal power, skipped ramps, and a skip switch. Under each, the prototype differs from the library, so the bit-for-bit test would catch it.
- **Off** is the input to the bit and at rest. **Silence** after a loud passage is exact zero within 40 ms, and the effect then reports itself at rest.
- **The clamps:** Amount 25 and Dry/Wet 3 render as 10 and 1, and −5 and −1 as 0 and 0. The latency is 4.30 samples.
- **A mono input stays mono.**
- **No allocation**, through knob moves, a type change and the switch both ways.
- **The lifecycle contract.**

All pass in debug and relwithdebinfo.

### CPU (stage 2)

The same benchmark (a stereo 512-sample block at 48 kHz, a 110 Hz saw, Amount 5, wet), the median of three runs, with the prototype's rows from the same runs:

| Type, 4× | the library, µs | the prototype, µs | change |
|---|---:|---:|---:|
| Overdrive | 42.3 | 48.4 | −13% |
| Foldback | 35.8 | 39.9 | −10% |
| Clip | 34.7 | 36.8 | −6% |
| Decimate | 35.4 | 41.5 | −15% |
| Bitcrush | 33.4 | 41.1 | −19% |
| Off | 0.06 | 0.06 | — |

The round trip alone is 28.7 µs in these runs, so the shapes now add 4.5–13.6 µs a block. The gains come from the per-type loops (no switch per sample) and the integer clock. Every type at 4× is under 0.4% of a core, stereo.

## Tests

- [tests/dsp/effects/distortion_test.cpp](../../tests/dsp/effects/distortion_test.cpp): the library's `Distortion`, bit for bit the prototype's decided settings, and the deliberate breaks (11 cases; [As built](#tests-stage-2)).
- [tests/dsp/effects/distortion_candidates_test.cpp](../../tests/dsp/effects/distortion_candidates_test.cpp): the candidates' shapes, laws, ends, silence, switch, block-size independence, allocation and lifecycle (9 cases).
- [tests/dsp/effects/distortion_report.cpp](../../tests/dsp/effects/distortion_report.cpp): every table above (`[distortion-report]`, hidden).
- [tests/dsp/benchmarks/distortion_benchmark.cpp](../../tests/dsp/benchmarks/distortion_benchmark.cpp): both CPU tables (`tools/bench.sh "[distortion]"`).

## References

- U. Zölzer (ed.), *DAFX: Digital Audio Effects*, 2nd ed., Wiley, 2011, ch. 4 (nonlinear processing).
- J. Pakarinen and D. T. Yeh, "A review of digital techniques for modeling vacuum-tube guitar amplifiers", *Computer Music Journal* 33(2), 2009.
- J. D. Parker, V. Zavalishin and E. Le Bivic, "Reducing the aliasing of nonlinear waveshaping using continuous-time convolution", DAFx-16, 2016 (antiderivative anti-aliasing).
- F. Esqueda, V. Välimäki and S. Bilbao, "Aliasing reduction in soft-clipping algorithms", EUSIPCO 2015.
- F. Esqueda, H. Pöntynen, J. D. Parker and S. Bilbao, "Virtual analog models of the Lockhart and Serge wavefolders", *Applied Sciences* 7(12), 2017.
- B. Widrow and I. Kollár, *Quantization Noise*, Cambridge University Press, 2008.
- S. P. Lipshitz, R. A. Wannamaker and J. Vanderkooy, "Quantization and dither: a theoretical survey", *JAES* 40(5), 1992.
- LennarDigital, *Sylenth1 User Manual* v2.5, 2015, pp. 6, 20, 22–23, 31; the [changelog](https://lennardigital.com/sylenth1/whatsnew.php) and old news pages ([oldnews1](https://lennardigital.com/home/oldnews1.php), [oldnews2](https://www.lennardigital.com/home/oldnews2.php)).
