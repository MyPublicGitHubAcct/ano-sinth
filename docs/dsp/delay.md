# The delay: echoes, feedback and ping-pong; filters in the loop, smear, time changes

The sixth master effect (M1.7 task 6). Sylenth1's delay is a "delay module with low and high pass filters, unique echo smearing function, pingpong mode with stereo spreading, independent left and right delay time and adjustable stereo width" (manual p. 6). It has ten controls: Delay L and Delay R (note values with Sync on), Feedback, a PingPong switch, Spread, Width, Low Cut, High Cut, Smear and Dry/Wet (pp. 26–27).

This page covers:
- how a digital delay makes echoes: a line read behind its write, feedback and the level it adds, and what a fractional read costs when every echo passes through it again;
- stereo delays: two independent lines, ping-pong's cross-feedback, and how a Left-Center-Right pattern falls out of feeding both lines;
- filtering "at each delay": a filter in the loop darkens every repeat further, and a bilinear filter near Nyquist is a different filter at every rate;
- smear: diffusion (Schroeder allpasses) and dispersion (an allpass chain's chirp), and keeping the echo's time exact at Smear 0;
- changing a delay's time: a glide (tape) or a crossfade of taps (digital), and how long a crossfade must be on an echo;
- what is known about Sylenth1's delay;
- what stage 1 prototyped and measured, and what it recommends.

**Stage 1 is done (2026-11-29), and the project owner chose every recommendation the same day** ([The decision](#the-decision)). **Stage 2 built it** ([As built](#as-built)): `anoesis::dsp::effects::Delay`, its smear behind the `DelaySmear` interface.

## Theory

### A delay line and an echo

A delay line is a buffer written once per sample and read some distance behind the write. Read D samples behind, its output is the input D samples ago: one echo, at D/fs seconds. Here a line is the library's `DelayLine` ([delay_line.hpp](../../libs/dsp/include/anoesis/dsp/effects/delay_line.hpp)): sized once at `prepare()` to a power of two, so a read wraps with a mask, with an exact whole-sample `tap()` and an interpolated `read()`.

A time that isn't a whole number of samples (a note value at most tempos) needs a fractional read: an interpolator between the samples around the read position. Every interpolator is a lowpass at fractions near ½. Cubic Hermite at half a sample is (9 cos(ω/2) − cos(3ω/2))/8, 3.6 dB down at 15 kHz at 44.1 kHz. The chorus reads its moving lines at 2× to keep that loss small (chorus.md). A delay's read is fixed, so rounding the time to a whole sample avoids the loss entirely. The cost is a timing error of at most half a sample, 11.3 µs at 44.1 kHz.

### Feedback

Writing the line's output back into its input, scaled by k, turns one echo into a train: the echo n arrives at n·D with gain k^(n−1), falling 20·log₁₀(k) dB per repeat. At k = 0.9 that is −0.92 dB a repeat and 66 repeats to −60 dB. In the frequency domain the loop is a feedback comb, peaks every fs/D Hz. On a broadband sound, the train adds power: the wet's steady level is 1/(1 − k²) times the input's, +7.2 dB at k = 0.9. At k = 1 the train never decays: the line holds the sound for good (a "freeze").

What else is in the loop also acts on every repeat. A fractional read's lowpass is applied n times to echo n: Hermite's 3.6 dB at 15 kHz becomes 86 dB by the 20th echo (table 2). A filter in the loop compounds the same way. That is the point of "filtering… at each delay" (below), and the trap of a fractional read.

### Stereo: dual, ping-pong and Left-Center-Right

A stereo delay has two lines, A (out on the left) and B (out on the right), with their own times.
- **Dual** (Sylenth1's normal mode): each channel into its own line, each line feeding back into itself. The channels never meet.
- **Ping-pong**: each line feeds back into the other. An echo comes out of A on the left, goes into B, comes out on the right D_B later, goes back into A, and so on. With the input fed into A only, a click bounces L, R, L, R at D_A, D_A + D_B, 2D_A + D_B, …: a pure ping-pong.
- **Left-Center-Right.** Feed the same centred input into *both* lines, and the first echoes are left at D_A and right at D_B. The second pair are A's echo after B (D_A + D_B, on the right) and B's echo after A (D_B + D_A, on the left). They arrive together, so they sound centred. The pattern repeats: L, R, C, L, R, C. With equal times all three coincide, and the delay is mono.

So in ping-pong mode, a control that moves the input from "both lines" to "line A only" goes from Left-Center-Right to pure ping-pong. That is what the manual says Spread does (below). A control that pans the lines' *outputs* instead goes from a mono pattern (every echo centred) to ping-pong, and never gives Left-Center-Right.

### Filters in the loop

Analog and tape delays darken their repeats: each pass through the circuit, tape or bucket-brigade chip loses treble, and often bass. A filter inside the feedback loop does the same: echo n has been through it n times, so a first-order lowpass's 6 dB/octave is 6n dB/octave by echo n. The same filter on the wet acts once, and every echo has the same tone.

**Near Nyquist** a bilinear (TPT) filter is not the analog filter. The bilinear map squeezes the analog axis from 0 to ∞ into 0 to fs/2, so a cutoff of 21.12 kHz at 44.1 kHz sits 0.96 of the way to Nyquist and its slope starts late. At 10 kHz it takes 0.01 dB a pass at 44.1 kHz, 0.09 dB at 48 kHz and 0.68 dB at 96 kHz, against the analog one-pole's 0.88 (table 5c). In a loop that is the difference between 0.3 and 13.5 dB by the 20th echo: the same patch is darker at 96 kHz. A first-order section **matched** to the analog magnitude at DC, at the cutoff (or fs/4 if lower) and at Nyquist (the EQ's design, eq.md) has the analog response at every rate.

A cutoff a few hertz from DC (Low Cut's 3.23 Hz) puts the pole at 0.99958. In float, the usual form y = b₀x + b₁x₁ − a₁y₁ then holds 1 + a₁ to only 1.5·10⁻⁴ of itself, so its coefficients' DC gain is off by as much (measured: up to 1.3·10⁻⁴). Written as y = y₁ + b₀(x − y₁) + b₁(x₁ − y₁), the coefficients' DC gain is exactly 1 by construction, as the TPT form's is. Running in float, though, the output moves by (b₀ + b₁)(x − y₁) a sample and stops once that is below half an ulp, so it settles within ulp/(b₀ + b₁) of a constant input: 1.1·10⁻⁴ at 3.23 Hz (stage 2 measured 8.6·10⁻⁵). Through Low Cut that is a DC leak near −80 dB, inaudible.

### Smear: diffusion and dispersion

"Its frequency content is smeared out over time" can mean two things.
- **Diffusion** spreads each echo's energy over a few milliseconds, as a room's early reflections do, so its attack is softer and the repeats run into each other. A **Schroeder allpass** of M samples and gain g (w = x + g·w[−M], y = w[−M] − g·w) does it at unit gain: it turns a click into a train of copies every M samples, decaying by g. A few in series, at mutually prime lengths, make the train dense: the reverb's input diffusers (reverb.md). In a delay's loop, each repeat is diffused again, so the echoes grow longer and blur into a reverb-like tail.
- **Dispersion** delays different frequencies by different amounts: a chain of first-order allpasses, y = a·x + x₁ − a·y₁, delays the bass by (1 − a)/(1 + a) samples at DC and the treble by less. A click becomes a downward chirp, as in a spring reverb, and in a loop each repeat chirps further.

At g = 0 a Schroeder allpass is a pure delay of M samples, and at a = 0 a first-order allpass is a unit delay. So Smear 0 is exactly no smear if the line is read that many samples early: the echo's total time is unchanged, to the bit (tested).

### Changing a delay's time

A time change moves the read. Two classic answers:
- **A glide** ramps the read position. While it moves the read runs at 1 − ΔD/T times real time, so everything in the line is pitch-shifted: a tape delay's "warble" when its speed changes. 125 ms over 100 ms is a read running a quarter of real time *backwards*.
- **A crossfade of taps** reads at the old and new times together and fades from one to the other. No pitch moves; for the length of the fade both echoes are heard. The reverb's PreDelay changes this way (reverb.md), measuring −86.5 to −90.9 dB in 10 ms, because the reverb's network smooths whatever enters it. A delay's echo comes out raw, so the fade itself is heard: a 10 ms linear fade's corners put energy above 1 kHz (table 7).

Under Sync, a host tempo change is a time change. A crossfade that a new change must wait for (as PreDelay's) makes a tempo ramp a series of small fades.

### A long tail in float

A delay at k = 0.9 falls 0.92 dB a repeat. From 0 dBFS to FLT_MIN (−759 dB) that is 825 repeats, 206 s at 250 ms. Flushed below 2^−30 (−181 dB), it is 197 repeats, 49 s. The line is also at rest only once every sample a read can reach is zero, so the engine runs it for the line's whole length after the last echo.

## Sylenth1: what is known

The evidence is in the inventory, [The delay: what is known](../reference/sylenth1-features.md#the-delay-what-is-known), with questions DL1–DL18. In short:

- **The manual** (pp. 6, 9, 12, 20, 26–27, 32):
  - "Delay – Delay module with low and high pass filters, unique echo smearing function, pingpong mode with stereo spreading, independent left and right delay time and adjustable stereo width." (p. 6)
  - Sixth in the chain: "reverb, delay and finally the compressor" (p. 9).
  - Feedback: "the speed with which the delays will fade away. A high amount of feedback will produce long lasting echoes." (p. 26)
  - "In normal mode, the left and right channels have independent delays, but in pingpong mode the sound jumps from left to right and back, using the delay times specified by the Delay L and Delay R knobs." (p. 26)
  - Spread "has only influence on the delay in pingpong mode. It determines the spreading of the echoes over the left and right channels. When Delay L and Delay R have different values, a spread of 0 can create Left-Center-Right delay types, while a spread of 10 will create pure pingpong delays." (p. 26)
  - Width: "Echoes panned fully left or right usually sound too wide, so you can pull them to the center by lowering the width value. A width of 0 creates mono echoes." (p. 26)
  - "The sound of the echoes can be changed by filtering the high or low frequencies at each delay… The High Cut knob does the same for the high frequencies and creates muffled sounding echoes." (p. 26)
  - Smear: "In real world echoes, the sound also changes because its frequency content is smeared out over time… If it is set to 0, the delays will not be smeared out." (p. 26)
  - Dry/Wet: "A value of 0 will mute the delays, while a value of 10 will mute the original signal." (p. 27)
  - Sync "forces several timing parameters like LFO rates and delay times to be synchronized with the host tempo"; off, they show "seconds or Hertz" (p. 12). "If an effect is turned off, it will stop processing and free up CPU time." (p. 20)
  - Default CCs: Delay Dry/Wet 92, Time Left 106, Time Right 107, LowCut 108, HighCut 109, Smear 110, Spread 111, Feedback 112, Width 113 (p. 32).
- **The changelog:** v1.1 (23 Nov 2006): "Smoother dry/wet modulation for delay and reverb." Nothing else, in any version to v3.077, names the delay.
- **The third-party preset template:** `DelayTimeLeft` and `DelayTimeRight` "1/64 -> 1/2", with the converter's list of 16 values; `DelayFeedback`, `DelaySpread`, `DelayWidth`, `DelayDry_Wet` "0 -> 100"; `DelaySmear` "0 -> 10"; `DelayLowCut` "3,23 -> 26483,12" and `DelayHighCut` "82,5 -> 21120", the converter's laws 3.2328·e^(9.0109v) and 21120·e^(−5.545v): exactly 13 octaves up and 8 down; `DelayPingPong` and `XSwDelayOnOff`.
- **Users:** Smear "helps tame the bounciness of the delay" (a tutorial); "I'm guessing that 'Smear' is diffusion" (2022); "a 40% dry/wet mix, 1/8D delay times on both left and right channels… Low cut increased and ping pong option enabled"; "1/8" left and "¼" right, "feedback… in the middle", "around 23Hz for this low-cut".
- **Nothing** gives the structure, Feedback's top, Spread's law, the cuts' slope, Smear's algorithm, the time range with Sync off, what a time change does, or any law.

Five readings follow from the sources:
- **Spread distributes the input.** Only that reading gives "Left-Center-Right" at 0 "when Delay L and Delay R have different values" (theory above; table 4).
- **The cuts act on every repeat** ("at each delay"), so in the loop.
- **Smear is diffusion, growing with each repeat.** "Smeared out over time", "real world echoes" and "tame the bounciness" all describe spreading each echo's attack. The users' guess is the same. Dispersion (a chirp) fits "frequency content" too, so it is prototyped beside it.
- **The times are note values, stepped**, 16 of them from 1/64 to 1/2: a contiguous run of the library's `syncNoteValues` without 1/2D and 1/64T (S1). With Sync off they are seconds (S4).
- **The knobs are smoothed** (v1.1).

## The prototype

[delay_candidates.hpp](../../tests/dsp/effects/delay_candidates.hpp) has one stereo processor, `Delay`, on the library's `DelayLine` (its `tap()`, `read<HermiteInterpolator>()` and flush threshold) and `LinearSmoother`, with every candidate as a setting:

| Axis | Candidates (the default first) |
|---|---|
| Ping-pong's routing | two lines (A: Delay L, out left; B: Delay R, out right) feeding each other; **Spread's input**: A takes L + s·R and B (1 − s)·R, both by 1/√(1 + s²) so a centred input's echoes keep their power; or **output panning**: the input summed into A, Spread panning the lines' outputs from centre to hard (equal power). Normal mode: each channel its own line and feedback. The PingPong switch ramps between the routings with the knobs |
| The times' read | whole samples (an exact `tap()`); the exact time through cubic Hermite |
| A time change | a crossfade of taps (50 ms; 10, 20 and 100 ms measured), a change during a fade waiting for its end; a glide (a ramp of the read, 100 or 500 ms, through Hermite while it moves); a step |
| Where the cuts and the smear act | in the loop (every echo again); on the wet (every echo once, the loop a pure gain) |
| The cuts | Low Cut 3.2328 Hz·2^(13v), High Cut 21.12 kHz·2^(−8v) (the template's converter), High Cut then Low Cut; first-order lowpasses matched to the analog one-pole at DC, the cutoff (or fs/4) and Nyquist, in unity-DC form, the highpass x − lowpass; first-order TPT (bilinear, prewarped, limited to 0.49 fs); TPT SVFs (12 dB/octave, Butterworth) |
| Smear | diffusion: four Schroeder allpasses per line (0.29, 0.47, 0.71, 0.97 ms left; 0.31, 0.43, 0.79, 1.03 ms right; in seconds), gain 0.7·Smear (a placeholder); dispersion: eight first-order allpasses per line, each delaying DC by 1 + Smear·1 ms·fs samples (a placeholder). The line is read early by the smear's length at Smear 0 (2.44 ms, or 8 samples), so the echo's time is exact |
| Feedback | k = Feedback × a top: 0.9 (a placeholder), or 1 (sustains) |
| Dry/Wet | equal power, sin((1 − w)·π/2) and sin(w·π/2); linear |
| Width | mid/side on the wet, 0 mono |
| The coefficients (the cuts, Smear) | at every host sample where a knob moved; on a 32-sample grid counted from reset |
| The switch | a 10 ms crossfade that fades the lines' input too; skip |
| The ramps | Feedback, PingPong, Spread, Width, the cuts and Dry/Wet 10 ms linear at host samples, Smear 100 ms (10–200 ms measured); or steps |
| Denormals | every line write and filter and smear state flushed to 0 below 2^−30; below FLT_MIN; never |
| The times' range | 3 ms (above the diffusers' 2.44 ms) to 4 s (a placeholder: 1/2 down to 30 BPM); the times in seconds, clamped |

A fade-out stops the effect at its last sample above 0, its ramps with it (the chorus's finding). Switched on again, it starts empty. There is no oversampling: a delay is linear. **At rest** means every line silent for longer than any read reaches (its whole length) and every filter and smear state exactly 0.

The prototype takes its times in seconds. Under Sync the engine passes `noteSeconds(value, bpm)` ([note_value.hpp](../../libs/dsp/include/anoesis/dsp/control/note_value.hpp)); with Sync off, the knob's seconds.

The tests, [delay_candidates_test.cpp](../../tests/dsp/effects/delay_candidates_test.cpp) (15 cases), pin each law to its definition and check the following:
- both cuts' ends and midpoints against the template's converter; the prewarp's limit; **the matched lowpass has the analog one-pole's magnitude at DC (to 10⁻¹²), the cutoff and Nyquist** at 44.1, 48 and 96 kHz from 3.23 Hz to 26.5 kHz; a dispersion stage's DC group delay; Spread's input at its ends and a centred input's power at five settings;
- **Dry/Wet 0 is the input to the bit**, for every candidate;
- **each echo arrives at its time**: nothing before it and the echo there, for 1/8D at 120 BPM, 1/16T at 128 and 1/2 at 93, at 44.1, 48 and 96 kHz, under both smears;
- **at Smear 0 the two smears are the same delay, to the bit**, in the loop and on the wet;
- each pass scales the echo by k (0.81 in energy at Feedback 100%, within 0.5% on a 1 kHz burst), and on the wet each echo is k times the last;
- **ping-pong's patterns**: Spread's input at 0 gives left at L, right at R, and both equal at L + R; at 10, L, L + R, 2L + R; both routings the same to the bit at Spread 10; output panning at 0 centres every echo; normal mode keeps a left click on the left, exactly;
- a time change: crossfaded or stepped, the wet after it is a fresh delay's at the new time; the step is heard at once, the crossfade over its fade;
- stable at Feedback 100% under both tops, Smear 10, the second-order cuts, 3 and 4.7 ms, both modes, 44.1–192 kHz;
- silence gives exact silence and the delay at rest; at rest within 8 s at Feedback 50%; a mono input stays mono at Width 0 in both modes;
- the switch: off is the input to the bit, skip is a fresh processor, a crossfade is the input after its fade, and switched on again it starts empty;
- the coefficients' grid settles on the per-sample ones, to the bit;
- **every setting is bit for bit the same at host blocks 1, 37 and 4096**, with a switch and every knob moving, and with a ramp across the switch off and on;
- nothing allocates, and the lifecycle contract holds.

Writing them found three things:
- **The smear's compensation delays a change.** The diffusers follow the line, so a time change is heard their length (118 samples at 48 kHz) after the read moves. The echo's total time is still exact. The tests measure from the moment the change is heard.
- **The matched lowpass's coefficients' DC gain was 1.3·10⁻⁴ off at 3 Hz** in the usual form (the float-near-DC pitfall, eq.md). The unity-DC form makes the coefficients exact (theory above); stage 2 found that the running filter still stalls within ulp/(b₀ + b₁) of a constant input.
- **The 3 Hz Low Cut leaves a tail.** Its state remembers each echo for about 50 ms, so the tests compare later echoes within 10⁻⁶ in energy or 0.1%, not to zero.

[delay_report.cpp](../../tests/dsp/effects/delay_report.cpp) (`[delay-report]`, about 4 s in relwithdebinfo) prints the tables below. Everything is at 48 kHz unless a table says otherwise.

## What they measured

### 1. The times

The template's 16 synced values at 120 BPM, their length in samples at 44.1 kHz, and the error of rounding them to a whole sample.

| Value | ms at 120 BPM | samples at 44.1 kHz | whole samples' error, µs | at 128 BPM, samples | error, µs |
|---|---:|---:|---:|---:|---:|
| 1/64 | 31.25 | 1378.12 | 2.8 | 1291.99 | 0.2 |
| 1/32T | 41.67 | 1837.50 | 11.3 | 1722.66 | 7.8 |
| 1/64D | 46.88 | 2067.19 | 4.3 | 1937.99 | 0.3 |
| 1/32 | 62.50 | 2756.25 | 5.7 | 2583.98 | 0.4 |
| 1/16T | 83.33 | 3675.00 | 0.0 | 3445.31 | 7.1 |
| 1/32D | 93.75 | 4134.38 | 8.5 | 3875.98 | 0.5 |
| 1/16 | 125.00 | 5512.50 | 11.3 | 5167.97 | 0.7 |
| 1/8T | 166.67 | 7350.00 | 0.0 | 6890.62 | 8.5 |
| 1/16D | 187.50 | 8268.75 | 5.7 | 7751.95 | 1.1 |
| 1/8 | 250.00 | 11025.00 | 0.0 | 10335.94 | 1.4 |
| 1/4T | 333.33 | 14700.00 | 0.0 | 13781.25 | 5.7 |
| 1/8D | 375.00 | 16537.50 | 11.3 | 15503.91 | 2.1 |
| 1/4 | 500.00 | 22050.00 | 0.0 | 20671.88 | 2.8 |
| 1/2T | 666.67 | 29400.00 | 0.0 | 27562.50 | 11.3 |
| 1/4D | 750.00 | 33075.00 | 0.0 | 31007.81 | 4.3 |
| 1/2 | 1000.00 | 44100.00 | 0.0 | 41343.75 | 5.7 |

Then the longest value, 1/2, against the tempo, and one line's memory for the longest time (a power of two, floats).

| Longest time | 1/2 reaches it down to | 44.1 kHz | 48 kHz | 96 kHz | 192 kHz |
|---|---:|---:|---:|---:|---:|
| 2 s | 60 BPM | 0.5 MB | 0.5 MB | 1.0 MB | 2.0 MB |
| 4 s | 30 BPM | 1.0 MB | 1.0 MB | 2.0 MB | 4.0 MB |
| 6 s | 20 BPM | 2.0 MB | 2.0 MB | 4.0 MB | 8.0 MB |

- **Whole samples put every echo within 11.3 µs of its note value** (half a sample at 44.1 kHz), a thousandth of the shortest value. Over 20 echoes at k = 0.9 the error doesn't grow: each pass rounds the same time, so echo n is n times the rounded time, at most 0.23 ms off at the 20th echo.
- **4 s keeps 1/2 exact down to 30 BPM** at 1 MB a line at 48 kHz (two lines, so 2 MB; 8 MB at 192 kHz). 2 s stops at 60 BPM, which a slow ballad's half note passes; 6 s doubles the memory for tempos below 30.

### 2. The read

Echo n's level at 5, 10 and 15 kHz re its level at 1 kHz, dB: 44.1 kHz, Delay 5000.5 samples (Hermite's worst fraction), Feedback 100%, the cuts at their open ends (first-order TPT, which barely touch the treble at 44.1 kHz, so the read's loss stands out), Smear 0.

| Read | echo | 5 kHz | 10 kHz | 15 kHz |
|---|---:|---:|---:|---:|
| whole samples | 1 | −0.03 | −0.03 | −0.08 |
| whole samples | 5 | −0.07 | −0.13 | −0.37 |
| whole samples | 10 | −0.08 | −0.21 | −0.70 |
| whole samples | 20 | −0.02 | −0.25 | −1.23 |
| Hermite | 1 | −0.07 | −0.77 | −3.61 |
| Hermite | 5 | −0.32 | −3.81 | −17.95 |
| Hermite | 10 | −0.59 | −7.56 | −35.78 |
| Hermite | 20 | −1.03 | −15.03 | −85.54 |

- **A fractional read darkens every repeat**: 3.6 dB at 15 kHz on the first echo, 18 dB by the fifth, 86 dB by the twentieth. The darkening depends on the time's fraction, so two note values would darken differently, and the same value at another tempo or rate differently again.
- **Whole samples keep the treble**: 1.2 dB at 15 kHz by the 20th echo, all of it the open High Cut's.

### 3. Feedback

The echoes to −60 dB and their time at 1/4 at 120 BPM (500 ms), from the law; then the wet's steady level on white noise, dB re the input (Delay 250 ms, the cuts open (matched), measured over 8–10 s).

| Top | Feedback | k | dB a pass | echoes to −60 dB | s at 1/4, 120 BPM | wet level |
|---:|---:|---:|---:|---:|---:|---:|
| 0.9 | 25% | 0.225 | −12.96 | 4.6 | 2.3 | −1.2 |
| 0.9 | 50% | 0.450 | −6.94 | 8.7 | 4.3 | −0.6 |
| 0.9 | 75% | 0.675 | −3.41 | 17.6 | 8.8 | 0.6 |
| 0.9 | 100% | 0.900 | −0.92 | 65.6 | 32.8 | 3.8 |
| 1.0 | 25% | 0.250 | −12.04 | 5.0 | 2.5 | −1.1 |
| 1.0 | 50% | 0.500 | −6.02 | 10.0 | 5.0 | −0.4 |
| 1.0 | 75% | 0.750 | −2.50 | 24.0 | 12.0 | 1.3 |
| 1.0 | 100% | 1.000 | 0.00 | never | never | 9.3 |

- **Under the 0.9 top, Feedback 100% is 66 echoes to −60 dB** (33 s at 1/4 at 120 BPM): "long lasting echoes" that still "fade away". The middle of the knob gives about 9 echoes, the tutorials' "feedback… in the middle".
- **A top of 1 sustains for good**: the wet was +9.3 dB after 10 s and still rising, as the loop gives the input back at unit gain at every pass (the open cuts' losses only shape its edges). That is a freeze, which the manual's "fade away" doesn't describe.
- **The level rises with feedback**: up to +3.8 dB at 100% (the theory's 7.2 dB, less the open High Cut's losses on noise). Nothing after the delay but the compressor sees it.

### 4. Ping-pong

The first six echoes of a click, ms and side (L, R, C, or the louder side and by how many dB), and the wet's energy re normal mode's: Delay L 1/8 = 250 ms, Delay R 1/8D = 375 ms at 120 BPM, Feedback 70%, Width 100%.

| Routing | Spread | click | echoes | wet energy, dB |
|---|---:|---|---|---:|
| normal | — | centred | 250 L, 375 R, 500 L, 750 R+5, 1000 L, 1125 R | 0.0 |
| normal | — | left | 250 L, 500 L, 750 L, 1000 L, 1250 L, 1500 L | |
| Spread's input | 0% | centred | 250 L, 375 R, 625 C, 875 L, 1000 R, 1250 C | 0.0 |
| Spread's input | 0% | left | 250 L, 625 R, 875 L, 1250 R, 1500 L, 1875 R | |
| Spread's input | 50% | centred | 250 L, 375 R, 625 R+10, 875 L, 1000 R, 1250 R+10 | 0.0 |
| Spread's input | 50% | left | 250 L, 625 R, 875 L, 1250 R, 1500 L, 1875 R | |
| Spread's input | 100% | centred | 250 L, 625 R, 875 L, 1250 R, 1500 L, 1875 R | 0.0 |
| Spread's input | 100% | left | 250 L, 625 R, 875 L, 1250 R, 1500 L, 1875 R | |
| output panning | 0% | centred | 250 C, 625 C, 875 C, 1250 C, 1500 C, 1875 C | 0.0 |
| output panning | 0% | left | 250 C, 625 C, 875 C, 1250 C, 1500 C, 1875 C | |
| output panning | 50% | centred | 250 L+8, 625 R+8, 875 L+8, 1250 R+8, 1500 L+8, 1875 R+8 | 0.0 |
| output panning | 50% | left | 250 L+8, 625 R+8, 875 L+8, 1250 R+8, 1500 L+8, 1875 R+8 | |
| output panning | 100% | centred | 250 L, 625 R, 875 L, 1250 R, 1500 L, 1875 R | 0.0 |
| output panning | 100% | left | 250 L, 625 R, 875 L, 1250 R, 1500 L, 1875 R | |

- **Spread's input gives the manual's Left-Center-Right at 0**: 250 L, 375 R, 625 C, then again. At 100% it is a pure ping-pong, and in between the centred echoes lean to one side (R+10 at 50%).
- **Output panning never gives Left-Center-Right**: at 0 every echo is centred, at the pure ping-pong's times. So it is the reading the manual's sentence rules out.
- **Both routings are the same at Spread 100%** (tested to the bit), and both keep a centred click's wet energy at normal mode's (0.0 dB).
- **A left-only input** bounces from the left in Spread's input at every setting, since only line A takes it. In normal mode it stays left, the channels never meeting.

### 5. The cuts

The laws (Hz), from the template's converter.

| Knob | 0 | 2.5 | 5 | 7.5 | 10 |
|---|---:|---:|---:|---:|---:|
| Low Cut | 3.2 | 30.8 | 292.6 | 2783.7 | 26483.1 |
| High Cut | 21120.0 | 5280.0 | 1320.0 | 330.0 | 82.5 |

Echo n's gain re k^(n−1), dB: Low Cut 5 (292 Hz), High Cut 5 (1.32 kHz), Delay 250 ms, Feedback 50%, Smear 0.

| Design | Place | echo | 100 Hz | 292 Hz | 700 Hz | 1.32 kHz | 5 kHz |
|---|---|---:|---:|---:|---:|---:|---:|
| 1-pole, matched | in the loop | 1 | −9.9 | −3.3 | −1.9 | −3.3 | −12.1 |
| 1-pole, matched | in the loop | 4 | −39.7 | −13.3 | −7.5 | −13.3 | −48.3 |
| 1-pole, matched | on the wet | 1 | −9.9 | −3.3 | −1.9 | −3.3 | −12.1 |
| 1-pole, matched | on the wet | 4 | −9.9 | −3.3 | −1.9 | −3.3 | −12.1 |
| 1-pole, TPT | in the loop | 1 | −9.8 | −3.2 | −1.8 | −3.2 | −12.2 |
| 1-pole, TPT | in the loop | 4 | −39.3 | −12.9 | −7.1 | −12.9 | −48.6 |
| 1-pole, TPT | on the wet | 1 | −9.8 | −3.2 | −1.8 | −3.2 | −12.2 |
| 1-pole, TPT | on the wet | 4 | −9.8 | −3.2 | −1.8 | −3.2 | −12.2 |
| 2-pole, TPT | in the loop | 1 | −18.7 | −3.0 | −0.5 | −3.0 | −23.7 |
| 2-pole, TPT | in the loop | 4 | −74.9 | −12.2 | −1.8 | −12.1 | −95.0 |
| 2-pole, TPT | on the wet | 1 | −18.7 | −3.0 | −0.5 | −3.0 | −23.7 |
| 2-pole, TPT | on the wet | 4 | −18.7 | −3.0 | −0.5 | −3.0 | −23.7 |

The open High Cut (21.12 kHz): its loss a pass and over 20 passes at three rates, dB (a click through the cuts alone, Low Cut 0), against the analog one-pole's.

| Design | Rate | 10 kHz | 15 kHz | 20 kHz | 10 kHz × 20 | 15 kHz × 20 |
|---|---|---:|---:|---:|---:|---:|
| 1-pole, TPT | 44.1 kHz | −0.01 | −0.06 | −0.80 | −0.3 | −1.3 |
| 1-pole, TPT | 48.0 kHz | −0.09 | −0.34 | −1.78 | −1.9 | −6.8 |
| 1-pole, TPT | 96.0 kHz | −0.68 | −1.51 | −2.70 | −13.5 | −30.3 |
| 1-pole, matched | 44.1 kHz | −0.85 | −1.97 | −3.06 | −17.1 | −39.3 |
| 1-pole, matched | 48.0 kHz | −0.84 | −1.91 | −3.15 | −16.7 | −38.2 |
| 1-pole, matched | 96.0 kHz | −0.79 | −1.67 | −2.75 | −15.9 | −33.5 |
| analog | — | −0.88 | −1.77 | −2.78 | −17.6 | −35.5 |

Then High Cut 5 (1.32 kHz) and 7.5 (330 Hz) at two rates: the response at the cutoff and an octave above, dB.

| Design | High Cut | 44.1 kHz: fc | 2 fc | 96 kHz: fc | 2 fc |
|---|---:|---:|---:|---:|---:|
| 1-pole, TPT | 5.0 | −3.01 | −7.05 | −3.01 | −7.00 |
| 1-pole, TPT | 7.5 | −3.01 | −6.99 | −3.01 | −6.99 |
| 1-pole, matched | 5.0 | −3.01 | −7.02 | −3.01 | −7.00 |
| 1-pole, matched | 7.5 | −3.01 | −6.99 | −3.01 | −6.99 |

- **In the loop each repeat is filtered again**: the fourth echo is four times the first in dB (−39.7 against −9.9 at 100 Hz), the "muffled sounding echoes" building up. On the wet every echo has the first one's tone.
- **The second-order cuts in the loop close fast**: the fourth echo is 75 dB down at 100 Hz and 95 dB at 5 kHz, a narrow band after a few repeats. The first-order cuts darken gradually.
- **The bilinear open High Cut depends on the rate**: over 20 passes at 10 kHz, 0.3 dB at 44.1 kHz, 1.9 at 48 and 13.5 at 96. **Matched, it is 16–17 dB at every rate**, within 1.7 dB of the analog design's 17.6 (the first-order matched section is close to the analog curve, not on it, between its three points). The price: at 44.1 and 48 kHz the open High Cut darkens long repeats where the bilinear one barely does.
- **Below the top, the two designs agree**: −3.01 dB at the cutoff and −7.0 an octave above at 1.32 kHz and 330 Hz, at both rates. The matched design differs only near Nyquist.

### 6. Smear

Echo n's length (the span of the middle 90% of its energy, ms), its peak re the unsmeared echo's at the same place (dB: the energy is the same, so a lower peak is a softer attack), and how much later its 250 Hz band arrives than its 4 kHz band, re the unsmeared echo (ms). A click, Delay 250 ms, Feedback 50%, the cuts open.

| Smear | Place | Smear | echo 1: ms | peak | 250 Hz − 4 kHz | echo 5: ms | peak | 250 Hz − 4 kHz |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| none | — | 0.0 | 0.0 | 0.0 | 0.00 | 0.0 | 0.0 | 0.00 |
| diffusion | in the loop | 2.5 | 1.4 | −1.1 | 0.06 | 5.6 | −12.1 | 0.32 |
| diffusion | in the loop | 5.0 | 2.2 | −4.5 | 0.02 | 11.9 | −14.5 | 0.09 |
| diffusion | in the loop | 7.5 | 3.8 | −10.9 | −0.18 | 19.4 | −14.7 | −0.92 |
| diffusion | in the loop | 10.0 | 6.0 | −12.4 | −0.61 | 30.5 | −15.0 | −3.15 |
| diffusion | on the wet | 2.5 | 1.4 | −1.1 | 0.06 | 1.4 | −1.1 | 0.06 |
| diffusion | on the wet | 5.0 | 2.2 | −4.5 | 0.02 | 2.2 | −4.5 | 0.02 |
| diffusion | on the wet | 7.5 | 3.8 | −10.9 | −0.18 | 3.8 | −10.9 | −0.18 |
| diffusion | on the wet | 10.0 | 6.0 | −12.4 | −0.61 | 6.0 | −12.4 | −0.61 |
| dispersion | in the loop | 2.5 | 1.3 | −3.6 | 1.66 | 9.1 | −9.8 | 8.25 |
| dispersion | in the loop | 5.0 | 1.4 | −4.9 | 2.79 | 13.2 | −7.1 | 14.01 |
| dispersion | in the loop | 7.5 | 1.0 | −3.8 | 3.41 | 13.4 | −5.7 | 17.13 |
| dispersion | in the loop | 10.0 | 1.0 | −2.8 | 3.69 | 12.4 | −5.9 | 18.55 |
| dispersion | on the wet | 2.5 | 1.3 | −3.6 | 1.66 | 1.3 | −3.6 | 1.66 |
| dispersion | on the wet | 5.0 | 1.4 | −4.9 | 2.79 | 1.4 | −4.9 | 2.79 |
| dispersion | on the wet | 7.5 | 1.0 | −3.8 | 3.41 | 1.0 | −3.8 | 3.41 |
| dispersion | on the wet | 10.0 | 1.0 | −2.8 | 3.69 | 1.0 | −2.8 | 3.69 |

- **Diffusion in the loop smears each repeat further**: at Smear 10, echo 1 is 6.0 ms long and echo 5 is 30.5 ms, its peak 15 dB down. That is "smeared out over time" and "real world echoes", and a softer attack on every repeat is "tame the bounciness". It spreads every band alike (within 3 ms).
- **Smear grows evenly over the knob** on the fifth echo (5.6, 11.9, 19.4, 30.5 ms at 2.5, 5, 7.5, 10), and the first echo's peak falls steadily (−1.1 to −12.4 dB).
- **Dispersion is a chirp**: by echo 5 at Smear 10 the 250 Hz band arrives 18.6 ms after the 4 kHz band. Its energy spreads less (9–13 ms by echo 5), and its peak drops less (−6 to −10 dB).
- **On the wet, every echo is smeared once**: the fifth like the first.

### 7. A time change

The click at a time change (energy above 1 kHz re a unit step, dB): a 220 Hz sine at −6 dBFS faded in, the change at 1.6 s, Feedback 50%, Dry/Wet 50%. For a glide, the read's speed re real time while it moves (1 plays at pitch, below 0 runs backwards). The changes aren't whole periods of the tone (125 ms is 27.5).

| Change | stepped | crossfade: 10 ms | 20 ms | 50 ms | 100 ms | glide: 100 ms | 500 ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| 1/8 → 1/8D (250 → 375 ms) | −7.3 | −38.5 | −49.8 | −58.4 | −64.4 | −20.2 (−0.25) | −33.8 (0.75) |
| 250 → 260 ms | −3.0 | −41.9 | −48.4 | −56.8 | −62.8 | −41.6 (0.90) | −55.5 (0.98) |
| 1/8 → 1/8T (250 → 166.7 ms) | −11.4 | −41.0 | −51.0 | −61.8 | −67.8 | −22.2 (1.83) | −37.0 (1.17) |

- **A step clicks hard** (−3.0 to −11.4 dB): the echo jumps to another point of the waveform.
- **A 10 ms crossfade isn't enough on an echo** (−38.5 to −41.9 dB). Unlike the reverb's PreDelay, whose fade passes through the network (−86.5 to −90.9 dB), a delay's echo comes out as it is, fade and all. **50 ms takes every change to −56.8 dB or below**; 20 ms is at the edge (−48.4 to −51.0).
- **A glide is a pitch bend**: a change of 125 ms over 100 ms runs the read backwards (−0.25) and clicks at −20.2 dB; even over 500 ms it is −33.8 dB and a quarter-tone bend. A small change glides cleanly (250 → 260 ms over 500 ms, −55.5 dB), which is the tape-delay effect Phase 2 may want.

### 8. A knob step

The click (as table 7; Delay 250 ms, Feedback 50%, Dry/Wet 50%), measured where it is heard: at the step, or 250 ms later for a knob that changes only what is written into the lines (*).

| Step | stepped | 10 ms ramp, coefficients on the 32-sample grid | 10 ms ramp, coefficients every host sample |
|---|---:|---:|---:|
| Feedback 50 → 90% (*) | −30.5 | −53.8 | −53.8 |
| PingPong off → on (*) | −29.0 | −52.4 | −52.4 |
| Spread 100 → 0% (ping-pong) (*) | −29.0 | −50.4 | −50.4 |
| Width 100 → 0% (ping-pong) | −33.0 | −56.3 | −56.3 |
| Low Cut 0 → 5 | −34.8 | −33.0 | −49.5 |
| High Cut 0 → 5 | −25.1 | −36.6 | −60.0 |
| Dry/Wet 50 → 100% | −37.6 | −49.2 | −49.2 |

Smear's changes: the click with Smear's ramp of each length, the coefficients every host sample (Smear 0 → 10 and 3 → 7, in the loop).

| Smear | Step | stepped | 10 ms | 50 ms | 100 ms | 200 ms | 10 ms on the grid |
|---|---|---:|---:|---:|---:|---:|---:|
| diffusion | 0 → 10 | −6.8 | −34.0 | −55.6 | −61.6 | −67.6 | −11.6 |
| diffusion | 3 → 7 | −13.4 | −48.2 | −65.3 | −71.2 | −77.0 | −24.4 |
| dispersion | 0 → 10 | −17.1 | −28.3 | −38.8 | −44.3 | −50.1 | −24.1 |
| dispersion | 3 → 7 | −30.6 | −62.6 | −74.4 | −79.6 | −84.3 | −44.7 |

- **Every knob clicks stepped** (−25.1 to −37.6 dB), and a 10 ms ramp takes Feedback, PingPong, Spread, Width and Dry/Wet to −49.2 dB or below.
- **Feedback, PingPong and Spread are heard a delay later.** They change what is written, so their click comes out with the next echo. (Measured at the step, they read −98 to −108 dB, a measurement of nothing: the first run of this table did that.)
- **The cuts need their coefficients every host sample.** On the 32-sample grid a ramp is 15 small steps of a filter on the output, and clicks as much as one step does (−33.0 and −36.6 dB). Every host sample takes them to −49.5 and −60.0 dB. The reverb's grid didn't click because its coefficients are loop gains inside a network.
- **Smear needs a longer ramp**: a moving allpass gain modulates what passes through it. Diffusion at 100 ms is −61.6 dB for the knob's whole range (10 ms: −34.0). Dispersion needs 200 ms (−50.1).
- (The first run's Width row read −307.8 dB: in normal mode with equal times and a mono input the wet was already mono, so Width changed nothing. It now runs in ping-pong.)

### 9. Dry/Wet

The output's power on white noise, dB re the input (Delay 250 ms, the cuts open, measured over 2–4 s).

| Law | Feedback | 25% | 50% | 75% | 100% (the wet) |
|---|---:|---:|---:|---:|---:|
| linear | 0% | −2.2 | −3.6 | −3.2 | −1.3 |
| linear | 50% | −2.1 | −3.3 | −2.5 | −0.6 |
| equal power | 0% | −0.2 | −0.6 | −1.1 | −1.3 |
| equal power | 50% | −0.1 | −0.3 | −0.5 | −0.6 |

- **An echo is uncorrelated with the dry** over any window shorter than the delay, so their powers add, as the reverb's do. **Equal power stays within 1.3 dB of the input** (the wet's own −1.3 dB at Feedback 0 is the open High Cut's loss on noise at 48 kHz); linear dips 3.6 dB at 50%.
- On a held tone the echo is correlated with the dry at some times and not others (a comb), whatever the law.

### 10. The switch

The click at a toggle (as table 7; Delay 250 ms, Feedback 50%, Dry/Wet 50%), against a 50 ms crossfade to or from the delay running all along.

| Switching | The lines' input | on → off | off → on |
|---|---|---:|---:|
| skip | as it is | −23.9 | −34.3 |
| 10 ms crossfade | as it is | −47.1 | −57.7 |
| 10 ms crossfade | faded in | −47.1 | −57.7 |

- **Skipping clicks** (−23.9 dB switching off), as for every effect; **a 10 ms crossfade** is −47.1 and −57.7.
- **Fading the lines' input changes nothing here**: the first echo comes 250 ms after the switch, long after its fade. It is kept, as in every effect with memory, for short times (3 ms).

### 11. Silence

The time from a 100 ms tone's end (300 Hz at −1 dBFS) to −120 dB re the tone, to exact zero out, and to rest (every line, filter and smear state 0), s, and the subnormal outputs on the way (no FTZ; Delay 250 ms, Smear 3, Dry/Wet 50%, the cuts open).

| Top | Feedback | Flushed below | −120 dB | exact zero | at rest | subnormal outputs |
|---:|---:|---|---:|---:|---:|---:|
| 0.9 | 50% | FLT_MIN | 4.49 | 27.50 | > 30 | 6053 |
| 0.9 | 50% | 2^−30 (−181 dB) | 4.49 | 6.74 | 10.50 | 0 |
| 0.9 | 50% | never | 4.49 | > 30 | > 30 | 308454 |
| 0.9 | 100% | FLT_MIN | 32.49 | 206.25 | 210.26 | 27729 |
| 0.9 | 100% | 2^−30 (−181 dB) | 32.49 | 48.49 | 52.49 | 0 |
| 0.9 | 100% | never | 32.49 | > 240 | > 240 | 3641979 |
| 1.0 | 100% | FLT_MIN | > 60 | > 60 | > 60 | 0 |
| 1.0 | 100% | 2^−30 (−181 dB) | > 60 | > 60 | > 60 | 0 |
| 1.0 | 100% | never | > 60 | > 60 | > 60 | 0 |

- **Flushed at FLT_MIN, the delay at Feedback 100% runs for 3.5 minutes** after the sound stops (206 s to zero, 210 s to rest). **Below 2^−30 it is 48.5 s**, and 6.7 s at 50%, with no subnormal output; the −120 dB times are the same in every row.
- **At rest is the tail plus the line's length**: 4 s after the last non-zero write (10.50 against 6.74 s), because a later, longer time could read anything still in the line.
- **Unflushed, it never stops**: 3.6 million subnormal outputs in 240 s at 100%.
- **A top of 1 never rests**, flushed or not.

## CPU

A stereo 512-sample block at 48 kHz: a 110 Hz saw at full scale, Delay L 250 ms and R 375 ms, Feedback 50%, Low Cut 2, High Cut 3, Smear 3, Dry/Wet 30%. Measured in relwithdebinfo on the M1 Ultra, the median of three runs ([baselines.md](../performance/baselines.md)). "% of a core" is the block's time over its 10.67 ms.

| Candidate | µs | % of a core |
|---|---:|---:|
| **The defaults** (normal mode, whole samples, the matched cuts and diffusion in the loop) | **21.2** | **0.20** |
| ping-pong (Spread's input) / output panning | 17.1 / 18.4 | 0.16 / 0.17 |
| the fractional read (Hermite) | 26.6 | 0.25 |
| the cuts first-order TPT / second-order TPT | 19.9 / 21.2 | 0.19 / 0.20 |
| the cuts and smear on the wet | 18.5 | 0.17 |
| dispersion | 22.0 | 0.21 |
| a time change every block: a 50 ms crossfade / a 100 ms glide | 22.1 / 21.0 | 0.21 / 0.20 |
| the cuts and Smear moving every block: coefficients every host sample / on the 32-sample grid | 33.4 / 22.2 | 0.31 / 0.21 |
| off (skip) / off (crossfade finished) | 0.06 / 0.06 | 0.00 |

- **The delay costs 0.20% of a core**, the cheapest effect but the EQ. The diffusers are four tap reads and writes per line per sample.
- **Moving the cuts and Smear with their coefficients every host sample costs 12.2 µs more** (33.4 against 21.2): two matched designs (a tan and two square roots each) per sample while a knob moves. On the grid it is 1 µs, but it clicks (table 8). At rest it costs nothing.
- **A crossfade in progress costs 0.9 µs** (a second tap read per line).
- Ping-pong measured 4 µs cheaper than normal mode though the arithmetic per sample is the same; not investigated (Phase 3).
- **Off costs nothing measurable.**

## Recommendations

*Stage 1's recommendations, as written. Where only the demo can settle a question, the recommendation is the working hypothesis, and the measurement is what makes it the safer default. Chosen by the project owner on 2026-11-29, every one ([The decision](#the-decision)).*

| # | Question | Recommendation | Why | Alternatives | Settled by |
|---|---|---|---|---|---|
| 1 | **The structure and ping-pong** | **Two lines**: A has Delay L's time and comes out on the left, B has Delay R's and comes out on the right. **Normal mode**: each channel into its own line, each line feeding back into itself. **Ping-pong**: each line feeds the other, and **Spread distributes the input**: A takes (L + s·R)/√(1 + s²) and B (1 − s)·R/√(1 + s²), s = Spread. | The only reading that gives the manual's "Left-Center-Right" at Spread 0 (250 L, 375 R, 625 C, table 4) and a pure ping-pong at 10; a centred input's energy the same in every mode (0.0 dB). | Output panning (Spread pans the lines' outputs): mono echoes at Spread 0, never Left-Center-Right. | DL6, DL7 |
| 2 | **The times** | **In seconds per line**, clamped to 3 ms–4 s, **rounded to whole samples** and read by `DelayLine::tap()`. Under Sync the engine passes `noteSeconds(value, bpm)` for one of the 16 values 1/64–1/2; with Sync off, the knob's seconds. | Every echo within 11.3 µs of its note value (table 1), and no treble lost to the read (1.2 dB at 15 kHz by echo 20, against Hermite's 86, table 2). | A fractional read through Hermite (each repeat darker by its fraction; 5.4 µs more). | DL1, DL2, DL4 |
| 3 | **The longest time** | **4 s** (two lines of 1 MB at 48 kHz, 4 MB at 192 kHz), a placeholder. Longer times clamp. **A choice for the owner.** | 1/2 exact down to 30 BPM (table 1). | 2 s (half the memory; 1/2 clamps below 60 BPM). 6 s (twice the memory; 20 BPM). | DL3 |
| 4 | **A time change** (a knob, or a tempo change under Sync) | **A 50 ms crossfade between a tap at the old time and one at the new**; a change during a fade waits for its end. **A choice for the owner**: longer than the other effects' 10 ms fades. | −56.8 to −61.8 dB with no pitch (table 7). 10 ms is −38.5 to −41.9: an echo has nothing to smooth its fade, unlike the reverb's PreDelay. | 20 ms (−48.4 to −51.0). 10 ms (clicks). A glide (a pitch bend; −20.2 dB on 1/8 → 1/8D over 100 ms). | DL12 |
| 5 | **Feedback** | **k = 0.9 × Feedback, linear** (the top a placeholder). | 66 echoes to −60 dB at 100%, about 9 in the middle (table 3); always fading ("fade away", p. 26). | A top of 1 (a freeze at 100%: never at rest, the wet still rising after 10 s). | DL5 |
| 6 | **The cuts** | **In the loop, High Cut then Low Cut, first order**: Low Cut 3.2328 Hz·2^(13·v) and High Cut 21.12 kHz·2^(−8·v) (the template's converter), each a lowpass matched to the analog one-pole at DC, the cutoff (or fs/4) and Nyquist, run in unity-DC form; Low Cut the input less its lowpass. **A choice for the owner** (matched against bilinear). | "At each delay": each repeat darker (table 5). Matched, the open High Cut is the same at every rate (16–17 dB at 10 kHz over 20 passes), where bilinear is 0.3 dB at 44.1 kHz and 13.5 at 96 (table 5c). Below the top they agree within 0.05 dB. | First-order TPT (brighter long repeats at 44.1/48 kHz, but a different delay at 96 kHz; 1.3 µs cheaper). Second order (the fourth echo 75–95 dB down at the band's edges). On the wet (every echo the first one's tone). | DL8, DL9 |
| 7 | **Smear** | **Diffusion in the loop**: four Schroeder allpasses per line (0.29, 0.47, 0.71, 0.97 ms and 0.31, 0.43, 0.79, 1.03 ms, in seconds), gain 0.7 × Smear/10 (a placeholder), **the line read early by their length** so the echo's time is exact and Smear 0 is no smear to the bit. **A choice for the owner** (what Smear is). | Each repeat longer and softer (echo 5 30.5 ms long, its peak 15 dB down at Smear 10, table 6): "smeared out over time", "tame the bounciness", and users' "diffusion". | Dispersion (a chirp: echo 5's bass 18.6 ms behind its treble). On the wet (every echo smeared once). | DL10, DL11 |
| 8 | **The coefficients** | **At every host sample where a cut or Smear moved.** **A choice for the owner**: unlike the reverb's 32-sample grid. | The grid clicks on the cuts (−33.0 and −36.6 dB, against −49.5 and −60.0, table 8) and on Smear (−11.6 against −34.0 at 10 ms). Costs 12.2 µs a block only while a knob moves; nothing at rest. | The 32-sample grid (1 µs while moving; clicks). Interpolated coefficients (Phase 3). | — |
| 9 | **Dry/Wet** | **Equal power**: the dry by sin((1 − w)·π/2), the wet by sin(w·π/2), exactly 1 and 0 at the ends. | The echoes are uncorrelated with the dry: within 1.3 dB of the input, where linear dips 3.6 dB at 50% (table 9). As the reverb. | Linear. | DL14 |
| 10 | **Width** | **Mid/side on the wet**, 0 mono, in both modes. | "A width of 0 creates mono echoes" (p. 26); a mono input stays mono at 0 (tested). | — | DL15 |
| 11 | **The ramps** | **Feedback, PingPong (the routing), Spread, Width, the cuts and Dry/Wet 10 ms linear ramps at host samples; Smear 100 ms.** | Steps click at −25.1 to −37.6 dB, 10 ms ramps at −49.2 dB or below; Smear's diffusion at 100 ms is −61.6 dB over the knob's range, 10 ms −34.0 (table 8). v1.1's "smoother dry/wet". | Steps. Smear at 10 ms. | DL13, DL18 |
| 12 | **The switch** | **A 10 ms crossfade that fades the lines' input too.** Faded out, the delay stops at the fade's last sample above 0, its ramps with it; the echoes are cut. Switched on, it starts empty. | −47.1 and −57.7 dB against −23.9 skipped (table 10). "It will stop processing" (p. 20). | Skip. A ring-out. | DL16 |
| 13 | **Denormals and at rest** | **Every line write and filter and smear state flushed below 2^−30, as the reverb's. At rest is every line silent for its whole length and every state 0.** | At rest 48.5 s after Feedback 100% instead of 206 s, with no subnormal output (table 11). | FLT_MIN (the other effects'). | — |
| 14 | **Oversampling, latency, modulation** | **None** (1×, no latency). **Not a modulation destination**, and no CC beyond the manual's nine. | A linear effect makes no harmonics. None of the delay's controls is among the 27 destinations (§6). | — | DL17 |

### What the library needs (stage 2)

- **`effects/delay.hpp`**: `effects::Delay`, a stereo `BlockProcessor` (prepare, reset, process) with:
  - two `DelayLine`s sized for the longest time and flushed below 2^−30, read by `tap()`;
  - each line's time crossfade (50 ms; a change during a fade waiting);
  - the knobs as `LinearSmoother`s (Feedback, PingPong, Spread, Width, the cuts and Dry/Wet 10 ms, Smear 100 ms);
  - the routing; the switch; `latencySamples()` (0) and `isAtRest()`.
- **The smear sits behind one interface** (a type that prepares at a rate and reports its length, smears a sample at an amount, resets and reports silence), so Phase 2 can add dispersion, a tape wow or a reverse as a type. `BasicDelay<Diffusion4>` is the decided one.
- **The laws as plain functions:** `delayLowCutHzFor()`, `delayHighCutHzFor()`, the matched lowpass in unity-DC form (`matchedLowpass()`; the EQ's design with the shelf's gain at 0, so the two could share it), `delaySpreadInput()`. The Rack module and Phase 2 reuse them.
- **Tests first:**
  - bit for bit the prototype's decided settings at host blocks 1, 37 and 4096 at three rates, three knob sets, through a script of events: every knob moving, out-of-range values, a time change during its own crossfade, PingPong toggled mid-tail, the switch off with knobs moved during its fade and on again; with no allocation;
  - the lifecycle contract; silence gives silence; Dry/Wet 0 the input to the bit; every echo at its time; Smear 0 the line's echo; at rest;
  - each law to its definition;
  - deliberate breaks, each caught: output panning, the fractional read, a glide, a step, a 10 ms crossfade, the cuts on the wet, the TPT and second-order cuts, dispersion, a top of 1, linear Dry/Wet, the coefficients on the grid, Smear at 10 ms, a skip switch, an unfaded input, a FLT_MIN flush, steps.
- **CPU:** the coefficient designs while a knob moves are a third of the block; interpolating them, or a cheaper tan, is Phase 3's.

### What this pushes on

- **M1.7 task 7 (the compressor):** it follows the delay. The delay's wet rises by up to 3.8 dB at Feedback 100% on a broadband sound (table 3).
- **M1.7 task 8 (the chain):** the delay adds no latency and needs no oversampling. It sits between the reverb and the compressor at the host rate. Its at-rest time is the tail plus 4 s: up to 52.5 s at Feedback 100% (table 11), the longest of any effect, so skipping it when off or at rest matters most here. Its memory is 2 MB at 48 kHz, 8 MB at 192 kHz, all allocated at `prepare()`.
- **M1.8 (the engine):** the engine owns one `effects::Delay` sixth in the chain. Once a block it sets the times: with Sync on, `noteSeconds(value, bpm)` from the host tempo (a tempo change is a time change, crossfaded); with Sync off, the knobs' seconds. The switch is `setEnabled()` at the parameter's sample. It takes no modulation.
- **M1.9 (the parameters):** eleven, persisted:
  - Delay L and Delay R (CC 106, 107): with Sync on, the 16 values 1/64 … 1/2, stepped (`syncNoteValues` from 1/2 to 1/64, without 1/2D and 1/64T; DL1); with Sync off, ms (a placeholder 1–1000 ms, exponential; DL2);
  - Feedback 0–100% (CC 112); PingPong off/on; Spread 0–100% (CC 111); Width 0–100% (CC 113);
  - Low Cut (CC 108), 3.23 Hz–26.5 kHz exponential; High Cut (CC 109), 21.12 kHz–82.5 Hz, the knob up lowering it;
  - Smear 0–10 (CC 110); Dry/Wet 0–100% (CC 92); on/off, automatable.
- **M1.10 (presets):** Copy and Paste carry the ten controls, not the checkbox, as the other effects' do.
- **M1.11 (the panel):** the checkbox, the PingPong switch and nine knobs. Delay L and R read note values or ms with Sync, the cuts Hz.
- **R1 (the Rack module):** a stereo in and out, a clock input for the times (or CV in 1 V per octave of time), CV on Feedback, Smear and Dry/Wet, a ping-pong gate, and a freeze gate (Phase 2's).
- **Phase 2:** a tape mode (the glide, saturation and wow in the loop), freeze (k = 1, the input closed), dispersion as a smear type, the second-order cuts, a reverse delay, multi-tap patterns.

## The decision

Chosen by the project owner on 2026-11-29: every recommendation and the hand-offs (Decisions log). The five choices put to the owner went to the recommendations: the longest time 4 s, a time change a 50 ms crossfade, the cuts matched to the analog one-pole, Smear as diffusion, and the coefficients every host sample.

- **The structure:** two lines, A (Delay L, out left) and B (Delay R, out right). Normal mode: each channel into its own line, each feeding back into itself. Ping-pong: each line feeds the other; Spread distributes the input, A taking (L + s·R)/√(1 + s²) and B (1 − s)·R/√(1 + s²). The PingPong switch a 10 ms ramp between the routings.
- **The times:** in seconds per line, clamped to 3 ms–4 s (the top a placeholder), rounded to whole samples, read by `DelayLine::tap()`. Under Sync the engine passes `noteSeconds()` for the 16 values 1/64–1/2.
- **A time change:** a 50 ms crossfade of taps; a change during a fade waits for its end.
- **Feedback:** k = 0.9 × Feedback (a placeholder), linear.
- **The cuts:** in the loop, High Cut then Low Cut, first order, Low Cut 3.2328 Hz·2^(13·v) and High Cut 21.12 kHz·2^(−8·v), each a lowpass matched to the analog one-pole at DC, the cutoff (or fs/4) and Nyquist, run in unity-DC form; Low Cut the input less its lowpass.
- **Smear:** diffusion in the loop, four Schroeder allpasses per line (0.29, 0.47, 0.71, 0.97 ms; 0.31, 0.43, 0.79, 1.03 ms), gain 0.7 × Smear/10 (a placeholder), the line read early by their length.
- **The coefficients:** at every host sample where a cut or Smear moved.
- **Dry/Wet** equal power; **Width** mid/side on the wet; **Feedback, PingPong, Spread, Width, the cuts and Dry/Wet** 10 ms linear ramps, **Smear** 100 ms.
- **The switch:** a 10 ms crossfade that fades the lines' input too; the echoes cut; switched on, empty.
- **Denormals:** every write and state flushed below 2^−30; at rest when every line is silent for its whole length and every state is 0.
- **No oversampling, no latency, no modulation.** The smear behind one interface.
- **The hand-offs** to tasks 7 and 8, M1.8, M1.9, M1.10, M1.11 and R1 as listed under [What this pushes on](#what-this-pushes-on).

## As built

Stage 2 (2026-11-29) built the decision in `libs/dsp`, test first.

- **[delay.hpp](../../libs/dsp/include/anoesis/dsp/effects/delay.hpp)** has:
  - the laws as plain functions, the same expressions as the prototype's: `delayLowCutHzFor()`, `delayHighCutHzFor()`, `delayMatchedLowpass()` with its state `DelayLowpass` (the unity-DC form), and `delaySpreadInput()`; the decided constants (`delayMinSeconds`, `delayMaxSeconds`, `delayMaxFeedback`, the cuts' ends and octaves, `delayFlushThreshold`, `delayRampSeconds`, `delaySmearRampSeconds`, `delayTimeFadeSeconds`);
  - **`delaySyncNoteValues`**: the 16 synced values, shortest first, a contiguous run of `syncNoteValues`, for M1.9's knob (tested against the template's list in order);
  - **the `DelaySmear` concept**: a smear's `prepare(rate, flushThreshold)`, its `lengthSamples(line)` at amount 0 (which the line is read early by), `setAmount()`, `process(line, x)`, `reset()` and `isSilent()`. A Phase 2 smear is a type meeting it;
  - **`DelayDiffusion4`**, the decided smear: four Schroeder allpasses per line on `DelayLine::tap()`, gain 0.7 × Smear;
  - **`BasicDelay<Smear>`**, with `Delay = BasicDelay<DelayDiffusion4>`: the times in seconds (`setTimes(left, right)`, clamped to 3 ms–4 s), the knobs as fractions (M1.9 maps them), `setPingPong()`, the switch, `latencySamples()` (0) and `isAtRest()` (switched off and faded out, or every line silent for its whole length and every state 0).
- **[delay.cpp](../../libs/dsp/src/delay.cpp)** holds the smear's prepare, reset and silence and the delay's implementation, explicitly instantiated for `DelayDiffusion4`.
- **What differs from the prototype**, each to the bit: the reads' positions held as whole sample counts (the prototype's floats were whole numbers); only the decided path; the equal-power sines recomputed only when Dry/Wet moves; the matched designs computed only for the decided cut (the prototype's `CutCoefficients` held every design's fields).

**Tests** ([delay_test.cpp](../../tests/dsp/effects/delay_test.cpp), 16 cases):
- the prototype's `Settings{}` is the decision, field by field, and the library's constants are its values, the diffusers' lengths included;
- the laws are the prototype's to the bit over 101 values of each knob at three rates; **the matched lowpass settles on a constant input within float's stall** (below);
- `delaySyncNoteValues` is the template's 16 values in order, strictly longer each;
- `DelayDiffusion4` meets `DelaySmear`, its lengths 118 and 123 samples at 48 kHz, and at amount 0 it is a pure delay of 118 samples, to the bit;
- **bit for bit the prototype's decided settings** at host blocks 1, 37 and 4096, at 44.1, 48 and 96 kHz, three knob sets (the defaults, every knob at its top with 4 s times, every knob at its bottom with 3 ms times), through a script of 28 events: every knob moved; a time change during its own crossfade; times past both ends; PingPong on and off with echoes in the lines; the switch off with Smear, Feedback and a 3 ms time moved during its fade, and on again; out-of-range values; Feedback low at the end;
- **18 deliberate breaks, each told apart**, after the decided setting is required to match on the same input: output panning, the fractional read, a glide, a step, a 10 ms crossfade, the cuts and smear on the wet, the first- and second-order TPT cuts, dispersion, a top of 1, linear Dry/Wet, the coefficients on the grid, Smear's ramp at 10 ms, a skip switch, an unfaded input, stepped knobs, a flush at FLT_MIN, and none;
- off is the input to the bit, and so is Dry/Wet 0 at Feedback 100%, ping-pong and Smear 10;
- **every echo at its time**: the 16 synced values at 93 and 128 BPM at three rates, nothing before the echo and the echo there; **the times clamp**: 7 s is 4 s (192,000 samples), 1 ms is 3 ms; **Smear 0 is the line's echo**, the prototype's dispersion at Smear 0 to the bit;
- silence gives silence; after a tone at Feedback 50% the delay is at rest within 7 s, its output exactly 0 (table 11: 10.5 s at 250 ms, here 100 ms); the knobs clamp; no latency; a mono input stays mono at Width 0 in both modes; nothing allocates; the lifecycle contract; a knob and a time moved during the switch-off's fade don't make the output depend on the blocks.

The first run of the bit-for-bit test and every break passed.

**A stage-1 claim corrected.** Stage 1 said the unity-DC form gives "a DC gain of exactly 1 by construction". That is true of its coefficients (a₁ is b₀ + b₁ − 1, so no rounded 1 + a₁). The stage-2 test ran the filter on a constant 0.75 for 200,000 samples and expected 0.75 to the bit; at 3.23 Hz it settled 8.6·10⁻⁵ short (and 3.3·10⁻⁶ at 82.5 Hz). A first-order filter run in float moves by (b₀ + b₁)(x − y₁) a sample, and once that is below half an ulp it stops: within ulp/(b₀ + b₁) of the input, 1.1·10⁻⁴ at 3.23 Hz. Through Low Cut that is a DC leak near −80 dB, inaudible. The test now requires the stall's bound, and the theory, the prototype's comment and the effects guide say what is true.

**Red first.** The cases were written before the header existed, so the first build failed to compile. That only shows the code was missing. Afterwards they were run against an inert `process()` (a pass-through): 9 of the 16 failed. The other 7 pin what a pass-through also has: the decided defaults, the laws, the synced values, the smear's own interface, off and Dry/Wet 0, no allocation and the lifecycle. The breaks, clamps, mono and at-rest cases carry the guards the reverb's stage 2 added (the decided setting must match first, the top setting must change the input, the wet must be there, the delay must not be at rest after a tone), so none passed against the stub.

### CPU (stage 2)

The library beside the prototype's decided settings in the same runs, the same block as the stage-1 CPU table, the median of three runs ([baselines.md](../performance/baselines.md)).

| Benchmark | the library, µs | the prototype, µs |
|---|---:|---:|
| the decided settings | 13.8 | 21.5 |
| the cuts and Smear moving every block | 29.6 | 35.1 |
| off | 0.06 | — |

- **36% cheaper than the prototype**, 0.13% of a core: the settings' per-sample branches gone (the read, the place, the slope, the pan), the mix's sines only when Dry/Wet moves, and only the decided cut's coefficients computed.
- **A moving cut or Smear still costs 15.8 µs a block**: two matched designs (a tan and two square roots each) per sample. Interpolating the coefficients is Phase 3's.

## References

- J. O. Smith, *Physical Audio Signal Processing*, "Delay lines", "Feedback comb filters", "Allpass filters" and "Schroeder allpass sections" (online, CCRMA).
- M. R. Schroeder, "Natural sounding artificial reverberation", J. Audio Eng. Soc. 10(3), 1962 (the allpass section used as a diffuser).
- J. Dattorro, "Effect design, part 2: Delay-line modulation and chorus", J. Audio Eng. Soc. 45(10), 1997 (fractional reads, interpolation and moving taps).
- V. Välimäki, J. S. Abel and J. O. Smith, "Spectral delay filters", J. Audio Eng. Soc. 57(7/8), 2009 (dispersion through chains of first-order allpasses).
- U. Zölzer (ed.), *DAFX: Digital Audio Effects*, 2nd ed., Wiley, 2011, ch. 2 (delays, ping-pong and multi-tap).
- M. Vicanek, "Matched one-pole digital shelving filters" (2019), the matched first-order design that eq.md adapts.
- The Sylenth1 manual v2.5, pp. 6, 9, 12, 20, 26–27, 32; the changelogs; the preset template and its converter; the forum threads and tutorials cited in the inventory.
