# The phaser: six allpass stages, the notches, feedback and 2× oversampling

The second master effect (M1.7 task 2). Sylenth1's phaser is "6-Stage stereo phaser, with 2x oversampling, an embedded LFO, feedback and frequency spread adjustment" (manual p. 6). It has eight knobs: CenterFreq, Spread, LR Offset, Width, LFO Rate, LFO Gain, Feedback and Dry/Wet (pp. 23–24).

This page covers:
- how a phaser makes its notches, and what feedback, Spread and the stereo controls do to them;
- how to discretise a swept allpass chain, and why a linear effect still runs at 2×;
- what is known about Sylenth1's phaser;
- what stage 1 prototyped and measured, and what it recommends.

**Stage 1 is done (2026-11-28), and the project owner chose every recommendation the same day** ([The decision](#the-decision)). One of them changes a decided question: S2, the tempo-sync decision that left the phaser's LFO unsynced. Two sources say its rate follows the host's tempo, so it is now a note value, always synced ([recommendation 13](#recommendations)). **Stage 2 built it** ([As built](#as-built)): `anoesis::dsp::effects::Phaser`.

## Theory

### Allpass filters, and how they make notches

An **allpass filter** passes every frequency at the same level and changes only its phase. The first-order allpass

  A(s) = (ω_c − s) / (ω_c + s)

has |A| = 1 everywhere. Its phase, −2·arctan(ω/ω_c), falls from 0 at DC through −90° at ω_c to −180° at the top. Six in series give a phase that falls from 0 to −1080°.

On its own, an allpass chain changes nothing you can hear in a steady sound. **Mixed with the dry signal, it makes notches.** The mix (1 + A)/2 is zero wherever A's phase is an odd multiple of −180°.
- **Six first-order stages give three notches**, at −180°, −540° and −900°. For six equal stages at ω_c, each stage then turns 30°, 90° or 150°. The notches fall at ω/ω_c = tan 15°, tan 45° and tan 75°, which is 0.268, 1 and 3.73.
- So there is a **middle notch** exactly at the stages' frequency, and the outer two sit 1.9 octaves either side of it.
- Between the notches the mix is back at 0 dB, at tan 30° and tan 60° (0.577 and 1.732).

Moving ω_c (the LFO's sweep) moves all the notches together. That moving comb of notches is the phasing sound. A **phaser** differs from a **flanger** here: a flanger's notches come from a delay and are evenly spaced in Hz (harmonic), while a phaser's are spaced in proportion (in octaves), and there are only as many as half the stage count.

### First- and second-order stages, and Spread

A **second-order allpass**, (s² − 2Rω_k s + ω_k²) / (s² + 2Rω_k s + ω_k²), turns a full −360°. Six of them turn −2160° and make **six notches**, roughly one at each stage's frequency.

**Spread** sets the stages at different frequencies: ω_k = ω_c·2^((k − 2.5)·d), evenly spaced in octaves about the centre, d octaves apart.
- With first-order stages, spreading them pushes the outer notches outwards while the middle notch stays at the centre. The first-order pattern stays symmetric about the centre in octaves, because stages k and 5 − k pair off there.
- With second-order stages, Spread spaces all six notches.

### Feedback: resonance between the notches

Feeding the chain's output back into its input gives the wet path

  W = A / (1 − k·A).

With k > 0, it peaks where A = 1, at multiples of −360°. That is **between the notches**, which is the manual's "resonance peaks between the notches". The peaks are 1/(1 − k) high: +20 dB at k = 0.9. The notches stay where they were, but feedback makes them shallower: at a 50/50 mix, a notch is only complete without feedback. The mix that completes it is w = (1 + k)/(2 + k).

Two consequences of six stages:
- **The phase at DC is 0 for any even number of stages**, so with positive feedback there is a peak at DC as high as the others: a bass boost and a DC gain of 1/(1 − k). A highpass inside the loop takes the loop's gain to 0 at DC. It also adds its own phase, which moves the low resonance up to where its phase and the chain's cancel.
- **The loop's delay.** The classic digital phaser puts a one-sample delay in the loop, so that the feedback is computable. The delay adds −ωT of phase, which moves the peaks down and adds peaks of its own near the top of the band. A **delay-free loop** can be solved instead, since the chain is linear: given its states, y = a·u + b, and u = x + k·y gives u = (x + k·b) / (1 − k·a). It costs about one extra pass of multiply-adds over the stages.

### A swept allpass, discretised

Each stage here is a **TPT (topology-preserving transform) one-pole**: a trapezoidal integrator, g = tan(πf/fs), with G = g/(1 + g). The allpass is 2·LP − x. The TPT form keeps its state meaningful while the coefficient moves, which matters for a filter swept at audio-visible speeds ([filter-theory.md](filter-theory.md)).

The bilinear transform maps the analog frequency axis onto the digital one through ω_a = (2/T)·tan(ωT/2). That squeezes the top of the analog axis into the band below Nyquist. **Prewarping** chooses which frequency maps exactly:
- **At each stage** (g_k = tan(πf_k/fs)): each stage's own 90° point is exact. But the stages' spacing in warped frequency is no longer the analog spacing, so the pairing that puts the middle notch at the centre breaks as Spread rises.
- **At the centre** (g_k = tan(πf_c/fs)·2^((k − 2.5)·d)): the whole analog design is warped about the centre. The middle notch is exact at any Spread, and the outer notches are pulled towards Nyquist. It needs one tan per channel instead of six.
- **No prewarp** (g = πf/fs) puts everything progressively flat as the frequency rises.

How often to recompute the coefficients is a cost question. A coefficient held for n samples is a staircase. Its steps make images at multiples of the update rate, and the oversampler's downsampler removes those that lie above the host's band.

### Why a linear effect runs at 2×

A phaser makes no harmonics, so 2× isn't about aliasing. It buys three things:
- **less warping**: the band up to 20 kHz is less than half of the inner Nyquist, so notches and peaks there land closer to the analog design;
- **a smaller error from a delayed loop**, half the delay;
- **a place for the coefficients' steps** above the host's band, where the downsampler removes them.

The costs are twice the filtering and the round trip, with 3.18 samples of latency ([oversampling.md](oversampling.md)).

### Stereo: LR Offset and Width

**LR Offset** moves the two channels' centres apart, so their notches sit at different frequencies, which is "stereo phasing". **Width** is a mid/side scale, L' = M + w·S and R' = M − w·S, where M = (L + R)/2 and S = (L − R)/2. On the wet alone it narrows the effect and keeps the dry as it came. On the whole output it narrows the input too.

### Dry/Wet and "phasing depth"

A linear Dry/Wet, (1 − w)·x + w·W, makes the deepest notches at 50%. At 100% it is the allpass alone, with no notches, and with feedback only the resonance. The manual says "the phasing depth can be controlled using the Dry/Wet knob". A **depth** law, (1 − w/2)·x + (w/2)·W, would make the deepest notches at 100%. Measuring the demo settles which it is (PH11).

## Sylenth1: what is known

The evidence is in the inventory, [The phaser: what is known](../reference/sylenth1-features.md#the-phaser-what-is-known), with questions PH1–PH14. In short:

- **The manual** (pp. 6, 9, 23–24, 32):
  - "The six-stage stereo phaser creates notches in the frequency spectrum and shifts them up and down using the internal LFO."
  - CenterFreq "sets the position of the middle notch". It "can be modulated by the internal LFO, but you can also use the modulation panel to modulate it… you can make the phaser sound like a multistage filter effect."
  - Spread "determines the distance between the notches. A low spread pushes the notches close together and creates a classical phaser sound. A higher spread can be used to create filter-like effects."
  - LR Offset sets "the amount of frequency-offset between the centerfrequencies for the left and right channels".
  - Width "0 to create mono sounding phaser effects".
  - "LFO Rate sets its frequency, and LFO Gain sets its amplitude. If you set the Gain to 0, the LFO will be turned off."
  - Feedback feeds "the output of the phaser… back to the input to create resonance peaks between the notches".
  - Dry/Wet: "the phasing depth can be controlled using the Dry/Wet knob".
  - The default CCs: Dry/Wet 95, CenterFreq 96, Spread 97, LR Offset 114, Width 115, LFO Rate 116, LFO Gain 117, Feedback 118.
- **The changelogs:**
  - **v1.11 (2006):** "Eliminated clicking effects caused by the filters and the phaser"; "Fixed denormal bug in phaser"; "**Low frequency and DC offset elimination in phaser**"; "Fixed phaser center frequency parameter display".
  - **v1.20 (2007):** "Fixed phaser feedback amplification".
  - **v2.01 (2008):** "Phaser frequency modulation bug fixed".
  - **v3.008 (2015):** "Phaser initialization bug fixed".
  - **v3.030 (2017):** "Phaser feedback bug fixed".
  - **v3.040 (2018):** "Fixes audible click when Phaser is turned off before key is released".
- **The third-party preset template:**
  - CenterFreq 0–10, Spread 0–10, LR Offset −10 to 10, LFO Gain 0–10;
  - Feedback, Width and Dry/Wet 0–100;
  - **LFO Rate "8/1D -> 1/256T"**, the LFOs' note-value range. The converter that reads it gives the LFOs' 36 values in order of length, but prints the phaser's rate raw.
- **A user (2020):** "Would be nice if one could optionally make the rate of the phaser independent of the DAW's bpm… I have a Rhodes sound with a phaser effect, whose speed however changes with the song's bpm, which it shouldn't. With the chorus the rate is independent the way it should be." The developer didn't answer.
- **Another user (2008)**, from an FFT: Sylenth1's phaser has "much larger frequency separation between the notches and also a wider bandwith", so it "behaves more like a 3–4 stage phaser". That fits first-order stages with Spread, where an outer notch soon leaves the band.
- **Nothing** gives the frequency range, the stages' order, Spread's or the LFO's law, the LFO's waveform, the feedback's maximum, or Dry/Wet's law.

## The prototype

[phaser_candidates.hpp](../../tests/dsp/effects/phaser_candidates.hpp) has one stereo processor, `Phaser`, on the library's `Oversampler`, `LinearSmoother` and `Lfo`, with every candidate as a setting:

| Axis | Candidates (the default first) |
|---|---|
| The stages | six first-order TPT allpasses; six second-order (TPT state-variable, Q 1) |
| CenterFreq | 20 Hz × 1000^(c/10), 20 Hz to 20 kHz exponentially, ~1 octave a unit (a placeholder) |
| Spread | the stages 0.2·s octaves apart, evenly about the centre (a placeholder) |
| LR Offset | the centres 0.1·o octaves apart, half each way; or all on the right |
| The prewarp | at the centre; at each stage; none |
| The coefficients' update | every host sample, held over its 2× samples; every 2× sample (the log-frequency interpolated); every 32 host samples on a grid counted from reset, interpolated linearly (a grid point late) |
| The loop | delay-free (solved); a one-sample delay |
| k | 0.9 × Feedback (a placeholder) |
| Compensation | none; × (1 − k) (peaks at 0 dB); × √(1 − k²) |
| Loop highpass | a one-pole at 30 Hz in the loop; 10 Hz; 100 Hz; none |
| Dry/Wet | linear; depth; mixed inside the oversampled domain ([distortion.md](distortion.md): an unaligned dry at the host rate is a comb) |
| Width | mid/side on the wet; on the output |
| The internal LFO | the library's `Lfo`, one for both channels, at the host rate, sine or triangle. Gain 10 moves the centre by ±5 CenterFreq units (M1.5's scale: an LFO at Gain 10 is ±0.5, times 10). The rate in Hz, or an exact increment from a note value |
| Oversampling | 2×; 1× |
| The switch | a 10 ms crossfade; skip |
| Knob ramps | every knob a 10 ms linear ramp at host samples; steps |
| Denormals | every state flushed below FLT_MIN once a block; not |

The stage frequencies are limited to 5 Hz – 0.45·fs (the inner rate), at the centre for the centre prewarp. CenterFreq, plus the global modulation the engine adds (M1.5), is clamped to 0–10 before the law. The internal LFO is added after the clamp, so its sweep isn't flattened at the ends.

The tests, [phaser_candidates_test.cpp](../../tests/dsp/effects/phaser_candidates_test.cpp) (9 cases), pin each law to its definition and check the following:
- The wet alone, without feedback, is an allpass: within 0.001 dB of the round trip below 18 kHz, every order and prewarp.
- Dry/Wet 0 is the `Oversampler`'s round trip to the bit.
- The middle notch is below −50 dB at the centre, 200 Hz to 15 kHz, at Spread 0 and 5.
- The two loops are the same to the bit at Feedback 0. Each has a low-frequency gain of 1/(1 − k) without a highpass, and near 1 with one.
- Stable at kMax 0.98 under a full 20 Hz sweep with every knob at its end, every form, 2× and 1×.
- Silence gives exact silence and the phaser at rest. After a tone it is at rest within 2 s at Feedback 50%.
- A mono input stays mono at LR Offset 0, and at any offset at Width 0.
- Off is the input to the bit, skip switched on is a fresh processor from that sample, and a crossfade gives the input to the bit after its fade.
- **Every setting is bit for bit the same at host blocks 1, 37 and 4096**, with a switch and every knob moving inside.
- Nothing allocates, and the lifecycle contract holds.

[phaser_report.cpp](../../tests/dsp/effects/phaser_report.cpp) (`[phaser-report]`, about 6 s in relwithdebinfo) prints the tables below. All renders are at 48 kHz with the defaults unless a table says otherwise. A response is the phaser's own: its impulse response's spectrum over that of Dry/Wet 0, so the halfbands divide out. "The analog design" is the same design in continuous time, unclamped.

## What they measured

### 1. The notches against Spread

The notches below −20 dB from 15 Hz to 20 kHz, with CenterFreq at 1 kHz, Dry/Wet 50%, no feedback and the LFO off. Measured, then the analog design's:

| Stages | Spread | measured | analog |
|---|---:|---|---|
| 6 first-order | 0 | 3: 268, 1000, 3.71k | 3: 268, 1000, 3.73k |
| 6 first-order | 2.5 | 3: 232, 1000, 4.29k | 3: 231, 1000, 4.32k |
| 6 first-order | 5 | 3: 159, 1000, 6.21k | 3: 159, 1000, 6.30k |
| 6 first-order | 7.5 | 3: 94, 1000, 10.16k | 3: 94, 1000, 10.55k |
| 6 first-order | 10 | 3: 53, 1000, 17.03k | 3: 53, 1000, 19.04k |
| 6 second-order | 0 | 6: 251, 618, 875, 1.14k, 1.62k, 3.96k | 6: 251 … 3.98k |
| 6 second-order | 5 | 6: 119, 316, 686, 1.46k, 3.16k, 8.20k | 6: 119 … 8.40k |
| 6 second-order | 10 | 5: 27, 122, 497, 2.01k, 8.06k | 5: 27 … 8.25k |

- **First-order stages make the manual's "middle notch"**: three notches, the middle one fixed at the centre whatever the Spread. Spread moves the outer two outwards, from 1.9 octaves away at 0 to 4.3 at 10. With six notches there is no single middle one.
- **The spacing at Spread 0 is already wide** (a 14:1 range), and at higher Spreads the top notch leaves the band. That matches the 2008 user's "much larger frequency separation" and "more like a 3–4 stage phaser".
- **The top notch lands below the analog's**, 19.0 kHz → 17.0 kHz at Spread 10. That is the centre prewarp pulling the top of the design towards the inner Nyquist (table 2).

### 2. The middle notch against the analog design

The middle notch's frequency against the analog design's, in cents. First-order stages, Dry/Wet 50%, no feedback.

| Prewarp | Rate | Spread | 1 kHz | 5 kHz | 10 kHz | 15 kHz |
|---|---|---:|---:|---:|---:|---:|
| **at the centre** | 2× | 0 | 0.0 | 0.0 | 0.0 | 0.0 |
| at each stage | 2× | 0 | 0.0 | 0.0 | 0.0 | 0.0 |
| none | 2× | 0 | −0.6 | −15.3 | −59.1 | −126.4 |
| none | 1× | 0 | −2.5 | −59.1 | −210.6 | −386.3 |
| **at the centre** | 2× | 5 | **0.0** | **0.0** | **0.0** | **0.0** |
| at the centre | 1× | 5 | 0.0 | 0.0 | 0.0 | 0.0 |
| at each stage | 2× | 5 | +2.4 | +64.4 | +192.9 | +295.6 |
| at each stage | 1× | 5 | +9.6 | +192.9 | +204.9 | +67.2 |
| none | 2× | 5 | −0.6 | −15.3 | −102.5 | −244.1 |
| none | 1× | 5 | −2.5 | −102.5 | −386.3 | +386.3 |

- **Prewarped at the centre, CenterFreq is exact**: the middle notch is where the knob says at any Spread and either rate.
- **Prewarped at each stage, the notch drifts sharp as Spread rises**: +64 cents at 5 kHz and +193 at 10 kHz, even at 2×. Each stage is exact on its own, but their warped spacing isn't the design's.
- **Without a prewarp**, the notch is flat by up to 386 cents at 1×, and by 126 at 2×.
- At 1× and Spread 5, the per-stage rows also hit the stages' limit at 0.45·fs, which is why their errors don't grow monotonically.

### 3. Feedback's peaks against the analog design

The interior peaks of the wet alone at Feedback 100% (k = 0.9), Spread 0, no loop highpass, first-order stages. Each is given as the analog peak's frequency, then the measured peak's offset in cents and its height (the analog's is +20.0 dB).

| Loop | Rate | CenterFreq 1 kHz | CenterFreq 8 kHz |
|---|---|---|---|
| **delay-free** | **2×** | 577 Hz: +0.4 / 20.0; 1732 Hz: −1.2 / 20.0 | 4619 Hz: +26.5 / 20.0; 13856 Hz: −73.8 / 20.0 |
| delay-free | 1× | +1.6 / 20.0; −4.9 / 20.0 | +108.0 / 20.0; −249.0 / 20.0 |
| unit delay | 2× | −12.1 / 20.0; −37.9 / 20.0, and one more peak | −70.2 / 20.0; −294.0 / 20.0 |
| unit delay | 1× | −23.3 / 20.0; −75.9 / 20.0, and one more | −78.4 / 20.0; +522 / 20.0, and one more |

- **Every form peaks at exactly 1/(1 − k)**, since each is a unit-gain allpass in the loop.
- **The delay-free loop puts the peaks where the design does** at 1 kHz (within 1.2 cents at 2×). At 8 kHz the remaining error is the bilinear warping: the two peaks sit symmetrically about the exact centre in warped frequency, +26 and −74 cents in Hz.
- **The unit delay pulls every peak down**, by 12–38 cents at 1 kHz and up to 294 at 8 kHz, and **adds a peak of its own** near the top of the band.
- **2× quarters the delay-free loop's warping error** at 8 kHz (+108 → +26.5, −249 → −74).

### 4. Level against Feedback: compensation and the low end

First-order stages, CenterFreq 1 kHz, Spread 0, Dry/Wet 50%. The gain at 10 Hz, the highest gain below 200 Hz, the highest peak, and the mean power gain from 20 Hz to 20 kHz (a flat input's), in dB:

| Feedback | Compensation | Loop highpass | 10 Hz | highest below 200 Hz | highest peak | mean power |
|---:|---|---|---:|---:|---:|---:|
| 0% | none | none | 0.0 | 0.0 at DC | 0.0 | −2.0 |
| 50% | none | none | +2.9 | +3.0 at DC | +3.0 | −1.9 |
| 100% | none | none | **+11.1** | **+14.8 at DC** | +14.8 | −2.3 |
| 100% | none | 10 Hz | +2.0 | +11.6 at 29 Hz | +14.8 | −2.2 |
| 100% | none | **30 Hz** | **+0.4** | **+8.1 at 48 Hz** | +14.8 | −2.2 |
| 100% | none | 100 Hz | +0.1 | +3.3 at 77 Hz | +14.7 | −2.3 |
| 100% | × (1 − k) | none | −2.6 | 0.0 at DC | 0.0 | −6.2 |
| 100% | × (1 − k) | 30 Hz | −5.1 | −3.3 at 46 Hz | 0.0 | −6.2 |
| 100% | × √(1 − k²) | none | +4.9 | +8.5 at DC | +8.6 | −5.6 |
| 100% | × √(1 − k²) | 30 Hz | −2.7 | +2.6 at 48 Hz | +8.6 | −5.6 |
| 50% | none | 30 Hz | +0.2 | +2.0 at 45 Hz | +3.0 | −1.9 |

- **Without compensation the mean level doesn't move with Feedback** (−2.0 to −2.3 dB). The peaks rise and the notches between them deepen, which is what a resonance should do.
- **Either compensation makes Feedback a volume control**: 3–4 dB quieter on average at 100%. × (1 − k) also flattens the peaks to 0 dB, so the "sharp peaks" are no louder than the rest.
- **The six stages' DC peak is +14.8 dB at 100%**: a bass boost and a DC gain, most likely what v1.11's "low frequency and DC offset elimination" removed.
- **A loop highpass trades it for a smaller low bump.** At 30 Hz, the gain at 10 Hz is +0.4 dB and the bump is +8 dB at 48 Hz. At 100 Hz the bump is +3 dB at 77 Hz, but the resonances near the bottom of CenterFreq's range lose some of their feedback. The highpass has no effect without feedback.

### 5. A sweep: the coefficients' update

A 1 kHz tone through a swept phaser (LFO Gain 2, Spread 3, Feedback 50%, Dry/Wet 50%, CenterFreq 5). The power more than 400 Hz from the tone, in dB re the whole, which is the update's spurs (the sweep's own sidebands lie within it). Then, at 2 Hz, the error re the every-2×-sample update:

| Stages | Update | LFO 0.5 Hz | 2 Hz | 8 Hz | error at 2 Hz |
|---|---|---:|---:|---:|---:|
| first-order | every 2× sample | −116.9 | −113.6 | −96.3 | 0 |
| first-order | **every host sample** | **−116.9** | **−113.6** | **−96.3** | **−75.2** |
| first-order | 32-sample grid | −114.2 | −111.7 | −94.8 | −33.3 |
| second-order | every 2× sample | −120.4 | −119.1 | −48.5 | 0 |
| second-order | every host sample | −120.4 | −119.1 | −48.5 | −69.8 |
| second-order | 32-sample grid | −110.7 | −110.4 | −48.5 | −27.9 |

- **Holding the coefficients over a host sample costs nothing audible.** Its spurs are those of the every-2×-sample update to 0.1 dB, and the two differ by −75 dB. The steps make images at 48 kHz, which the downsampler removes.
- **The 32-sample grid is a grid point late** (−33 dB of error, mostly that lag), and its spurs are 2–3 dB higher (first-order) to 9 dB higher (second-order). It is 24% cheaper (CPU below).
- The second-order stages' −48 dB at 8 Hz is their own sweep, not the update: twice the phase, so a wider sideband spread.

### 6. Dry/Wet: linear or as depth

The deepest notch and the highest peak below 20 kHz, in dB (the analog design; first-order, CenterFreq 1 kHz, Spread 0):

| Law | Feedback | 0% | 25% | 50% | 75% | 100% |
|---|---:|---|---|---|---|---|
| **linear** | 0% | 0.0 / 0.0 | −6.0 / 0.0 | **−76.8** / 0.0 | −6.0 / 0.0 | 0.0 / 0.0 |
| linear | 50% | 0.0 / 0.0 | −4.8 / +1.6 | −16.3 / +3.0 | −11.5 / +4.2 | −3.2 / +5.2 |
| depth | 0% | 0.0 / 0.0 | −2.5 / 0.0 | −6.0 / 0.0 | −12.0 / 0.0 | **−76.8** / 0.0 |
| depth | 50% | 0.0 / 0.0 | −2.1 / +0.8 | −4.8 / +1.6 | −8.8 / +2.3 | −16.3 / +3.0 |

- **Linear: the notches are complete at 50%**, and at 100% the effect is the allpass alone (no notches), or with feedback the resonance alone: the "filter-like" sound of the manual's Spread and CenterFreq text.
- **Depth: the notches deepen all the way to 100%**, which reads the manual's "phasing depth" literally. The wet alone is then out of reach.
- With feedback, the notches are complete at a slightly wetter mix: (1 + k)/(2 + k) = 59% at k 0.45.

### 7. Stereo: LR Offset and Width

The output's L/R correlation for white noise in (CenterFreq 5, Spread 2, Feedback 50%, Dry/Wet 50%, the LFO off):

| Input | LR Offset | Width on | Width 0 | 50% | 100% |
|---|---:|---|---:|---:|---:|
| mono | 0 | either | 1.000 | 1.000 | 1.000 |
| mono | 5 | either | 1.000 | 0.989 | 0.955 |
| mono | 10 | either | 1.000 | 0.975 | 0.900 |
| stereo | 0 | **the wet** | **0.602** | 0.328 | 0.001 |
| stereo | 0 | the output | **1.000** | 0.601 | 0.001 |
| stereo | 10 | the wet | 0.605 | 0.335 | 0.003 |
| stereo | 10 | the output | 1.000 | 0.612 | 0.003 |

- **On a mono input the two placements are the same.** LR Offset alone makes the image, and Width 0 makes it mono again.
- **On a stereo input, Width on the output collapses the dry too**: at Width 0 the whole sound is mono. On the wet, only the effect is narrowed, and the input keeps its image ("mono sounding phaser effects", not a mono synth).

### 8. A knob step at a sample

The click as energy above 1 kHz, re a unit step's, of the render less a 50 ms crossfade between the steady outputs before and after (the distortion's measure). The input is a 220 Hz sine at −6 dBFS, with CenterFreq 3, Spread 2, LR Offset 5, Feedback 50% and Dry/Wet 50%.

| Step | stepped | 10 ms ramp |
|---|---:|---:|
| CenterFreq 3 → 7 | −5.3 | −22.4 |
| Spread 2 → 8 | −15.4 | −54.3 |
| LR Offset 5 → −5 | −39.2 | −77.9 |
| Width 100 → 0% | −15.4 | −52.9 |
| Feedback 50 → 100% | −11.2 | −57.9 |
| Dry/Wet 50 → 100% | −14.7 | −49.5 |

- **A 10 ms ramp takes every step down by 17–47 dB**, as for every other knob (v1.11's "eliminated clicking effects caused by… the phaser").
- **CenterFreq stays at −22 dB**: four octaves in 10 ms sweeps every notch past the tone, so the output itself moves fast. That is the sweep, not a click, and a longer ramp only slows it. CenterFreq ramps in knob units, which are octaves.

### 9. The switch

The click at a toggle, measured against a 50 ms crossfade of the steady outputs. The input is a 220 Hz sine at −6 dBFS, with CenterFreq 3 and Dry/Wet 50%.

| Feedback | Switching | on → off | off → on |
|---:|---|---:|---:|
| 0% | skip | −20.1 | −12.0 |
| 0% | **10 ms crossfade** | **−53.6** | **−46.6** |
| 90% | skip | −25.8 | −9.1 |
| 90% | 10 ms crossfade | −49.5 | −41.5 |

**Skipping clicks** (−9 to −26 dB). The crossfade takes it down by 24–35 dB. This is v3.040's "audible click when Phaser is turned off before key is released", which is to say during a sound.

### 10. Silence

The time from the input's end to exact zero at the output, with no flush-to-zero, and the subnormal outputs on the way. CenterFreq 3, Spread 2, Dry/Wet 50%, the LFO at Gain 5 and 0.5 Hz.

| Feedback | Loop highpass | States flushed | 2× | subnormals | 1× | subnormals |
|---:|---|---|---:|---:|---:|---:|
| 0% | either | **yes** | 36.7 ms | 0 | 37.3 ms | 34 |
| 0% | either | no | 36.9 ms | 0 | **> 5 s** | **238,234** |
| 50% | none | yes | 1,277 ms | 0 | 1,276 ms | 297 |
| 50% | 30 Hz | yes | 1,177 ms | 0 | 1,185 ms | 752 |
| 50% | 30 Hz | no | 1,183 ms | 0 | > 5 s | 183,333 |
| 100% | none | yes | **> 5 s** | 0 | > 5 s | 0 |
| 100% | 30 Hz | yes | 3,147 ms | 0 | 3,152 ms | 1,015 |

*Re-measured 2026-12-03 with the states flushed every 64 samples counted from the start, not once a block (M1.7 task 8, [effects-chain.md](effects-chain.md#as-built)): only the flushed rows' times to zero and subnormal counts moved. Once a block they read 36.9/38.7 ms with 90 subnormals at 0%; 1,268/1,287 ms (962) and 1,181/1,191 ms (768) at 50%; 3,186/3,207 ms (2,718) at 100%.*

- **Unflushed, the stages decay into subnormals and stay there**: at 1×, 238,000 subnormal outputs in 5 s and never zero. That is v1.11's "denormal bug". At 2× the halfbands' per-sample flush ([filters.md](filters.md)) hides it at the output, but not in the states. Flushed (every 64 samples since task 8, once a block before), the stages are silent with the halfbands.
- **Feedback holds a long tail**: 1.2 s at 50%, 3.1 s at 100% with the 30 Hz highpass, and over 5 s without it. The DC resonance decays slowest, since six stages at a low centre have a long group delay at DC. The engine's at-rest check (M1.8) keeps the phaser running for that long after a note.

### CPU

A stereo 512-sample block at 48 kHz: a 110 Hz saw at full scale, CenterFreq 5, Spread 3, LR Offset 4, Feedback 50%, Dry/Wet 50%, the LFO at Gain 6 and 2 Hz. Measured in relwithdebinfo on the M1 Ultra, the median of three runs ([baselines.md](../performance/baselines.md)). "% of a core" is the block's time over its 10.67 ms.

| Candidate | µs / block | % of a core |
|---|---:|---:|
| The `Oversampler`'s 2× round trip alone | 17.0 | 0.16 |
| **The defaults** (2×, first-order, prewarped at the centre, every host sample, delay-free, 30 Hz loop highpass) | **83.2** | **0.78** |
| no loop highpass | 76.5 | 0.72 |
| unit-delay loop | 81.4 | 0.76 |
| the 32-sample grid | 62.8 | 0.59 |
| every 2× sample | 113.6 | 1.06 |
| prewarped at each stage | 100.7 | 0.94 |
| prewarped at each stage, the 32-sample grid | 63.0 | 0.59 |
| no prewarp | 101.5 | 0.95 |
| no prewarp, every 2× sample | 149.2 | 1.40 |
| second-order stages | 109.5 | 1.03 |
| 1× | 41.8 | 0.39 |
| a CenterFreq ramp every block | 82.0 | 0.77 |
| off (skip) / off (crossfade finished) | 0.1 / 0.1 | 0.00 |

- **The phaser costs more than the distortion at 4×** (83 µs against 49), though it is linear. Its coefficients cost about 20 µs a block: per host sample and per channel, one tan and six `fastExp2`, six divisions, and the loop's solve. The filtering at 2× is most of the rest.
- **The prototype is plain scalar code.** The stages' spread ratios depend only on Spread and are shared by both channels, so stage 2 can compute them once (from one `fastExp2`, by products) instead of twelve times a sample. The prototype is moved to that form first so the library stays bit for bit the prototype, as the distortion's Decimate clock was.
- **The grid saves 24%** at a −33 dB departure from the exact sweep. That is Phase 3's option if the phaser is ever the bottleneck.
- **The centre prewarp is the cheapest prewarp** as well as the exact one: one tan a channel instead of six.
- **Off costs nothing measurable.**

## Recommendations

*Stage 1's recommendations, as written. Where only the demo can settle a question, the recommendation is the working hypothesis, and the measurement is what makes it the safer default. Chosen by the project owner on 2026-11-28, every one ([The decision](#the-decision)).*

| # | Question | Recommendation | Why | Alternatives | Settled by |
|---|---|---|---|---|---|
| 1 | **The stages** | **Six first-order TPT allpasses.** | Three notches, so a "middle notch" for CenterFreq to place. Spread widens the outer notches while the middle one stays (table 1), as the 2008 FFT's "large separation" describes. 24% cheaper than second-order. | Six second-order (six notches, no single middle notch, +32% CPU). As a Phase 2 mode. | PH1 |
| 2 | **CenterFreq** | **20 Hz to 20 kHz, exponential (1000^(c/10))**, a placeholder. The knob plus its global modulation (`Target::phaserFrequency`) clamped to 0–10 before the law (M1.5); the internal LFO added after the clamp. | The audio range in octaves, so a ramp or a modulation is a sweep at an even rate. | A narrower range (PH2 measures it). | PH2, PH13 |
| 3 | **Spread** | **The stages evenly spaced in octaves about the centre, 0.2·s octaves apart** (a placeholder; 2 octaves at 10). | The middle notch stays and the outer ones spread (1.9 → 4.3 octaves away). | — | PH3 |
| 4 | **The prewarp** | **At the centre**: g_k = tan(πf_c/fs)·2^((k − 2.5)·0.2·s), the centre clamped to 0.45·fs. | The middle notch exact at any Spread and rate (table 2), and the cheapest: one tan a channel. | At each stage: +64 to +296 cents at 2× and Spread 5, +21% CPU. None: up to −386 cents. | PH2 |
| 5 | **The coefficients' update** | **Every host sample**, held over its two 2× samples. | Within −75 dB of every 2× sample, with the same spurs: the steps' images are above the host's band, where the downsampler removes them (table 5). 27% cheaper than every 2× sample. | The 32-sample grid: 24% cheaper, a grid point late (−33 dB), spurs 2–9 dB higher; Phase 3's option. | — |
| 6 | **The feedback loop** | **Delay-free**: solved, u = (x + k·b)/(1 − k·a). k = 0.9 × Feedback (a placeholder). | The peaks where the design puts them (within 1.2 cents at 1 kHz, against −12 to −294 cents and an extra peak for a unit delay; table 3). | The classic unit delay (2% cheaper). | PH8 |
| 7 | **Feedback's level** | **No compensation.** | The mean level stays put as Feedback rises (−2.0 to −2.3 dB), and the peaks rise by up to 14.8 dB at 50% wet (table 4): a resonance. v1.20's "feedback amplification" fix is read as a bug fix, not a gain law. | × (1 − k): peaks at 0 dB, 4 dB quieter on average at 100%. × √(1 − k²). | PH9 |
| 8 | **The low end** | **A one-pole highpass at 30 Hz inside the loop** (a placeholder). | The six stages' DC peak (+11.1 dB at 10 Hz, +14.8 at DC at 100%) goes to +0.4 dB at 10 Hz, leaving +8 dB at 48 Hz. v1.11's "low frequency and DC offset elimination". No effect without feedback, and it shortens the tail (> 5 s → 3.2 s at 100%). +9% CPU. | 10 Hz (+11.6 dB at 29 Hz); 100 Hz (+3.3 dB at 77 Hz, weaker resonances at the bottom of CenterFreq); none. | PH10 |
| 9 | **Dry/Wet** | **Linear, mixed inside the oversampled domain**, shown 0–100% (the template). | Complete notches at 50%, and the allpass and its resonance alone at 100%, the "filter-like" sound (table 6). The same law as every other Dry/Wet, and flat through the round trip ([distortion.md](distortion.md)). | Depth, (1 − w/2)·x + (w/2)·W: the notches deepest at 100%, the wet alone out of reach. If PH11 finds it, it is one line. | PH11 |
| 10 | **Width** | **Mid/side on the wet**, before the mix, shown 0–100%. | A stereo input keeps its image at Width 0 (correlation 0.60, against 1.00 on the output; table 7): "mono sounding phaser effects". | On the output. | PH5 |
| 11 | **LR Offset** | **The centres 0.1·o octaves apart, half each way** (a placeholder; ±1 octave at ±10). | "Frequency-offset between the centerfrequencies" (p. 23), symmetric, so the image doesn't lean. | All on the right. | PH4 |
| 12 | **The internal LFO** | **The library's `Lfo`, one for both channels, free-running from reset, sine** (the waveform a placeholder). **LFO Gain 10 moves the centre ±5 CenterFreq units**, M1.5's scale; the `Lfo`'s own 10 ms gain ramp; Gain 0 is "off". | One LFO and the offset in frequency is what the manual describes. The library's `Lfo` is block-size independent and takes an exact synced increment. | Triangle (a setting); a per-channel LFO phase offset (Phase 2). | PH7, PH14 |
| 13 | **LFO Rate: Hz or tempo** (reopens S2) | **A note value, always synced to the host's tempo**, from the LFOs' note-value list, as an exact increment once a block (`notePhaseIncrement()`); rate only, never locked to the song position, as S6 decided for the LFOs. | Two independent sources: a user's report that the phaser "changes with the song's bpm", unlike the chorus, and the template's range for it, "8/1D -> 1/256T", the LFOs' synced range. S2's "not the phaser" rested on the manual's silence. | Keep S2: Hz (as the chorus). Or synced only while Sync is on. | PH6, S2 |
| 14 | **Oversampling** | **2×**, through the library's `Oversampler` (3.18 samples). | The manual's. It quarters the warping error near the top (table 3), and it is where the coefficients' steps go (table 5). 0.78% of a core. | 1× (half the cost; the peaks at 8 kHz 108–249 cents off). | — |
| 15 | **Ramps** | **Every knob a 10 ms linear ramp at host samples**; CenterFreq's in knob units (octaves). | 17–47 dB less click (table 8), as every other knob. | Steps (−5 to −39 dB clicks). | — |
| 16 | **The switch** | **A 10 ms crossfade**; faded out, the phaser stops and is reset, as the distortion's. | Skipping clicks at −9 to −26 dB; the fade takes it to −42 to −54 (table 9): v3.040's fix. | Skip. | PH12 |
| 17 | **Denormals** | **Every state flushed below FLT_MIN once a block.** | Unflushed, the stages sit in subnormals for good (238,000 outputs in 5 s at 1×; table 10): v1.11's denormal bug. | — | — |

### What the library needs (stage 2)

- **`effects/phaser.hpp`** in `anoesis::dsp::effects`: `Phaser`, a `BlockProcessor` (prepare, reset, process), stereo, with its own `Oversampler` at 2×, the knobs as `LinearSmoother`s, the internal `Lfo`, the switch and its crossfade, `latencySamples()` and `isAtRest()`.
- **The laws as pure functions** (the centre's log-frequency, the stages' and the channels' octaves), reusable by Phase 2 and the Rack module, and **the stages behind one interface** (a stage type with its linear form, y = a·u + b, and its advance), so Phase 2 can add second-order or other stages and the delay-free solve still works.
- **Tests first:**
  - bit for bit the prototype in its decided settings at host blocks 1, 37 and 4096, with every knob moving and a switch, with no allocation;
  - the lifecycle contract;
  - silence gives silence;
  - each law to its definition;
  - the decided rows of tables 2, 3, 4, 8 and 9 as bounds;
  - deliberate breaks (a per-stage prewarp, a unit delay, no loop highpass, a held grid, the depth law, Width on the output, skipped ramps, a skip switch, no flush), each caught.
- **CPU:** the spread ratios computed once a host sample for both channels, by products from one `fastExp2`. The prototype is moved to that form first, with its report checked unchanged to within its printed digits.

### What this pushes on

- **S2 and S1 (tempo sync):** recommendation 13 reopens S2 for the phaser. If chosen:
  - the phaser's LFO Rate joins the synced parameters as a note value that follows the tempo always (it has no Free);
  - S1's list then needs the template's range "8/1D -> 1/256T". The converter's 36 values in order of length (8/1D, 8/1, 4/1D, 8/1T, … 1/256, 1/256T) are 6 more than `syncNoteValues`' 30. S1 already records the template's ranges (M1.6 task 1); this adds the full ordered list.
- **M1.7 task 8 (the chain):** the phaser's round trip adds 3.18 samples, the distortion's 4.30. A shared domain is task 8's question. Every switch is a crossfade, so a switched effect's latency doesn't jump.
- **M1.8 (the engine):**
  - CenterFreq from its knob plus the global modulation (`Target::phaserFrequency`) on the 32-sample grid, ramped, clamped to 0–10 (M1.5);
  - the tempo into the LFO's increment once a block (if recommendation 13 is chosen);
  - the at-rest check reads `isAtRest()`. With feedback, that is 1.2–3.2 s after the input stops (table 10). A quiet threshold for the chain, rather than exact zero, is M1.8's question.
- **M1.9 (the parameters):** eight knobs, persisted:
  - CenterFreq 0–10 (CC 96);
  - Spread 0–10 (97);
  - LR Offset −10 to 10 (114);
  - Width 0–100% (115);
  - LFO Rate (116; a note value under recommendation 13);
  - LFO Gain 0–10 (117);
  - Feedback 0–100% (118);
  - Dry/Wet 0–100% (95);
  - and on/off, automatable.
- **M1.10 (presets):** Copy and Paste carry the eight knobs, not the checkbox, as the distortion's do.
- **M1.11 (the panel):** the checkbox and eight knobs on the LCD.
- **R1 (the Rack module):** a stereo in and out. CenterFreq with a 1 V/oct CV input (its law is octaves), Feedback and Dry/Wet with CV, an LFO rate in Hz (a module has no host tempo; a clock input is a Rack choice), and the internal LFO out as a CV.
- **Phase 2:** second-order stages as a mode; a per-channel LFO phase offset; through-zero or negative feedback; the filters in series, which MusicRadar noted Sylenth1 lacks, is unrelated.

## The decision

Chosen by the project owner on 2026-11-28: every recommendation and the hand-offs (Decisions log).

- **The stages:** six first-order TPT allpasses, behind one stage interface (its linear form and its advance), so Phase 2 can add others and the delay-free solve still works.
- **CenterFreq:** 20 Hz to 20 kHz, exponential (a placeholder for PH2). The knob plus its global modulation is clamped to 0–10 before the law, and the internal LFO is added after.
- **Spread:** the stages 0.2·s octaves apart, evenly about the centre (a placeholder for PH3).
- **The prewarp:** at the centre, the centre limited to 0.45·fs.
- **The coefficients:** every host sample, held over its 2× samples.
- **Feedback:** a delay-free loop, k = 0.9 × Feedback (a placeholder for PH8), no level compensation, a one-pole 30 Hz highpass in the loop (a placeholder for PH10).
- **Dry/Wet:** linear, mixed inside the oversampled domain, shown 0–100%.
- **Width:** mid/side on the wet, 0–100%.
- **LR Offset:** the centres 0.1·o octaves apart, half each way (a placeholder for PH4).
- **The internal LFO:** the library's `Lfo`, one for both channels, free-running, a sine; Gain 10 moves the centre ±5 CenterFreq units (placeholders for PH7).
- **The LFO's rate (S2 changed):** a note value, always synced to the host's tempo, as an exact increment once a block; rate only, never locked to the song position.
- **Oversampling:** 2×.
- **Ramps:** every knob a 10 ms linear ramp at host samples.
- **The switch:** a 10 ms crossfade; faded out, the phaser stops and is reset.
- **Denormals:** every state flushed below FLT_MIN once a block.
- **The library:** `effects/phaser.hpp` in `anoesis::dsp::effects`.
- **The hand-offs** to S1, task 8, M1.8, M1.9, M1.10, M1.11 and R1, as listed above.

## As built

*Amended 2026-12-03 (M1.7 task 8, [effects-chain.md](effects-chain.md#as-built)): The stages' states, and the `Oversampler`'s, are flushed every 64 host samples counted from the start (`flushGridSamples`), not once a block. Once a block, a decay to silence depended on the host's blocks below FLT_MIN; the chain's stage-1 test found it. The prototype changed with the library, so the bit-for-bit tests still hold; table 10's flushed rows moved by at most 55 ms and are re-measured.*

*Amended 2026-12-04 (M1.8 task 4, [engine-effects.md](engine-effects.md#the-phaser-at-rest)): the states are flushed below 2^-100 (`phaserQuiet`), not FLT_MIN. With denormals flushed, as on the audio thread, they stopped decaying above FLT_MIN and the phaser never rested.*

Stage 2 (2026-11-28) built the decision in `libs/dsp`, bit for bit the prototype's decided settings (`Settings{}` in [phaser_candidates.hpp](../../tests/dsp/effects/phaser_candidates.hpp)).

### The structure

[phaser.hpp](../../libs/dsp/include/anoesis/dsp/effects/phaser.hpp) has three parts:
- **The laws** as `constexpr` functions and constants: `phaserCenterLog2()`, `phaserStageOctaves()` and `phaserChannelOctaves()`, and the placeholders `phaserCenterOctavesPerUnit`, `phaserSpreadOctavesPerUnit`, `phaserOffsetOctavesPerUnit`, `phaserLfoUnitsAtFullGain`, `phaserMaxFeedback` and `phaserLoopHighpassHz`. A measurement of PH2–PH4, PH7, PH8 or PH10 changes a constant here.
- **The stage interface**, the `PhaserStage` concept. A stage has:
  - its `Coefficients`, set from the integrator's g;
  - its linear form, `gain(c)` and `offset(c)`, so that y = gain·u + offset for its present state;
  - `process(c, u)`, `flush()` and `atRest()`.

  `FirstOrderAllpass` is the decided stage, the TPT one-pole as 2·LP − x.
- **`BasicPhaser<Stage>`**, a `BlockProcessor`, with `using Phaser = BasicPhaser<FirstOrderAllpass>`. Its controls:
  - the eight knobs (`setCenter()`, `setSpread()`, `setOffset()`, `setWidth()`, `setFeedback()`, `setDryWet()`, each clamped, each with an `…Immediately()` form for preset loads);
  - `setLfoGain()`;
  - the LFO's rate, as `setLfoPhaseIncrement()` (synced: `notePhaseIncrement()` once a block) or `setLfoRateHz()` (no tempo: the Rack module);
  - `setEnabled()` (a 10 ms crossfade) and `setEnabledImmediately()`;
  - `latencySamples()` (3.18 at 2×) and `isAtRest()`.

[phaser.cpp](../../libs/dsp/src/phaser.cpp) holds the implementation, with `BasicPhaser<FirstOrderAllpass>` explicitly instantiated (an `extern template` in the header). Per host sample, it:
1. computes Spread's six ratios, once for both channels and only when Spread has moved;
2. computes each channel's centre gain, tan(πf_c/fs) with the centre limited to 5 Hz–0.45·fs, and the stages' coefficients from it;
3. per oversampled sample, composes the chain's linear form, closes it through the highpass's, solves u = (x + k·b)/(1 − k·a) when k > 0, and advances the stages and the highpass;
4. widens the wet and mixes it.

**A Phase 2 stage** is a type meeting `PhaserStage` and one more instantiation line. The delay-free solve needs nothing else.

### What differs from the prototype, and why

- **Spread's ratios are cached.** The prototype computed six `fastExp2` per channel per host sample. The library computes them once for both channels, and only while Spread moves. The values are the same to the bit, so the prototype didn't need to change, unlike the distortion's clock.
- **The switch stops at its fade's last sample.** The library's bit-for-bit test found this in both. The prototype stopped at the end of the block in which its fade-out ended, and its internal LFO ran on until then. The LFO's phase survives the switch, so after switching on again the sweep depended on the host's block (the first difference 2 samples after the switch at 3900). Both now stop at the last sample with a gain above 0, and advance the LFO only that far. From there on the output is the input, exactly what the crossfade gave. The prototype was fixed first, and its report was unchanged. The distortion has no state that survives a switch, so it is unaffected.
- **No settings, and no compensation multiply** (none is ×1, exact): the library has only the decided path. The prototype's other candidates stay in `tests/` as the evidence and as the deliberate breaks.
- **The LFO's phase runs from `reset()`**, and pauses while the phaser is off (the effect "stops processing"). Switched on again, the sweep continues from where it stopped. The engine can resynchronise it later if PH7 finds it free-running through the off time.
- **The ramps stop where a fade-out ends too** (fixed 2026-11-29, found by the chorus's stage 2: [chorus.md](chorus.md#what-differs-from-the-prototype-and-why)). The fix above stopped the LFO at the fade's last sample, but the knobs' ramps still ran on to the end of the block and then stood still while off. A knob moved during the fade therefore resumed, when the phaser was switched on again, from a point that depended on the blocks. The library and the prototype now stop them at the same sample. The report is unchanged, and [phaser_test.cpp](../../tests/dsp/effects/phaser_test.cpp) has the case.

### Tests (stage 2)

[phaser_test.cpp](../../tests/dsp/effects/phaser_test.cpp) (12 cases):
- **The laws are the prototype's to the bit**, over 1,601 values.
- **`FirstOrderAllpass` meets `PhaserStage`**, and its linear form predicts its output (1,000 random states and coefficients). Its flush clears a subnormal state.
- **Bit for bit the prototype's decided settings at host blocks 1, 37 and 4096**, at three knob sets (the defaults, the bottom, every knob near its top). A script of 18 events runs through each: every knob moving, several past their ranges, the LFO's gain and rate, and the switch off and on again.
- **A synced rate** (a dotted 1/8 at 128 BPM through `notePhaseIncrement()`) is the prototype's to the bit at each block.
- **18 deliberate breaks, every one told apart:**
  - second-order stages; a per-stage prewarp; no prewarp; every 2× sample; the 32-sample grid;
  - a unit-delay loop; peak compensation; power compensation; no loop highpass; a 100 Hz loop highpass; k 0.98;
  - the depth law; Width on the output; LR Offset all on the right; a triangle LFO; 1×; skipped ramps; a skip switch.
- **Off** is the input to the bit and at rest. **Silence** from the start is exact silence at rest. After a tone at Feedback 50%, the phaser is at rest within 2 s, and its output exact zero.
- **The clamps:** every knob past its range renders as its end. The latency is 3.18 samples.
- **A mono input stays mono** at LR Offset 0, and at any offset at Width 0.
- **No allocation**, through knob moves, a synced rate and the switch both ways.
- **The lifecycle contract.**

All pass in debug and relwithdebinfo.

### CPU (stage 2)

The same benchmark (a stereo 512-sample block at 48 kHz, a 110 Hz saw, the knobs of the CPU table above), the median of three runs, with the prototype's rows from the same runs:

| Case | the library, µs | the prototype, µs | change |
|---|---:|---:|---:|
| the decided phaser | 72.3 | 82.9 | −13% |
| a Spread ramp every block | 76.8 | 83.6 | −8% |
| off | 0.08 | 0.06 | — |

The gain is the cached ratios: six `fastExp2` a host sample fewer per channel while Spread is still, and six fewer per sample for both channels while it moves. The round trip is 17.0 µs of the 72.3, and the rest is the filtering and the coefficients. That is 0.68% of a core, stereo. Phase 3's options are the 32-sample grid (−24% in stage 1) and SIMD across the two channels.

## Tests

- [tests/dsp/effects/phaser_test.cpp](../../tests/dsp/effects/phaser_test.cpp): the library's `Phaser`, bit for bit the prototype's decided settings, and the deliberate breaks (12 cases; [As built](#tests-stage-2)).
- [tests/dsp/effects/phaser_candidates_test.cpp](../../tests/dsp/effects/phaser_candidates_test.cpp): the candidates' laws, the allpass, the ends, the middle notch, the loop, stability, silence, mono and width, the switch, block-size independence, allocation and lifecycle (9 cases).
- [tests/dsp/effects/phaser_report.cpp](../../tests/dsp/effects/phaser_report.cpp): every table above (`[phaser-report]`, hidden).
- [tests/dsp/benchmarks/phaser_benchmark.cpp](../../tests/dsp/benchmarks/phaser_benchmark.cpp): both CPU tables (`tools/bench.sh "[phaser]"`).

## References

- J. O. Smith, "The phasing effect" and "Allpass filters", in *Physical Audio Signal Processing*, CCRMA, online edition.
- U. Zölzer (ed.), *DAFX: Digital Audio Effects*, 2nd ed., Wiley, 2011, chs. 2–3 (filters, delays and modulators).
- J. Pekonen, V. Välimäki, J. Abel and J. O. Smith, "Spectral delay filters with feedback and time-varying coefficients", DAFx-09, 2009.
- V. Zavalishin, *The Art of VA Filter Design*, rev. 2.1.2, 2020: TPT integrators, one-pole and SVF allpasses, zero-delay feedback.
- W. M. Hartmann, "Flanging and phasers", *JAES* 26(6), 1978.
- LennarDigital, *Sylenth1 User Manual* v2.5, 2015, pp. 6, 9, 23–24, 32; the [changelog](https://lennardigital.com/sylenth1/whatsnew.php) and old news pages ([oldnews1](https://lennardigital.com/home/oldnews1.php), [oldnews2](https://www.lennardigital.com/home/oldnews2.php)); [KVR, v2.01](https://www.kvraudio.com/news/lennardigital_updates_sylenth1_to_v2_01_9890).
