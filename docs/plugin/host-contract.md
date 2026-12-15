# The plugin's contract with the host

M1.12 task 1: what Brutalis tells a host about itself and what it does with what the host tells it. That means its latency, its tail, its buses, its name, category and version, what happens when the host renders offline, and whether it shows the CPU it uses. This page covers:

- **Theory:** what a host asks a plugin, and when it asks.
- **The evidence:** what the VST3 SDK, Apple's AU headers and JUCE 9.0.5's wrappers say; what is known of Sylenth1 (inventory §18, [The plugin target: what is known](../reference/sylenth1-features.md#the-plugin-target-what-is-known), PT1–PT6).
- **The prototype:** two probe hosts that read the built plugin through its real VST3 and AU entry points, the tails measured on the engine, and the in-process costs.
- **What it measured**, **the recommendations** for the project owner, and what stage 2 needs.

**Status:** stage 1 done (2026-12-14): the evidence gathered and the candidates measured. The project owner chose every recommendation on 2026-12-14, C for the tail and no CPU readout included ([the decision](#the-project-owners-decision-2026-12-14)).

## Theory

### What a host asks, and when

A host learns most of what it knows about a plugin from a handful of calls, and it makes most of them once, when it sets the plugin up:

- **Latency** (VST3 `getLatencySamples()`, AU `kAudioUnitProperty_Latency`): how many samples late the output is. The host delays every other track by as much, so a reported latency must be the true one. A plugin can say it changed (VST3 `restartComponent(kLatencyChanged)`, an AU property notification).
- **Tail** (VST3 `getTailSamples()`, AU `kAudioUnitProperty_TailTime`): how long the output keeps sounding after the last input. The VST3 SDK's example is a reverb whose longest decay is 2 s, which "has to return 2·sampleRate". The SDK says hosts use it "for offline processing, process optimization and downmix (avoiding signal cut (clicks))". Apple: "the time in seconds that will remain after the last valid input … In general this will be a conservative estimate." Both formats have a value for no tail (`kNoTail`, 0) and VST3 one for an infinite one (`kInfiniteTail`). **Neither format has a way for the plugin to say its tail changed**: VST3's restart flags have none, and JUCE's AU wrapper never notifies the property. A host reads the tail when it wants it, usually as it sets the plugin up.
- **Buses:** the inputs and outputs and the channel layouts the plugin accepts. The host offers layouts (VST3 `setBusArrangements()`, AU stream formats and `SupportedNumChannels`), and the plugin accepts or refuses each.
- **Name, category and version:** VST3 class info (`PClassInfo2`: the subcategories such as `Instrument|Synth`, the version) and the AU's `Info.plist` (`type` `aumu` for an instrument, `version`). Hosts file the plugin in their browsers by these, and cache what they scanned by them.
- **Offline rendering:** VST3 sets the process mode in `setupProcessing()` (`kOffline`), before it activates the plugin. AU sets `kAudioUnitProperty_OfflineRender`, at any time. A plugin may render differently offline (Brutalis uses its render oversampling factor).

### When a tail matters for an instrument

An effect's input is audio, so a host can see it go silent and stop calling the effect once the tail has passed. An instrument's input is notes. While a track plays, hosts keep calling it, whatever the tail. So the tail matters in fewer places for an instrument: at the end of an offline render (does the host keep rendering after the last note?), when a host freezes or bounces a region, and in hosts that suspend plugins they believe silent.

## The evidence

### JUCE 9.0.5 (read in `external/JUCE`)

| | VST3 wrapper | AU wrapper |
|---|---|---|
| Latency | `getLatencySamples()` from the processor's `getLatencySamples()`; a change is sent as `kLatencyChanged` | `GetLatency()`: the samples over the output's rate; a change notified |
| Tail | `getTailSamples()`: `kNoTail` if `getTailLengthSeconds()` ≤ 0, `kInfiniteTail` if infinite, else the seconds × the rate, rounded | `GetTailTime()` returns `getTailLengthSeconds()`; `SupportsTail()` true; never notified |
| Offline | `setupProcessing()` calls `setNonRealtime(processMode == kOffline)` and prepares at `setActive(true)`; **every `process()` also calls `setNonRealtime()` from the process data, on the audio thread, without preparing** | setting `OfflineRender` calls `setNonRealtime()` and, if the unit is initialised, **`prepareToPlay()` again under the callback lock**, so the audio thread waits for it |
| Buses | from the processor's `isBusesLayoutSupported()` | the same, as `SupportedNumChannels` and stream formats |
| Category and type | `VST3_CATEGORIES`, by default `Instrument Synth` for a synth | `AU_MAIN_TYPE`, by default `kAudioUnitType_MusicDevice` (`aumu`) for a synth |

**The Standalone's own settings** (its audio device, MIDI inputs and window) are in JUCE's `PropertiesFile` named after the product, with no folder on macOS: `~/Library/Application Support/Brutalis.settings` (`%APPDATA%\Brutalis\Brutalis.settings` on Windows, `~/.config/Brutalis.settings` on Linux). The plugin's per-user settings are in `Anoesis Audio/Brutalis.settings` under the same folders (M1.9 task 4), so the two never meet.

**The AU's sandbox entries:** JUCE writes `resourceUsage` (`network.client` and read-write file access) into the AU's `Info.plist` unless told not to, and `sandboxSafe` only with `AU_SANDBOX_SAFE`. The read-write entry is what lets a sandboxed host (GarageBand) give the plugin its settings file and the user's bank files.

### Sylenth1

Nothing in the manual or the changelog says what Sylenth1 reports as its latency or tail, or what its outputs are. The inventory's §18 (PT1–PT6) asks, for the project owner to observe in a host with the demo.

### The plugin as built

`getLatencySamples()` is JUCE's default, 0, as M1.7 task 8 decided (CN1, CN2): the effects' oversamplers delay the output by up to 10.67 samples at low frequencies, unreported. `getTailLengthSeconds()` returns 0. The buses are a stereo output and no input. `prepareToPlay()` sets the oversampling factor from `isNonRealtime()` (M1.8 task 5, built in M1.9 task 4): 2× in real time and 4× for a render by default.

## The prototype

- **Two probe hosts** ([vst3_contract.cpp](../../tests/plugin/hosts/vst3_contract.cpp), [au_contract.cpp](../../tests/plugin/hosts/au_contract.cpp)) load the built plugin as the offset hosts do: the VST3 module through its entry point, the AU's factory registered in the probe's own process (nothing is installed). They print what a host reads: the class info or the `Info.plist`'s entry, the buses and the layouts accepted, the latency and the tail, and four or three renders of the same saved state, real-time and each way of asking for offline, compared byte for byte. They never print the class ID, the subtype or the manufacturer, the identity codes. Run by hand; the code shared with the offset hosts moved into [vst3_host.hpp](../../tests/plugin/hosts/vst3_host.hpp) and [au_host.hpp](../../tests/plugin/hosts/au_host.hpp).
- **The tails** ([tail_candidates.hpp](../../tests/render/tail_candidates.hpp), report [tail_report.cpp](../../tests/render/tail_report.cpp)) on the engine: each representative patch (M1.8 task 7) and the init patch's and `everything`'s variants with each lengthening knob at its end (the amp releases at 25 s, the reverb at Size 10 and Mix 100 %, the delay at 1 s and Feedback 100 %, and all three), its keys held 2 s and released, rendered until `isAtRest()` (or 400 s), at 2× and 4×. Two tests check the measurement itself.
- **In process** ([contract_report.cpp](../../tests/plugin/contract_report.cpp)): a block with and without JUCE's `AudioProcessLoadMeasurer` around it, which a CPU readout needs, and `prepareToPlay()`'s time at each factor.

Every measurement is in relwithdebinfo on this machine (Apple Silicon, macOS).

## What it measured

### Table 1: the class, the buses and the layouts (both formats)

| | VST3 | AU |
|---|---|---|
| category, type | `Instrument|Synth` (both classes) | `aumu` |
| name, vendor | Brutalis, Anoesis Audio | "Anoesis Audio: Brutalis" |
| version | 0.1.0 (SDK 3.8.0) | 256 (0.1.0) |
| audio in | none | none (`SupportedNumChannels` 0 in, 2 out) |
| audio out | one stereo bus, "Output", active by default | one bus, stereo |
| events | one input bus of 16 channels, no output | (MIDI by `MusicDeviceMIDIEvent`) |
| mono out | refused | refused |
| 5.1 out, a stereo input, no output | refused | — |
| `sandboxSafe`, tags | — | absent; no tags |

### Table 2: latency, tail and offline renders through the formats

Four chords' renders of one saved state, held 8192 samples and released for 8192, compared byte for byte. "Offline" is the render factor (4×) reaching the engine: its output differs from the real-time one (2×) at every rate.

| how the host asks | VST3: the same as | AU: the same as | latency, tail | time the host's call took |
|---|---|---|---|---|
| real-time | real-time | real-time | 0, 0 | activate 1.05–1.38 ms |
| offline set up before activating (VST3) or initialising (AU) | offline | offline | 0, 0 | activate 1.25–2.99 ms |
| VST3: real-time set up, `process()` flagged offline | **real-time** | — | 0, 0 | 1.01–1.35 ms |
| VST3: activated real-time, deactivated, set up offline, activated | offline | — | 0, 0 | 1.28–1.91 ms |
| AU: `OfflineRender` set after initialising | — | offline | 0, 0 | **the property set: 1.33–1.76 ms** under the callback lock |

The ranges are over 44.1, 48 and 96 kHz.

### Table 3: the tails

Each patch's keys held 2 s and released together; seconds from the release, 48 kHz. The "+" rows are the patch with each lengthening knob at its end: both amp releases at 25 s; the reverb on at Size 10 and Mix 100 %; the delay on at 1 s (both sides, Sync off), Feedback 100 % and Mix 100 %; and all three.

| patch | to −96 dBFS, 2× / 4× | to −120 dBFS, 2× / 4× | to at rest, 2× / 4× |
|---|---|---|---|
| init | 0.00 / 0.00 | 0.00 / 0.00 | 0.03 / 0.03 |
| init-patch (the decided init) | 0.00 / 0.00 | 0.00 / 0.00 | 0.03 / 0.03 |
| pad | 1.44 / 1.44 | 1.45 / 1.45 | 1.48 / 1.48 |
| arp-bass | 0.11 / 0.11 | 0.12 / 0.12 | 0.15 / 0.15 |
| effects | 3.26 / 3.28 | 4.31 / 4.31 | 10.77 / 10.46 |
| modulation | 0.38 / 0.38 | 0.38 / 0.38 | 0.42 / 0.42 |
| everything | 3.74 / 3.74 | 4.68 / 4.75 | 12.02 / 12.13 |
| init-patch + release 25 s | 24.96 / 24.96 | 25.00 / 25.00 | 25.02 / 25.02 |
| init-patch + reverb Size 10 | 14.80 / 14.77 | 18.10 / 18.10 | 24.83 / 23.49 |
| init-patch + delay Feedback 100 % | 111.83 / 111.83 | 137.83 / 137.83 | 204.93 / 200.90 |
| init-patch + all three | 124.34 / 124.34 | 150.34 / 150.34 | 218.35 / 213.34 |
| everything + release 25 s | 24.89 / 24.89 | 25.88 / 25.88 | 33.12 / 33.21 |
| everything + reverb Size 10 | 15.48 / 15.63 | 19.63 / 19.81 | 34.20 / 33.63 |
| everything + delay Feedback 100 % | 84.77 / 84.78 | 108.76 / 108.76 | 180.27 / 175.79 |
| everything + all three | 97.81 / 97.82 | 123.06 / 123.06 | 195.19 / 190.20 |

The factor barely moves a tail (at most 5 s of the time to rest, where the oversamplers' last bits die away).

### Table 4: in process

| | median |
|---|---|
| a block of 512, 6 keys, 2×, without a load measurer | 410.5–412.5 µs |
| the same with `AudioProcessLoadMeasurer::ScopedTimer` | 407.2–412.4 µs |
| `prepareToPlay()` at 44.1 / 48 / 96 kHz, 2× | 1.02 / 1.04 / 1.30 ms |
| the same, 4× | 1.23 / 1.25 / 1.76 ms |

### Findings

- **Offline renders reach the engine through both formats**, before activation and as a switch between activations or after initialising. **A VST3 host that only flags `process()` offline, without setting up again, gets the real-time factor**: JUCE sets `isNonRealtime()` on the audio thread for that block, but the factor is chosen when the engine is prepared. The VST3 SDK says the process mode is set in `setupProcessing()`, so a host that does this is outside the SDK, and the plugin plays as it was prepared.
- **An AU host that switches to offline after initialising holds the audio thread off for about 1.5 ms**, the time of `prepareToPlay()` under JUCE's callback lock. Hosts switch at a bounce's start, with the transport stopped.
- **The latency is 0 and the tail 0 through both formats**, as built.
- **The tail can't follow the patch**: neither format can tell the host it changed, so a host keeps what it read when it set the plugin up.
- **Tails range from nothing to minutes, by the patch** (table 3): the representative patches fall below −120 dBFS within 4.8 s of their last note and are at rest within 12.1 s; a 25 s release takes 25 s; the reverb at Size 10, 18–20 s; **the delay at 1 s and Feedback 100 %, 109–138 s** (it still decays, through its filters); all three at their ends, 150 s to −120 dBFS and 218 s to rest. A fixed bound that covers every patch is two and a half minutes; one that covers the representative patches is 5 s.
- **A CPU readout costs nothing measurable**: the load measurer's two clock reads a block are under the block-to-block spread (±1 %).
- **The Standalone's settings and the plugin's are different files** on every platform.

### What wasn't measured

- **What real hosts do with the tail and with offline renders:** REAPER, Logic Pro and Live, in task 4 (does a bounce stop at the last note, or render the reverb out; does a 0 tail cut a freeze). The probes are minimal hosts.
- **Sylenth1's own values** (PT1–PT6), for the project owner with the demo.
- **Linux and Windows:** the VST3 probe builds there; task 3's Version CI runs it.

## Recommendations

| # | Question | Recommendation | Why | Alternatives |
|---|---|---|---|---|
| 1 | **The tail** *(a choice for the owner)* | **C. The current patch's own bound, computed when the host asks**: the longer part's amp release (its time to −120 dB), plus the reverb's time to −120 dB at its Size and Damp if it is on, plus the delay's at its time and Feedback if it is on, each from a table measured on the engine and rounded up; read on the message thread from the rows' values (a host asks `getTailSamples()` on its UI thread), never 0 while an effect with a tail is on. | It is what both formats ask for (the SDK's reverb example, Apple's "conservative estimate"), so a host that renders a tail renders this patch's and no more. A host reads it when it sets the plugin up, so a patch changed after that keeps the old value until the host asks again: the cost of every answer but a constant. | **A. 0, as built**: a host that trusts the tail may cut a reverb or a delay at a render's end (task 4 checks REAPER, Logic Pro and Live). **B. A fixed bound**: 150 s covers every patch, but a host that renders tails adds 2.5 minutes to every bounce; 5 s covers the representative patches and cuts the long ones. **D. Infinite** (`kInfiniteTail`; AU has no such value): a host may never stop a render, or ignore it. |
| 2 | **The latency** | **0, as built and decided** (CN1): `setLatencySamples()` never called; the write-up of the effects chain states what the oversampled effects add (4.30, 3.18 and 3.18 samples, 10.67 at most at low frequencies, 29.4 at 19 kHz) and this page links it. | Reporting it would make every track wait for a delay that changes with each switch (M1.7 task 8, table 3). | Report the current sum (rejected in M1.7). |
| 3 | **Offline rendering** | **As built**: the factor chosen at each prepare from `isNonRealtime()`; a VST3 host that only flags `process()` gets the real-time factor until it sets up again. | Both formats reach the render factor the way their SDKs describe; preparing on the audio thread would allocate. | Preparing again when `process()` sees the flag change (allocates on the audio thread). |
| 4 | **The buses** | **A stereo output, no input, as built.** | An instrument with stereo effects; mono and surround would need the engine to fold or spread. | A mono output (a fold-down for mono tracks); multiple outputs (Phase 2). |
| 5 | **Name, category, type and version** | **JUCE's defaults, as built**: `Instrument|Synth`, `aumu`, the project's version (0.1.0 until the next `vX.Y.0`), no AU tags, `sandboxSafe` absent with JUCE's `resourceUsage` kept. | Hosts file it as a synth; the version moves with the project's. | AU tags (JUCE's CMake has no option for them); `AU_SANDBOX_SAFE` (the plugin reads and writes files the sandbox would need declared). |
| 6 | **The CPU shown** *(a choice)* | **Not shown**: the Voices readout stays, and the host's own CPU meters (REAPER's FX window, Logic's and Live's) show the plugin's. | Every host the owner tests shows a plugin's CPU; the editor's display line has no room the browser doesn't use. | A CPU figure in the display line or on the settings page from `AudioProcessLoadMeasurer` (free, table 4). |
| 7 | **The probes as tests** | Stage 2 turns the probes into checks, CTest tests labelled `contract`: the latency 0, the tail as decided, a stereo output and nothing else, `Instrument|Synth` and `aumu`, the version the project's, and offline renders reaching the render factor (both formats, the switch included). | The contract is what a host sees, so a test should see it as a host does. | Checks in process only (they don't see the wrappers). |
| 8 | **The demo** | PT1–PT6 for the project owner. | | |

## The project owner's decision (2026-12-14)

The project owner chose every recommendation, both choices included (Decisions log):
- **The tail (1): C. the current patch's own**, computed when the host asks: the longer part's amp release, plus the reverb's time to −120 dB at its Size and Damp if it is on, plus the delay's at its time and Feedback if it is on, each from a table measured on the engine and rounded up; never 0 while an effect with a tail is on.
- **The CPU (6): not shown.** The Voices readout stays; the host's own meters show the plugin's CPU.
- The latency 0 (2), offline rendering (3), the buses (4) and the name, category, type and version (5) as built; the probes as `contract` tests (7); the demo (8).

## What stage 2 needs

- **The tail (recommendation 1, C as decided):** the tables of the reverb's time to −120 dB by Size and Damp and the delay's by time and Feedback, measured on the engine with [tail_candidates.hpp](../../tests/render/tail_candidates.hpp) and rounded up; the processor's `getTailLengthSeconds()` from them and the rows' values, test first: never under the measured time to −120 dBFS for every representative patch and variant of table 3, and no more than twice it.
- **The probes as tests** (recommendation 7), each check made to fail first by a deliberate break: a tail of 0 where one is decided, a mono layout accepted, the render factor ignored.
- **Docs:** this page's as built; [plugin-validation.md](../development/plugin-validation.md) for the `contract` tests; the validation how-to guide.

## What this pushes on

- **M1.12 task 4 (real hosts):** what REAPER, Logic Pro and Live do at a bounce's end and when freezing, with the tail as decided; whether Logic rescans a rebuilt AU whose version hasn't changed (its plug-in manager's reset and rescan, in the procedure).
- **M1.12 task 3:** the VST3 probe on Linux and Windows in Version CI.
- **M1.13:** PT1–PT6 measured on the demo.

## References

- Steinberg, VST3 SDK 3.8.0 (in `external/JUCE`): `ivstaudioprocessor.h` (`getTailSamples()`, `setupProcessing()`, `kNoTail`, `kInfiniteTail`), `ivsteditcontroller.h` (the restart flags).
- Apple, `AudioUnitProperties.h` (`kAudioUnitProperty_TailTime`, `kAudioUnitProperty_Latency`, `kAudioUnitProperty_OfflineRender`).
- JUCE 9.0.5: `juce_audio_plugin_client_VST3.cpp`, `juce_audio_plugin_client_AU_1.mm`, `juce_audio_plugin_client_Standalone.cpp`, `juce_PropertiesFile.cpp`, `JUCEUtils.cmake`, `docs/CMake API.md`.
