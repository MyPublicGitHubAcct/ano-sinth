# The ladder filter's solve in SIMD lanes

Phase 3's first item, brought forward on 2026-12-24. This page covers:
- why the solve doesn't vectorise inside one channel, and how it does across channels;
- what a SIMD lane, a mask and a fused multiply-add are, and why a lane solve can still be bit for bit the scalar one;
- how many Newton iterations the filter really takes;
- the candidates, measured;
- the recommendations for the project owner.

**Status:** stage 1 (2026-12-24): the prototype, its tests, its report and its benchmark, all in `tests/`; no library code. The project owner chose every recommendation on 2026-12-24 ([the decision](#the-project-owners-decision-2026-12-24)). **Next:** stage 2 builds it in `libs/dsp`.

## Why now

The Logic Pro host check (M1.12 task 4, [host-checks.md](../plugin/host-checks.md#logic-pro)) stopped with "System Overload" and "Error while trying to synchronize Audio and MIDI" on the factory Pad patch at a 128-sample buffer. Logic's CPU meter showed little load. A spindump of the run showed why:
- **Logic 12.4 runs Brutalis out of process**, in Apple's `AUHostingServiceXPC_arrow`. Logic's meter counts only Logic's own threads, so it never showed Brutalis's load.
- **The thread that rendered Brutalis was busy 66% of the time**, with 82% of that in the ladder filter's Newton solve. It never waited on a lock.

A 128-sample buffer leaves 2.9 ms a render, and each render also crosses between processes, so Pad's louder passages missed the deadline. The cost was known: [engine-baselines.md](engine-baselines.md) puts a 16-note Pad at a whole core at 2× and the Newton solve at two thirds of the costliest patches. The project owner chose to bring Phase 3's first item forward, before the rest of M1.12 (Decisions log, 2026-12-24).

## Theory

### Why one channel doesn't vectorise

The filter solves, for each sample, four saturating one-pole stages in a loop ([filter-theory.md](../dsp/filter-theory.md)). Newton's method ([LadderSolver](../../libs/dsp/include/anoesis/dsp/filters/ladder_solver.hpp)) does it by stepping all four stage outputs at once. But each step walks the chain: stage *i*'s correction needs stage *i − 1*'s. The work in one channel's sample is a sequence, so there is nothing for four lanes to do side by side.

Across channels there is. A voice has two filters (parts A and B), each stereo: four channels, each running exactly the same arithmetic on its own numbers. That is the shape SIMD (single instruction, multiple data) is built for.

### Lanes

A SIMD register holds several floats, its *lanes*. One instruction does the same operation on every lane. AArch64's NEON and x86-64's SSE2 both have 128-bit registers of four floats, and both are in every target's baseline: every Apple silicon Mac has NEON, and every x86-64 CPU has SSE2. So four channels' Newton steps cost about what one channel's does, as long as all four take the same path.

They don't always. Newton stops when its last step is under 10⁻⁵, and four channels converge after different numbers of steps. A lane solve has two choices:
- **masked:** a lane that has converged keeps its answer while the others step on. A *mask* is a register of all-ones or all-zeros lanes, and a *select* takes each lane from one of two registers by the mask. Each lane then does exactly the steps its scalar solve does.
- **unmasked:** every lane steps until all have converged. A converged lane takes extra steps, which move it by less than the tolerance but change its rounding.

Either way the four lanes take as many steps as the slowest. Table 2 measures that cost.

The rare lane whose Newton doesn't converge in 8 steps (near Nyquist, at high drive and resonance) takes the scalar nested solve, alone, as today ([filter-stability.md](../dsp/filter-stability.md)).

### Exactness: where the compiler fuses

IEEE 754 makes each `+`, `−`, `×`, `÷` exact: the true result, rounded once. So a lane that does the same operations in the same order as the scalar code gets the same bits. One thing breaks that ([golden-renders.md](../dsp/golden-renders.md)): Clang fuses `a * b + c` into one fused multiply-add (FMA), rounded once, within an expression (`-ffp-contract=on`). When both sides of a `+` are products, it fuses the left one. GCC in ISO mode and MSVC don't fuse, and x86-64's baseline has no FMA instruction.

So the lane code writes each place the scalar code can fuse as a call:
- `mulAdd(a, b, c)` for `a * b + c`;
- `negMulAdd(a, b, c)` for `c - a * b`.

The native backend fuses there exactly when the scalar build does:
- NEON's `vfmaq_f32` under Clang;
- a separate multiply and add under GCC, MSVC and SSE2.

The portable backend writes the same expression the scalar code writes, so its compiler fuses it the same way. The rest is one rounding per operation in the scalar code's order. The test "the masked lane solve is LadderSolver's to the bit" checks it over 80,000 lanes for each backend and saturator. Deliberately unfusing one subtraction fails 47 of the prototype tests' 85 assertions.

This matters beyond the tests. The golden renders are hashed bit for bit on macOS ([golden-renders.md](../dsp/golden-renders.md#the-decision)). A lane solve that is the scalar one to the bit changes no hash, so every golden render, regression test and preset fingerprint stays as it is.

## The prototype

[ladder_lanes_candidates.hpp](../../tests/dsp/filters/ladder_lanes_candidates.hpp), test-only. Its pieces:

- **Two lane types, one interface.**
  - `native::Floats` wraps NEON on AArch64 and SSE2 on x86-64, and falls back to the portable type elsewhere, such as a Cortex-M.
  - `portable::Floats` is a `std::array<float, 4>` with a loop per operation, which the compiler may vectorise itself.
  - Each has a `Mask`, `select`, `any`, `mulAdd`, `negMulAdd`, `abs`, `copySign`, compares, and the truncation and exponent-bit construction `fastTanh` needs.
- **`fastTanh` over lanes**, operation for operation with [fast_math.hpp](../../libs/dsp/include/anoesis/dsp/math/fast_math.hpp), and both saturators' value, slope and secant.
- **`newtonLanes()`**: LadderSolver's Newton half over four lanes. That covers the linearised first guess, up to 8 masked (or unmasked) steps and the converged lanes' state update. **`solveLanes()`** adds the scalar nested solve for each lane that didn't converge.
- **`LadderPair`**: a voice's two filters solved together.
  - It restates `LadderFilter`'s controls (the 10 ms ramps, the 32-sample grid, the tap crossfade) operation for operation, as [ladder_reference.hpp](../../tests/dsp/filters/ladder_reference.hpp) restates the solver.
  - It walks both filters' grids together: each run ends at whichever grid point comes first, so each filter keeps its own grid even after a bypass or a skip moved it.
  - It puts A L, A R, B L and B R in the four lanes, and mixes the taps in lanes.
  - A filter that is bypassed, skipped or not called leaves its lanes at rest, so they converge at once and cost no step.

The candidates, one axis each:

| Axis | Candidates (expected first) |
|---|---|
| Layout | **voice**: a voice's two filters × two channels in four lanes · **stereo**: one filter's two channels in two lanes of four · **scalar**: one channel at a time (`LadderFilter` today) |
| Backend | **native** (NEON, SSE2) · **portable** (the compiler's auto-vectorisation) |
| Convergence | **masked** · **unmasked** |
| Lanes needed | **2** (a lone channel takes the scalar solve) · **1** |
| First guess | **linearised** (today) · the previous sample's solution · extrapolated, 2 y[n−1] − y[n−2] |

Across voices (four voices' same filter and channel in one register) isn't prototyped. It needs the voice allocator to render every voice's filter input before any filter runs, which is a larger change; its kernel is the same, so table 4 estimates it.

The workloads are shaped on the engine's patches ([bench_patches.cpp](../../tests/render/bench_patches.cpp)) through the Filter Control law ([filter-control.md](../dsp/filter-control.md)): eight unison saws on C3 at 96 kHz (48 kHz at the 2× real-time default) into the pad's two filters, a swept cutoff of the kind the modulation patch makes, the arp bass, and the filter benchmark's heavy setting.

## Measurements

Apple M1 Ultra (virtualised), Apple Clang 21, RelWithDebInfo, commit c44c833 plus this stage. Tables 1–3 come from `build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[ladder-lanes-report]"` ([ladder_lanes_report.cpp](../../tests/dsp/filters/ladder_lanes_report.cpp)), table 4 from `tools/bench.sh "[ladder-lanes]"` ([ladder_lanes_benchmark.cpp](../../tests/dsp/benchmarks/ladder_lanes_benchmark.cpp)).

### 1. Newton's iterations per sample

One channel, Warm on, 2 s. Each cell gives the mean iterations per sample, then in brackets the largest and the number of samples that fell back to the nested solve.

| Workload | Linearised (today) | Previous solution | Extrapolated |
|---|---|---|---|
| pad, filter A: LP24 9.35 kHz, k 1.8 | **1.17** (3, 0) | 2.13 (3, 0) | 1.74 (3, 0) |
| pad, filter B: LP24 13.2 kHz, k 1.2 | **1.16** (3, 0) | 2.10 (3, 0) | 1.49 (3, 0) |
| swept 200 Hz to 8 kHz at 4 Hz, k 3 | **1.18** (3, 0) | 2.08 (3, 0) | 2.00 (3, 0) |
| arp bass: 300 Hz to 3 kHz at 8 Hz, k 2.4, drive 2 | **1.46** (3, 0) | 2.10 (3, 0) | 1.99 (3, 0) |
| heavy: 1 kHz, k 6, drive 16 | **2.00** (3, 0) | 2.65 (3, 0) | 2.01 (3, 0) |

- **Today's first guess is already at the floor.** Newton always takes at least one step, because its test for convergence is a step under the tolerance. On the patches' workloads it takes 1.16 to 1.46 on average, and never falls back.
- **Both alternatives take more**: the previous solution lags a moving input by a sample, and extrapolating overshoots it. The plan's third step, "fewer iterations: a better first guess", has nothing to gain here.
- **So the cost is the work per step, not the number of steps.** A sample costs a first guess (five secants, each a `tanh` and a division), about 1.2 steps (five `tanh`, four divisions) and the finish (one `tanh`). The lanes divide all of it by four.

### 2. The lanes' spread

Four lanes, masked, native, 2 s. "A lane's iterations" is each lane's own mean; "steps taken" is the largest of the four each sample, which is what the lane solve pays.

| Lanes | A lane's iterations | Steps taken | Ratio | Fell back |
|---|---|---|---|---|
| the pad: A L, A R (9.35 kHz), B L, B R (13.2 kHz) | 1.17 | 1.50 | 1.28 | 0 |
| a sweep on A, the arp bass on B | 1.32 | 1.78 | 1.35 | 0 |
| heavy on both | 2.00 | 2.02 | 1.01 | 0 |

- **The slowest lane costs a quarter to a third more steps** than a lane alone would take. The first guess and the finish, which don't depend on the steps, are about half a sample's work, so the loss on the whole solve is smaller still. Table 4 includes it.

### 3. Exactness against two `LadderFilter`s

The pad's two stereo filters, each cutoff modulated every 32 samples (±3 octaves), 0.5 s at 96 kHz:

| Candidate | Samples that differ | Largest difference |
|---|---|---|
| voice, native, masked | **0** of 192,000 | 0 |
| voice, portable, masked | **0** of 192,000 | 0 |
| stereo, native, masked | **0** of 192,000 | 0 |
| voice, native, unmasked | 105,405 of 192,000 | 1.5 × 10⁻⁷ |
| scalar | **0** of 192,000 | 0 |

- **Every masked candidate is the scalar filter to the bit.** The unmasked one is within 1.5 × 10⁻⁷, but it isn't the same, so it would change every golden hash.

### 4. CPU

µs for a host block of 512 at the 2× real-time default: 1,024 samples at 96 kHz, which last 10,667 µs, on the pad's four channels, Warm on unless noted. The median of Catch2's 100 samples. The share of a core is of those 10,667 µs (`bench.sh`'s own column counts 1,024 samples at 48 kHz, so it reads half).

| Case | Today | Candidate | Speed-up |
|---|---:|---:|---:|
| A voice's 2 stereo filters: **voice, native, masked** | 380.5 | **127.5** | **2.98×** |
| … voice, native, unmasked | 380.5 | 125.5 | 3.03× |
| … voice, portable, masked | 380.5 | 255.3 | 1.49× |
| … stereo, native, masked | 380.5 | 227.0 | 1.68× |
| … scalar (the prototype's own, a check on its overhead) | 380.5 | 388.2 | 0.98× |
| Warm off: voice, native, masked | 252.9 | 83.8 | 3.02× |
| Warm off: voice, portable, masked | 252.9 | 132.2 | 1.91× |
| Warm off: stereo, native, masked | 252.9 | 145.7 | 1.74× |
| A mono voice's 2 filters (2 lanes filled) | 188.2 | 114.5 | 1.64× |
| One mono filter, lanes anyway (minLanes 1) | 99.6 | 111.0 | 0.90× |
| One mono filter, the scalar solve (minLanes 2) | 99.6 | 101.3 | 0.98× |
| **16 voices × 2 stereo filters** (the engine's pad) | 6,187.8 (58.0% of a core) | **2,052.9 (19.2%)** | **3.01×** |

- **The voice layout makes a stereo voice's filters three times cheaper**, Warm on or off. Masking costs 1.5% against unmasked, which buys exactness.
- **The portable backend gets half of it.** Clang vectorises the loops but keeps every lane's `select` and the conversions as separate work. It is the fallback, not the path for desktop targets.
- **Two lanes give 1.6–1.7×**: the stereo layout, and a mono voice in the voice layout.
- **One lane is slower in lanes** (0.90×): the four-lane solve costs more than one scalar channel. With a minimum of two lanes, a lone channel takes the scalar solve and costs what it did (within 2%).
- **Across voices** would run the same kernel full whenever four voices share a filter. It would also make a one-filter or mono patch three times cheaper, which the voice layout can't: `init-patch`'s single mono filter, and `arp-bass`. Those patches are cheap already (`init-patch` 3.9% of a core at 2×, `arp-bass` 1.5%), and the change to the allocator is large, so it is a later item to measure, not this one.
- **The engine, projected.** The pad at 2× is 10,084 µs a block (94.5% of a core, [engine-baselines.md](engine-baselines.md#the-baselines-as-built)). Its filters are 6,188 µs of that in this benchmark, or 70–75% (7,060–7,560 µs) by the profile. Three times cheaper leaves the pad at **about 45–56% of a core**. Phase 3's target for the pad is under 32%, so the unison oscillators, the next item, are still needed. Stage 2 measures the real figure with `[engine-patches]`.
- **In Logic**, the spindump's render thread was busy 66% of the time with 82% of it in the solve. Three times cheaper puts it near 30%, under a 128-sample buffer's deadline with room for the trip between processes.

SSE2 can't be timed on this machine (there is no Rosetta in the virtual machine). The SSE2 path compiles cleanly for x86-64 with the project's warning flags, and Linux and Windows run its exactness tests at each Version CI. SSE2 has the same four-wide division and no FMA, so the ratio should be similar. Stage 2's baselines record it at the next Version CI.

## The tests

[ladder_lanes_candidates_test.cpp](../../tests/dsp/filters/ladder_lanes_candidates_test.cpp), tag `[ladder-lanes]`, 7 cases, 85 assertions:

- **The masked lane solve is LadderSolver's to the bit, fallback included:** 20,000 random cases of four lanes for each backend and saturator, a quarter of them heavy enough to reach the nested solve (more than 100 lanes do). Each lane's solution, state and iteration count is compared with `LadderSolver::solve()`.
- **`fastTanh` over lanes is `dsp::fastTanh` to the bit**, 200,000 values from ±10⁻⁵ to ±12, signed zeros and the saturation point included.
- **The voice pair is two `LadderFilter`s to the bit, every layout and block size.** Seven events cover:
  - a cutoff and a resonance ramp, the cutoff and resonance modulations, a response change;
  - a stress section near Nyquist at k 30 and drive 60, where Newton falls back (checked);
  - filter B bypassed and back, which restarts its grid off A's, then a modulation read at B's own grid points;
  - Warm off; a NaN and an infinite input sample.

  It runs at 44.1 and 96 kHz, stereo and mono, in blocks of 4,096, 37 and 1, for the voice (native and portable, minLanes 2 and 1), stereo and scalar layouts.
- **Unmasked convergence moves a converged lane by less than Newton's tolerance:** within 10⁻⁵ outside the chaotic stress section, and not the same bits.
- **`skip()` is `LadderFilter::skip()`**: B skipped for 45 samples at a time, off A's grid, then a modulation read at B's grid points.
- **`reset()` starts the pair over**, as a fresh one.
- **Nothing allocates** while processing, changing controls, falling back or skipping.

Four deliberate breaks, each in the prototype, each run alone:

| Break | Caught |
|---|---|
| One fused subtraction unfused (the residual) | 47 of 85 assertions failed |
| No mask: converged lanes step on | 47 failed |
| Newton's last iterate kept where it didn't converge (no nested solve) | 46 failed |
| Each run ended at filter A's grid point only | 40 failed |

The last was missed at first. The scenario changed no grid-dependent control on B while its grid was off A's, so a run that crossed B's grid point gave the same numbers. The test now changes B's cutoff and resonance modulations after the restart, and the skip test changes B's cutoff modulation.

## Recommendations

For the project owner to choose:

1. **The voice layout: a voice's two filters × two channels in one four-lane solve.** It is 3.0× on a stereo voice with both filters (the pad, `everything`, `modulation`) and 1.6× on a mono voice with both. The voice builds both filters' inputs first, solves them together, then mixes both outputs; it does the same arithmetic, so its output is unchanged to the bit. *The alternatives:*
   - the stereo layout, inside `LadderFilter` alone. It's smaller to build but gets 1.7× at best.
   - across voices, 3× on every patch with four or more voices on a filter. It means rebuilding the allocator's render order, so it should be measured after the oscillators, if the one-filter patches matter then.
2. **The native backend (NEON on AArch64, SSE2 on x86-64), with the portable one as the fallback** for every other target (a Cortex-M for STM32, until it gets its own) and as the tests' second witness. *The alternative:* portable only, which needs no intrinsics but gives 1.5–1.9×.
3. **Masked convergence**, so the lanes are the scalar solve to the bit, and no golden render, hash or fingerprint changes. *The alternative:* unmasked, 1.5% faster, and every hash re-recorded.
4. **A minimum of two lanes**: a lone channel (one filter, mono) keeps the scalar solve, which is 10% faster there. *The alternative:* always the lanes.
5. **Keep today's linearised first guess, and drop the plan's third step ("fewer iterations").** The solve already takes 1.16–2.0 iterations a sample, and both alternatives take more. *The alternative:* keep the step open for a guess not yet thought of.
6. **Where it goes in `libs/dsp`:**
   - **`core/simd.hpp`**: a small lane layer (`anoesis::dsp::simd::Floats` and `Mask`; NEON, SSE2 and portable backends; `mulAdd` fusing exactly when the scalar build does), the "abstraction with a scalar fallback" CLAUDE.md asks for. The oscillators will use it next.
   - **`LadderSolver::solveLanes()`** in `ladder_solver.hpp`, beside `solve()`.
   - **`LadderFilter` keeps its API.** It gains what a joint solve needs: its run's per-sample controls and its states.
   - **A free `processFilters(LadderFilter&, const AudioBlock*, LadderFilter&, const AudioBlock*)`** walks both grids and solves the lanes, as `LadderPair` does.
   - **The voice calls it** once both filters' inputs are built.

   The prototype's bit-for-bit test becomes the library's, against two filters processed alone. *The alternative:* a new `LadderFilterPair` class that replaces the voice's two filters. That would put both filters' controls in one class and change every call site in the voice.

## The project owner's decision (2026-12-24)

The project owner chose every recommendation (Decisions log):
- **The voice layout (1):** a voice's two filters × two channels in one four-lane solve. Across voices is measured later, after the oscillators.
- **The native backend with the portable fallback (2):** NEON on AArch64, SSE2 on x86-64, the portable backend everywhere else and as the tests' second witness.
- **Masked convergence (3):** the lanes are LadderSolver to the bit; no golden render, hash or fingerprint changes.
- **Two lanes at least (4):** a lone channel keeps the scalar solve.
- **Today's first guess kept, step 3 dropped (5).**
- **The placement (6):** `core/simd.hpp`, `LadderSolver::solveLanes()`, `LadderFilter`'s API kept, and a free `processFilters()` that the voice calls once both filters' inputs are built.

## What stage 2 needs

- **`core/simd.hpp`**, test first: each backend's operations against scalar arithmetic, `mulAdd` fused exactly when the scalar build fuses, the portable backend compiled and tested on every target beside the native one.
- **`LadderSolver::solveLanes()`**, test first: every lane LadderSolver's `solve()` to the bit, the fallback lane included, on both saturators and both backends.
- **`processFilters()` and what `LadderFilter` exposes for it**, test first: two filters processed together equal to the bit two processed alone, every case of the prototype's test.
- **The voice calling it**, every golden hash unchanged, and the engine patches' baselines re-measured.
- **Each check made to fail first** by a deliberate break, the four of stage 1 included.
- **Docs:** this page as built; [engine-baselines.md](engine-baselines.md) and [baselines.md](baselines.md); the component how-to's pitfall of a break not caught until the test was strengthened; [filters.md](../dsp/filters.md) and [voice-architecture.md](../dsp/voice-architecture.md) where they describe the solve and the voice's calls.
- **The prototype** retired from `tests/` once the library's tests cover it, or kept as the report's and benchmark's candidates.

## What this pushes on

- **Phase 3:** its first item's third step is dropped if recommendation 5 is chosen. The unison oscillators come next and can use `core/simd.hpp`. Across voices is a later item to measure (recommendation 1).
- **M1.12 task 4:** the Logic Pro checks are run again on stage 2's build, and the CPU of the Pad patch at 128 samples recorded.
- **STM32 (Phase 3):** the portable backend is the Cortex-M path until it gets its own (Helium on an M55). The masked solve is the same to the bit on any backend, so a Cortex-M build renders what the desktop does wherever its compiler fuses the same way.
- **Rack (R0):** MinGW-w64 GCC takes the SSE2 path. GCC doesn't fuse in ISO mode, and neither does the SSE2 backend.

## References

- Intel, [Intrinsics Guide](https://www.intel.com/content/www/us/en/docs/intrinsics-guide/index.html): SSE2's `_mm_cmplt_ps`, `_mm_movemask_ps`, `_mm_cvttps_epi32`.
- Arm, [Neon Intrinsics Reference](https://developer.arm.com/architectures/instruction-sets/intrinsics/): `vfmaq_f32`, `vbslq_f32`, `vmaxvq_u32`, `vcvtq_s32_f32`.
- Clang, [`-ffp-contract`](https://clang.llvm.org/docs/UsersManual.html#cmdoption-ffp-contract): contraction within an expression, the default.
- W. H. Press et al., *Numerical Recipes*, 2nd ed., §9.4 and §9.6: Newton–Raphson and its quadratic convergence (why an extra step on a converged lane moves it by about the square of its last step).
- D. Goldberg, "What Every Computer Scientist Should Know About Floating-Point Arithmetic," *ACM Computing Surveys* 23(1), 1991: correctly rounded operations, and why the same operations in the same order give the same bits.
