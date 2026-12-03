# The EQ: bass and treble shelves, the 2-pole mode and automatic normalization

The fourth master effect (M1.7 task 4). Sylenth1's equalizer has "bass and treble adjustment by frequency and amplification" (manual p. 6), with four knobs: Bass, BassFreq, Treble and TrebleFreq (p. 25). It "will automatically normalize the volume level whenever bass or treble is added". Since v2.2 (2008) it has had a "2-pole equalizer mode for steeper curves", which the manual doesn't mention.

This page covers:
- what a shelving filter is, its first- and second-order forms, and what a shelf's "frequency" can mean;
- why the bilinear transform bends a shelf near Nyquist, why that matters for a TrebleFreq knob that reaches 28 kHz, and a first-order design matched to the analog magnitude;
- what "normalizing" a boost can mean: the peak, the loudness, or a shortcut, and how to compute each in real time without float losing the low end;
- what is known about Sylenth1's EQ;
- what stage 1 prototyped and measured, and what it recommends.

**Stage 1 is done (2026-11-29), and the project owner chose every recommendation the same day** ([The decision](#the-decision)). **Stage 2 built it** ([As built](#as-built)): `anoesis::dsp::effects::Equalizer`, its shelves behind the `EqShelf` interface.

## Theory

### A shelf: one band turned up

A **low shelf** raises everything below a frequency by a gain G and leaves everything above it alone. A **high shelf** does the same above a frequency. Between the two plateaus there is a transition, and its width and slope are what distinguish one shelf from another.

The simplest way to build one is to add a filtered copy of the input to the input:

  bass: y = x + (G − 1)·LP(x),  treble: y = x + (G − 1)·HP(x).

At G = 1 the correction is multiplied by exactly zero, so the shelf is the input to the bit. That is the manual's "If the Bass and Treble knob are both set to 0, the sound will be unchanged". It costs nothing to keep, so every candidate here is built that way.

**First order.** With a one-pole lowpass at ω_c, the bass shelf is

  H(s) = 1 + (G − 1)·ω_c/(s + ω_c) = (s + G·ω_c)/(s + ω_c):

- a pole at ω_c and a zero at G·ω_c;
- the boost is full below the pole and gone above the zero, so the transition spans a ratio of G in frequency: 2.5 octaves at +15 dB;
- the slope is at most 6 dB an octave, and the largest drop over one octave is 4.1 dB at +15 dB.

The treble shelf mirrors it: a pole at ω_c and a zero at ω_c/G.

**Second order.** A two-pole filter can make the transition steeper. A state-variable filter (SVF) has lowpass, bandpass and highpass outputs from one pair of poles, with damping R. Mixing them gives either of two shapes:
- **A true shelf:** y = x + (G − 1)·lp + 2R(√G − 1)·bp. Its numerator is s² + 2R√G·ω_c·s + G·ω_c², zeros √G above the poles with the poles' own damping. The response is monotonic. At R = 1/√2 the transition spans a ratio of √G, half the first-order one in octaves.
- **The band added:** y = x + (G − 1)·lp alone, the first-order recipe with a two-pole lowpass. Its zeros sit at √G·ω_c too, but with damping R/√G, so their Q grows with the gain. They pull the response *below* 0 dB just above the transition: a dip, then the shelf. This is a common mistake in simple EQs, and it is measured here (table 1).
- A third way to get two poles is **a cascade of two first-order shelves** of √G each: monotonic, with real poles, and less steep than the SVF shelf.

### What a shelf's frequency means

A shelf has no single natural frequency. It has a pole, a zero, and a range between them. A knob labelled with a frequency can mean any of three things:
- **the corner**: the boosted band's edge, the pole. For the bass shelf the boost is full below it and fades above it. At the corner a first-order shelf is √((1 + G²)/2), about 3 dB under the full boost at large gains. Moving the Bass knob doesn't move the corner.
- **the midpoint**: half the boost in dB, at the geometric mean of the pole and the zero. This is the usual convention for parametric and studio EQs (the RBJ cookbook's). The pole and zero move apart about it as the gain changes.
- **the outer end**: the zero. For the bass shelf the boost has (nearly) faded out by then; for the treble shelf it is where the boost begins.

For the same knob position these differ by a factor of up to G (first order) or √G (second order) in frequency: up to 2.5 octaves at +15 dB. The manual's wording, "the maximum bass frequency can be set using the Bassfreq knob", says the knob is the top of the bass band, which is the corner or the outer end, not a midpoint.

### The bilinear transform, prewarping and Nyquist

The trapezoidal (TPT, "zero-delay") filters used throughout this library ([filter-theory.md](filter-theory.md)) are the analog prototype under the bilinear transform. That maps the whole analog frequency axis onto 0 to Nyquist: analog Ω lands at digital ω where Ω = (2/T)·tan(ω/2). The consequences:
- **One frequency can be made exact** by prewarping: choosing g = tan(π·f/fs) puts that f exactly where the analog design has it. The phaser found that warping a multi-stage design about one point (its centre) keeps the point exact where warping each stage separately does not ([phaser.md](phaser.md)). The same holds for a shelf: warp the *knob's* frequency and scale g by the pole's ratio to it. Then the corner, the midpoint or the zero, whichever the knob means, is exact at every rate.
- **Everything is squeezed below Nyquist** ("cramping"). A high shelf reaches its full gain G exactly at Nyquist, whatever its frequency, because analog infinity maps there. Below Nyquist it is too low near the top for a high corner, and too high for an unwarped one.
- **A frequency at or above Nyquist can't be prewarped** (tan(π/2) is infinite), so it has to be clamped.

That matters here because **TrebleFreq reaches 28.16 kHz**, above Nyquist at 44.1 and 48 kHz. The analog design is still meaningful there. A treble shelf with its corner at 28 kHz boosts the audio band partly: +2.9 dB at 5 kHz and +10.5 dB at 20 kHz for a first-order shelf at +15 dB. A digital design should do the same at every sample rate, or the knob's top third means different things at 44.1 and 96 kHz.

### Matched design

A first-order section, H(z) = (b₀ + b₁z⁻¹)/(1 + a₁z⁻¹), has three coefficients. So it can match the analog magnitude at three frequencies exactly. Matching **DC, Nyquist and one frequency in between** (the shelf's midpoint, or fs/4 if that is higher) gives a section that follows the analog shelf closely up to Nyquist, whether the corner is above or below it. This is the idea of Vicanek's matched one-pole shelves and Massberg's analog-matched filters. The algebra closes:

- DC and Nyquist fix b₀ + b₁ = |H(0)|·(1 + a₁) and b₀ − b₁ = |H(π)|·(1 − a₁);
- the middle point then gives ((1 + a₁)/(1 − a₁))² = tan²(ω_m/2)·(|H(ω_m)|² − |H(π)|²)/(|H(0)|² − |H(ω_m)|²).

For either first-order shelf **the gain cancels out of that ratio**. It reduces to tan²(ω_m/2)·ω_c²(Ω_N² − Ω_m²)/(Ω_m²(Ω_N² + ω_c²)), with Ω_N = π·fs, so a₁ depends only on the pole. That is cheap, and it is exact near G = 1, where the two differences would otherwise cancel in float.

A matched section is a direct form, not a TPT one. Its float coefficients round near DC for a low pole, (b₀ + b₁)/(1 + a₁) with 1 + a₁ near zero: 1.4·10⁻⁴ relative at 20 Hz, 0.001 dB. Its coefficients change smoothly with the knobs, and as a first-order section it stays stable under modulation (|a₁| < 1 always). A matched *second-order* design exists too (Vicanek 2016), but it is considerably more involved. It is not prototyped here.

The classic one-pole lowpass of simple synth code, lp += a·(x − lp) with a = 1 − e^(−2πf/fs) ("exponential", impulse-invariant), works for any f too. Its highpass, x − lp, never reaches full gain at Nyquist, though, so its treble shelf is low everywhere (table 2).

### Normalizing a boost

"Normalize" has two common meanings in audio, and the manual's sentence fits both:
- **Peak normalization:** scale so the largest gain is 0 dB. The EQ then never makes any frequency louder than it came in. Boosting the bass is the same as cutting everything above the bass, so the sound gets quieter as more is "added".
- **Loudness normalization:** scale so the perceived level stays the same. A standard measure of perceived level is ITU-R BS.1770's K-weighting: a high shelf of about +4 dB above 2 kHz and a highpass below about 100 Hz, applied to the signal's power. Over pink noise (equal power per octave) the K-weighted power of the EQ's response is one number per setting.

Shortcuts for the peak:
- **"each"**: divide by Gb·Gt, each band by its own boost. Exact when the bands overlap completely, and far too much when they don't (−15 dB in the middle for two separate +15 dB shelves).
- **"larger"**: divide by max(Gb, Gt). Exact when the bands don't overlap, too little when they do: Bass at 880 Hz and Treble at 440 Hz both at +15 dB reach +26.6 dB together.
- **The exact peak** of |Hb·Ht| over frequency has no closed form for two shelves, but it can be found on a grid. A shelf is smooth, so 64 frequencies (DC, then 63 log-spaced from 10 Hz to Nyquist) are enough (table 4).

Both grid laws need the response evaluated in float at 64 frequencies whenever a knob moves. Two things matter there:
- **Float loses the low end if the response is built from z⁻¹.** At 10 Hz at 192 kHz, z⁻¹ is within float's rounding of 1, so 1 − z⁻¹ and every pole near DC cancel. The first prototype did that, and its peak law was off by +3.6/−4.7 dB over random settings. A bilinear filter's response is its analog prototype's at s = j·tan(ω/2), and a direct form's needs only 1 − cos ω (as 2 sin²(ω/2)) and sin ω, all exact in float. Stored that way per grid point, the error is +0.012/−0.002 dB.
- **|H|² needs no complex division.** |N|²/|D|² in real arithmetic is 20 times cheaper than `std::complex<float>` division, which takes the slow, fully IEEE-conforming path.

## Sylenth1: what is known

The evidence is in the inventory, [The EQ: what is known](../reference/sylenth1-features.md#the-eq-what-is-known), with questions EQ1–EQ13. In short:

- **The manual** (pp. 6, 9, 25, 32):
  - "Equalizer – Bass and treble adjustment by frequency and amplification." (p. 6)
  - Fourth in the chain: "distortion, followed by the phaser, chorus, equalizer, reverb, delay and finally the compressor." (p. 9)
  - "The equalizer can be used to make quick and simple adjustments to the bass and treble of the sound. The Bass knob will turn up the amount of bass, and **the maximum bass frequency** can be set using the Bassfreq knob. The treble can be adjusted in a similar way using the Treble and Treblefreq knobs. **If the Bass and Treble knob are both set to 0, the sound will be unchanged.** Note that the equalizer will **automatically normalize the volume level whenever bass or treble is added**." (p. 25)
  - One default CC: EQ Bass 119 (p. 32). Treble and the two frequencies have none.
  - Nothing about a 2-pole mode, though the v2.5 manual (2015) came out seven years after it: it describes only the four knobs.
- **The changelog:** v2.2 (15–17 Nov 2008, the developer's KVR post and the KVR and rekkerd news): "Added 2-pole equalizer mode for steeper curves." Nothing else in any changelog names the EQ.
- **The specification page:** "7 professional-quality sound effects: distortion, phaser, chorus, equalizer, delay, reverb and compression"; "Equalizer with bass and treble adjustment by frequency and amplification."
- **The third-party preset template** ([FXPSylenth1Preset.bt](https://github.com/perivar/AudioVSTToolbox/blob/master/PresetConverter/Assorted/FXPSylenth1Preset.bt) and its converter, Sylenth1Preset.cs):
  - `EQBass` "0 -> 15" and `EQTreble` "0 -> 15", printed linearly with the unit "dB";
  - `EQBassFreq` "13,75 -> 880" and `EQTrebleFreq` "440 -> 28160", converted by 13.75·e^(4.1589·v) and 440·e^(4.1589·v) (4.1589 = ln 64): six octaves each, exponential, A-1 to A5 and A4 to A10;
  - an on/off switch `XSwEQOnOff`;
  - **`ZEQMode`: `MODE_1_Pole` (0.0) or `MODE_2_Pole` (1.0)**, read only from presets of "newer versions of Sylenth". Older presets have no field, so they load in 1-pole mode.
- **A course summary** (a search engine's, of a Lynda.com/LinkedIn Learning lesson that couldn't be fetched) describes the EQ as simple shelves and the 2-pole mode as less subtle. Low confidence.
- **Nothing** gives the shelves' form, what the frequency marks, how the 2-pole mode is built, how the normalization is computed, or how TrebleFreq behaves above Nyquist.

Four readings follow from the sources:
- **Boost only.** Bass and Treble run 0–15 dB, 0 is "unchanged", and the knob "will turn up the amount". There is no cut.
- **1-pole mode is a first-order shelf, 2-pole mode a second-order one.** "1-Pole" and "2-Pole" name the filters' orders, and "steeper curves" is what a second pole buys.
- **The frequency is the top of the bass band** ("the maximum bass frequency"), and by symmetry the bottom of the treble band.
- **The normalization is automatic and always on.** There is no knob for it, and it acts "whenever bass or treble is added".

## The prototype

[eq_candidates.hpp](../../tests/dsp/effects/eq_candidates.hpp) has one stereo processor, `Equalizer`, on the library's `LinearSmoother`, with every candidate as a setting:

| Axis | Candidates (the default first) |
|---|---|
| The bands | each the input plus a correction (0 dB is the input to the bit); bass then treble, in series |
| 1-pole mode | one first-order section |
| 2-pole mode | an SVF shelf (R = 1/√2, zeros √G above the poles); the SVF band added (x + (G − 1)·lp); a cascade of two first-order sections of √G |
| The frequency | the corner (the pole at the knob); the midpoint; the outer end (the zero at the knob) |
| The map | matched (first-order sections: the analog magnitude at DC, Nyquist and the midpoint); bilinear (TPT, warped at the knob, clamped at 0.49 fs); unwarped (TPT, g = π·f/fs); exponential (first-order: lp += a·(x − lp)). The SVF shapes take bilinear for matched and exponential |
| Normalization | the peak (64-point grid); none; each (1/(Gb·Gt)); larger (1/max); loudness (K-weighted pink noise, 64-point grid, the trapezoid rule) |
| Its update | every host sample where a knob moved; or on a 32-sample grid counted from reset, aimed at each grid point where a knob moved and reached linearly by the next |
| The ramps | Bass and Treble 10 ms linear in dB, the frequencies 10 ms linear in octaves, at host samples; or steps |
| The mode change | a 10 ms crossfade, both modes running; or hard (the new mode's filters start empty) |
| The switch | a 10 ms crossfade; skip |
| Denormals | the states flushed below FLT_MIN once a block; not |

Each mode has its own filters, and a mode that has faded out is cleared, so it starts empty the next time. The phaser's and chorus's lessons are kept: a fade-out stops the effect at its last sample above 0, and the knobs' ramps stop with it. There is no oversampling: the EQ is linear and makes no harmonics. **At rest** means every state exactly 0.

The tests, [eq_candidates_test.cpp](../../tests/dsp/effects/eq_candidates_test.cpp) (14 cases), pin each law to its definition and check the following:
- the matched section meets the analog magnitude at its three points, for both shelves, at 44.1–96 kHz;
- **at 0 dB the output is the input to the bit**, for every candidate, in both modes, at the frequency knobs' extremes;
- the processor's response is its closed form to 0.009 dB from 20 Hz, with the normalization;
- DC gain G for the bass and Nyquist gain G for the bilinear treble; the corner's √((1 + G²)/2); the midpoint's half boost (within 0.001 dB, bilinear, warped at the knob, up to 15 kHz); the 2-pole mode steeper than the 1-pole; the SVF shelf monotonic and the band added dipping more than 1 dB below 0;
- the normalizations' formulas, the peak law's largest gain within −0.1/+0.01 dB of 0 with and without overlap, and "larger" overshooting by more than 3 dB where the bands overlap;
- stable with both boosts at +15 dB at the frequency knobs' extremes (TrebleFreq 28.16 kHz), every map and mode, 44.1–192 kHz;
- silence gives exact silence and the EQ at rest, at rest within 2 s at BassFreq 13.75 Hz, and a mono input stays mono;
- the switch: off is the input to the bit, skip is a fresh processor, and a crossfade is the input after its fade. The mode change: the 2-pole mode from empty filters at the sample (hard) or after the fade;
- the normalization's 32-sample grid settles on the per-sample value to the bit;
- **every setting is bit for bit the same at host blocks 1, 37 and 4096**, with a switch, a mode change and every knob moving;
- nothing allocates, and the lifecycle contract holds.

[eq_report.cpp](../../tests/dsp/effects/eq_report.cpp) (`[eq-report]`, about 2 s in relwithdebinfo) prints the tables below. All responses are evaluated in double from the processor's own coefficients and normalization gain, at 48 kHz unless a table says otherwise.

## What they measured

### 1. The shapes, and what the frequency means

Bass +15 dB at BassFreq 110 Hz, no normalization, the matched map (the SVF shapes bilinear): the gain in dB, the largest drop over an octave, and the lowest gain anywhere.

| Mode | Shape | The frequency | 27.5 Hz | 55 Hz | 110 Hz | 220 Hz | 440 Hz | 880 Hz | 1760 Hz | steepest, dB/oct | lowest |
|---|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1-pole | — | corner | 14.7 | 14.1 | 12.1 | 8.5 | 4.5 | 1.7 | 0.5 | 4.1 | 0.00 |
| 1-pole | — | midpoint | 13.7 | 11.4 | 7.5 | 3.6 | 1.3 | 0.4 | 0.1 | 4.1 | 0.00 |
| 1-pole | — | outer end | 10.5 | 6.5 | 2.9 | 0.9 | 0.3 | 0.1 | 0.0 | 4.1 | 0.00 |
| 2-pole | shelf | corner | 15.0 | 14.7 | 12.1 | 4.5 | 0.5 | 0.0 | 0.0 | 7.8 | 0.00 |
| 2-pole | shelf | midpoint | 14.9 | 13.7 | 7.5 | 1.3 | 0.1 | 0.0 | 0.0 | 7.8 | 0.00 |
| 2-pole | shelf | outer end | 14.5 | 10.5 | 2.9 | 0.3 | 0.0 | 0.0 | 0.0 | 7.8 | 0.00 |
| 2-pole | cascade | corner | 14.6 | 13.4 | 10.4 | 5.7 | 2.1 | 0.6 | 0.2 | 4.7 | 0.00 |
| 2-pole | cascade | midpoint | 14.0 | 11.8 | 7.5 | 3.2 | 1.0 | 0.3 | 0.1 | 4.7 | 0.00 |
| 2-pole | cascade | outer end | 12.9 | 9.3 | 4.6 | 1.6 | 0.4 | 0.1 | 0.0 | 4.7 | 0.00 |
| 2-pole | band added | corner | 14.9 | 14.4 | 10.7 | −2.0 | −2.6 | −0.6 | −0.2 | 13.2 | −4.99 |
| 2-pole | band added | midpoint | 14.7 | 12.9 | 3.6 | −4.3 | −1.1 | −0.3 | −0.1 | 13.2 | −4.99 |
| 2-pole | band added | outer end | 14.0 | 8.4 | −4.6 | −1.9 | −0.5 | −0.1 | −0.0 | 13.2 | −4.99 |

- **The meaning moves the band by up to 2.5 octaves.** At the same knob, the 1-pole shelf is +12.1 dB at 110 Hz with its corner there, +7.5 with its midpoint there, and +2.9 with its outer end there. Read as "the maximum bass frequency", the corner leaves the band below 110 Hz boosted and fades it out above. The outer end has the boost mostly gone by 110 Hz.
- **2-pole is steeper only as an SVF shelf**: a drop of 7.8 dB over the steepest octave against the 1-pole's 4.1, with the same three readings. The cascade of two first-order sections reaches only 4.7.
- **The band added dips 5 dB below unity** just above the transition (−2.0 dB at 220 Hz, −4.99 at worst, at every meaning). That is the zeros' growing Q. It is steeper than the shelf (13.2 dB/oct) only because of the dip.

### 2. The treble near Nyquist

Treble +15 dB at the corner, no normalization: the digital gain less the analog design's, dB, at four frequencies. Each mode's first three rows are the analog design's own gain.

| Mode | Map | Rate | TrebleFreq | 5 kHz | 10 kHz | 15 kHz | 20 kHz |
|---|---|---|---:|---:|---:|---:|---:|
| 1-pole | **analog** | — | 5.00 kHz | 12.12 | 14.07 | 14.56 | 14.75 |
| 1-pole | **analog** | — | 14.08 kHz | 6.46 | 10.52 | 12.38 | 13.32 |
| 1-pole | **analog** | — | 28.16 kHz | 2.87 | 6.46 | 8.90 | 10.52 |
| 1-pole | bilinear | 44.1 kHz | 5.00 kHz | −0.00 | +0.22 | +0.27 | +0.24 |
| 1-pole | bilinear | 44.1 kHz | 14.08 kHz | −2.26 | −1.42 | +0.32 | +1.46 |
| 1-pole | bilinear | 44.1 kHz | 28.16 kHz | −2.85 | −6.37 | −8.49 | −6.83 |
| 1-pole | bilinear | 96.0 kHz | 5.00 kHz | −0.00 | +0.05 | +0.06 | +0.06 |
| 1-pole | bilinear | 96.0 kHz | 14.08 kHz | −0.39 | −0.20 | +0.04 | +0.22 |
| 1-pole | bilinear | 96.0 kHz | 28.16 kHz | −1.19 | −1.83 | −1.64 | −1.09 |
| 1-pole | unwarped | 44.1 kHz | 5.00 kHz | +0.17 | +0.28 | +0.28 | +0.24 |
| 1-pole | unwarped | 44.1 kHz | 14.08 kHz | +0.26 | +0.95 | +1.52 | +1.59 |
| 1-pole | unwarped | 44.1 kHz | 28.16 kHz | +0.18 | +1.16 | +2.81 | +4.13 |
| 1-pole | unwarped | 96.0 kHz | 5.00 kHz | +0.04 | +0.06 | +0.07 | +0.07 |
| 1-pole | unwarped | 96.0 kHz | 14.08 kHz | +0.05 | +0.19 | +0.31 | +0.39 |
| 1-pole | unwarped | 96.0 kHz | 28.16 kHz | +0.04 | +0.22 | +0.50 | +0.80 |
| 1-pole | exponential | 44.1 kHz | 5.00 kHz | −2.43 | −2.52 | −2.56 | −2.62 |
| 1-pole | exponential | 44.1 kHz | 14.08 kHz | −4.28 | −5.88 | −6.48 | −6.93 |
| 1-pole | exponential | 44.1 kHz | 28.16 kHz | −2.67 | −5.83 | −7.84 | −9.22 |
| 1-pole | exponential | 96.0 kHz | 5.00 kHz | −1.13 | −1.16 | −1.17 | −1.17 |
| 1-pole | exponential | 96.0 kHz | 14.08 kHz | −2.38 | −2.98 | −3.14 | −3.20 |
| 1-pole | exponential | 96.0 kHz | 28.16 kHz | −2.07 | −4.06 | −5.01 | −5.50 |
| 1-pole | matched | 44.1 kHz | 5.00 kHz | +0.05 | +0.09 | +0.08 | +0.03 |
| 1-pole | matched | 44.1 kHz | 14.08 kHz | −0.04 | +0.22 | +0.35 | +0.18 |
| 1-pole | matched | 44.1 kHz | 28.16 kHz | −0.30 | −0.10 | +0.37 | +0.34 |
| 1-pole | matched | 96.0 kHz | 5.00 kHz | +0.01 | +0.02 | +0.02 | +0.02 |
| 1-pole | matched | 96.0 kHz | 14.08 kHz | −0.01 | +0.05 | +0.10 | +0.13 |
| 1-pole | matched | 96.0 kHz | 28.16 kHz | −0.07 | −0.04 | +0.07 | +0.18 |
| 2-pole shelf | **analog** | — | 5.00 kHz | 12.12 | 14.75 | 14.95 | 14.98 |
| 2-pole shelf | **analog** | — | 14.08 kHz | 1.70 | 8.58 | 12.61 | 14.08 |
| 2-pole shelf | **analog** | — | 28.16 kHz | 0.13 | 1.70 | 5.16 | 8.58 |
| 2-pole shelf | bilinear | 44.1 kHz | 5.00 kHz | −0.00 | +0.11 | +0.04 | +0.02 |
| 2-pole shelf | bilinear | 44.1 kHz | 14.08 kHz | −1.30 | −3.04 | +0.56 | +0.91 |
| 2-pole shelf | bilinear | 44.1 kHz | 28.16 kHz | −0.13 | −1.70 | −5.16 | −8.31 |
| 2-pole shelf | bilinear | 96.0 kHz | 5.00 kHz | −0.00 | +0.03 | +0.01 | +0.01 |
| 2-pole shelf | bilinear | 96.0 kHz | 14.08 kHz | −0.33 | −0.45 | +0.08 | +0.24 |
| 2-pole shelf | bilinear | 96.0 kHz | 28.16 kHz | −0.10 | −1.15 | −2.59 | −2.39 |
| 2-pole shelf | unwarped | 44.1 kHz | 5.00 kHz | +0.34 | +0.13 | +0.05 | +0.02 |
| 2-pole shelf | unwarped | 44.1 kHz | 14.08 kHz | +0.26 | +2.16 | +2.02 | +0.92 |
| 2-pole shelf | unwarped | 44.1 kHz | 28.16 kHz | +0.02 | +1.35 | +6.10 | +6.39 |
| 2-pole shelf | unwarped | 96.0 kHz | 5.00 kHz | +0.07 | +0.03 | +0.01 | +0.01 |
| 2-pole shelf | unwarped | 96.0 kHz | 14.08 kHz | +0.05 | +0.43 | +0.56 | +0.41 |
| 2-pole shelf | unwarped | 96.0 kHz | 28.16 kHz | +0.00 | +0.21 | +0.98 | +1.81 |
| 2-pole cascade | **analog** | — | 5.00 kHz | 10.40 | 13.44 | 14.25 | 14.57 |
| 2-pole cascade | **analog** | — | 14.08 kHz | 3.62 | 8.13 | 10.78 | 12.24 |
| 2-pole cascade | **analog** | — | 28.16 kHz | 1.15 | 3.62 | 6.12 | 8.13 |
| 2-pole cascade | bilinear | 44.1 kHz | 5.00 kHz | −0.00 | +0.36 | +0.45 | +0.41 |
| 2-pole cascade | bilinear | 44.1 kHz | 14.08 kHz | −1.71 | −1.79 | +0.48 | +2.39 |
| 2-pole cascade | bilinear | 44.1 kHz | 28.16 kHz | −1.14 | −3.59 | −5.99 | −6.53 |
| 2-pole cascade | bilinear | 96.0 kHz | 5.00 kHz | −0.00 | +0.07 | +0.10 | +0.11 |
| 2-pole cascade | bilinear | 96.0 kHz | 14.08 kHz | −0.33 | −0.27 | +0.06 | +0.35 |
| 2-pole cascade | bilinear | 96.0 kHz | 28.16 kHz | −0.55 | −1.43 | −1.75 | −1.40 |
| 2-pole cascade | matched | 44.1 kHz | 5.00 kHz | +0.06 | +0.14 | +0.13 | +0.06 |
| 2-pole cascade | matched | 44.1 kHz | 14.08 kHz | −0.22 | +0.08 | +0.44 | +0.28 |
| 2-pole cascade | matched | 44.1 kHz | 28.16 kHz | −0.15 | −0.08 | +0.44 | +0.46 |
| 2-pole cascade | matched | 96.0 kHz | 5.00 kHz | +0.01 | +0.03 | +0.04 | +0.04 |
| 2-pole cascade | matched | 96.0 kHz | 14.08 kHz | −0.04 | +0.02 | +0.11 | +0.18 |
| 2-pole cascade | matched | 96.0 kHz | 28.16 kHz | −0.10 | −0.19 | −0.11 | +0.07 |

Then the worst deviation anywhere from 20 Hz to 20 kHz, over Bass and Treble +15 dB at 13 positions of each frequency knob:

| Mode | Map | 44.1 kHz | 48 kHz | 96 kHz |
|---|---|---:|---:|---:|
| 1-pole | bilinear | −9.06 | −9.49 | −1.90 |
| 1-pole | unwarped | +3.86 | +3.29 | +0.71 |
| 1-pole | exponential | −7.18 | −6.95 | −4.50 |
| 1-pole | matched | +0.41 | +0.40 | +0.16 |
| 2-pole shelf | bilinear | −8.64 | −8.37 | −2.73 |
| 2-pole shelf | unwarped | +7.25 | +6.48 | +1.77 |
| 2-pole cascade | bilinear | −7.10 | −7.63 | −1.77 |
| 2-pole cascade | matched | +0.59 | +0.58 | −0.19 |

- **Bilinear can't follow a corner near or above Nyquist.** Clamped at 0.49 fs and warped, its treble shelf at TrebleFreq 28.16 kHz is 6–8.5 dB short of the analog design at 10–20 kHz at 44.1 kHz. The top of the knob then does much less at 44.1 kHz than at 96 kHz (1.1–1.8 dB short). The 2-pole SVF shelf has the same limit (−8.3 dB at 20 kHz).
- **Unwarped is the opposite**: too much near Nyquist, up to +4.1 dB in 1-pole mode and +6.4 in 2-pole.
- **Exponential is wrong everywhere**, even at TrebleFreq 5 kHz (−2.4 to −2.6 dB): its highpass x − lp never reaches full gain at Nyquist.
- **Matched stays within 0.4 dB of the analog design** at 44.1 and 48 kHz over every setting (0.16 at 96 kHz). The cascade of two matched sections stays within 0.6. With it, TrebleFreq means the same thing at every rate.

### 3. The normalizations

Eight settings under each law. First the response's largest gain, the quantity peak normalization sets to 0:

| Setting | none | each | larger | peak | loudness |
|---|---:|---:|---:|---:|---:|
| Bass +15 dB at 110 Hz | +15.0 | +0.0 | +0.0 | +0.0 | +9.5 |
| Bass +6 dB at 110 Hz | +6.0 | −0.0 | −0.0 | −0.0 | +5.0 |
| Treble +15 dB at 3.52 kHz | +14.9 | −0.1 | −0.1 | +0.0 | +3.2 |
| Treble +15 dB at 14.08 kHz | +13.8 | −1.2 | −1.2 | −0.0 | +6.2 |
| both +15 dB, 110 Hz and 3.52 kHz | +15.0 | −15.0 | +0.0 | +0.0 | +2.5 |
| both +15 dB, overlapping: 880 and 440 Hz | +26.6 | −3.4 | +11.6 | +0.0 | +5.1 |
| 2-pole shelf, both +15 dB, 110 Hz and 3.52 kHz | +15.0 | −15.0 | −0.0 | −0.0 | +2.6 |
| 2-pole band added, Bass +15 dB at 110 Hz | +15.0 | −0.0 | −0.0 | −0.0 | +10.7 |

The loudness change, K-weighted (BS.1770), on pink noise from 20 Hz to 20 kHz:

| Setting | none | each | larger | peak | loudness |
|---|---:|---:|---:|---:|---:|
| Bass +15 dB at 110 Hz | +5.5 | −9.5 | −9.5 | −9.5 | +0.0 |
| Bass +6 dB at 110 Hz | +1.0 | −5.0 | −5.0 | −5.0 | +0.0 |
| Treble +15 dB at 3.52 kHz | +11.7 | −3.3 | −3.3 | −3.2 | +0.0 |
| Treble +15 dB at 14.08 kHz | +7.5 | −7.5 | −7.5 | −6.2 | −0.0 |
| both +15 dB, 110 Hz and 3.52 kHz | +12.5 | −17.5 | −2.5 | −2.5 | +0.0 |
| both +15 dB, overlapping: 880 and 440 Hz | +21.6 | −8.4 | +6.6 | −5.1 | −0.0 |
| 2-pole shelf, both +15 dB, 110 Hz and 3.52 kHz | +12.4 | −17.6 | −2.6 | −2.6 | +0.0 |
| 2-pole band added, Bass +15 dB at 110 Hz | +4.3 | −10.7 | −10.7 | −10.7 | +0.0 |

The same on a 110 Hz saw (harmonics 1/n):

| Setting | none | each | larger | peak | loudness |
|---|---:|---:|---:|---:|---:|
| Bass +15 dB at 110 Hz | +10.2 | −4.8 | −4.8 | −4.8 | +4.6 |
| Bass +6 dB at 110 Hz | +2.8 | −3.2 | −3.2 | −3.2 | +1.8 |
| Treble +15 dB at 3.52 kHz | +4.4 | −10.6 | −10.6 | −10.5 | −7.3 |
| Treble +15 dB at 14.08 kHz | +1.3 | −13.7 | −13.7 | −12.4 | −6.2 |
| both +15 dB, 110 Hz and 3.52 kHz | +11.0 | −19.0 | −4.0 | −4.0 | −1.4 |
| both +15 dB, overlapping: 880 and 440 Hz | +22.4 | −7.6 | +7.4 | −4.2 | +0.9 |
| 2-pole shelf, both +15 dB, 110 Hz and 3.52 kHz | +10.3 | −19.7 | −4.7 | −4.7 | −2.0 |
| 2-pole band added, Bass +15 dB at 110 Hz | +8.1 | −6.9 | −6.9 | −6.9 | +3.8 |

And a full-scale 110 Hz saw's largest output sample (the input's is 0 dBFS):

| Setting | none | each | larger | peak | loudness |
|---|---:|---:|---:|---:|---:|
| Bass +15 dB at 110 Hz | +12.4 | −2.6 | −2.6 | −2.6 | +6.9 |
| Bass +6 dB at 110 Hz | +4.5 | −1.5 | −1.5 | −1.5 | +3.5 |
| Treble +15 dB at 3.52 kHz | +18.5 | +3.5 | +3.5 | +3.6 | +6.8 |
| Treble +15 dB at 14.08 kHz | +14.4 | −0.6 | −0.6 | +0.7 | +6.9 |
| both +15 dB, 110 Hz and 3.52 kHz | +14.5 | −15.5 | −0.5 | −0.5 | +2.1 |
| both +15 dB, overlapping: 880 and 440 Hz | +28.7 | −1.3 | +13.7 | +2.1 | +7.1 |
| 2-pole shelf, both +15 dB, 110 Hz and 3.52 kHz | +14.4 | −15.6 | −0.6 | −0.6 | +2.1 |
| 2-pole band added, Bass +15 dB at 110 Hz | +10.6 | −4.4 | −4.4 | −4.4 | +6.4 |

- **Without normalization a boost is a level change**: +1.0 to +21.6 dB of loudness on pink noise, and a full-scale saw's peak at +4.5 to +28.7 dBFS. Nothing in the chain clips (M1.8), so the next effect and the meter would see it.
- **The peak law does what "normalize" usually means**: no frequency ever comes out louder than it went in (+0.0 dB in every row, overlap included). The price is that adding bass or treble makes the sound quieter: −2.5 to −10.7 dB on pink noise, −3.2 to −12.4 dB on a saw. With both boosts up, it is a cut of the middle.
- **"larger" is the peak law wherever the bands don't overlap and each reaches its full boost below Nyquist.** A matched treble shelf near the top doesn't (−1.2 dB at 14.08 kHz), and where the bands overlap "larger" **overshoots by 11.6 dB**. **"each"** is the peak law for one band but cuts 15 dB too much for two separate ones.
- **The loudness law keeps pink noise's loudness to 0.0 dB** by construction, but not a real sound's: −7.3 to +4.6 dB on the saw, whose spectrum isn't pink. And it lets the peak gain reach +2.5 to +10.7 dB, so a full-scale saw peaks at up to +7.1 dBFS.
- **Even the peak law doesn't keep a waveform's peak.** Treble +15 dB at 3.52 kHz under the peak law cuts everything below the treble, yet a saw's samples reach +3.6 dBFS: the shelf's phase reshapes the saw's edge into an overshoot.

### 4. The grids

The peak law's largest gain, and the loudness law's pink-noise loudness, over 2000 random settings: every mode, shape, meaning and map, 44.1–192 kHz.

| Law | highest | lowest | median |
|---|---:|---:|---:|
| peak | +0.012 | −0.002 | −0.000 |
| loudness | +0.005 | −0.121 | +0.000 |

- **The 64-point peak grid is exact to +0.012/−0.002 dB**, built from tan(ω/2), 1 − cos ω and sin ω. Built from z⁻¹ in float, the first prototype's was off by +3.6/−4.7 dB at low cutoffs and high rates.
- **The loudness grid is within +0.005/−0.12 dB** with the trapezoid rule. A plain sum counted a boosted top octave twice over: −0.84 dB at worst.

### 5. A knob step at a sample

The click as energy above 1 kHz, re a unit step's, of the render less a 50 ms crossfade between the steady outputs before and after (the other effects' measure). The input is a 220 Hz sine at −6 dBFS, under the peak law. Under it, a boost is mostly a level change of everything else.

| Step | 1-pole matched, stepped | 1-pole matched, 10 ms ramp | 1-pole bilinear, stepped | 1-pole bilinear, 10 ms ramp | 2-pole shelf, stepped | 2-pole shelf, 10 ms ramp | 1-pole matched, 10 ms ramp, the 32-sample grid | 2-pole shelf, 10 ms ramp, the 32-sample grid |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Bass 0 → 15 dB | −20.5 | −47.8 | −12.9 | −49.9 | −12.1 | −49.6 | −46.9 | −48.6 |
| Treble 0 → 15 dB | −29.1 | −50.0 | −29.6 | −49.6 | −28.9 | −50.5 | −50.7 | −52.4 |
| BassFreq 55 → 440 Hz | −24.8 | −65.6 | −24.7 | −65.7 | −30.3 | −61.4 | −65.6 | −61.4 |
| TrebleFreq 1.76 → 14.08 kHz | −31.5 | −60.3 | −28.6 | −62.8 | −34.6 | −63.5 | −62.2 | −63.5 |

- **Stepped, the knobs click** (−12.1 to −34.6 dB). The worst is the Bass step's level change under the normalization: the whole 220 Hz tone drops by 15 dB at a sample.
- **A 10 ms ramp takes every step to −47.8 dB or below**, in either mode, as for every other knob. The frequencies ramp in octaves and are quieter still (−60.3 to −65.7 dB).
- **The normalization's 32-sample grid costs at most 0.9 dB of click** (−46.9 against −47.8 dB for the Bass step). It lags the coefficients by up to one grid interval (0.67 ms) while a knob moves.

### 6. The mode change and the switch

The same measure at a toggle, with Bass +12 dB at 110 Hz and Treble +12 dB at 5 kHz, under the peak law.

| Mode change | 1-pole → 2-pole | 2-pole → 1-pole |
|---|---:|---:|
| hard (the new filters empty) | −17.2 | −14.5 |
| 10 ms crossfade | −59.6 | −57.3 |

| Mode | Switching | on → off | off → on |
|---|---|---:|---:|
| 1-pole | skip | −11.7 | −15.7 |
| 1-pole | 10 ms crossfade | −49.4 | −50.4 |
| 2-pole | skip | −10.2 | −14.0 |
| 2-pole | 10 ms crossfade | −47.3 | −48.6 |

- **A hard mode change clicks** (−14.5 and −17.2 dB): the new mode's filters start empty and fill over the bass band's time constant. **A 10 ms crossfade with both modes running** takes it to −57 to −60 dB.
- **Skipping at the switch clicks** (−10.2 to −15.7 dB), as for every effect. A 10 ms crossfade takes it to −47 to −50 dB.

### 7. Silence

The time from the end of a 60 Hz tone at −1 dBFS to −120 dB re the tone and to exact zero, ms, and the subnormal outputs, with no flush-to-zero. Bass and Treble are +15 dB at BassFreq 13.75 Hz and TrebleFreq 440 Hz, the slowest poles, under the peak law. 20 s were rendered.

| Mode | Map | States flushed | −120 dB | exact zero | subnormal outputs |
|---|---|---|---:|---:|---:|
| 1-pole | matched | yes | 138 | 1011 | 2194 |
| 1-pole | matched | no | 138 | never (20 s) | 1815570 |
| 1-pole | bilinear | yes | 138 | 993 | 484 |
| 1-pole | bilinear | no | 138 | never (20 s) | 1815572 |
| 2-pole | bilinear | yes | 189 | 1397 | 1772 |

*Re-measured 2026-12-03 with the states flushed every 64 samples counted from the start, not once a block (M1.7 task 8, [effects-chain.md](effects-chain.md#as-built)): only the flushed rows' times to zero and subnormal counts moved. Once a block they read 1020 ms (3090 subnormal outputs), 1009 (2040) and 1415 (3162).*
| 2-pole | bilinear | no | 189 | never (20 s) | 1777202 |

- **Unflushed, the states never reach zero**: about 1.8 million subnormal outputs in 20 s, nearly every sample of both channels. Flushing ends it, and the EQ is at rest 1.0–1.4 s after the input stops at the lowest BassFreq.
- The flushed rows' few hundred to two thousand subnormal outputs come from between two flushes. They are outputs, not state.

### CPU

A stereo 512-sample block at 48 kHz: a 110 Hz saw at full scale, Bass +9 dB at 110 Hz, Treble +6 dB at 5 kHz. Measured in relwithdebinfo on the M1 Ultra, the median of three runs ([baselines.md](../performance/baselines.md)). "% of a core" is the block's time over its 10.67 ms.

| Candidate | µs | % of a core |
|---|---:|---:|
| **The defaults** (1-pole, matched, the peak law) | **8.2** | **0.08** |
| 1-pole bilinear | 7.4 | 0.07 |
| 1-pole exponential | 8.2 | 0.08 |
| 2-pole SVF shelf | 10.9 | 0.10 |
| 2-pole SVF band added | 10.9 | 0.10 |
| 2-pole cascade, matched | 8.3 | 0.08 |
| a Bass ramp every block, 1-pole / 2-pole: no normalization | 24.5 / 22.8 | 0.23 / 0.21 |
| the same, "larger" | 24.9 / 22.8 | 0.23 / 0.21 |
| the same, the peak law every host sample | 127.2 / 117.6 | 1.19 / 1.10 |
| the same, the loudness law every host sample | 127.1 / 118.5 | 1.19 / 1.11 |
| **the same, the peak law on the 32-sample grid** | **27.6 / 24.8** | **0.26 / 0.23** |
| the same, the loudness law on the 32-sample grid | 26.9 / 25.8 | 0.25 / 0.24 |
| off (skip) / off (crossfade finished) | 0.1 / 0.1 | 0.00 |

- **The EQ is the cheapest effect so far**: 0.08% of a core in 1-pole mode, 0.10% in 2-pole, with no oversampling.
- **A moving knob costs more than the filtering.** Recomputing the coefficients per host sample (a tan, an exp and a sqrt or two per band) takes a block from 8 to 24 µs. A grid normalization at every host sample adds another 100 µs. With complex float division it was 330 µs in 1-pole mode and 2.3 ms in 2-pole (22% of a core), before the |N|²/|D|² rewrite.
- **On the 32-sample grid, the peak law adds 3 µs to a moving knob**, and its click is within 0.9 dB of every host sample's (table 5).
- **Off costs nothing measurable.**

## Recommendations

*Stage 1's recommendations, as written. Where only the demo can settle a question, the recommendation is the working hypothesis, and the measurement is what makes it the safer default. Chosen by the project owner on 2026-11-29, every one ([The decision](#the-decision)).*

| # | Question | Recommendation | Why | Alternatives | Settled by |
|---|---|---|---|---|---|
| 1 | **The bands** | **Boost only**, Bass and Treble **0–15 dB, linear in dB** (the template). Each band is the input plus a correction, so **0 dB is the input to the bit**. Bass, then Treble, in series. | "If the Bass and Treble knob are both set to 0, the sound will be unchanged" and "will turn up the amount" (p. 25); the template's 0–15 in dB. At 0 dB every candidate is the input to the bit (tested). | Cut and boost (no source; a Phase 2 option). | EQ2 |
| 2 | **The frequencies** | **BassFreq 13.75–880 Hz and TrebleFreq 440–28160 Hz, exponential** (64^v), ramped in octaves. | The template's ranges and its converter's 13.75·e^(ln 64·v). | — | EQ3 |
| 3 | **1-pole mode** | **One first-order shelf.** | The mode's name, the v1 EQ (the field is absent from older presets). | — | EQ4 |
| 4 | **2-pole mode** | **An SVF shelf**, R = 1/√2: zeros √G above the poles with the poles' damping. | "Steeper curves" (v2.2): 7.8 dB over the steepest octave against 4.1, monotonic (table 1). | The cascade of two first-order sections (monotonic, matched to 0.6 dB, but only 4.7 dB/oct). The band added (a 5 dB dip below unity). | EQ4, EQ5 |
| 5 | **What the frequency means** | **The corner: the pole at the knob.** The bass band below BassFreq is boosted and fades above it; the treble band above TrebleFreq likewise. The Bass and Treble knobs don't move it. | "The maximum bass frequency" is the top of the bass band. The corner is the band's edge, about 3 dB under the full boost (table 1), and it stays put as the amount changes. | The midpoint (the studio convention: +7.5 dB at the knob at +15 dB, the band 1.25 octaves lower). The outer end (the boost all but gone by the knob). | EQ6 |
| 6 | **The map** | **First-order sections matched** to the analog magnitude at DC, Nyquist and the midpoint (or fs/4). **The 2-pole SVF shelf bilinear, warped at the knob**, clamped at 0.49 fs. | Matched is within 0.4 dB of the analog design at 44.1/48 kHz over every setting, where bilinear is 9 dB short at the top of TrebleFreq (table 2): the knob means the same at every rate. Warping at the knob keeps the knob's point exact (the phaser's lesson). | Bilinear for 1-pole too (TPT, but up to 9.5 dB short near the top of TrebleFreq at 44.1 and 48 kHz). A matched second-order shelf for 2-pole (Vicanek 2016; not prototyped). 2× oversampling for the treble. | EQ7 |
| 7 | **The normalization** | **The response's peak at 0 dB**: 1/max\|Hb·Ht\| over a 64-point grid (DC and 10 Hz to Nyquist), each point held as tan(ω/2), 1 − cos ω and sin ω, and \|H\|² as \|N\|²/\|D\|² in real arithmetic. | "Normalize" in its usual sense: no frequency ever louder than it came in, overlap included (+0.0 dB in every row of table 3a, where "larger" reaches +11.6). Exact to +0.012/−0.002 dB (table 4). The cost: adding bass or treble makes the sound quieter (−2.5 to −12.4 dB, tables 3b–3c). | Loudness (K-weighted pink noise at 0 dB; a real sound still moves −7 to +5 dB, and the peak gain reaches +10.7 dB). "larger" (cheapest, but +11.6 dB with overlap). None (boosts as level). | EQ8 |
| 8 | **The normalization's update** | **A 32-sample grid counted from reset**, aimed at each grid point where a knob moved since the last, reached linearly by the next. | 27.6 µs a block with a knob moving, against 127.2 every host sample, and within 0.9 dB of its click (tables 5, CPU). Settles on the per-sample value to the bit (tested). | Every host sample (1.2% of a core while a knob moves). | — |
| 9 | **The ramps** | **All four knobs 10 ms linear ramps** at host samples: Bass and Treble in dB, the frequencies in octaves. The coefficients every host sample. | −47.8 dB or below, against −12.1 to −34.6 stepped (table 5). As every other knob. | Steps. | EQ9 |
| 10 | **The mode change** | **A 10 ms crossfade, both modes running**; a mode faded out is cleared. | −57 to −60 dB, against −14.5 to −17.2 hard (table 6a). | Hard. | EQ10 |
| 11 | **The switch** | **A 10 ms crossfade.** Faded out, the EQ stops at the fade's last sample above 0, its ramps with it. | −47 to −50 dB, against −10 to −16 skipped (table 6b). The other effects' rule. | Skip. | EQ11 |
| 12 | **Oversampling** | **None** (1×, no latency). | A linear filter makes no harmonics. The manual gives none for the EQ. With the matched map, 2× would buy nothing for the 1-pole mode. | 2× for the 2-pole mode's top (+the round trip's 17 µs and 3.18 samples). | — |
| 13 | **Denormals and at rest** | **The states flushed below FLT_MIN once a block. At rest is every state exactly 0.** | Unflushed, they never reach zero (1.8 million subnormal outputs in 20 s, table 7). Flushed, at rest 1.0–1.4 s after the input at the lowest BassFreq. | — | — |
| 14 | **Stereo and modulation** | **Both channels the same**, no width. **No modulation**: the EQ is not among the 27 destinations (§6). | The manual describes no stereo control. | — | EQ12 |

### What the library needs (stage 2)

- **`effects/eq.hpp`**: `effects::Equalizer`, a stereo `BlockProcessor` (prepare, reset, process) with the four knobs as `LinearSmoother`s, the mode (`setTwoPole()`) and its crossfade, the switch, the normalization on its grid, `latencySamples()` (0) and `isAtRest()`. Its shelves sit behind one interface, so Phase 2 can add a mode as a type. A **shelf type** gives its coefficients for (side, gain, the knob's frequency, rate), its time-domain step and state, its flush, and its |H|² at a grid point. `MatchedFirstOrderShelf` and `SvfShelf` are the decided two, and `BasicEqualizer<OnePole, TwoPole>` is the decided pair.
- **The laws as `constexpr` or plain functions:** `boostDbFor()`, `bassHzFor()`, `trebleHzFor()`, the corner's cutoff, `matchedSection()`, the grids, `peakNormalization()`. The Rack module and Phase 2 reuse them.
- **Tests first:**
  - bit for bit the prototype's decided settings at host blocks 1, 37 and 4096, with every knob moving, a mode change and a switch, with no allocation;
  - the lifecycle contract; silence gives silence; 0 dB the input to the bit;
  - each law to its definition; the decided rows of tables 1, 2, 3a, 4, 5 and 6 as bounds;
  - deliberate breaks, each caught: bilinear for 1-pole, unwarped, exponential, the band added, the cascade, the midpoint, the outer end, "larger", "each", loudness, no normalization, z⁻¹ grid points, per-sample normalization, skipped ramps, a hard mode change, a skip switch, no flush.
- **CPU:** the coefficients per host sample are most of a moving knob's cost. A cheaper tan, exp and sqrt (the library's `fastExp2` for the gains, a polynomial tan) is stage 2's or Phase 3's.

### What this pushes on

- **M1.7 task 8 (the chain):** the EQ adds no latency and needs no oversampling, so it sits between the chorus's 2× domain and the reverb at the host rate.
- **M1.8 (the engine):** the engine owns one `effects::Equalizer` fourth in the chain. It takes no modulation. Its switch is `setEnabled()` and its mode `setTwoPole()`, each at the parameter's sample. `isAtRest()` is reached 1.0–1.4 s after the input stops at the lowest BassFreq. The peak law means **turning a band up never raises the level after the EQ**, so the gain staging of the reverb, delay and compressor that follow is unchanged by it.
- **M1.9 (the parameters):** six, persisted:
  - Bass 0–15 dB (CC 119);
  - BassFreq 13.75–880 Hz, exponential;
  - Treble 0–15 dB;
  - TrebleFreq 440–28160 Hz, exponential;
  - Mode 1-pole/2-pole (0 and 1 as the template; a preset without it loads as 1-pole);
  - on/off, automatable.
- **M1.10 (presets):** Copy and Paste carry the four knobs and the mode, not the checkbox, as the other effects' do.
- **M1.11 (the panel):** the checkbox, four knobs and the mode switch, with the readouts in dB and Hz.
- **R1 (the Rack module):** a stereo in and out, CV on Bass and Treble (in dB) and on the frequencies (1 V/oct, so a shelf can track pitch), and the mode switch.
- **Phase 2:** cut as well as boost, a mid band, a tilt EQ, a matched second-order shelf, and the normalization as a choice (peak, loudness or off).

## The decision

Chosen by the project owner on 2026-11-29: every recommendation and the hand-offs (Decisions log). Asked in particular, the owner chose the peak law over the loudness law and 1/max, the corner over the midpoint and the outer end, and the SVF shelf (bilinear) for 2-pole mode over a matched cascade.

- **The bands:** boost only, Bass and Treble 0–15 dB linear in dB; each band the input plus a correction, so 0 dB is the input to the bit; bass then treble.
- **The frequencies:** BassFreq 13.75 Hz·64^v, TrebleFreq 440 Hz·64^v, ramped in octaves.
- **1-pole mode:** one first-order shelf, **matched** to the analog magnitude at DC, Nyquist and the midpoint (or fs/4).
- **2-pole mode:** an SVF shelf, R = 1/√2, zeros √G above the poles; bilinear, warped at the knob, clamped at 0.49 fs.
- **The frequency:** the corner, the pole at the knob.
- **The normalization:** the response's peak at 0 dB, on a 64-point grid (DC and 10 Hz to Nyquist) held as tan(ω/2), 1 − cos ω and sin ω, |H|² as |N|²/|D|²; updated on a 32-sample grid counted from reset, reached linearly.
- **The ramps:** all four knobs 10 ms linear at host samples; the coefficients every host sample.
- **The mode change:** a 10 ms crossfade with both modes running; a mode faded out is cleared.
- **The switch:** a 10 ms crossfade; faded out, the EQ stops at the fade's last sample above 0, its ramps with it.
- **Oversampling:** none; no latency.
- **Denormals and at rest:** the states flushed once a block; at rest is every state exactly 0.
- **Stereo and modulation:** both channels the same; no modulation.
- **The library:** `effects/eq.hpp` in `anoesis::dsp::effects`, the shelves behind one interface.
- **The hand-offs** to task 8, M1.8, M1.9, M1.10, M1.11 and R1, as listed above.

## As built

*Amended 2026-12-03 (M1.7 task 8, [effects-chain.md](effects-chain.md#as-built)): The shelves' states are flushed every 64 host samples counted from the start (`flushGridSamples`), not once a block. Once a block, a decay to silence depended on the host's blocks below FLT_MIN; the chain's stage-1 test found it. The prototype changed with the library, so the bit-for-bit tests still hold; table 7's flushed rows moved by at most 18 ms and are re-measured.*

Stage 2 (2026-11-29) built the decision in `libs/dsp`, bit for bit the prototype's decided settings (`Settings{}` in [eq_candidates.hpp](../../tests/dsp/effects/eq_candidates.hpp)).

### The structure

[eq.hpp](../../libs/dsp/include/anoesis/dsp/effects/eq.hpp) has three parts:
- **The laws** as functions and constants: `eqBoostDbFor()` (0–15 dB), `eqBassHzFor()` and `eqTrebleHzFor()` (13.75 and 440 Hz × 64^v), `eqGainFor()` (exactly 1 at 0 dB), the ranges, and `eqPeakGrid()`, the normalization's 64 frequencies held as `EqGridPoint`s (tan(ω/2), 1 − cos ω, sin ω), computed in double at `prepare()`.
- **The shelf interface**, the `EqShelf` concept. A shelf type gives:
  - `design(side, gain, hz, rate)`: its coefficients for a band, the knob's frequency its corner;
  - `process(state, coefficients, x)`: one sample;
  - `power(coefficients, point)`: its |H|² at a grid point, in real arithmetic;
  - `flush(state)` and `isSilent(state)`.

  `MatchedShelf` (a first-order direct form matched at DC, Nyquist and the midpoint) and `SvfShelf` (a TPT state-variable shelf, Butterworth poles) meet it, and `eqPeakNormalization<Shelf>()` turns two bands into the normalization gain. A Phase 2 mode (a matched second-order shelf, a cut) is a type.
- **`BasicEqualizer<OnePole, TwoPole>`**, a `BlockProcessor`, with `using Equalizer = BasicEqualizer<MatchedShelf, SvfShelf>`. Its controls:
  - `setBass()`, `setBassFrequency()`, `setTreble()`, `setTrebleFrequency()`, each clamped to its range, each with an `…Immediately()` form for preset loads;
  - `setTwoPole()` (a 10 ms crossfade) and `setTwoPoleImmediately()`;
  - `setEnabled()` (a 10 ms crossfade) and `setEnabledImmediately()`;
  - `latencySamples()` (0) and `isAtRest()`.

[eq.cpp](../../libs/dsp/src/eq.cpp) holds the designs and the implementation, with `BasicEqualizer<MatchedShelf, SvfShelf>` explicitly instantiated (an `extern template` in the header). Per host sample, it:
1. takes the knobs' 10 ms ramps (Bass and Treble in dB, the frequencies in octaves), the mode's crossfade and the switch's gate;
2. for each mode that is running, redesigns its two bands if a knob moved, and steps its normalization on the 32-sample grid (aimed at each grid point where a knob moved since the last, reached linearly by the next; a mode coming in takes its normalization at once);
3. runs each running mode's bass then treble band on each channel, scales by its normalization, and crossfades the two modes while both run;
4. crossfades with the input while the switch fades.

Once a block it flushes every state below FLT_MIN.

### What differs from the prototype, and why

- **Only the decided path.** The library has no settings: the matched map, the SVF shelf, the corner, the peak law on its grid, the crossfades, the flush. The prototype's other candidates stay in `tests/` as the evidence and as the deliberate breaks. Its default normalization interval was moved to the decided 32 first, with its report unchanged (no table depended on the default).
- **The shelves are types.** The prototype switched on its settings per sample; the library chooses at compile time, which is most of why it is cheaper (below).
- **At rest when off.** Switched off and faded out, `isAtRest()` is true at once (silence in gives silence out), where the prototype looked at its stale states. That doesn't touch the output.

Every expression of the prototype's decided path is kept as written, operation for operation, so the output is the same to the bit, in debug and in relwithdebinfo, at 44.1, 48 and 96 kHz.

### Tests (stage 2)

[eq_test.cpp](../../tests/dsp/effects/eq_test.cpp) (11 cases):
- **The laws are the prototype's to the bit**, over 101 host values each, and both shelves meet `EqShelf`.
- **The designs and the grid are the prototype's to the bit**: every coefficient of both shelves for both sides at 4 gains, 6 frequencies and 4 rates, every grid point, and every |H|² at every grid point.
- **Bit for bit the prototype's decided settings at host blocks 1, 37 and 4096**, at three rates and three knob sets (the defaults, flat, every knob at its top in 2-pole mode). A script of 23 events runs through each: every knob moving, several past their ranges, the mode changed four times (twice with a knob moving inside its fade), and the switch off and on again with a knob moved while off.
- **16 deliberate breaks, every one told apart:**
  - the 2-pole band added and the cascade; the midpoint and the outer end;
  - bilinear, unwarped and exponential 1-pole maps;
  - no normalization, "each", "larger", loudness, the normalization every host sample;
  - skipped ramps, a hard mode change, a skip switch, no flush (seen in a second of silence after the input, where an unflushed state turns subnormal).
- **A knob moved during the switch-off's fade** gives the same bits at every block (the chorus's finding).
- **Off** is the input to the bit and at rest. **0 dB is the input to the bit** in either mode, at the frequency knobs' extremes.
- **Silence** from the start is exact silence at rest. After a tone at the lowest BassFreq the EQ is at rest within 2 s, in either mode, and its output exact zero.
- **The clamps:** every knob past its range renders as its end, in either mode. The latency is 0.
- **A mono input stays mono** through the script.
- **No allocation**, through knob moves, the mode change and the switch both ways.
- **The lifecycle contract**, in either mode.

### CPU (stage 2)

The library beside the prototype's decided setting in the same runs, the median of three ([baselines.md](../performance/baselines.md)); the input and knobs as [CPU](#cpu) above.

| Benchmark | the library, µs | the prototype, µs | % of a core (library) |
|---|---:|---:|---:|
| 1-pole | 7.9 | 8.7 | 0.07 |
| 2-pole | 8.1 | 10.9 | 0.08 |
| a Bass ramp every block, 1-pole | 23.3 | 28.1 | 0.22 |
| a Bass ramp every block, 2-pole | 19.2 | 25.9 | 0.18 |
| off | 0.1 | 0.1 | 0.00 |

- **9–26% cheaper than the prototype**, its per-sample branches on the settings gone; most visibly in 2-pole mode.
- **0.07–0.08% of a core at rest**, the cheapest effect; a moving knob 0.18–0.22%, its coefficients' tan, exp and sqrt per host sample (Phase 3's).

## Tests

- [tests/dsp/effects/eq_candidates_test.cpp](../../tests/dsp/effects/eq_candidates_test.cpp): the laws, the matched section, 0 dB to the bit, the closed form, the shapes and meanings, the normalizations and their grid, stability, silence and mono, the switch and the mode change, block-size independence, allocation and lifecycle (14 cases).
- [tests/dsp/effects/eq_report.cpp](../../tests/dsp/effects/eq_report.cpp): every table above (`[eq-report]`, hidden).
- [tests/dsp/effects/eq_test.cpp](../../tests/dsp/effects/eq_test.cpp): the library, bit for bit the prototype's decided settings, the deliberate breaks, off, silence, 0 dB, the clamps, mono, allocation and lifecycle (11 cases).
- [tests/dsp/benchmarks/eq_benchmark.cpp](../../tests/dsp/benchmarks/eq_benchmark.cpp): the CPU tables (`tools/bench.sh "[eq]"`).

## References

- R. Bristow-Johnson, "Cookbook formulae for audio EQ biquad filter coefficients" (the shelf's midpoint and slope conventions).
- V. Zavalishin, *The Art of VA Filter Design*, rev. 2.1.2, 2020, ch. 3–4 (the TPT one-pole and SVF, prewarping) and the SVF's shelving outputs.
- A. Simper, "Linear trapezoidal integrated state variable filter with low noise optimisation" and "Solving the continuous SVF equations using trapezoidal integration and equivalent currents", Cytomic, 2013–2021.
- M. Vicanek, "Matched One-Pole Digital Shelving Filters", 2019, and "Matched Second Order Digital Filters", 2016.
- M. Massberg, "Digital Low-Pass Filter Design with Analog-Matched Magnitude Response", AES 131st Convention, 2011.
- S. J. Orfanidis, "Digital Parametric Equalizer Design with Prescribed Nyquist-Frequency Gain", *JAES* 45(6), 1997.
- ITU-R BS.1770-4, *Algorithms to measure audio programme loudness and true-peak audio level*, 2015 (the K-weighting).
- LennarDigital, *Sylenth1 User Manual* v2.5, 2015, pp. 6, 9, 25, 32; the [specification](https://www.lennardigital.com/sylenth1/specs.php); the v2.2 announcement ([KVR forum](https://www.kvraudio.com/forum/viewtopic.php?t=233218), [KVR news](https://www.kvraudio.com/news/lennardigital_releases_sylenth1_v2_2_incl_au_and_x64_10392), [rekkerd.org](https://rekkerd.org/lennardigital-updates-sylenth1-to-v22/)).
- P. Ivar, [FXPSylenth1Preset.bt and Sylenth1Preset.cs](https://github.com/perivar/AudioVSTToolbox/tree/master/PresetConverter), the third-party preset template and converter.
