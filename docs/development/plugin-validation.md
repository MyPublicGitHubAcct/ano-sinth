# Plugin validation (pluginval, Steinberg's validator and auval)

## Why validate in a host

Unit tests call the processor's C++ API directly. Hosts do much more:

- they scan the binary and open it cold and warm;
- they call into it from several threads;
- they change the sample rate and block size between runs;
- they save and restore state, automate parameters, and open the editor while audio is running.

Many real-world plugin bugs live only in that interaction: thread-safety problems, state that doesn't round-trip, NaNs, crashes on an unusual block size. A validator acts as a demanding host and runs all of these scenarios automatically.

## The tool

[pluginval](https://github.com/Tracktion/pluginval), by Tracktion, is the de facto open-source validator for VST3 and AU, on macOS, Linux, and Windows. Its strictness levels range from 1 to 10. Higher levels add tests (parameter thread safety, state restoration, editor automation) and more iterations.

We pin two releases, and `BRUTALIS_PLUGINVAL_VERSION` picks one (M1.12 task 3):

- **v2.0.0-beta3** on macOS and Windows. It builds tests that v1.0.4 leaves out: "Allocations during process", "Editor stress", "Non-releasing audio processing", "Discrete parameter state restoration", a locale check, and on Windows "Editor DPI Awareness".
- **v1.0.4**, the latest stable release, on Linux. The beta's Linux binary needs glibc 2.38 (its version requirements name `GLIBC_2.38` for libc and libm), and Ubuntu 22.04, the minimum Linux (D8) and the CI runner, has 2.35. On a newer Linux, set `-DBRUTALIS_PLUGINVAL_VERSION=2.0.0-beta3`.

pluginval is GPLv3, but we only run it. We never link it or ship it, so its license places no obligations on Brutalis.

## How it is wired in

- **Download.** [cmake/AnoesisPluginval.cmake](../../cmake/AnoesisPluginval.cmake) downloads the release zip for the current platform at configure time. It verifies the zip's **SHA-256** against hashes pinned in that file, then caches the binary in `.cache/pluginval/<version>/<platform>/` (gitignored). After the first configure, no further network access is needed. The macOS build is universal and notarized (Developer ID).
- **Test.** [tests/pluginval/CMakeLists.txt](../../tests/pluginval/CMakeLists.txt) registers a CTest test, `pluginval:VST3`. It runs pluginval at **strictness 10** on the built `Brutalis.vst3`, labeled `pluginval`. The test uses pluginval's default rates (44.1, 48 and 96 kHz) and its default block sizes (64 to 1024), plus **1, 37 and 4096**, the host blocks the invariants name (M1.12 task 2). JUCE stores the bundle path as a generator expression, so the test wraps it in `$<GENEX_EVAL:…>`. Without that wrapper, pluginval was handed the literal, unexpanded text.
- **Where it runs.** Every route that runs tests runs pluginval, because it is an ordinary CTest test:
  - `ctest`
  - `cmake --workflow --preset debug` / `relwithdebinfo` / `release`
  - `tools/check.sh`
  - every Version CI test leg
- **Logs.** One file, `build/<preset>/tests/pluginval/logs/pluginval-VST3.txt`, replaced each run. pluginval appends to a log it finds, so a CTest fixture (`pluginval:remove the last log`) removes it first.
- **The seed** is random each run, as decided in M1.12 task 2. It is the log's first line (`Random seed: 0x…`), and `--random-seed <seed>` replays the run.

```sh
ctest --preset debug -L pluginval          # only pluginval
ctest --preset debug -LE pluginval         # everything except pluginval
```

| Option | Default | Effect |
|---|---|---|
| `BRUTALIS_PLUGINVAL` | ON | Registers the pluginval test. |
| `BRUTALIS_PLUGINVAL_VERSION` | 2.0.0-beta3; 1.0.4 on Linux | The pinned release to run. Another version stops configure: it has no SHA-256. |
| `BRUTALIS_PLUGINVAL_EXECUTABLE` | empty | Uses this binary instead of downloading one (for offline builds or a newer pluginval). |
| `BRUTALIS_PLUGINVAL_STRICTNESS` | 10 | Strictness level, from 1 to 10. |

## Steinberg's VST3 validator

The VST3 SDK has its own host that checks a plugin against the specification: `validator`, in `public.sdk/samples/vst-hosting/validator`. It scans the classes, buses and parameters. It checks units and programs, state transitions, bus activation and arrangements, suspend and resume, and processing (threaded, silence flags, parameter flushes, variable block sizes). With `-e` it also tries every speaker arrangement on every bus: 537 tests in all. JUCE bundles only part of the SDK, without the validator, so it is built here. The SDK is MIT since 3.8 (`LICENSE.txt`, kept beside the built validator). We only build and run it. M1.12 task 2 decided all of this ([validators-and-state.md](../plugin/validators-and-state.md#as-built)).

- **Download and build.** [cmake/AnoesisVst3Validator.cmake](../../cmake/AnoesisVst3Validator.cmake) pins the SDK's tag, **`v3.8.1_build_84`**. At the first configure it does the following:
  - downloads the five GitHub tag archives the validator needs (`vst3sdk` and its submodules `vst3_base`, `vst3_pluginterfaces`, `vst3_public_sdk` and `vst3_cmake`, 13.5 MB);
  - checks each against its pinned **SHA-256**;
  - unpacks them into the SDK's folders;
  - builds the `validator` target with the SDK's own CMake, using this build's generator and compilers.

  On macOS the SDK's CMake wants Xcode's version from `xcodebuild` and stops without Xcode, so the module sets `XCODE_VERSION`; the command-line tools then build it. Only the validator and the license are kept, in `.cache/vst3sdk/<tag>/<platform>/` (gitignored), with the configure and build logs in `.cache/vst3sdk/<tag>/`. That takes about 13 s once; later configures use the cached validator.
- **Test.** [tests/vst3validator/CMakeLists.txt](../../tests/vst3validator/CMakeLists.txt) registers `validator:VST3`, labeled `pluginval` with pluginval. It runs [tools/vst3-validator-test.cmake](../../tools/vst3-validator-test.cmake) (`cmake -P`, so no shell is needed on Windows). The script runs the validator with `-e` on the built VST3 and fails if the validator does. The masked output goes to `build/<preset>/tests/vst3validator/validator-VST3.txt`, replaced each run, and to the screen. About 6 s in debug.
- **The identity codes stay out of its output.** The validator prints each class ID, and JUCE builds the class IDs from the manufacturer and plugin codes, as hex.
  - CTest passes the codes in the environment, as for auval.
  - The script masks every class ID (32 hex digits, or a dashed GUID) as `<class ID>`. It then masks any code left: as a word, and as hex in either byte order, whole or split by a dash. "Brutalis" stays readable.
  - It then searches for every one of those forms. **If one is left, it prints nothing and fails**, naming the mask as what to fix.
- **Why not through pluginval** (`--vst3validator`, which v1.0.4 has): pluginval prints the validator's output unmasked when it fails. The separate test also names the failing validator.

```sh
ctest --preset debug -R validator:VST3                       # only Steinberg's validator
ctest --preset debug -L pluginval                            # it and pluginval
BRUTALIS_MANUFACTURER_CODE=… BRUTALIS_PLUGIN_CODE=… \
  cmake -DVALIDATOR=<validator> -DPLUGIN=<Brutalis.vst3> -P tools/vst3-validator-test.cmake   # by hand
```

| Option | Default | Effect |
|---|---|---|
| `BRUTALIS_VST3_VALIDATOR` | ON | Registers `validator:VST3`, building the validator at configure if it isn't cached. |
| `BRUTALIS_VST3_VALIDATOR_EXECUTABLE` | empty | Uses this validator instead of building the pinned SDK's (offline builds, or a platform where the SDK doesn't build yet). |

## auval (Audio Units, macOS)

`auval` is Apple's own AU validator. Logic Pro and GarageBand run it before they load an AU, and refuse AUs that fail. That makes it the gate that matters for AU users. It checks:

- the component's description and properties;
- its channel configurations;
- render behavior across formats and sample rates;
- parameter and preset handling.

With `-strict`, it adds checks for behaviors Apple treats as required.

**The catch: auval only sees installed AUs.** macOS discovers Audio Units through a system registry (the `AudioComponentRegistrar` daemon), which scans `Components` folders. A component sitting in the build tree is invisible to it.

How it is wired in:

- [tests/auval/CMakeLists.txt](../../tests/auval/CMakeLists.txt) registers the CTest test `auval:AU`, labeled `auval`. It exists on macOS only and is skipped in sanitizer builds. Its AU type is `aumu`, because Brutalis is an instrument.
- The test runs [tools/auval-test.sh](../../tools/auval-test.sh), which:
  1. moves any already-installed `Brutalis.component` in `~/Library/Audio/Plug-Ins/Components` aside;
  2. copies the freshly built component there;
  3. refreshes the registry: it kills `AudioComponentRegistrar` (the daemon restarts on demand), then runs `auval -a`;
  4. runs `auval -strict -v aumu <subtype> <manufacturer>`;
  5. **always** removes the test copy, puts back what was there before, and refreshes the registry again. A `trap` handles this, so it happens on failure and Ctrl-C too.

  Only the per-user folder is touched; no `sudo` is needed. The test is `RUN_SERIAL` with a resource lock, so it never races another install.
- **The identity codes stay out of logs.**
  - CTest passes them to the script through environment variables, not on the command line.
  - The script masks them in auval's output as `<manufacturer>` and `<subtype>`. It matches whole words, so "Brutalis" stays readable.
  - In the CI release job, GitHub's secret masking applies as well.

```sh
ctest --preset debug -L auval                 # only auval
tools/auval-test.sh <Plugin.component> aumu   # by hand (needs BRUTALIS_AU_MANUFACTURER / _SUBTYPE)
```

| Option | Default | Effect |
|---|---|---|
| `BRUTALIS_AUVAL` | ON | Registers the auval test (macOS only). |

## The offset hosts

pluginval and auval check that the plugin behaves as a plugin. They don't check that an automation point reaches the output at its sample, which needs the shims in front of JUCE's entry points ([host-bridge.md](../interop/host-bridge.md#as-built)). Two minimal hosts in [tests/plugin/hosts/](../../tests/plugin/hosts/) check that end to end, on the built plugin:

- **`offsets:VST3`** ([vst3_offsets.cpp](../../tests/plugin/hosts/vst3_offsets.cpp)) loads the built VST3 the way a host does on each platform:
  - macOS: the bundle, through `bundleEntry`;
  - Windows: the DLL, through `InitDll`;
  - Linux: the `.so`, through `ModuleEntry`.

  It renders a held chord in blocks of 512 and checks that a jump in Main Volume at offset 0, 200 or 511 first moves the output at that sample.
- **`offsets:AU`** ([au_offsets.cpp](../../tests/plugin/hosts/au_offsets.cpp), macOS) registers the built AU's factory in its own process, under a made-up description, so nothing is installed. It checks `AudioUnitSetParameter` and an immediate scheduled event at offsets 0 and 200. It also checks that a 64-frame ramp from offset 200 first moves the output at 224, the plugin's 32-sample grid.
- Each host renders every case twice without the change, and the two renders must be identical. Every render is a new instance given the same saved state (the VST3 component's `setState()`, the AU's `kAudioUnitProperty_ClassInfo`), as a reopened project gives it. The state holds the engine's seed, so the drift, on by default since M1.9 task 4, is the same in every render ([session-state.md](../interop/session-state.md#as-built)). This also runs the session's save and load through both formats' real entry points.

Both are labeled `offsets`, so every route that runs tests runs them, `tools/check.sh` included. Like pluginval and auval, they are skipped in sanitizer builds.

```sh
ctest --preset debug -L offsets        # only the offset hosts
```

## The contract hosts

Two more hosts, from M1.12 task 1 ([host-contract.md](../plugin/host-contract.md#as-built)), check what a host reads from the built plugin against the decided contract. Each prints a report (Markdown tables) and one line per check, and fails if any check does:

- **`contract:VST3`** ([vst3_contract.cpp](../../tests/plugin/hosts/vst3_contract.cpp)) checks:
  - the class's category, name, vendor, `Instrument|Synth` and version;
  - the buses, and the arrangements accepted and refused;
  - latency 0 and a finite tail at three rates;
  - each way a host asks for an offline render, against the real-time and set-up-offline renders;
  - the tail growing when automation turns the reverb on.
- **`contract:AU`** ([au_contract.cpp](../../tests/plugin/hosts/au_contract.cpp), macOS) checks the same through the AU:
  - the Info.plist's type, name and version;
  - the channel configuration and buses, with mono refused;
  - latency, tail and offline renders, with `OfflineRender` set before or after initialising.

  It registers the factory in-process like `offsets:AU`.

CMake passes each host the project's version. Neither prints an identity code. Both are labeled `contract` and, like the others, are skipped in sanitizer builds.

```sh
ctest --preset debug -L contract       # only the contract hosts
```

## The state hosts

Two more hosts, from M1.12 task 2 ([validators-and-state.md](../plugin/validators-and-state.md#as-built)), take the session through each format's real entry points. Each prints its tables and a line per check, and fails if any check does:

- **`state:VST3`** ([vst3_state.cpp](../../tests/plugin/hosts/vst3_state.cpp)) restores as a host does: the component's `setState()`, then the controller's `setComponentState()`. It checks:
  - a new and an edited state, restored and saved again as the same bytes, with every value to the bit;
  - a save made after program 3 is selected on the controller, before its block and after it: both hold program 3's patch;
  - a duplicate: the same session but for its seed;
  - every session in [tests/golden/sessions/](../../tests/golden/sessions/), with every row read back through the controller to the bit;
  - restores while another thread processes, and on the processing thread: every sample finite.
- **`state:AU`** ([au_state.cpp](../../tests/plugin/hosts/au_state.cpp), macOS) checks the same through `kAudioUnitProperty_ClassInfo` and `PresentPreset`, plus:
  - the 512 factory presets;
  - the present preset's name kept;
  - another component's ClassInfo refused.

  It registers the factory in-process like `offsets:AU`.

Both are labeled `state` and, like the others, are skipped in sanitizer builds.

```sh
ctest --preset debug -L state          # only the state hosts
```

## What is not covered (yet)

- **Sanitizer builds** (`asan`, `tsan`) skip pluginval, auval and the offset hosts. An ASan-instrumented plugin can't be loaded into a host that wasn't built with ASan: the ASan runtime has to be present from process start.
- **AU through pluginval.** pluginval validates the VST3 only. auval covers the AU, and the processing code behind the two formats is the same.
- **Steinberg's validator on Linux and Windows.** It has only been built on macOS. Version CI (M1.12 task 3) is the first to build the SDK with GCC 12 and MSVC.
- **On Linux, pluginval's allocation and editor-stress tests.** v1.0.4's build leaves them out, and the beta that has them doesn't start there. macOS runs them in the gate.
- **pluginval's larger-block test.** 2.0.0-beta3 skips it for VST3.

## Evidence that it works (2026-11-13)

pluginval:

- **Pass.** The Phase 0 plugin passes every strictness-10 test on macOS (Apple Clang, debug) in about 16 s. The tests cover scanning, cold and warm open, info, programs, editor, editor-while-processing, audio processing, non-releasing processing, state, state restoration, automation, parameters, background-thread state, parameter thread safety, and buses.
- **Fail.** To prove it catches real bugs, `processBlock` was temporarily changed to output NaNs. The test then failed with `NaNs found in buffer`, and the change was reverted.

auval:

- **Pass.** The debug AU passes `auval -strict` (`AU VALIDATION SUCCEEDED`, about 12 s), and the output contains neither identity code.
- **Fail.** Wrong codes make the test fail, because auval can't find the component.
- **Restore.** A dummy `Brutalis.component` that was installed beforehand was put back intact after the test.

## Bumping the pluginval version

1. In `cmake/AnoesisPluginval.cmake`, add the version's three SHA-256 values (`shasum -a 256 pluginval_*.zip`, each zip downloaded twice) and change the default of `BRUTALIS_PLUGINVAL_VERSION`.
2. Read which glibc the Linux binary needs (`objdump -T pluginval | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1` on Linux). It must be no more than 2.35, or Linux keeps the older version.
3. An existing build folder keeps the version in its cache: pass `-DBRUTALIS_PLUGINVAL_VERSION=<version>` once.
4. Run `tools/check.sh`. Old cached versions in `.cache/pluginval/` can be deleted.

## Bumping the VST3 SDK

1. Update `ANOESIS_VST3_SDK_TAG` in `cmake/AnoesisVst3Validator.cmake`.
2. Download each of the five archives twice (`https://github.com/steinbergmedia/<repo>/archive/refs/tags/<tag>.tar.gz`). Check that the two downloads' hashes agree, then replace the five SHA-256 values.
3. Run `tools/check.sh`. Old tags in `.cache/vst3sdk/` can be deleted.

## References

- The VST3 SDK's validator: `public.sdk/samples/vst-hosting/validator` in [vst3_public_sdk](https://github.com/steinbergmedia/vst3_public_sdk), and Steinberg's [VST 3 developer portal](https://steinbergmedia.github.io/vst3_dev_portal/).
- pluginval README and the [testing-plugins guide](https://github.com/Tracktion/pluginval/blob/develop/docs/Testing%20plugins%20with%20pluginval.md).
- Apple: `man auval`, and "Audio Unit Programming Guide" (validation section).
- JUCE `AudioProcessor` documentation on thread safety and state (`external/JUCE/modules/juce_audio_processors_headless`).
