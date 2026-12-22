# How to validate the plugin

Validation work (M1.12) checks the plugin where users meet it: through the VST3, AU and Standalone wrappers, in validators, on every platform and in real hosts. It differs from the earlier milestones' work in three ways:
- **The unit under test is the built plugin,** not a class. What a host sees passes through JUCE's wrappers, which can drop or change what the processor says (M1.9 task 3 found they drop automation offsets). A check in process can't see that, so the checks that matter load the built bundle through its real entry points.
- **Most of the evidence is specifications and other people's code:** the VST3 SDK's comments, Apple's headers, JUCE's wrappers, pluginval's tests. Sylenth1 says little here; the demo, observed in a host, says the rest.
- **Some answers only real hosts give,** by hand. A written procedure the project owner follows, with what should happen at each step, stands in for a test there, and its results are recorded.

This guide is the validation-specific part of the process. Read [the common process](component-process.md) and [the interop guide](interop.md) first; this guide doesn't repeat them.

Begun 2026-12-14 from M1.12 task 1 ([host-contract.md](../plugin/host-contract.md)): stage 1's probes, and stage 2's checks built from them. Task 2 ([validators-and-state.md](../plugin/validators-and-state.md)) added reading a validator's source, the state probes, masking a validator's output, and their pitfalls. Task 3 ([platforms-and-window.md](../plugin/platforms-and-window.md)) added reading a version run's failures before it runs, and the editor in a real window. Task 4 ([host-checks.md](../plugin/host-checks.md)) added writing a procedure for someone else to run in real hosts. Each later task adds to it.

## Step 1 for validation: where the evidence is

- **The format's own specification,** read where the project already has it: the VST3 SDK in `external/JUCE/modules/juce_audio_processors_headless/format_types/VST3_SDK/pluginterfaces` (each call's comment says which thread may call it and when), and Apple's `AudioUnitProperties.h` in the macOS SDK. They say what a host may ask and what it means; quote them.
- **JUCE's wrappers** in `external/JUCE/modules/juce_audio_plugin_client`: what each format's call turns into on the processor, on which thread, under which lock. Task 1 found that VST3's `process()` sets the offline flag on the audio thread every block, and that AU's offline switch prepares the processor again under the callback lock: neither shows in the processor's code.
- **What JUCE's CMake writes** (`JUCEUtils.cmake`, `docs/CMake API.md`): the defaults behind the bundle's `Info.plist` and the VST3's `moduleinfo.json`.
- **The demo,** in a host, recorded as text: what it reports (its latency in REAPER's FX window, its outputs on the pin connector). The inventory's §18 holds the questions (PT1–PT6).
- **A validator's source at the tag in use,** not its README: clone it into a scratch folder at the pinned tag and read which test files its build compiles. Task 2 found pluginval v1.0.4's source holds a DPI test, an allocation test and an editor stress test that its CMake leaves out, so the released binary has none of them (`strings` on the binary confirms it).
- **What another platform's build will need,** before a version run: every tool the configure builds or downloads (pluginval, Steinberg's validator) brings its own dependencies per platform. Read its CMake for each platform's `REQUIRED` packages. Task 3 found the VST3 SDK's hosting examples ask for GTK 3 and gtkmm on Linux, through a flag the validator doesn't need.
- **What another standard library lacks:** compile the project's own translation units with `-fsyntax-only -Wpre-c++23-compat` (language features), and search the sources for the C++23 library parts the oldest supported library lacks (libstdc++ 12 for D8's GCC 12: `ranges::contains`, `ranges::find_last`, `ranges::to`, `views::zip`, `std::print` and others; GCC's status page lists them).
- **What a downloaded binary needs of the system,** before pinning it for a platform nobody here runs. Passing on macOS says nothing about its Linux build. Read the ELF's version requirements (`objdump -T`, or the `.gnu.version_r` section with a few lines of Python where there is no Linux `objdump`) and compare the highest `GLIBC_` with the minimum platform's. M1.12 task 3 found pluginval 2.0.0-beta3 needs glibc 2.38 and Ubuntu 22.04 has 2.35, after the version had been decided.
- **What a validator prints,** before wiring it in: Steinberg's validator prints each class ID, which JUCE derives from the identity codes. Run it once into a file, search the file for the codes in every form (whole, as hex, split by a GUID's dashes), and only then decide where its output may go.

## Step 2 for validation: the prototype

- **A probe host** loads the built plugin as a host does and prints what it reads. The offset hosts (M1.9 task 3) are the pattern: the VST3 module through its platform's entry point, the AU's factory registered in the probe's own process so nothing is installed. Their shared parts are in [vst3_host.hpp](../../tests/plugin/hosts/vst3_host.hpp) and [au_host.hpp](../../tests/plugin/hosts/au_host.hpp).
- **Renders compared byte for byte** answer "did the setting reach the engine" without reading the engine: an offline render that differs from the real-time one reached the render factor; one that is the same didn't.
- **A probe never prints the identity:** not the VST3 class ID (JUCE derives it from the codes), not the AU's subtype or manufacturer.
- **Measure the engine where it lives:** a question about the sound (how long a tail lasts) is measured on the engine with the representative patches ([tail_candidates.hpp](../../tests/render/tail_candidates.hpp)), not through a host.
- **A state probe follows a host's whole restore:** VST3's component `setState()` and then the controller's `setComponentState()`, with the two connected through `IConnectionPoint` (JUCE's controller finds the processor that way, in-process, without a host context). Read values back through the format (the controller, `AudioUnitGetParameter`), so what the format adds or scales is in the comparison. Task 2's probes: [vst3_state.cpp](../../tests/plugin/hosts/vst3_state.cpp), [au_state.cpp](../../tests/plugin/hosts/au_state.cpp).
- **The editor in a real window** ([window_report.cpp](../../tests/plugin/window_report.cpp)): the real editor on a fresh processor, added to the desktop as a borderless window as a host's view holds it, the main run loop run (`CFRunLoopRunInMode`, since JUCE's modal loops are compiled out). What only a window has: the accessibility tree from the editor's handler, a click posted by `triggerClick()` or VoiceOver's press, popups, tooltips and choosers as windows. JUCE's popups are desktop components named "menu"; the window server's list (`CGWindowListCopyWindowInfo`) counts the process's own windows, bounds only, without a permission.
- **Compare sessions by section** when two differ: the patch, the bank's slots, the seed. A byte count says only that they differ; the section says why.

## Step 3 for validation: the measurements

- **Each way a host can ask,** not only the usual one: task 1 rendered offline set up before activation, flagged in `process()` only, switched between activations, and (AU) switched after initialising.
- **Time the host's calls,** in relwithdebinfo: a call that prepares the processor under a lock holds the audio thread for that long.
- **What a host keeps:** a value the format can't say has changed (the tail) is read once; measure what a host would read, and when.

## A worked example: offline rendering (M1.12 task 1)

The question was whether a host's offline render reaches the engine's render oversampling factor (M1.8 task 5). The processor already chose the factor from `isNonRealtime()` at each prepare, tested in process. Reading the wrappers showed four ways in: VST3 `setupProcessing(kOffline)` before activation, VST3 `process()` flagged offline only, a VST3 switch between two activations, and AU's `OfflineRender` before or after initialising. The probes rendered one saved state each way and compared it with the real-time and the set-up-offline renders: every way that sets the plugin up reached the render factor, and the `process()` flag alone didn't (table 2 of [host-contract.md](../plugin/host-contract.md)). The SDK puts the process mode in `setupProcessing()`, so the plugin is right; the AU switch's 1.5 ms under the callback lock was the cost found on the way.

- **Before a version run, fix what reading found.** The run is fail-fast: a failure known in advance stops it and hides everything after.

## Step 4 for validation: building the window checks

- **A window test reads what doesn't depend on the mouse or on focus:** a popup's look, size, scale and items as it first shows; a tip's bounds and colours at `displayTip()`; a handler's title and value. M1.12 task 3's seven cases ([window_test.cpp](../../tests/plugin/window_test.cpp)) passed 25 runs in a row because each popup is read in the same turn of the loop that finds it.
- **Read what the message loop brings from inside the loop.** `MessageManager::callAsync()` right after the press queues a read behind the click. A poll between turns can miss a popup that opens and closes in one turn, which a slow build's loop does (MENU's case under ThreadSanitizer, 5 runs of 12). So run a new window test a dozen times under `tsan` too.
- **Close things without running the loop** to test a race: open the popup with a built click (it shows at once), then delete the editor in the next line.
- **Their own CTest label,** registered from the same executable with a Catch2 test spec (`anoesis_register_tests(target TEST_SPEC "[window]" LABELS window RUN_SERIAL TRUE)`), so `ctest -LE window` leaves the desktop alone.
- **The report and the tests share their helpers** ([window_support.hpp](../../tests/plugin/window_support.hpp)), so a number in the write-up and a check mean the same thing.

## Step 5 for validation: a procedure by hand

What only a real host shows (when it asks for the tail, what it records, how it routes a program change, its windows and its project file) is checked by a person following a written procedure. M1.12 task 4's is [host-checks.md](../plugin/host-checks.md).

- **Write it as a test.** Each check has a starting state anyone can reach (a named patch, a new project), steps of one action each named by what's on the screen, what should happen stated before it runs, and what to record when it differs.
- **Read every "should" against the code as built,** not against the decision or the write-up. Task 4's reading found that a restore with its bank file missing tells the user nothing: the decision said "reported", and the processor did record it, but the editor never read the record. A procedure written from the decision would have sent the project owner looking for a notice that couldn't appear. (It was fixed: the editor now tells a restore's or a default bank's failure once, at its tick.)
- **Name the format in each check,** and give each host a results table with a column per format, so a cell is one host, one format, one check.
- **Separate the host's policy from the plugin's fault.** Whether a value reported outside a gesture writes a lane is the host's choice; record it. A lost setting or a crash is the plugin's; fix it, test first where a test can reach it, then run the check again.
- **Say what can't be seen by hand** (a thread, a delay to the sample), and where a test covers it instead.
- **Keep the identity out of the results.** A host's scan log and auval's output print the codes; the procedure says not to paste them.
- **Script the host where it can be scripted, and read the editor through accessibility.** REAPER runs Lua (ReaScript) given on its command line, and a fresh resource folder (`-cfgfile` pointing at a scratch `reaper.ini`, `vstpath` at a scratch copy of the build) keeps the user's own setup out of it. A script can insert the plugin, write MIDI items, arm lanes, play, render, and read the host's view of each parameter and each lane's points. The editor's side is read through the macOS accessibility API, which the editor's handlers already serve: every control's title and value, the display line's notice. Measured this way, M1.12 task 4 ran 25 of REAPER's 32 checks for the VST3 and 18 for the AU, and the measurements found what an eye would have missed (a description without "edited"; a program change 0.2–0.4 s late in an offline render). The reusable part (a runner, a command server, the Lua helpers and the accessibility tools) is in [tools/host-checks/](../../tools/host-checks/) ([running REAPER by script](../plugin/host-checks.md#running-reaper-by-script)). Three cautions: an accessibility action is an instant gesture, so a held drag still needs a hand; read the API directly, not through System Events, whose values can be stale; and a host's project file and plug-in cache hold the identity codes in hex, so keep them in the scratch folder, never in the repo.

## Checking Linux's compiler on a Mac

Between version runs nothing here compiles with GCC, and a version run stops at its first few errors. M1.12 task 3 ran GCC 12 on the Mac instead and found about 400 messages. It shows what GCC 12 and its library reject. It doesn't link or run anything on Linux, and says nothing of MSVC. It also reads macOS's system headers, so it misses what glibc defines differently: `PTHREAD_STACK_MIN` is a number on macOS and a function call returning `long` in glibc, which failed the first `v0.2.0` tag run. For new code that uses `pthread.h`, `unistd.h` or the like, redefine the name as glibc has it in a copy of the file and compile that.

1. **Get the compiler.** `brew install gcc@12`. (Task 3 unpacked Homebrew's bottles into a temporary folder instead, to leave the machine as it was.)
2. **The code without JUCE** (`libs/dsp`, its tests and the render tool) builds as a whole. Configure a folder outside the repo, then build past each failure:

   ```sh
   cmake -S . -B /tmp/gcc12 -G Ninja -DCMAKE_BUILD_TYPE=Debug \
     -DBRUTALIS_ALLOW_ANY_COMPILER=ON -DBRUTALIS_BUILD_PLUGIN=OFF \
     -DCMAKE_C_COMPILER=gcc-12 -DCMAKE_CXX_COMPILER=g++-12 \
     -DCMAKE_OSX_SYSROOT="$(xcrun --show-sdk-path)"
   ninja -C /tmp/gcc12 -k 0
   ```

   Then run the tests it built (`ctest --test-dir /tmp/gcc12`): they find what libstdc++ and GCC's rounding do differently. CI's Linux is x86-64, where GCC fuses no multiply-adds by default, so build and run them again with `-DCMAKE_CXX_FLAGS=-ffp-contract=off`.

3. **Again with `-DCMAKE_CXX_FLAGS=-fsanitize=undefined`** and `-DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY`. GCC accepts fewer constant expressions under it, and CI's `asan` leg uses it. GCC has no sanitizer library for ARM Macs, so it compiles and doesn't link.
4. **The code that needs JUCE** can only be checked, not built. Take each project source's `-D` and `-I` options from `build/debug/compile_commands.json`, give JUCE's folders as `-isystem` (as the Linux build does), leave out `JUCE_MAC` and the AU's definitions, and run `g++-12 -fsyntax-only` with the warnings of a real Linux compile command, in its order: the project's, then JUCE's recommended set for GCC (`juce_recommended_warning_flags` in `external/JUCE/extras/Build/CMake/JUCEHelperTargets.cmake`). The project's alone missed two errors that the second version run found. Run it twice, the second time with `-fsanitize=undefined` (the third run's errors; `-fsyntax-only` is enough to show them). Add `-U__APPLE__ -U__APPLE_CC__ -U__APPLE_CPP__ -D__linux__=1 -include xlocale.h`. JUCE's headers then take their Linux side. Steinberg's headers ask for `endian.h`: a file of that name holding `#include <machine/endian.h>` stands in. Leave the AU's sources out.

## Common decisions

| Decision | The options seen | What decided it |
|---|---|---|
| Latency | report the true delay; report 0 | M1.7 task 8 (CN1): the effects' delay changes with each switch; 0 decided. |
| Tail | 0; a fixed bound; the patch's own; infinite | M1.12 task 1 measured the tails (nothing to 150 s to −120 dBFS by the patch) and found the formats can't announce a change; the owner's choice. |
| Buses | stereo only; also mono; several outputs | M1.12 task 1. |
| Steinberg's validator | through pluginval (`--vst3validator`); its own test | M1.12 task 2: its output holds the class IDs, which only its own test can mask. |
| pluginval's seed | random each run; fixed | M1.12 task 2: 307 random runs passed; the seed is in the log, and `--random-seed` replays it. |
| pluginval's version | the stable release; a beta with more tests | M1.12 task 3: the beta where it runs (macOS, Windows), the stable release where its binary can't start (Linux, by glibc). |
| Window checks | in the gate; their own label; hidden reports | M1.12 task 3: pluginval already opens the editor in a window every gate run; what a check reads when a popup first shows doesn't depend on focus. |

## Things to watch out for

- **Mask a tool's output before anything prints it, then search what is left.** Steinberg's validator prints class IDs that JUCE builds from the identity codes. M1.12 task 2's test masks every class-ID shape, then every form of each code (a word, hex in either byte order, split by a dash). It then searches the masked text for every form and prints nothing if one is left. Break the mask on purpose once, to see that the search catches it and that no log is written.
- **Compare a session's XML, not its bytes, when one value's length can change.** JUCE's binary header holds the XML's length, so a seed written one digit shorter (a leading zero) changes the header too. M1.12 task 2's duplicate check failed about one run in ten until it compared from `<?xml` on. Rerun a check that involves a random value many times before trusting it.
- **A probe's output is a report, not a test.** Stage 2 turns each finding into a check that fails when broken. M1.12 task 1's probes kept their reports and gained the checks, so the evidence and the test are one run (`ctest -L contract --output-on-failure`, or the host run by hand).
- **Build the tests once without fused multiply-add before a version run** (`-DCMAKE_CXX_FLAGS=-ffp-contract=off`, a folder outside the repo). It rounds as GCC and MSVC on x86-64 do, and it reproduced two of the fifth run's six Linux failures on the Mac ([testing.md](../development/testing.md#results-that-depend-on-the-platform)).
- **A static library inside a plugin must be position-independent on Linux.** macOS compiles all code that way, so nothing local shows a missing `POSITION_INDEPENDENT_CODE`; the fourth version run of M1.12 task 3 failed linking the VST3 on it. Give every static library a plugin links the property (JUCE's binary data has it already).
- **A flag set on a target can lose to one from a library it links.** Linked options come after the target's own, the last one given wins, and CMake drops an option it has already seen, so naming it again doesn't help. M1.12 task 3 turned a GCC warning off for every project target, and JUCE's recommended flags turned it back on in the plugin's; the second version run found it. Check a flag in a real compile command (`compile_commands.json`, or a failing command in CI's log), not in the CMake that sets it.
- **A bound needs both edges tested.** "Never under" alone passes for a tail of an hour. Test "no more than twice" as well (with a small absolute allowance for patches that stop at once), or a bound can drift far from the sound without failing.
- **Long renders and the gate.** The gate runs its tests one at a time. A tail that scales with a knob (the delay's with its time) can be tested at a tenth of it, and the full one run by hand as a hidden case (`[.][tail-bound]`).
- **Each term of a model needs a case that only it decides.** A bound checked against a few patches passes with a term removed if none of them needs it. M1.12 task 1's reverb-through-the-delay term outlasts both effects alone only when the two fall at one rate, and no patch did until break 8 passed the tests; a patch at that rate was added, and the break then failed.
- **A test runner can't be the active application on macOS 14 and later.** Activation is cooperative: `makeForegroundProcess()` does nothing, even after `setDockIconVisible(true)`. JUCE closes a popup at its mouse timer's next tick when no component of the process has focus and the mouse isn't over it, and hides a tooltip shown by hand when the mouse isn't over a component. Measure a popup or tip as it first shows; leave its life, and hover, to the hosts by hand.
- **JUCE's top-level popups don't take their target's LookAndFeel:** only `PopupMenu::setLookAndFeel()`, or JUCE's default. Check a popup's colours in a window, not the LookAndFeel's.
- **A popup's choice arrives later than its click.** JUCE delivers it with the message loop, and `withDeletionCheck()` looks at the target only when the popup closes, not when the choice arrives. An editor closed in between gets its menu's action run on a deleted object. M1.12 task 3's window test posted a choice and closed the editor before the loop ran: the program changed. Hold a `SafePointer` to the target in the callback.
- **A log that "is replaced" may be appended to.** pluginval appends to the file `--output-filename` names. M1.12 task 2 recorded it as replaced, and task 3 found five runs in it. Count a log's first lines after two runs.
- **Debug timings mislead:** the debug build prepares in 17–66 ms, relwithdebinfo in 1–3 ms.
- **A random edit through VST3 must leave out JUCE's MIDI CC parameters.** The controller lists 2,302 parameters, 2,080 of them "MIDI CC n|ch" (`JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS`). A value written to one arrives as a controller message and moves whatever knob the CC map gives it.
- **A program is selected on the controller.** A VST3 host's program menu sets the controller's program parameter, which calls `setCurrentProgram()`; the same value in `process()` reaches no program (banks.md). The AU's way is `kAudioUnitProperty_PresentPreset`.
- **Two live instances never share a seed** (a duplicated track gets its own). Close the saving instance before restoring its state into another, or compare without the seed.
- **A controller read with no message loop running can be stale.** JUCE passes some changes to the controller on the message thread; a probe that runs no loop reads what the controller cached. Compare the sessions themselves for what was saved.

## Pitfalls

| Pitfall | What happened | How it was found | The fix |
|---|---|---|---|
| **Serial tails added** | The tail first added the reverb's time to the delay's. That never fell short, but it reported more than twice the engine's time for the patches with both on at short settings. | The bound test's "no more than twice" check, on the effects and everything patches. | Model the reverb feeding the delay: the slower decay of the two, plus the overlapping echoes (host-contract.md, as built). |
| **A term no patch needed** | Removing the reverb-through-the-delay term passed every test: each patch's tail was decided by one effect alone. | A deliberate break (break 8) that passed. | A patch with the reverb's rate set to the delay's per-echo fall (Size 0.83 against 0.1 s at Feedback 100 %), measured 15.25 s against the 14.65 s the break would report. |
| **Probe options as one word** | pluginval ran its defaults when given `--sample-rates …` and `--block-sizes …`: each set of options went in as a single argument. | The run took the default time, and the log's "Testing with" lines showed the default rates. | zsh doesn't split an unquoted variable into words. Pass options as an array, or run the loop under `bash`. Check a run's log for the settings it used. |
| **AU values aren't host values** | Every stepped row of the corpus read back "wrong" through `AudioUnitGetParameter`. | 158–170 of 220 rows matched; every continuous one did. | JUCE's AU gives a parameter as its host value times its maximum (a step's index for a stepped row). Compare against that product. |
| **A flaky duplicate** | A duplicate's session differed from the original's "but for the seed" about one run in ten. | Rerunning the state host in a loop, with the two sessions written out when they differed: the first byte to differ was in JUCE's header. | The header holds the XML's length, and a seed with a leading zero is one digit shorter. Compare from `<?xml` on. |
| **A title bar shrank the editor** | The first window report opened the editor at 95 %, and the popup of 128 at 0.95 scale. | The editor's size, 1,252 × 644, against 676 for the design's height: 32 px short, a title bar's height. | With a fixed aspect, the constrainer fitted the bar and the content into the window. A host's view has no bar: open the editor borderless. |
| **Popups that weren't there** | MENU's popup at every scale, and the popup of 128 at 100 %, measured "none"; the 128 at 150 % was there. | The lifetime rows: a popup under the mouse stayed, one away from it closed within 200 ms. | JUCE's focus rule (above). Measure as it first shows. |
| **A flag that isn't a setup** | VST3's `process()` carries an offline flag that JUCE passes on every block; the factor follows only `setupProcessing()`. | The probe's "flagged offline only" render matched the real-time one. | None needed: the SDK sets the mode in `setupProcessing()`. Recorded so no one prepares on the audio thread to "fix" it. |

## Checklist (stage 1)

- [ ] The format's specification and JUCE's wrapper read for every call in question, with the thread each runs on.
- [ ] A probe through the built plugin's real entry points, printing no identity code.
- [ ] Every way a host can ask, not only the usual one.
- [ ] Timings in relwithdebinfo.
- [ ] The demo's questions in the inventory, for the project owner.
- [ ] A validator's output searched for the identity codes in every form before it goes anywhere.
- [ ] A state probe: the host's whole restore, values read back through the format, the corpus through each format.
- [ ] Before a version run: each tool's per-platform dependencies read, the oldest library's missing parts searched for, and what is found fixed first.
- [ ] In a window: what a host's user meets (the accessibility tree, a posted click, popups, the tooltip, a chooser closed under the editor), each measured as it first shows.
- [ ] By hand: each check's starting state, one-action steps, what should happen (read against the code as built) and what to record; a results table per host with a column per format; what can't be seen by hand named.

## Checklist (stage 2)

- [ ] Each finding a check in the probe, or in process where the format adds nothing, labeled so the gate runs it.
- [ ] Each check made to fail by a deliberate break, built alone, restored and touched afterwards; each term of a computed value broken too, with a case added for any break that passes.
- [ ] A computed value checked against the engine on both edges: never under, and not far over.
- [ ] For a window: each check independent of the mouse and focus, run many times in a row before it joins the gate.
- [ ] The gate's added time measured; long cases scaled down, with the full ones hidden and run by hand.
- [ ] The report's numbers recorded in the write-up's as built.
