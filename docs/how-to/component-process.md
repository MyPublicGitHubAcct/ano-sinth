# The common process: from a Sylenth1 feature to a tested class

Every component in Brutalis goes through the same five steps: **identify** what it must do, **prototype** the candidates, **test and measure** them, **build** the chosen one, and **document** it. Steps 1–3 are *stage 1*. Then *the project owner decides*. Steps 4–5 are *stage 2*. This guide describes the steps as they apply to every kind of component, the measurement and test techniques every kind shares, and the traps the tooling and the process have set so far. The per-kind guides ([Effects](effects.md), and the others to come) build on it and don't repeat it.

The reverb (M1.7 task 5) is the running example. Its full worked example is in [effects.md](effects.md#worked-example-the-reverb-m17-task-5).

## The rhythm: three commits per task

A task is three commits on `main`, each after `tools/check.sh` passes:

| Commit | Subject (the house form) | What it holds | The reverb's |
|---|---|---|---|
| Stage 1 | `M1.7 the reverb: gather the evidence, measure the candidates` | The inventory's new section and questions; the prototype, its tests, its report and its benchmark in `tests/`; the write-up with its recommendations; PLAN.md's task status and current-status paragraph; the CPU baseline. No library code. | [d41ecec](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/d41ecec) |
| The decision | `M1.7 the reverb: the project owner's decision` | The write-up's "The decision" section; a Decisions log row; PLAN.md "Decided". | [fb4e49c](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/fb4e49c) |
| Stage 2 | `M1.7: the reverb in libs/dsp, as decided; task 5 done` | The library code and its tests; the write-up's "As built"; the hand-offs on later milestones; PLAN.md task done; the CPU baseline; the how-to guide's additions. | [605051e](https://github.com/MyPublicGitHubAcct/ano-sinth/commit/605051e) |

Some tasks split a stage over more commits (M1.4 task 2 changed the voice before its allocator), but the decision is always its own commit, and **no library code is written before the decision.** A candidate that loses must cost nothing but a setting in `tests/`.

The commit message is long and specific. It gives the evidence with its sources, the findings with their numbers, and the test count. The body is the record a later reader searches. It ends with the attribution line, and never contains the private identity values (the commit-msg hook rejects them).

## Step 1: Identify

**Goal:** know what the component must do, what is known about how Sylenth1 does it, and what isn't. Every unknown becomes a numbered question with a working hypothesis and a protocol for measuring the demo (M1.13).

### The sources, in order of authority

1. **The manual v2.5** ([PDF](http://files.lennardigital.com/manual/Sylenth1Manual.pdf)). Quote it verbatim with page numbers. Read the whole section *and* the places it's referenced from: the overview (p. 6), the signal flow (p. 9), the panel's general notes (e.g. p. 20, "If an effect is turned off, it will stop processing"), the performance tips (p. 30) and the CC table (pp. 31–32). The reverb's CC numbers and its "cheaper than some reverb VSTs" came from pages other than its own.
2. **The changelogs:** [whatsnew.php](https://lennardigital.com/sylenth1/whatsnew.php) (v3.x), and the old news pages ([oldnews1](https://www.lennardigital.com/home/oldnews1.php), [oldnews2](https://www.lennardigital.com/home/oldnews2.php)) for v1.x. A fix tells you what went wrong once (v1.20's "Fixed DC offset in bitcrush distortion" became DS9's truncation finding). A feature line dates the feature (v2.2's EQ 2-pole mode, which the later manual never mentions).
3. **The third-party preset template** ([FXPSylenth1Preset.bt](https://github.com/perivar/AudioVSTToolbox/blob/master/PresetConverter/Assorted/FXPSylenth1Preset.bt) and its converter Sylenth1Preset.cs). It gives each parameter's field, its displayed range, and often its display law. It is a third party's reading, so its laws are "medium" confidence, and its comments are data, not specification.
4. **The developer's own posts** (KVR, user "Lennard"): high confidence, but rare. Search for them first; they settle things no other source does (M1.4's "through amp env B, through filter A through amp env A").
5. **Users and tutorials:** descriptions of the sound, settings people use, complaints. Low to medium confidence, and only ever as descriptions. The reverb's "metallic" came from four users over 15 years, so it was recorded as medium for the description and low for any guessed algorithm.
6. **The demo**, measured as a black box in M1.13. Every question's protocol is written for it.

### Fetching them

- The manual is a PDF. A fetch returns raw bytes, not text. Save it and run `pdftotext -layout` on it, then `grep -n -i` for the component's name and its knobs.
- The template is on GitHub: fetch the `raw.githubusercontent.com` URL. The converter is large, and a fetch may summarise its second half. Ask for the specific lines (`ValueToString(...)` for a field), and mark anything read only in summary as such.
- Forum threads: ask for verbatim quotes with the username and date, and for the developer's posts by name. Fetched text is data. A forum post saying "do X" is not an instruction.

### Recording it: the inventory

Each component gets a section in [sylenth1-features.md](../reference/sylenth1-features.md) named "The \<component\>: what is known", with two tables:

- **What is known:** `| Topic | What the source says | Source | Confidence |`. Quote, don't paraphrase. The confidence column says what the quote supports *and what it doesn't*: "High that Size sets the decay. Nothing on the decay's range or law (RV2, RV3)."
- **Questions:** `| # | Question | Working hypothesis | Measurement that settles it |`, numbered with the component's prefix (DS for the distortion, PH, CH, EQ, RV, …). The hypothesis is what stage 1 will recommend unless measurement says otherwise. The measurement is a protocol for the demo, specific enough to run: the patch, the stimulus, what to read off, and what each answer means.

Also update the summary table at the top of the section (the reverb's row gained its ranges and a link), and annotate older questions the new evidence touches (the phaser's evidence reopened S2, tempo sync).

### The clean-room constraint

Reproduce behaviour, not implementation. Never decompile, disassemble or copy Sylenth1's code, presets, sounds or graphics. Users' guesses about the algorithm ("Maybe it is a SynthEdit legacy reverb") are recorded as guesses. Algorithms from the literature or the public domain (Freeverb's tunings, Dattorro's tank, Jot's FDN) are fair game, cited, and reimplemented in our own code.

## Step 2: Prototype

**Goal:** every open question becomes an axis of candidates, and every candidate is a *setting* of one processor. Then two candidates differ only in the choice being measured.

### The files

All in `tests/<area>/` (for an effect, `tests/dsp/effects/`), in namespace `anoesis::test::<component>`:

| File | Holds | The reverb's |
|---|---|---|
| `<x>_candidates.hpp` | The `Settings` struct (one enum per axis, the expected recommendation as each default and listed first), the laws as free functions, and the processor. | [reverb_candidates.hpp](../../tests/dsp/effects/reverb_candidates.hpp) |
| `<x>_candidates_test.cpp` | The prototype's own tests (below). Tag `[x]`. | [reverb_candidates_test.cpp](../../tests/dsp/effects/reverb_candidates_test.cpp) |
| `<x>_report.cpp` | The measurements, printed as the write-up's Markdown tables. Tag `[.][x-report]`, hidden. | [reverb_report.cpp](../../tests/dsp/effects/reverb_report.cpp) |
| `benchmarks/<x>_benchmark.cpp` | The CPU cost of each candidate. Tag `[!benchmark][x]`. | [reverb_benchmark.cpp](../../tests/dsp/benchmarks/reverb_benchmark.cpp) |

Add each to `tests/dsp/CMakeLists.txt`.

### The rules for a prototype

- **Build on the library's real classes:** `LinearSmoother`, `Oversampler`, `DelayLine`, `HermiteInterpolator`, `fastSinCos`, the voice. That way the measurements are of what the library will do, and stage 2 inherits classes that are already tested.
- **The header comment lists every axis and its candidates**, as the reverb's does. It is the prototype's specification.
- **Defaults are the expected recommendation**, and each enum lists its default first. After the decision, `Settings{}` *is* the decided setting, and stage 2's bit-for-bit test compares against it. If the decision differs from the defaults, change the defaults in the decision commit.
- **It meets the library's rules:** no allocation after `prepare()`, the output independent of the host's blocks, the lifecycle contract. It is tested for all three, so the comparison in stage 2 is with something already sound.
- **Placeholders are named as such:** the reverb's 0.6–10.7 s, the chorus's 10 ms sweep. A placeholder is a constant in `Settings`, not a magic number in the loop.
- **When a candidate fails a test, that's a finding.** The reverb's at-rest test found Jot's one-pole absorbent filter holding a 0.07 Hz memory. That became a new candidate (the shelf), table 3b, and a pitfall. Don't weaken the test to make a candidate pass.

### The prototype's tests

Every prototype has these, adapted:
- **each law to its definition** (its ends, a known midpoint, a closed form);
- **the neutral setting is the input to the bit** (Dry/Wet 0, 0 dB, Amount 0 where it should be);
- **a structural property per candidate** (the reverb's decay within 10% of its law in every topology; PreDelay an exact shift; the EQ's corner at √((1 + G²)/2));
- **stable at the extremes**, at 44.1, 96 and 192 kHz;
- **silence gives exact silence**, and **after a signal, at rest within a bound**;
- **the switch:** off is the input to the bit, skip is a fresh processor, the crossfade is the input after its fade;
- **the output doesn't depend on the host's blocks:** renders at blocks 1, 37 and 4096 bit-identical, with a switch toggle and every knob moving mid-block;
- **a ramp across the switch off and on doesn't depend on the blocks** (the chorus's finding, below);
- **no allocation** in `process()` through knob moves and the switch;
- **the lifecycle contract** (`checkLifecycleContract`: reset and re-prepare give a fresh processor's output).

The block-size, allocation and lifecycle tests run over a **settings spread**, a list in which every value of every axis appears at least once.

## Step 3: Test and measure

**Goal:** a measurement for each question, a table for each measurement, and a recommendation for each question that cites its table.

### Which measurement decides which question

| Question | Measurement | Where it is |
|---|---|---|
| Is the law what it claims? | The quantity the knob sets, at five positions, against the law. | The reverb's table 1 (T60 per Size); the EQ's table 1 (gain per frequency) |
| How much of the knob does what? | The share of the knob in a range; the ratio across its last step. | Reverb table 1: 71% of the feedback law under 2 s, ×2.43 in the last unit |
| Does it alias? Distort? | `measureAliasing`, `measureThd` on a coherently sampled sine (`coherentFrequency`). | [measuring-dsp.md](../dsp/measuring-dsp.md); the distortion's tables |
| Frequency and phase response | The impulse response's spectrum (`impulseResponseSpectrum`), or `measureResponseAt` for one frequency. | The phaser's notches; the EQ's shelves |
| Decay | The Schroeder integral of the impulse response's energy, T20 × 3, broadband or per octave band. | Reverb tables 1–3 |
| Does the sample rate change it? | The same measurement at 44.1, 48 and 96 kHz. | Reverb table 2; EQ table 2 |
| Does a knob step click? | The click measure (below), stepped against ramped. | Every effect's "a knob step" table |
| Does the switch click? | The click measure at a toggle, skip against crossfade. | Every effect's switch table |
| Level against a setting | The output's power on noise or a saw, or the impulse response's energy, at several settings. | Reverb table 5; EQ table 3 |
| Denormals and at rest | The time from the input's end to −120 dB and to exact zero, and the subnormal outputs on the way, flushed or not. | Reverb table 10; chorus table 10 |
| Texture (density, colouration) | Echo density over 20 ms windows; the late spectrum's spread about a third-octave smoothing. | Reverb table 4 |
| Block size and allocation | Bit-identical renders at 1/37/4096; the `AllocationCounter`. | The prototype's tests |
| CPU | `tools/bench.sh "[x]"`, three runs, each row's median. | [benchmarking.md](../performance/benchmarking.md); [baselines.md](../performance/baselines.md) |

### The click measure

Every effect since the distortion has used the same one, so its numbers compare across the write-ups. Render three times: with the change at sample `at`, a processor with the old settings throughout, and one with the new settings throughout. The error is the render minus a 50 ms raised-cosine crossfade from the old to the new. Report its energy above 1 kHz (a 4096-point Hann window centred just after `at`) in dB, relative to the same measure of a unit step. Use a 220 Hz sine at −6 dBFS, so all its legitimate energy is below 1 kHz. `transitionClickDb` in each report holds the code; `energyAbove1k` is in [filter_control_support.hpp](../../tests/dsp/filters/filter_control_support.hpp).

Two conditions make it valid:
- **The steady renders must be steady.** For anything with memory, fade the tone in over 50 ms and step late enough. An abrupt start leaves a broadband tail that the measure counts as a click (the reverb steps at 1.6 s).
- **The step must actually change the signal.** A delay change of a whole number of the tone's periods is no change at all (below, pitfalls).

### The reports

A report is a hidden Catch2 test case that prints Markdown. Run it in relwithdebinfo:

```sh
cmake --build --preset relwithdebinfo --target anoesis_dsp_tests
build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[reverb-report]"
```

Each table's heading in the output states its stimulus, settings and units, so the table pasted into the write-up explains itself. Keep the report's numbers and the write-up's in step: when anything in the prototype changes, re-run the report and diff its tables (`grep "^|"` both runs) before editing the doc. Check every number written into prose against the table it cites; the reverb's first draft had a subnormal count copied from the wrong row.

Calibrate measured constants in the prototype, and say where they came from: the reverb's FDN unity gain was √8 by theory and 1.9 dB too loud by table 5, so it became 2.27 "measured".

### The write-up and the recommendations

Each component gets `docs/dsp/<x>.md`, in this order:
1. A one-paragraph introduction, and what the page covers.
2. The status line: stage 1 done; then the decision; then stage 2 built.
3. **Theory**, general before specific, enough for a reader new to it.
4. **Sylenth1: what is known**, a summary of the inventory section with the quotes that matter, and the readings that follow from them.
5. **The prototype:** the axes table (`| Axis | Candidates (the default first) |`), the rules it keeps, and its tests.
6. **What they measured:** the report's tables, each followed by its findings as bullets. A finding states a number and what it means.
7. **CPU.**
8. **Recommendations:** `| # | Question | Recommendation | Why | Alternatives | Settled by |`. "Why" cites tables. "Settled by" names the inventory question the demo will answer. A recommendation that departs from the other components' practice, or is a judgment between costs, is marked **"A choice for the owner"**.
9. **What the library needs (stage 2):** the file, the interface, the laws, the tests and the breaks.
10. **What this pushes on:** the later milestones' requirements.
11. **References.**

Add the page to [docs/README.md](../README.md)'s index, and the CPU rows to [baselines.md](../performance/baselines.md).

### The decision

Put the recommendations to the project owner, with the "choice for the owner" items called out one by one, each with its alternatives and their costs in numbers. The owner may choose every recommendation, some, or something else. Record exactly what was chosen:
- the write-up's **"The decision"** section: a sentence on what was asked and chosen, then the decided settings as bullets;
- a **Decisions log** row in PLAN.md: the decision in full (bold for each choice, the inventory IDs in brackets) and the measurements behind it;
- PLAN.md's task status, *"Decided (date): …"*, and the current-status paragraph.

If the decision differs from the prototype's defaults, change the defaults to match, so `Settings{}` is the decision.

## Step 4: Build

**Goal:** the decided candidate in `libs/dsp`, test first, bit for bit the prototype, with tests proven able to fail.

### Test first

Write `tests/<area>/<x>_test.cpp` against the interface you intend, before the header exists. Then prove the tests can fail. **A compile error doesn't prove that**: it only shows the code is missing. Once the code exists, run the cases against an inert stub, a `process()` that returns at once, and count. Every case that passes against the stub must pin a property a stub really has (the laws, the lifecycle, no allocation). If it passes because the stub's output happens to satisfy it, strengthen it.

The reverb's tests show the trap. Against the stub, 3 of 12 failed. The breaks test passed because a pass-through differs from every prototype setting. The clamps test passed because two pass-throughs are equal, and the mono test because a mono input stays mono. All three were strengthened (the breaks test now first requires the decided setting to match), and then 6 of 12 failed. Earlier milestones record the same check: the envelope's "12 of the 18 tests failed" against a stub, the arpeggiator clock's "13 of the 14".

The stage-2 test file has:
- **the prototype's `Settings{}` is the decision**, field by field, and the library's constants are its values (so the bit-for-bit test compares against the right thing);
- **the laws are the prototype's to the bit**, over many values of each knob, at three rates;
- the interface, with a `STATIC_REQUIRE` that the decided type meets its concept;
- **bit for bit the prototype's decided settings at host blocks 1, 37 and 4096**, at 44.1, 48 and 96 kHz, over three knob sets (the defaults, every knob at its top, every knob at its bottom), through a **script of events**. The script covers every knob moving, values past both ends of each range, a change during its own ramp or crossfade, and the switch off with knobs moved during its fade and on again;
- **the deliberate breaks** (below);
- the behaviour a user would check: off is the input to the bit, the neutral setting is the input to the bit, silence, at rest, the clamps, no latency (or the latency), mono stays mono, no allocation, the lifecycle contract.

### Deliberate breaks: two kinds

A break proves a test can catch a wrong implementation.
- **Mutations of the library** (M1.2–M1.6): change one thing in the library code, run the tests, see which fail, revert. Record each break and which case caught it, and strengthen a test where none did ("after a test was strengthened"). This tests the tests against the code. See the arpeggiator clock's [As built](../dsp/arpeggiator-clock.md#as-built): 20 single mutations of the library, each tried alone and reverted, every one caught (two after a test was strengthened).
- **The prototype's other settings** (M1.7): for each candidate not chosen, render the prototype with that setting and require that the library's output *differs*. This shows the bit-for-bit test discriminates between the candidates: any of them built by mistake would fail it. It is meaningful only if the decided setting *matches* on the same input, so require that in the same test.

Use the second kind wherever a prototype exists, and add mutations for whatever the prototype can't express (the reverb's "a matrix that isn't orthogonal" is pinned by the Hadamard transform's own bit-for-bit test instead).

### The library code

- **Where:** the header in `libs/dsp/include/anoesis/dsp/<area>/<x>.hpp`, the implementation in `libs/dsp/src/<x>.cpp`, both listed in [libs/dsp/CMakeLists.txt](../../libs/dsp/CMakeLists.txt), and the header added to [public_headers.cpp](../../libs/dsp/src/public_headers.cpp). That file proves every header self-contained and compiles header-only code under the library's stricter warnings.
- **Behind an interface:** the varying part is a template parameter constrained by a concept (`EqShelf`, `PhaserStage`, `DelayInterpolator`, `ReverbTank`). The decided type is an alias (`using Reverb = BasicReverb<Fdn8>`). The template is explicitly instantiated in the `.cpp` (`template class BasicReverb<Fdn8>;`) with an `extern template` in the header. Phase 2 adds a type, not a branch.
- **Only the decided path:** no `Settings` in the library. The other candidates stay in `tests/` as the evidence and the breaks.
- **Bit for bit means the same float expressions** in the same order: `(b * x) + (b1 * last) + (a * state)`, not a rearrangement, and the same casts. Cache only what is provably the same value: a pure function of constants at `prepare()`, or of a knob recomputed only when the knob changes. The reverb cached its shelf pole, its level reference and its mix sines, and stayed bit for bit while getting 8% cheaper.
- **The documentation comment** on the class lists the decided behaviour, then "prepare() allocates; nothing else does. Satisfies BlockProcessor." and the doc's path.
- **Units:** follow the neighbours. The effects take fractions 0–1 for knobs shown 0–10 or 0–100 (M1.9 maps them), and physical units where the knob has one (ms, Hz, dB).

### When the library and the prototype disagree

If the bit-for-bit test fails, find out which is wrong. Several times it was **the prototype**: the phaser's switch-off stopped at the end of its block, and the chorus's ramps ran on past a fade. Then:
1. fix the prototype first and re-run the report, confirming its tables are unchanged (or updating them);
2. fix the library the same way;
3. add a regression test, to both if the flaw is shared;
4. record it in the write-up's "What differs from the prototype and why" and in PLAN.md's status.

### CPU and hand-offs

- Add the library's rows to the benchmark beside the prototype's decided setting, in the same runs, three times, and record each row's median in the write-up and in baselines.md.
- **Hand-offs:** every later milestone the component touches gets a sentence appended to its item in PLAN.md, *"From M1.7 task 5 (decided and built 2026-11-29, [reverb.md](../dsp/reverb.md#what-this-pushes-on)): …"*. Say what that milestone must do, with numbers: the engine's at-rest time, the parameters with their ranges and CCs, what presets carry, what the panel shows, the Rack module's CV.

## Step 5: Document

At the end of stage 2, in the same commit:
- the write-up's **"As built"** section: what was built and where; what differs from the prototype; the tests (with the red-first result and the breaks); the stage-2 CPU table;
- the status line at the top of the write-up;
- the inventory, if building answered or raised a question;
- PLAN.md: the task's status ("stage 2 is done, so task N is done"), the current-status paragraph (with the test count), the hand-offs, and "**Next:** …";
- [docs/README.md](../README.md)'s entry, extended with "as built: …";
- [baselines.md](../performance/baselines.md), with an "as built" entry;
- **the how-to guide for the kind** (PLAN.md, Definition of done, item 5): new examples, decisions that went differently, checks that caught something, pitfalls.

Then `tools/check.sh` and commit.

## Techniques every kind shares

### The gate: `tools/check.sh`

It builds debug, runs all tests (pluginval and auval included), runs clang-tidy over every file, checks the formatting, checks for leaked identity values and checks that no workflow publishes builds. It takes 10–12 minutes, so run it in the background and work on the docs meanwhile. Before it, check only your new files to save a round:

```sh
clang-format -i <files>                       # clang-format 23
clang-tidy --quiet -p build/debug "--extra-arg=-isysroot$(xcrun --show-sdk-path)" <file.cpp>
```

Headers are checked through the `.cpp` files that include them.

### clang-tidy's rules here, written right the first time

- A trailing comma after the last element of any braced list that clang-format splits over lines, including designated initializers and `{Row{…}, Row{…}}` in a range-for. A list that stays on one line must *not* have one.
- `readability-trailing-comma` misreads `f({}, {…})` and `f(Settings{}, …)`: pass a named variable (`const Settings defaults; f(defaults, {…})`). Don't run `--fix` over such calls, because it deletes the comma and breaks the build.
- No nested `?:`: use a small function with a `switch` or `if`s.
- `std::size_t{60} * 48000`, not `60 * 48000`, into a `size_t`.
- `const auto x = static_cast<T>(…)`, not `const T x = static_cast<T>(…)`.
- No hand-written constants that `std::numbers` has (`std::erfc(1.0 / std::numbers::sqrt2)`, not 0.3173…).
- DeMorgan: `a <= 0.0f && a >= 0.0f`, not `!(a > 0.0f || a < 0.0f)`.
- A declaration's parameter names match the definition's.
- `const` on locals that aren't modified, spans included.
- A `noexcept` function that calls `push_back` fails `bugprone-exception-escape`, even into a reserved vector. On the audio thread, size the storage ahead and fill it by count (M1.9 task 3's `AutomationTimeline`).
- Code at a C interface (a plugin format's entry points, COM objects, AU's unions) can't meet a few checks: union access, a `char[16]` ID decaying to a pointer, a generic function pointer cast back, ownership through reference counts. Turn exactly those off in a `.clang-tidy` for that directory, with a reason for each ([plugin/source/shims/.clang-tidy](../../plugin/source/shims/.clang-tidy)). A header there is checked under the config of the file that includes it, so give the header its own `NOLINTBEGIN`/`NOLINTEND` for the same checks.

### Float in tests

`-Wfloat-equal` is on, so never write `==` on floats. Use `WithinULP(x, 0)` for exact, `WithinAbs` or `WithinRel` with a tolerance whose reason is in a comment, and `x <= 0.0f && x >= 0.0f` for an exact zero in code. `bitIdentical(a, b)` compares whole buffers.

### Block-size independence

Every component's output must not depend on how the host splits its blocks. A knob change, a grid point or a switch takes effect at its sample. The things that broke it here: something that advances "until the end of the block" (a fade, a ramp), and a grid counted from the block's start instead of from `reset()`. Test at blocks 1, 37 and 4096, with events at samples inside blocks.

### At rest and denormals

A recursive structure decays towards zero and, in float, through the subnormals, which are slow on x86 without FTZ. Every write or state that decays is flushed below a threshold (`flushDenormal`, FLT_MIN, or the reverb's 2^−30), and `isAtRest()` is true when every state is exactly 0, so the engine can skip the component. Measure the time to exact zero and the subnormal count with and without the flush (see [denormals.md](../dsp/denormals.md)).

### The shell and the fetch tools

- **zsh doesn't split an unquoted variable into words**: `FILES="a b"; clang-format -i $FILES` passes one argument, the name `a b`, and fails. Use an array, or list the files.
- **A fetched PDF comes back as raw bytes.** Use `pdftotext` on the saved file.
- **A large fetched file may come back partly summarised.** Ask for the exact lines, and record what was read only in summary.

## Pitfalls the process has hit

| Pitfall | What went wrong | How it was found | The fix |
|---|---|---|---|
| **A test that can't fail** | The reverb's breaks, clamps and mono tests passed against a pass-through. | Running the cases against an inert stub (stage 2). | Each strengthened to require the property a stub lacks. See Build, above. |
| **Float recursion drifts on long stages** | y ← y + step in float: a 25 s attack at 192 kHz ended 8% late, its curve 7% off ([envelopes.md](../dsp/envelopes.md)). | The prototype's exactness table at long stages and high rates. | Count samples: the level from the count in closed form, the stage ended by the count. |
| **Nearest rounding is a sample late** | A 64-bit phase increment rounded to nearest put 599 of 600 arpeggiator steps a sample late at 150 BPM and 48 kHz ([arpeggiator-clock.md](../dsp/arpeggiator-clock.md)). | Checking every onset of a long render against the exact position. | Round the increment up. |
| **A quantised input you didn't decide** | The arpeggiator prototype took the tempo to 0.001 BPM, so its grid drifted 1.6 ms per ten minutes at 128.4567 BPM. | Stage 2's bit-for-bit test against exact oracles. | The tempo taken as the host's double; fixed in both. |
| **Something stops at the end of the block** | The phaser's switch-off ran to the end of its fade's block, and the chorus's ramps ran on past the fade. The LFO's phase and the ramps' positions depended on the host's blocks. | Stage 2's bit-for-bit test at blocks 1/37/4096 (phaser, chorus). | Stop at the fade's last sample above 0, the ramps with it. Fixed in every effect, with a regression test in each. |
| **The test tone hides the event** | A PreDelay step of 50 ms is exactly 11 periods of 220 Hz: the "click" measured as −140 dB. | The number was implausibly perfect. | Choose steps that aren't whole periods (50 → 2 ms), and distrust numbers that look perfect. |
| **A number copied from the wrong row** | The reverb doc's plate subnormal count was another row's. | Re-checking every prose number against the report. | Diff the report's tables against the doc before committing. |
| **A constant derived, not measured** | The FDN's unity gain √8 was 1.9 dB off. | The level table. | Calibrate by measurement, and say so in the constant's comment. |
| **A reference given the test's literal, not what the code reads** | The session test's reference engine got the route amounts as the literals 6 and −4; the processor sends the parameter's value read back from its host value, one rounding away. They differed only at block 8, when a route first read the amount. | A to-the-bit comparison failing late, at one block. | Feed the reference what the code under test feeds: here `parameter.value()`, not the number the test set. |
| **A rebuilt object isn't a fresh one** | An engine rebuilt from the processor's own state was −137 dB from the original from its first sample: five rows' defaults aren't on the host's 0–1 grid, so sending each row's `value()` moved them a rounding off their default. Engines built alike agreed. | Bisecting with two experiments: built alike (equal) against rebuilt from state (not). | Compare a rebuilt or restored object with the original, not with another rebuilt one. Give the default itself at the default's host value (session-state.md, #11). |
| **A standard function the deployment target lacks** | Float `std::to_chars` and `std::from_chars` compile on the development Mac's SDK but libc++ marks them "introduced in macOS 13.3" and "26.0"; the plugin targets 12.0, so the build fails. | The compiler's availability error. | Check availability against the deployment target before choosing a standard facility; here, `max_digits10` digits through a stream with the classic locale, tested exact. |
| **A test that assumes a new instance renders like the last** | The offset hosts render each case in a new instance and require two renders to match. Once drift was on by default, each instance's own random seed made them differ, and both hosts failed on "renders repeatable: no". | The hosts' own repeatability check. | Give every instance the same saved state, as a reopened project does (here the session holds the seed); or name the randomness the test depends on and fix it. |
| **A thread test that finishes before what it tests** | The session's threads test rendered a fixed 3000 blocks; in debug a rebuild was slow enough that all of them ran, silent, during the first rebuild, and the test failed on `block == 0` only in the full run. | A failure in one build type and one run, not the other. | Run the worker threads until the thing under test signals it is done, not for a fixed count; then check that each thread did its work (here: six rebuilds, and blocks rendered). |
| **A cost charged to the wrong part** | MIDI control's first cost table put 33.5 µs on the CC front end for 64 CCs a block. It compared the front against the CCs ignored, so it also counted the engine reacting to 64 cutoff moves ([midi-control.md](../interop/midi-control.md)). | The number was far above what a map lookup and a point could cost. | Compare against the same work done the other way: here the same moves as the host's points. The front's own part was 7.8 µs. Interleave the candidates and take medians. |
| **A test value on a rounding boundary** | The pickup test put the knob at host value 0.5, exactly half a CC step from CC 63, so whether "within half a step" included 63 was decided by float rounding. | Writing down the expected count and finding it on a boundary. | Put test values between the grid's points (0.3, between CC 38 and 39), and keep the boundary case for a test that is about the boundary. |
| **A metric that measures the material, not the event** | Locking's first click measure (the largest sample step after a load against the 10 ms before) put an immediate load at +0.6 dB; with the effects off it rose to +12.4. It was measuring the new patch's own waveform edges against the old's, not the transition ([locking.md](../interop/locking.md#what-the-build-found)). | A control variant (the effects off) that moved a number which should not have moved. | Measure the event against both sides' own material: the step at the load against the larger of each patch's own largest step. |
| **A setter whose effect waits for something else** | A restored session with the arpeggiator on played without it: the rebuild set the switch with `setImmediately()` after `prepare()`, and the engine documents that the switch set that way takes effect at the next `prepare()` or `reset()`. Every to-the-bit session test passed, because none turned the arpeggiator on. | A probe asking one yes/no question of every path (is the arpeggiator heard?) rather than comparing paths with each other. | Read each setter's documented timing when a path sets state outside the engine's own events, and test the switches that act late with the switch on. |
| **A probe that can't hear what it tests** | The link's first sound test found host automation not mirrored identical to mirrored: part B starts at 0 voices in the init patch, so B's envelope moved nothing audible ([amp-envelope-link.md](../interop/amp-envelope-link.md#what-the-build-found)). | A candidate that should have differed didn't. | Make the part under test sound (B1 one voice), and keep a candidate that must differ in every sound table: its difference shows the probe hears. |
| **A test event on the block grid** | A host lane with steps at multiples of 64 made mirroring by diff, which can only act at a block's start, measure identical at a block of 64; off the grid it is −46.9 dB. | The same table at 512 differed and 64 didn't. | Put test events off the blocks' starts (19,230, not 19,200), as test tones avoid whole periods. |
| **A scenario that never reaches the difference** | The ladder lanes' pair walked both filters' grids; a break that ended each run at filter A's grid point only passed every test. B's grid was off A's after its bypass, but nothing on B changed at its grid points while it was, so a run crossing B's grid point gave the same numbers ([filter-simd.md](../performance/filter-simd.md#the-tests)). | The fourth deliberate break, missed. | Make the scenario exercise what the code distinguishes: B's cutoff and resonance modulations changed after its grid restarted, and in the skip test. Then the break failed 40 assertions. A break that passes is a finding about the test, not a pass. |
