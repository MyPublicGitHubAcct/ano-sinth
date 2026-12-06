# The host bridge: automation offsets, the tempo and the transport

M1.9 task 3: how what the host knows about time reaches the engine. This page covers:

- **Theory:** how VST3 and AU carry an automation point's sample, what a plugin can do with it, and what a host reports about its tempo and transport.
- **The evidence:** what Sylenth1's sources say (inventory [§17](../reference/sylenth1-features.md#the-host-bridge-what-is-known), HB1–HB4, and EN1) and what JUCE 9.0.5's VST3, AU and AUv3 wrappers do, read in `external/JUCE`.
- **The prototype:** four ways to deliver automation, three ways to send the tempo, three answers to the transport and two to the host's `reset()`, on task 2's plugin, plus a patch to JUCE's wrappers, built and validated.
- **What they measured**, the **recommendations** for the project owner, and what this pushes on.

**Status:** stage 1 done (2026-12-06), waiting for the project owner's decision.

## Theory

### An automation point and its sample

A host's automation lane is a curve over time. Each block, the host tells the plugin what the curve does inside the block, and the formats differ in how:

- **VST3** passes, for each parameter that moves, a **queue of points**, each a value at a sample offset. The spec (`ivstparameterchanges.h`) reads the queue as a piecewise-linear curve: every point is the end of a straight line from the point before it, the first from an implicit point at offset −1 holding the last value. While a slope runs over several blocks, the host sends one point per block, at the block's last sample. A flat stretch sends nothing after the block it starts in. A **jump** is two points, the old value and then the new one at the next sample.
- **AU (v2)** passes parameter events through `AudioUnitScheduleParameters`, before the render: an **immediate** event (a value from a buffer offset) or a **ramp** (a start offset, a length, a start and an end value). A plugin that says it can't schedule (`CanScheduleParameters()` false) gets its immediate events applied at once, with the offset ignored, and **its ramp events dropped** (`AUBase::ScheduleParameter`).
- **AUv3** passes render events with the audio: `AURenderEventParameter` (a value at `eventSampleTime`) and `AURenderEventParameterRamp` (to a value over `rampDurationSampleFrames`).

So all three formats can say *where* in the block a value applies. A plugin can then take each point:

| Reading | What reaches the engine | Exact for |
|---|---|---|
| **Block start** | each parameter's last value, at the block's first sample | nothing but blocks of one sample |
| **Points** | every point at its offset, as a step | jumps (and AU's immediate events) |
| **Ramps** | the line between points: an event at each point and at fixed samples along a slope | jumps and the host's lines, to the grid's resolution |

The engine is sample-accurate already (M1.8, [engine-events.md](../dsp/engine-events.md)): every event takes effect at its sample, and every knob ramps over 10 ms from it. What reaches it is the question.

### The host's time

Once per block the host reports its tempo, its position and whether it plays (VST3's `ProcessContext`, AU's host callbacks, JUCE's `AudioPlayHead`). Nothing inside the block: a ramping tempo is seen as a staircase, and a loop or a locate as a position that doesn't follow on ([tempo-sync.md](../dsp/tempo-sync.md#how-a-host-describes-time)). M1.2 and M1.6 decided that synced parameters and the arpeggiator follow the **tempo** and never the position, so a stop, a start, a loop or a locate changes nothing they do.

That leaves two things the transport can mean to a synth:
- **Tails and held notes.** When playback starts, whatever is still sounding (a delay, a reverb, a release) leaks into what is played next, and into a mixdown. A host may reset the plugin itself (VST3's `setProcessing(false)`, AU's `AudioUnitReset`); a plugin may also reset on its own when it sees a start or a jump.
- **Notes a host leaves held** at a stop, if it sends no note-offs.

## The evidence

### Sylenth1

In the inventory ([§17, The host bridge](../reference/sylenth1-features.md#the-host-bridge-what-is-known); EN1 in §16):
- **v3.008** (2015): "Sample accurate automation added", "if the host supports it" (the developer, 2016). **v3.067** fixed an AU automation issue.
- **The tempo, not the position:** "Sylenth1 locks to host tempo, but not to song position" (the developer, 2017); v3.040 fixed an "Arpeggiator host tempo sync problem".
- **A start in Logic resets it:** Urs Heckmann (u-he) tried "Serum, Sylenth and Logic instruments in Logic, and all of them reset on playback start. Notes that are held are cut off" (KVR, 2024). A third party's quick test in one host, and in Logic the host resets its AUs at a start: it says what Logic does to Sylenth1, not whether Sylenth1 resets on its own in other hosts (HB1).
- **Nothing found** on what a stop does to held notes or to tails, or on how finely automation is followed (HB2–HB4, EN1's protocol).

### JUCE 9.0.5

Read in `external/JUCE` (tag 9.0.5, `modules/juce_audio_plugin_client/`):

| | VST3 | AU (v2) | AUv3 | Standalone |
|---|---|---|---|---|
| **Automation** | `processParameterChanges()` takes **each queue's last point** and calls `setValueNotifyingHost()` before `processBlock()`; the offsets and the other points are dropped. Only the MIDI-CC parameters keep theirs. | `CanScheduleParameters()` is **false**: immediate events are set at once (`SetParameter` receives the offset and ignores it) and **ramp events are dropped**. | `processEvents()` sets each event's value at once, **ignoring `eventSampleTime`**; a ramp's end value is set at its start. | none |
| **Tempo and transport** | `getPosition()` copies the host's `ProcessContext` (tempo, playing, sample and PPQ position, loop), valid per its flags. | `getPosition()` **calls the host** (`CallHostBeatAndTempo`, `…MusicalTimeLocation`, `…TransportState`) each time, valid only inside the render. | the host's musical-context and transport-state blocks, each call. | `AudioProcessorPlayer`'s play head: a sample count and host time; **no tempo, never playing**. |
| **The host's reset** | `setProcessing(false)` calls `AudioProcessor::reset()`; `setActive(true)` calls `prepareToPlay()`. A `process()` with no samples flushes parameters only. | `Reset()` calls `AudioProcessor::reset()`. | `reset` clears the wrapper's own MIDI and **doesn't reach the processor**. | — |

Two more facts the prototype rests on:
- **A plugin can't reach the points without changing JUCE.** The VST3 extension `VST3ClientExtensions::queryIAudioProcessor()` can supply an interface *instead of* JUCE's (with a debug assertion), but has no way to forward to JUCE's `process()`. AU has no extension point in the render.
- **`brutalis::PluginProcessor` doesn't override `reset()`**, so today a host's reset does nothing.

## The prototype

In `tests/plugin/`, on task 2's plugin: its table, `EngineOutputs`, `EngineFeed` and `ParameterBinding` ([bridge_candidates.hpp](../../tests/plugin/bridge_candidates.hpp)).

**The host model** sends automation as the VST3 spec defines its queues (`queuePoints()`: breakpoints, a point at the block's last sample along a slope, a jump as two points), sets each parameter to its last point as JUCE's wrappers do, reports the tempo at each block's start and the transport through an `AudioPlayHead`, ends a block at every transport change and host reset, and calls `reset()` where the session says.

**The patch** ([juce-sample-accurate.patch](../../tests/plugin/juce-sample-accurate.patch), against 9.0.5) adds one virtual to `juce::AudioProcessor`, `automationPoint(parameterIndex, sampleOffset, value, rampSamples)`: from `sampleOffset` the parameter holds `value`, reached linearly over the `rampSamples` before it (0: a step). The default does nothing, and the wrappers still set every parameter to its last value as before. VST3 passes every queue point (the ramp from the point before it, none for a flush with no samples); AU v2 says it can schedule and passes its event list in `Render()` (a ramp as its start and its end); AUv3 passes each event's time and ramp. In the prototype the host model calls `automationPoint()` as the patched wrappers would.

**The candidates** (`Settings`):

| Axis | Candidates |
|---|---|
| Delivery | **blockStart**: JUCE as it is, each changed row at offset 0 (today's plugin). **points**: each point at its offset, as a step. **ramps**: each point, and along a slope every `rampGrid`-th *absolute* sample (32, or 1), on the line from the point before. A row with points in a block takes them; its dirty bit is ignored there. Rows without points (the GUI, MIDI learn) keep the dirty bits at offset 0. |
| Tempo | **none** (today). **everyBlock**: a tempo event at offset 0 of every block that reports one. **onChange**: only when the reported tempo differs from the last sent, and again after `prepare()` and `reset()`. |
| Transport | **ignore**. **notesOffAtStop**: a stop sends CC 123 on all 16 channels. **resetAtJump**: a start, a locate or a loop (a position that doesn't follow from the last block's) calls `Synth::reset()` before the block. |
| Host reset | **ignore** (today). **deferred**: `reset()` sets an atomic flag; the next block resets the engine before it renders. |

**The reference** (`renderExact()`) is the `Synth` alone, given each lane's value at every sample where an output changes and the tempo at every sample where it changes, as events at those samples.

**The sessions:** *sparse*, a held chord with 40 jumps over ten rows (Cutoff, Resonance below self-oscillation, Main Volume, Osc A1 Volume and Pan, Mix A, LFO 1 Gain, Filter A Type, Osc A1 Invert, Amp Sustain); *dense*, the same chord with Cutoff A as a 3 Hz sine drawn as lines every 256 samples, Main Volume as a 1/32 gate at 128 BPM and Osc A1 Pan as one ramp over the render.

Tests ([bridge_candidates_test.cpp](../../tests/plugin/bridge_candidates_test.cpp), `[bridge]`) and the report ([bridge_report.cpp](../../tests/plugin/bridge_report.cpp)):

```sh
cmake --build --preset relwithdebinfo --target brutalis_plugin_tests
build/relwithdebinfo/tests/plugin/brutalis_plugin_tests_artefacts/RelWithDebInfo/brutalis_plugin_tests "[bridge-report]"
```

## What they measured

Apple M-series, macOS, Apple Clang, `relwithdebinfo`, 48 kHz.

### Correctness (the tests)

- **The host model sends what the VST3 spec defines**: nothing while flat, the slope's start and the block's last sample, a jump as two points, and the lines between the points are the curve to 10⁻⁶ at blocks 1, 37 and 512.
- **blockStart is the plugin as built, to the bit**, at host blocks 1, 37 and 4096 (the dense session with the chorus on).
- **At host blocks of one sample every delivery is the reference, to the bit**, sparse and dense.
- **points and ramps are the reference to the bit for jumps at every block size** (37, 512, 4096); blockStart is not.
- **ramps on every sample follow the host's lines** within −100 dB at every block size.
- **A row with no points still reaches the engine at its block's start**, in every delivery.
- **Nothing allocates** in `automationPoint()` and `processBlock()`, every delivery, dense automation; no point dropped.
- **The tempo:** onChange and everyBlock render the same to the bit, steady and through a ramp; none leaves the engine at 120 BPM; a host reporting no tempo leaves 120; a report of 0 keeps the last tempo; after a host reset onChange sends the tempo again.
- **The transport:** a start, a locate and a loop are jumps and a block that follows on is not (3 resets in a session with all three); a stop releases notes the host leaves held only with notesOffAtStop; a deferred host reset silences the engine from the next block.

### Table 1: the output against exact delivery (dB re the output), 1 s

| Automation | Delivery | Host block 64 | 256 | 512 | 4096 |
|---|---|---|---|---|---|
| sparse | blockStart (JUCE 9.0.5) | −29.3 | −24.1 | −12.1 | +0.3 |
| sparse | points | to the bit | to the bit | to the bit | to the bit |
| sparse | ramps, grid 32 | to the bit | to the bit | to the bit | to the bit |
| sparse | ramps, grid 1 | to the bit | to the bit | to the bit | to the bit |
| dense | blockStart (JUCE 9.0.5) | −29.7 | −15.5 | −11.5 | −2.7 |
| dense | points | −55.9 | −43.5 | −43.4 | −25.0 |
| dense | ramps, grid 32 | −62.3 | −62.1 | −62.1 | −62.0 |
| dense | ramps, grid 1 | −140.1 | −140.9 | −142.7 | −143.5 |

- **JUCE's delivery moves every change up to a block early.** At 4096 the error is as loud as the output (+0.3 dB): a switch such as Invert moved by 85 ms doubles the signal there. This matches M1.8's table 3 (−17.9 to −2.5 dB on its busy script).
- **Points are exact for jumps**, but a slope's one point per block becomes a staircase: −25 dB at 4096.
- **Ramps on a 32-sample grid are −62 dB from exact whatever the block**: a line sampled every 32 samples through the knobs' 10 ms ramps. On every sample they are exact to rounding.

### Table 2: the same session in host blocks of 1, 37, 512 and 4096 (dense): the largest sample difference

| Delivery | 37 | 512 | 4096 |
|---|---|---|---|
| blockStart | 0.138 | 1.823 | 3.009 |
| points | 0.0108 | 0.0830 | 0.289 |
| ramps, grid 32 | 0.0070 | 0.0098 | 0.0098 |
| ramps, grid 1 | 0.000002 | 0.000002 | 0 |

Only ramps keep the output (nearly) independent of the host's blocks: the host's points on a slope fall at block ends, and the line between them doesn't depend on where those are. Grid 32's 0.01 is the grid against the point at a block's last sample.

### Table 3: the audio thread's cost, blocks of 512 (median of 15 runs)

| Automation | Delivery | µs a block | Parameter events a block |
|---|---|---|---|
| none | any | 240.6–242.6 | 0 |
| sparse | blockStart | 326.2 | 0.3 |
| sparse | points / ramps 32 / ramps 1 | 327.1 / 326.9 / 328.8 | 0.4 |
| dense | blockStart | 475.3 | 2.2 |
| dense | points | 478.7 | 4.2 |
| dense | ramps, grid 32 | 505.1 | 34.2 |
| dense | ramps, grid 1 | 1,249.0 | 1,024.2 |

With no automation the bridge costs nothing measurable. Moving knobs costs the engine (240 → 475 µs, any delivery: its ramps and splits). Of the bridge's own cost, ramps on a 32-sample grid add 6% under dense automation (one event per row every 32 samples) and nothing under sparse; ramps on every sample add 163% (an event per row per sample, each splitting the voices, M1.8's measurement).

### Table 4: the tempo (the arpeggiator synced, the held chord)

| Host tempo | Candidate | Tempo events a second, blocks 64 / 512 / 4096 | Against the tempo at every sample (dB), 64 / 512 / 4096 |
|---|---|---|---|
| steady 90 BPM | none (today) | 0 | +2.6 / +2.6 / +2.6 |
| steady 90 BPM | onChange | 0.5 / 0.5 / 0.5 (one in the 2 s) | to the bit |
| steady 90 BPM | everyBlock | 750 / 94 / 12 | to the bit |
| ramp 120 → 160 over 2 s | none (today) | 0 | +2.1 |
| ramp 120 → 160 over 2 s | onChange, everyBlock (identical) | 750 / 94 / 12 | −10.4 / +1.2 / +2.6 |

**Table 4b: the arpeggiator's onsets through a ramp 120 → 160 BPM over 6 s, against the tempo at every sample**

| Host block | Onsets | Late, mean (ms) | Largest (ms) |
|---|---|---|---|
| 64 | 55 of 55 | 0.09 | 0.17 |
| 512 | 55 of 55 | 0.74 | 1.31 |
| 4096 | 55 of 55 | 5.91 | 10.42 |

- **Today's plugin plays every synced thing at 120 BPM**, whatever the host says.
- **onChange and everyBlock are the same to the bit**, onChange with one event where everyBlock sends 94 a second.
- **A ramp lags by its staircase**, as M1.6 measured on the clock alone (S10: 1.33 ms at 512, 10.6 at 4096); through the whole plugin, 1.31 and 10.42. The dB in table 4 are the arpeggio's notes a few ms off, which a difference counts in full. The lag is the decided rate-only model's cost (M1.2), not the bridge's.

### Table 5: the transport, host blocks of 512 (chorus and delay on, Feedback 60%, where it matters)

| Case | Measure | ignore | notesOffAtStop | resetAtJump |
|---|---|---|---|---|
| A passage played from a start after 1.5 s of other notes, against the same in a fresh instance | dB re the output | +1.8 | +1.8 | **to the bit** |
| A loop to the start while the delay rings | peak of the 0.1 s after the loop point (dBFS) | −20.0 | −20.0 | silence |
| | the largest step at the loop point (dBFS) | −56.5 | −56.5 | −22.4 |
| A stop with notes the host leaves held | peak of the last 0.25 s (dBFS) | +1.2 | silence | +1.2 |
| The host's `reset()` at 0.5 s, the delay ringing | peak after it (dBFS) | ignore: −18.4 | | deferred: silence |

- **A reset at a start makes a passage the same whatever played before**, to the bit: `Synth::reset()` restores everything that runs during silence (the effects, the free LFOs, the clock). Without it, the delay's tail and the chorus's phase from before differ by +1.8 dB.
- **A reset at a loop cuts the ringing delay in one sample**: a −20 dBFS tail to silence, a step as large as the signal's own edges. Without it the tail runs across the loop.
- **Today a host's reset does nothing**: the tail runs on at −18.4 dBFS.

### The patch

| | |
|---|---|
| Size | 4 files, 70 lines added, 5 changed (the hook 16; VST3 23; AU 30; AUv3 6) |
| Upkeep | applies unchanged to **every JUCE release from 7.0.12 (April 2024) to 9.0.5 (November 2026)**, 23 releases; only 9.0.0's move of `juce_AudioProcessor.h` to `juce_audio_processors_headless` changed a path. It fails on 7.0.0, before JUCE reorganised the wrapper files. The three functions it touches changed 1–4 times in 7.0.0–9.0.5 (`git log -L`), and the three wrapper files 22–34 times in 8.0.0–9.0.5. |
| Build | the VST3, AU and Standalone build against the patched JUCE with **no warnings** under our flags (Apple Clang holds JUCE's headers to them) |
| Validation | **pluginval at strictness 10 and `auval -strict` pass**; auval's "ramped parameter scheduling" check and its `AudioUnitScheduleParameter` render now go through the patched path |
| Not tested | a host sending offsets to the real VST3 or AU binary (pluginval and JUCE's own host send offset 0); stage 2 would add one through a minimal VST3 host |

### What the build found

- **A row's default isn't always on the host's grid.** Mix A's 10 / 1.5 doesn't survive 0–1 and back, so when a host sends Mix A's default value again the engine's Mix moves by one rounding (−146 to −166 dB). The prototype passes a point on only when its host value changes; the plugin as built sends whatever the binding marks.
- **`Synth::prepare()` and `reset()` put the tempo back to 120 BPM**, and the arpeggiator's and effects' with it, so a tempo sent only on change must be sent again after either.
- **JUCE's AU v2 drops ramp events today**, so a host that automates an AU with ramps never moves the parameter.
- **A VST3 flush** (`process()` with no samples) carries parameter changes for no block. The first draft of the patch passed its points on, and they would have landed in the next block at stale offsets. The patch now passes points only when there are samples.
- **The patch's line endings:** JUCE's VST3 wrapper is CRLF, and the repository's `* text=auto eol=lf` would have normalised the patch until it no longer applied. `.gitattributes` now keeps `*.patch` byte for byte.

## Recommendations

| # | Question | Recommendation | Why | Alternatives |
|---|---|---|---|---|
| 1 | **Sample-accurate automation** *(choice for the owner)* | **Patch JUCE's wrappers** with the prototype's hook (VST3 and AU v2; the AUv3 hunk only if AUv3 ever becomes a format). | v3.008's sample-accurate automation is in Part 1's target (CLAUDE.md), and JUCE 9.0.5 can't deliver it: block-start delivery is −29 dB from exact at 64 and as loud as the output at 4096 (table 1), and depends on the host's blocks (table 2). The patch is 70 lines, has applied unchanged to every release for 2½ years, builds clean and passes both validators. | **Block-start delivery** (JUCE as is): no upkeep, but no parity with v3.008, and automation moves by up to a block. |
| 2 | **How a point is taken** | **Ramps on an absolute 32-sample grid**: an event at each point, and along a VST3 slope or an AU ramp every 32nd absolute sample on the line. | Exact for jumps; −62 dB on dense curves at every block size and within 0.01 of block-independent; +6% only while a curve moves. 32 samples is the engine's modulation grid (M1.5). | **Every sample** (−140 dB, +163% under dense automation); **points as steps** (a staircase on slopes, −25 dB at 4096, block-dependent). |
| 3 | **Points and the dirty bits** | A row with points in a block takes them and ignores its dirty bit there; every other change (GUI, the host's editor, MIDI learn) keeps the dirty bits at offset 0. **A point is passed on only when its host value changes.** | The points carry the same values with their times; rows without points have no time to give. The check keeps the engine's values where a resent default would move them. | — |
| 4 | **Keeping the patch** *(choice for the owner, if 1 is chosen)* | **A tracked patch file** (`cmake/patches/`), which CMake applies to the pinned submodule at configure time when it isn't applied yet (`git apply --check`, both ways). `tools/check.sh` and Version CI check that the submodule's only change is the patch. Upgrading JUCE: reverse the patch, move the tag, apply it again, fix what conflicts. | The submodule stays pinned to a JUCE release tag, and the change is one reviewable file. | **A fork of JUCE** with a tag per patched release (one more repository, and the no-branches rule to respect); **a copy of JUCE in each build directory**, patched there (106 MB per build). |
| 5 | **The tempo** | **`AudioPlayHead::getPosition()` once a block**, at the start of `processBlock()`; **a tempo event at offset 0 when it changes** (bitwise), and again after `prepareToPlay()` and `reset()`. No tempo reported: nothing sent (120 BPM stays, S13). A report of 0 or NaN goes to the engine, whose `HostTempo` ignores it. | Same output as every block (table 4) with one event instead of 94 a second; AU's `getPosition()` calls the host three times, so once is the limit. | everyBlock. |
| 6 | **A tempo that changes inside a block** | **As decided** (M1.2, M1.6): the block's start tempo, held. No correction from the position. | Hosts report one tempo a block. The lag is 1.3 ms at 512 after a 6 s ramp (table 4b), the decided model's known cost (S10). | Note-anchored correction (M1.2's measured alternative). |
| 7 | **The transport** *(choice for the owner)* | **Ignore it**: no reset at a start, a loop or a locate, and no notes-off at a stop. | Tails run across a loop as on hardware, and the developer's "not to song position" says Sylenth1 doesn't read it. Logic's own reset at a start (recommendation 8) gives what Urs saw there. Hosts send note-offs for the notes they play; a notes-off at every stop would also cut a chord held on a keyboard. | **resetAtJump**: renders from a start are the same to the bit whatever came before (table 5), but every loop cuts the delay and reverb in one sample. **notesOffAtStop**: rescues notes a broken host leaves held. HB1–HB3 settle it on the demo. |
| 8 | **The host's `reset()`** | **Honour it, deferred**: `reset()` sets an atomic flag, and the next `processBlock()` calls `Synth::reset()` before it renders (and sends the tempo again). | Today it does nothing (a −18.4 dBFS tail runs on). VST3 calls it at `setProcessing(false)`, AU at `Reset` (Logic at a playback start); `reset()` may come on another thread, so the audio thread does the reset itself. | Reset in `reset()` itself (a data race when a host calls it during a render). |
| 9 | **EN1 and the new questions** | The demo protocols in the inventory: EN1's, extended to dense automation (a 1/32 gate on Main Volume and a drawn Cutoff curve at buffers 64 and 2048, against the lane), and HB1–HB4. | They settle 1, 2 and 7 against Sylenth1 itself. | — |

## What this pushes on

- **Stage 2, if the patch is chosen:** the patch file and its CMake step, applied on every platform (Version CI builds the VST3 on Linux and Windows); `PluginProcessor::automationPoint()` with a fixed point buffer (a block's points, dropped and counted past it); AU v2 ramps that start before the block (`startBufferOffset` < 0) or end after it, carried to the next block; an end-to-end test through the built VST3 with a minimal host that sends offsets.
- **Task 4 (the state):** the seed and the oversampling settings are restored before the first block; the deferred reset sends the tempo again.
- **Task 5 (MIDI):** a CC that moves a knob is a point at its offset (as `JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS` gives VST3's MIDI CCs), through the same path as automation.
- **M1.12:** pluginval and `auval -strict` on the patched build at every task's end; the end-to-end offset test in each format.
- **CLAUDE.md**, if the patch is chosen: JUCE is "pinned to the latest 9.x release tag, with one tracked patch".

## References

- Steinberg, VST 3 SDK: `pluginterfaces/vst/ivstparameterchanges.h` (`IParamValueQueue`: a queue as a piecewise-linear curve, implicit points, jumps as two points), `ivstprocesscontext.h`.
- Apple, Audio Unit SDK: `AUBase::ScheduleParameter`, `AudioUnitParameterEvent` (immediate and ramped events); `AURenderEvent` for AUv3.
- JUCE 9.0.5: `juce_audio_plugin_client_VST3.cpp` (`processParameterChanges`, `process`, `setProcessing`, `getPosition`), `juce_audio_plugin_client_AU_1.mm` (`CanScheduleParameters`, `SetParameter`, `Render`, `Reset`, `ScopedPlayHead`), `juce_audio_plugin_client_AUv3.mm` (`processEvents`, `getPosition`, `reset`), `juce_AudioProcessorPlayer.cpp`, `juce_VST3ClientExtensions.h`.
- U. Heckmann, KVR, ["Hive 2, VST3, Bitwig 5.1.x, DAW Transport Start Kills Playing Notes"](https://www.kvraudio.com/forum/viewtopic.php?p=8878105), 1 April 2024.
- [engine-events.md](../dsp/engine-events.md) (M1.8: the engine's events, JUCE's dropped offsets, table 3), [tempo-sync.md](../dsp/tempo-sync.md) (M1.2: rate only, `HostTempo`), [arpeggiator-clock.md](../dsp/arpeggiator-clock.md) (M1.6: the ramp's lag), [parameters.md](parameters.md) and [parameter-table.md](parameter-table.md) (tasks 1 and 2).
