# How to validate the plugin

Validation work (M1.12) checks the plugin where users meet it: through the VST3, AU and Standalone wrappers, in validators, on every platform and in real hosts. It differs from the earlier milestones' work in three ways:
- **The unit under test is the built plugin,** not a class. What a host sees passes through JUCE's wrappers, which can drop or change what the processor says (M1.9 task 3 found they drop automation offsets). A check in process can't see that, so the checks that matter load the built bundle through its real entry points.
- **Most of the evidence is specifications and other people's code:** the VST3 SDK's comments, Apple's headers, JUCE's wrappers, pluginval's tests. Sylenth1 says little here; the demo, observed in a host, says the rest.
- **Some answers only real hosts give,** by hand. A written procedure the project owner follows, with what should happen at each step, stands in for a test there, and its results are recorded.

This guide is the validation-specific part of the process. Read [the common process](component-process.md) and [the interop guide](interop.md) first; this guide doesn't repeat them.

Begun 2026-12-14 from M1.12 task 1's stage 1 ([host-contract.md](../plugin/host-contract.md)). Each later task adds to it.

## Step 1 for validation: where the evidence is

- **The format's own specification,** read where the project already has it: the VST3 SDK in `external/JUCE/modules/juce_audio_processors_headless/format_types/VST3_SDK/pluginterfaces` (each call's comment says which thread may call it and when), and Apple's `AudioUnitProperties.h` in the macOS SDK. They say what a host may ask and what it means; quote them.
- **JUCE's wrappers** in `external/JUCE/modules/juce_audio_plugin_client`: what each format's call turns into on the processor, on which thread, under which lock. Task 1 found that VST3's `process()` sets the offline flag on the audio thread every block, and that AU's offline switch prepares the processor again under the callback lock: neither shows in the processor's code.
- **What JUCE's CMake writes** (`JUCEUtils.cmake`, `docs/CMake API.md`): the defaults behind the bundle's `Info.plist` and the VST3's `moduleinfo.json`.
- **The demo,** in a host, recorded as text: what it reports (its latency in REAPER's FX window, its outputs on the pin connector). The inventory's §18 holds the questions (PT1–PT6).

## Step 2 for validation: the prototype

- **A probe host** loads the built plugin as a host does and prints what it reads. The offset hosts (M1.9 task 3) are the pattern: the VST3 module through its platform's entry point, the AU's factory registered in the probe's own process so nothing is installed. Their shared parts are in [vst3_host.hpp](../../tests/plugin/hosts/vst3_host.hpp) and [au_host.hpp](../../tests/plugin/hosts/au_host.hpp).
- **Renders compared byte for byte** answer "did the setting reach the engine" without reading the engine: an offline render that differs from the real-time one reached the render factor; one that is the same didn't.
- **A probe never prints the identity:** not the VST3 class ID (JUCE derives it from the codes), not the AU's subtype or manufacturer.
- **Measure the engine where it lives:** a question about the sound (how long a tail lasts) is measured on the engine with the representative patches ([tail_candidates.hpp](../../tests/render/tail_candidates.hpp)), not through a host.

## Step 3 for validation: the measurements

- **Each way a host can ask,** not only the usual one: task 1 rendered offline set up before activation, flagged in `process()` only, switched between activations, and (AU) switched after initialising.
- **Time the host's calls,** in relwithdebinfo: a call that prepares the processor under a lock holds the audio thread for that long.
- **What a host keeps:** a value the format can't say has changed (the tail) is read once; measure what a host would read, and when.

## A worked example: offline rendering (M1.12 task 1)

The question was whether a host's offline render reaches the engine's render oversampling factor (M1.8 task 5). The processor already chose the factor from `isNonRealtime()` at each prepare, tested in process. Reading the wrappers showed four ways in: VST3 `setupProcessing(kOffline)` before activation, VST3 `process()` flagged offline only, a VST3 switch between two activations, and AU's `OfflineRender` before or after initialising. The probes rendered one saved state each way and compared it with the real-time and the set-up-offline renders: every way that sets the plugin up reached the render factor, and the `process()` flag alone didn't (table 2 of [host-contract.md](../plugin/host-contract.md)). The SDK puts the process mode in `setupProcessing()`, so the plugin is right; the AU switch's 1.5 ms under the callback lock was the cost found on the way.

## Common decisions

| Decision | The options seen | What decided it |
|---|---|---|
| Latency | report the true delay; report 0 | M1.7 task 8 (CN1): the effects' delay changes with each switch; 0 decided. |
| Tail | 0; a fixed bound; the patch's own; infinite | M1.12 task 1 measured the tails (nothing to 150 s to −120 dBFS by the patch) and found the formats can't announce a change; the owner's choice. |
| Buses | stereo only; also mono; several outputs | M1.12 task 1. |

## Things to watch out for

- **A probe's output is a report, not a test.** Stage 2 turns each finding into a check that fails when broken.
- **Debug timings mislead:** the debug build prepares in 17–66 ms, relwithdebinfo in 1–3 ms.

## Pitfalls

| Pitfall | What happened | How it was found | The fix |
|---|---|---|---|
| **A flag that isn't a setup** | VST3's `process()` carries an offline flag that JUCE passes on every block; the factor follows only `setupProcessing()`. | The probe's "flagged offline only" render matched the real-time one. | None needed: the SDK sets the mode in `setupProcessing()`. Recorded so no one prepares on the audio thread to "fix" it. |

## Checklist (stage 1)

- [ ] The format's specification and JUCE's wrapper read for every call in question, with the thread each runs on.
- [ ] A probe through the built plugin's real entry points, printing no identity code.
- [ ] Every way a host can ask, not only the usual one.
- [ ] Timings in relwithdebinfo.
- [ ] The demo's questions in the inventory, for the project owner.
