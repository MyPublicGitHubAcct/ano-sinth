# How to integrate a decided part into the engine

The engine (M1.8) wires parts that were already decided and built: the voices, the modulation state, the arpeggiator, the effects, the output stages. Integration has its own questions: how events reach each part at their samples, in what order, through which fixed buffers, and how to prove that the assembled whole renders exactly as the parts did on their own. This guide is the engine-specific part of the process. Read [the common process](component-process.md) first; this guide doesn't repeat it.

Begun 2026-12-03 from M1.8 task 1 ([engine-events.md](../dsp/engine-events.md)): its stage 1, and its stage 2, which built `dsp::engine::Synth`. Task 2's stage 1 ([engine-midi.md](../dsp/engine-midi.md), MIDI in) added to it the same day. Each later task adds to it.

## What is different about integration

- **The parts are decided.** Their hand-offs (PLAN.md, M1.8, under each task) are requirements, not candidates. A stage 1 here prototypes only what lies *between* the parts: the event loop, the order, the buffers, the grids. If it finds a hand-off wrong, or two in conflict, that goes to the project owner with the numbers. It isn't quietly changed.
- **The reference already exists.** Every earlier milestone left a *test assembly* that stands in for part of the engine: `LibrarySoloEngine` ([solo_library_engine.hpp](../../tests/dsp/voice/solo_library_engine.hpp)), `LibraryEngine` ([voice_sources_support.hpp](../../tests/dsp/modulation/voice_sources_support.hpp)), the arpeggiator's harnesses. The engine's first test is that it renders exactly as the assembly does, to the bit, on the assembly's own events. That proves the wiring before any new behaviour is added.
- **The tasks build on each other.** Each task's prototype is built on the previous task's stage-2 engine, so the comparisons of earlier tasks stay in the test suite and must keep passing.

## Step 1 for the engine: where the evidence is

- **The changelog** holds most of it: v3.008's "Sample accurate automation added", v3.050's oversampling options and "better host automation of buttons and option controls".
- **The developer's forum answers** qualify those lines. "Sample accurate automation means that the host automation is sample accurate (if the host supports it)" (2016) turned a feature line into a statement about the host's part.
- **Our framework is evidence too.** What the engine receives depends on what JUCE's wrappers deliver, so read them in `external/JUCE`. In 9.0.5 every wrapper drops automation offsets: VST3 keeps only each queue's last point, AU can't schedule, and AUv3 ignores the event's time. That decides what the plugin must add (M1.9, M1.12). It doesn't change what the engine must do.
- **Bug reports are evidence of behaviour.** For MIDI (task 2), the manual says nothing about channels or the mode messages, but a 2007 thread on notes hanging after a stop, and the developer's fix ("sent to the wrong midi channel"), say that CC 123 ends notes and suggest that notes carried their channel. Search the forums for what went *wrong*: a fix describes what the right behaviour was meant to be.
- **Read the framework's MIDI path as well as its parameter path.** JUCE 9.0.5's VST3 wrapper keeps every point of an emulated CC's queue (unlike a parameter's), and rounds a float velocity to 7 bits, so a very soft note-on arrives at velocity 0.

## Step 2 for the engine: the prototype

- **One engine with every candidate as a setting**, as for any component ([engine_candidates.hpp](../../tests/dsp/engine/engine_candidates.hpp)). Build it from the library's real classes only: the real allocator and voices, the real ramps, the real output stages. The engine adds no DSP of its own.
- **Its events are a script in absolute samples**, split into host blocks by the harness ([engine_support.hpp](../../tests/dsp/engine/engine_support.hpp)). The same script, converted, drives the assembly, so the two are compared on identical input.
- **A "busy script"** moves every parameter at random samples among random notes, then rests (the long silence the invariants require), then plays a last note. It is the block-size test's input.
- **Include what the framework delivers today as a candidate** (task 1's blockStart, task 2's tempo at the block's start). It shows the cost of not doing the work, in the same units as everything else.
- **Build on the library, not on copies.** Task 2's prototype owns task 1's `Synth` and the library's `ArpRouter`; what it prototypes is only the code between them (the MIDI translation, the router's pieces, the merge).
- **Emulate an input the library doesn't have yet with the inputs it does.** The router can't take All Notes Off until stage 2, so the prototype sends what the decided rule amounts to: each held key's release, the pedal up, the switch off and on, the pedal down again. Stage 2 adds the real input and tests it against the emulation, so the emulation is a second, independent statement of the rule.
- **Make the busy script dense enough to matter, and print how much it did.** Task 2's first script reached the allocator with 5 note-ons; a block-independence result over it proved little. The report now prints the script's counts (inputs, the allocator's events, note-ons, Step Velocity values) under table 2.

## Step 3 for the engine: the measurements

| Question | Measurement | Task 1's |
|---|---|---|
| Is the wiring right? | The candidate against the assembly, to the bit, per patch and host block | Table 1: every sample-accurate candidate to the bit |
| Is it block-independent? | The largest sample difference against the renders in blocks of 4096, over the busy script | Table 2: 0 for every candidate but blockStart (1.9) |
| What does an inexact candidate cost? | Each event's lateness, and the output's difference from the exact render in dB | Table 3: grid32 −23.2 dB; blockStart −17.9 to −2.5 dB |
| Does an order matter? | The same events in each order, the difference per parameter | Table 4: only the filter's response and drive |
| Does a buffer lose anything? | A dense block against a large buffer, with small rooms | Table 5 |
| What does a split cost? | One parameter every N samples on 16 sounding voices, N from 512 down to 1 | Table 6: about 3.5 µs per split |

Task 2 adds a question of its own: **what does each wrong rule do to a listener?** One scenario per rule, measured in what is heard afterwards: a key lost (table 3, the switch after a key), notes ended early or held late (table 5, two channels on one key), a stop that leaves notes sounding or clicks (table 6), every voice hung (table 7, velocity 0), a ramp's lag (table 8). A rule that differs only by a fraction of a dB is a detail; one that hangs notes is a requirement.

## Step 4 for the engine: building it

The common process's step 4 holds (test first, an inert stub, bit for bit the prototype at host blocks 1/37/4096). What the engine adds:
- **Drive the library with the prototype's own scripts.** The library's events are a different type (`dsp::engine::EngineEvent`); convert the prototype's (task 1's `toLibrary()` in [synth_test.cpp](../../tests/dsp/engine/synth_test.cpp)) and keep the enums in the same order, with `static_assert`s and a test that moves every parameter, so a misordered enumerator can't pass.
- **Write the library's tests from the decision, not from the prototype's tests,** then require the prototype to pass them too. Task 1's decision said "parameters before notes at one sample"; the prototype's tests had only checked it with the parameters listed first. The library's test listed the note first, and the prototype failed it (below).
- **A test that compares the library with itself also checks that something is heard.** Against a `process()` that only clears, "chunks give the same output" and "`reset()` gives a fresh engine's output" pass: silence equals silence. Each such case requires the output's energy.
- **The library's own flags are stricter than the tests'.** `libs/dsp` compiles with `-Wdouble-promotion`; a header-only template first instantiated by a library source (task 1: `Voice<>` and `VoiceAllocator`, in `synth.cpp`) can fail there although every test compiled it. Fix the template (an explicit conversion changes no output) and say so in the write-up.
- **Re-run the stage-1 report after fixing the prototype,** and diff its tables, to show what the fix moved (task 1: nothing).

## Things to watch out for

- **A test can compare inside a ramp.** Task 1's first order test compared a note's first 480 samples with a reference whose cutoff ramp started a sample earlier, so it measured the ramp, not the order. Compare after every ramp in the script has ended, or leave ramped knobs out of an order test: a ramp starts at its sample in either order.
- **An "order matters" test may find that it doesn't.** The voice already takes any change made before its first sample as if it had been set before the note. Only the parts that a note-on resets (the filter, which finishes its crossfade and drive ramp) depend on the order. Measure which parameters differ before writing the test, then test with those.
- **Changes carried across blocks must be carried again.** grid32's prototype carried a change past one block only once, so at a host block of 1 sample a change 31 samples away took effect early. The block-size test at blocks of 1 found it.
- **An order rule must hold whatever the list's order, inside a piece too.** A walk that gathers the notes up to the next split can carry a note into the piece *before* a parameter listed after it at the same sample. Test every order rule with the events listed both ways, at a host block that puts the sample inside a piece (37) and one that puts it at a block's start (1).
- **A benchmark name needs ` x512`** for `tools/bench.sh` to give the per-sample column.
- **Compare CPU rows at one density only.** A parameter that moves also changes what the parts cost (the filter's cost depends on the cutoff).
- **Measure outside the release.** Task 2's first stop table measured the level just after the stop, inside every rule's release, so every rule looked alike. Measure where the rules differ: 0.6–0.8 s after a stop, past a 0.3 s release.
- **Compare against the same history.** "Is the next note in tune?" must compare with a render that had the same notes before it, without the one difference (the bend), not with a fresh engine: a pad's earlier notes still ring.
- **Keep a test's events off the block starts.** Tempo points every 64 samples fell on every block start at blocks of 64 and 512, so "at the block's start" and "at its sample" were the same. Points every 100 samples show the difference.
- **A scenario must not test something else.** Two parts on two channels, each overlapping itself, end notes early under every rule; the table then measured the parts, not the channels. Each part must never overlap itself.

## Pitfalls

| Pitfall | What went wrong | How it was found | The fix |
|---|---|---|---|
| **A carry that runs out** | grid32's moved changes were carried one block and then applied at the block's end, early. | The prototype's block-size test at blocks of 1 sample. | Carry again while the change is still past the block. |
| **Parameters first only at a piece's start** | The prototype's decided walk carried a note listed before a parameter at its sample into the piece before, so the note went first; with Filter Response or Drive, the output depended on the host's blocks. | The library's order test, written from the decision, listed the note first; the prototype failed it at blocks of 37 and 4096 and passed at 1. | A piece ends at any sample where a knob it splits on changes, so every event there is handled at the next piece's start, parameters first. |
| **A stub that passes by silence** | Self-comparisons (chunks, `reset()`, an empty block) pass when the output is silent. | Planned for: the inert-stub run. | Each such case also requires the output's energy; all 9 cases fail against the stub. |
| **A template first instantiated under the library's flags** | `Voice<>::prepare()` passed a `float` rate to a `double` parameter; `-Wdouble-promotion` (library only) failed the build. | Building `synth.cpp`. | An explicit `static_cast<double>`: the same conversion. |
| **A busy script too thin** (task 2) | 337 inputs on paper; 5 note-ons reached the allocator, so the block-independence test covered almost nothing. | Printing the allocator's events under table 2. | Weighted the keys heavily, kept the switch on, shortened the arpeggiator's steps; 42 note-ons, 132 events, 81 Step Velocity values. |
| **A measurement window inside the release** (task 2) | Every stop rule measured alike. | Table 6 didn't separate rules that must differ (pedal honoured against not). | The window moved past the release. |
| **Test events on the block grid** (task 2) | The block-start tempo showed no error. | Table 8 printed 0 for both rules at blocks of 64 and 512. | Tempo points every 100 samples. |
| **A state nothing reads yet, set at the wrong time** (task 2) | The prototype's unsplit Step Velocity set each value at its call's start; it recorded the value's own sample, and the tests compared the records, so all passed. | Building the decided mode from the prototype's code, which didn't say what it claimed. | Set at its own sample; a test compares the ramp's state at every block's end with the split mode's. Test the state itself, not a log of what was meant. |
| **A deliberate break the suite must catch** (task 2) | — | The tempo forced to the block's start, then the switch's "on" dropped: each failed several cases. | Kept as the check that the tests can fail. |
| **Insert-before reverses a pair** (task 2) | The prototype put each switch before the inputs already listed at its sample; a second switch at that sample went before the first. | Writing stage 2's rule down ("the switches first, in the list's order") and checking the prototype against it. No script had two switches at one sample. | Two lists, the switches and the rest, merged by sample. A test has two switches at one sample, both ways round. |
| **A prototype that can't say a setting** (task 2) | Setting Time forced Sync on, so the prototype couldn't render Sync off at all. | Listing the library's `Param`s against the prototype's controls. | Time (synced), Time in ms and Sync as separate controls, in both; the busy script's full variant moves all three. |
| **A buffer sized for one channel** (task 2) | `ArpRouter`'s per-sample room (4 × 128 events) was sized for one channel's keys; per-channel notes can exceed it at one sample. | The Synth's room test, written with 1,500 keys at one sample, counted 2,952 drops inside the router. | Recorded (no controller sends 512 notes at one sample); the test spreads its keys over six samples. When a decision multiplies what a buffer holds (here by 16 channels), recheck every buffer downstream. |
| **An inert stub that silences the reference too** (task 2) | The prototype is built on the library's `Synth`, so stubbing `process()` silences both sides of every bit-for-bit comparison. | The red run: the comparisons passed, and only the checks that the output is heard failed. | Every case also checks that what it compares is heard (energy above a floor) or differs from a render it must not equal, so it still fails. |
| **A break left in by a killed run** (task 2) | Stopping the break script mid-run skipped its restore, leaving a break in `synth.cpp`. | A diff against a saved copy before restarting. | Keep a copy of every file a break script edits, and diff against it after any interrupted run. |
| **Only the channel everything defaults to** (task 2, per channel) | Making something per channel, a test that plays on channel 0 can't tell "every channel's" from "channel 0's". `setImmediately()`'s switch reaching only router 0, and all 16 routers seeded alike, passed every case. | Deliberate breaks of the per-channel code. | Every per-channel thing tested on a channel other than 0: the switch with keys on channel 3, a random mode on channels 0 and 5 against routers seeded per channel. |
| **"Only its own" with no other to touch** (task 2, per channel) | "A channel's pedal-up releases only its notes" was tested with one pedal down; no other channel's note was sustained, so releasing every channel's looked the same. | A break releasing every channel's sustained notes passed. | Two pedals down at once, each lifted in turn; in Mono Legato, both channels' pedals down. To show that a rule touches only its own, put the others where touching them would show. |
| **A default that equals the tested rate** (task 2, per channel) | A `PitchBend` left unprepared ramps over 240 samples, which is 5 ms at 48 kHz, where every test ran. | A break preparing only channel 0's bend passed. | Channel 9's bend renders as channel 0's at 96 kHz. Test what `prepare()` sets at a rate other than its default. |
| **A relabel test that passes before the code** (task 2, per channel) | "The busy script on channel 7 renders as on channel 0" passed against the omni build: the arpeggiator's notes come out on channel 0 either way, and with the switch on there were no others. | Running the new cases before the code. | A variant without the switch, so the keys' own notes carry channel 7. |
| **An event given to the piece before the split** (task 3) | A piece ended at a knob's sample, but a note at the same sample, listed before the knob, went into the earlier piece. | Block size 1 differed from 4,096, on one seed of six. A test that dropped events until the failure vanished found the pair. | Find the next splitting sample first; every event at that sample waits for the next piece. |
| **Values that aren't sorted** (task 3) | The routers return Step Velocity's values channel by channel. Splitting at them in that order applied a later channel's early values late. | Block independence failed on two seeds of six, both with a Step Velocity route and keys on two channels. | Merge by sample before splitting. Run several seeds: one seed passed. |
| **"While a route reads it" forgot the crossfade** (task 3) | A removed route is still read for up to 20 ms, while the voices crossfade off it. | A candidate that split only while the patch had a route was block-dependent on 3 seeds of 6. | Keep splitting until every voice has finished its crossfades. |
| **A comparison that can't hear the difference** (task 3) | A preset sent piecemeal matched one sent whole, to the bit: its later routes were inaudible (a volume already at its top, a bypassed filter, a wheel at 0). | The result was too good, so each change was checked to be heard on its own. | Use routes that are audible, and check that the reference differs from no change at all. |
| **A value set early that nobody can hear** (task 3) | A controller set ahead of its sample reads correctly unless an older ramp is still moving, so tests with sparse events passed with the splits broken. | Deliberate breaks of the split rule survived. | Send each value while the one before still ramps. |
| **Events off the voice's grid** (task 3) | A bound taken from a segment's start alone was wrong only for a ramp that starts exactly on a grid point. | A deliberate break survived three versions of the test. | Put some events on the note's own grid points (its note-on plus multiples of 32). |
| **A repeated case that cancels itself** (task 3) | Eight retriggers in one script; one that met a grid point cleared the flag for good and hid the fault in the rest. | The break survived. | One occurrence per render. |
| **A route to a silent part** (task 3) | `reset()` keeping the wheel passed, because the wheel's route went to part B, which was silent. | The break survived. | Route to a part that sounds. |
| **A level measured through the effect under test** (task 4) | The click of a step on Distortion Amount read +6 dB: the harmonics of the louder distortion, not a click. | The smooth candidate "clicked" too. | Measure a modulation's click on a linear effect (the phaser), and include a row with no route. |
| **Denormals on in the effect's tests, off in the engine** (task 4) | The phaser reached exact rest in its own tests and never in the engine. | A time-to-rest table, effect by effect. | Test a decay to exact 0 inside a `ScopedFlushDenormals`, as the engine runs it, and without. |
| **A candidate that never ran** (task 4) | Two skip candidates matched the reference to the bit, because the phaser kept the chain awake. | Counting the samples skipped: 0. | Count how often a candidate's path is taken, next to its result. |
| **A flag set before the old value was read** (task 4) | A change to the prototype marked a controller as gliding, then read where it stood, through the new mark. | Two busy scripts of nine differed from the library, at every host block alike. | A difference that is the same at every host block is a rule, not a split. Shrink the script until a few events are left, then print both sides' values. |
| **A block longer than the prototype was prepared for** (task 4) | The `Synth` processes it in chunks; the prototype doesn't. | A `setImmediately()` comparison failed, and each effect alone passed. | Keep the reference's host block at or below its `maxBlockSize`. |
| **A hypothesis nobody checked again** (task 5) | F10 had the filter at the host's rate. The developer had said otherwise in a post that the first search missed, and M1.3 was decided on it. | A search summary paraphrased the post without its source, so the thread was read until it turned up. | When a task builds on a hypothesis in the inventory, search for it again first, and read the post itself. |
| **A fix that only works in a linear world** (task 5) | Noise N times too weak in the band was made √N louder. The filter then saturated. | The level through a driven filter. | Test a level fix through the saturating part that follows. |
| **An older prototype with its own copy of a changed part** (task 5) | M1.5's prototype drew its own noise, so it no longer matched the library at 96 kHz. | The whole suite, not the task's own tests. | Search `tests/` for copies of a part before changing it. |
| **A level test through an open filter** (task 5) | Held noise is softer in the top octave, and the test read that as a wrong level. | The levels differed more at high factors. | Measure the level in a band where the design promises it. |
| **A break that hangs** (task 5) | With a route's change left at the host's rate, the engine never finished its block. | The break script stood still. | Give every break's test run a timeout, and count a timeout as caught. |
| **An order test measuring a ramp** | The cutoff's ramp, a sample apart, read as a −17.6 dB "order" difference. | The test failed for the wrong reason; the numbers didn't match table 4. | Order tests use knobs that aren't ramped; compare after ramps end. |

## Checklist (stage 1)

- [ ] The task's hand-offs read in PLAN.md; each is a requirement in the prototype.
- [ ] The prototype on the real classes; the assembly reproduced to the bit.
- [ ] The busy script with a long silence; blocks 1/37/4096; no allocation; the guard at 0.
- [ ] The framework's delivery read in `external/JUCE`, if the task's input comes from the host.
- [ ] The report's tables, the benchmark (three runs, ` x512`), the write-up in its house order.
- [ ] Each rule's cost to a listener measured in its own scenario, with windows outside the releases and events off the block grid.
- [ ] A library input not yet built emulated with existing inputs, and the emulation kept for stage 2's test.
- [ ] The inventory's §16 questions; PLAN.md's status; the docs index; the baseline; this guide.

## Checklist (stage 2)

- [ ] The prototype's `Settings{}` is the decision; the decision commit says so.
- [ ] Each decided rule written down before the library, and the prototype checked against it (task 2 found three flaws that way, before any test).
- [ ] The tests written from the decision (each rule both ways round), with the prototype's scripts converted; the prototype passes them too, or its flaw is fixed and the report re-run.
- [ ] Every case fails against an inert `process()`; self-comparisons check the output is heard.
- [ ] Bit for bit the prototype at 1/37/4096 and three rates, every parameter, the assembly; no allocation, the guard at 0; the undecided candidates told apart.
- [ ] The header in `public_headers.cpp`, the source in `libs/dsp/CMakeLists.txt`; the library's flags pass.
- [ ] The library's CPU beside the prototype's (three runs); the write-up's As built; PLAN.md's status; the baseline; this guide.
