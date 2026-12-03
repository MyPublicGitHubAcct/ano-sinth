# How to build a master effect

The master effects (M1.7) are seven stereo processors in a fixed chain: distortion, phaser, chorus/flanger, EQ, reverb, delay, compressor. This guide is the effect-specific part of the process. Read [the common process](component-process.md) first. This guide doesn't repeat it, and adds what is particular to effects:
- the invariants every effect keeps;
- the prototype's standard axes and its process loop;
- the measurements that decided each question;
- the reverb, worked through all five steps;
- the decisions every effect raised and what decided them;
- what to watch out for, and the pitfalls tasks 1–5 found.

Written 2026-11-29 from tasks 1–5 (the distortion, the phaser, the chorus, the EQ, the reverb), with what task 6 (the delay, [delay.md](../dsp/delay.md)), task 7 (the compressor, [compressor.md](../dsp/compressor.md)) and task 8 (the chain, [effects-chain.md](../dsp/effects-chain.md)) taught.

## What an effect is here

Every effect keeps these invariants (PLAN.md, M1.7, "Invariants every task keeps"):
- **With every effect off, the engine renders exactly as without the effects, to the bit**, at no measurable cost ("If an effect is turned off, it will stop processing and free up CPU time", manual p. 20).
- **The output doesn't depend on the host's block size.** A knob change, a modulation grid point or a switch takes effect at its sample.
- **A stereo `BlockProcessor` in `anoesis::dsp::effects`** (`prepare`, `reset`, `process`, `latencySamples()`, `isAtRest()`), with no allocation after `prepare()`, no RTTI or exceptions and no JUCE. It must be usable on its own by R1's Rack modules.
- **Its varying part behind one interface**, so Phase 2 adds a type: the distortion's type registry, `PhaserStage`, `DelayInterpolator`, `EqShelf`, `ReverbTank`.
- **The knobs are 10 ms linear ramps at host samples**, unless a measurement says otherwise (the chorus's Delay and Depth are 100 ms).
- **The oversampling the manual gives:** the distortion 4×, the phaser and the chorus 2×. The others run at the host rate.
- **A global modulation destination** (the distortion's Amount, the phaser's CenterFreq) takes its modulation on the absolute 32-sample grid from the sources' global copies, clamped with the knob to the knob's range before the law (M1.5's decisions).
- **The switch is a 10 ms crossfade.** Faded out, the effect stops at the fade's last sample above 0, its ramps with it, and starts fresh when switched on again.

The files for effect `x` (the reverb's are linked):

| Stage | Files |
|---|---|
| 1 | `tests/dsp/effects/x_candidates.hpp`, `x_candidates_test.cpp`, `x_report.cpp`; `tests/dsp/benchmarks/x_benchmark.cpp`; `docs/dsp/x.md`; the inventory's "The x: what is known" ([reverb's](../reference/sylenth1-features.md#the-reverb-what-is-known)) |
| 2 | `libs/dsp/include/anoesis/dsp/effects/x.hpp`, `libs/dsp/src/x.cpp` ([reverb.hpp](../../libs/dsp/include/anoesis/dsp/effects/reverb.hpp), [reverb.cpp](../../libs/dsp/src/reverb.cpp)); `tests/dsp/effects/x_test.cpp` ([reverb_test.cpp](../../tests/dsp/effects/reverb_test.cpp)) |

## Step 1 for an effect: where the evidence is

- **The manual:** the effect's own section (pp. 21–28), the overview (p. 6: "Smooth reverb with adjustable pre-delay, damp, size and stereo width"), the chain's order (p. 9), the effects' general notes (p. 20: the switch, copy and paste), the CPU tips (p. 30) and the default CCs (pp. 31–32). Effects often have tips elsewhere: the chorus's vibrato recipe on p. 30 constrained its Depth law (CH3).
- **The template's fields:** each knob's range comment (`ReverbPredelay … (value range 0 -> 200)`), the switch (`XSwReverbOnOff`), and mode fields that older presets lack (`ZEQMode`, so a v2.1 preset loads in 1-pole mode, EQ13). A range in note values means the knob syncs; one in ms means it doesn't (the reverb's PreDelay against the delay's times, RV8).
- **The changelog:** effects have the most fix lines: the phaser's six (denormals, DC, feedback's gain, a switch-off click), the distortion's DC fix (v1.20), the reverb's "smoother dry/wet modulation" (v1.1). Each fix names a problem the design must not have.
- **The modulation destinations** (§6): whether the effect is one (PhsrFreq and DistAmnt are; the chorus, EQ and reverb aren't) decides whether it needs the global-destination path.
- **Users:** effects attract opinions about the sound ("metallic and thin"), workarounds ("Damp set to max, Size plus Dry/Wet almost to min"), and tempo behaviour ("changes with the song's bpm", which reopened S2 for the phaser).

## Step 2 for an effect: the prototype's standard axes

Every effect prototype so far had the effect's own axes (its curves, laws and structure) plus these, which are the same questions each time:

| Axis | Candidates seen | Why it is always an axis |
|---|---|---|
| Oversampling | 1×, 2×, 4× through the library's `Oversampler` | The manual gives it for three effects; for the others, show that 1× suffices (linear effects make no harmonics). |
| Where Dry/Wet mixes | inside the oversampled domain, or at the host rate | An unaligned dry path combs against the wet (the distortion's −66 dB notch). |
| Dry/Wet's law | linear, equal power | Linear keeps a correlated wet's level; equal power an uncorrelated one's (the reverb). |
| Width's place | mid/side on the wet, or on the output | On the wet keeps a stereo input's image at Width 0 (the phaser). |
| The switch | skip, a 10 ms crossfade, the crossfade with the effect's input faded too | Skipping clicks even at a neutral setting; an effect with memory needs its input faded (the chorus). |
| Ramps | 10 ms, longer, steps | Steps click; a ramp that moves a read glides its pitch (the chorus). |
| Coefficients' update | every host sample, every oversampled sample, a 32-sample grid | CPU against accuracy while a knob moves (the phaser, the EQ, the reverb). |
| Denormals | flushed below FLT_MIN or another threshold, or not | Feedback states sit in subnormals for good unflushed (every effect). |
| Stereo | both channels the same; L/R offsets; a stereo input or a mono sum | The manual's controls, and what a mono sum loses (the reverb's anti-phase). |

### The process loop

All five effects run the same loop shape (the chorus's prototype, [chorus_candidates.hpp](../../tests/dsp/effects/chorus_candidates.hpp), shows the oversampled form; the reverb's the host-rate one):

```cpp
void process(const AudioBlock& block) noexcept
{
    if (!running)
    {
        if (!isOn) return;            // off: the input, untouched, at no cost
        resetState();                 // switched on: start empty
        running = true;
    }
    for (std::size_t i = 0; i < n; ++i)
    {
        const float gate = fade.next();
        if (!isOn && !(gate > 0.0f))  // faded out: stop HERE, ramps and LFOs with it
        {
            running = false;
            return;                   // the rest of the block is the input
        }
        const float k1 = knob1.next(); // every ramp read once per host sample
        // ... grid points counted from reset(), not from the block's start
        const float x = in[i];
        const float y = effect(gate * x, k1, ...); // with memory: the input faded with the switch
        const float mixed = mix(x, y);             // inside the oversampled domain, if any
        out[i] = ((1.0f - gate) * x) + (gate * mixed);
    }
}
```

When the effect is oversampled, the per-host-sample values are computed into a `frames` array first (stopping at the fade-out's sample), then the oversampler's inner block is processed from them, and the crossfade with the dry is done at the host rate after downsampling.

## Step 3 for an effect: the measurements

| Question | Measurement | Example |
|---|---|---|
| A curve's or law's character | THD and the harmonic series on a −6 dBFS sine at five knob positions | the distortion: tanh 2% at Amount 0, a dB law spreading 10–30% THD over Amount 2.3–5 |
| Aliasing | `measureAliasing` on a coherent sine, at each oversampling factor | the distortion: tanh −45 dB at 1×, −130 dB at 4× |
| Response | the impulse response's spectrum; notch and peak positions in cents | the phaser: the middle notch exact when prewarped at the centre, +64 to +296 cents prewarped per stage |
| Interpolation | the gain at a half-sample delay; the error against a 32-tap sinc under a sweep | the chorus: linear at 1× −11.7 dB at 20 kHz, Hermite at 2× −0.5 dB |
| Feedback | the comb's peaks, notches and mean level against k | the chorus: +20 dB peaks at k 0.9, the mean +7.2 dB |
| Level against a setting | the output's power on noise or a saw; the impulse response's energy | the EQ's normalizations; the reverb's steady and onset levels |
| Decay | the Schroeder integral (T20 × 3), per octave band | the reverb's Size and Damp |
| Near Nyquist | the deviation from the analog design at 44.1, 48 and 96 kHz | the EQ: bilinear 9.5 dB short at TrebleFreq's top, matched within 0.4 |
| Clicks | the click measure ([common process](component-process.md#the-click-measure)) for each knob step, each mode change and the switch | every effect: steps −12 to −35 dB, 10 ms ramps −47 dB or below |
| Silence | the time to −120 dB and to exact zero, subnormal outputs, flushed or not | the chorus: an unflushed feedback line never empty; the reverb: 30 s to zero at FLT_MIN |
| CPU | a stereo 512-sample block at 48 kHz, a 110 Hz saw, three runs | 0.08% of a core (the EQ) to 0.78% (the phaser at 2×) |

## Worked example: the reverb (M1.7 task 5)

### 1. Identify

The sources, gathered into the inventory's [The reverb: what is known](../reference/sylenth1-features.md#the-reverb-what-is-known) (RV1–RV16):
- **The manual, p. 27**, quoted whole: Size "A high value will generate a slowly decaying reverb, similar to what can be heard in a very large hall"; Damp "attenuates the higher frequencies… a damping material that covers the walls of the room"; PreDelay "can also be used to create rhythmic reverb bursts when the Size parameter is low"; Width "Setting the width to 0 makes the reverb mono". Plus p. 30's "some reverb VSTs consume a lot more CPU time than Sylenth1's reverb!" and the CCs 91 and 102–105 from p. 32. The PDF was read with `pdftotext` after a fetch returned raw bytes.
- **The changelog:** one line in 20 years, v1.1's "Smoother dry/wet modulation for delay and reverb".
- **The template:** Size and Damp 0–10, PreDelay 0–200 (ms, so not synced), Width and Dry/Wet 0–100.
- **Users:** "either full on or barely noticable" and "very digital. Metallic and thin" (KVR, 2008), "Maybe it is a SynthEdit legacy reverb" (2016). Recorded as medium confidence for the description, low for the guess.
- **What isn't known:** the algorithm, the decay's range, every law. Each became a question, for example RV2: "Size's law: the decay time at Size 0, 2.5, 5, 7.5 and 10", with its protocol: "a single click, Dry/Wet 100%… T60 from the Schroeder integral".

One reading shaped the whole task. The knob set (size, damp, width, wet) is Freeverb's, and Freeverb's parallel combs ring metallically. So "parity" meant a sound users complain about, and the prototype had to measure that sound, not assume it.

### 2. Prototype

[reverb_candidates.hpp](../../tests/dsp/effects/reverb_candidates.hpp) has one processor with 14 axes. There are three topologies: Freeverb's combs and allpasses (its public-domain tunings), an 8-line Hadamard FDN, and Dattorro's plate. The other axes are two Size laws, four Damp laws, the input, three levels, modulation, the lengths' unit, PreDelay's change, the loops' update, Dry/Wet, the switch, the ramps and the flush. Its first test run found a candidate's flaw. The at-rest test failed on the plate, and a probe showed it at 2·10⁻⁹ after 20 s: Jot's one-pole absorbent filter, with its pole at 0.99999. The fix wasn't to loosen the test. A new candidate, a first-order shelf per loop, became the recommended one, and the flaw became table 3b.

The library's `DelayLine` had no exact whole-sample read: Hermite at fraction 1 sums four terms. So the prototype has its own `Line`, and that became a stage-2 requirement.

### 3. Measure

[reverb_report.cpp](../../tests/dsp/effects/reverb_report.cpp) prints ten tables in 6 s; the benchmark adds an eleventh. The findings that decided things:
- **Table 1:** the feedback law puts 71% of the knob under 2 s and ×2.43 into the last unit, users' "full on or barely noticeable". The decay-time law is exact in every topology.
- **Table 4:** the combs' late tail spreads 16.5 dB about its smoothing, against noise's 5.6. The modulated FDN's spreads 6.1, and it is dense by 92 ms.
- **Table 5:** a fixed input gain makes a pad's reverb 6.6–11 dB louder at Size 10. Holding the power makes a click's 10 dB quieter. Half-way splits it.
- **Table 6:** a mono-summed input silences an anti-phase sound.
- **Table 7:** linear Dry/Wet dips 2.3 dB at 50%, because the wet is uncorrelated.
- **Table 8:** a 10 ms PreDelay ramp reads 13 times real time backwards. A 10 ms crossfade of taps is −86.5 to −90.9 dB.
- **Table 10:** flushed at FLT_MIN, the reverb takes 30 s to reach zero at Size 5. Below 2^−30 it takes 6.8 s.

Two measurement mistakes were caught. A PreDelay step of exactly 11 periods of the test tone measured −140 dB, and the report changed to 50 → 2 ms. A subnormal count in the doc came from the wrong row. Fifteen recommendations went to the owner, four flagged as the owner's choice: the topology (parity against quality), the level, Dry/Wet's law (unlike the other effects') and the flush threshold (unlike the other effects').

### 4. The decision, and build

The owner chose every recommendation ([fb4e49c](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/fb4e49c)), so `Settings{}` was already the decision. Stage 2 ([605051e](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/605051e)):
- **Tests first:** [reverb_test.cpp](../../tests/dsp/effects/reverb_test.cpp) and two `DelayLine` cases, written against the intended API. They failed to compile. Later, against an inert `process()`, only 3 of 12 failed. Three tests passed only because a pass-through has their property (below), and were strengthened, after which 6 of 12 failed.
- **`DelayLine`** gained `tap()` and a flush threshold, FLT_MIN by default, so the chorus is unchanged.
- **`ReverbTank`**, `Fdn8` and `BasicReverb<Tank>`: the prototype's expressions copied in order. The shelf's pole, the level's reference and the mix's sines are cached, each a value provably the same.
- **Bit for bit** at host blocks 1/37/4096, at 44.1, 48 and 96 kHz, over three knob sets through 20 events. It passed on the first run. **19 deliberate breaks**, one per undecided candidate, each told apart, after the decided setting is required to match on the same input.
- 8% cheaper than the prototype: 50.3 µs a stereo block, 0.47% of a core.

### 5. Document

In the same commit: [reverb.md](../dsp/reverb.md)'s "As built" and stage-2 CPU, the docs index, the baseline, PLAN.md (task done, the current-status paragraph, hand-offs on tasks 6 and 8, M1.8–M1.11 and R1), and this guide.

## The other effects, in brief

| Task | The deciding evidence | The deciding finding | The decision | Commits |
|---|---|---|---|---|
| 1. Distortion ([distortion.md](../dsp/distortion.md)) | Five types, Amount 0–10, 4× (manual); v1.20 "Fixed DC offset in bitcrush distortion" | tanh −130 dB of aliasing at 4×; truncation adds half a step of DC; the mix outside the 4× domain combs (−66 dB at 5.5 kHz) | tanh, a triangle fold, a hard clip; drive linear in dB; Decimate in seconds and Bitcrush mid-tread inside 4×; the mix inside | [c4ba58c](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/c4ba58c), [3ce34e8](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/3ce34e8), [59fb704](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/59fb704) |
| 2. Phaser ([phaser.md](../dsp/phaser.md)) | Six stages, "the middle notch" (manual); six changelog fixes; a user: the rate follows the tempo | prewarping at the centre keeps the middle notch exact (per stage, +64 to +296 cents); a delay-free loop puts the peaks where designed (a unit delay, up to 294 cents off) | six TPT stages, prewarped at the centre; delay-free feedback with a 30 Hz highpass; the LFO Rate always synced (S2 changed) | [8fcd198](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/8fcd198), [97a285a](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/97a285a), [df1363b](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/df1363b) |
| 3. Chorus ([chorus.md](../dsp/chorus.md)) | "Two delay lines and two LFOs" per stage, the vibrato tip (manual); Delay 1–40 ms (template) | linear at 1× −11.7 dB at 20 kHz, Hermite at 2× −0.5; a 10 ms Delay ramp runs the read backwards; the switch needs the lines' input faded (−18.8 → −49.5 dB) | Hermite at 2×; the chorus's own sine every host sample; 100 ms Delay and Depth ramps; a reusable `DelayLine` | [ef891ec](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/ef891ec), [e8eb244](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/e8eb244), [1ca2f9e](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/1ca2f9e) |
| 4. EQ ([eq.md](../dsp/eq.md)) | "the maximum bass frequency", "will automatically normalize" (manual); v2.2's 2-pole mode | the SVF band added dips 5 dB; bilinear 9.5 dB short at TrebleFreq's top, matched within 0.4; "larger" overshoots 11.6 dB with overlap | a matched first-order shelf and an SVF shelf; the corner; the peak normalization on a 32-sample grid | [66f1f16](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/66f1f16), [5d1753f](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/5d1753f), [c81f9ab](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/c81f9ab) |
| 5. Reverb ([reverb.md](../dsp/reverb.md)) | the knobs' descriptions (manual p. 27); users' "metallic", "full on or barely noticeable" | the combs' 16.5 dB colouration; the feedback law's crowded knob; the one-pole absorbent's pole at 0.99999 | a modulated 8-line FDN; the decay-time law; a shelf per loop; the level half-way; PreDelay a crossfade of taps; a flush below 2^−30 | [d41ecec](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/d41ecec), [fb4e49c](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/fb4e49c), [605051e](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/605051e) |
| 6. Delay ([delay.md](../dsp/delay.md)) | Spread "a spread of 0 can create Left-Center-Right delay types", the cuts "at each delay", Smear "smeared out over time" (manual p. 26); the template's 16 note values and the cuts' laws | only Spread distributing the input gives Left-Center-Right; a fractional read loses 86 dB at 15 kHz by echo 20; a 10 ms time crossfade clicks on a raw echo (−38.5 dB), 50 ms doesn't; the cuts' coefficient grid clicks; the bilinear open High Cut changes with the rate | two cross-fed lines with Spread's input; whole samples; a 50 ms crossfade of taps; matched first-order cuts in the loop, coefficients every host sample; diffusion in the loop, compensated | [e70860f](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/e70860f), [1247f45](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/1247f45), and stage 2 ([as built](../dsp/delay.md#as-built)) |
| 7. Compressor ([compressor.md](../dsp/compressor.md)) | "works like a limiter", "immediately after the threshold has been exceeded" (manual p. 28); the converter's 189-entry Ratio table, which fits 1/(1 − 0.99·v) | smoothing the reduction in dB keeps the knobs' times at every level (a linear follower's attack 10.3 → 3.3 ms); RMS lets a sine 3 dB past a limit; automatic make-up raises onsets to +30 dBFS; unlinked moves the image 17.9 dB | a peak detector, the reduction smoothed in dB, max-linked; no make-up, lookahead or oversampling; 50 ms ramps for Threshold and Ratio; the reduction flushed where the gain is 1 to the bit | [04fe066](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/04fe066), [42f0076](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/42f0076), and stage 2 ([as built](../dsp/compressor.md#as-built)) |
| 8. The chain ([effects-chain.md](../dsp/effects-chain.md)) | "stacked in series… distortion, followed by the phaser, chorus, equalizer, reverb, delay and finally the compressor" (p. 9); "it will stop processing and free up CPU time" (p. 20); no changelog line on latency | the chain adds nothing (226.6 µs against the seven's 228.5); the round trips 10.67 samples, rising to 29.4 at 19 kHz; a skip at rest 0.19 of block-dependent difference; four effects' once-a-block flush block-dependent below FLT_MIN | typed members (`MasterEffects`), every effect off when fresh; separate domains; the latency unreported; no skip at rest; the flush on a 64-sample grid | [8db70bc](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/8db70bc), [263fc15](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/263fc15), and stage 2 ([as built](../dsp/effects-chain.md#as-built)) |

## Common decisions

| Decision | Options seen | What decided it, each time |
|---|---|---|
| **A knob's law** | linear in the knob; in dB; exponential (64^v for the EQ's frequencies); the physical quantity exponential in the knob (the reverb's T60); the classic coefficient (Freeverb's g = 0.7 + 0.28·Size) | **Spread the audible change over the knob.** Measure the quantity the knob controls at five positions and report the share of the knob spent in each range. The distortion's gain-linear law put 90% of the knob past 30% THD; the reverb's feedback law put 71% under 2 s. Take a template's range as given, and its law as a hypothesis. |
| **The unit a law works in** | per sample, per pass, in samples; or in seconds and Hz | **Seconds and Hz, always.** Anything per sample makes the effect different at 96 kHz: Freeverb's lengths and coefficient, the distortion's whole-sample holds, the EQ's bilinear corner near Nyquist. Test at 44.1, 48 and 96 kHz. |
| **Oversampling** | 1×, 2×, 4× | The manual where it says (4× distortion, 2× phaser and chorus); else 1× for a linear effect. The cost is the round trip (57–72% of the distortion's time) and its latency (4.30 or 3.18 samples, task 8's question). |
| **Where Dry/Wet mixes** | inside the oversampled domain; at the host rate | **Inside**, for an oversampled effect: the dry then has the wet's delay and the halfbands' response. At the host rate an unaligned dry combs. |
| **Dry/Wet's law** | linear; equal power | **Linear when the wet is correlated with the dry** (the distortion, phaser and chorus: equal power +3 dB). **Equal power when it isn't** (the reverb: linear −2.3 dB at 50%). Measure the output's power on noise at 25/50/75%. Write equal power as sin((1 − w)π/2) and sin(wπ/2), so both ends are exact. |
| **Width** | mid/side on the wet; on the output | **On the wet**: at Width 0 a stereo input's image survives in the dry (the phaser, chorus and reverb). |
| **The switch** | skip; a 10 ms crossfade; the crossfade with the input faded | **The crossfade**: a skip clicks (−4.8 dB for the distortion even at Amount 0; −8.9 to −16.3 for the reverb). **Fade the input too** when the effect has memory a toggle exposes: the chorus's lines (−18.8 → −49.5 dB) and the plate's taps (−44.1 → −57.7). The tail is cut when switched off, never rung out ("stop processing", p. 20). |
| **The ramps** | 10 ms linear; longer; steps | **10 ms**, unless the knob moves a read position or modulates the signal. Then measure. The chorus's Delay and Depth needed 100 ms, and the reverb's PreDelay a crossfade of taps (a ramp of 140 ms over 10 ms reads 13× real time backwards). The delay's times need a **50 ms** crossfade: an echo comes out raw, so a 10 ms fade's corners click (−38.5 to −41.9 dB), where the reverb's network smoothed its 10 ms fade to −87 dB. The delay's Smear (an allpass gain) needs 100 ms (10 ms: −34.0 dB). A compressor's ballistics smooth a stepped Threshold or Ratio already (−56.6 dB or below at a 10 ms attack); at a 0.1 ms attack the gain follows a ramp in steps at the waveform's peaks, so stage 1 measured 50 ms against 10 (−42.1 against −36.2). |
| **The coefficients' update** | every oversampled sample; every host sample; a 32-sample grid counted from reset() | **The cheapest that keeps the click at −47 dB or below.** Measure the click and the CPU of each while a knob moves. The phaser: every host sample (within −75 dB of every 2× sample). The EQ's normalization and the reverb's loops: the grid (27.6 against 127.2 µs a block; 56.5 against 124.3). The delay's cuts, filters on the output: every host sample, because the grid's 15 small steps click as much as one (−33.0 and −36.6 dB, against −49.5 and −60.0). |
| **Denormals** | flushed below FLT_MIN; below a higher threshold; not | **Always flushed**: unflushed, every feedback effect sits in subnormals for good. **FLT_MIN** for short tails; **a higher threshold** for a long one (the reverb's 2^−30, −181 dB: at rest 4–5 times sooner, nothing audible changed). |
| **Stereo** | both channels the same; L/R offsets; a stereo input or a mono sum | **What the manual's controls imply**, and never a mono sum where it loses a signal (an anti-phase input silenced). The phaser's LR Offset and the chorus's opposite phases are their own controls. |
| **Where a level-dependent effect smooths** | on the level, in the linear domain (the analog way); on the gain reduction, in dB | **In dB** (the compressor's stage 1): the knobs' times hold at every level and ratio (10.0 ms in every row), where a linear follower's attack shortens from 10.3 to 3.3 ms as the level rises. Measure a time at three levels before trusting it. |
| **The interface** | a registry of rows; a concept on a template parameter | **A registry** for a menu (the distortion's types, persisted by key and appended to in Phase 2); **a concept** for a structural part (the stages, the shelves, the interpolators, the tank). The decided type is an alias, explicitly instantiated. |

## Things to watch out for

- **A coefficient that depends on the sample rate.** Anything computed per sample, from a length in samples, or by a map that cramps near Nyquist. Render every candidate at 44.1, 48 and 96 kHz and compare the quantity the knob sets.
- **A level that grows with a setting.** Feedback raises a comb's mean level (+7.2 dB for the chorus), a long decay a reverb's steady level (+11 dB), a boost an EQ's (+21.6 dB). Nothing in the chain clips, so the next effect sees it. Measure the output's level across the knob and decide whether to compensate.
- **A neutral setting that isn't neutral to the bit.** 0 dB, Amount 0 and Dry/Wet 0 must be the input to the bit: build a correction added to the input (the EQ), and choose expressions whose ends are exact (cos(π/2) in float is −4.4·10⁻⁸).
- **A change that moves a read.** A ramp of a delay is a pitch shift. Measure the read's speed (above 1 runs backwards) and the click, against a crossfade of taps.
- **Something that runs to the end of the block.** A fade, a ramp or an LFO that advances "until the block ends" makes the output depend on the host. The bit-for-bit test at blocks 1/37/4096 with a switch and a knob moved during its fade catches it. Keep that case in every effect's stage-2 tests.
- **A switch that fades only the output.** If the effect has memory, its state at the toggle is heard. Fade the input with the gate, and measure off → on.
- **An at-rest time measured in tens of seconds.** The engine runs an effect that isn't at rest. Measure the time to exact zero, not only to −120 dB.
- **A neat theoretical constant.** A unity gain, a normalization or a compensation derived from theory can be off by the parts the theory ignores (the FDN's √8, 1.9 dB). Measure it.
- **A test that passes against a pass-through.** Breaks, clamps, mono and "told apart" tests are satisfied by a processor that does nothing. Run stage 2's cases against an inert `process()`.
- **A change that is heard later than it is made.** A knob that changes only what is written into a delay line (the delay's Feedback, PingPong, Spread) comes out with the next echo. Measure its click there, not at the step.
- **A step that changes nothing.** Before trusting a click number, check that the two steady renders differ. The delay's Width step on a mono wet read −307.8 dB.
- **A test signal that starts at full scale.** A saw starts at −1, so its first sample is a full-scale onset no detector catches. The compressor's first level table measured that sample as "the pluck's peak". Measure levels by RMS over a window, and onsets on their own.
- **A click measure on a change of steady distortion.** A step of a compressor's Release changes how much the steady output distorts, and the click measure counts the difference while it crossfades (−42.1 dB with no click in it). Say so beside the number, or measure something else.
- **A break the decided implementation can't show in its output.** The compressor's flush below 2^−22 dB changes no output sample (the gain is 1 to the bit there), so a FLT_MIN flush or none renders the same. Requiring "differs" would fail; requiring nothing would leave the flush untested. Require the same output *and* tell the break apart by what does differ: when the effect comes to rest.
- **A level that holds only for one setting.** A level-dependent effect's times, distortion and overshoot change with the level: measure at three levels (10, 20 and 30 dB over) and two ratios.
- **A test that never reaches silence.** A per-block flush only shows when a state decays into the subnormals: put a long silence in the block-size test (the chain, task 8).
- **An interpolator or filter inside a feedback loop.** Whatever it does, every repeat gets it again: n times by echo n. Measure the 20th echo, not the first.

## Pitfalls to avoid

| Pitfall | What went wrong | How it was found | The fix |
|---|---|---|---|
| **Truncating quantiser adds DC** | Bitcrush by truncation added half a step of DC under every signal, most likely the bug v1.20 fixed. | The distortion's silence and DC measurements. | Mid-tread rounding. |
| **An unaligned dry path combs** | Dry/Wet mixed at the host rate against a 4× wet made a comb with a −66 dB notch at 5.5 kHz; even a 4-sample delay left −20 dB at 17.6 kHz. | The distortion's frequency response at Dry/Wet 50%. | Mix inside the oversampled domain. |
| **Whole-sample holds tie the sound to the rate** | Decimate's holds in whole samples gave 172 Hz at 44.1 kHz and 375 Hz at 96 kHz for the same Amount. | Rendering at two rates. | A hold in seconds on a fixed-point clock. |
| **A skip switch clicks at a neutral setting** | Skipping the distortion clicked at −4.8 dB even at Amount 0: the effect's path isn't the dry path, even when it shapes nothing. | The switch table. | A 10 ms crossfade (−47 dB). |
| **Prewarping each stage drifts the centre** | The phaser's middle notch moved +64 to +296 cents at 2× with each stage prewarped. | The notch positions in cents. | Prewarp once, at the centre, and scale. |
| **A unit delay in a feedback loop moves the peaks** | The phaser's feedback through a one-sample delay pulled its peaks 12–294 cents and added one. | The peaks against the design. | A delay-free (zero-delay) loop. |
| **The switch-off stopped at the end of its block** | The phaser's LFO phase after switching on again depended on the host's blocks. | Stage 2's bit-for-bit test. | Stop at the fade's last sample above 0. Fixed in the prototype first. |
| **The ramps ran on past the fade** | In the block where a fade-out ended, the knobs' ramps ran to the block's end, so a ramp still moving when switched on again resumed from a block-dependent point. In the chorus, the phaser and the distortion. | The chorus's stage-2 bit-for-bit test, with a 100 ms ramp. | The ramps stop with the fade. Fixed in all three, with a regression test in each, and kept in the EQ and the reverb. |
| **A 10 ms ramp of a delay runs the read backwards** | The chorus's Delay ramped over 10 ms clicked at −16 to −27 dB. | The click table, with the read's speed. | 100 ms ramps for Delay and Depth; for PreDelay, a crossfade of taps. |
| **An unflushed feedback line never empties** | The chorus's line held the smallest subnormal for good. | The silence table. | Every write flushed (`DelayLine`). |
| **The library LFO's grid is too coarse at audio rates** | `Lfo`'s 32-sample grid was −31 dB off at 27.5 Hz. | Comparing the sweep against exact. | The chorus's own sine every host sample (`fastSinCos`). |
| **A shelf built as "the band added" dips** | x + (G − 1)·lp with a two-pole lowpass dips 5 dB below unity above the transition. | The EQ's shape table: its lowest gain. | The SVF shelf with zeros √G above the poles. |
| **Bilinear can't follow a corner past Nyquist** | TrebleFreq reaches 28.16 kHz; bilinear, clamped, was 9.5 dB short at 44.1 kHz. | Deviation from the analog design at three rates. | A first-order section matched at DC, Nyquist and the midpoint. |
| **Float loses the low end of a response built from z⁻¹** | The EQ's normalization grid was 4.7 dB off at low cutoffs and high rates. | Its error over 2000 random settings. | Hold each grid point as tan(ω/2), 1 − cos ω and sin ω. |
| **Complex float division is slow** | `std::complex<float>` division took the EQ's 2-pole normalization to 2.3 ms a block. | The benchmark. | \|N\|²/\|D\|² in real arithmetic, 20 times cheaper. |
| **A one-pole absorbent's pole reaches 1** | Jot's one-pole damping on a 0.36 s pass put its pole at 0.99999: a 0.07 Hz lowpass whose state took over a minute to empty. | The prototype's at-rest test failed on the plate. | A first-order shelf per loop, its pole at the crossover. |
| **A mono sum silences anti-phase sounds** | (L + R)/2 into a reverb gives no reverb at all for L = −R. | The stereo table's anti-phase column. | A stereo input. |
| **A crowded knob** | Freeverb's feedback law put 71% of Size under 2 s and ×2.43 into its last unit. | The share of the knob in each range. | The physical quantity exponential in the knob. |
| **The tone hides the step** | A 50 ms PreDelay step is 11 periods of 220 Hz, so it measured −140 dB. | An implausibly perfect number. | Steps that aren't whole periods. |
| **An interpolated read at a whole delay isn't the sample** | Hermite at fraction 1 sums four terms, so a fixed delay through `read<>()` isn't exact. | Bit-for-bit comparison of the reverb's fixed lines. | `DelayLine::tap()`. |
| **A fractional read in a feedback loop** | The delay's time through Hermite lost 3.6 dB at 15 kHz a pass, 86 dB by the 20th echo, and by an amount that depends on the time's fraction. | The read table: echo n's treble against its 1 kHz level. | Whole samples (`tap()`), at most half a sample (11.3 µs) off. |
| **A click measured at the wrong moment** | The delay's Feedback, PingPong and Spread steps read −98 to −108 dB: their effect comes out a delay later, outside the measure's window. | Numbers too good for a stepped knob. | Measure where the change is heard (250 ms later): −29.0 to −30.5 dB stepped. |
| **A coefficient grid on an output filter** | The delay's cuts ramped on the 32-sample grid clicked at −33.0 and −36.6 dB, worse than one step of Low Cut. | The knob-step table's grid column. | Coefficients every host sample while a knob moves (12.2 µs a block, nothing at rest). |
| **A 10 ms crossfade on a raw echo** | The delay's time changes crossfaded over 10 ms clicked at −38.5 to −41.9 dB, where the reverb's PreDelay measured −87. | The time-change table, against the reverb's. | 50 ms (−56.8 to −61.8 dB). |
| **A pole near 1 in float** | A first-order lowpass at 3.23 Hz, y = b₀x + b₁x₁ − a₁y₁, had coefficients whose DC gain was 1.3·10⁻⁴ off: float holds 1 + a₁ only to 1.5·10⁻⁴. And whatever the form, the running filter stalls once each step is below half an ulp: within ulp/(b₀ + b₁), 1.1·10⁻⁴ at 3.23 Hz. | The prototype's law test, at DC to 10⁻⁵; then stage 2's test of the running filter, which expected the bit and got 8.6·10⁻⁵ short. | y₁ + b₀(x − y₁) + b₁(x₁ − y₁): the coefficients unity at DC by construction; the stall's bound tested; the −80 dB DC leak through Low Cut accepted. Test the running filter, not only its coefficients. |
| **A bilinear filter's open end depends on the rate** | The delay's open High Cut (21.12 kHz, TPT) darkened 20 repeats by 0.3 dB at 10 kHz at 44.1 kHz and 13.5 at 96. | Its loss at three rates against the analog one-pole. | A first-order section matched to the analog magnitude (the EQ's design): 16–17 dB at every rate. |
| **A max-linked detector on a stereo test tone** | The compressor's RMS test fed a different sine to each side; max(\|L\|, \|R\|) has a larger mean square than either, so it read 1.6 dB more reduction than the theory. | The prototype's test failed by 1.6 dB. | A mono tone for a level test; a stereo signal only where the link is the question. |
| **Band-limiting raises noise peaks** | The compressor's 2× round trip on +12 dBFS white noise peaked at 7.7 against the input's 4, with the gain never above 1. | The stability test's peak bound failed only at 2×. | Bound the RMS at 2×, the peak at 1×. |
| **A flush threshold that changes the output** | The compressor's reduction flushed below 2^−21 dB moved the gain by an ulp: 10^(−G/20) at 2^−21 dB is 1 − 5.5·10⁻⁸, which rounds to the float below 1. | Working out where the gain rounds to 1. | 2^−22 dB, below which the gain is 1 to the bit; tested both sides. |
| **A flush once per block** | The `Oversampler`'s halfbands, the phaser's stages and the EQ's shelves flushed their states at the end of each host block, so in a decay to silence a state was zeroed at a block-dependent sample: the distortion, the phaser, the chorus and the EQ differed with the host's blocks by up to 4.4·10⁻³⁷. | The chain's stage-1 test at blocks 1/37/4096 across a long silence (task 8, table 6). Each effect's own test never decayed into the subnormals. Stage 1 blamed only the `Oversampler` for the phaser; stage 2's test, with the `Oversampler` fixed, found its stages. | Flush on `flushGridSamples` (64 host samples counted from the start), inside the sample loop or in pieces ending at the grid points. Put a long silence in every block-size test. |
| **A switch outside the effect** | The chain's constant-latency switch let the effect run to its block's end after the fade, then cut it off at the chain, so the effect's ramps ran on past the fade (0.14 of difference from sample 6005). | The chain's block-size test (task 8). | End the effect's block at the fade's last sample above 0. |
| **A skip at rest** | Skipping an effect at rest over a silent block stops its LFO, ramps and clocks for a time that depends on the host's blocks: 0.19 of difference for the phaser. | The chain's table 7 (task 8). | Don't skip, or advance every clock over the skipped samples exactly (Phase 3). |

## Checklist for a new effect

Stage 1:
- [ ] The manual's section, overview, chain, switch notes, CPU tips and CCs, quoted with pages; the template's fields and ranges; the changelog's lines; the destination list; users, with dates.
- [ ] The inventory's "The x: what is known" and its questions with protocols; the §10 summary row updated.
- [ ] A prototype with the effect's own axes and the standard ones (oversampling, the mix's place and law, Width, the switch with the input faded, ramps, the coefficients' update, denormals, stereo), defaults the expected recommendation, placeholders named.
- [ ] The prototype's tests, including block sizes with a switch and knob moves, the ramp across the switch, at rest, the neutral setting to the bit, every rate.
- [ ] A report table for every question: the law across the knob, the rate, the level, clicks for every knob and the switch, silence, and the effect's own; CPU three times.
- [ ] Every prose number checked against its table; the write-up in the house order; the recommendations with their tables and the owner's choices flagged.
- [ ] PLAN.md's status and current-status paragraph; the docs index; the baseline; `tools/check.sh`; the stage-1 commit.

The decision:
- [ ] "The decision" section, a Decisions log row, PLAN.md "Decided"; `Settings{}` equal to the decision; its own commit.

Stage 2:
- [ ] Tests first; run against an inert `process()` and strengthen anything a pass-through passes.
- [ ] The laws to the bit; the decided defaults pinned; the interface's concept.
- [ ] Bit for bit at blocks 1/37/4096, three rates, three knob sets, a script with out-of-range values, changes during their own fades, and the switch with knobs moved during its fade; and across a long silence (a decay into the subnormals), where a flush that isn't on `flushGridSamples` shows.
- [ ] Every undecided candidate told apart, after the decided setting matches on the same input; one that is output-neutral by design (the compressor's flushes) told apart by what does differ, such as the time to rest.
- [ ] Off and the neutral setting the input to the bit; silence; at rest; clamps; latency; mono; no allocation; the lifecycle contract.
- [ ] The library behind its interface, explicitly instantiated, in `CMakeLists.txt` and `public_headers.cpp`; the prototype's expressions in order; only provable caches.
- [ ] CPU beside the prototype; "As built"; hand-offs on task 8, M1.8–M1.11, R1 and any later task; PLAN.md; the index; the baseline; **this guide**; `tools/check.sh`; the stage-2 commit.

## The write-ups this guide draws on

[distortion.md](../dsp/distortion.md), [phaser.md](../dsp/phaser.md), [chorus.md](../dsp/chorus.md), [eq.md](../dsp/eq.md), [reverb.md](../dsp/reverb.md); [oversampling.md](../dsp/oversampling.md), [parameter-smoothing.md](../dsp/parameter-smoothing.md), [denormals.md](../dsp/denormals.md), [fast-math.md](../dsp/fast-math.md), [measuring-dsp.md](../dsp/measuring-dsp.md); [modulation-hand-offs.md](../dsp/modulation-hand-offs.md) for the global destinations.
