# The host bridge: automation offsets, the tempo and the transport

M1.9 task 3: how what the host knows about time reaches the engine. This page covers:

- **Theory:** how VST3 and AU carry an automation point's sample, what a plugin can do with it, and what a host reports about its tempo and transport.
- **The evidence:** what Sylenth1's sources say (inventory [§17](../reference/sylenth1-features.md#the-host-bridge-what-is-known), HB1–HB4, and EN1) and what JUCE 9.0.5's VST3, AU and AUv3 wrappers do, read in `external/JUCE`.
- **The prototype:** four ways to deliver automation, three ways to send the tempo, three answers to the transport and two to the host's `reset()`, on task 2's plugin, plus a patch to JUCE's wrappers, built and validated.
- **What they measured**, round 1's recommendations, and **the project owner's decision on them**: no patch to JUCE, and the transport not ignored.
- **Round 2:** the ways to the host's offsets that leave JUCE unchanged, the one built (shims in front of JUCE's VST3 and AU entry points, validated and tested end to end through two minimal hosts), a delivery that needs no offsets at all, the transport's events told apart, each with its own rule, **round 2's recommendations**, and the project owner's decision on them.
- **As built:** stage 2, the host bridge in `libs/interop` and `plugin/`, its tests, and what this pushes on.

**Status:** done (2026-12-06). Stage 1 took two rounds: the project owner turned down round 1's patch and its ignored transport the same day, and chose all of round 2's recommendations ([the decision](#the-project-owners-decision-on-round-2-2026-12-06)). Stage 2 built them ([as built](#as-built)).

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
| Delivery | *Round 2:* **blockRamp**: JUCE as it is, a continuous row's change a line across the block (every 32nd absolute sample and the block's last), other rows at offset 0. **blockStart**: JUCE as it is, each changed row at offset 0 (today's plugin). **points**: each point at its offset, as a step. **ramps**: each point, and along a slope every `rampGrid`-th *absolute* sample (32, or 1), on the line from the point before. A row with points in a block takes them; its dirty bit is ignored there. Rows without points (the GUI, MIDI learn) keep the dirty bits at offset 0. |
| Tempo | **none** (today). **everyBlock**: a tempo event at offset 0 of every block that reports one. **onChange**: only when the reported tempo differs from the last sent, and again after `prepare()` and `reset()`. |
| Transport | **ignore**. **notesOffAtStop**: a stop sends CC 123 on all 16 channels. **resetAtJump**: a start, a locate or a loop (a position that doesn't follow from the last block's) calls `Synth::reset()` before the block. *Round 2:* each event its own rule (`Transport`: start, stop, loop, locate), each rule one of **nothing**, **releaseNotes** (CC 123 on every channel), **reset**, **crossfade** (3 ms of what was sounding rendered ahead, the engine reset, that faded out over the new start). A loop is a jump while playing to the host's loop start with the host looping; any other jump while playing is a locate. |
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
- **Round 2, blockRamp:** a host's slope with one point a block, at its end, is the ramps' output to the bit at blocks 37, 512 and 4096; switches, menus and stepped rows are blockStart's to the bit; at blocks of one sample it is the reference, and it allocates nothing.
- **Round 2, the transport's events:** a start, a stop, a loop (to the loop's start, the host looping) and a locate are told apart (2, 1, 1 and 1 in one session) and each rule acts on its own event only; a crossfaded reset is the hard reset plus what was sounding faded out over 144 samples, the hard reset's output to the bit after it and the same before the event; a crossfade allocates nothing.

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
| sparse | blockRamp, grid 32 (round 2: no points) | −32.5 | −20.5 | −11.1 | +0.1 |
| dense | blockRamp, grid 32 (round 2: no points) | −34.1 | −28.3 | −19.8 | −5.2 |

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
| blockRamp, grid 32 (round 2) | 0.144 | 0.646 | 2.139 |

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
| none / sparse / dense | blockRamp, grid 32 (round 2; a second run) | 241.8 / 335.7 / 506.0 | 0 / 5.7 / 36.9 |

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

Round 2 tells the four events apart (a start: stopped to playing; a stop; a loop: a jump while playing, to the loop's start, the host looping; a locate: any other jump while playing) and measures each under each action. Round 1's resetAtJump is reset at start, loop and locate; its notesOffAtStop is releaseNotes at stop.

| Event | Measure | nothing | releaseNotes (CC 123) | reset | crossfade (reset, 3 ms) |
|---|---|---|---|---|---|
| Start, after 1.5 s of other notes | the passage against the same in a fresh instance (dB re the output) | +1.8 | +1.8 | **to the bit** | −70.0 |
| Start, a stopped tail still ringing | peak of the 0.1 s after (dBFS) | −35.1 | −35.1 | silence | −37.0 (its 3 ms fade) |
| Loop, the delay ringing | peak of the 0.1 s after (dBFS) | −20.0 | −20.0 | silence | −22.7 (its fade) |
| Locate, the delay ringing | peak of the 0.1 s after (dBFS) | −20.0 | −20.0 | silence | −22.7 (its fade) |
| Loop or locate | what a reset cuts off | | | −22.3 dBFS in 1 sample | the same over 144 samples |
| Stop, notes the host leaves held | peak of the last 0.25 s (dBFS) | +1.2 | **silence** | silence | silence |
| Stop, a released note's delay ringing | peak of the 0.5 s after (dBFS) | −13.0 | **−13.0** | silence | −14.6 (its fade) |
| The host's `reset()` at 0.5 s, the delay ringing | peak after it (dBFS) | ignore: −18.4 | | deferred: silence | |

- **A reset at a start makes a passage the same whatever played before**, to the bit: `Synth::reset()` restores everything that runs during silence (the effects, the free LFOs, the clock). Without it, the delay's tail and the chorus's phase from before differ by +1.8 dB. A crossfaded reset is the same after its 3 ms (−70 dB over the passage).
- **A reset at a loop or a locate cuts a ringing tail in one sample** (−22.3 dBFS to silence). The crossfade renders 3 ms of what was sounding ahead, resets, and fades that out over the new start: the same cut, without the edge. After the fade the output is the hard reset's to the bit (tested).
- **releaseNotes is the only stop that keeps tails**: held notes go to their release, the delay rings on (−13.0 dBFS). A reset at a stop silences both.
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

## Round 1's recommendations

The project owner turned down 1, 4 and 7 (below); round 2 replaces them.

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

## The project owner's decision on round 1 (2026-12-06)

1. **No patch to JUCE** (recommendations 1 and 4): "Do not patch JUCE, find a different solution."
2. **The transport is not ignored** (recommendation 7): "Do not ignore these - Logic is not the only DAW." Whatever a host does at a start, a stop, a loop or a locate, the plugin answers it itself.

The other recommendations (2, 3, 5, 6, 8, 9) stand, carried into round 2.

## Round 2

### The evidence

**The offsets.** The JUCE forum's sample-accurate automation thread ([forum.juce.com, t/50277](https://forum.juce.com/t/sample-accurate-parameter-automation/50277)) and its feature request ([t/58342](https://forum.juce.com/t/fr-add-sample-accurate-parameters/58342)) arrive at the same three ways: modify JUCE, write one's own wrapper, or use a format whose wrapper keeps them (CLAP, through `clap-juce-extensions`). Nothing in JUCE 9.0.5 hands a plugin a block's points.

**The transport.** What a host does varies, so a plugin that wants one behaviour does it itself:
- Urs Heckmann (u-he) on Hive in Bitwig: "On playback start a reset is performed", so that "reverbs, delays or fading voices" don't leak "into a mix down"; "the things that a plug-in is told on playback start may vary from host to host" ([KVR, 1 April 2024](https://www.kvraudio.com/forum/viewtopic.php?p=8878105)). His test in Logic: Serum, Sylenth and Logic's instruments all reset at a start, cutting held notes.
- The JUCE forum, 2017 ([t/24628](https://forum.juce.com/t/clearing-the-buffer-of-a-delay-reverb-on-playback/24628)): `prepareToPlay()` "is not called at every hit on the play button in the DAW. Some hosts do, some don't"; JUCE's Jules: "You could monitor the play state and clear your stuff when it starts/stop", but "I wouldn't expect effects to suddenly cut off their tail when I start/stop playback"; "When a DAW bounces/renders something, it'll certainly call reset() on the plugin before starting." A 2021 reply clears its effects in `processBlock()` when `isPlaying` turns true.
- The JUCE forum, 2024 ([t/62221](https://forum.juce.com/t/should-stopping-the-transport-generate-an-allnotesoff-midi-message/62221)): a stop sends plugins no note-offs as MIDI there (Tracktion Engine flags it instead).

So: hosts differ on whether they reset at a start (Logic does; others may not, or only before a bounce), none is known to send note-offs at a stop, and nothing in the formats marks a loop or a locate except the position. Sylenth1 itself: HB1–HB4 (inventory §17).

### Ways to the offsets that leave JUCE unchanged

| Way | What it takes | Verdict |
|---|---|---|
| `VST3ClientExtensions::queryIAudioProcessor()` | JUCE's one hook on its VST3 component: the plugin may answer a query for `IAudioProcessor` with its own object. | **Not workable**: the plugin's object is never given JUCE's processor to forward `process()` to, and JUCE asserts in debug whenever both answer the same interface. AU has no such hook. |
| **blockRamp** | Nothing: JUCE's value at the block's start, reached as a line across the block (a VST3 slope's own point is the block's last sample). | Measured (tables 1–3). |
| **Shims in front of JUCE's entry points** | Our own exported entry points (VST3's `GetPluginFactory`, the AU factory the Info.plist names); JUCE's are renamed by a compile definition on the format targets. Ours wrap JUCE's objects and read the points before JUCE does. | **Built, validated, tested end to end** (below). |
| Our own VST3 and AU wrappers | Replacing JUCE's: 4,129 lines for VST3 and 2,698 for AU v2 in 9.0.5, with their editors, state, buses and host quirks. | Not prototyped: the shims reach the offsets for a tenth of the code. |
| CLAP (`clap-juce-extensions`) | A third-party wrapper with sample-accurate events. | Out of scope: a format we don't ship; VST3 and AU unchanged. |

### The shims

Round 2 built them as an experiment in `tests/plugin/shims/`: a script copied the repository, applied a patch (the processor taking the points, the targets taking the shims), built, validated, and ran both hosts. Stage 2 moved them into [plugin/source/shims/](../../plugin/source/shims/) ([as built](#as-built)) and removed the experiment (it stays in the history, at commit 1c9f53f). The line counts below are the experiment's.

- **What the processor sees** ([host_points.hpp](../../plugin/source/shims/host_points.hpp)): one call per point, `hostPoint(index, offset, value, ramp)`, the same as round 1's `automationPoint()`. The processor attaches to the shim creating it from its constructor (JUCE's wrapper constructs it inside the shim's call, on the same thread), and the shim maps the format's parameter IDs to indices as JUCE makes them: `VST3ClientExtensions::convertJuceParameterId()` (public) for VST3, the ID's `hashCode()` with Studio One's bit cleared for AU.
- **VST3** (now [vst3_proxies.hpp](../../plugin/source/shims/vst3_proxies.hpp) and [vst3_shim.cpp](../../plugin/source/shims/vst3_shim.cpp); 458 lines in the experiment): the VST3 target compiles JUCE's wrapper with `GetPluginFactory=juceVst3GetPluginFactory`. Our `GetPluginFactory` returns a factory proxy that forwards everything; for the audio component it returns a proxy for every interface JUCE's component offers the host (`IComponent`, `IAudioProcessor`, `IUnitInfo`, `IConnectionPoint`, `IProcessContextRequirements`), each call forwarded. Its `process()` passes each queue's points (the ramp from the point before, from −1 for the first), then calls JUCE's. A flush (no samples) passes none.
- **AU v2** ([au_shim.cpp](../../plugin/source/shims/au_shim.cpp); 204 lines in the experiment): the AU target compiles JUCE's wrapper with `BrutalisAUFactory=jucePluginBrutalisAUFactory`, so the factory the Info.plist names is ours. It calls `JuceAUFactory` (exported under that fixed name since 2021) and replaces the instance's `Open`, `Close` and `Lookup`: `Lookup` hands back JUCE's methods except `SetParameter` (a point when it has a buffer offset) and `ScheduleParameters` (immediate and ramped events), which pass their events on first. JUCE's AU drops ramped events, so the shim then sets their end value through JUCE's `SetParameter`.

| | VST3 shim | AU shim |
|---|---|---|
| pluginval (strictness 10) / `auval -strict` | **passes** | **passes** |
| A jump (VST3: two points) or a set at offset 200 of a block of 512: where the output first moves | **200** (as built: 0) | **200** for `SetParameter` and an immediate event (as built: 0) |
| At offset 511 | **511** (as built: 0) | — |
| A ramped event over 64 frames from offset 200 | — | reaches the processor (as built: **never**: the output doesn't move) |
| The same render twice | identical | identical |

The experiment's processor takes each point as a step, so the AU ramp lands at its end (264); stage 2 takes points as ramps (round 1's recommendation 2). The shims hand the processor exactly the points round 1's patch did, so tables 1–3's points and ramps rows are theirs.

**What the shims rely on**, none of it a JUCE file: the VST3 standard's entry point name; JUCE's VST3 component offering those five interfaces to the host (one JUCE adds later reaches the host as JUCE's own object, which works but bypasses `process()` only if the host then asks it for `IAudioProcessor`); `JuceAUFactory` and the prefix-named AU factory (both since 2021); JUCE's parameter-ID formulas, which no JUCE release can change without breaking every saved session. **Not yet seen:** the VST3 shim on Linux and Windows (Version CI builds the VST3 there), and real DAWs.

### Round 2's measurements

- **blockRamp** (no points: tables 1–3) is **exact for a host's slope when each block holds one point, at its end** (tested: the ramps' output to the bit at blocks 37, 512 and 4096), and gives switches and menus at the block's start as JUCE does (tested). Everything else is block-start delivery smeared across the block: jumps up to a block early and smeared (sparse: −32.5 to +0.1 dB), dense curves −34.1 to −5.2 dB, block-dependent (2.1 at 4096). It costs what ramps cost.
- **The shims** deliver round 1's points through an unchanged JUCE (above), at the cost of one loop over the block's queues before JUCE's `process()`.
- **The transport's events** are told apart (tested: 2 starts, 1 stop, 1 loop, 1 locate in one session, each rule acting on its own event only), and each action measured (table 5). A crossfade allocates nothing (tested), and renders 3 ms ahead once per event.

### Round 2's recommendations

| # | Question | Recommendation | Why | Alternatives |
|---|---|---|---|---|
| R1 | **Sample-accurate automation** *(choice for the owner)* | **The shims**, VST3 and AU v2, in `plugin/` (they are format glue, product-specific), with the points taken as round 1's recommendation 2 says. | The host's points reach the engine at their samples through an unchanged JUCE: the same output as round 1's patch (tables 1–3), validated by both validators and end to end (above). | **blockRamp**: no hooks at all; exact for drawn lines one point a block, but jumps as JUCE gives them (+0.1 dB at 4096), block-dependent. **blockStart** (as built). |
| R2 | **Keeping the shims** | Their own tests in stage 2: the factory and component proxies against a fake component, the ID mapping against JUCE's, and the two hosts as CTest tests (label `offsets`, the VST3 one on every platform) beside pluginval and auval; `tools/check.sh` runs them. On a JUCE upgrade: the hosts and the validators say whether anything moved. | The rename and the proxies stay as long as these pass. | — |
| R3 | **The transport** *(choice for the owner)* | **Start: reset, crossfaded. Locate: reset, crossfaded. Loop: reset, crossfaded. Stop: release the notes** (CC 123 on every channel), the tails ringing. Read from `AudioPlayHead` once a block, as the tempo is (round 1's 5). | A start the plugin resets itself renders the same in every host, as Logic gives Sylenth1 (Urs) and Hive does on its own; the crossfade removes the cut's edge (−22 dBFS in one sample) and is the hard reset 3 ms later. Every pass of a loop sounds like the first and like a render of it. A stop never leaves a note hanging, whatever the host sends, and leaves the effects' tails, as Jules expects of effects. | **Loop: nothing** (tails run across the loop, as in an arrangement that repeats the section). **Hard resets** (an edge at every event). **Stop: reset** (cuts tails). **A global setting** to turn the resets off (task 4). HB1–HB3 settle Sylenth1's own behaviour on the demo. |
| 2, 3, 5, 6, 8, 9 | | **As round 1**: ramps on an absolute 32-sample grid; points override a row's dirty bit and pass only on a change; the tempo read once a block and sent on change; the in-block tempo as decided; the host's reset honoured on the next block; the demo protocols. | | |

## The project owner's decision on round 2 (2026-12-06)

The project owner chose every recommendation of round 2 ("Do recommended"; Decisions log):
- **Sample-accurate automation (R1): the shims**, VST3 and AU v2, in `plugin/`, JUCE's entry points renamed by compile definitions on the format targets and no JUCE file changed; the points taken as **ramps on an absolute 32-sample grid** (round 1's 2).
- **Keeping the shims (R2): their own tests**: the proxies against a fake component, the ID mapping against JUCE's, and the two offset hosts as CTest tests (label `offsets`) beside pluginval and auval, run by `tools/check.sh`.
- **The transport (R3): start, locate and loop a reset crossfaded over 3 ms; stop releases the notes** (CC 123 on every channel), the tails ringing; read from `AudioPlayHead` once a block.
- **Round 1's 3, 5, 6, 8 and 9 as they were:** a row with points takes them and ignores its dirty bit there, a point passed on only when its host value changes; the tempo read once a block and sent on change, again after `prepareToPlay()` and `reset()`; the in-block tempo as decided (M1.2); the host's reset honoured on the next block; EN1's protocol extended and HB1–HB4 for the demo.

## As built

Stage 2 (2026-12-06) built round 2's decision, with the tests written before the code was compiled. At the decided settings the plugin renders the prototype's output to the bit, through every delivery the prototype measured. All 13 deliberate breaks were caught: no crossfade, no CC 123 at a stop, the tempo not sent, the host's reset ignored, the points at the block's start, points not overriding the dirty bits, points as steps, the grid counted from each block, every value passed, a loop taken for a locate, the VST3 proxy passing no points, the AU shim dropping a ramp's line (caught by `offsets:AU` alone), and AU IDs keeping Studio One's bit.

**In `libs/interop`** (`anoesis::interop`, [host/](../../libs/interop/anoesis_interop/host/)), knowing nothing about Brutalis:
- [automation_timeline.hpp](../../libs/interop/anoesis_interop/host/automation_timeline.hpp): `AutomationTimeline`, the host's points turned into values at samples.
  - `add()` takes a point (`HostPoint`: the row, its offset in the next block, its value, and its ramp: the samples since the point before it). `build(n)` gives the block's changes in sample order (`TimedValue`: offset, row, value).
  - A point with a ramp of more than one sample ends a line from the row's value `ramp` samples earlier (at −1 at the earliest). The line is sampled every 32nd sample counted from `prepare()`, an absolute grid, so how the host splits its blocks moves nothing. A point past the block gives the line's value at the block's last sample, where the next block's line starts. An offset outside the block is clamped into it.
  - Only bitwise changes are passed on. A row with points ignores everything else that reached it in that block (round 1's 3).
  - Storage is fixed before the audio thread runs: the points (4096 in the plugin) at construction, and the values along lines (rows × (block ÷ 32 + 2), at most 65,536) in `prepare()`. Past either, `dropped()` counts what was lost. A row whose points don't fit drops all of them for that block, and takes the caller's value at the block's start.
  - `skip(n)` moves the grid on for a block that isn't rendered (bypassed, or with fewer than two channels).
- [transport_reader.hpp](../../libs/interop/anoesis_interop/host/transport_reader.hpp): `TransportReader`, the host's time once a block.
  - `position()` reads the play head.
  - `read()` gives the block's `TransportEvents`. A start or a stop is a change in "playing". While playing, a jump is when the time isn't where the last block ended. A jump to within half a sample of the loop's start, while looping, is a loop; any other jump is a locate.
  - `tempo()` gives the tempo when it differs, bitwise, from the last one sent, or when none has been sent. `forgetTempo()` makes the next block send it again, after the engine's reset put it back to 120 BPM.

**In `plugin/`**:
- [plugin_processor.hpp](../../plugin/source/plugin_processor.hpp): each block, in order:
  1. the host's `reset()`, deferred from whatever thread called it to here: the engine reset and a running fade dropped;
  2. the transport. A start, a loop or a locate captures the fade, then resets the engine. A stop sends CC 123 on all 16 channels at sample 0. The tempo goes out at sample 0;
  3. the rows changed without points, at sample 0;
  4. the timeline's values at their samples, with the MIDI between them (a parameter before a note at the same sample);
  5. the fade mixed in.

  `hostPoint()` is what the shims call; the processor attaches to the shim creating it from its constructor. `tempoEvents()`, `droppedPoints()`, `resets()` and `transportCounts()` are for tests. `Options::pointCapacity` sets the timeline's size (4096).
- [reset_fade.hpp](../../plugin/source/reset_fade.hpp): `ResetFade`, the crossfaded reset. `prepareToPlay()` allocates 3 ms of buffer.
  - `capture()` renders the engine 3 ms ahead, with no new input, just before the reset.
  - `mix()` adds that render over the new sound with a gain falling linearly, (1 − (i + ½)/length), in the prototype's expression, so Apple Clang's fused multiply-add rounds the same.
  - An event inside a running fade carries the rest of the first fade on with the second. The prototype drops it (below).
- [shims/](../../plugin/source/shims/): the shims, with a [.clang-tidy](../../plugin/source/shims/.clang-tidy) that turns off five checks a C interface can't meet, each with its reason.
  - [host_points.hpp](../../plugin/source/shims/host_points.hpp): `PointSink`, which the processor implements, and `Shim`, which maps each format's parameter IDs to rows. `vst3ParameterId()` is JUCE's public `convertJuceParameterId()`; `auParameterId()` is the ID's `hashCode()` with bit 31 cleared, as JUCE's AU wrapper makes it. `creatingShim()` is the shim whose factory call is running on this thread.
  - [vst3_proxies.hpp](../../plugin/source/shims/vst3_proxies.hpp) and [vst3_shim.cpp](../../plugin/source/shims/vst3_shim.cpp): the factory proxy and the component proxy, header-only so the tests can put them in front of a fake. Our `GetPluginFactory` wraps JUCE's.
  - [instance_registry.hpp](../../plugin/source/shims/instance_registry.hpp) and [au_shim.cpp](../../plugin/source/shims/au_shim.cpp): the AU's instances and their shims, in 128 lock-free slots (an instance past them runs without points). The AU shim wraps `JuceAUFactory` and replaces `Open`, `Close` and `Lookup`. Its `ScheduleParameters` passes a ramp as its start (when it begins in this render) and its end, with the duration as the ramp; a ramp resent with a negative start passes only its end.
  - [plugin/CMakeLists.txt](../../plugin/CMakeLists.txt) renames JUCE's entry points on the format targets (`GetPluginFactory=juceVst3GetPluginFactory`, `BrutalisAUFactory=jucePluginBrutalisAUFactory`). It sets `AU_EXPORT_PREFIX` to `BrutalisAU` explicitly, so the shim and the offset host share the factory's name.

**The tests.**
- [tests/interop/host_bridge_test.cpp](../../tests/interop/host_bridge_test.cpp) (`[host-bridge]`, 6 cases):
  - the timeline: points at their samples, only changes, in order, AU's out-of-order events, clamping;
  - the line on the absolute grid, across `skip()` and across two blocks;
  - overflow, and no allocation once prepared (220 rows, 4096 points);
  - the reader's four events, and its tempo rules.
- [tests/plugin/host_bridge_test.cpp](../../tests/plugin/host_bridge_test.cpp) (`[host-bridge]`, 7 cases):
  - **the plugin is the prototype at the decided settings, to the bit**, sparse and dense automation at host blocks 1, 37, 512 and 4096, and a session with every transport event, a tempo change and a host reset at 37, 512 and 4096;
  - the transport's counts, no hung note after a stop with the tails ringing, and no step at a loop;
  - the host's reset from another thread while the plugin renders;
  - no allocation on the audio thread under dense points, a tempo changing every block, and loops, stops and starts (each a crossfaded reset or released notes);
  - a row whose points don't fit;
  - the shims' IDs against JUCE's formulas, unique, and for every row in `getParameters()`'s order;
  - attaching only to the shim creating the processor, on its own thread.
- [tests/plugin/vst3_proxies_test.cpp](../../tests/plugin/vst3_proxies_test.cpp) (`[host-bridge]`): the proxies in front of a fake factory and component. Only the audio class is wrapped, and every call reaches the component. Interfaces the component lacks stay absent. `process()` passes each queue's points (their offsets, and the ramps from the point before) before the component's own `process()`, and a flush passes none. The references balance.
- [tests/plugin/hosts/](../../tests/plugin/hosts/): the two offset hosts as CTest tests, label `offsets`, run by `tools/check.sh` beside pluginval and auval ([plugin-validation.md](../development/plugin-validation.md#the-offset-hosts)).
  - `offsets:VST3` loads the built VST3 as a host does on each platform. It checks that a jump at offset 0, 200 and 511 of a block first moves the output at that sample.
  - `offsets:AU` registers the built AU in-process. It checks `SetParameter` and an immediate event at 0 and 200, and a ramp from 200 first moving the output at 224, the grid's first sample on its line.
  - Each host also checks that the same render twice is identical.
- [bridge_candidates_test.cpp](../../tests/plugin/bridge_candidates_test.cpp): the prototype stays in `tests/plugin/` as the reference. Its test that JUCE's delivery is the plugin now renders the plugin without points (a format with no shim, such as the standalone), with the decided transport.

**One difference from the prototype.** When a second event comes during a fade (the session's locate 100 samples after a start), the prototype drops the first fade's remainder, and the plugin carries it on. The comparison checks every sample up to the second event and after both fades end (144 samples at 48 kHz).

**Not yet seen:** the VST3 shim and its host on Linux and Windows (Version CI builds and runs them at the next `vX.Y.0`); real DAWs; an AU ramp spanning two renders end to end (the timeline's half is tested).

## What this pushes on

- **Task 4 (the state):** the seed and the oversampling settings are restored before the first block; the deferred reset sends the tempo again; whether the transport's resets get a global setting.
- **Task 5 (MIDI):** a CC that moves a knob is a point at its offset (as `JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS` gives VST3's MIDI CCs), through the same timeline as automation.
- **A JUCE upgrade:** the offset hosts, the proxies' test and the validators say whether the shims still hold: JUCE's entry points' names, the interfaces its VST3 component offers, and its parameter-ID formulas.
- **M1.12:** pluginval, `auval -strict` and the offset hosts on every build; Steinberg's validator.
- **The demo:** EN1's protocol extended, and HB1–HB4.

## References

- Steinberg, VST 3 SDK: `pluginterfaces/vst/ivstparameterchanges.h` (`IParamValueQueue`: a queue as a piecewise-linear curve, implicit points, jumps as two points), `ivstprocesscontext.h`.
- Apple, Audio Unit SDK: `AUBase::ScheduleParameter`, `AudioUnitParameterEvent` (immediate and ramped events); `AURenderEvent` for AUv3.
- JUCE 9.0.5: `juce_audio_plugin_client_VST3.cpp` (`processParameterChanges`, `process`, `setProcessing`, `getPosition`), `juce_audio_plugin_client_AU_1.mm` (`CanScheduleParameters`, `SetParameter`, `Render`, `Reset`, `ScopedPlayHead`), `juce_audio_plugin_client_AUv3.mm` (`processEvents`, `getPosition`, `reset`), `juce_AudioProcessorPlayer.cpp`, `juce_VST3ClientExtensions.h`.
- U. Heckmann, KVR, ["Hive 2, VST3, Bitwig 5.1.x, DAW Transport Start Kills Playing Notes"](https://www.kvraudio.com/forum/viewtopic.php?p=8878105), 1 April 2024.
- JUCE forum: ["Sample accurate parameter automation?"](https://forum.juce.com/t/sample-accurate-parameter-automation/50277), ["FR: add sample accurate parameters"](https://forum.juce.com/t/fr-add-sample-accurate-parameters/58342), ["Clearing the buffer of a delay/reverb on playback?"](https://forum.juce.com/t/clearing-the-buffer-of-a-delay-reverb-on-playback/24628) (2017–2021), ["Should stopping the transport generate an AllNotesOff MIDI message?"](https://forum.juce.com/t/should-stopping-the-transport-generate-an-allnotesoff-midi-message/62221) (2024).
- Apple, Audio Unit SDK: `AudioComponentPlugInInterface` (`Open`, `Close`, `Lookup`), `AudioComponentRegister` (the AU host's in-process registration).
- [engine-events.md](../dsp/engine-events.md) (M1.8: the engine's events, JUCE's dropped offsets, table 3), [tempo-sync.md](../dsp/tempo-sync.md) (M1.2: rate only, `HostTempo`), [arpeggiator-clock.md](../dsp/arpeggiator-clock.md) (M1.6: the ramp's lag), [parameters.md](parameters.md) and [parameter-table.md](parameter-table.md) (tasks 1 and 2).
