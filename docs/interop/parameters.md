# Host parameters and the binding layer

M1.9 task 1: how `libs/interop` describes a parameter, and how a change made by the host reaches the engine. This page covers:

- **Theory:** what a host parameter is, and the ways a plugin can hand its changes to the audio thread.
- **The evidence:** what Sylenth1 shows a host (inventory [§17](../reference/sylenth1-features.md#17-the-parameter-layer-m19), HP1–HP4) and what JUCE 9.0.5 does, read in `external/JUCE`.
- **The prototype:** six bindings and a processor running the `Synth`, in `tests/interop/` and `tests/plugin/`.
- **What they measured**, the **recommendations** for the project owner, and what this pushes on to tasks 2–7.

**Status:** done (2026-12-05). Stage 1 was decided by the project owner ([the decision](#the-decision)), every recommendation, and stage 2 built it ([as built](#as-built)).

## Theory

### A host parameter

A plugin publishes a fixed list of parameters when it loads. To the host, each one is:

- an **identifier** that must never change, because saved sessions and recorded automation refer to it;
- a **value from 0 to 1** (the "normalised" value), which is all the host stores, draws and automates;
- **text** for a value ("1.25 s", "Saw") and, in some hosts, the reverse (typing "1.25 s");
- a **number of steps** (0 for continuous), a flag for switches, a **default**, a name and a unit;
- whether it is **automatable**, and **gestures** (begin and end) that bracket a user's drag so the host records one stroke.

Everything else is the plugin's: how 0–1 becomes a knob position ("the knob's law"), how the knob becomes a value the DSP takes ("library units"), and when the DSP sees it.

So a parameter crosses three representations:

```
host value v ∈ [0, 1]  ──law──►  knob (the panel's 0–10, ms, a menu entry)  ──law──►  library units (seconds, Hz, a gain)
```

`libs/interop` holds the first arrow's machinery and nothing of the second. Brutalis's table (task 2) holds both arrows' data.

### Who calls what, on which thread

The value can change from several threads:

- **the host's automation**, often on the audio thread inside the process call (VST3 passes it with the audio), sometimes on another thread;
- **the host's own editor** or a control surface, on the host's message thread;
- **our editor**, on the message thread, inside a gesture;
- **MIDI learn** (task 5), from the audio thread.

The audio thread must see each change once, in time for the next block, without waiting for any of those threads. Three ways are common:

| Delivery | How it works | Audio thread's cost per block | What a burst of changes does |
|---|---|---|---|
| **Poll** | The audio thread compares every parameter's value with the one it last used. | O(parameters), even when nothing changed. | Only the last value is seen. |
| **Dirty bits** | A change stores the value and sets the parameter's bit in an atomic bitset. The audio thread clears each 64-bit word with one atomic exchange and reads the marked values. | O(parameters / 64) plus the changes. | Only the last value is seen. |
| **Queue** | A change pushes (parameter, value) into a lock-free queue the audio thread drains. | O(changes). | Every value, in order, until the queue fills; then changes are lost, possibly a parameter's last. |

Poll and dirty bits converge: whatever the threads do, the next block reads every parameter's latest value. A queue keeps the order but has a capacity. Since the host gives no time within the block for a change (task 3), the order of two changes to one parameter inside one block can't reach the output: only the last one can.

### Parameter IDs

The ID is the parameter's permanent name. Each format turns it into its own key:

- **VST3** takes a 32-bit number per parameter. JUCE derives it from the string ID by a hash (`VST3ClientExtensions::convertJuceParameterId`), unless `JUCE_FORCE_USE_LEGACY_PARAM_IDS` makes it the parameter's index, which then breaks every session when a parameter is inserted.
- **AU** also takes a 32-bit ID, from the same kind of hash. But Logic and GarageBand identify AU parameters by their **index**, so JUCE sorts AUv2 parameters by a **version hint** first, then by the ID's hash. A parameter added in a later release must carry a higher version hint than every parameter released before it, or automation saved in Logic moves to the wrong parameter.

So: string IDs, never renamed or reused; a version hint of 1 for everything in the first release, and higher for each later batch; and parameters never removed (a retired one stays, hidden from automation if need be).

## The evidence

### Sylenth1

In the inventory ([§17](../reference/sylenth1-features.md#17-the-parameter-layer-m19)): every control is automatable, menus and switches included (the developer in 2010; v3.050). A third party's reading of the v2.x preset gives 242 fields, Solo, Part select, the mod wheel and the bend among them, each a float. What a host lists, in what order and under what names, and how a host value picks a menu entry, are for the demo (HP1–HP4).

### JUCE 9.0.5

Read in `external/JUCE` (tag 9.0.5). The parameter classes moved to a new module, `juce_audio_processors_headless`.

- **`AudioProcessorParameter`** ([juce_AudioProcessorParameter.h](../../external/JUCE/modules/juce_audio_processors_headless/processors/juce_AudioProcessorParameter.h)): the host's view, normalised 0–1. `setValue()` "may be called at any time, including during the audio processing callback, so your implementation has to process this very efficiently and avoid any kind of locking." `getValue()` is "likely to be called by non-UI threads". `setValueNotifyingHost()` is `setValue()` then `sendValueChangedMessageToListeners()`, which **takes a `CriticalSection` (`listenerLock`)** and calls every listener on the caller's thread.
- **The VST3 wrapper** ([juce_audio_plugin_client_VST3.cpp](../../external/JUCE/modules/juce_audio_plugin_client/juce_audio_plugin_client_VST3.cpp), `processParameterChanges`): for each changed parameter it takes **the queue's last point only** and calls `setValueNotifyingHost()` on it, **on the audio thread, before `processBlock()`**, if the value differs. So the audio thread takes `listenerLock` once per automated parameter per block, whatever the plugin does. (M1.8 task 1 found the dropped offsets; task 3 measures what to do about them.)
- **`AudioProcessorValueTreeState`** ([juce_AudioProcessorValueTreeState.cpp](../../external/JUCE/modules/juce_audio_processors/utilities/juce_AudioProcessorValueTreeState.cpp)): each parameter gets a `ParameterAdapter`, a listener on it. On a change the adapter stores the denormalised value in an atomic (`getRawParameterValue()`), then **calls its own listeners under a second `CriticalSection`**, on the thread that made the change: the audio thread, for VST3 automation. A timer on the message thread (10–50 Hz) copies the values into a `ValueTree` for the state and the attachments. Plain `AudioParameterFloat`s in the tree are heard only through `setValueNotifyingHost()`, not a bare `setValue()`.
- **`ParameterID`** carries the string ID and the version hint. The AUv2 wrapper sorts by the hint, then the hash ([juce_audio_plugin_client_AU_1.mm](../../external/JUCE/modules/juce_audio_plugin_client/juce_audio_plugin_client_AU_1.mm)).
- **`VST3ClientExtensions::queryIAudioProcessor()`** lets a plugin answer for *additional* interfaces on the wrapper's `IAudioProcessor`. It is no way into the wrapper's own `process()` (task 3's evidence).

## The prototype

Two pieces, each a setting per axis, the expected recommendation as each default.

**The binding** ([binding_candidates.hpp](../../tests/interop/binding_candidates.hpp), in `tests/interop/`, on a toy table of its own: 225 rows, six in ten knobs 0–10, one bipolar, one stepped, one switch, one menu):

| Axis | Candidates |
|---|---|
| Mechanism | **own**: our own `AudioProcessorParameterWithID` subclass, the normalised value in a `std::atomic<float>`, the rest from the row. **apvts**: an `AudioProcessorValueTreeState` over JUCE's `AudioParameterFloat`, `AudioParameterBool` and `AudioParameterChoice`, built from the same rows. |
| Delivery | **dirty**: a change sets the row's bit in an atomic bitset. **poll**: every row compared each block. **queue**: a bounded lock-free multi-producer queue (Vyukov's), 1024 slots. With apvts, dirty and queue hear changes through an `AudioProcessorValueTreeState::Listener` per row; poll reads `getRawParameterValue()`. |

Every candidate delivers a row's value in its own range, snapped to its steps, as JUCE's `NormalisableRange` snaps it. The host side is `setValueNotifyingHost()`, as JUCE's wrappers call it.

**The processor** ([processor_candidates.hpp](../../tests/plugin/processor_candidates.hpp), in `tests/plugin/`): the real `Synth` in a `juce::AudioProcessor`, bound by the binding's default candidate to a small table of eight of the engine's parameters (Cutoff A, Resonance A, Filter A's type, Osc A1's waveform and volume, LFO 1 Gain, Main Volume, the arpeggiator's switch) with placeholder laws (task 2 decides the real ones). Each block: the changed rows as parameter events at offset 0 (JUCE gives no offsets: task 3), then the MIDI parsed into the engine's `MidiMessage` at its offset, then `Synth::process()` over the host's buffer.

| Axis | Candidates |
|---|---|
| Overflow | **split**: a block whose events don't fit the fixed buffer (1024) is rendered in pieces, each with the events that fit. **drop**: what doesn't fit is dropped and counted. |
| The minBLEP table | **shared**: one per process, built on first use (a function-local static), read-only. **own**: one per instance. |
| The seed | **fixed**: every instance seeds its engine with 1, as the render tool does. **count**: each instance takes the next value of a process-wide counter. |

Each prototype has its own tests ([binding_candidates_test.cpp](../../tests/interop/binding_candidates_test.cpp), [processor_candidates_test.cpp](../../tests/plugin/processor_candidates_test.cpp)) and a hidden report that prints the tables below ([binding_report.cpp](../../tests/interop/binding_report.cpp), [processor_report.cpp](../../tests/plugin/processor_report.cpp)):

```sh
cmake --build --preset relwithdebinfo --target anoesis_interop_tests brutalis_plugin_tests
build/relwithdebinfo/tests/interop/anoesis_interop_tests_artefacts/RelWithDebInfo/anoesis_interop_tests "[binding-report]"
build/relwithdebinfo/tests/plugin/brutalis_plugin_tests_artefacts/RelWithDebInfo/brutalis_plugin_tests "[processor-report]"
```

## What they measured

Apple M-series, macOS, Apple Clang, `relwithdebinfo`; medians of 15 runs.

### Correctness (the tests)

- **Every binding delivers each host change once, as the row's value**, snapped as JUCE's `NormalisableRange` snaps it, and nothing when nothing changed. The two mechanisms deliver the same values to the bit.
- **Two changes to one row in a block:** dirty bits and poll deliver the last; the queue delivers both, in order. Without offsets from the host (task 3) only the last can reach the output.
- **Draining allocates nothing**, in every candidate, whatever changed.
- **Under two writer threads and a draining audio thread** (20,000 changes each), every candidate ends with every row's last value. A full queue drops changes and counts them; when it does, a row's last change can be among them, and the audio thread then keeps a stale value until the row changes again. Dirty bits and poll can't lose a last value.
- **Under ThreadSanitizer** (the new `tsan` preset), the 18 interop and plugin tests pass, the threaded one for all six candidates, with no race reported.
- **The processor renders as the `Synth` given the same events, to the bit**, at host blocks 1, 37 and 4096, and for a block of 4096 after announcing 64.
- **Splitting a block whose events don't fit changes no sample**, at host blocks 37, 512 and 4096 with 300 events in three samples and a buffer of 16, **once the split ends the piece before every event at its sample**. The first split did not: it rendered up to the sample with the events already waiting there at the piece's end, and the engine applies a note at or past a block's end *at its last sample* (`engine_event.hpp`), one sample early. That moved 946–1,196 samples. The split now carries those events to the next piece's start, and where every waiting event is at that sample it renders them in an empty piece, which the engine applies at the next piece's first sample.
- **Dropping** what doesn't fit changes the output (the notes in the burst are lost).
- **`processBlock` allocates nothing** after `prepareToPlay()`, with 64 notes and a parameter change in the block.

### Table 1: the binding, 225 rows

| Candidate | Audio thread, nothing changed (ns a block) | One row changed | Every row changed | A host change, host side (ns) | Construction (ms) | Allocations |
|---|---|---|---|---|---|---|
| own + dirty | 33 | 41 | 647 | 42 | 0.06 | 914 |
| own + poll | 674 | 667 | 661 | 41 | 0.05 | 912 |
| own + queue | 30 | 30 | 559 | 41 | 0.04 | 914 |
| apvts + dirty | 33 | 35 | 344 | 97 | 0.66 | 3,099 |
| apvts + poll | 333 | 325 | 378 | 89 | 0.27 | 2,634 |
| apvts + queue | 29 | 31 | 565 | 102 | 0.29 | 3,095 |

Every candidate is cheap: the dearest, at 0.7 µs a block, is 0.06% of the engine's block in table 3. Polling is the only one whose idle cost grows with the table. APVTS doubles the cost of each change on the host's side (its adapter's lock and listener call, on the audio thread for VST3 automation) and triples the allocations at construction; it reads faster when every row changed only because it keeps each value already denormalised.

### Table 2: what an instance costs to make

| Part | Construction (ms) | Allocations | Size |
|---|---|---|---|
| `MinBlepTable` (64 taps, 64 phases) | 31.93 | 7 | about 33 KB (two 64 × 64 float tables) |
| `Synth`, given a table | 0.06 | 22 | 8,312 bytes (the object) |

The minBLEP table is 500 times the engine's construction. Shared, a session of 20 instances builds it once (32 ms) instead of 20 times (640 ms, 660 KB).

### Table 3: a block of 512 at 48 kHz, 8 notes held

| Path | µs a block |
|---|---|
| `Synth::process()` alone | 1,158.9 |
| the processor (the binding drained, the MIDI parsed, `Synth::process()`) | 1,160.5 |

The processor adds 1.6 µs a block, within the run-to-run noise of the engine itself.

### Table 4: two instances given the same notes, drift on at 1.5 cents

| Seed | The difference between them, re the output |
|---|---|
| fixed (1) | none: identical to the bit |
| counted | −0.4 dB: as different as two analog voices |

With one seed for every instance, two instances that double a part (a common layering trick) drift together and sum like one instance at +6 dB. With counted seeds they don't, but a session's sound then depends on the order the host makes its instances.

### What the build found

- **`libs/dsp`'s headers fail JUCE's warning set.** JUCE's recommended warnings (`juce_recommended_warning_flags`, on every JUCE target) include `-Wswitch-enum`, which `libs/dsp`'s own set doesn't. This is the first time a JUCE target includes the engine, and two switches in [voice.hpp](../../libs/dsp/include/anoesis/dsp/voice/voice.hpp) (`constantOver`, `sumIndex`) fail it. The prototype's three engine sources are exempted (`tests/plugin/CMakeLists.txt`) until the decision. There are 24 switches in `libs/dsp`'s headers.
- **JUCE's VST3 wrapper takes a lock on the audio thread** (`listenerLock`, once per automated parameter per block) before the plugin sees the block. No candidate can remove it. It is contended only while another thread adds or removes a listener on that parameter (an editor opening or closing).
- **pluginval wasn't run on the candidates:** the plugin itself is unchanged in stage 1. Stage 2's plugin runs it at strictness 10 (an invariant).

## Recommendations

| # | Question | Recommendation | Why | Alternatives |
|---|---|---|---|---|
| 1 | **The mechanism** | **Our own parameter class** in `libs/interop` (an `AudioProcessorParameterWithID` holding the normalised value in one `std::atomic<float>`), configured by the plugin's table: ID, name, kind, range, steps, text, default, version hint. No `AudioProcessorValueTreeState`. | APVTS takes a second lock on the audio thread for every automated change and calls its listeners there; it doubles a change's cost and triples construction's allocations; its `ValueTree` copy, kept on a timer, is a second state beside the one M1.10's format (D7) saves. The table holds everything the class needs. | APVTS (attachments for free, at the cost above). |
| 2 | **Delivery to the audio thread** | **Dirty bits**: a change sets its row's bit; the audio thread clears each 64-bit word with one exchange and sends each marked row's current value. | Converges like polling (the last value always arrives), costs 33 ns a block idle against 674, and has no capacity to overflow. The queue's order can't reach the output while the host gives no offsets, and its capacity can lose a row's last value. If task 3 brings offsets, they come with the host's own list, not through this path. | Poll (simplest, O(rows) every block); a queue. |
| 3 | **What the binding delivers** | **The row's value in its own range** (the knob's units), snapped to its steps; the plugin's law takes it on to library units (task 2). `libs/interop` sees rows by index, never an `engine::Param`. | Keeps `libs/interop` generic: it knows ranges and steps, not what they mean. | Normalised values, every law in the plugin. |
| 4 | **The IDs** | **String IDs in `a-z`, `0-9`, `.` and `_`, dotted by section** (`osc.a1.volume`, `filter.a.cutoff`); **version hint 1** for every parameter of the first release, higher for each later batch; VST3's hashed IDs (`JUCE_FORCE_USE_LEGACY_PARAM_IDS` off, `JUCE_VST3_CAN_REPLACE_VST2` off as now). **A tracked list** (`tests/golden/parameters/ids.txt`: ID and version hint per line) that a test compares with the table: a removed, renamed or reused ID fails, and a new one is added to the list in the same change. | Hosts and AU's index workaround key on them forever. A test is the only thing that stops a rename. | Numeric IDs (fragile under insertion). |
| 5 | **The processor** | **The `Synth` in `processBlock`**: the changed rows first, as parameter events at offset 0, then the MIDI parsed into the engine's messages at their offsets, then `Synth::process()` over the host's buffer. **A fixed event buffer of 1024**, and a block whose events don't fit **split** as built (the piece ends before every event at its sample), so none is dropped. | The processor is the engine to the bit and costs nothing measurable. Splitting keeps the output the same as an unbounded buffer, as M1.8's engine does with its own buffers. | Drop and count (loses notes). |
| 6 | **The minBLEP table** | **One per process**, built on first use in a function-local static, shared read-only. | 32 ms and 33 KB per instance otherwise; the table is immutable after construction. | One per instance. |
| 7 | **The seed** | **One per instance, drawn when the instance is first made and saved with the session** (task 4's session state), so instances differ and a reopened session sounds the same. | Fixed seeds make doubled instances drift together (table 4); counted seeds make a session depend on the host's creation order. A saved seed is a counted seed that survives the reload. | Fixed (the render tool's); counted. |
| 8 | **`-Wswitch-enum`** | **Add it to `libs/dsp`'s own warning set** and make its switches name every enumerator (Clang and GCC). | The plugin includes the engine from now on, so `libs/dsp` must build under the plugin's warnings anyway. The warning is also what catches a Phase 2 row (a waveform, a filter, a source) that a `default:` would swallow silently. | Include `libs/dsp` as a system directory in JUCE targets (hides every warning in its headers there); exempt the plugin's engine sources. |
| 9 | **The threading tests** | **The `tsan` preset** (added in this stage, as approved) runs the interop and plugin tests, and **each hand-off gets a stress test** like the binding's (writers on the host's and the message thread, the audio thread draining, the last values checked). | ThreadSanitizer sees races a stress test passes by luck. | Stress tests under ASan only. |
| 10 | **Listeners on parameters** | **The plugin adds no `AudioProcessorParameter::Listener` of its own**; what the GUI needs (M1.11) it reads from the atomics. | Each listener is called on the audio thread under `listenerLock` for VST3 automation, and adding or removing one contends with it. | JUCE's `ParameterAttachment`s (they add listeners). |

## The decision

The project owner chose every recommendation on 2026-12-05 (Decisions log):
- **The mechanism (row 1): our own parameter class** in `libs/interop`, configured by the plugin's table. No `AudioProcessorValueTreeState`.
- **Delivery (row 2): dirty bits.** The audio thread sends each marked row's current value.
- **What the binding delivers (row 3): the row's value in its own range**, snapped to its steps. `libs/interop` sees rows by index.
- **The IDs (row 4): strings in `a-z0-9._`, dotted by section, version hint 1**, checked against `tests/golden/parameters/ids.txt`.
- **The processor (row 5): the `Synth` in `processBlock`** with a 1024-event buffer, a block whose events don't fit split as built.
- **The minBLEP table (row 6): one per process.**
- **The seed (row 7): one per instance**, saved with the session in task 4. Until then, each instance draws its own.
- **`-Wswitch-enum` (row 8): in `libs/dsp`'s own warning set.** Asked again once measured, since naming every enumerator turned out to mean about 700 `case` lines: 13 switches fail it, 2 in `voice.hpp` (8 and 12 values to `default:`) and 11 in `synth.cpp` and `effects_stage.cpp`, each dispatching one group of the 115 `Param`s. The project owner chose: **the headers' switches name every enumerator** (all the plugin includes); **in the 11 `Param` switches, the parameter a `default:` stood for gets its own `case`**, so `default:` means only "not this group" and a new `Param` can't fall into another's; **those two sources are exempt from the flag**, with a comment saying why.
- **The threading tests (row 9): the `tsan` preset**, and a stress test per hand-off.
- **Listeners (row 10): none of the plugin's own.**

## What this pushes on

- **Task 2 (the table):** every row's ID, version hint, kind, range, steps, text and default; its law from the row's value to library units.
- **Task 3:** if the host's offsets are used, they come as a list beside the dirty bits, not through them.
- **Task 4:** the seed in the session state (recommendation 7).
- **M1.11:** the GUI reads parameter values from the atomics and adds no parameter listeners (recommendation 10).
- **M1.12:** pluginval and auval on the plugin with its whole table.

## As built

Stage 2 (2026-12-05) builds the decision test first. The library is checked against the stage-1 prototype in its decided settings (own parameters, dirty bits, split, the shared table) to the bit.

**In `libs/interop`** ([anoesis_interop/parameters/](../../libs/interop/anoesis_interop/parameters/)), knowing nothing about Brutalis:
- [parameter_spec.hpp](../../libs/interop/anoesis_interop/parameters/parameter_spec.hpp): `ParameterSpec`, a row of a plugin's table (ID, name, kind, range, steps, default, version hint, a choice's labels); `denormalise()` and `normalise()`, which snap as JUCE's `NormalisableRange` does; `ParameterRange`, the kind, range, default and steps alone, with no container, which the conversions also take, so the audio thread converts without building a spec (whose empty strings MSVC's debug library allocates for); `isValidParameterId()`, the ID's form.
- [dirty_bits.hpp](../../libs/interop/anoesis_interop/parameters/dirty_bits.hpp): `DirtyBits`, one bit per row. Any thread marks a row with a release `fetch_or`; the audio thread clears each 64-row word with one acquire exchange.
- [parameter.hpp](../../libs/interop/anoesis_interop/parameters/parameter.hpp): `Parameter`, an `AudioProcessorParameterWithID` holding the normalised value in one `std::atomic<float>`. `setValue()` stores the value, then marks its row. Its text: two decimals, On and Off, or a choice's label (task 2 gives each row its own).
- [parameter_binding.hpp](../../libs/interop/anoesis_interop/parameters/parameter_binding.hpp): `ParameterBinding` adds one `Parameter` per row to a processor and, once a block, `drain(f)` calls `f({row, value})` for every changed row, with the row's value in its own range. Several changes to a row since the last block arrive as its last.

**In `plugin/`**:
- [parameter_table.hpp](../../plugin/source/parameter_table.hpp): `EngineRow`, a spec with its `engine::Param`, index and law (a placeholder scale until task 2), and `parameterTable()`: the prototype's eight rows. Task 2 completes it.
- [engine_midi.hpp](../../plugin/source/engine_midi.hpp): `toEngineMidi()`, JUCE's parsed message as the engine's.
- [engine_feed.hpp](../../plugin/source/engine_feed.hpp): `EngineFeed`, a block's events in a fixed buffer, rendered in pieces when it is full. A piece ends before every event at the sample that didn't fit.
- [plugin_processor.hpp](../../plugin/source/plugin_processor.hpp): `PluginProcessor` owns the `Synth`, built on `sharedMinBlepTable()` (a function-local static) with a seed drawn per instance from `std::random_device` (task 4 saves it). `processBlock()` flushes denormals, sends the changed rows as parameter events at offset 0, then the MIDI at its samples, through a feed of 1024 events. `sentValue(row)` is what the engine last received, for tests.

**The tracked list.** [tests/golden/parameters/ids.txt](../../tests/golden/parameters/ids.txt) holds each ID and its version hint. [parameter_ids_test.cpp](../../tests/plugin/parameter_ids_test.cpp) fails if a row's ID is missing from it or has another hint (append it), if a listed ID is no longer in the table (removed or renamed), or if an ID repeats or breaks the form. The list is edited by hand, never regenerated.

**`-Wswitch-enum`** is in `libs/dsp`'s own warnings ([AnoesisCompiler.cmake](../../cmake/AnoesisCompiler.cmake)). The two switches in [voice.hpp](../../libs/dsp/include/anoesis/dsp/voice/voice.hpp) name every enumerator. The seven effect switches in [effects_stage.cpp](../../libs/dsp/src/effects_stage.cpp) give the parameter their `default:` stood for (Mix, the EQ's two-pole switch, the compressor's Release) its own `case`, and `default:` is only "not this effect's". `effects_stage.cpp` and `synth.cpp`, which dispatch groups of the 115 `Param`s, are exempt. The prototype's exemption in `tests/plugin/` is gone.

**The tests.**
- [parameter_binding_test.cpp](../../tests/interop/parameter_binding_test.cpp) (`[interop][parameters]`): values the prototype's to the bit over every kind's range; steps; the ID form; what the host sees, as the prototype's parameters; the text; 200 blocks of random changes delivered as the prototype delivered them; two changes as one; no allocation; two writers and a draining audio thread ending at every row's last value (`[threads]`, run under `tsan`).
- [plugin_engine_test.cpp](../../tests/plugin/plugin_engine_test.cpp) (`[plugin][engine]`): the table the prototype's; the plugin rendering as the prototype to the bit at host blocks 1/37/4096, for the busy script and for every row stepped over its range; a split block as the prototype's at capacity 16, and as an unsplit one; the split's pieces; a block longer than announced; no allocation with 1,500 notes in a block; a seed per instance; one table; and a host and a message thread writing while the audio thread runs, ending with the engine at every row's last value (`[threads]`).
- [parameter_ids_test.cpp](../../tests/plugin/parameter_ids_test.cpp) (`[plugin][parameters]`): the tracked list, and every row shown to the host with its ID and hint.
- The stage-1 prototypes stay in `tests/interop/` and `tests/plugin/` as the reference, their script helpers shared in [render_script.hpp](../../tests/plugin/render_script.hpp).

## References

- PLAN.md, M1.9: the tasks, the invariants, and the hand-offs.
- JUCE 9.0.5: `juce_AudioProcessorParameter.h`, `juce_AudioProcessorParameterWithID.h`, `juce_AudioProcessorValueTreeState.cpp`, `juce_VST3ClientExtensions.h`, `juce_audio_plugin_client_VST3.cpp`, `juce_audio_plugin_client_AU_1.mm`.
- D. Vyukov, "Bounded MPMC queue" (1024cores.net): the queue candidate.
- [engine-events.md](../dsp/engine-events.md): the engine's events and their order at a sample; JUCE's dropped offsets.
- Inventory [§17](../reference/sylenth1-features.md#17-the-parameter-layer-m19), HP1–HP4.
