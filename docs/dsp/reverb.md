# The reverb: combs, feedback delay networks and plates; decay, damping, level and predelay

The fifth master effect (M1.7 task 5). Sylenth1's reverb is a "smooth reverb with adjustable pre-delay, damp, size and stereo width" (manual p. 6), with five knobs: Size, Damp, PreDelay, Width and Dry/Wet (p. 27). Size sets how slowly it decays, Damp how quickly the treble dies, PreDelay how long before it starts, and Width how wide it is, from mono at 0.

This page covers:
- how an algorithmic reverb is built: parallel combs and allpasses (Schroeder, Moorer, Freeverb), feedback delay networks (Jot), and a plate's figure-of-eight tank (Dattorro);
- how a decay time becomes a gain on each loop, and why setting that gain from each loop's own length matters;
- frequency-dependent decay: a lowpass, Jot's one-pole absorbent filter and where it breaks, and a first-order shelf in each loop;
- what makes a tail sound "metallic", and how to measure it: echo density and colouration;
- what a reverb's level can mean as its decay changes, a predelay that moves without changing pitch, stereo width, and why a long tail takes tens of seconds to reach zero in float;
- what is known about Sylenth1's reverb;
- what stage 1 prototyped and measured, and what it recommends.

**Stage 1 is done (2026-11-29), and the project owner chose every recommendation the same day** ([The decision](#the-decision)). **Stage 2 built it** ([As built](#as-built)): `anoesis::dsp::effects::Reverb`, its tank behind the `ReverbTank` interface.

## Theory

### A reverb as delays that feed back

A room's response to a click has three parts. First comes the direct sound. Then come a few distinct early reflections off the nearest surfaces. Last comes a dense tail that decays exponentially as each reflection loses energy to the walls and the air. Its **decay time**, T60, is the time it takes to fall 60 dB. High frequencies are absorbed more at each reflection, so the tail also gets darker as it decays.

An algorithmic reverb imitates the tail with delay lines that feed back into themselves. Each pass through a line is a "reflection". The line's gain per pass sets how fast the energy falls. A line of L samples at rate fs with gain g decays 20·log₁₀(g) dB every L/fs seconds, so

  g = 10^(−3·L / (fs·T60)).

A single line is a **comb filter**: it repeats every L samples and resonates at multiples of fs/L. One comb is an echo, not a reverb. What makes a reverb is many paths whose echoes pile up fast enough to blur into noise (**echo density**), with resonances packed closely enough that no single one rings out (**modal density**).

### Parallel combs and allpasses (Schroeder, Moorer, Freeverb)

Schroeder's 1962 design runs several combs in parallel, at mutually prime lengths so their echoes don't line up, then a chain of **allpass filters**. An allpass (w = x + g·w[−M], y = w[−M] − g·w) passes every frequency at unit gain but smears each echo into a train of decaying copies, which raises the echo density. Moorer (1979) put a one-pole lowpass inside each comb's loop, so the treble decays faster, like air and walls.

**Freeverb** (Jezar at Dreampoint, 2000, public domain) is the best-known example. Per channel it has eight lowpass-feedback combs of 1116 to 1617 samples at 44.1 kHz, summed, then four allpasses. The right channel's lines are 23 samples longer, which decorrelates the two channels. Its controls are room size (a feedback g = 0.7 + 0.28·size on every comb), damp (the lowpass's pole, 0.4·damp), width and wet/dry. That is the same set as Sylenth1's, less PreDelay. Many synth reverbs, SynthEdit's stock one among them, descend from it.

Its weaknesses are well known:
- **The combs are heard.** Eight combs give eight series of resonances. In the late tail each series rings at its own spacing, the "metallic" tail.
- **Echo density grows slowly.** The echoes only multiply through the four allpasses, not through the combs, which never feed each other.
- **One gain for every comb** means the longer combs decay more slowly than the shorter ones, so the tail's colour changes as it decays.
- **Lengths in samples**: at 96 kHz every line is half as long in time, so the reverb is smaller, brighter and shorter.

### Feedback delay networks (Jot)

A **feedback delay network** (FDN; Gerzon 1971, Stautner and Puckette 1982, Jot and Chaigne 1991) feeds every line's output into every line's input through a matrix. With N lines and an orthogonal matrix, energy circulates between the lines without being lost or gained. Each pass mixes every echo into every line, so the echo density grows exponentially, not linearly. The modal density is the total delay: N lines of 30 to 67 ms give about 2.3 modes per Hz.

- **The matrix.** A normalised Hadamard matrix (entries ±1/√N) is orthogonal and mixes maximally, and its fast transform costs N·log₂N additions, 24 for N = 8. A Householder matrix (I − 2/N·11ᵀ) is cheaper still, but mixes less: each line keeps most of itself.
- **The decay.** Each line's gain is set from its own length, g_i = 10^(−3·L_i/(fs·T60)). Then every line, and so the whole network, decays at exactly T60. This is Jot's insight: the decay time is a property of the network, not of a per-pass gain.
- **Input and output.** Each input is spread over the lines by a vector, and each output read from them by another. Orthogonal output vectors (here + − + − … for the left and + + − − … for the right) give uncorrelated channels.
- **Diffusion.** A few allpasses before the network smear the input so the first echoes are already dense.

### A plate tank (Dattorro)

Dattorro's 1997 design (after Griesinger) diffuses a mono input through four allpasses into a **figure-of-eight tank**. There are two halves, each a modulated allpass, a delay, a lowpass, a second allpass and a second delay, and each half's end feeds the other half's start. The output is summed from seven taps per channel at different points in the tank. It is smooth and dense in spectrum, but:
- its one loop is long (0.72 s at Dattorro's 29,761 Hz), so a decay shorter than the loop isn't a tail, just a few passes;
- the allpasses inside the loop ring on their own (the −0.7 allpass decays in about 0.44 s whatever the loop gain), which sets a floor under the decay time;
- it has one input, so a stereo input is summed to mono.

### Frequency-dependent decay

To make the treble decay faster, each loop gets a filter whose gain is below the loop's gain at high frequencies. There are three common forms:
- **A lowpass of fixed pole or cutoff** (Moorer, Freeverb). It is simple, but the decay it gives depends on how often each line is passed. Its pole in samples means something different at each rate.
- **Jot's one-pole absorbent filter.** It is a one-pole y = b·x + a·y[−1], designed so that its gain at DC is the loop's g₀ (decay T60) and at Nyquist g_N = g₀^r (decay T60/r). The pole is a = (g₀ − g_N)/(g₀ + g_N). It is exact at both ends, and every line darkens at the same rate. But when g_N ≪ g₀, which a long loop or a large ratio gives, the pole goes to 1. The filter then cuts nearly everything above a fraction of a hertz, and its own state takes tens of seconds to empty (table 3b).
- **A first-order shelf.** g_N·x + (g₀ − g_N)·LP(x), with LP a bilinear one-pole lowpass at a fixed crossover, folded into one first-order section. It is exact at DC (g₀) and at Nyquist (g_N), with its transition at the crossover whatever the gains. Its pole stays where the crossover puts it. At g_N = g₀ it is the gain alone, to the bit.

### Modulation, density and colouration

A time-invariant network has fixed resonances. In the late tail, where a few modes outlast the rest, they can be heard as a ringing pitch. Slowly moving each line's length by a few samples (0.3 ms at about 1 Hz) moves the modes back and forth, smearing them into bands. The tail then sounds like noise rather than a chord. The cost is a fractional read per line (cubic Hermite here, as the chorus's) and a little high-frequency loss at each pass from the interpolation.

Two measures make "metallic" a number:
- **Echo density** (Abel and Huang, 2006): over a 20 ms window, the share of samples more than one standard deviation from zero, divided by a Gaussian's share (0.3173). Sparse echoes give near 0; noise gives 1. The time it first reaches about 0.9 is a "mixing time".
- **Colouration**: the late tail's spectrum, with its decay taken out, against a third-octave smoothing of itself. For Gaussian noise the fine structure spreads by 5.6 dB, and almost no bin is 10 dB above the smoothing. Ringing modes spread it wider.

### Level

As Size grows, the same input makes more reverb: the energy of a loop's response is 1/(1 − g²). Three levels can be held fixed, but not two at once:
- **the steady power**, a sustained sound's reverb level: scale the input by √(1 − g²). A long decay then has a quieter onset;
- **the onset**, a click's first 80 ms: a fixed input gain. A sustained sound's reverb then grows by 7–11 dB from Size 0 to 10;
- **half-way in dB**, the geometric mean of the two gains: each moves by half as much.

### PreDelay

A predelay delays the wet's input. A change of the delay is the chorus's problem (chorus.md). A ramp moves the read and so shifts the pitch of everything in it: 140 ms over 10 ms is a read running 13 times faster than real time, backwards. A crossfade between a tap at the old delay and one at the new does no pitch shift and costs a second read for 10 ms. Held in whole samples, a predelay is an exact delay. The wet at 100 ms is the wet at 0, 4800 samples later, to the bit (tested).

### A long tail in float

A loop that decays 60 dB per T60 takes 12.7·T60 to fall from 0 dBFS to FLT_MIN (−759 dB), and longer with subnormals. At T60 = 2.5 s that is 30 s of a reverb that can't stop running, though nothing below −150 dB is audible at any bit depth. Flushing every write and state to 0 below a threshold ends the tail sooner. 2^−30 (−181 dB) gets there in under half the time and changes nothing at or above −181 dB.

## Sylenth1: what is known

The evidence is in the inventory, [The reverb: what is known](../reference/sylenth1-features.md#the-reverb-what-is-known), with questions RV1–RV16. In short:

- **The manual** (pp. 6, 9, 20, 27, 30, 32):
  - "Reverb – Smooth reverb with adjustable pre-delay, damp, size and stereo width." (p. 6)
  - Fifth in the chain: "distortion, followed by the phaser, chorus, equalizer, reverb, delay and finally the compressor." (p. 9)
  - "The size of the simulated room is controlled by the Size knob. A high value will generate a slowly decaying reverb, similar to what can be heard in a very large hall." (p. 27)
  - "The brightness of the reverb can be changed using the Damp knob. A high damping value attenuates the higher frequencies. Damping can also be thought of as a damping material that covers the walls of the room." (p. 27)
  - "With the PreDelay knob you can add a delay to start of the reverb. This can be compared to the distance of the walls that reflect the sound. Predelay can also be used to create rhythmic reverb bursts when the Size parameter is low for example." (p. 27)
  - "Setting the width to 0 makes the reverb mono, while setting it to 10 maximizes the stereo width." (p. 27)
  - "If an effect is turned off, it will stop processing and free up CPU time." (p. 20) "Some reverb VSTs consume a lot more CPU time than Sylenth1's reverb!" (p. 30)
  - Default CCs: Reverb Dry/Wet 91, Predelay 102, Damp 103, Size 104, Width 105 (p. 32).
- **The changelog:** v1.1 (23 Nov 2006): "Smoother dry/wet modulation for delay and reverb." Nothing else, in any version to v3.077, names the reverb.
- **The third-party preset template:** `ReverbSize` and `ReverbDamp` "0 -> 10", `ReverbPredelay` "0 -> 200" (ms), `ReverbWidth` and `ReverbDry_Wet` "0 -> 100" (%), and `XSwReverbOnOff`. PreDelay is in ms where the delay's times are note values, so it isn't synced.
- **Users:** "either full on or barely noticable", "a fine line between warm and barely noticable and full on church mania", "very digital. Metallic and thin" (2008); "just smooth" (2014); "that ugly metallic trail… Maybe it is a SynthEdit legacy reverb", used "with Damp set to max, and Size plus Dry/Wet almost to min" (2016); "a lot like a Quadraverb or Midiverb" (2023).
- **Nothing** gives the algorithm, the decay's range or law, Damp's frequency, the level's law or Dry/Wet's.

Four readings follow from the sources:
- **Size is the decay**, the room's size in the manual's metaphor. Nothing says the echoes' spacing changes.
- **Damp acts at each reflection** ("covers the walls"), so inside the loop.
- **PreDelay delays the wet**, and with a short Size makes a burst.
- **Users' descriptions fit a Schroeder–Moorer reverb.** "Metallic", the Freeverb-like knob set and the guess of a SynthEdit ancestor all point that way. That is the sound most users complain about, not one to copy (RV1).

## The prototype

[reverb_candidates.hpp](../../tests/dsp/effects/reverb_candidates.hpp) has one stereo processor, `Reverb`, on the library's `LinearSmoother`, `HermiteInterpolator` and `fastSinCos`, with every candidate as a setting:

| Axis | Candidates (the default first) |
|---|---|
| The topology | an FDN: 4 allpasses per channel (0.7, 0.7, 0.6, 0.6), 8 lines of 1307–2963 samples at 44.1 kHz (prime), a normalised Hadamard matrix; parallel combs: Freeverb's 8 combs and 4 allpasses (0.5) per channel, the right 23 samples longer; a plate: Dattorro's tank and taps |
| Size's law | the decay time, T60 = 0.6 s·(10.7/0.6)^Size (placeholders), each loop's gain from its own length; the feedback law, g = 0.7 + 0.28·Size on every pass (Freeverb's) |
| The lengths | in seconds (scaled to the rate); in samples at the reference rate |
| Damp's law | the treble's decay 16^Damp times faster, through a first-order shelf per loop (crossover 2 kHz, bilinear, warped there); the same through Jot's one-pole absorbent; a one-pole of pole 0.4·Damp (Freeverb's); a one-pole of cutoff 20 kHz·(1/40)^Damp |
| The input | stereo (the FDN: left into the even lines, right into the odd; the combs: each channel its own; the plate: always mono); mono, (L + R)/2 |
| The level | half-way in dB; the steady power (×√(1 − ḡ²)); the onset (a fixed gain). The three agree at Size 0, where the wet's power is the input's |
| Modulation | the FDN's 8 lines ±12 samples at 44.1 kHz, two sines (0.9 and 1.3 Hz) in quadrature, and the plate's tank allpasses ±16 at 29.76 kHz, 1 Hz, read through Hermite; none |
| PreDelay | 0–200 ms in whole samples on both channels; a change a 10 ms crossfade of taps; or a ramp of its own length, read through Hermite |
| The loops' update | on a 32-sample grid counted from reset; at every host sample where Size or Damp moved |
| Dry/Wet | equal power, sin((1 − w)·π/2) and sin(w·π/2), exactly 1 and 0 at the ends; linear |
| Width | mid/side on the wet, 0 mono |
| The switch | a 10 ms crossfade that fades the reverb's input too; skip |
| The ramps | Size, Damp, Width, Dry/Wet 10 ms linear at host samples; or steps |
| Denormals | every line write and loop state flushed to 0 below FLT_MIN; below a lower threshold (2^−50, 2^−30); never |

A fade-out stops the effect at its last sample above 0, and its ramps stop with it (the chorus's finding). Switched on again, it starts empty. There is no oversampling: a reverb is linear and makes no harmonics. **At rest** means every line silent for longer than any read reaches and every loop state exactly 0.

The library's `DelayLine` reads through an interpolator only. A whole-sample read through Hermite isn't the sample to the bit, and it costs four taps. So the prototype has its own `Line`, with an exact `tap()` and a Hermite `read()` (stage 2 adds a `tap()` to `DelayLine`).

The tests, [reverb_candidates_test.cpp](../../tests/dsp/effects/reverb_candidates_test.cpp) (13 cases), pin each law to its definition and check the following:
- Size's ends, a pass's gain giving −60 dB over T60, the absorbent filter's and the shelf's DC and Nyquist gains, the shelf's value at its crossover, both ratio laws' Nyquist gain g₀^16 at Damp 10 at 44.1 and 96 kHz, and **Damp 0 a pure gain** (a = b₁ = 0, b = g₀) under every law but the cutoff's;
- the Hadamard transform keeps a vector's energy, and applied twice is the identity;
- **Dry/Wet 0 is the input to the bit**, for every candidate;
- **the decay follows the law**: T60 within 10% of 1.42 s at Size 3 in all three topologies, and the feedback law's 0.6 s on the combs at Size 0;
- **PreDelay is an exact delay**: at 100 ms the wet is the wet at 0, 4800 samples later, to the bit, in every unmodulated topology;
- stable at Size 10, Damp 0, under both laws, every topology, 44.1–192 kHz;
- silence gives exact silence and the reverb at rest; at rest within 5 s at Size 0 when flushed below 2^−50 (the plate takes 4.6 s); a mono input stays mono at Width 0;
- the switch: off is the input to the bit, skip is a fresh processor, a crossfade is the input after its fade, and switched on again it starts empty;
- the loops' 32-sample grid settles on the per-sample filters and level, to the bit;
- the three levels agree at Size 0, and at Size 10 half is the geometric mean of the other two;
- **every setting is bit for bit the same at host blocks 1, 37 and 4096**, with a switch and every knob moving, and with a ramp across the switch off and on;
- nothing allocates, and the lifecycle contract holds.

The first run of the at-rest test found the one-pole absorbent's flaw. The plate at Size 0 and Damp 5 was still at 2·10⁻⁹ after 20 s, its loop filter's pole at 0.99999 (table 3b). The shelf law was added as the candidate that keeps the pole at the crossover.

[reverb_report.cpp](../../tests/dsp/effects/reverb_report.cpp) (`[reverb-report]`, about 6 s in relwithdebinfo) prints the tables below. T60 is from the Schroeder integral of the impulse response's energy, three times the time from −5 to −25 dB (T20), broadband or in an octave band (a second-order bandpass, Q √2). Everything is at 48 kHz unless a table says otherwise.

## What they measured

### 1. Size

T60 (s) at five positions, Damp 0, the FDN and the plate modulated. Then the share of the knob below 2 s and the ratio of the decay at Size 10 to Size 9, both from each law's own curve.

| Topology | Size's law | 0 | 2.5 | 5 | 7.5 | 10 | knob below 2 s | 9 → 10 |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| parallel combs | decay time | 0.60 | 1.23 | 2.54 | 5.20 | 10.6 | 42% | ×1.33 |
| parallel combs | feedback | 0.64 | 0.86 | 1.29 | 2.39 | 11.0 | 71% | ×2.43 |
| FDN | decay time | 0.56 | 1.14 | 2.34 | 4.79 | 9.86 | 42% | ×1.33 |
| FDN | feedback | 0.87 | 1.17 | 1.75 | 3.22 | 14.9 | 54% | ×2.43 |
| plate | decay time | 0.50 | 1.22 | 2.53 | 4.92 | 9.89 | 42% | ×1.33 |
| plate | feedback | 6.56 | 8.90 | 13.2 | 24.4 | 110.7 | 0% | ×2.43 |

- **The decay-time law is the law in every topology**: the combs to 1%. The modulated FDN is 7–8% short (9.86 against 10.7 s at Size 10), because Hermite's reads lose a little treble at each pass. Unmodulated it is on the law (table 3, Damp 0: 2.50–2.54 s against 2.53). Each unit of Size multiplies the decay by the same 1.33.
- **The feedback law crowds the knob**: on the combs, 71% of it is under 2 s, and the last unit multiplies the decay by 2.43 (4.5 to 11 s). That fits users' "either full on or barely noticeable" and "a fine line between warm… and full on church mania".
- **The feedback law ties the decay to the lines' lengths.** The same knob gives 0.9–15 s on the FDN and 6.6–111 s on the plate, whose passes are long.
- **The plate can't decay faster than its tank**: 0.50 s at Size 0, where its loop (0.72 s) is longer than the decay and its in-loop allpasses ring on their own.

### 2. The sample rate

The onset (ms, as table 4) and T60 (s) in the 500 Hz and 8 kHz octaves at Size 5, Damp 5, unmodulated, at three rates.

| Topology | Lengths | Size's law | Damp's law | Rate | onset | 500 Hz | 8 kHz | 8 kHz / 500 Hz |
|---|---|---|---|---:|---:|---:|---:|---:|
| parallel combs | in seconds | decay time | ratio, shelf | 44.1 kHz | 25.3 | 2.20 | 0.69 | 0.31 |
| parallel combs | in seconds | decay time | ratio, shelf | 48.0 kHz | 25.3 | 2.19 | 0.70 | 0.32 |
| parallel combs | in seconds | decay time | ratio, shelf | 96.0 kHz | 25.3 | 2.19 | 0.70 | 0.32 |
| parallel combs | in samples | decay time | ratio, shelf | 44.1 kHz | 25.3 | 2.20 | 0.69 | 0.31 |
| parallel combs | in samples | decay time | ratio, shelf | 48.0 kHz | 23.2 | 2.18 | 0.69 | 0.32 |
| parallel combs | in samples | decay time | ratio, shelf | 96.0 kHz | 11.6 | 2.15 | 0.69 | 0.32 |
| parallel combs | in samples | feedback | coefficient | 44.1 kHz | 25.3 | 1.26 | 0.78 | 0.62 |
| parallel combs | in samples | feedback | coefficient | 48.0 kHz | 23.2 | 1.16 | 0.75 | 0.64 |
| parallel combs | in samples | feedback | coefficient | 96.0 kHz | 11.6 | 0.59 | 0.48 | 0.81 |
| parallel combs | in seconds | decay time | coefficient | 44.1 kHz | 25.3 | 2.49 | 1.24 | 0.50 |
| parallel combs | in seconds | decay time | coefficient | 48.0 kHz | 25.3 | 2.49 | 1.32 | 0.53 |
| parallel combs | in seconds | decay time | coefficient | 96.0 kHz | 25.3 | 2.51 | 1.82 | 0.72 |
| FDN | in seconds | decay time | ratio, shelf | 44.1 kHz | 29.6 | 2.19 | 0.71 | 0.32 |
| FDN | in seconds | decay time | ratio, shelf | 48.0 kHz | 29.6 | 2.19 | 0.71 | 0.32 |
| FDN | in seconds | decay time | ratio, shelf | 96.0 kHz | 29.6 | 2.19 | 0.70 | 0.32 |
| FDN | in seconds | decay time | cutoff | 44.1 kHz | 29.6 | 2.25 | 0.47 | 0.21 |
| FDN | in seconds | decay time | cutoff | 48.0 kHz | 29.6 | 2.25 | 0.47 | 0.21 |
| FDN | in seconds | decay time | cutoff | 96.0 kHz | 29.6 | 2.25 | 0.45 | 0.20 |
| plate | in seconds | decay time | ratio, shelf | 44.1 kHz | 8.9 | 2.57 | 1.11 | 0.43 |
| plate | in seconds | decay time | ratio, shelf | 48.0 kHz | 8.9 | 2.58 | 1.11 | 0.43 |
| plate | in seconds | decay time | ratio, shelf | 96.0 kHz | 8.9 | 2.58 | 1.10 | 0.43 |

- **Freeverb's way, lengths in samples with the feedback law and the coefficient damp, is a different reverb at 96 kHz**: the onset halves (25.3 to 11.6 ms), the decay halves (1.26 to 0.59 s at 500 Hz), and it gets brighter (the 8 kHz ratio 0.62 to 0.81).
- **The decay-time law keeps the decay whatever the lengths**, because each gain comes from its own line's length. Only the onset and the echoes' spacing still move with the rate in samples. In seconds, everything is the same at every rate.
- **The coefficient damp law depends on the rate** even in seconds (the 8 kHz ratio 0.50 to 0.72), because its pole is per sample. The shelf law and the cutoff law are the same at every rate.

### 3. Damp

T60 (s) in four octave bands at five positions: the FDN unmodulated at Size 5, 2.53 s at DC.

| Damp's law | Damp | 250 Hz | 1 kHz | 4 kHz | 8 kHz | 8 kHz / 250 Hz |
|---|---:|---:|---:|---:|---:|---:|
| ratio, shelf | 0.0 | 2.50 | 2.54 | 2.53 | 2.53 | 1.01 |
| ratio, shelf | 2.5 | 2.41 | 2.12 | 1.47 | 1.33 | 0.55 |
| ratio, shelf | 5.0 | 2.37 | 1.83 | 0.90 | 0.71 | 0.30 |
| ratio, shelf | 7.5 | 2.30 | 1.67 | 0.66 | 0.41 | 0.18 |
| ratio, shelf | 10.0 | 2.27 | 1.58 | 0.59 | 0.32 | 0.14 |
| ratio, one-pole | 0.0 | 2.50 | 2.54 | 2.53 | 2.53 | 1.01 |
| ratio, one-pole | 2.5 | 2.48 | 2.50 | 2.31 | 2.04 | 0.82 |
| ratio, one-pole | 5.0 | 2.47 | 2.44 | 1.99 | 1.52 | 0.61 |
| ratio, one-pole | 7.5 | 2.43 | 2.30 | 1.45 | 0.94 | 0.39 |
| ratio, one-pole | 10.0 | 2.28 | 1.62 | 0.64 | 0.33 | 0.15 |
| coefficient | 0.0 | 2.50 | 2.54 | 2.53 | 2.53 | 1.01 |
| coefficient | 2.5 | 2.48 | 2.47 | 2.20 | 1.84 | 0.74 |
| coefficient | 5.0 | 2.47 | 2.43 | 1.95 | 1.47 | 0.59 |
| coefficient | 7.5 | 2.46 | 2.38 | 1.71 | 1.20 | 0.49 |
| coefficient | 10.0 | 2.43 | 2.31 | 1.49 | 0.98 | 0.40 |
| cutoff | 0.0 | 2.48 | 2.48 | 2.27 | 1.97 | 0.80 |
| cutoff | 2.5 | 2.44 | 2.36 | 1.59 | 1.08 | 0.44 |
| cutoff | 5.0 | 2.38 | 1.91 | 0.88 | 0.47 | 0.20 |
| cutoff | 7.5 | 2.14 | 1.20 | 0.36 | 0.24 | 0.11 |
| cutoff | 10.0 | 1.50 | 0.59 | 0.22 | 0.21 | 0.14 |

Then the one-pole ratio law on a long pass. This is the plate at Size 0 (0.6 s) and Damp 5, unmodulated: the loop filter's pole, the decay at 1 kHz, and the time from a 100 ms tone's end to exact zero, flushed below 2^−50.

| Damp's law | the pole | T60 at 1 kHz | to zero |
|---|---:|---:|---:|
| ratio, shelf | 0.767327 | 0.57 | 4.5 s |
| ratio, one-pole | 0.999991 | 0.55 | > 60 s |

- **The shelf spreads Damp over the knob**: at 8 kHz the ratio falls steadily from 1.01 to 0.55, 0.30, 0.18 and 0.14, while 250 Hz stays within 10% of its decay. Damp 0 is flat.
- **The one-pole ratio law does little until the top of the knob** (8 kHz still 0.61 of 250 Hz at Damp 5, against the shelf's 0.30). Then it collapses at Damp 10, when its pole moves down from near 0.
- **On a long pass the one-pole's pole reaches 1** (0.999991): a lowpass at about 0.07 Hz, whose state takes more than a minute to empty after a 0.6 s reverb. The shelf's pole stays at the crossover (0.767).
- **The coefficient law is mild**: at Damp 10 the 8 kHz decay is still 0.40 of the bass's. Freeverb's pole range (0.4 at most) was tuned for its own comb lengths at 44.1 kHz.
- **The cutoff law isn't flat at Damp 0** (8 kHz at 0.80: a 20 kHz one-pole still cuts), and at Damp 10 it cuts the low mids too (1 kHz at 0.59 s, 250 Hz at 1.50).

### 4. The tail's texture

The onset (the first sample within 40 dB of the response's peak), the echo density at four times, the time it first reaches 0.9, and the colouration of the late tail (0.2–0.9 s). Size 5, Damp 0, PreDelay 0, the left channel.

| Topology | Modulated | onset, ms | 10 ms | 50 ms | 100 ms | 200 ms | dense by | spread, dB | bins > 10 dB |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| parallel combs | — | 25.3 | 0.00 | 0.43 | 0.66 | 0.63 | > 300 ms | 16.5 | 0.15% |
| FDN | no | 29.6 | 0.00 | 0.37 | 0.90 | 0.94 | 96 ms | 10.0 | 0.85% |
| FDN | yes | 29.7 | 0.00 | 0.50 | 0.93 | 1.00 | 92 ms | 6.1 | 0.09% |
| plate | no | 8.9 | 0.03 | 0.51 | 0.51 | 0.71 | > 300 ms | 5.7 | 0.00% |
| plate | yes | 8.9 | 0.03 | 0.54 | 0.48 | 0.79 | > 300 ms | 6.1 | 0.13% |

- **The parallel combs are the metallic one**: their late spectrum spreads 16.5 dB about its smoothing, three times noise's 5.6, and the echo density never passes 0.66. Users' "metallic and thin" is what this structure sounds like.
- **The modulated FDN is noise-like by 92 ms**: echo density 1.00 at 200 ms and a spread of 6.1 dB. Unmodulated, it is as dense but rings more in its late tail (10.0 dB, 0.85% of bins 10 dB up), which is what the modulation is for.
- **The plate's spectrum is smooth (5.7 dB) but its density builds slowly** (0.71–0.79 at 200 ms), and its onset is the shortest (8.9 ms).
- **Every topology has an onset of its own at PreDelay 0**: 25–30 ms for the combs and the FDN (their shortest lines), 9 ms for the plate. PreDelay adds to it.

### 5. The level

The wet's steady power on white noise (its impulse response's energy) and its onset (the energy of its first 80 ms), dB re the input per channel, Damp 0. The three levels are calibrated to the input's power at Size 0.

| Topology | Level | steady: Size 0 | 5 | 10 | onset: Size 0 | 5 | 10 |
|---|---|---:|---:|---:|---:|---:|---:|
| parallel combs | power | 0.0 | 0.1 | 0.1 | −3.6 | −8.5 | −14.4 |
| parallel combs | half | 0.0 | 2.6 | 5.6 | −3.6 | −5.9 | −8.8 |
| parallel combs | none | 0.0 | 5.2 | 11.2 | −3.6 | −3.4 | −3.3 |
| FDN | power | −0.0 | −0.9 | −2.3 | −4.1 | −8.7 | −14.5 |
| FDN | half | −0.0 | 1.4 | 2.9 | −4.1 | −6.4 | −9.3 |
| FDN | none | −0.0 | 3.7 | 8.1 | −4.1 | −4.1 | −4.1 |
| plate | power | 0.0 | 0.8 | 2.3 | −5.5 | −6.1 | −9.7 |
| plate | half | 0.0 | 1.1 | 4.5 | −5.5 | −5.8 | −7.6 |
| plate | none | 0.0 | 1.5 | 6.6 | −5.5 | −5.5 | −5.5 |

- **With a fixed input gain, a sustained sound's reverb grows by 6.6–11.2 dB from Size 0 to 10**, at the same Dry/Wet. That is another way to get "full on or barely noticeable".
- **Holding the steady power instead makes a click's reverb 10 dB quieter at Size 10.** The √(1 − ḡ²) estimate is exact for the combs (0.0–0.1 dB) and within 2.3 dB for the FDN and the plate, whose diffusers and taps it ignores.
- **Half-way splits it**: on the FDN the steady level rises 2.9 dB and the onset falls 5.2 dB across the knob.

### 6. Stereo

The wet tail's L/R correlation (50–500 ms after an impulse on both channels) at three Widths. Then, for an impulse on the left alone, the wet's right channel re its left. Then, for an impulse in anti-phase (L = 1, R = −1), the wet's energy re an impulse on both. Size 5, Damp 0.

| Topology | Input | Width 0 | 50% | 100% | left alone: R re L | anti-phase |
|---|---|---:|---:|---:|---:|---:|
| parallel combs | stereo | 1.00 | 0.62 | 0.03 | −inf | 0.0 |
| parallel combs | mono | 1.00 | 0.62 | 0.03 | −0.1 | exact 0 |
| FDN | stereo | 1.00 | 0.59 | −0.01 | 0.1 | −0.0 |
| FDN | mono | 1.00 | 0.61 | 0.01 | 0.0 | exact 0 |
| plate | mono (its tank) | 1.00 | 0.62 | 0.02 | −0.0 | exact 0 |

- **Width works the same in every topology**: 1.00 at 0 (mono, as the manual says), about 0.6 at 50%, uncorrelated at 100%.
- **A mono-summed input loses every anti-phase sound** (exact silence). A wide unison or a chorus's side content gets no reverb at all. The plate's single input always does this.
- **The combs' stereo input keeps a hard-panned sound on its own side** (no reverb at all on the other side), because their channels never meet. The FDN's matrix spreads it evenly and still reverberates the anti-phase input.

### 7. Dry/Wet

The dry's and the wet's gains and the output's power on white noise, dB re the input (the FDN at Size 5; the wet's power measured).

| Law | Dry/Wet | dry | wet | output |
|---|---:|---:|---:|---:|
| linear | 25% | −2.5 | −12.0 | −1.9 |
| linear | 50% | −6.0 | −6.0 | −2.3 |
| linear | 75% | −12.0 | −2.5 | −0.8 |
| equal power | 25% | −0.7 | −8.3 | 0.2 |
| equal power | 50% | −3.0 | −3.0 | 0.7 |
| equal power | 75% | −8.3 | −0.7 | 1.2 |

- **The wet is uncorrelated with the dry**, unlike the distortion's, phaser's and chorus's, so their powers add. A linear mix dips 2.3 dB at 50%. Equal power keeps the output within 1.2 dB of the input.
- Written as sin((1 − w)·π/2) and sin(w·π/2), the equal-power gains are exactly 1 and 0 at both ends in float, so Dry/Wet 0 is the input to the bit (tested). cos(π/2) in float is −4.4·10⁻⁸, not 0.

### 8. A knob step at a sample

The click (energy above 1 kHz re a unit step, the other effects' measure): a 220 Hz sine at −6 dBFS faded in over 50 ms, the step at 1.6 s; the FDN, Size 2, Damp 2, PreDelay 50 ms, Dry/Wet 50%.

| Step | stepped | 10 ms ramp, the loops on the 32-sample grid | 10 ms ramp, the loops every host sample |
|---|---:|---:|---:|
| Size 2 → 8 | −54.8 | −71.5 | −87.9 |
| Damp 2 → 10 | −75.8 | −85.1 | −107.4 |
| Width 100 → 0% | −27.5 | −59.7 | −59.7 |
| Dry/Wet 50 → 100% | −20.9 | −48.6 | −48.6 |

PreDelay's changes, which move the read position: the click, and for a ramp the read's speed re real time while it moves (1 plays at pitch, 0 stands still, below 0 runs backwards).

| Step | stepped | 10 ms crossfade of taps | 10 ms ramp | 100 ms ramp |
|---|---:|---:|---:|---:|
| PreDelay 50 → 190 ms | −46.5 | −86.5 | −32.6 (−13.00) | −61.4 (−0.40) |
| PreDelay 50 → 55 ms | −50.9 | −90.9 | −70.1 (0.50) | −89.6 (0.95) |
| PreDelay 50 → 2 ms | −53.7 | −88.0 | −32.1 (5.80) | −69.7 (1.48) |

- **Width and Dry/Wet click when stepped** (−20.9 and −27.5 dB). A 10 ms ramp takes them to −48.6 and −59.7, as for every other effect's knobs.
- **Size and Damp barely click even stepped** (−54.8 and −75.8): a loop gain's step changes the tail's decay, not its level. Ramped with the loops on the 32-sample grid they are at −71.5 and −85.1. Every host sample is quieter still, but table 11 shows what it costs.
- **A PreDelay ramp is a pitch shift**: at 10 ms, the read runs 13 times faster than real time, backwards, and clicks at −32.6 dB. At 100 ms it is a glide of the whole wet. **A 10 ms crossfade of taps** is the cleanest (−86.5 to −90.9 dB), with no pitch at all.
- (The first run stepped PreDelay from 50 to 0 ms: exactly 11 cycles of the 220 Hz tone, so the step was inaudible to the measure. 50 → 2 ms replaced it.)

### 9. The switch

The click at a toggle, the sine as in table 8, Size 5, Damp 2, Dry/Wet 50%, against a 50 ms crossfade to or from the reverb running all along.

| Topology | Switching | The reverb's input | on → off | off → on |
|---|---|---|---:|---:|
| parallel combs | skip | as it is | −15.2 | −34.3 |
| parallel combs | 10 ms crossfade | as it is | −50.4 | −57.1 |
| parallel combs | 10 ms crossfade | faded in | −50.4 | −57.7 |
| FDN | skip | as it is | −16.3 | −34.3 |
| FDN | 10 ms crossfade | as it is | −54.1 | −57.0 |
| FDN | 10 ms crossfade | faded in | −54.1 | −57.7 |
| plate | skip | as it is | −8.9 | −33.9 |
| plate | 10 ms crossfade | as it is | −42.5 | −44.1 |
| plate | 10 ms crossfade | faded in | −42.5 | −57.7 |

- **Skipping clicks** (−8.9 to −16.3 dB switching off), as for every effect. **A 10 ms crossfade** takes it to −42.5 to −57.7.
- **Fading the input matters for the plate** (−44.1 to −57.7 dB switching on), whose taps reach its input within 9 ms. For the combs and the FDN, whose wet starts 25–30 ms late, it changes 0.6–0.7 dB.
- Switched off, the tail is cut over the 10 ms. "It will stop processing and free up CPU time" (p. 20) means no ring-out.

### 10. Silence

The time from a 100 ms tone's end (300 Hz at −1 dBFS) to −120 dB re the tone and to exact zero out, s, and the subnormal outputs on the way (no FTZ; Damp 5, Dry/Wet 50%).

| Topology | Size | Flushed below | −120 dB | exact zero | subnormal outputs |
|---|---:|---|---:|---:|---:|
| parallel combs | 0 | FLT_MIN | 1.22 | 7.35 | 2363 |
| parallel combs | 0 | 2^−50 (−301 dB) | 1.22 | 2.86 | 0 |
| parallel combs | 0 | 2^−30 (−181 dB) | 1.22 | 1.68 | 0 |
| parallel combs | 0 | never | 1.22 | > 12 | 416885 |
| parallel combs | 5 | FLT_MIN | 4.94 | 30.34 | 13821 |
| parallel combs | 5 | 2^−50 (−301 dB) | 4.94 | 11.49 | 0 |
| parallel combs | 5 | 2^−30 (−181 dB) | 4.94 | 6.62 | 0 |
| parallel combs | 5 | never | 4.94 | > 45 | 1363819 |
| FDN | 0 | FLT_MIN | 1.29 | 7.45 | 7420 |
| FDN | 0 | 2^−50 (−301 dB) | 1.29 | 2.94 | 0 |
| FDN | 0 | 2^−30 (−181 dB) | 1.29 | 1.76 | 0 |
| FDN | 0 | never | 1.29 | > 12 | 432523 |
| FDN | 5 | FLT_MIN | 4.91 | 30.48 | 18516 |
| FDN | 5 | 2^−50 (−301 dB) | 4.91 | 11.71 | 0 |
| FDN | 5 | 2^−30 (−181 dB) | 4.91 | 6.83 | 0 |
| FDN | 5 | never | 4.91 | > 45 | 1296656 |
| plate | 0 | FLT_MIN | 1.67 | 11.58 | 13456 |
| plate | 0 | 2^−50 (−301 dB) | 1.67 | 4.49 | 0 |
| plate | 0 | 2^−30 (−181 dB) | 1.67 | 2.62 | 0 |
| plate | 0 | never | 1.67 | > 12 | 66993 |
| plate | 5 | FLT_MIN | 5.47 | 39.36 | 21379 |
| plate | 5 | 2^−50 (−301 dB) | 5.47 | 14.38 | 0 |
| plate | 5 | 2^−30 (−181 dB) | 5.47 | 7.95 | 0 |
| plate | 5 | never | 5.47 | > 45 | 556829 |

- **Unflushed, a reverb never stops**: 0.56–1.36 million subnormal outputs in 45 s at Size 5, up to nearly every sample of both channels.
- **Flushed at FLT_MIN, as the other effects are, it reaches zero after 30–39 s at Size 5**, and the engine runs it all that time. It still emits subnormals, from the outputs' sums of normal-but-tiny states.
- **Flushed below 2^−30 it is at rest 4.2–5.0 times sooner** (6.6–8.0 s at Size 5, 1.7–2.6 s at Size 0) with no subnormal output at all, and nothing at or above −181 dB changes. The −120 dB times are the same in every row.

### 11. CPU

A stereo 512-sample block at 48 kHz: a 110 Hz saw at full scale, Size 5, Damp 3, PreDelay 20 ms, Dry/Wet 30%. Measured in relwithdebinfo on the M1 Ultra, the median of three runs ([baselines.md](../performance/baselines.md)). "% of a core" is the block's time over its 10.67 ms.

| Candidate | µs | % of a core |
|---|---:|---:|
| **The defaults** (the FDN, modulated, stereo input, the decay-time and shelf laws, the loops on the grid) | **53.3** | **0.50** |
| the FDN, unmodulated | 37.8 | 0.35 |
| the FDN, mono input | 50.7 | 0.48 |
| parallel combs | 37.8 | 0.35 |
| the plate, modulated / unmodulated | 39.0 / 26.8 | 0.37 / 0.25 |
| the FDN, the one-pole ratio law / the coefficient law | 55.4 / 56.1 | 0.52 / 0.53 |
| the FDN, a 100 ms PreDelay ramp | 53.9 | 0.51 |
| a Size ramp every block, the loops on the 32-sample grid: FDN / combs / plate | 56.5 / 38.2 / 40.1 | 0.53 / 0.36 / 0.38 |
| a Size ramp every block, the loops every host sample: FDN / combs / plate | 124.3 / 167.1 / 63.6 | 1.17 / 1.57 / 0.60 |
| off (skip) / off (crossfade finished) | 0.06 / 0.06 | 0.00 |

- **The modulated FDN costs 0.50% of a core**, less than the phaser's 0.68%. The modulation is 15.5 µs of it: eight Hermite reads and two `fastSinCos` per sample. That makes it a Phase 3 target (fewer modulated lines, or an LFO on a grid).
- **A moving Size or Damp costs more than the reverb** when the loops are recomputed every host sample: a few pows and a tan for each of 8 (FDN), 16 (combs) or 2 (plate) loops, 1.6–4.4 times the block on the grid. **On the 32-sample grid it adds 0.4–3.2 µs.**
- **Off costs nothing measurable.**

## Recommendations

*Stage 1's recommendations, as written. Where only the demo can settle a question, the recommendation is the working hypothesis, and the measurement is what makes it the safer default. Chosen by the project owner on 2026-11-29, every one ([The decision](#the-decision)).*

| # | Question | Recommendation | Why | Alternatives | Settled by |
|---|---|---|---|---|---|
| 1 | **The topology** | **An 8-line FDN**: 4 allpasses per channel (0.7, 0.7, 0.6, 0.6), 8 prime lengths of 29.6–67.2 ms (1307–2963 samples at 44.1 kHz), a normalised Hadamard matrix, orthogonal output patterns. | Noise-like by 92 ms and uncoloured (6.1 dB spread against noise's 5.6, table 4); the decay on the law in every line; a stereo input that keeps anti-phase sounds and spreads a panned one (table 6). "Smooth", as the manual says. | Parallel combs (Freeverb's): probably closest to what users hear in Sylenth1, but metallic (16.5 dB) and never dense, the thing users complain about. A plate: smooth but slow to become dense, mono only, and no decay shorter than 0.5 s. | RV1 |
| 2 | **Size** | **The decay time, exponential in Size**: T60 = 0.6 s·(10.7/0.6)^(Size/10) (placeholders), **each line's gain from its own length**. | The law exactly in every topology, and each unit the same ×1.33 (table 1). The feedback law puts 71% of the knob under 2 s and ×2.43 into the last unit. | The feedback law, g = 0.7 + 0.28·Size (Freeverb's): crowded, and the decay follows the lines' lengths and the rate. | RV2, RV3 |
| 3 | **The lengths** | **Fixed, in seconds** (scaled to the rate, rounded to samples). Size doesn't change them. | The same reverb at every rate (table 2). A length that changes while the tail rings glides its pitch. | In samples (Freeverb's): the onset halves at 96 kHz. Lengths that grow with Size (a glide, not prototyped). | RV4, RV7 |
| 4 | **Damp** | **In the loop: the treble's decay 16^(Damp/10) times faster above a 2 kHz crossover** (placeholders), through **a first-order shelf in each line**, exact at DC (the line's g₀) and Nyquist (g₀^ratio), bilinear and warped at the crossover. Damp 0 is the gain alone, to the bit. | Even over the knob (the 8 kHz/250 Hz ratio 1.01, 0.55, 0.30, 0.18, 0.14) and the same at every rate (tables 2, 3); the pole stays at the crossover. "Covers the walls": a loss per reflection. | Jot's one-pole absorbent (its pole reaches 0.99999 on a long pass: a minute to rest, table 3b). Freeverb's coefficient (mild, rate-dependent). A cutoff in Hz (not flat at 0, cuts the low mids at 10). | RV5, RV6 |
| 5 | **Modulation** | **On**: each line's delay moved ±0.27 ms (12 samples at 44.1 kHz) by two sines of 0.9 and 1.3 Hz in quadrature, read through cubic Hermite, the library's `fastSinCos` for the sines. | Takes the late tail's ringing from 10.0 to 6.1 dB (table 4). | Off (15.5 µs cheaper, a ringing tail). Fewer modulated lines (Phase 3). | RV15 |
| 6 | **The input** | **Stereo**: the left channel into the even lines, the right into the odd, each through its own allpasses. | An anti-phase input reverberates (mono summing silences it), and a panned one is spread over both sides (table 6). | Mono (2.6 µs cheaper; loses every side signal). | RV13 |
| 7 | **The level** | **Half-way in dB** between a steady power held and an onset held: the input scaled by (√(1 − ḡ²)·√(1 − ḡ₀²))^½, ḡ² the lines' mean squared gain, calibrated so the wet's power is the input's at Size 0. | A sustained sound's reverb rises 2.9 dB and a click's falls 5.2 dB across the knob (table 5): neither "full on" nor "barely noticeable". **A choice for the owner.** | The steady power held (a pad's reverb level constant; a click's 10 dB quieter at Size 10). The onset held (a pad's reverb 8 dB louder). | RV9 |
| 8 | **PreDelay** | **0–200 ms in whole samples, before the FDN, on both channels. A change is a 10 ms crossfade** between a tap at the old delay and one at the new (a change during a fade waits for its end). **Never synced.** | An exact delay (tested), and a change at −86.5 to −90.9 dB with no pitch (table 8). The template's range is in ms where the delay's is note values. | A ramp (a pitch shift: 13 times real time backwards at 10 ms). A tap on the diffusers if the demo's onset at PreDelay 0 is shorter than the FDN's own 29.6 ms (table 4). | RV8, RV11 |
| 9 | **The loops' update** | **On a 32-sample grid counted from reset**: each line's gain and shelf and the level, from the ramped Size and Damp at the grid point. | 56.5 against 124.3 µs a block while Size moves (table 11); its click is at −71.5 dB or below (table 8). Settles on the per-sample values to the bit (tested). | Every host sample (1.6–4.4 times the block's cost while a knob moves). | — |
| 10 | **Dry/Wet** | **Equal power**: the dry by sin((1 − w)·π/2), the wet by sin(w·π/2). Exactly 1 and 0 at the ends. | The wet is uncorrelated with the dry: the output within 1.2 dB of the input, where linear dips 2.3 dB at 50% (table 7). Dry/Wet 0 is the input to the bit. **Unlike the other effects' linear mix, so a choice for the owner.** | Linear (as the distortion, phaser and chorus, whose wet is correlated). | RV10 |
| 11 | **Width** | **Mid/side on the wet**: Width 0 mono, 100% the network's own stereo. | 1.00, 0.6 and 0 correlation at 0, 50 and 100% (table 6). The manual's "0 makes the reverb mono". | — | RV14 |
| 12 | **The ramps** | **Size, Damp, Width and Dry/Wet 10 ms linear ramps at host samples.** | Width's and Dry/Wet's steps click (−27.5, −20.9 dB), their ramps don't (−59.7, −48.6, table 8). As every other knob. | Steps (Size and Damp barely click stepped). | RV11 |
| 13 | **The switch** | **A 10 ms crossfade that fades the reverb's input too.** Faded out, the reverb stops at the fade's last sample above 0, its ramps with it; the tail is cut, not rung out. Switched on, it starts empty. | −50.4 to −57.7 dB against −8.9 to −16.3 skipped (table 9). "It will stop processing" (p. 20). | Skip. A ring-out (runs on until at rest after being switched off). | RV12 |
| 14 | **Denormals and at rest** | **Every line write and loop state flushed to 0 below 2^−30 (−181 dB). At rest is every line silent and every state 0.** | At rest 4.2–5.0 times sooner than at FLT_MIN (6.8 against 30.5 s at Size 5), with no subnormal output, and nothing at or above −181 dB changed (table 10). | FLT_MIN (the other effects': 30–39 s at Size 5). 2^−50 (11.7 s). | — |
| 15 | **Oversampling, latency, modulation** | **None** (1×, no latency). **Not a modulation destination**, and no default CC beyond the manual's five. | A linear effect makes no harmonics. The reverb is not among the 27 destinations (§6). | — | RV16 |

### What the library needs (stage 2)

- **`effects/reverb.hpp`**: `effects::Reverb`, a stereo `BlockProcessor` (prepare, reset, process) with the four knobs as `LinearSmoother`s, PreDelay and its tap crossfade, the switch, the loops' grid, `latencySamples()` (0) and `isAtRest()`. **The topology sits behind one interface** (a tank type: prepare at a scale and rate, its loops' lengths, its step, its silence), so Phase 2 can add a plate, a modulated hall or a shimmer as a type, and `BasicReverb<Fdn8>` is the decided one.
- **`DelayLine`** gains a whole-sample `tap()` (exact, one read) and a flush threshold that can be lower than FLT_MIN, both for the reverb and the delay (task 6). Today's `read<I>()` and `flushDenormal` stay as they are for the chorus.
- **The laws as `constexpr` or plain functions:** `reverbDecaySecondsFor()`, `passGainForDecay()`, `dampRatioFor()`, `shelfLoopFilter()`, the level, `hadamard8()`. The Rack module and Phase 2 reuse them.
- **Tests first:**
  - bit for bit the prototype's decided settings at host blocks 1, 37 and 4096 at three rates, with every knob moving, PreDelay changes and a switch, with no allocation;
  - the lifecycle contract; silence gives silence; Dry/Wet 0 the input to the bit; PreDelay an exact delay;
  - each law to its definition; the decided rows of tables 1–10 as bounds;
  - deliberate breaks, each caught: the feedback law, lengths in samples, the one-pole ratio law, the coefficient and cutoff laws, no modulation, a mono input, each other level, a PreDelay ramp, every-host-sample loops, linear Dry/Wet, a skip switch, an unfaded input, a FLT_MIN flush, the matrix not orthogonal.
- **CPU:** the modulation is 30% of the block. Fewer modulated lines, a modulation sine on a grid, or SIMD over the 8 lines are Phase 3's.

### What this pushes on

- **M1.7 task 6 (the delay):** the same `DelayLine::tap()` and flush threshold, and the same answer to a time change (a crossfade of taps, as PreDelay's) is likely to suit echoes too. Smear is diffusion: the FDN's input allpasses are one way to build it.
- **M1.7 task 8 (the chain):** the reverb adds no latency and needs no oversampling. It sits between the EQ and the delay at the host rate. Its at-rest time (up to about 7 s at Size 5, more at Size 10) is the longest of any effect, so "disabled effects cost nothing" matters most here.
- **M1.8 (the engine):** the engine owns one `effects::Reverb` fifth in the chain. It takes no modulation. Its switch is `setEnabled()` at the parameter's sample. With the level as recommended, a pad's reverb stays within 3 dB across Size, so the delay and compressor that follow see a level that Size doesn't swing.
- **M1.9 (the parameters):** six, persisted:
  - Size 0–10 (CC 104);
  - Damp 0–10 (CC 103);
  - PreDelay 0–200 ms (CC 102), never synced;
  - Width 0–100% (CC 105);
  - Dry/Wet 0–100% (CC 91);
  - on/off, automatable.
- **M1.10 (presets):** Copy and Paste carry the five knobs, not the checkbox, as the other effects' do.
- **M1.11 (the panel):** the checkbox and five knobs, the readouts in units of 0–10, ms and %.
- **R1 (the Rack module):** a stereo in and out, CV on Size, Damp and Dry/Wet, PreDelay in ms (a CV in 1 V per 20 ms), and a freeze gate (Phase 2's).
- **Phase 2:** freeze (the loop gain at 1, the input closed), a plate and a modulated hall as other tank types, size that changes the lengths (with a crossfade, not a glide), early reflections, a shimmer (a pitch shifter in the loop), and the filters in the loop as a choice.

## The decision

Chosen by the project owner on 2026-11-29: every recommendation and the hand-offs (Decisions log). The four choices put to the owner went to the recommendations: the FDN over the parallel combs and the plate, the level half-way, Dry/Wet equal power, and the flush below 2^−30.

- **The topology:** an 8-line FDN, a normalised Hadamard matrix, 4 allpasses per channel (0.7, 0.7, 0.6, 0.6), prime lengths of 1307–2963 samples at 44.1 kHz held in seconds, orthogonal output patterns; the tank behind one interface.
- **Size:** T60 = 0.6 s·(10.7/0.6)^(Size/10) (placeholders), each line's gain from its own length. The lengths never change with Size.
- **Damp:** in the loop, the treble's decay 16^(Damp/10) times faster above a 2 kHz crossover (placeholders), through a first-order shelf in each line exact at DC and Nyquist; Damp 0 the gain alone.
- **Modulation:** each line ±12 samples at 44.1 kHz (±0.27 ms) by two sines of 0.9 and 1.3 Hz in quadrature, read through cubic Hermite.
- **The input:** stereo, the left into the even lines and the right into the odd.
- **The level:** half-way in dB between the steady power held and the onset held, the wet's power the input's at Size 0.
- **PreDelay:** 0–200 ms in whole samples, a change a 10 ms crossfade of taps; never synced.
- **The loops' update:** a 32-sample grid counted from reset.
- **Dry/Wet** equal power, sin((1 − w)·π/2) and sin(w·π/2); **Width** mid/side on the wet; **Size, Damp, Width and Dry/Wet** 10 ms linear ramps.
- **The switch:** a 10 ms crossfade that fades the input too; the tail cut; switched on, empty.
- **Denormals:** every write and state flushed below 2^−30; at rest when every line is silent and every state 0.
- **No oversampling, no latency, no modulation.** `DelayLine` gains a whole-sample `tap()` and a flush threshold.
- **The hand-offs** to tasks 6 and 8, M1.8, M1.9, M1.10, M1.11 and R1 as listed under [What this pushes on](#what-this-pushes-on).

## As built

Stage 2 (2026-11-29) built the decision in `libs/dsp`, test first.

- **[delay_line.hpp](../../libs/dsp/include/anoesis/dsp/effects/delay_line.hpp)** gains two things, both for the delay (task 6) too:
  - `tap(n)`: the sample written n writes ago, to the bit and in one read. A whole delay through an interpolator is only near the sample: Hermite at fraction 1 sums its four terms (tested: some reads differ).
  - `setFlushThreshold()`: writes below it in magnitude store 0. FLT_MIN by default, so the chorus's lines are unchanged (its tests pass as before); the reverb's lines take 2^−30; 0 stores everything.
- **[reverb.hpp](../../libs/dsp/include/anoesis/dsp/effects/reverb.hpp)** has:
  - the laws as plain functions, the same expressions as the prototype's: `reverbDecaySecondsFor()`, `reverbPassGain()`, `reverbDampRatioFor()`, `reverbShelfPole()`, `reverbShelf()` (`constexpr`), `reverbLoopFilterFor()` and `hadamard8()`, and the decided constants (`reverbMinDecaySeconds`, `reverbMaxDecaySeconds`, `reverbMaxDampRatio`, `reverbCrossoverHz`, `reverbMaxPredelayMs`, `reverbFlushThreshold`, `reverbRampSeconds`, `reverbGridSamples`);
  - `ReverbLoop` (a loop's length, its `ReverbLoopFilter` and state) and `ReverbFrame`;
  - **the `ReverbTank` concept**: a tank's `referenceRate` and `gainAtUnity`, `prepare(scale, rate, flushThreshold)`, `loops()` (whose filters the reverb sets), `step(left, right)`, `reset()` and `isSilent()`. A Phase 2 tank is a type meeting it;
  - **`Fdn8`**, the decided tank, its per-sample `step()` inline: the eight lines and eight diffusers are `DelayLine`s, read through `tap()` (the diffusers) and `read<HermiteInterpolator>()` (the modulated lines);
  - **`BasicReverb<Tank>`**, with `Reverb = BasicReverb<Fdn8>`: the knobs as fractions (Size and Damp 0–1 for the knob's 0–10; M1.9 maps them), PreDelay in ms, the switch, `latencySamples()` (0) and `isAtRest()` (switched off and faded out, or every line silent and every state 0).
- **[reverb.cpp](../../libs/dsp/src/reverb.cpp)** holds `Fdn8`'s prepare, reset and silence and the reverb's implementation, explicitly instantiated for `Fdn8`. Three things the prototype recomputed are cached, each to the bit: the shelf's pole (a tan, per loop at every grid point in the prototype) at `prepare()`, √(1 − ḡ₀²) at `prepare()`, and the equal-power sines, recomputed only when Dry/Wet moves.

**Tests** ([reverb_test.cpp](../../tests/dsp/effects/reverb_test.cpp), 12 cases; [delay_line_test.cpp](../../tests/dsp/effects/delay_line_test.cpp), 2 new):
- the prototype's `Settings{}` is the decision, field by field, and the library's constants are its values;
- the laws are the prototype's to the bit over 101 values of each knob at three rates, and the Hadamard transform too; Damp 0 is the gain alone;
- `Fdn8` meets `ReverbTank`, its lengths scaled to the rate;
- **bit for bit the prototype's decided settings** (flushed below 2^−30) at host blocks 1, 37 and 4096, at 44.1, 48 and 96 kHz, three knob sets (the defaults, every knob at its top, every knob at its bottom), through a script of 20 events: every knob moved, out-of-range values, PreDelay changed during its own crossfade, the switch off with knobs moved during its fade and on again;
- **19 deliberate breaks, each told apart**: parallel combs, the plate, the feedback law, lengths in samples, the one-pole ratio law, the coefficient and cutoff laws, a mono input, the steady power held, the onset held, unmodulated, a PreDelay ramp, the loops every host sample, linear Dry/Wet, a skip switch, an unfaded input, skipped ramps, a flush at FLT_MIN, and none. (A matrix that isn't orthogonal, listed under what the library needs, isn't a setting of the prototype; the Hadamard transform is pinned to the bit instead.)
- off is the input to the bit, and so is Dry/Wet 0 at Size 10 and PreDelay 200 ms; silence gives silence; after a tone at Size 0 the reverb is at rest within 2.5 s, its output exactly 0 (table 10: 1.76 s);
- the knobs clamp to their ranges; no latency; a mono input stays mono at Width 0; nothing allocates; the lifecycle contract; a knob moved during the switch-off's fade doesn't make the output depend on the blocks (the chorus's finding, kept);
- `tap()` is the sample to the bit where Hermite at a whole delay isn't; the flush threshold by default, raised, at 0 and kept by `reset()`.

No divergence from the prototype was found: the first run of the bit-for-bit test passed.

**Red first.** The cases were written before the header existed, so the first build failed to compile. That only shows the code was missing, not that the tests can fail, so afterwards they were run against an inert `process()` (a pass-through). 3 of the 12 failed. Three of the passing cases passed only because a pass-through has the property they checked. The breaks test: a pass-through differs from every prototype setting. The clamps test: two pass-throughs are equal. The mono test: a mono input passes through mono. Each was strengthened. The breaks test first requires the library to be the decided prototype on the same input. The clamps test requires the top setting to change the input, and the mono test requires the wet to be there. Then 6 of 12 failed against the stub. The other 6 pin what a pass-through also has: the laws, the tank's interface, the decided defaults, off, Dry/Wet 0, no allocation and the lifecycle.

### CPU (stage 2)

The library beside the prototype's decided settings in the same runs, the same block as table 11, the median of three runs ([baselines.md](../performance/baselines.md)).

| Benchmark | the library, µs | the prototype, µs |
|---|---:|---:|
| the decided settings | 50.3 | 54.9 |
| a Size ramp every block | 50.2 | 54.6 |
| off | 0.08 | — |

- **8% cheaper than the prototype**, 0.47% of a core: the settings' per-sample branches gone, the pole and the level's reference cached, the mix's sines only when Dry/Wet moves.
- **A moving Size costs nothing measurable** on the 32-sample grid (50.2 against 50.3 µs).
- The modulation is still about 30% of the block (stage 1's 15.5 µs): Phase 3's.

## References

- M. R. Schroeder, "Natural sounding artificial reverberation", J. Audio Eng. Soc. 10(3), 1962.
- J. A. Moorer, "About this reverberation business", Computer Music Journal 3(2), 1979.
- J.-M. Jot and A. Chaigne, "Digital delay networks for designing artificial reverberators", AES 90th Convention, 1991, preprint 3030.
- J. Dattorro, "Effect design, part 1: Reverberator and other filters", J. Audio Eng. Soc. 45(9), 1997 (the plate's figure 1 and table 2).
- Jezar at Dreampoint, Freeverb (2000, public domain): the combs' and allpasses' lengths and the 23-sample spread; its structure is described in J. O. Smith, *Physical Audio Signal Processing*, "Freeverb".
- J. S. Abel and P. Huang, "A simple, robust measure of reverberation echo density", AES 121st Convention, 2006.
- V. Välimäki, J. D. Parker, L. Savioja, J. O. Smith and J. S. Abel, "Fifty years of artificial reverberation", IEEE Trans. Audio, Speech and Language Processing 20(5), 2012.
- S. J. Schlecht and E. A. P. Habets, "Accurate reverberation time control in feedback delay networks", DAFx-17, 2017 (shelving filters for the decay's frequency dependence).
- The Sylenth1 manual v2.5, pp. 6, 9, 20, 27, 30, 32; the changelogs; the KVR threads cited in the inventory.
