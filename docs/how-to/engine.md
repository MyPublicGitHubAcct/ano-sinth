# How to integrate a decided part into the engine

The engine (M1.8) wires parts that were already decided and built: the voices, the modulation state, the arpeggiator, the effects, the output stages. Integration has its own questions: how events reach each part at their samples, in what order, through which fixed buffers, and how to prove that the assembled whole renders exactly as the parts did on their own. This guide is the engine-specific part of the process. Read [the common process](component-process.md) first; this guide doesn't repeat it.

Begun 2026-12-03 from M1.8 task 1's stage 1 ([engine-events.md](../dsp/engine-events.md)). Each later task adds to it.

## What is different about integration

- **The parts are decided.** Their hand-offs (PLAN.md, M1.8, under each task) are requirements, not candidates. A stage 1 here prototypes only what lies *between* the parts: the event loop, the order, the buffers, the grids. If it finds a hand-off wrong, or two in conflict, that goes to the project owner with the numbers. It isn't quietly changed.
- **The reference already exists.** Every earlier milestone left a *test assembly* that stands in for part of the engine: `LibrarySoloEngine` ([solo_library_engine.hpp](../../tests/dsp/voice/solo_library_engine.hpp)), `LibraryEngine` ([voice_sources_support.hpp](../../tests/dsp/modulation/voice_sources_support.hpp)), the arpeggiator's harnesses. The engine's first test is that it renders exactly as the assembly does, to the bit, on the assembly's own events. That proves the wiring before any new behaviour is added.
- **The tasks build on each other.** Each task's prototype is built on the previous task's stage-2 engine, so the comparisons of earlier tasks stay in the test suite and must keep passing.

## Step 1 for the engine: where the evidence is

- **The changelog** holds most of it: v3.008's "Sample accurate automation added", v3.050's oversampling options and "better host automation of buttons and option controls".
- **The developer's forum answers** qualify those lines. "Sample accurate automation means that the host automation is sample accurate (if the host supports it)" (2016) turned a feature line into a statement about the host's part.
- **Our framework is evidence too.** What the engine receives depends on what JUCE's wrappers deliver, so read them in `external/JUCE`. In 9.0.5 every wrapper drops automation offsets: VST3 keeps only each queue's last point, AU can't schedule, and AUv3 ignores the event's time. That decides what the plugin must add (M1.9, M1.12). It doesn't change what the engine must do.

## Step 2 for the engine: the prototype

- **One engine with every candidate as a setting**, as for any component ([engine_candidates.hpp](../../tests/dsp/engine/engine_candidates.hpp)). Build it from the library's real classes only: the real allocator and voices, the real ramps, the real output stages. The engine adds no DSP of its own.
- **Its events are a script in absolute samples**, split into host blocks by the harness ([engine_support.hpp](../../tests/dsp/engine/engine_support.hpp)). The same script, converted, drives the assembly, so the two are compared on identical input.
- **A "busy script"** moves every parameter at random samples among random notes, then rests (the long silence the invariants require), then plays a last note. It is the block-size test's input.
- **Include what the framework delivers today as a candidate** (task 1's blockStart). It shows the cost of not doing the work, in the same units as everything else.

## Step 3 for the engine: the measurements

| Question | Measurement | Task 1's |
|---|---|---|
| Is the wiring right? | The candidate against the assembly, to the bit, per patch and host block | Table 1: every sample-accurate candidate to the bit |
| Is it block-independent? | The largest sample difference against the renders in blocks of 4096, over the busy script | Table 2: 0 for every candidate but blockStart (1.9) |
| What does an inexact candidate cost? | Each event's lateness, and the output's difference from the exact render in dB | Table 3: grid32 −23.2 dB; blockStart −17.9 to −2.5 dB |
| Does an order matter? | The same events in each order, the difference per parameter | Table 4: only the filter's response and drive |
| Does a buffer lose anything? | A dense block against a large buffer, with small rooms | Table 5 |
| What does a split cost? | One parameter every N samples on 16 sounding voices, N from 512 down to 1 | Table 6: about 3.5 µs per split |

## Things to watch out for

- **A test can compare inside a ramp.** Task 1's first order test compared a note's first 480 samples with a reference whose cutoff ramp started a sample earlier, so it measured the ramp, not the order. Compare after every ramp in the script has ended, or leave ramped knobs out of an order test: a ramp starts at its sample in either order.
- **An "order matters" test may find that it doesn't.** The voice already takes any change made before its first sample as if it had been set before the note. Only the parts that a note-on resets (the filter, which finishes its crossfade and drive ramp) depend on the order. Measure which parameters differ before writing the test, then test with those.
- **Changes carried across blocks must be carried again.** grid32's prototype carried a change past one block only once, so at a host block of 1 sample a change 31 samples away took effect early. The block-size test at blocks of 1 found it.
- **A benchmark name needs ` x512`** for `tools/bench.sh` to give the per-sample column.
- **Compare CPU rows at one density only.** A parameter that moves also changes what the parts cost (the filter's cost depends on the cutoff).

## Pitfalls

| Pitfall | What went wrong | How it was found | The fix |
|---|---|---|---|
| **A carry that runs out** | grid32's moved changes were carried one block and then applied at the block's end, early. | The prototype's block-size test at blocks of 1 sample. | Carry again while the change is still past the block. |
| **An order test measuring a ramp** | The cutoff's ramp, a sample apart, read as a −17.6 dB "order" difference. | The test failed for the wrong reason; the numbers didn't match table 4. | Order tests use knobs that aren't ramped; compare after ramps end. |

## Checklist (stage 1)

- [ ] The task's hand-offs read in PLAN.md; each is a requirement in the prototype.
- [ ] The prototype on the real classes; the assembly reproduced to the bit.
- [ ] The busy script with a long silence; blocks 1/37/4096; no allocation; the guard at 0.
- [ ] The framework's delivery read in `external/JUCE`, if the task's input comes from the host.
- [ ] The report's tables, the benchmark (three runs, ` x512`), the write-up in its house order.
- [ ] The inventory's §16 questions; PLAN.md's status; the docs index; the baseline; this guide.
