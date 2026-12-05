# Golden renders and floating-point reproducibility

M1.8 task 6. A render tool that plays reference patches through the engine and writes audio, and golden files that make CTest notice when a render changes. This page covers:
- what a golden render is for, and why float audio is hard to reproduce bit for bit on another compiler or C library;
- the prototype tool and its reference patches;
- what changes the bits on this machine, and what would on Linux and Windows;
- how each way of keeping and comparing a golden render copes, what it costs, and the recommendations.

**Status:** done (2026-12-05). Stage 1 was decided by the project owner ([the decision](#the-decision)), and stage 2 built it ([as built](#as-built)).

Read [measuring-dsp.md](measuring-dsp.md#golden-files) (the golden files the tests already have) and [engine.md](engine.md) first.

## Theory

### What a golden render is for

A golden render is a reference output kept in the repository. A test renders the same patch and script again and compares. It catches any change in what the engine does, including ones no specific test asserts. The cost is that every intended change must be re-recorded and reviewed.

For it to work, a render must be **deterministic**: the same input gives the same output on every run. The engine already guarantees this on one build: one seed, no threads, and the output doesn't depend on the host's blocks (M1.8's first invariant).

### Why another build can give other bits

IEEE 754 makes `+`, `−`, `×`, `÷` and `sqrt` exact: each result is the true one, rounded once. Any two machines that do the same operations in the same order on the same types get the same bits. Three things break that.

1. **Contraction.** A compiler may compute `a * b + c` as one fused multiply-add (FMA), rounded once instead of twice. Each compiler has its own default:
   - Clang, Apple's included: `-ffp-contract=on`, which fuses within one expression. Apple Silicon has an FMA instruction, so it does.
   - GCC: `-ffp-contract=fast` (across statements too) in its GNU modes, `off` in the ISO modes. We build ISO C++23 (`CMAKE_CXX_EXTENSIONS OFF`), so GCC doesn't fuse.
   - MSVC: `/fp:precise` makes no contractions since Visual Studio 2022 unless `/fp:contract` is given.
   - x86-64's baseline (SSE2) has no FMA instruction at all. Our Linux and Windows builds, and the release's x86-64 slice, can't fuse.
2. **The math library.** `std::sin`, `std::exp2`, `std::tan`, `std::pow` and the rest are not required to be correctly rounded. Apple's libm, glibc and Microsoft's UCRT are separate implementations, each within about an ulp. They agree on most arguments and not on all.
3. **Constant folding.** A call on constant arguments may be computed by the compiler, with its own arithmetic. GCC folds with MPFR, correctly rounded, which can differ from the run-time library on the same machine.

A last-bit difference is −140 dB or so. It matters only if something amplifies it.

### What amplifies a last-bit difference

- **Chaos.** A Lorenz attractor separates nearby trajectories exponentially. [lfos.md](lfos.md) found an unfused build parting company from this one after 15 to 20 cycles. That is why the Lorenz LFO's code is written one product per statement, so Clang's default contraction can't change it.
- **Self-oscillation.** A filter at high resonance with little input rings up from whatever is there. A tone that starts from rounding noise takes its phase from that noise, so a different rounding gives a tone of another phase, or one that grows at a slightly different time.
- **Decisions.** A comparison on a computed value (a voice steal, an envelope stage ending) can go the other way.

Everything else carries a last-bit difference along at about the level it started.

## The prototype

The render tool is [`anoesis_render`](../../tests/render/main.cpp), in `tests/render/`. It uses only `libs/dsp` and the tests' support library (the WAV reader and writer, the FFT). It isn't shipped.

```sh
anoesis_render list                                  # the reference cases
anoesis_render render <case|all> <dir> [--block N] [--rate HZ] [--factor N]
anoesis_render compare <dirA> <dirB>                 # a table of every case's differences
```

- **A case** ([render_case.hpp](../../tests/render/render_case.hpp)) is a patch and a script. The patch is the engine's own parameters (`engine::Param`, in library units), set before `prepare()`. The script is MIDI messages, parameters and tempo changes at times in seconds, so a case renders at any rate. Patches are code until M1.10's preset format (D7). The drift depth is a global setting, not a parameter, so a case sets it directly.
- **A render** ([render.cpp](../../tests/render/render.cpp)) builds a `Synth` from the case's seed, sets the patch, and processes in host blocks of 512 by default.
- **Output:** a 32-bit float WAV per case, and the SHA-256 of its samples (hand-written in [sha256.cpp](../../tests/render/sha256.cpp), no dependency).
- **A fingerprint** ([fingerprint.cpp](../../tests/render/fingerprint.cpp)) is each channel's level in 8 bands (below 150 Hz, then octaves up to 9.6 kHz, then the rest), over windows of 2,048 samples, in dB, held at −120 dBFS or above. It is a few kilobytes of text, and a tolerance in dB can compare it across compilers.

### The reference cases

28 cases, 62.7 s of audio at 48 kHz in all ([cases.cpp](../../tests/render/cases.cpp)). Every patch and sound is our own.

| Group | Cases |
|---|---|
| The engine as constructed | `init` |
| Oscillators | `waveforms` (all 8, noise included), `unison`, `tuning` (octave, note, fine, master tune, the bend), `drift` |
| Filters | `filter-sweep` and `filter-sweep-44k` (a fast sweep of a self-oscillating LP24 at 48 and 44.1 kHz), `filter-responses` (all 6, bypass, the inputs, Warm Drive, the Filter Control) |
| Envelopes and modulation | `amp-envelopes`, `mod-envelopes`, `lfos` (sync, free, Gain and Offset moved), `lfo-lorenz`, `controllers` (wheel, pressure, velocity, keytrack, CC 121, CC 123) |
| Voicing | `mono-portamento` (Normal and Slide), `polyphony` (steals), `arpeggiator` (with steps on the cutoff) |
| Each effect | `fx-distortion` (all 5 types, Amount modulated), `fx-phaser`, `fx-chorus`, `fx-eq`, `fx-reverb`, `fx-delay`, `fx-compressor` |
| Whole patches | `long-tail` (8 s), `hoover`, `stacked-chords`: our own builds of the patches the tutorials CLAUDE.md lists describe |
| The oversampling defaults | `oversampled-2x`, `oversampled-4x` |

Each case but `init` sets Main Volume so it peaks near −3 dBFS. `init` is the engine as constructed and peaks at +16.2 dBFS. Nothing clips: the guard's count is 0.

### The tests

[render_test.cpp](../../tests/render/render_test.cpp), [sha256_test.cpp](../../tests/render/sha256_test.cpp) and [fingerprint_test.cpp](../../tests/render/fingerprint_test.cpp):
- every case is audible, allocates nothing in `process()`, drops nothing and leaves the guard at 0;
- every case renders the same bits in host blocks of 37 and 4,096 as in 512, and the same bits twice;
- SHA-256 gives FIPS 180-4's digests, however the bytes are split;
- the fingerprint puts a full-scale sine at 0 dB in its band, moves every level by a gain, and round-trips through its text form.

**Red first:** against inert stubs, all 15 cases failed. Four passed at first, because a loop over no cases or an empty hash passes; each now requires what it loops over.

## Measurements

### 1. What changes the bits on this machine

The tool built 10 ways, every case rendered, each compared with the debug build. Apple Clang 21, arm64.

| Build | Cases identical | Typical difference | Worst |
|---|---:|---|---|
| RelWithDebInfo (`-O2`) | 28 of 28 | – | – |
| Release (`-O3`) | 28 of 28 | – | – |
| ASan and UBSan | 28 of 28 | – | – |
| `-ffp-contract=off` (debug or `-O2`) | 0 of 28 | −110 to −140 dB | see table 2 |
| `-ffp-contract=fast` (`-O2`) | 0 of 28 | −110 to −140 dB | see table 2 |
| float functions correctly rounded | 13 of 28 | −120 to −176 dB | see table 2 |
| every libm result 1 ulp off for half the arguments | 0 of 28 | −60 to −120 dB | see table 2 |

- **Every macOS build gives the same bits.** The optimizer reorders nothing (we use no fast-math), so one recording serves the debug, ASan and release presets.
- **Every case uses contraction.** With it off, all 28 change.
- The last two rows replace the C library's functions in the tool's executable ([libm_probe.cpp](../../tests/render/libm_probe.cpp)): a correctly rounded set, as a different but good library would be, and a deliberately bad one. In the render of every case, the library calls `sinf` 1.26 million times, `exp2f` 2.25 million, `tanf` 0.43 million and `powf` 0.38 million. 4.6 million `sin` and `cos` calls in double build the minBLEP table.

### 2. Where a difference grows

The difference's energy relative to the signal over the whole case, and in its worst 10 ms window, against the debug build.

| Case | Contraction off | `fast` | Correctly rounded | 1 ulp off |
|---|---|---|---|---|
| `filter-sweep` | −99.0 / −85.5 | −128.3 / −112.5 | −131.0 / −116.5 | −121.4 / −107.5 |
| `filter-sweep-44k` | **−54.9 / −35.7** | −127.1 / −114.3 | −132.1 / −122.8 | −107.2 / −90.8 |
| `filter-responses` | −92.3 / −70.2 | −92.1 / −69.7 | −84.6 / −62.9 | −79.7 / −59.0 |
| `lfo-lorenz` | −139.6 / −131.3 | **−20.9 / −2.9** | −151.6 / −136.8 | **−22.3 / −4.2** |
| `controllers` (resonance 4 + 4 from velocity) | **−24.0 / −3.1** | **−23.8 / −3.4** | **−24.7 / −4.0** | **−20.8 / −4.0** |
| `oversampled-2x` | −119.7 / −116.4 | −119.1 / −114.4 | identical | −58.6 / −48.1 |
| every other case, worst | −104.7 / −88.4 | −110.6 / −88.4 | −96.1 / −88.4 | −68.2 / −55.1 |

Three cases amplify:
- **`controllers` diverged under every change.** Its band-pass, with Resonance raised by velocity, self-oscillates. The difference grows by about 45 dB from 0.2 to 1.45 s, and the ringing differs by up to 5 dB in level. The case is there for the controllers, not for self-oscillation, so its Resonance is now 2 + 2 from velocity. Re-measured: −135.9 to −146.2 dB under every change, fingerprint 0.0000.
- **`lfo-lorenz` diverged when the libm or cross-statement contraction changed**, and not with contraction off, as [lfos.md](lfos.md) predicted. With a different libm, it diverges too: the Lorenz step's size comes from `std::exp2` of the rate.
- **`filter-sweep-44k`'s self-oscillation is −36 dB apart in its worst window** with contraction off: the same tone at another phase.

### 3. What a fingerprint and a sample tolerance see

The largest change in any band level, in dB, against the debug build, for the cases that didn't diverge:

| | Contraction off | `fast` | Correctly rounded | 1 ulp off |
|---|---:|---:|---:|---:|
| the largest of 26 cases | 0.023 (`filter-sweep-44k`) | 0.004 | 0.0007 | 0.063 (`oversampled-2x`) |
| `controllers`, before its resonance was lowered | 1.05 | 0.38 | 1.16 | 1.45 |
| `lfo-lorenz` | 0.0000 | 41.9 | 0.0000 | 41.5 |

And for deliberate changes ([golden_report.cpp](../../tests/render/golden_report.cpp), `[golden-report]`), the same measures on five cases:

| Change | Hash | Difference, dB | Worst 10 ms, dB | Fingerprint, dB |
|---|---|---:|---:|---:|
| Main Volume +0.01 dB | differs | −58.8 | −58.8 | 0.010 |
| Main Volume +0.1 dB | differs | −38.7 | −38.7 | 0.100 |
| Cutoff A +0.01 (of 10) | differs | −48 to −67 | −31 to −59 | 0.11 to 0.45 |
| A1 Detune +0.01 (unison) | differs | −8 to −10 | +2 to 0 | 7.1 to 9.3 |
| the first note a sample later | differs | −9 to −36 | +5 to −24 | 0.32 to 2.9 |

Detune changes nothing where A1 has a single voice (`init`, `fx-reverb`, `arpeggiator`), and the hash is then the same, as it should be.

- **The hash catches every change**, and only real ones: every macOS build agrees with it.
- **A fingerprint tolerance must sit above the other compilers' noise**, 0.023 dB with contraction off and up to 0.063 dB with a poor libm. At 0.05 to 0.1 dB, it catches a cutoff change of 0.01, a note a sample late, and a level change of 0.1 dB, and misses a level change of 0.01 dB.
- **A tolerance on the samples** would need to pass −36 dB windows (`filter-sweep-44k`) to absorb contraction alone. It then catches less than the fingerprint.
- **Neither tolerance can pass a chaotic case, or a self-oscillation that grows out of rounding noise.** A tone that only changes its phase (`filter-sweep-44k`) passes the fingerprint.

### 4. Size and time

From the report's table 1 (RelWithDebInfo, M1 Ultra), and the tool's runs.

| | All 28 cases |
|---|---:|
| audio | 62.7 s |
| float WAV | 22.9 MiB |
| fingerprint text, 3 or 2 decimals | 188 or 165 KiB |
| SHA-256s | 28 × 64 bytes |
| render time, RelWithDebInfo | 1.5 s |
| render time, debug | 14.8 s |
| render time, ASan and UBSan | 41.3 s |

Each re-recording of WAVs would add about 23 MiB to the repository's history, for ever. A fingerprint adds only the lines that changed.

### CPU of contraction off

The library's engine benchmark (`[engine-oversampling]`), RelWithDebInfo, built with and without `-ffp-contract=off`: µs a stereo block of 512 at 48 kHz (a block lasts 10,667 µs), the median of three runs.

| | Contraction on (today) | Off | Change |
|---|---:|---:|---:|
| 16 voices, 1× | 1,038 | 1,444 | +39% |
| 16 voices, 2× (the real-time default) | 1,975 | 2,680 | +36% |
| 16 voices, 4× | 3,433 | 4,546 | +32% |
| 16 voices, 16× | 13,161 | 17,507 | +33% |
| every effect on, 1× | 221 | 294 | +33% |
| every effect on, 2× | 459 | 608 | +32% |
| every effect on, 4× | 952 | 1,192 | +25% |

On Apple Silicon, turning contraction off costs a third more CPU everywhere: 16 voices at 2× go from 18.5% of a core to 25.1%. On x86-64 it costs nothing, because nothing is fused there today.

## Recommendations

Settled by the measurements or earlier decisions:

1. **The tool lives in `tests/render/`**, as the prototype does. It is the tests' instrument, uses the tests' support library, and is built with the tests. It isn't shipped.
2. **Cases are code**: the engine's `Param`s and a script in seconds, until M1.10's format (D7).
3. **Output: a 32-bit float WAV** (the existing `writeWav`), at any host block; the default is 512.
4. **48 kHz, with the self-oscillating sweep also at 44.1 kHz**, and 1× but for one case at 2× and one at 4×, the defaults (task 5).
5. **One recording for every macOS preset**: debug, ASan and release give the same bits.

For the project owner to choose:

6. **The comparison: the SHA-256 on macOS, a fingerprint at 0.05 dB on every platform.**
   - Each case keeps its hash and its fingerprint in `tests/golden/render/`: 64 bytes and about 6 KiB of text.
   - On Apple Clang for arm64, where the hash was recorded, the hash is checked: any change at all fails.
   - On every platform, the fingerprint is checked within 0.05 dB: Linux and Windows catch a change of 0.05 dB or more in any band, at every Version CI. Contraction off reaches 0.023 dB; the deliberately poor libm reached 0.063 in one case, so if a real one comes near that, the tolerance goes to 0.1 dB.
   - A case that a tolerance can't absorb, the Lorenz LFO, is checked by its hash only.
   - The alternatives:
     - **Bit-exact everywhere**: contraction off on every compiler, and our own functions in place of every libm call that reaches the output (65 call sites of 9 functions, in 21 files), so that one hash set holds on every platform. It would make a Lorenz or self-oscillating patch render the same on every platform too. The cost: a third more CPU on Apple Silicon (above), the work, and the risk that it can only be confirmed at a Version CI.
     - **Per-platform hashes**: Linux's and Windows's can only be recorded from Version CI's log, so every deliberate change leaves them stale until a version fails.
     - **WAVs with a tolerance on the samples**: 23 MiB a recording. A tolerance loose enough to pass `filter-sweep-44k` under contraction off catches less than the fingerprint, and the chaotic case fails it anyway.
7. **One CTest test per case**, so a slow debug build on Windows can't time out one long test, and a failure names its case. A failed check writes the render to `build/<preset>/test-output/render/` for listening.
8. **Re-recording: `ANOESIS_UPDATE_GOLDEN=1`**, as for today's golden files. The commit shows which hashes changed and, in the fingerprint's diff, which windows and bands moved and by how much; the message says why.
9. **MIDI files as input: not now.** A Standard MIDI File reader would let the same performance play through Sylenth1's demo and ours, for M1.13's listening tests. It belongs with M1.13.

## The decision

The project owner chose every recommendation on 2026-12-05 (Decisions log):
- **The comparison (row 6): the SHA-256 on Apple Clang for arm64, and a fingerprint within 0.05 dB on every platform.** `lfo-lorenz` is checked by its hash only. Linux and Windows get no hash and no bit-exact build: contraction stays at each compiler's default, and the library keeps the C library's functions.
- **The tests (row 7): one CTest test per case.** A failed check writes the render to `build/<preset>/test-output/render/`.
- **Re-recording (row 8): `ANOESIS_UPDATE_GOLDEN=1`.** The diff is reviewed as any other change, and the commit message says why.
- **MIDI files (row 9): not now**, with M1.13.

Rows 1–5 follow from the measurements. The prototype's 28 cases are the reference cases.

## As built

Stage 2 (2026-12-05) built the decision test-first, around the stage-1 tool.

### The files

`tests/golden/render/` holds two files per case, 55 in all (`lfo-lorenz` has no fingerprint), 188 KB:
- `<case>.sha256`: the SHA-256 of the render's samples, one line;
- `<case>.fingerprint`: the fingerprint's text form, levels to 3 decimals (0.0005 dB of rounding, a hundredth of the tolerance).

A fingerprint's diff shows which windows (2,048 samples each, one per line) and bands moved, and by how much.

### The check

[golden_render.hpp](../../tests/render/golden_render.hpp) has `checkGoldenRender(case, audio, rate, options)`:

| | Apple Clang for arm64 (`hashesCheckedHere()`) | Every other platform |
|---|---|---|
| A case | Its hash must match, and its fingerprint must be within 0.05 dB | Its fingerprint must be within 0.05 dB |
| `lfo-lorenz` (`RenderCase::hashOnly`) | Its hash must match | Not compared: the result says so |
| `ANOESIS_UPDATE_GOLDEN=1` | Records both files | Refused: nothing is written |

- **Where the fingerprint moved:** a failure names the window, its time, the channel and the band, through the fingerprint's new `largestDeviation()`. For example: "differs … by 0.1000 dB (tolerance 0.0500 dB), most at window 2 (from 0.085 s), channel 1, band 3 (600-1200 Hz)".
- **On every failure** the render (`<case>.wav`), its hash and its fingerprint go to `build/<preset>/test-output/render/`, for listening and for diffing against the golden files. A pass writes nothing.
- **A fingerprint is checked even when the hash matches**, so a fingerprint file left stale by hand fails.
- **A render of another length or rate fails**: its fingerprint has another shape.

### The tests

[golden_render_test.cpp](../../tests/render/golden_render_test.cpp):
- **One test per case**, `Golden render: <case>`, each its own CTest test (`anoesis_render_tests:Golden render: init` and so on). The cases are code, so the tests are registered from `referenceCases()` before the session starts (Catch2's `REGISTER_TEST_CASE`). Each test renders its case in host blocks of 512, checks it, and requires that the hash and the fingerprint were compared where they should be.
- **Every reference case has its test, and every file in `tests/golden/render/` belongs to a case.** A removed case's files fail until they are deleted.
- **The check itself**, on a short sine in a directory of its own, `[golden-check]`:
  - recording, and the same render passing;
  - recording refused where hashes aren't checked;
  - a missing file fails and writes the render;
  - a one-ulp change fails the hash and passes the fingerprint;
  - a 0.1 dB change fails the fingerprint, and the message says where;
  - a 0.01 dB change passes the fingerprint and fails the hash;
  - a hash-only case;
  - a stale fingerprint;
  - an unreadable fingerprint;
  - another length or rate.

**Red first:** against inert stubs, the 13 new tests and the 28 case tests failed, and the earlier tests passed.

### What it was checked against

- **The recorded hashes are the tool's.** `anoesis_render render all` in host blocks of 37 printed the same 28 hashes as the recording, which renders in blocks of 512.
- **The other platforms' arithmetic passes.** A build with `-ffp-contract=off` (as GCC and MSVC compute) and hashes off passed all 28 cases against the macOS fingerprints. The largest deviation was 0.0223 dB, in `filter-sweep-44k`. Every other case was under 0.01 dB, and `lfo-lorenz` was not compared.
- **Every macOS preset passes**: debug, relwithdebinfo and ASan, against one recording.

### Deliberate breaks

**15 breaks of the check**, each made, built and run alone. 14 were caught at once. One survived: a deviation's channel read from the wrong index. Both tests that moved a channel had moved channel 1 at places where the wrong index also gave 1. The fingerprint test now also moves channel 0, in another window and by another gain, and catches it.

**Three breaks of the engine** show what the goldens catch:

| Break in `libs/dsp` | Fails with hashes (macOS arm64) | Fails with fingerprints only (elsewhere) |
|---|---|---|
| Main Volume's gain × (1 + 1 ulp) | All 28 cases | None |
| The phaser's feedback limit 0.9 → 0.901 | `fx-phaser` | None |
| Main Volume's gain +0.1 dB | All 28 cases | 27 (all but `lfo-lorenz`) |

This is the trade decided in row 6. On macOS any change fails. On Linux and Windows a change under 0.05 dB in every band passes, so a small change that only GCC or MSVC makes goes unnoticed.

### Re-recording

After a deliberate change to the engine's output, on Apple Clang for arm64:

```sh
ANOESIS_UPDATE_GOLDEN=1 ./build/relwithdebinfo/tests/render/anoesis_render_tests "[golden]"
./build/relwithdebinfo/tests/render/anoesis_render_tests "[golden]"
git diff --stat tests/golden/render/
```

Run it twice: in the recording run, the test of the directory's files may run before the new files exist. Before recording, read the failed run's messages: each names its case, says whether the hash or the fingerprint failed, and where the fingerprint moved. Listen to the renders in `build/<preset>/test-output/render/`. Commit the files with a message that says why they changed. A case added to `cases.cpp` needs its files recorded. A removed case's files must be deleted.

### What to watch

- **Another Apple Clang or macOS may give other bits.** Stage 1 compared builds on one machine. Version CI's macOS job also runs on arm64, so it checks the hashes with its own Xcode and C library. If it fails on the hashes alone, with every fingerprint within the tolerance, the toolchain moved the last bits, not the engine. The response is to record on the newer toolchain, or to check hashes only locally. Nothing in CI's macOS job has run these tests yet.
- **A macOS update can do the same locally.** The same signs mean the same thing: the hashes fail and the fingerprints pass.

## References

- PLAN.md, M1.8 task 6, and its hand-offs from M1.3, M1.4 task 5 and M1.8 task 5.
- [lfos.md](lfos.md): the Lorenz LFO and contraction.
- [measuring-dsp.md](measuring-dsp.md#golden-files): the golden files the tests already use.
- GCC's manual, `-ffp-contract`; Clang's manual, `-ffp-contract`; Microsoft's documentation of `/fp:contract`.
- IEEE 754-2019, §5.4 (the correctly rounded operations) and §9.2 (the recommended, not required, correctly rounded functions).
