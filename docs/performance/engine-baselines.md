# The engine's CPU baselines

M1.8 task 7. Phase 3 optimises for CPU, and "profile first" (CLAUDE.md) needs a number before every change. Until now each milestone measured its own part. This page measures the whole engine on patches a user would play, finds where the time goes, and proposes which numbers Phase 3 starts from and aims at. It covers:
- what a baseline is for, what a steady-state benchmark measures, and what a sampling profile can and can't see;
- what is known about Sylenth1's CPU use;
- the patches and the runner that plays them;
- the measurements: every patch at every oversampling factor, the cost per voice, the profile of the costliest patch and an ablation that checks it;
- the recommendations, the project owner's decision, and the benchmarks as built.

**Status:** done (2026-12-05). The project owner chose every recommendation; stage 2 made the 1× and 2× rows the tracked baselines and `tools/bench.sh` runs them ([as built](#as-built)).

Read [benchmarking.md](benchmarking.md) and [engine.md](../dsp/engine.md) first. The numbers are recorded, dated, in [baselines.md](baselines.md).

## Theory

### What a baseline is for

A baseline is a number that later numbers are compared with. It has to be:
- **repeatable**: the same patch, the same notes, the same machine and build, so that a change of 5% means something;
- **representative**: a patch a user would play, so that a saving shows up where it matters;
- **decomposable**: patches that each stress one part (the voices, the effects, the modulation), so that a change to one part moves one row.

A microbenchmark of one filter is repeatable and decomposable but not representative: it doesn't know that 16 voices × 2 parts × 2 channels of it run at once, or what level reaches it. A whole patch is representative, and a few patches that each stress one part are decomposable too.

### A steady state

A benchmark times the same work many times. A performance (notes starting and stopping) changes from block to block, so its mean depends on where the timing starts. The runner here holds a patch's keys, renders 2 s so every envelope reaches its sustain, then times one block after another. Automation runs on during the timing, from absolute samples, so every timed block carries the same events. The arpeggiator keeps playing over held keys, so its patch is a steady state too.

### Per voice

The cost of a patch with N notes held is the cost of the engine with none (its effects, its idle frame) plus N times a voice. **The cost per voice is (cost at N − cost at 0) / N.** Timing one note as well checks that the cost is linear: if the first voice costs more than the average of 16, something is paid once per sounding voice that the average hides.

### What a sampling profile sees

macOS's `sample` stops the process every millisecond and records its call stack. Over 15 s that is about 11,000 stacks, so a function at 1% is seen about 110 times: ±10% of its share, enough to rank. Two limits:
- **Inlined functions are folded into their caller.** In an optimised build `fastTanh` has no frame of its own: its time appears as the ladder solver's. The profile ranks the functions that survive inlining.
- **This machine is virtualised** (Apple M1 Ultra, Virtual), so hardware counters (cache misses, branch mispredictions) are not available. The profile says where the time is, not why.

**An ablation checks the profile:** the costliest patch timed again with one part removed (the filters bypassed, one unison voice a slot, the effects off). What the removal saves is that part's cost, inlining included.

## What is known about Sylenth1

| Topic | What the source says | Source |
|---|---|---|
| Optimisation | "All time-critical parts have been heavily optimized using assembler, SSE processor instructions and innovative DSP algorithms." | The developer, KVR [p=2126421](https://www.kvraudio.com/forum/viewtopic.php?p=2126545), 26 Sep 2006 |
| Against SynthEdit | 256 oscillators and 32 filters in full stereo with 6 master effects would take about 5 times the CPU if built in SynthEdit, which "does not use (nor support the use of) SSE processor instructions". (Paraphrased.) | The same post |
| The size of the voice | v1: "8 Notes of polyphony, which adds up to a total of 256 simultaneous oscillator voices and 32 filters in realtime." Today: "With its 16 notes of polyphony this means you can play up to 512 voices simultaneously!" | [KVR news](https://www.kvraudio.com/news/lennardigital_releases_sylenth1_5961), 27 Sep 2006; [product page](https://lennardigital.com/sylenth1/) |
| The product page | "It uses highly optimized code and SSE instructions in order to reduce the CPU usage to a minimum." "It will also automatically turn off any parts that are not used, to save extra CPU time." | [Product page](https://lennardigital.com/sylenth1/) |
| Users | "Absolute cpu winners : FM8, Sylenth 1 ( Aliasing included )". "And the CPU load is still very low, unless you use 32 waves per voice and turn all the effects on, of course." | KVR thread ["Favourite Synths that uses 10% or less of your cpu"](https://www.kvraudio.com/forum/viewtopic.php?p=6220053), 27 Aug 2015 |

So:
- **Sylenth1 is known for low CPU, through SIMD (SSE) and hand-written assembler**, not through doing less.
- **Its worst case is the one this page calls "everything"**: 32 oscillator voices a note and every effect on. Users accept that it is heavy.
- **It skips unused parts**, as ours does since M1.4 task 5.
- Nothing gives a number for a voice, a filter or a patch. Inventory EN21 asks the demo.

## The prototype

The patches are code in [bench_patches.cpp](../../tests/render/bench_patches.cpp), built with the render tool's patch builder ([patch_builder.hpp](../../tests/render/patch_builder.hpp), shared with the golden renders' cases). Every patch and sound is our own.

| Patch | What it is | Keys held | Oscillator voices |
|---|---|---:|---:|
| `init` | The tests' init patch, which every earlier engine baseline played: one saw on A1, part A's filter (LP24), every effect off | 16 | 16 |
| `pad` | Four slots of 8 unison voices on both parts, detuned and spread wide; both filters LP24 with some resonance; slow envelopes; every effect off | 16 | 512 |
| `arp-bass` | A mono bass through the arpeggiator: two saws and a sub pulse, a driven LP24 with a mod envelope on its cutoff; Polyphony 1, Mono Legato, 1/16 at 128 BPM over a held minor triad, two octaves | 3 | 3 |
| `effects` | The init patch's voices, and all seven effects on at moderate settings | 4 | 4 |
| `modulation` | Two slots of 2 unison voices on two parts; all 16 modulation slots routed (pitch, phase, pan, cutoff, resonance, volume, mix, the LFOs' rate and gain); both LFOs and both mod envelopes; host automation: a filter knob every 32 samples, the mod wheel every 64, pressure every 128 | 16 | 64 |
| `everything` | The ceiling: the pad's voices, the modulation patch's routes and automation, and every effect | 16 | 512 |

- **[`BenchRun`](../../tests/render/bench_patches.hpp)** builds a `Synth` with the patch's settings (`setImmediately()`), prepares it at 48 kHz for blocks of 512 at the chosen factor, holds the first N keys, renders 2 s, and then renders one block each time it is called, with the automation's events for that block.
- **[The benchmark](../../tests/render/bench_patches_benchmark.cpp)** (`[!benchmark][engine-patches]`, hidden as every benchmark is) times each patch with its keys held and with none, `init` and `pad` with one key too, at 1×, 2×, 4×, 8× and 16×. `[engine-profile]` times the ablation. *Stage 2 split them: `[engine-patches]` now times the 1× and 2× rows and `[engine-profile]` the other factors and the ablation ([as built](#as-built)).*
- **The render tool plays one patch for a profiler:** `anoesis_render bench <patch> --factor 2 --seconds 20`, and `anoesis_render bench list` names the patches and the ablation's variants.

[The tests](../../tests/render/bench_patches_test.cpp) pin down the following:
- Each patch plays what the table says: its notes and its oscillator voices (the Voices readout), at 1× and 2×.
- Each plays above −26 dBFS and below full scale, with nothing dropped and the guard at 0.
- With no key held each is silent, its effects included.
- A timed block allocates nothing.
- The automation lands every `every` samples from the run's start, on its sine, within its range.
- Each ablation variant is the costliest patch with settings appended or its automation removed.

Four deliberate breaks of the runner were each caught: the automation counted from the block's start instead of the run's, its phase counted from the block's start, no automation in the timed blocks, and only two keys held.

**One difference found on the way:** the engine as constructed plays all four slots at one voice each, both parts heard, not the tests' init patch (one saw on A1). Nothing is wrong: the engine's defaults are each part's own, and the init patch is M1.10's to define. Until then, the baselines play the tests' init patch, so they continue the history in [baselines.md](baselines.md).

## Measurements

Apple M1 Ultra (virtualised), Apple clang 21.0.0, RelWithDebInfo. Stereo blocks of 512 at 48 kHz: a block lasts 10,667 µs, so 1,067 µs is 10% of a core. Each figure is the median of three runs of 100 samples; the three runs agree within 4%. The raw table is in [baselines.md](baselines.md).

### 1. Every patch at every factor

µs a block, keys held, and in brackets % of one core. 2× is the real-time default and 4× the render default (task 5).

| Patch | 1× | 2× | 4× | 8× | 16× |
|---|---:|---:|---:|---:|---:|
| `init` | 1,065 (10.0) | 1,987 (18.6) | 3,527 (33.1) | 6,474 (60.7) | 12,654 (118.6) |
| `pad` | 5,571 (52.2) | **10,228 (95.9)** | 18,974 (177.9) | 35,961 (337.1) | 68,648 (643.6) |
| `arp-bass` | 80 (0.8) | 156 (1.5) | 299 (2.8) | 567 (5.3) | 1,075 (10.1) |
| `effects` | 522 (4.9) | 976 (9.2) | 1,835 (17.2) | 3,616 (33.9) | 7,241 (67.9) |
| `modulation` | 4,779 (44.8) | **8,217 (77.0)** | 15,421 (144.6) | 28,051 (263.0) | 54,301 (509.1) |
| `everything` | 9,039 (84.7) | **14,471 (135.7)** | 24,820 (232.7) | 46,953 (440.2) | 89,861 (842.4) |

With no key held, every patch costs what its effects do: 5–6 µs at 1× with none on (16 at 2×), 228 µs at 1× with all seven (461 at 2×).

- **At the real-time default, the pad takes a whole core, and `everything` 1.4 cores.** The 2× default was decided knowing 16 init voices take 19% (task 5); the pad has 32 times as many oscillator voices.
- **`init` continues the history:** 1,065 µs against task 5's 1,040 for the same patch and notes, within the runs' spread.
- **A doubling of the factor costs 1.6–1.9 times, not 2.** The filter-heavy patches gain the most (`everything` 1.60× at 2×): Newton starts each sample from the last, and at a higher rate the last is closer, so it converges in fewer iterations (section 3).

### 2. Per voice

(cost with N notes − cost with none) / N, µs a block. `arp-bass` is one note at a time; `effects` four.

| Patch | Oscillator voices a note | 1× | 2× | 4× | 8× | 16× |
|---|---:|---:|---:|---:|---:|---:|
| `init` | 1 | 66 | 123 | 218 | 399 | 781 |
| `init`, the first voice alone | 1 | 62 | 106 | 196 | 389 | 774 |
| `pad` | 32 | 348 | **638** | 1,183 | 2,242 | 4,281 |
| `pad`, the first voice alone | 32 | 301 | 562 | 1,037 | 1,940 | 3,775 |
| `arp-bass` | 3 | 76 | 139 | 260 | 483 | 919 |
| `effects` | 1 | 73 | 128 | 219 | 391 | 772 |
| `modulation` | 4 | 298 | 513 | 961 | 1,748 | 3,384 |
| `everything` | 32 | 551 | **876** | 1,491 | 2,808 | 5,358 |

Notes that fit in one core beside the patch's effects:

| Patch | 1× | 2× | 4× |
|---|---:|---:|---:|
| `init` | 161 | 87 | 49 |
| `pad` | 31 | 17 | 9 |
| `modulation` | 36 | 21 | 11 |
| `everything` | 19 | 12 | 7 |

- **The cost is linear in the notes, with a surcharge.** The 16th pad voice costs about 16% more than the first (348 against 301 µs at 1×); an `init` voice 6%. A pad voice's state (32 oscillators with their residual buffers, two stereo filters) is large, so 16 of them may no longer fit the caches the first one did. This machine has no counters to confirm it.
- **A voice's cost depends on what it plays, not only on its oscillators.** A `modulation` voice has 4 oscillator voices and costs 86% of a `pad` voice, which has 32. Section 3 says why.

### 3. The profile

`everything` at 2× under `sample` for 15 s (10,927 stacks), each function's share of the time at the top of the stack, grouped:

| Where | Share |
|---|---:|
| **The ladder filter** (`LadderSolver::newton` alone: 66.6%) | **70.3%** |
| The oscillators (`OscillatorSlot::renderModulated` 11.5%, `MinBlepOscillator::nextSample` 7.4%, the residuals) | 20.4% |
| The voice's control: modulation, envelopes, LFOs, the mixer's gains | 3.6% |
| The master effects and their oversamplers | 3.5% |
| libm (`sinf`, `exp2f`, `ldexp`, `tanf`, through dynamic-library stubs) | 2.1% |

`modulation` at 2× (10,515 stacks): **the Newton solve alone is 83.0%**, the filter's other functions 3.2%, the oscillators 5.4%, and the routes' own work (`valueAt`, `sumFolded`, `modulationBound`, `boundOf`) about 2.4%.

The 8 unison voices in four slots, 512 oscillators in all, take a fifth of the time. The filters, 64 channels of them (16 voices × 2 parts × stereo), take more than two thirds.

### 4. The ablation

`everything` with one part removed, µs a block (median of three), and what the removal saves:

| Variant | 1× | saves | 2× | saves |
|---|---:|---:|---:|---:|
| as it is | 9,049 | | 14,464 | |
| every effect off | 8,695 | 4% | 13,903 | 4% |
| no routes | 5,774 | 36% | 10,549 | 27% |
| no automation | 8,927 | 1% | 13,686 | 5% |
| **filters bypassed** | **2,269** | **75%** | **4,375** | **70%** |
| Warm Drive off (the cubic saturator) | 7,212 | 20% | 11,130 | 23% |
| slots 12 dB quieter (into the filters) | 6,834 | 24% | 12,731 | 12% |
| 1 unison voice a slot | 5,352 | 41% | 9,564 | 34% |
| stereo spread 0 | 8,689 | 4% | 14,425 | 0% |
| sines | 7,531 | 17% | 14,544 | −1% |

`modulation` the same way, from a second set of three runs (which also timed `everything` again, within 3.3% of the table above):

| Variant | 1× | saves | 2× | saves |
|---|---:|---:|---:|---:|
| as it is | 4,833 | | 8,304 | |
| every effect off (none is on) | 4,691 | 3% | 8,376 | −1% |
| **no routes** | **2,023** | **58%** | **3,761** | **55%** |
| no automation | 4,417 | 9% | 7,808 | 6% |
| **filters bypassed** | **593** | **88%** | **1,163** | **86%** |
| Warm Drive off (the cubic saturator) | 3,285 | 32% | 5,706 | 31% |
| slots 12 dB quieter (into the filters) | 4,248 | 12% | 7,640 | 8% |
| 1 unison voice a slot | 4,755 | 2% | 8,472 | −2% |
| stereo spread 0 | 4,691 | 3% | 8,265 | 0% |
| sines | 4,232 | 12% | 7,973 | 4% |

The effects row moves by 3% with no effect on: that is this table's noise.


- **The filters are 70–75% of the costliest patch and 86–88% of `modulation`**, as the profiles say.
- **Moving the filter is what costs.** In `modulation`, the filters cost about 4,240 µs a block at 1× with the routes and about 1,430 without them: sweeping cutoff and resonance triples the filter's work. The host's automation, which moves the cutoff too, adds 6–9% more. One unison voice a slot saves nothing there, because the patch has only two voices a slot to begin with and the filters' count doesn't change.
- **The filter's cost depends on its input.** Fewer unison voices save 41% at 1×, twice the oscillators' share: a thinner, quieter input saves filter time too. The same input 12 dB quieter saves 24%. The routes, which sweep the cutoff and the resonance, cost 36%, almost all of it in the filter (the profile of `modulation`). Newton takes more iterations where the saturators are driven harder and where the state moves further in a sample.
- **Spread 0 saves nothing here**, because the routes pan the voices (LFO 1 to Pan AB), and a panned voice can't take the mono path (M1.4 task 5). Without that route the mono path would halve the filters' work for a centred patch.
- **The effects are 4%.** Every effect at 2× costs 4.3% of a core (task 5's figure).
- **Sines save 17% at 1× and nothing at 2×.** At 1× the oscillators have no corners to correct; at 2× the saving is gone. The ablation can't say why; the profile of that variant would.

### 5. The run itself

The benchmark (`[engine-patches]`, 70 timings) takes about 3.3 minutes a run on this machine, three quarters of it in the 8× and 16× rows; the ablation (`[engine-profile]`, 40 timings) about 1.2 minutes.

## Recommendations

Settled by the measurements or by earlier decisions:

1. **The six patches are the representative set**, defined in code in `tests/render/` beside the golden renders' cases and built with the same patch builder, until M1.10's format (D7). Every patch and sound is our own.
2. **The measure:** µs a stereo block of 512 at 48 kHz, % of a core, and per voice as (cost with N notes − cost with none) / N; a steady state after 2 s; three runs of 100 samples, each row's median, the machine, compiler and commit recorded ([benchmarking.md](benchmarking.md)).
3. **The baselines play the tests' init patch**, one saw on A1, so they continue the history. M1.10 defines the real init patch; when it does, `init` gets a new row, not a changed one.

For the project owner to choose:

4. **Which numbers become the baselines: every patch at 1× and at 2×, with keys held and with none, and the per-voice figures; the 2× rows are the headline**, because 2× is what a user hears in real time. The other factors are recorded once, in this page and in [baselines.md](baselines.md), and not tracked: they are for rendering, and each doubling costs a steady 1.6–1.9 times. A run of 1× and 2× takes under a minute, where every factor takes 3.3. The alternatives: track every factor (slower runs, nothing learned that 1× and 2× don't show), or 2× alone (loses the comparison with every earlier baseline, all at 1×).
5. **Phase 3's targets, on this machine at 2×: every voice row three times cheaper, and nothing slower.** That is:
   - `everything`, the ceiling, from 135.7% to **under 45% of a core**, so 16 notes of Sylenth1's largest patch, with every effect, fit in half a core;
   - `pad` from 95.9% to **under 32%**; a pad voice from 638 to **under 213 µs**;
   - `modulation` from 77.0% to **under 26%**;
   - `init`, `arp-bass` and `effects` no slower than today, and the effects (4.3% with all seven) no slower.

   A factor of 3 is what the profile makes plausible: the filters are 70% and the oscillators 20%, and both are four channels or more of the same arithmetic (two parts × stereo per voice; 8 unison voices per slot), which NEON and SSE do four at a time. The alternatives: a target per component (the filter alone, the oscillators alone), which the microbenchmarks already measure; or "as fast as Sylenth1", which needs EN21's measurement of the demo first.
6. **Phase 3's first item: the ladder filter's Newton solve**, not the unison oscillators that Phase 3 lists first today. It is 67% of `everything` and 83% of `modulation`. In order:
   1. Count Newton's iterations per sample on each patch (`LadderSolveStats` already reports them), to see how much of the cost is iterations and how much is each iteration.
   2. SIMD across a voice's four filter channels (two parts × stereo), or across voices, with the scalar code kept as the fallback and the reference.
   3. Fewer iterations: a better first guess where the input moves fast, which this page's level and modulation ablations say is where the iterations go.
   4. Then the unison oscillators (20%), across the unison voices, as Phase 3 already plans.
   
   The alternative is Phase 3's current order. It would work on a fifth of the time first.
7. **The benchmarks stay in `tests/render/`, and `tools/bench.sh` runs them too.** They need the render tool's patch builder, which lives there. Stage 2 makes `bench.sh` build and run both test executables and print one table, makes `[engine-patches]` time only the baselines' rows (option 4), and keeps the other factors and the ablation as `[engine-profile]` for a profile. The alternative is moving the patch builder into `tests/support/`, so the benchmarks could sit in `anoesis_dsp_tests` with the others.

## The decision

The project owner chose every recommendation on 2026-12-05 (Decisions log):
- **The baselines (option 4): every patch at 1× and at 2×, with keys held and with none, and the per-voice figures; the 2× rows are the headline.** 4×, 8× and 16× are recorded once, here and in [baselines.md](baselines.md), and not tracked.
- **Phase 3's targets (option 5), on this machine at 2×: every voice row three times cheaper, and nothing slower.** `everything` under 45% of a core, `pad` under 32% (a pad voice under 213 µs), `modulation` under 26%; `init`, `arp-bass`, `effects` and the effects no slower.
- **Phase 3's first item (option 6): the ladder filter's Newton solve**, in the order above (count the iterations, SIMD across a voice's four filter channels, fewer iterations), then the unison oscillators.
- **Where the benchmarks live (option 7): in `tests/render/`, run by `tools/bench.sh`.**

Options 1–3 follow from the measurements and earlier decisions.

## As built

Stage 2 (2026-12-05) built the decision test-first. Nothing changed in `libs/dsp`: the decision is about what is measured and where.

### The rows

[bench_patches.hpp](../../tests/render/bench_patches.hpp) names the rows, so the benchmark and its test share one list:
- `baselineRows(patches)`: the tracked baselines. Every patch at 1× and 2×, with no keys held and all of them, and `init` and `pad` with one key too (the first voice, against the average of 16). 28 rows; 32 since M1.10 task 5 added `init-patch`.
- `otherFactorRows(patches)`: the same rows at 4×, 8× and 16×, for a profile. 42 rows; 48 with `init-patch`.
- `benchName(patch, factor, notes, block)`: the table's row, `init, 16 keys, 2x x512`.

[The benchmark](../../tests/render/bench_patches_benchmark.cpp) has three hidden cases:

| Spec | What it times | Rows |
|---|---|---:|
| `[engine-patches]` | `baselineRows`: the tracked baselines, about a minute a run | 32 |
| `[engine-profile]` | `otherFactorRows`, and the ablation of `everything` and `modulation` at 1× and 2× | 48 + 40 |

### Running them

[tools/bench.sh](../../tools/bench.sh) builds both test executables in `relwithdebinfo`, runs the spec in each (`--allow-running-no-tests`, since a spec may match benchmarks in only one), and prints one table: `anoesis_dsp_tests`' rows (the parts) first, then `anoesis_render_tests`' (whole patches). [bench_table.py](../../tools/bench_table.py) takes any number of Catch2 XML files.

```sh
tools/bench.sh "[engine-patches]"   # the tracked baselines: three runs, each row's median
tools/bench.sh "[engine-profile]"   # the other factors and the ablation, for a profile
tools/bench.sh                      # every benchmark in both executables
```

### The tests

- [bench_patches_test.cpp](../../tests/render/bench_patches_test.cpp), "The tracked baselines: every patch at 1x and 2x, with no keys and all of them": each set has every patch at each of its factors, with no keys and all, one key for `init` and `pad` only, and no other factor; every name is unique and ends in ` x512`. Written first; against an inert stub (both sets empty, every name empty) 74 of its 95 assertions failed.
- A CTest check, `anoesis_render_tests:benchmarks exist and are hidden from the default run`, as `anoesis_dsp_tests` has ([benchmarking.md](benchmarking.md)). It fails if the executable has no `[!benchmark]` case. It can't see a `BENCHMARK` in a case that lacks the tag (that case isn't a benchmark to Catch2's listing): removing the tag from the profile's two cases left the check passing.

### The baselines as built

`tools/bench.sh "[engine-patches]"`, three runs, each row's median; the same machine and build as stage 1 ([baselines.md](baselines.md) has each run). These are the rows Phase 3 starts from.

| Patch | 1×, keys held | 2×, keys held | 2×, none held | 2×, per voice |
|---|---:|---:|---:|---:|
| `init` | 1,057 (9.9%) | **1,966 (18.4%)** | 16 | 122 µs |
| `pad` | 5,543 (52.0%) | **10,084 (94.5%)** | 16 | 629 µs |
| `arp-bass` | 80 (0.8%) | **156 (1.5%)** | 16 | 46 µs |
| `effects` | 511 (4.8%) | **997 (9.3%)** | 469 | 132 µs |
| `modulation` | 4,643 (43.5%) | **8,284 (77.7%)** | 18 | 517 µs |
| `everything` | 8,875 (83.2%) | **14,569 (136.6%)** | 478 | 881 µs |
| `init-patch` (M1.10 task 5, 2026-12-12) | 215 (2.0%) | **420 (3.9%)** | 17 | 134 µs (3 notes sound) |

µs a stereo block of 512 at 48 kHz; per voice is (keys held − none) / keys; for `init-patch`, divided by the 3 notes Polyphony lets sound. **`init-patch`**, the init patch as decided ([init-patch.md](../interop/init-patch.md#as-built)), was added by M1.10 task 5 as a new row, `init` unchanged; its run is in [baselines.md](baselines.md), with the other rows measured again within 6% of these. Every row is within 3% of stage 1's, so stage 2 moved nothing: the split only chose which rows run. One run's `init` at 2× read 2,503 µs, against 1,961 and 1,966 in the others; the median is why there are three.

Phase 3's targets against these (the decision): `everything` under 45% of a core, `pad` under 32% (a pad voice under 213 µs), `modulation` under 26%, and the rest no slower.

### After Phase 3's first item (2026-12-25)

The ladder filter's solve in SIMD lanes ([filter-simd.md](filter-simd.md#what-it-measured)), measured against the commit before it, alternating, the fastest of three runs each (the machine was unsteady that day, so not against the table above). 2×, keys held:

| Patch | Before | After | Against the target |
|---|---:|---:|---|
| `pad` | 10,340 (96.9%) | **4,637 (43.5%)**, a voice 289 µs | 32% (213 µs a voice): the oscillators next |
| `modulation` | 8,475 (79.5%) | **3,434 (32.2%)** | 26% |
| `everything` | 15,028 (140.9%) | **8,044 (75.4%)** | 45% |
| `init`, `effects`, `arp-bass`, `init-patch` | | no slower: one mono filter keeps the scalar solve (+0.3% in a standalone test, within its spread) | no slower |

## What this pushes on

- **M1.10:** the engine as constructed plays four slots at one voice, both parts heard; the init patch must set every slot it doesn't want. *Done (M1.10 task 5, [init-patch.md](../interop/init-patch.md#as-built)): the table's defaults are sent at construction, and `init-patch` is the new row.*
- **M1.12:** with the real-time default at 2×, a 16-note pad with 8 unison voices in every slot takes a whole core on this machine until Phase 3. The plugin may want to show the CPU it uses, as Sylenth1's Voices readout shows the voices.
- **Phase 3:** the targets (option 5), the first item (option 6), and Sylenth1's own numbers (EN21) when the demo is measured.

## References

- PLAN.md, M1.8 task 7; Phase 3.
- [benchmarking.md](benchmarking.md): the harness and its pitfalls. [baselines.md](baselines.md): the numbers, dated.
- [filter-stability.md](../dsp/filter-stability.md): the ladder's Newton solve and its fallback. [engine-oversampling.md](../dsp/engine-oversampling.md): the factors.
- The developer's and users' posts, linked above.
- Brendan Gregg, *Systems Performance* (2nd ed., 2020), ch. 6 (CPU profiling) and ch. 12 (benchmarking).
