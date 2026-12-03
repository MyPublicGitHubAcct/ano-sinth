# The chorus/flanger: modulated delay lines, Dual Mode, feedback and 2× oversampling

The third master effect (M1.7 task 3). Sylenth1's chorus is a "4-Stage stereo chorus, with 2x oversampling, adjustable delay time, depth, rate and feedback for flanging effects" (manual p. 6). It has seven controls: Delay, Depth, Rate, Feedback, Dual Mode, Width and Dry/Wet (pp. 24–25).

This page covers:
- how a delay line whose delay moves makes a vibrato, a chorus or a flanger, and what feedback, Dual Mode and Width do;
- how to read a delay line between its samples while the read position moves, and why that is the reason a chorus runs at 2×;
- what is known about Sylenth1's chorus;
- what stage 1 prototyped and measured, and what it recommends.

**Stage 1 is done (2026-11-29), and the project owner chose every recommendation the same day** ([The decision](#the-decision)). **Stage 2 built it** ([As built](#as-built)): `anoesis::dsp::effects::Chorus`, over a reusable `effects::DelayLine`.

## Theory

### A moving delay: pitch, vibrato, chorus and flanger

A delay line returns its input τ seconds later: y(t) = x(t − τ). If τ moves, the output plays the input back faster or slower. The read position advances at 1 − dτ/dt of real time, so every frequency in the input is multiplied by

  f_out / f_in = 1 − dτ/dt.

This is the Doppler effect of a moving tape head.
- With a sine LFO, τ(t) = τ₀ + a·sin(2πf_L t), the pitch swings by ±2πf_L·a around the input's. For a = 5 ms at 5 Hz that is ±16%, about ±3 semitones.
- If the swing reaches 1 (2πf_L·a ≥ 1), the read position stands still and then runs backwards.

What the effect is called depends on what is mixed and how long the delay is:
- **Vibrato:** the moving delay alone, with no dry. The pitch moves and the level doesn't.
- **Chorus:** the moving delay mixed with the dry signal, at roughly 10–30 ms. The two copies differ slightly in pitch, and they beat: the sum swells and fades as their phase difference turns. Two or more delays moving out of step make a thicker chorus: the "group of singers" of the manual's description.
- **Flanger:** the same mix at a short delay, roughly 1–5 ms, usually with feedback. The delay is short enough that the beating is heard as a sweeping comb filter (next section).

### The comb filter, and feedback

Mixing a signal with a copy delayed by τ gives a **comb filter**: (x + x(t − τ))/2 is zero wherever the delay is half a cycle, at the odd multiples of 1/(2τ). At τ = 2 ms the notches are at 250, 750, 1250 Hz and so on, evenly spaced in Hz (a phaser's are spaced in octaves; [phaser.md](phaser.md)). Moving τ moves every notch, which is the flanging sweep.

**Feedback** writes the delayed output back into the line: w = x + k·y, y = w(t − τ). The wet path is then

  W = z^(−τ) / (1 − k·z^(−τ)).

- With k > 0 it peaks at every multiple of 1/τ (where the delay is a whole cycle), 1/(1 − k) high: +20 dB at k = 0.9. That includes DC, but the DC peak is one of the comb's peaks and as narrow as the others. A phaser's DC peak is wide, which is why the phaser needed a highpass in its loop and the comb doesn't.
- With k < 0 the peaks move to the odd multiples of 1/(2τ), halfway between, and the sound is hollower.
- The **mean power** of W over frequency is 1/(1 − k²), +7.2 dB at k = 0.9. A phaser's loop holds an allpass, and its mean doesn't move. A comb's mean rises with the feedback, so a compensation is a real question here: × (1 − k) puts the peaks at 0 dB, and × √(1 − k²) keeps the mean.
- The loop's delay is at least the Delay knob's 1 ms, so there is no delay-free loop to solve, unlike the phaser's.

### Reading between the samples: fractional delay

A moving τ is almost never a whole number of samples, so the line is read between its samples by an interpolator:
- **Linear interpolation** (two taps): (1 − f)·y₀ + f·y₁. At a fraction of a half it is a lowpass, |cos(ωT/2)|: −11.7 dB at 20 kHz at 48 kHz. At a whole sample it is flat.
- **Cubic Hermite (Catmull-Rom)** (four taps): a cubic through the two neighbours with slopes from the next ones out. Much flatter than linear, and it never boosts.
- **A windowed sinc** (many taps): as good as exact in the band, at a cost. Here it is a 32-tap Kaiser (β 10) sinc from a table of 1024 fractions, used as the reference.
- **Allpass interpolation**, common for fixed fractional delays, is unsuited to a moving one: its state was computed for the previous fraction, so it rings when the fraction moves.

The trouble with a moving delay is that **the fraction sweeps**. As the read position crosses samples, the interpolator's high-frequency loss goes from nothing (a whole sample) to its worst (half a sample) and back. The top of the spectrum is amplitude-modulated at the crossing rate, which is the classic dull, grainy digital chorus.

**At 2× the audio band is under half the line's Nyquist**, where the interpolators lose much less: linear's worst at 20 kHz goes from −11.7 to −2.0 dB. That is what oversampling buys a chorus. A delay line makes no harmonics, so aliasing isn't the reason.

### The LFO, and how smooth it must be

The pitch is the delay's derivative, so the LFO's own smoothness is audible. A sine evaluated on a coarse grid and interpolated linearly in between is a curve of straight segments, and its derivative, the pitch, is then a staircase. Over a segment of T samples the slope changes by up to a·ω²·T:
- for a = 5 ms at 27.5 Hz on a 32-sample grid at 48 kHz, that is up to 0.1, a 10% pitch step every 0.67 ms;
- evaluated every host sample, the steps are 32 times smaller.

The library's `Lfo` evaluates its curved rows on a 32-sample grid ([lfos.md](lfos.md)). That is fine for a filter's cutoff, but it is too coarse for a delay at the top of the chorus's rates (table 3).

### Several lines, and quadrature

Two lines whose LFOs are half a cycle apart move in opposite directions: when one goes sharp the other goes flat. Four lines a quarter cycle apart (0°, 90°, 180°, 270°, "quadrature") cover the cycle evenly, so some line is always moving fastest. That is the manual's Dual Mode: "four delay lines modulating in quadrature phase".

Summing two lines whose delays differ makes them beat. A sine through them swells and nulls. On average the sum keeps the power of an uncorrelated pair: (a + b)/√2 keeps the level, and (a + b)/2 loses 3 dB.

### Stereo: Width

As for the phaser, **Width** is a mid/side scale: L' = M + w·S and R' = M − w·S. On the wet alone it narrows the effect and keeps the dry as it came. On the whole output it narrows the input too.

## Sylenth1: what is known

The evidence is in the inventory, [The chorus: what is known](../reference/sylenth1-features.md#the-chorus-what-is-known), with questions CH1–CH15. In short:

- **The manual** (pp. 6, 9, 24–25, 30, 31):
  - "Just as a chorus is a group of singers, the chorus effect can make a single instrument sound like there are actually several instruments being played simultaneously. This adds thickness and warmth to the sound."
  - Delay: "The output of the chorus effect is a mix of the input signal and a delayed copy of it. The delay time is modulated by an LFO. With the Delay parameter you can set the **delay offset** in milliseconds. A higher delay will create a wider sound, but can also result in a muddy attack."
  - Depth "adjusts the sweep depth of the delayed sound. A Depth value of 0 means there is no modulation (only a constant delay), while a value of 10 means the modulation amount will be maximal."
  - Rate: "The modulation frequency can be set with the Rate knob."
  - Feedback "can be used to create flanging effects. When this knob is set to 0 there will be no feedback, while maximum feedback will occur when it's set to 10. To create flanger sounds set Delay to somewhere between 1 and 5 ms and add some feedback to it."
  - Dual Mode "adds another stage to the classic chorus effect, making it sound richer and thicker. **Each stage consists of two delay lines and two LFOs**, so in Dual Mode there are in total four delay lines modulating in quadrature phase."
  - Width: "Setting the width to 0 makes the effect mono, while setting it to 10 maximizes the stereo width."
  - Dry/Wet: "At value of 0 it will only let the input sound pass, while at a value of 10 you'll only hear the chorus effect."
  - The performance tips (p. 30): "If you are looking for a vibrato effect, you can also use the chorus instead of pitch modulation to do this. **Set the chorus Dry/Wet to 10, the Delay as small as possible and make sure Dual Mode is turned off.** This is a more CPU friendly solution."
  - The default CCs: Chorus Delay 65, Chorus Dry/Wet 66 (p. 31). The chorus is not among the modulation destinations (§6): it takes no modulation.
- **The changelog:** v1.20 (22 Feb 2007) "Added 4 stage chorus/flanger effect with 2x oversampling, adjustable delay time, depth, rate and feedback." No later line names the chorus. The phaser, by contrast, has six fixes.
- **The specification page:** "4-Stage stereo chorus, with 2x oversampling, adjustable delay time, depth, rate and feedback for flanging effects."
- **The third-party preset template** ([FXPSylenth1Preset.bt](https://github.com/perivar/AudioVSTToolbox/blob/master/PresetConverter/Assorted/FXPSylenth1Preset.bt) and its converter, Sylenth1Preset.cs):
  - Delay "1 -> 40" ms; Depth, Feedback, Width and Dry/Wet "0 -> 100";
  - Rate "0,01 -> 27,5" Hz. The converter prints it linearly under the comment "TODO: Fix Chorus Rate because the value to string method is not correct", so the ends are probably right and the law isn't linear;
  - Mode Single 0.0 or Dual 1.0 ("everything equal and above 0.5 is dual mode"), and an on/off switch.
- **A user (2020)**, on the phaser's rate following the tempo: "With the chorus the rate is independent the way it should be." So the chorus's Rate is in Hz and unsynced, as S2 decided.
- **A tutorial** (Attack Magazine, 2015), from the init patch: Delay 16 ms, Rate 0.22 Hz, Depth 50%, Feedback 12%, Width 50%, Dry/Wet 60%, Dual Mode Off. So the readouts are ms, Hz to two decimals, and percent.
- **Nothing** gives Depth's law or range, Rate's law, the LFO's waveform, the lines' phases outside Dual, the feedback's maximum or sign, how Dual's lines are summed, the interpolation, or Width's place.

Two readings follow from the manual:
- **In one stage, each channel's wet is a single line.** The vibrato tip only works if Dry/Wet 10 with Dual off leaves one moving delay per channel, with nothing beating against it. "Two delay lines and two LFOs" per stage is then one line per channel.
- **Depth sweeps above Delay.** Delay is "the delay offset", and the vibrato tip sets it "as small as possible", which only makes sense if Depth's sweep doesn't shrink with it.

## The prototype

[chorus_candidates.hpp](../../tests/dsp/effects/chorus_candidates.hpp) has one stereo processor, `Chorus`, on the library's `Oversampler` and `LinearSmoother`, with every candidate as a setting:

| Axis | Candidates (the default first) |
|---|---|
| The lines | one per channel per stage, fed from that channel, feeding back into itself; Dual adds a second stage (four lines) |
| Interpolation | cubic Hermite (Catmull-Rom); linear; a 32-tap Kaiser sinc (the reference) |
| Depth's law | above Delay: Delay + d·A·(1 + m)/2; about Delay: Delay + d·(A/2)·m, floored at 0.25 ms; in proportion: Delay·(1 + d·m/2). A = 10 ms (a placeholder) |
| The phases | L and R opposite, Dual's stage a quarter on (0°/180°, then 90°/270°); or L and R in quadrature, Dual's stage half a cycle on (0°/90°, then 180°/270°) |
| The LFO | one 32.32 phase for the four lines (each ±sin or ±cos of it), a sine or a triangle. Evaluated every host sample and interpolated across the 2× samples; on a 32-host-sample grid, interpolated (the library `Lfo`'s); or exactly at every 2× sample in double (the reference) |
| Rate | 0.01–27.5 Hz (the template), in Hz, no ramp: the phase is continuous |
| Dual's sum | (a + b)/√2; (a + b)/2. Dual's second stage is always written, and fades in over the line ramp |
| Feedback | k = 0.9 × Feedback (a placeholder), positive or negative; uncompensated, × (1 − k) or × √(1 − k²) |
| Width | mid/side on the wet; on the output |
| Delay's changes | a linear ramp (100 ms; 10 and 50 measured); or a 10 ms crossfade from a tap at the old delay to one at the new, a change during a fade waiting for its end |
| The line ramp | Delay, Depth and Dual's fade share it: 100 ms (10, 50 measured) |
| Other ramps | Feedback, Width and Dry/Wet, 10 ms linear at host samples; or steps |
| Dry/Wet | linear, mixed inside the oversampled domain ([distortion.md](distortion.md)) |
| Oversampling | 2×; 1× |
| The switch | a 10 ms crossfade, with the lines' input faded by it too, so they fill without a step; the same without the write fade; skip |
| Denormals | every value written into a line flushed below FLT_MIN; not |

The delay is clamped to 0.25 ms–50.25 ms, and each line holds 50.25 ms at the inner rate plus the sinc's taps, rounded up to a power of two (8192 samples at 2× 48 kHz, 32768 at 2× 192 kHz). The phaser's two lessons are kept: a fade-out stops the effect at its last sample above 0, and the LFO's phase pauses while the chorus is off. The phase survives the switch, and the lines start empty. **At rest** means the halfbands at rest and every line silent for longer than any read reaches back: each line counts its run of exact-zero writes.

The tests, [chorus_candidates_test.cpp](../../tests/dsp/effects/chorus_candidates_test.cpp) (10 cases), pin each law to its definition and check the following:
- The four lines sit at four different quarters in both arrangements. The waves are odd-symmetric, so each line is ±sin or ±cos of one phase. The sinc table has unit DC gain, and at fraction 0 it is the sample itself.
- Dry/Wet 0 is the `Oversampler`'s round trip to the bit (with Width on the wet). At Depth 0 the wet alone is the round trip delayed by Delay, for every interpolator, at 2× and 1×.
- **One stage is a vibrato** (a 1 kHz sine's level within 0.1 dB at Depth 100%, sine and triangle). **Dual is a chorus** (it beats by over 6 dB).
- Feedback makes the comb: peaks of 1/(1 − k) at multiples of 1/τ (positive) or odd multiples of 1/(2τ) (negative), 0 dB with × (1 − k), and √(1 − k²)/(1 − k) with × √(1 − k²).
- Stable at kMax 0.98 at Delay 1 and 40 ms, Depth 100%, Rate 27.5 Hz, Dual, every interpolator, 2× and 1×.
- Silence gives exact silence and the chorus at rest. After a tone it is at rest within 3 s at Delay 10 ms and Feedback 50%.
- A mono input stays mono at Width 0, wherever Width sits.
- **Delay's changes settle on the new delay.** Once a ramp or a crossfade is done (and the downsampler's memory of it, about 250 samples), the output is that of a chorus set to the new Delay from the start, to the bit.
- Off is the input to the bit. Skip switched on is a fresh processor from that sample. A crossfade gives the input to the bit after its fade. Switched off, the LFO's phase stops, and it runs on when switched on again.
- **Every setting is bit for bit the same at host blocks 1, 37 and 4096**, with a switch and every knob moving inside.
- Nothing allocates, and the lifecycle contract holds.

[chorus_report.cpp](../../tests/dsp/effects/chorus_report.cpp) (`[chorus-report]`, about 5 s in relwithdebinfo) prints the tables below. All renders are at 48 kHz with the defaults unless a table says otherwise.

## What they measured

### 1. The interpolators at a half-sample delay

The wet's gain re the round trip, in dB, at Depth 0 and wet alone, with Delay at 5 ms plus half a sample of the line's rate (the interpolator's worst fraction):

| Interpolation | Rate | 1 kHz | 5 kHz | 10 kHz | 15 kHz | 20 kHz |
|---|---|---:|---:|---:|---:|---:|
| linear | 2× | −0.00 | −0.12 | −0.47 | −1.09 | −2.01 |
| linear | 1× | −0.02 | −0.47 | −2.01 | −5.11 | **−11.74** |
| **Hermite** | **2×** | −0.00 | −0.00 | −0.04 | −0.18 | **−0.53** |
| Hermite | 1× | −0.00 | −0.04 | −0.53 | −2.53 | −8.41 |
| sinc (32 taps) | 2× | −0.00 | −0.00 | −0.00 | 0.00 | 0.00 |
| sinc (32 taps) | 1× | 0.00 | −0.00 | 0.00 | 0.00 | −0.03 |

- **This is the reason for 2×.** At 1× linear interpolation loses 11.7 dB at 20 kHz and 5 dB at 15 kHz at its worst fraction. As the delay sweeps, the top of the spectrum is dulled and modulated by that much. At 2× the loss is 2 dB.
- **Hermite at 2× is flat to 0.2 dB up to 15 kHz** and loses 0.5 dB at 20 kHz. That is a quarter of linear's loss at 2×, and better than Hermite at 1×.
- Linear at 2× is exactly linear at 1× an octave lower (−2.01 at 20 kHz against −2.01 at 10 kHz), as it should be.

### 2. The interpolators under a sweep

The error re the sinc reference, in dB re the signal. A sine at −6 dBFS, Delay 5 ms, Depth 100%, Rate 2 Hz, wet alone, one stage, with the LFO exact, so the interpolator is the only difference:

| Interpolation | Rate | 1 kHz | 5 kHz | 10 kHz | 15 kHz |
|---|---|---:|---:|---:|---:|
| linear | 2× | −68.2 | −40.3 | −28.3 | −21.4 |
| linear | 1× | −56.3 | −28.3 | −16.5 | −9.9 |
| **Hermite** | **2×** | **−105.4** | **−67.2** | **−47.5** | **−35.4** |
| Hermite | 1× | −91.0 | −47.6 | −26.7 | −14.7 |

- **Hermite at 2× is 14–37 dB closer to the reference than linear at 2×**, and 25–49 dB closer than linear at 1×.
- The error is mostly the loss of table 1, modulated: at 15 kHz, Hermite's ±0.2 dB wobble is −35 dB of error, and linear's ±1.1 dB is −21.

### 3. The LFO's update

The error re the LFO evaluated exactly at every 2× sample, in dB re the signal. A 1 kHz sine at −6 dBFS, Delay 5 ms, Depth 100%, wet alone, one stage, Hermite, 2×:

| Update | 0.5 Hz | 5 Hz | 27.5 Hz |
|---|---:|---:|---:|
| **every host sample, interpolated linearly across the 2× samples** | **−118.8** | **−116.5** | **−94.8** |
| every 32 host samples, interpolated (the library `Lfo`'s grid) | −96.4 | −61.0 | −31.4 |

*These are stage 2's figures, with the sine from `fastSinCos` (float only). Stage 1's double-precision `std::sin` gave −122.4 / −117.9 / −94.8 and −96.3 / −61.0 / −31.4 ([As built](#what-differs-from-the-prototype-and-why)).*

- **Every host sample is as good as exact** (−95 dB at the top rate and full depth).
- **The library `Lfo`'s 32-sample grid is audible at the top**: −31 dB at 27.5 Hz, from the 10% pitch steps the theory predicts. Together with the four lines' fixed phases, which the `Lfo` has no control for, this is why the chorus keeps its own phase rather than using `Lfo`.

### 4. Depth's laws: the delay's range, and the pitch

The delay's range, and the pitch's swing in cents, first by the law (a sine LFO), then measured from the zero crossings of a 1 kHz sine through the wet. The measurement averages over a cycle of the tone, so it reads low only at the top rate.

| Setting | Law | delay, ms | the law's swing | measured |
|---|---|---|---|---|
| **vibrato (p. 30):** Delay 1 ms, Depth 100%, 5 Hz | **above Delay** | **1.00–11.00** | **−296 / +253** | −296 / +253 |
| | about Delay | 0.25–6.00 | −296 / +253 | −296 / +253 |
| | in proportion | 0.50–1.50 | −27 / +27 | −27 / +27 |
| **a pad (Attack Magazine):** Delay 16 ms, Depth 50%, 0.22 Hz | above Delay | 16.00–21.00 | −6 / +6 | −6 / +6 |
| | about Delay | 13.50–18.50 | −6 / +6 | −6 / +6 |
| | in proportion | 12.00–20.00 | −10 / +10 | −10 / +10 |
| **a flanger:** Delay 3 ms, Depth 50%, 0.3 Hz | above Delay | 3.00–8.00 | −8 / +8 | −8 / +8 |
| | about Delay | 0.50–5.50 | −8 / +8 | −8 / +8 |
| | in proportion | 2.25–3.75 | −2 / +2 | −2 / +2 |
| **the top:** Delay 40 ms, Depth 100%, 27.5 Hz | above Delay | 40.00–50.00 | −3453 / +1078 | −3048 / +1078 |
| | about Delay | 35.00–45.00 | −3453 / +1078 | −3048 / +1078 |
| | in proportion | 20.00–60.00 | reverses / +2587 | −1979 / +2588 |
| vibrato, a triangle LFO | above Delay | 1.00–11.00 | −182 / +165 | −182 / +165 |

- **The law's swing and the measurement agree** to the cent wherever the tone's cycle is short against the LFO's.
- **Above Delay and about Delay have the same swing** (it depends only on the sweep, d·A). They differ in where the sweep sits:
  - above Delay never goes below Delay, so a flanger's shortest delay, and so its highest comb tooth, is the knob's;
  - about Delay goes under it and hits the 0.25 ms floor at Delay 1 ms (the vibrato row), where the sweep flattens.
- **In proportion makes the vibrato tip useless**: at Delay 1 ms the swing is ±27 cents, against ±3 semitones. The tip says to set Delay "as small as possible", which assumes the sweep doesn't shrink with it. At Delay 40 ms the same law sweeps 40 ms and runs the read position backwards.
- **A = 10 ms keeps the read position moving forwards at the top rate**: the swing is π·A·f, below 1 for any A under 1/(π·27.5 Hz) = 11.6 ms. Its top row drops the pitch to 14% for an instant: extreme, as the knobs' ends are, but never reversed.
- **The triangle is a constant detune that flips** (±182/165 cents at the vibrato setting): two pitches, alternating, with a jump at each corner. The sine glides.

### 5. Dual Mode

The wet's level re the input in dB, wet alone, at Delay 10 ms, Depth 50% and 1 Hz. Then a 1 kHz sine's beating: the range of its peak over 2 ms windows, and its lowest re the input.

| Mode | white noise | 110 Hz saw | 1 kHz sine | the sine's beating | its lowest |
|---|---:|---:|---:|---:|---:|
| one stage | −0.1 | −0.0 | 0.0 | 0.0 | −0.0 |
| Dual, (a + b)/2 | −3.1 | −3.3 | −3.7 | 38.6 | −38.6 |
| **Dual, (a + b)/√2** | **−0.1** | **−0.2** | **−0.7** | **38.6** | −35.6 |

- **One stage is a pure vibrato**: no beating at all (0.0 dB), as the manual's tip needs.
- **Dual beats deeply** (38.6 dB, nulls and swells): the "richer and thicker" chorus, even with no dry.
- **(a + b)/√2 keeps the level of one stage** to 0.1–0.7 dB, so switching Dual changes the sound and not its loudness. (a + b)/2 makes Dual a 3 dB volume drop.

### 6. Stereo: the phases, Dual and Width

The output's L/R correlation, white noise in, Delay 10 ms, Depth 50%, 1 Hz, Dry/Wet 50%; the last column wet alone:

| Input | Phases | Mode | Width on | Width 0 | 50% | 100% | 100%, wet alone |
|---|---|---|---|---:|---:|---:|---:|
| mono | **L/R opposite** | one stage | the wet | 1.000 | 0.849 | 0.508 | −0.001 |
| mono | L/R opposite | Dual | the wet | 1.000 | 0.850 | 0.510 | 0.001 |
| mono | L/R quadrature | one stage | the wet | 1.000 | 0.850 | 0.509 | 0.002 |
| mono | L/R quadrature | Dual | the wet | 1.000 | 0.850 | 0.511 | 0.002 |
| stereo | L/R opposite | one stage | **the wet** | **0.324** | 0.223 | −0.003 | −0.001 |
| stereo | L/R opposite | one stage | the output | **1.000** | 0.598 | −0.003 | −0.001 |

- **The wet's two channels are uncorrelated** (≈ 0) whichever way the phases are arranged: noise delayed by different amounts shares nothing. So the correlation can't choose the phases.
- What does differ is how far apart the channels' delays get. Opposite phases put them up to d·A apart, and quadrature up to 0.71·d·A. Opposite also makes Dual's stage literally "another stage", the first one a quarter cycle on.
- **On a stereo input, Width on the output collapses the dry too** (1.000 at Width 0). On the wet, the input keeps its image (0.324), as for the phaser.

### 7. Feedback: the comb

Depth 0, Delay 2 ms, one stage. The wet alone: its first peak, its highest peak and its mean power gain from 20 Hz to 20 kHz. At Dry/Wet 50%: the deepest notch and the mean power gain, in dB.

| Feedback | Sign | Compensation | first peak | wet: highest | wet: mean | 50%: deepest | 50%: mean |
|---:|---|---|---:|---:|---:|---:|---:|
| 0% | + | none | — | 0.0 | −0.0 | −162.2 | −3.0 |
| 50% | + | none | 500 Hz | +5.2 | +1.0 | −16.2 | −2.5 |
| **100%** | **+** | **none** | 500 Hz | **+20.0** | **+7.2** | −12.5 | +1.9 |
| 100% | + | × (1 − k) | — | 0.0 | −12.8 | −6.5 | −5.8 |
| 100% | + | × √(1 − k²) | 500 Hz | +12.8 | −0.0 | −8.3 | −3.0 |
| 100% | − | none | 250 Hz | +20.0 | +7.2 | −2.3 | +2.0 |

- **Positive feedback peaks at multiples of 1/τ** (500 Hz at 2 ms), +20 dB at k = 0.9. Negative feedback puts them at 250, 750 Hz, and so on.
- **Unlike the phaser's, the comb's mean level rises with Feedback**: the wet's by 7.2 dB at 100% (the theory's 1/(1 − k²)), the 50% mix's by 4.9 dB.
  - × √(1 − k²) holds the mean exactly, and the peaks are then +12.8 dB.
  - × (1 − k) flattens the peaks to 0 dB, and makes the whole effect 12.8 dB quieter.
- **At 50%, feedback fills the notches** (complete at 0%, −16 dB at 50%, −12.5 dB at 100%), since the mix that cancels a comb with feedback is no longer 50/50. With negative feedback at 50% mix the notches all but vanish (−2.3 dB): the dry lands on the peaks.

### 8. A knob step at a sample

The click as energy above 1 kHz, re a unit step's, of the render less a 50 ms crossfade between the steady outputs before and after (the distortion's and phaser's measure). The input is a 220 Hz sine at −6 dBFS, with Delay 5 ms, Depth 30%, 0.5 Hz, Feedback 30% and Dry/Wet 50%.

| Step | stepped | 10 ms ramp |
|---|---:|---:|
| Feedback 30 → 90% | −19.8 | −58.5 |
| Width 100 → 0% | −16.4 | −53.1 |
| Dry/Wet 50 → 100% | −13.6 | −49.6 |

**Delay, Depth and Dual change what the lines read.** In brackets, the read position's fastest speed re real time during the ramp: 1 stands still, and above 1 it runs backwards. Depth's speed is at the LFO's top.

| Step | stepped | 10 ms ramp | 50 ms ramp | **100 ms ramp** | 10 ms crossfade of taps |
|---|---:|---:|---:|---:|---:|
| Delay 5 → 20 ms | −15.9 | −26.9 (1.50) | −41.0 (0.30) | **−46.8** (0.15) | −48.7 |
| Delay 5 → 6 ms | −19.8 | −47.9 (0.10) | −64.1 (0.02) | **−70.0** (0.01) | −50.3 |
| Delay 5 → 40 ms | −8.2 | −16.4 (3.50) | −33.9 (0.70) | **−39.6** (0.35) | −47.8 |
| Depth 30 → 90% | −17.6 | −38.1 (0.60) | −53.2 (0.12) | **−59.4** (0.06) | — |
| Dual off → on (its fade) | −20.7 | −32.6 | −45.0 | **−50.9** | — |

- **The other knobs behave as every other knob does**: a 10 ms ramp takes their steps down by 36–39 dB.
- **A 10 ms ramp of Delay runs the read position backwards**: 15 ms of change in 10 ms is a speed of 1.5, 35 ms is 3.5. The sound plays backwards for an instant and clicks (−16 to −27 dB). Depth's ramp moves the read too, by up to d·A.
- **100 ms keeps the read moving forwards** (at most 0.35 of real time, for the largest jump) and takes every change to −39.6 dB or below. It is a tape-like glide in pitch while it lasts (−2.8 semitones for 5 → 20 ms, −0.2 for 5 → 6 ms), which is what turning a delay knob on hardware does.
- **The tap crossfade has no glide**, and handles the largest jumps best (−47.8 dB for 5 → 40 ms). On small steps it is worse (−50.3 dB against −70.0 for 5 → 6 ms), and those are what a hand or a CC 65 sweep sends: 0.31 ms per CC step. While fading, the two taps make a comb of their own, and they cost 20% more CPU.
- **Dual's fade wants the same 100 ms**: its second stage comes in at another delay, and its beating starts with it.

### 9. The switch

The click at a toggle, against a 50 ms crossfade to or from the chorus running all along. The input is a 220 Hz sine at −6 dBFS, with Delay 10 ms, Depth 50%, 1 Hz and Dry/Wet 50%.

| Feedback | Switching | the lines' input | on → off | off → on |
|---:|---|---|---:|---:|
| 0% | skip | as it is | −8.5 | −11.2 |
| 0% | 10 ms crossfade | as it is | −47.4 | **−18.8** |
| 0% | **10 ms crossfade** | **faded in** | **−47.4** | **−49.5** |
| 90% | skip | as it is | −9.4 | −11.1 |
| 90% | 10 ms crossfade | as it is | −47.1 | −18.2 |
| 90% | 10 ms crossfade | faded in | −47.1 | −49.3 |

- **Skipping clicks** (−8.5 to −11.2 dB).
- **A crossfade alone is not enough to switch on.** The lines start empty, and the input enters them at full level, so the delayed copy starts with a step 10 ms after the switch, when the crossfade has already finished. That is −18.8 dB.
- **Fading the lines' input with the switch** fills them without a step, and takes it to −49.5 dB. It costs one multiply per write, and changes nothing while the chorus is on.

### 10. Silence

The time from the input's end to −120 dB re the tone and to exact zero, in ms, and the subnormal outputs on the way, with no flush-to-zero. Depth 50%, 1 Hz, Dry/Wet 50%, Dual. The 1× columns give the time to exact zero only.

| Delay | Feedback | Writes flushed | 2×: −120 dB | 2×: zero | subnormals | 1×: zero | subnormals |
|---:|---:|---|---:|---:|---:|---:|---:|
| 1 ms | 0% | yes | 8 | 35 | 0 | 6 | 0 |
| 1 ms | 50% | yes | 93 | 488 | 0 | 490 | 151 |
| 1 ms | 50% | no | 93 | 488 | 0 | 527 | 1,876 |
| 1 ms | 100% | **yes** | 541 | 2,111 | 0 | **2,162** | 3,016 |
| 1 ms | 100% | no | 541 | 2,111 | 0 | **> 20,000** | **380,153** |
| 40 ms | 0% | yes | 47 | 74 | 0 | 44 | 0 |
| 40 ms | 50% | yes | 722 | 4,592 | 0 | 4,670 | 2,983 |
| 40 ms | 50% | no | 722 | 4,591 | 0 | 5,526 | 41,713 |
| 40 ms | 100% | yes | **5,501** | **> 20,000** | 0 | > 20,000 | 0 |
| 40 ms | 100% | no | 5,501 | > 20,000 | 0 | > 20,000 | 0 |

*Re-measured 2026-12-03 with the states flushed every 64 samples counted from the start, not once a block (M1.7 task 8, [effects-chain.md](effects-chain.md#as-built)): only the 2× time to zero at Delay 1 ms, Feedback 100% moved. Once a block they read 2,108 ms to zero at 2× for Delay 1 ms, Feedback 100% (the halfbands' flush, not the lines').*

- **Unflushed, a feedback line never empties.** k times the smallest subnormal rounds back to the smallest subnormal for any k above 0.5, so the loop holds it for good: 380,000 subnormal outputs in 20 s at 1×, and never zero. Flushing every write below FLT_MIN ends it. At 2× the halfbands' own flush hides this at the output, but not in the lines.
- **The tail is long, and exact zero is far away.** At Delay 40 ms and Feedback 100% the echo loses 0.9 dB a pass: −120 dB after 5.5 s, exact zero after more than 20 s (about 35 s by the arithmetic: 830 passes of 42.5 ms). The engine's at-rest check (M1.8) needs a quiet threshold here, not exact zero: the phaser's question, sharper.
- At 1× a few outputs are subnormal even with flushed writes: the interpolator's products of tiny values. They are outputs, not state, and the next effect's input.

### CPU

A stereo 512-sample block at 48 kHz: a 110 Hz saw at full scale, Delay 10 ms, Depth 50%, Rate 1 Hz, Feedback 50%, Dry/Wet 50%. Measured in relwithdebinfo on the M1 Ultra, the median of three runs ([baselines.md](../performance/baselines.md)). Stage 1's figures, with the prototype's double-precision `std::sin`; stage 2's are under [As built](#cpu-stage-2). "% of a core" is the block's time over its 10.67 ms.

| Candidate | one stage, µs | Dual, µs | % of a core (Dual) |
|---|---:|---:|---:|
| The `Oversampler`'s 2× round trip alone | 17.0 | 17.0 | 0.16 |
| **The defaults** (2×, Hermite, the LFO every host sample) | **62.0** | **69.7** | **0.65** |
| linear | 58.7 | 64.9 | 0.61 |
| sinc (32 taps) | 111.2 | 158.8 | 1.49 |
| the LFO's 32-sample grid | 52.4 | 62.3 | 0.58 |
| the LFO exact at every 2× sample | 69.9 | 84.0 | 0.79 |
| 1× | 26.0 | 35.6 | 0.33 |
| 1×, linear | 24.7 | 32.6 | 0.31 |
| the tap crossfade, always fading | — | 83.6 | 0.78 |
| off (skip) / off (crossfade finished) | 0.1 / 0.1 | | 0.00 |

- **The chorus costs about what the phaser does** (0.65% of a core in Dual, against 0.68% for the library's phaser), and the round trip is a quarter of it.
- **Hermite costs 6–7% more than linear** (+3.3 to +4.8 µs): two more taps per line per 2× sample.
- **The LFO is about 10 µs of a block** (the grid saves 9.6 µs in one stage): a sin and a cos per host sample in the prototype's plain `std::sin`. A sine and cosine pair from one phase can come from a rotating phasor or a polynomial in stage 2.
- **Dual adds 7.7 µs**: two more reads and the sum. Its lines are written while it is off, so the extra writes are already in the one-stage figure.
- The prototype is scalar and branchy: the interpolation switch, the dual check and the crossfade check sit inside the per-sample loop. Stage 2's types remove the switch.
- **Off costs nothing measurable.**

## Recommendations

*Stage 1's recommendations, as written. Where only the demo can settle a question, the recommendation is the working hypothesis, and the measurement is what makes it the safer default. Chosen by the project owner on 2026-11-29, every one ([The decision](#the-decision)).*

| # | Question | Recommendation | Why | Alternatives | Settled by |
|---|---|---|---|---|---|
| 1 | **The lines** | **A stage is one line per channel**, fed from that channel and feeding back into itself, with one LFO phase for both. **Dual adds a second stage: four lines.** | "Each stage consists of two delay lines and two LFOs" (p. 25). The vibrato tip (p. 30) needs a single line per channel in one stage: it is a pure vibrato, with no beating (table 5). | The mono sum into every line (stereo input lost). | CH1 |
| 2 | **Interpolation** | **Cubic Hermite (Catmull-Rom), four taps**, at the 2× rate. | Flat to 0.2 dB up to 15 kHz at its worst fraction, 0.5 dB at 20 kHz, a quarter of linear's loss (table 1). Under a sweep 14–37 dB closer to the reference than linear (table 2). +6–7% CPU. | Linear (2 dB at 20 kHz at 2×: probably the 2007 design, and what its 2× was for). The sinc (as good as exact, +80–130% CPU). | CH12 |
| 3 | **Depth's law** | **The sweep above Delay**: delay = Delay + Depth·A·(1 + m)/2, **A = 10 ms at Depth 100%** (a placeholder). | Delay is "the delay offset", and Depth 0 "only a constant delay" (p. 24). The vibrato tip works (±3 semitones at 5 Hz, against ±27 cents in proportion; table 4). A flanger's shortest delay is the knob's. 10 ms is about the most that keeps the read moving forwards at 27.5 Hz (the limit is 11.6 ms). | About Delay (the same swing, but under the knob and floored at small Delays). In proportion. | CH3 |
| 4 | **The LFO** | **One 32.32 phase for the four lines, a sine**, each line ±sin or ±cos of it. **Evaluated every host sample** and interpolated linearly across the 2× samples. Free-running from reset; it pauses while the chorus is off. Not the library `Lfo`. | Every host sample is within −95 dB of exact at the top rate. The `Lfo`'s 32-sample grid is −31 dB there (table 3), and it has no fixed phase offsets for four lines. The sine glides, and the triangle's corners jump the pitch (table 4). | The triangle (a setting). The grid (−9.6 µs, audible at high rates). | CH5 |
| 5 | **Rate** | **0.01–27.5 Hz** (the template), **in Hz and never synced** (S2 stands). No ramp: the phase is continuous. The knob's law is M1.9's (exponential, a placeholder: the template's converter calls its linear reading wrong). | The template's range and its own TODO; the user's "with the chorus the rate is independent". | Synced as the phaser (no source says so). | CH4, S2 |
| 6 | **The phases** | **L and R opposite** (0° and 180°), **Dual's stage a quarter cycle on** (90° and 270°). | "Four delay lines modulating in quadrature phase" either way. The correlations are the same (table 6). Opposite puts the channels' delays furthest apart (d·A against 0.71·d·A), and makes Dual "another stage", the first one turned a quarter. | L and R in quadrature, Dual half a cycle on. | CH6 |
| 7 | **Dual's sum** | **(a + b)/√2.** Dual's second-stage lines are always written, and Dual **fades over 100 ms** (the line ramp). | Dual keeps one stage's level to 0.1–0.7 dB, so the switch changes the sound, not the loudness (table 5). Written while off, the second stage never starts from stale or empty lines. The fade is −51 dB at 100 ms, against −33 at 10 ms (table 8). | (a + b)/2 (Dual 3 dB quieter). A 10 ms fade. | CH7 |
| 8 | **Feedback** | **Each line into itself, positive, k = 0.9 × Feedback** (a placeholder), **no compensation**, no loop filter. | Positive feedback puts the peaks at multiples of 1/Delay (table 7), the classic flanger. Uncompensated, Feedback is a resonance: +20 dB peaks, +7.2 dB mean on the wet at 100%, and +4.9 dB at 50% mix. The comb's DC peak is as narrow as its others, so it needs no highpass (unlike the phaser's). As the phaser, which is not compensated either. | × √(1 − k²) (the mean kept, peaks +12.8 dB). × (1 − k) (−12.8 dB overall). Negative feedback as a Phase 2 option. | CH8, CH9 |
| 9 | **Width** | **Mid/side on the wet**, before the mix, shown 0–100%. | A stereo input keeps its image at Width 0 (0.32, against 1.00 on the output; table 6). The phaser's choice. | On the output. | CH10 |
| 10 | **Dry/Wet** | **Linear, mixed inside the oversampled domain**, shown 0–100%. | "At 0 only the input… at 10 only the chorus" (p. 25). At 50% the flanger's notches are complete (−162 dB; table 7). Flat through the round trip ([distortion.md](distortion.md)). | — | CH11 |
| 11 | **Delay's and Depth's changes** | **A 100 ms linear ramp of each**, at host samples, interpolated across the 2× samples. | Both move the read position. At 100 ms it moves at most 0.35 of real time, so it never stands still or runs back, and every change in table 8 is −39.6 dB or below: a glide. A 10 ms ramp runs it backwards and clicks (−16 to −27 dB). | A 10 ms crossfade of taps for Delay (no glide, best on big jumps, worse on a CC sweep's small steps, +20% CPU while fading). 50 ms. | CH13 |
| 12 | **The other ramps** | **Feedback, Width and Dry/Wet: 10 ms linear ramps** at host samples. | −49.6 to −58.5 dB, against −13.6 to −19.8 stepped (table 8). As every other knob. | Steps. | — |
| 13 | **The switch** | **A 10 ms crossfade, with the lines' input faded by it too.** Faded out, the chorus stops at the fade's last sample above 0, and its lines are cleared for the next start. The LFO's phase survives. | Skipping clicks (−8.5 to −11.2 dB). The crossfade alone leaves a step when the empty lines' delayed copy starts (−18.8 dB on). Fading the writes fills them without one (−49.5 dB; table 9). The phaser's stopping rule. | Skip. The crossfade without the write fade. | CH14 |
| 14 | **Oversampling** | **2×**, through the library's `Oversampler` (3.18 samples). | The manual's. It is what makes a four-tap interpolator flat: Hermite loses 0.5 dB at 20 kHz at 2× and 8.4 at 1× (table 1). 0.65% of a core in Dual. | 1× (half the cost, 8–12 dB of high-frequency loss at the worst fraction). | — |
| 15 | **Denormals** | **Every value written into a line flushed below FLT_MIN.** | Unflushed, a feedback line holds the smallest subnormal for good (387,000 subnormal outputs in 20 s at 1×; table 10). | — | — |
| 16 | **At rest** | **The halfbands at rest, and every line's run of zero writes longer than its reach** (50.25 ms and the taps). | Exact, and checking a counter is cheap, where scanning 8192-sample lines isn't. With feedback the tail is long (5.5 s to −120 dB at Delay 40 ms, Feedback 100%), so the threshold is M1.8's question, as for the phaser. | — | — |

### What the library needs (stage 2)

- **`effects/delay_line.hpp`**: a reusable fractional delay line, sized once in `prepare()` (no allocation after), read at a fractional delay through an **interpolator behind one interface** (a `DelayInterpolator` concept: its taps before and after, and its weights for a fraction). It has `HermiteInterpolator` and `LinearInterpolator`. Task 5 (the reverb) and task 6 (the delay) will need it, and Phase 2 can add an interpolator as a type.
- **`effects/chorus.hpp`**: `effects::Chorus`, a `BlockProcessor` (prepare, reset, process), stereo, with its own `Oversampler` at 2×, the four lines, the quadrature LFO phase, the knobs as `LinearSmoother`s (10 ms, or 100 ms for Delay, Depth and Dual), the switch with its write fade, `latencySamples()` and `isAtRest()`. The laws as `constexpr` functions (`delayAt()`, the quarters), so that the Rack module and Phase 2 reuse them.
- **Tests first:**
  - bit for bit the prototype's decided settings at host blocks 1, 37 and 4096, with every knob moving and a switch, with no allocation;
  - the lifecycle contract;
  - silence gives silence;
  - each law to its definition;
  - the decided rows of tables 1, 3, 5, 7, 8 and 9 as bounds;
  - deliberate breaks, each caught: linear interpolation, the grid LFO, the triangle, about Delay, in proportion, quadrature phases, the half sum, negative feedback, each compensation, Width on the output, the tap crossfade, 10 ms line ramps, skipped ramps, a skip switch, no write fade, no flush, 1×.
- **CPU:**
  - the sin and cos per host sample from something cheaper than two `std::sin` calls (moved into the prototype first, with its report checked unchanged to within its printed digits);
  - the interpolator chosen at compile time rather than per sample.
- **Memory:** four lines of 8192 floats at 2× 48 kHz (128 KB), 32768 at 2× 192 kHz (512 KB), because each is rounded up to a power of two. An exact length with a wrapped index would cut the worst case by 40%. That matters for STM32 (CLAUDE.md) more than for the desktop, so it is stage 2's or Phase 3's choice.

### What this pushes on

- **M1.7 task 5 (the reverb) and task 6 (the delay):** the delay line and its interpolators are theirs too. The delay's own times reach seconds, so its lines are longer and its ramp question (a glide or a crossfade) is the same one as here, with the opposite answer more likely: a delay's echoes must not glide.
- **M1.7 task 8 (the chain):** the chorus's round trip adds 3.18 samples, as the phaser's does. Neighbouring 2× effects (the phaser and the chorus) could share one domain: task 8's question.
- **M1.8 (the engine):** no modulation (the chorus is no destination). The at-rest check reads `isAtRest()`, which with feedback is seconds away (table 10), so a quiet threshold for the chain is M1.8's question.
- **M1.9 (the parameters):** seven controls, persisted:
  - Delay 1–40 ms (CC 65; the law linear in the host value until CH2 measures it);
  - Depth 0–100%;
  - Rate 0.01–27.5 Hz (exponential, a placeholder: CH4);
  - Feedback 0–100%;
  - Dual Mode off/on (Single 0, Dual 1, as the template; the init state is the init patch's);
  - Width 0–100%;
  - Dry/Wet 0–100% (CC 66);
  - and on/off, automatable.

  Rate in Hz whatever the global Sync (S2).
- **M1.10 (presets):** Copy and Paste carry the seven controls, not the checkbox, as the other effects' do.
- **M1.11 (the panel):** the checkbox, six knobs and the Dual switch on the LCD.
- **R1 (the Rack module):** a stereo in and out. A Delay CV (in ms, or 1 V/oct on the comb's frequency for a flanger that tracks pitch), Depth, Rate and Feedback CV, Dry/Wet, and the LFO out (sin and cos) as CVs.
- **Phase 2:** negative feedback, cross-feedback between the channels, a through-zero flanger (a dry path delayed to the sweep's centre), more stages, other LFO shapes, and a tempo-synced rate as an option.

## The decision

Chosen by the project owner on 2026-11-29: every recommendation and the hand-offs (Decisions log).

- **The lines:** a stage is one line per channel, fed from that channel and feeding back into itself; Dual adds a second stage, four lines in all.
- **Interpolation:** cubic Hermite (Catmull-Rom) at the 2× rate, behind one interpolator interface, so Phase 2 can add others.
- **Depth:** the sweep above Delay, Delay + Depth·A·(1 + m)/2, A = 10 ms (a placeholder for CH3).
- **The LFO:** the chorus's own 32.32 phase for the four lines, a sine (each line ±sin or ±cos), evaluated every host sample and interpolated across the 2× samples; free-running from reset, paused while off.
- **Rate:** 0.01–27.5 Hz, in Hz, never synced (S2 stands); no ramp.
- **The phases:** L and R opposite, Dual's stage a quarter cycle on.
- **Dual:** (a + b)/√2; its lines always written; its fade 100 ms.
- **Feedback:** each line into itself, positive, k = 0.9 × Feedback (a placeholder for CH8), no compensation, no loop filter.
- **Width:** mid/side on the wet, 0–100%.
- **Dry/Wet:** linear, mixed inside the oversampled domain, 0–100%.
- **Delay and Depth:** 100 ms linear ramps at host samples, interpolated across the 2× samples.
- **The other ramps:** Feedback, Width and Dry/Wet 10 ms.
- **The switch:** a 10 ms crossfade that fades the lines' input too; faded out, the chorus stops at its fade's last sample above 0, and its lines are cleared for the next start; the LFO's phase survives.
- **Oversampling:** 2×.
- **Denormals:** every write flushed below FLT_MIN.
- **At rest:** the halfbands at rest and every line's run of zero writes past its reach.
- **The library:** `effects/delay_line.hpp` (a reusable fractional delay line and its interpolators) and `effects/chorus.hpp` in `anoesis::dsp::effects`.
- **The hand-offs** to tasks 5, 6 and 8, M1.8, M1.9, M1.10, M1.11 and R1, as listed above.

## As built

*Amended 2026-12-03 (M1.7 task 8, [effects-chain.md](effects-chain.md#as-built)): The `Oversampler`'s states are flushed every 64 host samples counted from the start (`flushGridSamples`), not once a block. Once a block, a decay to silence depended on the host's blocks below FLT_MIN; the chain's stage-1 test found it. The prototype changed with the library, so the bit-for-bit tests still hold; table 10 moved by 3 ms in one row and is re-measured.*

Stage 2 (2026-11-29) built the decision in `libs/dsp`, bit for bit the prototype's decided settings (`Settings{}` in [chorus_candidates.hpp](../../tests/dsp/effects/chorus_candidates.hpp)).

### The structure

[delay_line.hpp](../../libs/dsp/include/anoesis/dsp/effects/delay_line.hpp) is the reusable part, for the reverb's and the delay's lines too:
- **The interpolator interface**, the `DelayInterpolator` concept. An interpolator declares how many taps it reads before and after the sample at or before the read position (`tapsBefore`, `tapsAfter`), and gives its value from those taps at a fraction (`interpolate(taps, f)`). `LinearInterpolator` and `HermiteInterpolator` (Catmull-Rom) meet it. A Phase 2 interpolator is a type.
- **`DelayLine`**:
  - `prepare(maxDelaySamples)` sizes it once, a power of two past the delay and a 4-sample guard for the taps; it allocates, and nothing else does;
  - `write()` stores a sample flushed below FLT_MIN and advances;
  - `read<I>(d)` is the input d samples before the next write (`read(1)` is the last sample written);
  - `isSilent()` is true once no read can reach a non-zero sample, counted from the writes, so asking costs nothing.

[chorus.hpp](../../libs/dsp/include/anoesis/dsp/effects/chorus.hpp) has two parts:
- **The laws** as `constexpr` functions and constants: `chorusDelayMs()` (the sweep above Delay), `chorusQuarter()` (each line's quarter cycle), and the placeholders `chorusSweepMs` (CH3) and `chorusMaxFeedback` (CH8), with the template's ranges. A measurement of CH3 or CH8 changes a constant here.
- **`BasicChorus<Interpolator>`**, a `BlockProcessor`, with `using Chorus = BasicChorus<HermiteInterpolator>`. Its controls:
  - `setDelay()`, `setDepth()`, `setFeedback()`, `setWidth()`, `setDryWet()`, each clamped, each with an `…Immediately()` form for preset loads;
  - `setDual()` (faded over 100 ms) and `setDualImmediately()`;
  - `setRateHz()` (0.01–27.5 Hz, no ramp);
  - `setEnabled()` (a 10 ms crossfade) and `setEnabledImmediately()`;
  - `latencySamples()` (3.18 at 2×) and `isAtRest()`.

[chorus.cpp](../../libs/dsp/src/chorus.cpp) holds the implementation, with `BasicChorus<HermiteInterpolator>` explicitly instantiated (an `extern template` in the header). Per host sample, it:
1. takes the knobs' ramps (Delay, Depth and Dual at 100 ms, the rest at 10 ms) and the switch's gate;
2. advances the LFO's 32.32 phase and takes its sin and cos from `fastSinCos`;
3. per oversampled sample, interpolates the LFO, Delay and Depth from the previous host sample, reads each line at its delay (the second stage only while Dual is above 0), and writes the gated input plus k times the line's output back into it;
4. sums Dual's lines by √2, widens the wet and mixes it.

### What differs from the prototype, and why

- **The LFO's sin and cos are float.** The prototype evaluated them with `std::sin` in double, twice per host sample. The library computes both from one reduction with the new [`fastSinCos`](fast-math.md), float only, so it costs no double arithmetic on a Cortex-M4F (CLAUDE.md), and it is cheaper. It is within 9.6e-8 of sin and cos, against 3.0e-8 for a rounded `std::sin`, and exact at the quarter cycles. The prototype was moved to it first. Its report changed in two places only:
  - table 3's "every host sample" row, from −122.4 / −117.9 to −118.8 / −116.5 dB at 0.5 and 5 Hz (−94.8 at 27.5 Hz unchanged), and its grid row's −96.3 to −96.4;
  - two subnormal counts in table 10's unflushed rows (386,624 → 380,153 and 41,717 → 41,713).

  Every other figure is unchanged, and the tables above give the new ones.
- **The ramps stop where the effect does.** The library's bit-for-bit test found this flaw in the prototype too. In the block where a switch-off's fade ended, the knobs' ramps were advanced to the end of the host's block, past the sample where the effect stops. While it is off nothing advances, so a ramp still moving (a 100 ms Delay ramp, or any knob turned during the fade) resumed, when switched on again, from a point that depended on the blocks. Both now stop advancing at the fade's last sample above 0, as the LFO already did (the phaser's finding).
  - The phaser and the distortion had the same flaw, with 10 ms ramps: a knob moved during their fade-out. All three are fixed, libraries and prototypes, and each effect's tests now include the case.
  - Their reports are unchanged: no table moves a knob during a fade.
- **No settings, no clamp that binds.** The library has only the decided path. Delay is at least 1 ms and the sweep at most 10 ms, so every read lies inside the line; the clamp only guards it. The prototype's other candidates stay in `tests/` as the evidence and as the deliberate breaks.
- **At rest** uses each `DelayLine`'s count of zero writes (its reach is the delay and the 4-sample guard, not the prototype's sinc taps), so it reports rest a few samples sooner. That doesn't touch the output.

### Tests (stage 2)

[chorus_test.cpp](../../tests/dsp/effects/chorus_test.cpp) (10 cases):
- **The laws are the prototype's to the bit**, over 35,301 values, and the sweep keeps π·A·f below 1 at the top rate.
- **Bit for bit the prototype's decided settings at host blocks 1, 37 and 4096**, at three knob sets (the defaults, the bottom, every knob at its top with Dual). A script of 22 events runs through each: every knob moving, several past their ranges, Dual on and off, the rate past both ends, and the switch off and on again with a 100 ms ramp still moving.
- **21 deliberate breaks, every one told apart:**
  - linear and sinc interpolation; the sweep about Delay and in proportion; a 5 ms sweep;
  - L/R in quadrature; a triangle LFO; the LFO's grid; the LFO exact at every 2× sample;
  - Dual's half sum; negative feedback; k 0.95; peak and power compensation;
  - Width on the output; a tap crossfade for Delay; 10 ms line ramps; skipped ramps;
  - a skip switch; no write fade; 1×.
- **A knob moved during the switch-off's fade** gives the same bits at every block (the flaw above).
- **Off** is the input to the bit and at rest. **Silence** from the start is exact silence at rest. After a tone at Delay 40 ms and Feedback 50%, the chorus is at rest within 6 s, and its output exact zero.
- **The clamps:** every knob past its range renders as its end. The latency is 3.18 samples.
- **A mono input stays mono** at Width 0, in one stage and in Dual.
- **No allocation**, through knob moves, Dual, a rate change and the switch both ways.
- **The lifecycle contract.**

[delay_line_test.cpp](../../tests/dsp/effects/delay_line_test.cpp) (4 cases):
- the interpolators to their definitions, bit for bit, over 1,000 random taps and fractions; Hermite through its middle taps and exact on a line; both at half a sample are the responses of table 1;
- a read is the input that many samples ago, at whole and fractional delays, through both;
- writes are flushed, silence is counted exactly to the line's reach, and `reset()` clears;
- the line's size, and no allocation after `prepare()`.

[fast_math_test.cpp](../../tests/dsp/math/fast_math_test.cpp) adds two cases for `fastSinCos`: within 1.2e-7 of sin and cos over 10⁶ phases, exact at the quarter cycles, and on the unit circle.

The prototype's own tests gained one case: a ramp across the switch off and on is the same at every block, for every setting.

All pass in debug and relwithdebinfo.

### CPU (stage 2)

The same benchmark (a stereo 512-sample block at 48 kHz, a 110 Hz saw, the knobs of the CPU table above), the median of three runs, with the prototype's rows from the same runs (both with `fastSinCos`):

| Case | the library, µs | the prototype, µs | change |
|---|---:|---:|---:|
| one stage | 47.1 | 57.7 | −18% |
| Dual | 56.6 | 64.2 | −12% |
| a Delay ramp every block, Dual | 54.8 | — | — |
| off | 0.06 | 0.07 | — |

- **`fastSinCos` saved about 6 µs a block** (the library was 53.8 and 62.1 µs with the prototype's double `std::sin`), and the prototype's 6.6–7.4 µs.
- **The rest is the interpolator chosen at compile time** and the per-sample switches gone.
- **The round trip is 17.0 µs of the 56.6.** That is 0.53% of a core, stereo, in Dual, against the library phaser's 0.68%.
- **Phase 3's options:** SIMD across the four lines, and sharing the 2× domain with the phaser (task 8).

## Tests

- [tests/dsp/effects/chorus_test.cpp](../../tests/dsp/effects/chorus_test.cpp): the library's `Chorus`, bit for bit the prototype's decided settings, the deliberate breaks, and the ramps through the switch (10 cases; [As built](#tests-stage-2)).
- [tests/dsp/effects/delay_line_test.cpp](../../tests/dsp/effects/delay_line_test.cpp): `DelayLine` and its interpolators (4 cases).
- [tests/dsp/effects/chorus_candidates_test.cpp](../../tests/dsp/effects/chorus_candidates_test.cpp): the candidates' laws, the lines as delays, the vibrato and Dual's beating, the comb, stability, silence, mono and width, Delay's changes, the switch, block-size independence (and a ramp across the switch), allocation and lifecycle (11 cases).
- [tests/dsp/effects/chorus_report.cpp](../../tests/dsp/effects/chorus_report.cpp): every table above (`[chorus-report]`, hidden).
- [tests/dsp/benchmarks/chorus_benchmark.cpp](../../tests/dsp/benchmarks/chorus_benchmark.cpp): both CPU tables (`tools/bench.sh "[chorus]"`).

## References

- J. Dattorro, "Effect Design, Part 2: Delay-Line Modulation and Chorus", *JAES* 45(10), 1997.
- J. O. Smith, "Delay-line interpolation", "Flanging" and "Chorus effect", in *Physical Audio Signal Processing*, CCRMA, online edition.
- U. Zölzer (ed.), *DAFX: Digital Audio Effects*, 2nd ed., Wiley, 2011, ch. 2 (delays, vibrato, flanger, chorus) and ch. 3 (modulators).
- T. I. Laakso, V. Välimäki, M. Karjalainen and U. K. Laine, "Splitting the unit delay: tools for fractional delay filter design", *IEEE Signal Processing Magazine* 13(1), 1996.
- W. M. Hartmann, "Flanging and phasers", *JAES* 26(6), 1978.
- LennarDigital, *Sylenth1 User Manual* v2.5, 2015, pp. 6, 9, 24–25, 30, 31; the [specification](https://www.lennardigital.com/sylenth1/specs.php) and the v1.20 news ([oldnews2](https://www.lennardigital.com/home/oldnews2.php)).
- P. Ivar, [FXPSylenth1Preset.bt and Sylenth1Preset.cs](https://github.com/perivar/AudioVSTToolbox/tree/master/PresetConverter), the third-party preset template and converter.
- Attack Magazine, "Synth Secrets: Detuned Pad" (Sylenth1), 2 April 2015, [attackmagazine.com/?p=26440](https://www.attackmagazine.com/?p=26440).
