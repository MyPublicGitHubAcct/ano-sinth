# The engine's frame: events, the block split, the mixer and the output stages

M1.8 task 1. The frame is the engine without MIDI routing, modulation or effects: the real `VoiceAllocator` over 16 `dsp::Voice`s, the global ramps the voices read, every other voice knob, then `MainVolume`, `StereoPeakMeter` and `OutputGuard`, driven by one list of events at samples. This page covers:
- sample-accurate events in a block-based processor, and the ways to make them so;
- what Sylenth1 promises (v3.008) and what JUCE 9.0.5's plugin wrappers deliver;
- the prototype and its candidates;
- what they measured, and the recommendations.

**Status:** done (2026-12-03). Stage 1 measured the candidates; the project owner chose every recommendation ([the decision](#the-decision)); stage 2 built `dsp::engine::Synth` ([as built](#as-built)).

## Theory

### Blocks and events

A host hands a plugin audio in blocks: 32 to 4096 samples, and the size can change from one call to the next. Inside a block, things happen at samples: a key is pressed at sample 117, an automation point moves Cutoff at sample 300. A **sample-accurate** processor makes each event take effect at its sample, whatever the block it arrives in. Its output is then a function of the events and their times alone, never of the host's blocks.

Three things break that:
- **Applying an event at the block's start.** The event moves by up to a block, so the output changes with the block size.
- **Holding an event to a grid counted from the block's start.** The same, by up to a grid step.
- **Anything that runs "to the end of the block"** (a fade, a ramp, a skip), which then depends on where the block ends. Every earlier milestone hit this one (component-process.md, pitfalls).

### Three ways to be sample-accurate

1. **Split the block at every event.** Process up to the event's sample, apply the event, process on. It is exact, and it reuses every component as it is, since each already takes any block length. Its cost is the per-call overhead of every stage that is split, paid once per event. Dense automation (an event every few samples) multiplies it.
2. **Render the controls into per-block buffers.** Each ramp's values for the whole block are written to an array first, and the processors read the array at each sample. No split is needed for a ramped knob. But a knob that isn't a ramp (a waveform, an envelope time, a filter type) still needs a split. The readers must also be written for buffers: the voice reads its ramps through `LinearSmoother::valueAfter()`, so this would change `dsp::Voice`.
3. **Split only the stages an event touches.** A Main Volume change concerns only the output stage, so the voices can render the whole block. It is method 1 applied per stage.

Holding events to a fixed grid of 32 samples counted in **absolute** samples is block-independent but not sample-accurate: each change is up to 31 samples late. It is the global modulation's rate (M1.5), not the automation's.

### Events at the same sample

When a parameter changes at a note-on's sample, one of them has to come first. The convention in sequencers and in the plugin formats is that a parameter's value at time *t* is the value for everything at *t*, notes included. A preset change and a note at the same sample then play the note with the new preset.

### A fixed buffer

The allocator takes its notes as a span with offsets inside the piece it renders, so the engine copies each piece's notes into a buffer with rebased offsets. The buffer is fixed at `prepare()`. When it fills there are two choices: drop the rest and count them (as `ArpRouter` does with its output), or end the allocator's call at the note that didn't fit and continue. The allocator's output doesn't depend on its calls, so the second choice is exact.

## Sylenth1: what is known

The inventory's [§16, The engine's events](../reference/sylenth1-features.md#the-engines-events-what-is-known) (EN1–EN3):
- **v3.008** (12 Nov 2015): "Sample accurate automation added" and "Clicks and pops during automation issue fixed".
- **The developer** (KVR, 28 Nov 2016), asked whether that meant audio-rate LFOs: "The LFO's already do modulate at audio rate!" and "Sample accurate automation means that the host automation is sample accurate (if the host supports it)."
- **v3.050:** "better host automation of buttons and option controls". **v3.067:** an AU automation issue fixed.

Reading: since v3.008, a host automation point takes effect at its sample, in hosts that send sample offsets. Switches and menus are automated like knobs. Whether a step is then ramped is E8's question (the knobs' 10 ms ramps, decided in M1.2–M1.7).

### What JUCE 9.0.5 delivers

Read in `external/JUCE` (9.0.5):
- **VST3:** `processParameterChanges()` takes only the **last point** of each parameter's queue (`getPoint(numPoints - 1)`) and sets the parameter before `processBlock()`. The point's sample offset is dropped. Only the parameters JUCE creates to carry MIDI CCs (`JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS`, on by default) keep their offsets, as MIDI messages.
- **AU (v2):** `CanScheduleParameters()` returns false, so the host applies parameter events before the render.
- **AUv3:** `AURenderEventParameter` and `AURenderEventParameterRamp` set the parameter at once, ignoring `eventSampleTime`.
- **MIDI** keeps its sample offsets in all three.

JUCE's forum agrees ("Sample accurate parameter automation?", 2022–2024; a feature request for sample-accurate parameter events in `processBlock`, 2023). So **through JUCE's parameter path, every automation point reaches the engine at a block's start.** The engine can still be sample-accurate: it takes events at samples, and anything that sends them (the tests, the render tool, R1, MIDI) gets them at their samples. But the plugin needs its own path to give the host's offsets to the engine. That is a hand-off to M1.9 and M1.12 (below).

## The prototype

[engine_candidates.hpp](../../tests/dsp/engine/engine_candidates.hpp): one engine, `EngineCandidate`, with every candidate as a setting. It is the frame as the stage-2 engine would be: the real `VoiceAllocator<Voice<>, 16>`, ten global `LinearSmoother`s (Cutoff A/B, Resonance A/B, the Filter Control's two, Mix A/B) and `PartSolo`'s two, Keytrack as a value, every other voice knob a setter on all 16 voices, then `MainVolume`, `StereoPeakMeter` and `OutputGuard`. `Param` lists 34 parameters in library units, each with a part or slot index.

| Axis | Candidates (the default first) |
|---|---|
| **Split** | everyEvent (the voices' call and the output stage end at every parameter event); perStage (an event splits only the stages it touches: Main Volume doesn't split the voices); grid32 (each change waits for the next absolute multiple of 32 samples); blockStart (each change at its block's start: what JUCE's wrappers deliver) |
| **The order at one sample** | parametersFirst; notesFirst; listOrder |
| **The note buffer** | splitWhenFull (a full buffer ends the allocator's call there); dropWhenFull (the rest dropped and counted) |
| **The events' form** | one sorted list into `process()`; the caller splits its block and calls `set()` and `render()` between the pieces |

Fixed in every candidate: notes are at their samples; the clock is a 64-bit sample count from `reset()`; a host block longer than `prepare()` announced is processed in chunks of that size; `ScopedFlushDenormals` opens `process()`; nothing allocates after `prepare()`; `setImmediately()` sets a parameter with no ramp (a restored session).

[engine_support.hpp](../../tests/dsp/engine/engine_support.hpp) renders it, and the assembly it must reproduce, `LibrarySoloEngine` ([solo_library_engine.hpp](../../tests/dsp/voice/solo_library_engine.hpp)), from one script in absolute samples, split into host blocks.

Its tests ([engine_candidates_test.cpp](../../tests/dsp/engine/engine_candidates_test.cpp), `[engine]`):
- everyEvent and perStage are `LibrarySoloEngine` to the bit on three patches at host blocks 1, 37 and 4096, with no allocation and the guard at 0;
- every sample-accurate candidate, in every order, is the same at host blocks 1, 37 and 4096 over a script that moves every parameter among random notes and then rests for 0.75 s; blockStart isn't;
- a host block longer than prepared is processed in chunks, unchanged;
- perStage and the caller-split form are everyEvent to the bit;
- grid32 is everyEvent with each change moved to the next multiple of 32;
- with parametersFirst a note starts with the parameters at its sample; notesFirst differs, and listOrder follows the list;
- a full note buffer splits the call with nothing lost, or drops and counts;
- `reset()` gives a fresh engine's output, with the knobs kept.

## What they measured

[engine_report.cpp](../../tests/dsp/engine/engine_report.cpp) prints tables 1–5 in 3 s (relwithdebinfo, `"[engine-report]"`).

**Table 1: the frame against LibrarySoloEngine (the assembly's script: notes, Mix, Solo, Part select, slot Volume and Pan), 48 kHz, 0.5 s**

| Patch | Candidate | Host block 1 | 37 | 4096 |
|---|---|---|---|---|
| init | everyEvent | to the bit | to the bit | to the bit |
| init | perStage | to the bit | to the bit | to the bit |
| init | grid32 | -37.5 | -37.5 | -37.5 |
| init | blockStart | to the bit | -35.5 | -3.3 |
| two parts | everyEvent | to the bit | to the bit | to the bit |
| two parts | perStage | to the bit | to the bit | to the bit |
| two parts | grid32 | -39.9 | -39.9 | -39.9 |
| two parts | blockStart | to the bit | -35.8 | -5.3 |
| pad | everyEvent | to the bit | to the bit | to the bit |
| pad | perStage | to the bit | to the bit | to the bit |
| pad | grid32 | -38.0 | -38.0 | -38.0 |
| pad | blockStart | to the bit | -35.9 | -2.0 |

- **everyEvent and perStage are the assembly to the bit**, on every patch at every host block. The frame adds `MainVolume` at unity, the meter and the guard, and none of them changes a sample.
- **grid32 is 37.5–39.9 dB from it at every block size**: block-independent, but every change is late.
- **blockStart is the assembly only at a block of 1 sample.** At 4096 the difference is −2.0 to −5.3 dB: the events have moved by up to a block.

**Table 2: the output against the same events in host blocks of 4096 (pad patch, every parameter moving at random among random notes, then 0.75 s with no event and a last note), 48 kHz, 1.5 s: the largest sample difference**

| Candidate | Order | Host block 1 | 37 | 512 |
|---|---|---|---|---|
| everyEvent | parametersFirst | 0 | 0 | 0 |
| everyEvent | notesFirst | 0 | 0 | 0 |
| everyEvent | listOrder | 0 | 0 | 0 |
| perStage | parametersFirst | 0 | 0 | 0 |
| perStage | notesFirst | 0 | 0 | 0 |
| perStage | listOrder | 0 | 0 | 0 |
| grid32 | parametersFirst | 0 | 0 | 0 |
| grid32 | notesFirst | 0 | 0 | 0 |
| grid32 | listOrder | 0 | 0 | 0 |
| blockStart | parametersFirst | 1.9 | 1.8 | 1.6 |

- **Every sample-accurate candidate, in every order, is the same at every block size**, through every parameter moving and the long silence. So is grid32, whose grid is absolute.
- **blockStart's output changes with the host's blocks by up to 1.9** (full scale is 1).

**Table 3: the changes late against their samples, and the output against everyEvent's (the busy script of table 2, its 0.75 s of events), 48 kHz**

| Candidate | Host block | Mean lateness (samples) | Largest | Output difference (dB re the output) |
|---|---|---|---|---|
| grid32 | 512 | 15.4 late | 31 | -23.2 |
| blockStart | 64 | 34.0 early | 63 | -17.9 |
| blockStart | 256 | 120.3 early | 252 | -12.0 |
| blockStart | 512 | 234.5 early | 507 | -10.6 |
| blockStart | 4096 | 2078.9 early | 4082 | -2.5 |

- **grid32** moves each change 15.4 samples late on average (at most 31), and the output differs by −23.2 dB from the exact one.
- **blockStart** moves each change about half a block early: the error grows with the block, from −17.9 dB at 64 to −2.5 dB at 4096. This is what JUCE's parameter path gives the engine today.

**Table 4: a parameter changed at a note-on's sample: notesFirst against parametersFirst (pad patch, one note from silence at 1000; the difference over the note's first 10 and 100 ms, dB re parametersFirst's)**

| Parameter | Change | First 10 ms | First 100 ms |
|---|---|---|---|
| Amp attack A | 0.05 → 0.2 s | identical | identical |
| Amp sustain A | 0.7 → 0.2 | identical | identical |
| Osc A1 waveform | saw → triangle | identical | identical |
| Osc A1 volume | 1 → 0.3 | identical | identical |
| Osc A1 pan | 0 → -1 | identical | identical |
| Osc A1 voices | 4 → 8 | identical | identical |
| Osc A1 detune | 0.3 → 0.9 | identical | identical |
| Osc A1 octave | 0 → +1 | identical | identical |
| Osc A1 phase | 0 → 180° | identical | identical |
| Filter A response | LP24 → HP12 | -8.5 | -30.6 |
| Filter A drive | 1 → 4 | -9.5 | -28.9 |
| Cutoff A | 2 → 8 | identical | identical |
| Mix A | 10 → 3 | identical | identical |
| Master tune | 440 → 466.16 Hz | identical | identical |

- **Only filter A's response and drive depend on the order**, by −8.5 and −9.5 dB over the note's first 10 ms. A note-on from silence starts the filter from rest, which finishes its 10 ms response crossfade and its drive ramp. With parametersFirst the new value is then in place from the note's first sample. With notesFirst the note starts on the old value and ramps to the new one.
- **Every other parameter is the same in either order.** The voice already takes a change made before its first sample as if it had been set before the note: an attack, a sustain, the waveform, Volume, Pan, the voice count, Detune, the octave and the phase. A ramped knob starts its ramp at its sample either way.

**Table 5: a block of 4096 with 3003 note events (an on and an off every 2 samples, 3 at one sample), against a buffer of 8192**

| Room per allocator call | Rule | Dropped | Output |
|---|---|---|---|
| 2 | splitWhenFull | 0 | to the bit |
| 2 | dropWhenFull | 3001 | 0.0 |
| 64 | splitWhenFull | 0 | to the bit |
| 64 | dropWhenFull | 2939 | 0.0 |
| 256 | splitWhenFull | 0 | to the bit |
| 256 | dropWhenFull | 2747 | 0.0 |
| 2048 | splitWhenFull | 0 | to the bit |
| 2048 | dropWhenFull | 955 | 0.0 |

- **splitWhenFull loses nothing at any room**, even 2 notes per call with 3 at one sample, and matches the reference to the bit: the allocator's output doesn't depend on its calls.
- **dropWhenFull drops the notes past the room**: 955 of 3003 at a room of 2048.

## CPU

[engine_benchmark.cpp](../../tests/dsp/benchmarks/engine_benchmark.cpp): 16 voices of the init saw hold a chord at 48 kHz in stereo blocks of 512, while one parameter moves every N samples between two values. The median of three runs (`tools/bench.sh "[engine]"`), Apple M1 Ultra (virtual), Apple Clang 21, relwithdebinfo. % of a core is the stereo block's time against its 10.67 ms.

**Table 6: the cost of splitting at events**

| Engine and events | µs / block | ns / sample | % of a core |
|---|---:|---:|---:|
| The assembly (LibrarySoloEngine), no events | 1,046.0 | 2,043 | 9.81 |
| The frame, no events | 1,049.2 | 2,049 | 9.84 |
| Cutoff every 512, everyEvent | 961.8 | 1,879 | 9.02 |
| Cutoff every 512, grid32 | 963.0 | 1,881 | 9.03 |
| Cutoff every 512, blockStart | 961.3 | 1,878 | 9.01 |
| Cutoff every 64, everyEvent | 1,049.5 | 2,050 | 9.84 |
| Cutoff every 64, grid32 | 1,045.5 | 2,042 | 9.80 |
| Cutoff every 32, everyEvent | 1,067.8 | 2,085 | 10.01 |
| Cutoff every 32, grid32 | 1,053.6 | 2,058 | 9.88 |
| Cutoff every 8, everyEvent | 1,221.3 | 2,385 | 11.45 |
| Cutoff every 8, grid32 | 964.7 | 1,884 | 9.04 |
| Cutoff every 1, everyEvent | 2,748.4 | 5,368 | 25.77 |
| Cutoff every 1, grid32 | 974.9 | 1,904 | 9.14 |
| Cutoff every 1, blockStart | 1,099.5 | 2,147 | 10.31 |
| Main Volume every 32, everyEvent | 1,045.6 | 2,042 | 9.80 |
| Main Volume every 32, perStage | 1,042.9 | 2,037 | 9.78 |
| Main Volume every 8, everyEvent | 1,222.9 | 2,388 | 11.46 |
| Main Volume every 8, perStage | 1,041.5 | 2,034 | 9.76 |
| Main Volume every 1, everyEvent | 2,757.8 | 5,386 | 25.85 |
| Main Volume every 1, perStage | 1,049.4 | 2,050 | 9.84 |
| Osc A1 Volume (a setter on 16 voices) every 32 | 1,015.3 | 1,983 | 9.52 |
| Osc A1 Volume every 1 | 2,935.9 | 5,734 | 27.52 |

- **The frame costs what the assembly does** (1,049.2 against 1,046.0 µs, within the runs' spread): the output stages at unity cost nothing measurable.
- **A split costs about 3.5 µs** on 16 sounding voices (the cutoff every sample: 2,748 against grid32's 975 µs, for 512 splits), about 215 ns per voice. At an event every 32 samples that is +1.3% against grid32, at every 8 +27%, at every sample +182%.
- **perStage keeps Main Volume's automation free** at any density (1,049 µs at every sample, against everyEvent's 2,758).
- A setter on 16 voices costs little more than the split it comes with (2,936 µs at every sample).
- The cutoff rows aren't comparable with the "no events" rows: the cutoff moves between 3 and 7 instead of resting at 5, and the filter's cost depends on the cutoff. Compare rows at one density.

## Recommendations

| # | Question | Recommendation | Why | Alternatives | Settled by |
|---|---|---|---|---|---|
| 1 | **How events split the block** | **Every event at its sample. A parameter splits only the stages that read it (perStage)**: a voice knob splits the voices' call, Main Volume only the output stage, and in task 4 an effect's knob only the chain. Notes split nothing: they go to the allocator with offsets. | Sample-accurate and block-independent (tables 1 and 2), as v3.008 promises; the assembly to the bit; perStage is everyEvent to the bit and makes the output stage's automation free (table 6). | everyEvent (the same output, but every stage split by every event: Main Volume at every sample +163%); grid32 (−23.2 dB of error, flat cost, table 3); blockStart (block-dependent, table 2); ramps rendered into buffers (a change to `dsp::Voice`, and a setter still needs a split). | EN1 |
| 2 | **A cap on splits under dense automation** | **None: every event splits. A choice for the owner:** a voice knob automated at every sample costs +182% on 16 voices, and at every 32 samples +1.3%. | Hosts send automation as points, rarely more than one per parameter per block, and JUCE delivers one per block today. A cap would make the output depend on the automation's density. | Coalescing changes closer than N samples onto an absolute grid (grid32 for dense runs only). | — |
| 3 | **The order at one sample** | **parametersFirst**: every parameter at a sample, then the notes there. | The formats' and sequencers' convention: a note starts with the knobs at its sample. Only the filter's response and drive differ (table 4), and with parametersFirst a note from silence takes them at once, as it takes every other knob. | notesFirst (the note starts on the old filter response and drive, −8.5 / −9.5 dB over 10 ms); listOrder (the plugin's merge order would decide). | EN3 |
| 4 | **The events' form** | **One sorted list of events into `process()`**: an `EngineEvent` is a note (the allocator's `VoiceEvent`) or a parameter (an `engine::Param`, a part or slot index, and a float in library units). `setImmediately()` outside `process()` for a restored session. Later tasks extend `Param` and the kinds; M1.9 maps host IDs and values to them. | One place splits, so the router's pieces (task 2) and the global grid (task 4) join the same loop. The caller-split form is the same to the bit, but would split twice once those exist. Library units keep host values out of `libs/dsp` (decided). | Typed setters with the caller splitting (the same output). | — |
| 5 | **The note buffer** | **splitWhenFull, 256 notes per allocator call**: a full buffer ends the call at the note that didn't fit. Nothing is ever dropped. | Exact at any room (table 5): the allocator's output doesn't depend on its calls. | dropWhenFull (loses notes, and needs a bound on notes per block). | — |
| 6 | **The clock** | **A 64-bit sample count from `reset()`**, passed as `VoiceKnobs::time`. It agrees with the allocator's own. | Every grid in later tasks counts from it; 64 bits never wrap. | — | — |
| 7 | **The lifecycle** | **`prepare()` allocates** (the note buffer, the allocator). **`reset()`** stops every voice, finishes every ramp at its target, and zeroes the clock, the meter and the guard, **keeping the knobs**. **A block longer than prepared** is processed in chunks of `maxBlockSize`. A sample-rate change is a new `prepare()`. | Tested: `reset()` gives a fresh engine's output, and chunks change nothing. The knobs are the patch, not the audio's state, as every effect's `reset()` keeps them. | `reset()` restoring the knobs to defaults (the plugin would then resend the whole patch). | — |
| 8 | **How each voice knob reaches the voices** | **As today:** the filter knobs, Mix A/B and Solo as global ramps the voices read at their samples; Keytrack as a value; every other knob a setter on all 16 voices at its sample, each behaving as its milestone decided (below). | The decided parts wired as decided; a setter on 16 voices costs little more than its split (table 6). | Moving per-voice knobs to global ramps (a change to `dsp::Voice`; task 3 asks it for the modulation knobs). | — |
| 9 | **Sample-accurate automation in the plugin** | **A hand-off to M1.9 and M1.12**: JUCE 9.0.5's wrappers drop every automation point's offset, so the plugin needs its own path to the host's offsets (VST3's parameter queues, AU's scheduled parameter events), or accepts block-start delivery. Measure EN1 on the demo first. | The engine is sample-accurate either way; only what reaches it changes. Block-start delivery is −2.5 to −17.9 dB from exact (table 3). | — | EN1 |

### The voice knobs and how each takes a change

| Knob | How it reaches the voices | What a change does (decided in) |
|---|---|---|
| Cutoff A/B, Resonance A/B, the Filter Control's Cutoff and Resonance | Global 10 ms ramps, read at each voice's samples | Ramped (M1.3 task 6) |
| Mix A/B | Global 10 ms ramps, internal units | Ramped (M1.4 task 4) |
| Solo, Part select | `PartSolo`'s two 10 ms ramps | Ramped (M1.4 task 5) |
| Keytrack | A value in `VoiceKnobs` | At the next grid point (M1.3 task 5) |
| Osc Volume, Pan | Setters on every voice | Ramped inside the slot; at once before a note's first sample (M1.1, M1.5 task 4) |
| Osc Voices | Setter | Voices fade in or out over the gain ramp (M1.1) |
| Osc Waveform, Octave, Note, Fine, Detune, Stereo, Invert | Setters | At once (M1.1) |
| Osc Phase, Retrigger | Setters | At the next note-on (M1.1) |
| Amp envelope Attack, Decay, Release | Setters | At once, at the new rate (M1.2) |
| Amp envelope Sustain | Setter | Ramped over 10 ms while sustaining (M1.2) |
| Filter Input, Bypass | Setters | At the voice's next grid point; at once at a note-on (M1.4 task 1) |
| Filter Response | Setter | Crossfaded over 10 ms (M1.3) |
| Filter Drive | Setter | Ramped over 10 ms (M1.3) |
| Warm Drive | Setter | At once (M1.3) |
| Master tune | Setter | At once (M1.3 task 5) |
| Portamento, its mode, Bend range | The allocator's setters | At the next note or bend (M1.4 task 3) |
| Polyphony, Mono Legato | `VoiceEvent`s to the allocator | At their sample (M1.4 tasks 2–3) |
| Main Volume | `MainVolume` | Ramped over 10 ms (M1.4 task 4) |

## The decision

Chosen by the project owner on 2026-12-03: every recommendation and the hand-offs (Decisions log). The questions put to the owner went to the recommendations: no cap on splits, a split per stage, parameters before notes, and the JUCE offsets handed to M1.9 and M1.12. The prototype's `Settings{}` is the decision (perStage, parametersFirst, splitWhenFull at 256).

- **The split:** every event at its sample. A parameter splits only the stages that read it: a voice knob the voices' call, Main Volume only the output stage (and, from task 4, an effect's knob only the chain). Notes split nothing; they reach the allocator with their offsets.
- **No cap on splits:** every event splits, however dense the automation.
- **The order at one sample:** every parameter there, then the notes there; events at one sample otherwise in the list's order.
- **The events' form:** one list sorted by offset into `process()`; an `EngineEvent` is a note (a `VoiceEvent`) or a parameter (an `engine::Param`, a part or slot index, a float in library units). `setImmediately()` outside `process()` for a restored session.
- **The note buffer:** 256 notes per allocator call; a full buffer ends the call at the note that didn't fit. Nothing is dropped.
- **The clock:** 64-bit, in samples from `reset()`, passed to the voices as `VoiceKnobs::time`.
- **The lifecycle:** `prepare()` allocates; `reset()` silences and zeroes the clock, the meter and the guard, keeping the knobs; a block longer than prepared is processed in chunks; a new sample rate is a new `prepare()`.
- **The voice knobs** reach the voices as today (the table above).
- **The hand-offs** as listed under [What this pushes on](#what-this-pushes-on), the JUCE offsets to M1.9 and M1.12 among them.

## What the library needs (stage 2)

- **Where:** `libs/dsp/include/anoesis/dsp/engine/synth.hpp` and `libs/dsp/src/synth.cpp`, namespace `anoesis::dsp::engine`, listed in `libs/dsp/CMakeLists.txt` and `public_headers.cpp`.
- **The interface:** `Synth` (with the `MinBlepTable` it needs and a seed); `prepare(ProcessSpec)`, `reset()`, `process(const AudioBlock&, std::span<const EngineEvent>)`, `setImmediately(Param, float, index)`; `voices()` for configuration until the parameters cover it; `meter()`, `guardCount()`, `time()`. `EngineEvent`, `EventKind` and `Param` as decided.
- **The rules:** as decided, with the prototype's float expressions; no `Settings`; the event list sliced per chunk without being copied.
- **The tests** (`tests/dsp/engine/synth_test.cpp`): the prototype's default settings are the decision; bit for bit the prototype's decided setting at host blocks 1/37/4096, at 44.1, 48 and 96 kHz, over three patches, through the busy script with its long silence; the assembly to the bit; the order, the room, the chunks, `reset()`, no allocation, the guard at 0; the undecided candidates told apart (each differing from the library on a script where it can, while the decided setting matches); every case run against an inert `process()` first.

## As built

Stage 2 (2026-12-03) built the decision in `libs/dsp`, bit for bit the prototype's decided setting (`Settings{}` in [engine_candidates.hpp](../../tests/dsp/engine/engine_candidates.hpp)), with one flaw in that setting found and fixed in both.

### The engine

[synth.hpp](../../libs/dsp/include/anoesis/dsp/engine/synth.hpp) and [synth.cpp](../../libs/dsp/src/synth.cpp), namespace `anoesis::dsp::engine`:
- **`Param`**, the 34 parameters in library units, in the prototype's order; `splitsVoices(Param)`, true for all but Main Volume.
- **`EngineEvent`**: an offset, a kind (`note` or `parameter`), a `VoiceEvent`, a `Param`, an index and a value. A list is sorted by offset; an offset at or past the block's end takes effect after its last sample.
- **`Synth`**: `prepare()`, `reset()`, `setImmediately()`, `process(out, events)`, and `voices()`, `meter()`, `guardCount()`, `time()`. It holds the `VoiceAllocator<Voice<>, 16>` (allocated at construction), the eight global 10 ms ramps, Keytrack, `PartSolo`, the four slots' tunings, `MainVolume`, `StereoPeakMeter`, `OutputGuard`, a `std::array` of 256 notes and the 64-bit clock.
- **`process()`** opens with `ScopedFlushDenormals`, cuts a block longer than prepared into chunks of `maxBlockSize`, and in each chunk runs two passes over the same events:
  - **the voices' pass**: at each sample where events fall, it applies the voice knobs there, then gathers the notes there; then it gathers the notes up to the next sample where a voice knob changes (or the buffer fills), and calls the allocator for that piece with the knobs as they stand. The ramps and the solo ramps skip the piece, and the clock moves on;
  - **the output pass**: `MainVolume`, the meter and the guard over the summed voices, split only at Main Volume's events.
- An empty block applies its events (they all fall at its one sample).

### What differs from the prototype and why

- **Parameters before notes, whatever the list's order: a flaw in the decided setting, found by the library's tests.** The prototype applied parametersFirst only where the voices' call began at the sample. Inside a piece, a note listed *before* a parameter at the same sample went into the piece before it, at the piece's last offset, and so was handed over first. With a parameter whose order shows (Filter Response, Drive), the output then depended on the host's blocks: the order test with the note listed first failed at host blocks of 37 and 4096 and passed at 1, where every sample begins a block. None of stage 1's scripts listed a note before such a parameter at one sample. The fix, in the prototype and the library alike: a piece ends at any sample where a knob it splits on changes, so every event there is handled at the piece's start, parameters first. The stage-1 report, re-run, prints the same tables ([below](#cpu-stage-2)).
- **The note buffer** is one `std::array` of 256 the walk fills directly, where the prototype gathered a piece's notes into 4,096 and then fed the allocator 256 at a time. The allocator's output doesn't depend on its calls (table 5), so the output is the same, and nothing allocates, in `prepare()` or after.
- **The events aren't copied.** The prototype copied each chunk's events into a buffer of 8,192 with offsets made relative to the chunk; the library reads each event's sample relative to the chunk as it goes. So there is no bound on events per block, nothing to drop, and no `dropped()`.
- **No `Settings`**, no caller-split form, and only the decided candidates' code.

**A change outside the engine:** `Voice::prepare()` and `VoiceAllocator::prepare()` now convert the sample rate to `double` explicitly (three calls). The library compiles with `-Wdouble-promotion`, which the tests don't, and `synth.cpp` is the first library source to instantiate the voice's templates. The conversion is the one that happened implicitly, so no output changes.

### The tests

[synth_test.cpp](../../tests/dsp/engine/synth_test.cpp), the library driven by the prototype's scripts through a conversion of its events (the `Param`s are in the same order; `static_assert`s and the every-parameter test pin it):
- **bit for bit the prototype's decided setting at host blocks 1, 37 and 4096, at 44.1, 48 and 96 kHz**, over the init, two-part and pad patches, through the busy script (every parameter moving among notes, a long silence, a last note); no allocation, the guard at 0;
- **every parameter** takes effect as the prototype's (a script setting all 34 among notes and bends, some listed after a note at their sample);
- **the solo assembly to the bit**, on its script, three patches, blocks 1/37/4096;
- **the order:** the parameters at a note-on's sample, listed before or after it, render as the same parameters a sample earlier, at blocks 1/37/4096; notesFirst and listOrder differ;
- **the note buffer:** 3,003 note events in one block render as the prototype with room for 8,192; dropping when full differs;
- **chunks:** a prepared size of 1,000 with host blocks of 4,096 renders as a prepared 4,096;
- **an empty block** applies its events;
- **`reset()`** keeps the knobs (moved by events, they are heard after it as a fresh engine with them set immediately) and zeroes the clock and the guard;
- **the undecided candidates told apart:** grid32 and blockStart differ on the busy script; everyEvent gives the same output by design (table 1), and a test pins that.

**Red first, and against an inert `process()`.** Against a `process()` that only clears its output, all 9 cases fail (47 of 140 assertions): every comparison the library makes with itself (the order, the chunks, an empty block, `reset()`) also requires the output to be heard. The prototype's order test gained the case with the note listed first, which failed 4 of its 10 assertions against the unfixed prototype.

### CPU (stage 2)

`tools/bench.sh "[engine]"`, three runs, each row's median: 16 voices of the init saw holding a chord at 48 kHz, a stereo block of 512, one parameter moving every N samples (stage 1's setup).

| Benchmark | prototype (decided), µs | **library**, µs | library, % of a core |
|---|---:|---:|---:|
| no events | 1,012.1 | **1,008.8** | 9.46 |
| Cutoff A every 32 samples | 1,018.6 | **1,009.7** | 9.47 |
| Cutoff A every sample | 2,715.8 | **2,688.1** | 25.20 |
| Main Volume every sample | 1,028.5 | **1,029.3** | 9.65 |
| Osc A1 Volume (a setter on 16 voices) every sample | 2,855.3 | **2,897.8** | 27.17 |

- **The library is the prototype**, within the runs' spread on every row (Osc A1 Volume, the widest: 2,813.5–3,084.8 against 2,846.5–2,873.7 µs). It makes the same calls in the same order; walking the events in place of copying them, and one note buffer in place of two, cost nothing measurable.
- **The frame still costs what the assembly does** (1,020.0 µs in these runs), and Main Volume's automation stays free.
- The stage-1 rows (the candidates), re-run in the same runs, came out 0–4% below stage 1's, as the floor did (the assembly 1,020.0 against 1,046.0 µs): the machine on the day, not the code. Their order and ratios are unchanged.

## What this pushes on

- **Task 2 (MIDI in):** the router's 64-sample pieces join the event loop; its output is notes in `EngineEvent`s; the order at a sample stays parametersFirst.
- **Task 3:** the modulation knobs become `Param`s; a patch slot change is an event that splits the voices.
- **Task 4:** each effect's knobs and switch are `Param`s that split only the chain (perStage).
- **M1.9 and M1.12:** the host's automation offsets (recommendation 9): JUCE 9.0.5 drops them in all three wrappers. The parameter layer maps each host parameter to an `engine::Param`, an index and a value in library units, and sends it as an event at its offset (offset 0 while JUCE's path is used).

## References

- Lennar Digital, Sylenth1 changelog (whatsnew.php): v3.008, v3.050, v3.067.
- Lennard, KVR forum, "Blip ending sound trails [fixed]", [p=6628301](https://www.kvraudio.com/forum/viewtopic.php?p=6628301), 28 Nov 2016.
- JUCE 9.0.5: `juce_audio_plugin_client_VST3.cpp`, `juce_audio_plugin_client_AU_1.mm`, `juce_audio_plugin_client_AUv3.mm` (in `external/JUCE`).
- JUCE forum: ["Sample accurate parameter automation?"](https://forum.juce.com/t/sample-accurate-parameter-automation/50277); ["FR: Add sample accurate parameters"](https://forum.juce.com/t/fr-add-sample-accurate-parameters/58342).
- Steinberg, VST 3 API: `IParameterChanges` and `IParamValueQueue` (per parameter, a queue of points with sample offsets in each block).
- [processor-lifecycle.md](processor-lifecycle.md), [parameter-smoothing.md](parameter-smoothing.md), [mixer.md](mixer.md), [part-solo-and-skipping.md](part-solo-and-skipping.md), [voice-allocation.md](voice-allocation.md).
