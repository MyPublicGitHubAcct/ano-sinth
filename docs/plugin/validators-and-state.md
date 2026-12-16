# The validators and the state round trips

M1.12 task 2: what checks the plugin as a host would, and whether a session survives each format's way of saving it. This page covers:

- **Theory:** what a validator is for, and what a host does with a plugin's state.
- **The evidence:** pluginval v1.0.4's options and tests, read in its source at its tag; Steinberg's VST3 validator in the VST3 SDK; what JUCE 9.0.5's VST3, AU and Standalone wrappers do with state; what auval checks.
- **The prototype:** Steinberg's validator built from the SDK at two release tags and run on the plugin, with and without pluginval; two probe hosts that save and restore the session through the built VST3 and AU; an in-process report; pluginval's run times with other sample rates, block sizes and seeds.
- **What it measured**, **the recommendations** for the project owner, and what stage 2 needs.

**Status:** stage 1 done (2026-12-14): the evidence gathered and the candidates measured. The project owner chose every recommendation on 2026-12-14, the three choices included ([the decision](#the-project-owners-decision-2026-12-14)). Stage 2 built it the same day, so task 2 is done ([as built](#as-built)).

## Theory

### What a validator is for

A validator is a host written to be strict. It loads the plugin through its real entry points and does what a host may do, including the things few hosts do: odd block sizes, a call on an unusual thread, a state set back that the host never changed. It then checks the answers against the format's rules. Two kinds exist:

- **A format's own validator** checks the plugin against the format's specification, call by call: Steinberg's VST3 validator for VST3, Apple's `auval` for AU. It is the format owner's reading of the rules, so it catches what a host written against the same rules would trip on.
- **A cross-format validator** (pluginval) checks behaviour a host relies on but no specification states: no NaNs in the output, state that reads back as it was set, parameters safe to set from two threads, an editor that opens while audio runs.

Neither checks that the plugin *sounds* right, or that a session reopens to the same sound. Those need this project's own hosts.

### What a host does with a plugin's state

A host saves a plugin's state with the project and gives it back when the project reopens. Each format has its own path:

- **VST3:** the component's `getState()` writes bytes into a host stream; `setState()` reads them back. The host then calls the controller's `setComponentState()` with the same bytes, so the controller (what the host's automation lanes and generic editors show) agrees. The SDK says both are called on the UI thread.
- **AU:** the host reads `kAudioUnitProperty_ClassInfo`, a property-list dictionary holding the component's type, subtype, manufacturer, version, a preset name, and the plugin's own data. Setting that property restores it. Apple doesn't say which thread may set it. AU also has presets as properties of their own: factory presets (`kAudioUnitProperty_FactoryPresets`) and the present preset (`kAudioUnitProperty_PresentPreset`), which a host's preset menu sets.
- **Standalone:** no host. JUCE's Standalone wrapper keeps the state itself, as described below.

A state round trip is good when three things hold:

1. **Reading it back gives the same state:** restore, then save again, and the bytes match.
2. **The restored instance plays as the saved one would:** the same rows, menus, interface, settings and program.
3. **Every earlier version still opens:** a project saved by an older build reopens the same in every later one. The session corpus (M1.10 task 2) holds one session per case per version for this.

## The evidence

### pluginval v1.0.4 (its source at the `v1.0.4` tag)

- **Options:** strictness 1–10; `--sample-rates` (default 44.1, 48 and 96 kHz) and `--block-sizes` (default 64, 128, 256, 512 and 1024); `--random-seed` (random by default, printed as the log's first line); `--repeat` and `--randomise`; `--timeout-ms` (30 s without output); `--skip-gui-tests`; `--disabled-tests`; **`--vst3validator <path>`**; `--output-dir` and `--output-filename` (by default the name holds the date and time, so each run writes a new file).
- **The tests it builds:** its CMake compiles only `BasicTests.cpp`, `BusTests.cpp` and `ParameterFuzzTests.cpp`. **`ExtremeTests.cpp` and `EditorTests.cpp` are in the source but not in the build**, and the release binary has none of their strings. So v1.0.4 has no "Allocations during process", no "Process called with a larger than prepared block size", no "Editor stress", and **no "Editor DPI Awareness"** test: the DPI test that task 3 plans for the Windows leg isn't in this version.
- **The state tests:** "Plugin state" (strictness 2) saves, sets every automatable parameter to a random value and restores. "Plugin state restoration" (6) does that parameter by parameter, checking each comes back within 0.1, and at strictness 8 checks that the state read back equals the state set, byte for byte. "Background thread state" (7) does the first with the editor open, then waits 2 s. For VST3, pluginval calls `getStateInformation()` and `setStateInformation()` on the message thread; for an AU, on its test thread.
- **The editor:** "Editor" (2), "Open editor whilst processing" (4), "Editor Automation" (5) and "Background thread state" (7) create the editor, **add it to the desktop as a window, make it visible and run the message loop for 200 ms** (not on Linux, where that blocks). **Nothing resizes it.**
- **"vst3 validator" (strictness 5):** if a validator path is set and the plugin is a VST3, it runs the validator as a child process, **with `-e` (extensive) above strictness 5**, and fails if it exits non-zero. It logs the validator's output only with `--verbose` or when it fails.
- **"auval" (5):** for an AU, `auval -strict` (with `-stress 20` above 5). pluginval validates an AU by its identifier only if it is installed, so the project's `auval:AU` test, which installs a copy for the run, does this job instead.

### Steinberg's VST3 validator

- **Where it is:** `public.sdk/samples/vst-hosting/validator` in the VST3 SDK. JUCE bundles only the SDK's headers and a few sources (`juce_audio_processors_headless/format_types/VST3_SDK`, SDK 3.8.0), not the validator.
- **The SDK:** `github.com/steinbergmedia/vst3sdk` and four repositories it takes as submodules (`vst3_base`, `vst3_pluginterfaces`, `vst3_public_sdk`, `vst3_cmake`), plus three the validator doesn't need (`vstgui4`, `vst3_doc`, `vst3_tutorials`). Release tags: **`v3.8.0_build_66`** (what JUCE 9.0.5 bundles) and **`v3.8.1_build_84`** (the newest, dated 2026-08-11 on Steinberg's own download). Steinberg also publishes the whole SDK as one zip (124 MB) at a dated URL.
- **The license: MIT** since 3.8 (`LICENSE.txt`, "Copyright (c) 2025, Steinberg Media Technologies GmbH"). We only build and run it, so nothing of it enters Brutalis.
- **Its build:** the SDK's own CMake, `validator` target. **On macOS that CMake requires Xcode, not only the command-line tools**: it runs `xcodebuild -version` and stops if it finds no Xcode. Setting `XCODE_VERSION` (as an environment variable and a cache variable) gets past the check, and the build then needs nothing of Xcode. The development Mac has only the command-line tools.
- **What it prints:** the factory's and each class's info, **including each class ID** (`cid = …`, and the controller's as `{XXXXXXXX-XXXX-…}`). JUCE derives the class IDs from the identity codes, so they hold the manufacturer and plugin codes as hex, the dashed form splitting one of them across two groups. It then runs its suites and prints `Result: N tests passed, M tests failed`. It exits 0 when every test passes and non-zero otherwise (255 for a bundle it can't load).
- **Its tests:** 47 by default, 537 with `-e`: scanning the classes, buses and parameters; MIDI mapping and learn; units and programs; terminate and initialise; state transitions (32- and 64-bit); bus consistency, activation and arrangements; suspend and resume; note expression; process tests (threaded, silence flags, parameter flushes, variable block size, formats); bypass persistence; and with `-e`, every speaker arrangement on every bus.

### JUCE 9.0.5's wrappers and state

| | VST3 | AU | Standalone |
|---|---|---|---|
| What is saved | `getStateInformation()`, then **JUCE's private data**: 8 zero bytes, a `ValueTree` with the wrapper's own Bypass (the processor has no bypass parameter), its size and `JUCEPrivateData` | ClassInfo: the AU base's keys (`type`, `subtype`, `manufacturer`, `version`, `name`, `element-name`, `data`) and **`jucePluginState`**, the processor's bytes | `getStateInformation()` as base64, under `filterState` in its own settings file (task 1: `~/Library/Application Support/Brutalis.settings` on macOS) |
| What a restore does | `setState()` strips JUCE's private data if its tail is there, sets Bypass from it, and passes the rest to `setStateInformation()`. It reads any stream size (Cubase's wrong one, FL Studio's unknown one) | the AU base checks the type, subtype and manufacturer (another component's ClassInfo is refused) and takes the `name` as the present preset; then `setStateInformation()` with `jucePluginState` | at launch, before audio starts: `setStateInformation()` with the decoded bytes |
| Thread | **asserts the message thread** (`assertHostMessageThread()`); the controller's `setComponentState()` too | **no lock and no thread check**: the restore runs on whatever thread sets the property | the message thread |
| The controller | `setComponentState()` ignores the stream and reads every parameter from the processor, then restarts with `kParamValuesChanged` | — | — |
| When it saves | when the host asks | when the host asks | **when the window is closed and when the app is asked to quit**; not on a crash, not periodically |

Two JUCE details matter for what a host sees:

- **JUCE's VST3 wrapper lists 2,302 parameters**, not 221. With `JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS` (JUCE's default) it adds 130 parameters for each of 16 MIDI channels, which arrive in the processor as controller messages. With the plugin's default CC map (M1.9 task 5), a host that writes to one of them moves the knob that CC is mapped to. Its own Bypass and the program parameter make up the rest.
- **JUCE's AU gives a parameter as its host value times its maximum**: a stepped row's value is its step's index, a continuous row's is its host value (maximum 1).

### auval

auval reads ClassInfo and sets it back ("VERIFYING CLASS INFO"), lists the factory presets ("HAS FACTORY PRESETS", 512), and finds the AU's Cocoa view class ("VERIFYING CUSTOM UI", `JUCE_AUCocoaViewClass_…`). Its output doesn't show it opening the view. It restores no state it didn't just save, and renders no session.

### The plugin as built

The session is `getStateInformation()`'s XML, version 2 (M1.9 task 4, M1.10 task 2): the seed, the patch as a preset plus the rows a preset can't carry exactly (a host's value between steps), the interface, the settings, the locks, the program, and the bank's slots this instance changed, each in preset format. `setStateInformation()` decodes it, sets every row, menu and cell, and rebuilds the engine with the session's seed under `suspendProcessing()` (unless another live instance holds that seed: a duplicated track gets its own). The MIDI learn map is global, in the per-user settings file, not in the session (M1.9 task 4, decision 7).

The pluginval test runs at strictness 10 with a random seed on every gate run. Its logs go to `build/<preset>/tests/pluginval/logs/`, a new file each run, never removed: **309 files (2.4 MB) in the debug build since 2026-11-13. 307 say SUCCESS. The two failures are Phase 0's** (a path not yet expanded, and the deliberate NaN break that proved the test can fail).

### Sylenth1

The questions about what Sylenth1 keeps in a project are SS1–SS6 (M1.9 task 4) and the bank's (SS4: whether a project holds the whole bank). Nothing in the manual or changelog says what its state holds through each format.

## The prototype

- **Steinberg's validator**, built from each SDK tag (the full clones with submodules first, then the five archives alone), run on the debug and relwithdebinfo VST3, with and without `-e`, alone and through pluginval's `--vst3validator`. A masking filter for its output: every 32-digit hex string and every `{…}` GUID replaced by `<class ID>`, the result searched for the codes in every form (whole, hex, dashed).
- **Two probe hosts** ([vst3_state.cpp](../../tests/plugin/hosts/vst3_state.cpp), [au_state.cpp](../../tests/plugin/hosts/au_state.cpp)) load the built plugin as the offset and contract hosts do, and print Markdown tables:
  - what a new instance's state holds, and whether restoring it and saving again gives the same bytes;
  - an edited state: every parameter at a random value as a host's automation sets it (VST3 through `process()`, leaving out JUCE's MIDI CC parameters; AU by `AudioUnitSetParameter`), (a) as it is, (b) with program 3 selected as a host's program menu does (VST3: the controller's program parameter; AU: `PresentPreset`) and no block processed after, (c) the same with a block processed; saved, the instance closed, a new one restored, every value read back, and saved again; and a copy restored while the instance that saved it is still open;
  - every session in the corpus (`tests/golden/sessions/version-*/`) handed to the format's restore and every row read back through the format (the controller, or `AudioUnitGetParameter`) against the session's `.expected`;
  - (AU) the factory presets, a preset selected and restored, and a ClassInfo from another component;
  - a new instance's state restored 20 times while another thread processes a chord struck every 8 blocks, and 20 times on the processing thread itself between blocks, against the processing thread alone.

  Run by hand; the AU's factory is registered in-process under a made-up description, so no ClassInfo here holds an identity code, and neither probe prints the VST3 class ID.
- **In process** ([round_trip_report.cpp](../../tests/plugin/round_trip_report.cpp), `brutalis_plugin_tests "[round-trip-report]"`): a restore's allocations and time; a restore with the editor open; a save between a program selection and the block that loads it; the Standalone's base64 path; a learned CC across a restore.
- **pluginval's runs** in debug: the gate's settings with a fixed seed, then with six rates and eight block sizes, the gate's rates with blocks of 1, 37, 64, 512 and 4096, and three repeats in random order.

Every measurement is on this machine (Apple Silicon, macOS), in relwithdebinfo unless the table says otherwise. Times vary by about 10 % from run to run; each table is one run.

## What it measured

### Table 1: Steinberg's validator on the plugin

| | `v3.8.0_build_66` | `v3.8.1_build_84` |
|---|---|---|
| clone with submodules | 253 MB | 246 MB |
| the five archives the validator needs | — | 13.5 MB (`vst3_public_sdk` 12.8 MB), 24 MB unpacked; each archive's SHA-256 the same on two downloads |
| build of the `validator` target | 5.0 s | 5.2 s (7.0 s from the archives, configure included) |
| default run: tests, result | 47, all passed | 47, all passed |
| `-e`: tests, result | 537, all passed | 537, all passed |
| time, debug plugin: default / `-e` | 2.8 / 6.0 s | 2.7 / 6.1 s |
| time, relwithdebinfo plugin: default / `-e` | 0.33 / 0.55 s | 0.21 / 0.56 s |
| notices (not failures) | 64-bit processing not supported; the program parameter is `kIsProgramChange` but not `kIsList`; no MIDI learn, note expression or keyswitch interface; mono output refused, stereo suggested | the same, and **Mix A and Mix B: the text for the default, "6.67", reads back as 0.667, not 0.666667** (the new check: within 0.0001, a warning "for now") |
| identity in the output | the class IDs, 3 lines | the same |
| identity after the mask | none | none |

The build warns about the SDK's own code (85 times that the SDK's low macOS deployment target is "no longer supported by libc++", and two deprecations); nothing in it fails.

### Table 2: pluginval, debug, strictness 10

| run | time | renders per processing test |
|---|---|---|
| the gate's settings (3 rates × 5 block sizes) | 29.2–31.0 s | 15 |
| the same with `--vst3validator` (so `-e`) | 37.2–37.3 s | 15 |
| 6 rates (22.05–192 kHz) × 8 block sizes (1, 37, 64, 128, 256, 512, 1024, 4096) | 44.8 s | 48 |
| 3 rates × blocks of 1, 37, 64, 512, 4096 | 32.5 s | 15 |
| the gate's settings, `--repeat 3 --randomise` | 125.9 s | 15 × 3 |
| relwithdebinfo: the gate's settings / with the validator | 17.6–20.0 / 18.2–20.3 s | 15 |

Every run passed. Most of a relwithdebinfo run is pluginval's own waiting (the 200 ms per editor, the 2 s after a background restore).

### Table 3: the session through VST3 (the probe)

A new instance's state is 6,365 bytes: the session's 6,305 and JUCE's private data, 29 bytes of it (the Bypass). Restored into a new instance and saved again, it is the same bytes.

The edited state (every one of the 221 parameters the processor shows, other than the program, at a random value through `process()`):

| | a. edits | b. edits, program 3, no block | c. edits, program 3, a block |
|---|---|---|---|
| the program the session holds (1-based) | 1 | **4** | 4 |
| the session's patch | the edits' | **the edits'** | program 3's |
| bytes | 11,871 | 19,034 | 13,582 |
| `setState()` | `kResultOk` | `kResultOk` | `kResultOk` |
| restored values equal to those sent, to the bit | 220 of 221: all but JUCE's Bypass | 220 of 221 | (program 3's, not those sent) |
| saved again: the same bytes | yes | **no** | **no** |
| values changed in the patch / in the bank's slots | 0 / 0 | 0 / **87** | 0 / **87** |
| restored while the saving instance is open | the same but for its seed | the same but for its seed | the same but for its seed |

Bypass is JUCE's, kept in its private data as on or off: a host's 0.30 comes back as 0.

### Table 4: the session corpus through each format

| session | bytes | VST3 `setState()`: rows to the bit | AU ClassInfo: rows to the bit | saved, restored and saved again (both) |
|---|---|---|---|---|
| version-1/init | 6,220 | 220 of 220 | 220 of 220 | the same bytes |
| version-1/edited | 9,246 | 220 of 220 | 220 of 220 | the same bytes |
| version-2/init | 6,078 | 220 of 220 | 220 of 220 | the same bytes |
| version-2/edited | 11,623 | 220 of 220 | 220 of 220 | the same bytes |
| version-2/programs | 17,158 | 220 of 220 | 220 of 220 | the same bytes |

The corpus's bytes have no JUCE private data after them; VST3's restore takes them as they are.

### Table 5: the session through the AU (the probe)

| what | value |
|---|---|
| ClassInfo's keys | `data`, `element-name`, `jucePluginState`, `manufacturer`, `name`, `subtype`, `type`, `version` |
| a new instance's `name` | "Untitled" |
| the session | 6,305 bytes; restored and saved again, the same bytes |
| a ClassInfo whose subtype is another component's | refused, −10851 (`kAudioUnitErr_InvalidPropertyValue`) |
| factory presets | 512: Init, Pad, Arp Bass, Effects, Modulation, Everything, Init … |
| preset 3 selected | present preset 3, "Effects"; ClassInfo's `name` "Effects" |
| that state restored into a new instance | present preset −1 (a user preset), "Effects" |
| edited (all 220 parameters by `AudioUnitSetParameter`): a / b / c as in table 3 | restored to the bit 220 of 220 / 220 of 220 / program 3's; saved again the same / **no** / **no**; the patch the same in all three, **the bank's slots not** in b and c; a copy restored while the original is open the same but for its seed |

### Table 6: restores while processing (blocks of 512 at 48 kHz)

A new instance's state restored 20 times while a chord is struck every 8 blocks and held. A block of exact zeros is silent.

| format and how | a restore, median / max | a block, median / max | silent blocks | samples not finite |
|---|---|---|---|---|
| VST3: processing alone | — | 395 / 480 µs | 0 of 40 | 0 |
| VST3: `setState()` on the main thread, processing running | 1,817 / 2,267 µs | 48 / 518 µs | 72 of 138 | 0 |
| VST3: `setState()` on the processing thread, mid-chord | 1,640 / 1,763 µs | 385 / 479 µs | 60 of 200 | 0 |
| AU: rendering alone | — | 393 / 500 µs | 0 of 40 | 0 |
| AU: ClassInfo set on the main thread, rendering running | 1,791 / 2,118 µs | 410 / 518 µs | 61 of 139 | 0 |
| AU: ClassInfo set on the render thread, mid-chord | 1,613 / 1,796 µs | 386 / 493 µs | 60 of 200 | 0 |

A restore rebuilds the engine, so held notes stop and stay silent until the next strike (up to 7 blocks here). The processing thread never waits for a restore on another thread: the rebuild runs under `suspendProcessing()`, which takes the callback lock only to set the flag, and a suspended block is silence. A restore on the processing thread holds that thread for its whole time, 1.6–1.8 ms, about a sixth of a 512-sample block's 10.7 ms.

### Table 7: in process

| | value |
|---|---|
| a restore: a new instance's session (6,290 bytes) | 3,546 allocations, 1,602 µs |
| a restore: every row edited (11,780 bytes) | 4,092 allocations, 1,716 µs |
| a restore: corpus version-2/programs (17,158 bytes) | 6,524 allocations, 2,020 µs |
| a restore with the editor open: the next tick | 220 of 220 controls show the restored value to the bit; the part, the deck's page and the scale as saved |
| the same, saved again, against a restore with no editor | the same bytes |
| a save between `setCurrentProgram(3)` and the next block | **the previous program's patch, under program 3**; restored and played, it stays the previous patch |
| the Standalone's base64 (11,779 bytes as 15,712 characters) | decoded to the same bytes; restored and saved again, the same bytes |
| a CC learned, then another instance's session restored | the learn kept (the map is global) |

### Findings

- **Steinberg's validator passes**, 47 tests and 537 with `-e`, at both SDK tags. It adds 6 s to a debug gate run with `-e`, under 1 s in relwithdebinfo. 3.8.1 adds one notice: Mix A's and Mix B's default text, "6.67", reads back 0.0003 away. That is the table's two-decimal display (M1.9 task 2), and the SDK says it is a warning "for now".
- **The validator prints the class IDs, which hold the identity codes.** Through pluginval, its output reaches pluginval's log and CTest's output unmasked whenever it fails. Run on its own, a filter masks every form.
- **The SDK's CMake needs Xcode on macOS** unless `XCODE_VERSION` is set; with it, the validator builds from five archives in 7 s.
- **pluginval v1.0.4 has no DPI, allocation, larger-block or editor-stress test**: those files aren't in its build. Task 3's planned "pluginval's DPI test in the Windows leg" needs another pluginval or another check.
- **pluginval opens the editor in a real window** (visible, 200 ms of message loop) in four tests on every gate run, and never resizes it. auval finds the view's class but doesn't show it opening the view.
- **Every round trip through VST3 and AU reads back to the bit**: a new instance's state, an edited one, and every session in the corpus from both versions. A duplicate differs only in its seed, as decided.
- **A save between a program selection and the block that loads it holds the previous patch under the new program**, through VST3, AU and in process. `select()` records the new slot at once and posts the slot's preset for the audio thread to load. A save before that block writes the slot's number with the patch still playing. Reopened, the instance plays the old patch under the new program's name. A host that calls `process()` while stopped never shows it. One that doesn't (a host that suspends idle plugins, or a project saved straight after a program change while offline) would.
- **Edits kept in a slot left behind lose their between-step values through a session**: the bank section stores each changed slot in preset format, which snaps a stepped row to its step. Saved again, the 87 stepped rows of that slot read as their steps. Each snaps to the step it was already on, so the slot plays the same when selected again. A host's lane for one of those rows would show the step, not its own value.
- **A restore allocates 3,500–6,500 times and takes 1.6–2.0 ms**, so it is never real-time safe. VST3 forbids it on the audio thread (JUCE asserts). AU doesn't, and JUCE runs it on whatever thread sets ClassInfo. On the processing thread it works (no NaN, the chord silenced as any restore silences it) but holds that thread 1.6–1.8 ms.
- **The editor follows a restore at its next tick**, and an open editor changes nothing in the session.
- **The Standalone keeps its state through JUCE's base64 exactly**, saved when its window closes or the app quits, not when it crashes.
- **The pluginval logs are never pruned**: 309 files since 2026-11-13.
- **Wider pluginval settings cost little**: blocks of 1, 37 and 4096 add 3 s to a debug run; six rates and eight block sizes add 15 s.

### What wasn't measured

- **A real host's restore:** which thread REAPER, Logic Pro and Live restore on, whether any calls `process()` while stopped, and what they show after a restore. That is task 4.
- **The validator on Linux and Windows** (GCC 12, MSVC), and the SDK's CMake there: task 3's Version CI.
- **A validator failure on a real defect:** stage 2's deliberate breaks.
- **The Standalone in a window:** quitting from the menu and from the window, by hand (task 4).

## Recommendations

| # | Question | Recommendation | Why | Alternatives |
|---|---|---|---|---|
| 1 | **The SDK and its pin** | **`v3.8.1_build_84`**, the newest release, fetched as **the five tag archives from GitHub, each SHA-256 pinned**, unpacked into `.cache/vst3sdk/<tag>/` (gitignored); **the validator built at configure time** with the SDK's own CMake (`XCODE_VERSION` set on macOS) and cached in `.cache/vst3sdk/<tag>/<platform>/`, as pluginval's binary is. `BRUTALIS_VST3_VALIDATOR` (on) and `BRUTALIS_VST3_VALIDATOR_EXECUTABLE` (a local copy) as pluginval's options. MIT, recorded in plugin-validation.md. | The validator is a host: the newest checks the most, and it talks to the plugin through the ABI, which 3.8.0's headers in JUCE share. 13.5 MB against 124 MB for Steinberg's zip, with stable hashes; built once, about 7 s. | `v3.8.0_build_66`, matching JUCE's headers (one check fewer). Steinberg's zip (124 MB, a dated URL). A git clone with submodules at configure (250 MB, no hash, needs git). Our own CMake for the validator's sources (no Xcode check, but its file list to maintain at each SDK bump). |
| 2 | **How it runs** *(a choice)* | **Its own CTest test, `validator:VST3`**, label `pluginval`, through `tools/vst3-validator-test.sh`, which runs it **with `-e`** and **masks the class IDs** in everything it prints. Skipped in sanitizer builds, like pluginval. | The identity rule: through pluginval, a failure prints the class IDs unmasked. A failure is then named for its validator, not buried in pluginval's 30 s run. | **Through pluginval (`--vst3validator`)**, as the plan's hand-off says: one test, but unmasked IDs on a failure, and pluginval only. Both (the validator twice a run). |
| 3 | **The validator's notices** | **Recorded, nothing changed**: Mix A/B's two-decimal text, JUCE's program parameter not a list, no MIDI learn or note-expression interface, no 64-bit processing. | Notices, not failures; the text is the table's decided display, and a typed "6.67" lands 0.0003 away, inaudible. | Three decimals for Mix A/B's text (the table's decision, M1.9 task 2). |
| 4 | **The save between a selection and its block** *(a choice)* | **Fix it: a save while a selection's load is pending writes the selected slot's patch**, the preset the audio thread is about to load, as the patch (with no exact rows). A session then always holds the patch of the program it names. | The host has been told the program changed. A project saved at that moment should reopen on that program's sound, not the one before. | **Leave it**: hosts that process while stopped never see it. **Load on the message thread at the selection** (the engine is the audio thread's; rejected in M1.10). |
| 5 | **Kept edits in a bank slot snap** | **Recorded, nothing changed**: the bank section stays in preset format. | Each value snaps to the step it was already on, so nothing plays differently. The preset format is M1.10's decision for slots. | Exact rows in each changed slot (session version 3). |
| 6 | **A restore on the audio thread** | **Leave it as built, and documented**: a restore allocates and takes 1.6–2.0 ms. No known host restores on the audio thread, VST3 forbids it, and task 4 records the thread each host uses. | Deferring a restore to the message thread changes when it takes effect. A host that restores and renders at once (an offline bounce) would render the old patch. | Detect the audio thread and post the restore to the message thread. |
| 7 | **The state round trips as tests** | Stage 2 turns the probes into checks, CTest tests **`state:VST3` and `state:AU`**, label `state`: a new and an edited state saved again as the same bytes; every value restored to the bit (JUCE's MIDI CC parameters and Bypass left out); **every corpus session through each format's restore**, rows to the bit and stable when saved again; a duplicate differing only in its seed; restores while processing, finite and never holding the processing thread from another thread; and recommendation 4's case. The in-process report's editor, Standalone and learn rows become cases in `brutalis_plugin_tests`. | The corpus pins every version in process; through the formats, a project's bytes take the host's path. | In process only (blind to JUCE's private data, its MIDI CC parameters and AU's scaled values). |
| 8 | **pluginval's seed** *(a choice)* | **Random, as now.** The seed is the log's first line and in CTest's output; `--random-seed` replays a failure. | 307 random runs since 2026-11-13 have passed; each draws new random values for its state and fuzz tests. | A fixed seed (the same values every run, reproducible without the log). |
| 9 | **pluginval's rates and block sizes** | **Add blocks of 1, 37 and 4096** to the defaults (`--block-sizes 1,37,64,128,256,512,1024,4096`), at the default rates. | The invariants' host blocks (1/37/4096) through a real host's path, for 3–4 s. | The defaults (as now). Six rates and eight sizes (+15 s). |
| 10 | **pluginval's logs** | **One file per format, replaced each run** (`--output-filename pluginval-VST3.txt`). | 309 files nobody reads; the last run's log is the one that explains a failure. | Keep every log (as now). |
| 11 | **What pluginval and auval do with the editor** | **Nothing to change**: pluginval shows it in a real window four times a run and never resizes it; auval finds its class. Task 3 keeps the window checks pluginval doesn't make. | | |
| 12 | **pluginval's DPI test (task 3's hand-off)** | **Recorded for task 3**: v1.0.4 doesn't have it. Task 3 decides between a pluginval built from source with `EditorTests.cpp`, the 2.0 betas, or a check of its own. | | |

## The project owner's decision (2026-12-14)

The project owner chose every recommendation, the three choices included (Decisions log):
- **The SDK (1): `v3.8.1_build_84`**, its five tag archives SHA-256 pinned, the validator built at configure time and cached, as pluginval is.
- **How it runs (2): its own CTest test, `validator:VST3`**, label `pluginval`, with `-e`, the class IDs masked in everything it prints, skipped in sanitizer builds.
- **The save between a selection and its block (4): fixed.** A save while a selection's load is pending writes the selected slot's patch.
- **pluginval's seed (8): random, as now.**
- The validator's notices (3), the bank's snap (5) and a restore on the audio thread (6) recorded, unchanged; the probes as `state` tests and the in-process rows as cases (7); blocks of 1, 37 and 4096 added (9); one log file per format (10); nothing changed for the editor (11); the DPI test handed to task 3 (12).

## As built

Stage 2 (2026-12-14) built the decision. The tests came first. The state hosts' checks, the in-process cases and the interop case ran against a stub that laid nothing over the patch, and five tests failed: the interop case, two in-process cases and one check in each state host, case b. They passed once the fix was in. Each new test was then made to fail by a deliberate break, built alone ([below](#the-breaks)).

### Steinberg's validator

- **The SDK and its build.** [cmake/AnoesisVst3Validator.cmake](../../cmake/AnoesisVst3Validator.cmake) pins `v3.8.1_build_84`. At the first configure it downloads the five tag archives (`vst3sdk`, `vst3_base`, `vst3_pluginterfaces`, `vst3_public_sdk`, `vst3_cmake`) and checks each against its pinned SHA-256. It unpacks them into the SDK's folders, then builds the `validator` target with the SDK's own CMake, using this build's generator and compilers. On macOS it sets `XCODE_VERSION`, so only the command-line tools are needed. It keeps only the validator and the SDK's `LICENSE.txt`, in `.cache/vst3sdk/<tag>/<platform>/`. The configure and build logs stay beside them. On this machine the first configure takes 13 s, download included; later configures find the cached validator.
- **The options.** `BRUTALIS_VST3_VALIDATOR` (on) registers the test. `BRUTALIS_VST3_VALIDATOR_EXECUTABLE` names a local copy instead, for example offline. If the download or the build fails, configure stops and names both.
- **The test.** `validator:VST3` ([tests/vst3validator/CMakeLists.txt](../../tests/vst3validator/CMakeLists.txt)), labelled `pluginval` so `ctest -L pluginval` runs both validators. It runs [tools/vst3-validator-test.cmake](../../tools/vst3-validator-test.cmake), a CMake script so that it runs wherever CMake does (Windows included, without a shell). The script:
  - runs the validator with `-e` on the built VST3;
  - masks every class ID (32 hex digits, or a GUID's dashed form) as `<class ID>`;
  - masks any identity code left: as a word, and as hex in either byte order, whole or split by a dash anywhere;
  - searches the masked text for every one of those forms, and if one is left, fails without printing anything;
  - writes the masked output to `build/<preset>/tests/vst3validator/validator-VST3.txt` (replaced each run) and prints it;
  - fails if the validator does.

  CTest passes the codes in the environment, as for auval, not on the command line. The test takes 6.4 s in debug: 537 tests, all passed. The class IDs are the only identity in its output, and after the mask neither the log nor CTest's log holds a code in any form.
- **Skipped in sanitizer builds**, like pluginval.

### pluginval's runs

[tests/pluginval/CMakeLists.txt](../../tests/pluginval/CMakeLists.txt) adds `--block-sizes 1,37,64,128,256,512,1024,4096` at the default rates. It also adds `--output-filename pluginval-VST3.txt`, so there is one log, in `build/<preset>/tests/pluginval/logs/`. (Recorded here as replaced each run, but pluginval appends to it; since task 3 a fixture removes the last one first, [platforms-and-window.md](platforms-and-window.md#as-built).) The seed stays random: it is the log's first line, and `--random-seed` replays a run. A debug run takes 33 s, against 29–31 s before.

### The fix: a save while a load waits

- **The interop part.** [patch_load.hpp](../../libs/interop/anoesis_interop/presets/patch_load.hpp) adds `LoadSlot::overlay(Patch&)`. If a load waits, or the audio thread is applying one now, it lays the load over the given patch: each row and cell the load takes gets the load's value, and a locked one (or one past the load's sizes) stays as it is. It returns true when it lays one. It reads the load without claiming it, so the block still applies it. Only `post()` writes the load, and the owner's guard keeps `post()` from running meanwhile, so the read races nothing.
- **The plugin's part.** `getStateInformation()` ([plugin_processor.cpp](../../plugin/source/plugin_processor.cpp)) takes the patch from the rows as before. Then, under the lock guard that `post()` takes, it lays any waiting load over it. A session saved between a program's selection and its block now holds the patch that block will play: the program's, with the locked rows as they are. The same holds for any whole-patch load (a preset, Init, Randomize).
- **Tests.**
  - [locking_test.cpp](../../tests/interop/locking_test.cpp): a load laid over the patch, the locked rows kept, nothing laid once the load is taken or dropped, and a shorter patch.
  - [round_trip_test.cpp](../../tests/plugin/round_trip_test.cpp): a save before the block holds program 3's patch, the same as a save after it. Reopened and played, it is program 3. A locked row stays as its load will leave it. With no load waiting, a save holds the rows as they are.

### The state hosts

The probes are now CTest tests, labelled `state`. [vst3_state.cpp](../../tests/plugin/hosts/vst3_state.cpp) is `state:VST3`, and [au_state.cpp](../../tests/plugin/hosts/au_state.cpp) is `state:AU` (macOS). Each still prints its tables, adds a line per check and fails if any check fails. CMake passes each one the corpus folder. Like the other hosts, they are skipped in sanitizer builds. Each takes about 3.3 s in debug.

- **`state:VST3`** checks 28 things:
  - a new instance's state: the session, then JUCE's private data, and restored into another instance and saved again, the same bytes;
  - (a) every parameter at a random value through `process()`, leaving out the program, JUCE's Bypass and its MIDI CC parameters: every value restored to the bit, program 1, and saved again the same bytes;
  - (b, c) program 3 selected on the controller, with no block after it and with one: program 4 (1-based) and program 3's patch in both, and restored and saved again, the patch the same;
  - a duplicate in each case: the same session but for its seed, which is its own;
  - the corpus: at least five sessions, each one taken by `setState()`, every row read back through the controller to the bit, and saved, restored and saved again, the same bytes;
  - restores while another thread processes, and on the processing thread between blocks: every restore made, every sample finite. The times are reported, not checked. In a parallel test run they measure the machine's load as much as the plugin.
- **`state:AU`** checks 34 things, the same as the VST3's through ClassInfo, plus:
  - ClassInfo holds the session under `jucePluginState`;
  - another component's ClassInfo is refused;
  - 512 factory presets;
  - after preset 3 is selected, the present preset and ClassInfo's `name` are the preset's, and a new instance restored from it has the same name;
  - (b, c) with preset 3 selected through `PresentPreset`, the session's patch is preset 3's (a new instance's, with that preset selected and a block rendered).

  Every AU value is compared as the host's value times the parameter's maximum.
- **The rest of stage 1's in-process report** is in [round_trip_test.cpp](../../tests/plugin/round_trip_test.cpp):
  - with the editor open, its next tick shows every control's restored value to the bit, the part, page and scale are as saved, and saved again the session is a closed editor's;
  - the Standalone's base64 gives back the session's bytes;
  - a learned CC stays learned across a restore.

  [round_trip_report.cpp](../../tests/plugin/round_trip_report.cpp) keeps table 6, a restore's allocations and time, as a hidden report.
- **One flaw, found in the hosts themselves.** At first a duplicate's check failed about one run in ten. JUCE's binary header before the XML ("VC2!" and a 4-byte length) holds the XML's length, and a seed with a leading zero is written one digit shorter. So two sessions that differed only in their seeds differed in that length too. `withoutSeed()` now compares from the XML on. After the fix, 30 runs of each host and three of the label all passed.

### The breaks

Each break changed one thing, was built alone, and ran the tests it could reach. Every one failed something, and the tree was then restored and rebuilt.

| # | break | failed |
|---|---|---|
| 0 | `overlay()` a stub that lays nothing (before the fix) | the interop case; two of `round_trip_test.cpp`'s; `state:VST3` and `state:AU`, case b |
| 1 | every parameter's default 1.5 above its own (outside 0–1) | `validator:VST3`: "Scan Parameters", "defaultNormalizedValue is not normalized" (536 of 537 passed) |
| 2 | the mask's class-ID and code rules removed | `validator:VST3`: "the mask left an identity code", nothing printed and no log written; CTest's log free of the codes |
| 3 | a restore ignoring the exact rows | `state:VST3` and `state:AU`: case a (115 of 220 to the bit), the corpus's edited sessions |
| 4 | `overlay()` ignoring the locks | the interop case; the locked row's case in `round_trip_test.cpp` |

### What it cost

The gate grows by the validator (6.4 s), the two state hosts (6.6 s), pluginval's three block sizes (about 3 s) and the new cases. The first configure on a machine also downloads and builds the validator (13 s here).

### What is still to see

- **The validator on Linux and Windows.** The SDK's CMake and the validator have only been built on macOS. Version CI's first run (task 3) builds them with GCC 12 and MSVC. If either fails there, `BRUTALIS_VST3_VALIDATOR=OFF` or a local `BRUTALIS_VST3_VALIDATOR_EXECUTABLE` gets the build past it until that is fixed.
- **A real host's restore** (which thread, and what it shows): task 4.
- **pluginval's DPI test**, which v1.0.4 doesn't build: task 3.

## References

- Tracktion, [pluginval](https://github.com/Tracktion/pluginval) at `v1.0.4`: `CMakeLists.txt` (the test files built), `Source/CommandLine.cpp` (the options), `Source/tests/BasicTests.cpp` (the state, editor, auval and VST3 validator tests), `Source/TestUtilities.h` (`createAndShowEditorOnMessageThread`).
- Steinberg, [VST 3 SDK](https://github.com/steinbergmedia/vst3sdk) at `v3.8.0_build_66` and `v3.8.1_build_84`: `LICENSE.txt` (MIT), `public.sdk/samples/vst-hosting/validator/CMakeLists.txt`, `public.sdk/source/vst/testsuite/general/scanparameters.cpp` (the text check), `cmake/modules/SMTG_DetectPlatform.cmake` (the Xcode check); `pluginterfaces/vst/ivstcomponent.h` and `ivsteditcontroller.h` (`getState`, `setState`, `setComponentState`, the UI thread).
- JUCE 9.0.5: `juce_audio_plugin_client_VST3.cpp` (`getState`, `setState`, `JUCEPrivateData`, `setComponentState`, the MIDI CC parameters), `juce_audio_plugin_client_AU_1.mm` (`SaveState`, `RestoreState`, `NewFactoryPresetSet`, `GetParameter`), `Standalone/juce_StandaloneFilterWindow.h` and `juce_audio_plugin_client_Standalone.cpp` (`savePluginState`, `reloadPluginState`, `systemRequestedQuit`).
- Apple, `AudioUnitProperties.h` (`kAudioUnitProperty_ClassInfo`, `kAudioUnitProperty_FactoryPresets`, `kAudioUnitProperty_PresentPreset`); `man auval`.
- This project: [session-state.md](../interop/session-state.md), [banks.md](../interop/banks.md), [program-change.md](../interop/program-change.md), [host-contract.md](host-contract.md), [plugin-validation.md](../development/plugin-validation.md).
