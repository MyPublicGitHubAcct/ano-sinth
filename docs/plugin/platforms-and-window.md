# Every format on every platform, and the editor in a real window

M1.12 task 3: what the plugin is on Linux and Windows, which only Version CI builds, and what its editor does in a real window, which the headless harness can't open. This page covers:

- **Theory:** what a version run can find that the local gate can't, and what a window adds to a component.
- **The evidence:** what has changed since the last version run; the workflow, the VST3 SDK's build and GCC 12's library read for what will fail; pluginval's DPI test at v1.0.4 and in the 2.0 betas; JUCE 9.0.5's popups, tooltips, file choosers and accessibility in a window.
- **The prototype:** Steinberg's validator rebuilt as Linux needs it; the project's own code compiled for C++23 features GCC 12 lacks; pluginval 2.0.0-beta3 on the plugin; a hidden report that opens the editor in a window on the desktop ([window_report.cpp](../../tests/plugin/window_report.cpp)).
- **What it measured**, **the recommendations** for the project owner, and what stage 2 needs.

**Status:** stage 1 done (2026-12-15): the evidence gathered and the candidates measured, but for the version run itself, which the project owner starts (below). The project owner chose every recommendation on 2026-12-15, the five choices included ([the decision](#the-project-owners-decision-2026-12-15)). Stage 2 built them the same day ([as built](#as-built)). **Still open:** the version run, then 0.2.0 and its tag.

## Theory

### What a version run finds

Every commit passes the local gate on macOS: Apple Clang, libc++, and the macOS SDK. Linux (GCC 12, libstdc++) and Windows (MSVC, its own standard library) build the code only when a version is cut ([ci.md](../development/ci.md)). Between two version runs, three kinds of fault build up unseen:

- **Library features one standard library has and another lacks.** C++23 is the language level everywhere, but each library ships its parts at its own pace. libc++ in Apple Clang 21 has `std::ranges::contains`; libstdc++ gained it in GCC 13, and the minimum Linux (D8) has GCC 12.
- **Warnings one compiler gives and another doesn't.** Each runs with warnings as errors. MSVC's `/W4` and GCC's `-Wall -Wextra` flag things Clang's set passes, and the reverse.
- **What a platform's build needs.** A tool built at configure time (pluginval's download, Steinberg's validator) brings its own dependencies, which differ per platform.

The run is fail-fast: Linux first, and the first failure cancels everything after it. A fault known before the run is worth fixing first, or the run stops on it and says nothing of the rest.

### What a window adds

A JUCE component draws and takes mouse events without a window ([editor.md](../gui/editor.md)): the headless harness draws into images and builds mouse events by hand. Some of JUCE exists only with a window (a *peer*):

- **Accessibility.** `Component::getAccessibilityHandler()` returns null unless the component is on a peer, so a screen reader sees nothing of a headless component. The tests built each handler by hand (`createAccessibilityHandler()`). What the screen reader walks, the tree under the window's handler, exists only in a window.
- **Asynchronous calls.** `Button::triggerClick()` posts a message, and so does a VoiceOver "press", which calls it. A headless test that never runs the message loop never sees the click.
- **Desktop windows of their own.** A popup menu, a tooltip shown on the desktop and the system's file chooser are windows. JUCE keeps a popup open or closes it from its own timer, by the mouse's position and which application is active.

## The evidence

### Since the last version run

The last Version CI run was the `v0.1.0` tag run on 2026-11-13, and a Linux-only dispatch the day after. Since then: **185 commits**, about **48,000 lines** of code in `libs/` and `plugin/` (23,300 in `libs/dsp`, 15,200 in `plugin/`, 9,900 in `libs/gui` and `libs/interop`) and 352,000 in `tests/` (mostly golden data). At `v0.1.0` the tests were Phase 0's 96; now there are **1,649**, among them every host test (`offsets`, `contract`, `state`), `validator:VST3` and the golden renders. **None of them has run on GCC or MSVC.**

### The workflow ([version-ci.yml](../../.github/workflows/version-ci.yml))

- **Every format is built on every platform already:** `brutalis_formats` is VST3 and Standalone everywhere, plus AU on macOS, as at `v0.1.0`. The Standalone has been built by every leg since; **no test launches it**.
- **The VST3 hosts build on all three platforms:** `vst3_host.hpp` loads the module with `CFBundle`, `LoadLibraryW` or `dlopen`. The AU hosts are macOS only. So `offsets:VST3`, `contract:VST3` and `state:VST3` will run for the first time on Linux and Windows.
- **Linux runs everything under `xvfb-run`**, because pluginval opens the editor. The headless tests' claim that they need no display (editor.md, recommendation 9) can't be confirmed under it.
- **Nothing in the workflow has to change for this task**, unless a decision below changes pluginval.

### Steinberg's validator on Linux

The validator is built at configure time with the SDK's own CMake ([AnoesisVst3Validator.cmake](../../cmake/AnoesisVst3Validator.cmake)), with `SMTG_ENABLE_VST3_HOSTING_EXAMPLES=ON`. In the SDK at `v3.8.1_build_84`, that flag adds `editorhost` and `audiohost` to the configure, and on Linux `editorhost`'s `CMakeLists.txt` says:

```cmake
find_package(X11 REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GTK3 REQUIRED gtk+-3.0)
pkg_check_modules(GTKMM3 REQUIRED gtkmm-3.0)
```

The Linux job installs neither GTK 3 nor gtkmm, so **the SDK's configure fails on Linux, and with it the project's configure** (`FATAL_ERROR`, "Could not build the VST3 validator"). The `debug` leg stops before compiling anything. The `asan` leg skips the validator. The `validator` target itself is added whatever that flag says (`public.sdk/samples/vst-hosting/validator/CMakeLists.txt` is not behind it), so it isn't needed.

### GCC 12's library

libstdc++ 12 lacks several C++23 library parts that Apple's libc++ has. The project's own sources (not JUCE's) use two of them:

| Where | What | libstdc++ since |
|---|---|---|
| [host_contract.cpp:166](../../plugin/source/host_contract.cpp#L166) (task 1) | `std::ranges::contains` | GCC 13 |
| [filter_report.cpp:647](../../tests/dsp/filters/filter_report.cpp#L647), [oversampler_test.cpp:338](../../tests/dsp/resampling/oversampler_test.cpp#L338) | `std::ranges::find_last_if` | GCC 13 |

Each is a compile error on GCC 12. MSVC has both.

### MSVC's usual traps, searched

- **Functions MSVC deprecates** (`getenv`, `fopen`, `localtime` and the like: C4996, an error under `/WX`): only in the probes built outside the build (the resize and WebView probes, the libm probe), and in `golden.cpp`, which already uses `_dupenv_s` on MSVC.
- **`std::filesystem::path::c_str()`**, which is `wchar_t` on Windows: not used.
- **Shadowing, conversions, unused parameters:** the project's Clang flags (`-Wshadow-all`, `-Wconversion`, `-Wsign-conversion`) are at least as strict. What MSVC alone flags (C4127 on a constant condition, C4702 on unreachable code in release) is the run's to show.
- **A `std::array` iterator that is a pointer only in libc++** (a memory from M1.10): no new case found.

### pluginval's DPI test

The test task 2 handed on is **"Editor DPI Awareness"** in pluginval's `EditorTests.cpp`. It is compiled only on Windows with `JUCE_WIN_PER_MONITOR_DPI_AWARE`. It opens the editor once under `juce::ScopedDPIAwarenessDisabler` and checks nothing else: that the editor opens with the thread's DPI awareness off, as an older host would have it.

- **v1.0.4** (what the build uses) leaves `EditorTests.cpp` out of its build, as task 2 found.
- **pluginval 2.0** (`develop`, `VERSION` 2.0.0) builds it, with `ExtremeTests.cpp` and a locale test. Its releases are betas: **`v2.0.0-beta1` to `beta3`**, published 2026-10-13 and 14, with macOS, Linux and Windows zips, the macOS app signed by Tracktion. Its tests beyond v1.0.4's: "Allocations during process" (strictness 9), "Process called with a larger than prepared block size" (8, which skips VST3), "Discrete parameter state restoration" (8), "Editor stress" (6), "Non-releasing audio processing" (6), "Editor DPI Awareness" (3, Windows) and the locale check (1).
- **JUCE's disabler acts only on a thread that is per-monitor aware** (`juce_Windowing_windows.cpp`). A test of our own would have to check that first, or it passes without testing anything.

### JUCE 9.0.5 in a window

- **The accessibility tree.** An `AccessibilityHandler`'s children come from the component's focus traverser, so a component that isn't a focus container reports none, and the editor's handler lists every accessible component under it directly, in reading order: top to bottom, left to right.
- **Popups.** A top-level popup takes its LookAndFeel from `PopupMenu::setLookAndFeel()` or, if none was set, from JUCE's default (`MenuWindow::findLookAndFeel()`), **not from its target**. libs/gui's `showMenu()` sets none.
  - A popup's mouse timer (20 Hz) closes it when no component of the process has focus and the mouse isn't over it. "Has focus" first asks `isForegroundOrEmbeddedProcess()`, which on macOS is `[NSApp isActive]`, the embedded half being Windows-only.
  - A popup is invalid when `componentAttachedTo != options.getTargetComponent()`, and **both are `WeakReference`s**: when the target is deleted, both become null and compare equal. So a popup whose target is deleted is never closed for it. `withDeletionCheck()` only makes the choice return 0.
- **The tooltip window.** A `TooltipWindow` given a parent is that parent's child, placed and clamped inside it. Its timer hides a tip shown by hand (`displayTip()`) at the next tick unless the mouse is over a JUCE component.
- **The file chooser.** `~FileChooser` clears its callback first, and only then destroys its native part, which closes the panel (`juce_FileChooser.cpp`, `juce_FileChooser_mac.mm`). The panel's completion block holds a `SafePointer` to the native part. While open, the chooser's native component is modal (`enterModalState(true)`).
- **The editor's members:** `chooser` (the `ChooserAsker`) is declared before `browsing` (the `Browser`, whose answers capture it), so it is destroyed after it. That is safe only if no answer can run during the teardown.
- **macOS 14 and later** make activation cooperative: `[NSApp activateIgnoringOtherApps:]` no longer takes activation from the active application. A test runner started from a terminal can't make itself active, even after turning itself into a foreground application (`Process::setDockIconVisible(true)`). A plugin needs none of it, because it shares its host's `NSApp`, which is active while the host is.

## The prototype

- **Steinberg's validator rebuilt** from the five pinned archives (their SHA-256 checked again) with `SMTG_ENABLE_VST3_HOSTING_EXAMPLES=OFF`, everything else as the build does it, and run with `-e` on the debug VST3. Only the result line was read; the log, which holds the class IDs, was deleted.
- **A search for C++23 features** in the project's 368 translation units: each compiled with `-fsyntax-only -Wpre-c++23-compat` from the debug build's compile database, and the sources searched for the C++23 library names libstdc++ 12 lacks.
- **pluginval 2.0.0-beta3** (macOS zip, SHA-256 `d13c2601…84ac3`) run with the gate's options (strictness 10, blocks 1–4096) on the relwithdebinfo VST3. Only the per-test lines were read, then the logs deleted.
- **The window report** ([window_report.cpp](../../tests/plugin/window_report.cpp), `brutalis_plugin_tests "[window-report]"`, hidden, macOS only). It opens the real `PluginEditor` on a fresh processor as a borderless window of its own, with the system's chooser as its asker and libs/gui's real popups, and runs the main run loop. Its five cases:
  1. opening, focus, and the accessibility tree walked from the editor's handler, at 100 % and 150 %;
  2. MENU pressed through its handler, through `triggerClick()` and by a built click; MENU's popup and the popup of 128 measured on the screen at 100, 150 and 200 %; the editor closed while the popup of 128 is open;
  3. a `ChooserAsker` destroyed while its panel is open; the editor's Bank > Load... opened and the editor closed while it is open;
  4. the tooltip window, shown by hand at the display line and the editor's corner, at 100 % and 150 %;
  5. the editor's CPU in the window for 3 s at rest, playing and automated, at 100 % and 150 %.

  The window server's list (`CGWindowListCopyWindowInfo`, bounds only, no permission needed) counts this process's windows. Cases 2 and 3 also ran under ASan and UBSan, and case 2 in debug.

The first runs used a window with a title bar. With the editor's fixed aspect, the window took the bar's 32 px out of the content and opened the editor at 95 % (1,252 × 644). A host's view has no bar, so the report uses a borderless window.

Every measurement is on this machine (Apple Silicon, macOS 27, one display with a 2,005 × 1,280-point work area), in relwithdebinfo unless the table says otherwise. Times vary by about 10 % from run to run; each table is one run.

## What it measured

### Table 1: the build, read and rebuilt

| | value |
|---|---|
| the five SDK archives at `v3.8.1_build_84` | the same SHA-256 as pinned |
| the validator with the hosting examples off: configure and build | passes, 6 s; `editorhost` and `audiohost` not configured |
| that validator on the debug VST3, `-e` | 537 tests passed, 0 failed |
| translation units with a C++23 language feature (`-Wpre-c++23-compat`) | 0 of 368 |
| C++23 library parts libstdc++ 12 lacks | 2: `ranges::contains` (1 use), `ranges::find_last_if` (2) |

### Table 2: pluginval 2.0.0-beta3, strictness 10

| | value |
|---|---|
| result | SUCCESS |
| time (relwithdebinfo) | 24.4 s (v1.0.4: 17.6–20.0 s, task 2) |
| "Allocations during process" | ran at 44.1 kHz, blocks 1–4096; passed |
| "Non-releasing audio processing" | ran, blocks 1–4096; passed |
| "Editor stress" | the editor with processing released, and at a sample rate and block size of 0; passed |
| "Discrete parameter state restoration", the locale check | passed |
| "Process called with a larger than prepared block size" | skipped for VST3 |
| "Editor DPI Awareness" | not on macOS |

### Table 3: opening and the accessibility tree

| | value |
|---|---|
| construct, add to the desktop, show | 59 ms |
| the message thread's CPU over the first 0.56 s | 90 ms |
| the editor at 100 % | 1,252 × 676 |
| the editor's own handler | role unspecified, no title |
| handlers under it | 174, **every one its direct child** |
| the reader's order, first 16 | (none), (none), (none), Part Select, (none), Previous program, Next program, Rename, Program, Browse, MENU, Solo, Sync, Osc A1, Osc A1 Retrig, Osc A1 Invert |
| roles | 87 sliders, 30 combo boxes, 27 toggle buttons, 6 buttons, 3 groups, 1 static text, 20 unspecified |
| with a value / with a press action | 147 / 66 |
| rows' controls showing / reached | 120 / 120 |
| rows' controls hidden (the other part, other pages) and reached | 0 |
| **with no title** (not ignored, not a group) | **8**: the editor's resize corner, the design, the display line (static text, no value either), the browser line, the readouts, the meter, one panel, the keyboard |
| Cutoff A's handler | title "Filter A Cutoff", value "5.00" |
| its screen bounds at 100 % / 150 % | 46 × 64 / 69 × 96: it follows the zoom |
| handlers at 150 % | 174 |

### Table 4: MENU pressed, and focus

| how | a popup at once | a popup after | items |
|---|---|---|---|
| the handler's press (VoiceOver's) | no | 14–35 ms | 9 |
| `triggerClick()` | no | 8–16 ms | 9 |
| a click built by hand (the headless tests') | yes | 0 ms | 9 |

| | value |
|---|---|
| the test runner the active application, as started | no |
| after `makeForegroundProcess()` | no |
| after `setDockIconVisible(true)` and `makeForegroundProcess()` | no |
| the editor's window focused | yes |
| the popup of 128 opened under the mouse, the runner not active | gone after 24 ms in one run, open after 1.5 s in another |
| a popup opened away from the mouse | gone at the timer's next tick (under 200 ms) in every run |

### Table 5: the popups on the screen

Measured as each first shows.

| popup | scale | size on the screen | items | columns | item height (its own) | its scale on the screen | fits the work area |
|---|---|---|---|---|---|---|---|
| MENU | 100 % | 156 × 166 | 9 | 1 | 22 | 1.00 | yes |
| MENU | 150 % | 234 × 249 | 9 | 1 | 22 | 1.50 | yes |
| MENU | 200 % | 312 × 332 | 9 | 1 | 22 | 2.00 | yes |
| the 128 programs | 100 % | 544 × 708 | 128 | 4 | 22 | 1.00 | yes |
| the 128 programs | 150 % | 816 × 1,062 | 128 | 4 | 22 | 1.50 | yes |
| the 128 programs | 200 % | 1,088 × 1,232 | 128 | 4 | 22 | 2.00 | yes |

| the look | value |
|---|---|
| the editor's LookAndFeel | `anoesis::gui::ThemeLook`: popup background `#FFFFFF`, the panel `#F5F3ED` |
| **every popup's** | **`juce::LookAndFeel_V4`**, background **`#323E44`** |

### Table 6: the editor closed under a popup and a chooser

| case | value |
|---|---|
| the editor closed while the popup of 128 is open, the mouse over it | **the popup still open 2 s later**; the program unchanged |
| the same, the mouse elsewhere (debug, ASan) | gone after 38 and 111 ms, by the focus rule |
| ASan and UBSan, the popup case | no report |

| chooser case | modal at launch | this process's windows: before / open / after | the panel | modal after | the answer ran |
|---|---|---|---|---|---|
| a `ChooserAsker` destroyed while its panel is open | 1 | 0 / 2 / 0 | 1,090 × 448, in this process | 0 | no |
| the editor's Bank > Load..., the editor closed while it is open | 1 | 1 / 3 / 0 | (the editor the largest) | 0 | no; the session unchanged |
| the same under ASan and UBSan | 1 | 1 / 3 / 0 | | 0 | no report |
| while the chooser is open: the editor blocked by its modal state | yes | | | | |

### Table 7: the tooltip window

The display line's notice (128 characters), shown by hand.

| scale | where asked | shown at once / 300 ms later | size | inside the editor |
|---|---|---|---|---|
| 100 % | the display line | yes / no | 377 × 32 | yes (1,252 × 676) |
| 100 % | the editor's bottom right | yes / no | 377 × 32 | yes |
| 150 % | the display line | yes / no | **377 × 32** | yes (1,878 × 1,014) |
| 150 % | the editor's bottom right | yes / no | **377 × 32** | yes |

| colour | value |
|---|---|
| the tip's background / text | `#181F22` / `#FFFFFF` (JUCE's V4 scheme) |
| the theme's background / panel / LCD | `#DCDDD8` / `#F5F3ED` / `#FFFFFF` |
| the tip's text on its background | 16.7 : 1 |

### Table 8: the editor's CPU in a window, 3 s each (% of one core)

| scale | load | message thread | other threads (drawing) |
|---|---|---|---|
| 100 % | at rest | 0.7 | 0.4 |
| 100 % | playing a chord | 1.3 | 0.0 |
| 100 % | playing, 4 rows automated at 200 Hz | 8.0 | 1.6 |
| 100 % | playing, every row automated at 200 Hz | 12.2 | 2.7 |
| 150 % | at rest | 0.7 | 0.5 |
| 150 % | playing a chord | 1.4 | 0.0 |
| 150 % | playing, 4 rows automated at 200 Hz | 7.6 | 1.6 |
| 150 % | playing, every row automated at 200 Hz | 12.0 | 2.9 |

The four automated rows are Cutoff A, Resonance A, Osc A1 Volume and Mix A, all showing. "Every row" moves the hidden part's too, which costs a poll and no drawing.

### Table 9: the report's time

| case | time |
|---|---|
| 1. opening and the tree | 1.7 s |
| 2. MENU and the popups | 13.7 s (the lifetimes 3 s, each popup's wait) |
| 3. the choosers | 6.1 s (1.5 s with each panel open, 0.8 s after) |
| 4. the tooltip | 3.1 s |
| 5. CPU | 30.1 s |

### Findings

- **Linux's version run would stop at configure:** the validator's SDK configure needs GTK 3 and gtkmm on Linux through a flag the validator doesn't need. Off, it builds in 6 s and passes 537 tests here.
- **GCC 12 would stop on three lines:** one `std::ranges::contains` in the plugin and two `std::ranges::find_last_if` in tests. Clang finds no C++23 language feature in the project's code.
- **Both are found only at a version run today**, after a month of work. Searching for the library names takes a second.
- **pluginval 2.0.0-beta3 passes the plugin at strictness 10**, its allocation, stress and state tests included. It is a beta; its DPI test is Windows only.
- **The popups don't wear the theme:** MENU, every control's menu and the popup of 128 draw in JUCE's stock V4 colours, dark slate on a light design, because a top-level popup's LookAndFeel isn't its target's. The headless tests checked `ThemeLook`'s colours and the menus' entries, never a popup.
- **The popups' size is right:** each follows the editor's zoom to the hundredth, and the popup of 128 keeps its four columns of 32, fitting this display at 200 %.
- **A popup outlives the editor that opened it** while the mouse is over it: JUCE 9.0.5 never closes a popup for its target's deletion. Its choice runs nothing (`withDeletionCheck`; *corrected in stage 2: one made just before the editor closes did run, on the deleted editor, [as built](#as-built)*). It would draw with the editor's LookAndFeel if it had it (the first finding's fix), which dies with the editor.
- **The accessibility tree is complete and flat:** 174 handlers, every showing control reached with its title and value, none hidden reached, the zoom followed. **Eight have no title**, among them the display line, which is static text with neither title nor value: a screen reader reads nothing of the touched control's name and value, only a notice's description. The editor itself has no title.
- **VoiceOver's press on MENU works**, through `triggerClick()`, 14–35 ms later.
- **The file chooser is safe to close the editor under:** the panel closes, the modal state is released, the answer never runs, in relwithdebinfo and under ASan, and the session is unchanged. The editor's member order is safe because JUCE clears the answer before closing the panel.
- **The tooltip neither wears the theme nor follows the zoom:** V4's dark tip, 377 × 32 at 100 % and at 150 %, while the editor around it grows. It stays inside the editor at either corner.
- **A window costs little:** 0.7 % of a core at rest, 1.3 % playing, 8 % with four rows automated at 200 Hz, 12 % with every row. The scale changes nothing measurable.
- **A test runner can't be the active application on this macOS,** so anything JUCE decides by focus or the mouse (a popup's life, a tooltip's, hover) differs run to run in a test. What it decides when a popup or tip first shows (its size, look, place, items) doesn't.

### What wasn't measured

- **The version run itself:** the project owner starts it (the plan). What GCC 12 and MSVC say of the 1,649 tests, the hosts on Linux and Windows, the settings folder and the inter-process lock there, the validator built with MSVC, and the Standalone built there are the run's to show.
- **Windows and Linux windows:** the report is macOS only (it runs the main run loop). The DPI test, scales of 125 % and 150 % on Windows, and a plug-in window on Windows remain not yet seen (task 4's list).
- **A tooltip shown by hovering:** it needs the real mouse over the editor. Moving the user's cursor was ruled out, so hover stays with task 4.
- **VoiceOver itself:** the tree is what it would read; listening to it is task 4's.
- **Other displays:** one here. browser.md's table 2 computed the popup of 128 on four.

## Recommendations

| # | Question | Recommendation | Why | Alternatives |
|---|---|---|---|---|
| 1 | **What the run would fail on first** | **Fix the three before the run:** the SDK configured with `SMTG_ENABLE_VST3_HOSTING_EXAMPLES=OFF`; `std::ranges::find(...) != end` for `contains`; a reverse search for `find_last_if`. Each under the tests that already cover it. | The run is fail-fast. With these in, it shows what is unknown instead of what is already known. | Install `libgtk-3-dev` and `libgtkmm-3.0-dev` in the Linux job (two packages for an example the validator doesn't use). Dispatch first and fix what fails. |
| 2 | **A guard against GCC 12's missing library** *(a choice)* | **A search in `tools/check.sh`** (`tools/check-portability.sh`) for the C++23 library parts libstdc++ 12 lacks, failing on a use in `libs/`, `plugin/` or `tests/`. | It found both cases in a second; otherwise each waits for a version run. | **None:** the version run finds them, as it would have here. |
| 3 | **The version run** *(a choice)* | After 1, **a dispatch of every job** (`gh workflow run version-ci.yml`) **started by the project owner**; each failure fixed on `main`, test first where a test can reach it, and the failing legs dispatched again until all pass. Then **`project(VERSION 0.2.0)` and the `v0.2.0` tag**, which runs everything once more. | The plan's order: dispatch, then the tag. 0.2.0 marks the synth whole (M1.1–M1.12) on all three platforms. | **The dispatch only, the tag at M1.13's sign-off.** Another number. |
| 4 | **pluginval's DPI test** *(a choice)* | **pluginval 2.0.0-beta3, pinned by tag and SHA-256** as v1.0.4 is, on every platform, with the gate's options. Its DPI test runs in the Windows leg, and its allocation, stress and state tests everywhere. `BRUTALIS_PLUGINVAL_VERSION` keeps 1.0.4 one setting away. | It passes here, 4–7 s more than v1.0.4. "Allocations during process" checks the real-time invariant through a real host's path, which nothing else does. | **v1.0.4 and a Windows test of our own** that opens the editor under `ScopedDPIAwarenessDisabler` (after checking the thread is per-monitor aware). **v1.0.4, the DPI test recorded as not seen** until pluginval 2.0 is released. |
| 5 | **The popups' look** | **libs/gui's `showMenu()` gives each popup its target's LookAndFeel** (`PopupMenu::setLookAndFeel()`), so `ThemeLook`'s popup colours reach the screen. A window test checks the popup's background against the theme. | The design's menus have never shown; every popup is JUCE's stock look on a light design. | **The popups inside the editor** (`withParentComponent`): the popup of 128 (708 px) doesn't fit the editor (676 px) at 100 %. **`ThemeLook` as JUCE's default LookAndFeel:** process-wide, and outlives the editor. |
| 6 | **A popup left open when the editor closes** | **The editor closes Brutalis's popups when it is destroyed** (`PopupMenu::dismissAllActiveMenus()`, which reaches only this binary's JUCE). A window test checks the popup gone at once. | JUCE never closes it for its target's deletion. With 5, it would hold the editor's LookAndFeel, which dies with the editor (JUCE asserts in debug). | **Track each popup's window** (JUCE gives no handle from `showMenuAsync()`). **Leave it** (only 5's assertion would then show). |
| 7 | **The tooltip** *(a choice)* | **Themed and zoomed:** `ThemeLook` gives `TooltipWindow` the LCD's colours, and the tooltip window becomes the design's child, so the zoom scales it. | Every other part of the editor follows the theme and the zoom; at 150 % the tip is two-thirds the size of the text it explains. | **Themed only.** **As is** (legible, 16.7 : 1). |
| 8 | **The accessibility tree** | **A title for each of the eight:** the editor ("Brutalis"), the display line with a read-only value (the touched control's name and value, or the notice), the readouts and meter ("Output level", "Voices") with values; the design, the browser line, the resize corner and the keyboard marked ignored. The tree stays flat; a window test checks no untitled handler. | A screen reader reaches every control already. The display line, the one place a value is spoken back, says nothing. | **Panels as titled groups** ("Filter A"): the controls aren't the panels' children, so the design would have to change. Recorded for later. |
| 9 | **The file chooser** | **Nothing to change.** A window test keeps the case: the editor closed under an open chooser, no answer after. | Safe as built (table 6), under ASan too. | |
| 10 | **Where the window checks run** *(a choice)* | **A `window` label, run by `tools/check.sh` and CTest as every other test, macOS only:** the tree (table 3), MENU pressed through its handler (table 4), the popups' size and look (table 5, with 5's fix), the editor closed under a popup (with 6's) and under a chooser (table 6), and the tip as it first shows (table 7, with 7's), built from the report: about 8 s, each popup and tip measured as it first shows, the chooser's waits shortened. The CPU stays a hidden report. On Linux and Windows the cases skip. | pluginval already opens the editor in a window four times a gate run, so a window on the desktop during the gate isn't new. What they check doesn't depend on focus or the mouse. | **Their own label, run by `tools/check.sh --window` only.** **Hidden reports only,** by hand. |
| 11 | **What only focus and the mouse decide** | **Task 4, by hand:** a popup's and a tooltip's life, a tooltip by hovering, VoiceOver listened to, all in hosts. | A test runner can't be the active application on macOS 14 and later; the results vary run to run (table 4). | |
| 12 | **The Standalone** | **Built by every leg (as now); launched by hand in task 4 on macOS.** Linux and Windows recorded as not yet seen. | No test can launch it without a desktop session and the user's own settings file. | A launch test that runs it with a temporary settings folder for 2 s. |

## The project owner's decision (2026-12-15)

The project owner chose every recommendation, the five choices included (Decisions log):
- **Before the run (1): the three fixed** — the SDK configured with `SMTG_ENABLE_VST3_HOSTING_EXAMPLES=OFF`, `std::ranges::contains` and `std::ranges::find_last_if` replaced by what GCC 12 has.
- **The guard (2): `tools/check-portability.sh`, run by `tools/check.sh`**, failing on a C++23 library part libstdc++ 12 lacks in `libs/`, `plugin/` or `tests/`.
- **The version run (3): a dispatch of every job started by the project owner**, each failure fixed on `main` and the failing legs dispatched again until all pass; then `project(VERSION 0.2.0)` and the `v0.2.0` tag.
- **pluginval (4): 2.0.0-beta3, pinned by tag and SHA-256**, on every platform with the gate's options; `BRUTALIS_PLUGINVAL_VERSION` keeps 1.0.4 one setting away.
- **The popups (5, 6):** `showMenu()` gives each popup its target's LookAndFeel; the editor closes its popups when it is destroyed.
- **The tooltip (7): themed and zoomed** — the LCD's colours, and the design's child.
- **The accessibility tree (8):** a title for each of the eight, the display line with a read-only value, the purely visual parts marked ignored.
- **The chooser (9): nothing to change**, its case kept as a test.
- **The window checks (10): a `window` label, run by `tools/check.sh` and CTest, macOS only**; the CPU stays a hidden report.
- **Focus, hover and the Standalone (11, 12): by hand in task 4.**

## As built

Stage 2 (2026-12-15) built the decision, but for the version run, which the project owner starts. The window tests came first: six of the seven failed on the code as it was, each for what it was written to catch. The seventh, the file chooser, passed, as stage 1 said it would. Each fix was then undone on its own, and each time a test failed ([below](#the-breaks)).

**Two things differ from the decision or from stage 1:**

- **pluginval on Linux stays at 1.0.4.** The decision was 2.0.0-beta3 on every platform. Its Linux binary needs glibc 2.38, and Ubuntu 22.04, the minimum Linux (D8) and the CI runner, has 2.35, so it can't start there. The DPI test that the beta was chosen for runs only on Windows, so nothing decided is lost but the beta's allocation and stress tests on Linux. macOS runs those in every gate. The project owner confirmed it on 2026-12-18.
- **A popup's choice could run after the editor was gone.** Stage 1 found that a popup left open by a closed editor "runs nothing (`withDeletionCheck`)". That holds for a choice made after the editor closes. It doesn't for one made just before. JUCE checks the target when the popup closes, then delivers the choice by the message loop, and an editor deleted in between had its menu's action run on it. In the test the program changed from 0 to 41 through a deleted editor.

### Before the version run

- **The SDK** is configured with `SMTG_ENABLE_VST3_HOSTING_EXAMPLES=OFF` ([AnoesisVst3Validator.cmake](../../cmake/AnoesisVst3Validator.cmake)), so Linux needs neither GTK 3 nor gtkmm.
- **The three lines** use what GCC 12 has: `std::ranges::find(...) != end()` in [host_contract.cpp](../../plugin/source/host_contract.cpp), and `std::ranges::find_if` over `std::views::reverse` in the two tests.
- **The guard**, [check-portability.sh](../../tools/check-portability.sh), is the gate's last step. It searches `libs/`, `plugin/` and `tests/` for the library parts libstdc++ 12 lacks: headers (`<print>`, `<format>`, `<flat_map>`), `std::ranges` algorithms, views, and `std::format`, `std::generator` and others. It skips comments and finds a name split over lines. Before the fixes it failed on exactly the three known lines. It is a list, so it can't find a part nobody put on it, and it knows nothing of MSVC.

### pluginval

[AnoesisPluginval.cmake](../../cmake/AnoesisPluginval.cmake) pins both versions by SHA-256 for three platforms, and `BRUTALIS_PLUGINVAL_VERSION` picks one. A version with no hash stops configure. pluginval appends to the log it is given, though task 2 recorded the log as replaced each run; a CTest fixture now removes it first.

### The popups

- **Their look.** `showMenu()` ([menu.cpp](../../libs/gui/anoesis_gui/menus/menu.cpp)) and the control menus' own popup ([controls.cpp](../../libs/gui/anoesis_gui/controls/controls.cpp)) set the target's LookAndFeel on the menu.
- **Their life.** The editor's destructor calls `PopupMenu::dismissAllActiveMenus()`, and `showMenu()`'s callback holds a `SafePointer` to the target and does nothing once it is gone. `dismissAllActiveMenus()` closes every Brutalis popup in the process, so closing one instance's editor also closes a menu open in another's.

### The tooltip

`ThemeLook` gives it the LCD's background and text and a panel's edge, and paints the corners that JUCE leaves clear. The `TooltipWindow` is the design's child, so the zoom scales it.

### The accessibility tree

- **Titles:** the editor is "Brutalis", the display line "Display", the readouts "Voices" (value "3 of 16"), the meter "Output level" (value "left -12 dB, right 0 dB over"). The program browser and the settings page had none either, which stage 1 missed because it read the tree with both closed: they are "Programs" and "Settings".
- **The display line's value** is what it shows: its left text, then the notice or the touched control's name and value.
- **Ignored or left out:** the design, the browser line, an untitled panel, the resize corner and the keyboard. A screen reader can't play the keyboard, which is also how it was before (no title and no action).
- The read-only values come from one part, [read_only_text.hpp](../../libs/gui/anoesis_gui/displays/read_only_text.hpp).

### The window tests

[window_test.cpp](../../tests/plugin/window_test.cpp) has seven cases, labelled `window` in CTest, run one at a time, macOS only: the tree, with the browser and settings pages open too; MENU pressed through its handler at 100 % and 150 %; the popup of 128 and a control's own; the editor closed under a popup and just after a choice; a choice with and without its target; the chooser; the tooltip at 100 % and 150 %. They share their helpers with the report ([window_support.hpp](../../tests/plugin/window_support.hpp)). They passed 25 runs in a row in debug.

**One needed the sanitizer to show its flaw.** MENU's case first polled for the popup between turns of the message loop, and failed under ThreadSanitizer in 5 runs of 12. JUCE closes a popup the mouse isn't over at its timer's next tick, 50 ms on, and one turn of the loop delivers up to four messages. In a slow build the popup opened and closed within a single turn, so the poll never saw it. The test now queues a message right behind the click and reads the popup there: seen 24 times of 24, six of them gone by the end of the turn.

### The breaks

Each changed one thing, was built alone, and failed at least one test. The tree was then restored and passed.

| # | break |
|---|---|
| 1, 2 | the popup's LookAndFeel not set, in `showMenu()` and in a control's menu |
| 3 | the editor leaving its popups open |
| 4 | a choice run without checking its target |
| 5, 6, 7 | the tooltip the editor's child; in JUCE's colours; its corners unpainted |
| 8, 9 | the resize corner accessible; an untitled panel not ignored |
| 10, 11, 12 | the display line without its value; the readouts untitled; the settings page untitled |

### What the sanitizers found

ThreadSanitizer reported no race. The gate's ASan and UBSan run failed three tests, none of them touched by this task. They date from M1.10 and M1.11:

- **A NaN written to the settings file.** JUCE casts a number to `int` to write it, which is undefined for a NaN. A test saves one on purpose as the default scale. `UserSettingsFile::setNumber()` now removes the key for a value that isn't finite, so it reads as no number, as before.
- **A bank test read freed memory:** it kept the pointer that `SessionState::find()` returned into a temporary.
- **The layout candidates' view freed the keyboard's state before the keyboard.** The editor itself declares them in the right order.

The last two are in test code only. The sanitizer builds run only with `--asan` and `--tsan`, not in the plain gate, so a fault like these can wait unseen between runs.

### The first version run

Dispatched on 2026-12-15 at 92dbd79, so without any of the fixes above (run 49674807091). It failed after 1m39s: the Linux sanitizer leg stopped compiling `libs/dsp`, and the other legs were cancelled or skipped. Stage 1 had searched for what GCC 12's *library* lacks. What stopped the build was what GCC 12's *warnings* reject, which no search had looked for.

Rather than learn the rest a few errors per run, GCC 12.5 was set up on the Mac, outside the repo, and the code was compiled with it ([how](../how-to/validation.md#checking-linuxs-compiler-on-a-mac)). It reproduced both errors, then found 302 messages in `libs/dsp` and its tests and 95 in the code that needs JUCE. None was a wrong behaviour:

| What GCC 12 rejects and Clang passes | The fix |
|---|---|
| a field without a default left out of a designated initializer (`-Wmissing-field-initializers`; 205 of the messages) | off for GCC in [AnoesisCompiler.cmake](../../cmake/AnoesisCompiler.cmake): the language value-initializes the field and the code relies on it. Clang's `-Wextra` still catches a positional list that stops short |
| `count += x ? 1 : 0` into an unsigned counter (`-Wsign-conversion`; Clang sees the constants) | `1U : 0U` |
| `v == 0.0f` (`-Wfloat-equal`; Clang lets an exact literal pass) | `std::fpclassify(v) == FP_ZERO`, the same answer for every value, NaN included |
| a constructor's or an override's parameter named as a member (`-Wshadow`) | the parameter renamed |
| `for (const auto [a, b] : {...})` (`-Wrange-loop-construct`) | `const auto&` |
| a function's address compared with null in a constant expression, under `-fsanitize=undefined` only | the arpeggiator's mode rows checked by a test; the registry candidate's check dropped, since calling the function already proves it |
| `memcpy` over a trivially copyable struct with default member initializers (`-Wclass-memaccess`, [published.hpp](../../libs/interop/anoesis_interop/state/published.hpp)) | through `void*` |
| a copy constructor that names no base (`-Wextra`); a comment ending in a backslash; a `std::tuple` deduced from functions | the base named; the backslash removed; their addresses passed |

**The tests that need no JUCE, built by GCC 12 and run on the Mac:** 1,020 of 1,024 passed at first. The four failures were the tests', not the synth's:

- **A timed block allocated:** the benchmark's driver sorted its events with `std::stable_sort`, which takes a buffer from the heap in libstdc++ even for a few elements, and in libc++ doesn't. An insertion sort now. The synth never calls it; the plugin only where it reads a preset file.
- **Two tests said a Noise oscillator is never centred.** At the centre its three weights come out the same to the bit under GCC on arm64 and an ulp apart under Clang. Where they are the same, left is right and the mono path is exact, so the tests now check that ([part-solo-and-skipping.md](../dsp/part-solo-and-skipping.md)).
- **A lower bound on how long a difference of one last bit lasts:** 66 samples against Clang's 208. Only the upper bound is kept.

### The second version run

Dispatched on 2026-12-17 at f642f72, with the fixes above (run 49938777197). The checks passed, and the Linux legs compiled for four minutes this time; the `debug` leg then failed in the plugin's own sources, on the warning just turned off. Its message, about `Row`'s fields in [parameter_table.hpp](../../plugin/source/parameter_table.hpp), was one the check on the Mac had already passed.

**The flag hadn't reached the targets that build JUCE.** `-Wno-missing-field-initializers` was one of our target's own options, and JUCE's recommended warnings, a library the target links, name `-Wmissing-field-initializers`. A linked library's options come after the target's, and GCC takes the last one given. Naming the `-Wno-` form a second time after JUCE's doesn't help: CMake drops an option it has already seen and keeps the first. [AnoesisJuce.cmake](../../cmake/AnoesisJuce.cmake) now takes the flag out of JUCE's list on GCC. A scratch project with GCC 12 built a designated initializer that leaves out a field: refused before the change, accepted after, with the same options as CI's command, in the same order, the one flag apart.

**The check on the Mac had used our warnings, not JUCE's.** Run again with JUCE's GCC set in CI's order (`-Wcast-align`, `-Wredundant-decls`, `-Wzero-as-null-pointer-constant` and the rest), it found one more: the VST3 shim declared JUCE's renamed factory a second time, after the SDK's header had declared it under the new name (`-Wredundant-decls`, which Clang doesn't have). The declaration is gone. With those two changes, every source that needs JUCE passed the check, but the AU's, which Linux doesn't build.

### The third version run

Dispatched on 2026-12-18 at 47b4a93 (run 50308342806). Both Linux legs compiled for 11 minutes, `debug` to step 548 of 704. The `asan` leg then failed in a test, and the `debug` leg was cancelled with it.

**What GCC rejects only under `-fsanitize=undefined`, in the code that needs JUCE.** The first run's sanitizer errors had been looked for in `libs/dsp` and its tests only. Checked again with `-fsanitize=undefined` over the 162 sources that need JUCE, GCC 12 gave two kinds of error, in two places each:

- **`n += (i % 4 == 1 && partial) ? 1 : 0` into an unsigned counter** (`-Wsign-conversion`), in two tests. The sanitizer checks the `%`, and the result is then no longer folded to a 0 or 1 that GCC knows is never negative. Plain GCC passes the same line. `1U : 0U`, as in the first run.
- **The parameter table's coverage `static_assert`** ([parameter_table.hpp](../../plugin/source/parameter_table.hpp), and its candidate in the tests) compared each output's law, a function pointer, with null: the first run's `libs/dsp` error again. The `static_assert` is the project owner's decision (M1.9 task 2), so it stays. The null check now runs only at run time (`!std::is_constant_evaluated() && o.law == nullptr`), where the tests run it on the built table. A new check in each table test removes a law and expects two errors. With the null check disabled both checks failed, then passed once it was restored. Clang refused the first form, a `const bool` set from `std::is_constant_evaluated()`, because that initializer is itself evaluated as a constant, where the call is always true (`-Wconstant-evaluated`). The call sits in the `if` instead.

After the fixes, all 162 sources passed, with the sanitizer and without it.

### The fourth version run

Dispatched on 2026-12-18 at e432153 (run 50323369200). Everything compiled. The `debug` leg then failed at step 698 of 704, linking the VST3, and the `asan` leg was cancelled with it. The Standalone, the VST3 hosts and every test executable had linked.

**`anoesis_dsp` wasn't position-independent.** The VST3 is a shared object, and on Linux the code linked into one must be compiled with `-fPIC`. `libs/dsp` is a static library with no such setting, so `ld` refused `synth.cpp`'s reference to `Decimator::maxRatio` and stopped. macOS compiles everything position-independent, so the gate can't see it, and GCC on the Mac compiles but doesn't link for Linux. [plugin/CMakeLists.txt](../../plugin/CMakeLists.txt) now turns on `POSITION_INDEPENDENT_CODE` for `anoesis_dsp`. It is set there, not in `libs/dsp`, which keeps the flag out of the library's other uses (STM32 later). JUCE's binary-data libraries set it themselves. On the Mac, `synth.cpp`'s compile command gained `-fPIC`. Only the next run can show the link.

### The fifth version run

Dispatched on 2026-12-18 at d720b71 (run 50339175283). Everything built and linked, and the Linux `debug` leg ran the whole suite for the first time: **1,647 of 1,653 passed**, pluginval (1.0.4), Steinberg's validator and the offset, contract and state hosts among them. The window tests skip there, as decided. The `asan` leg was cancelled. Six tests failed, in five test cases. None was the synth's behaviour; each was a test's assumption about the platform.

**Random test data differed.** The tests drew random patches and fuzz mutations through `std::uniform_real_distribution` and `uniform_int_distribution`, whose output the standard leaves to each library: the same seed gave libstdc++ another patch than libc++. A preset test's patch was nearly silent on Linux (2 failures), and the candidate preset formats' fuzz test cut a file where macOS's draws never had. The 38 uses in the tests now draw through [uniform.hpp](../../tests/support/include/anoesis/test/uniform.hpp), the same values from the same seed in every library (checked with GCC's libstdc++ and Apple's libc++: the same sequence). A real draw rounds its scaled fraction before adding the range's start, so Apple Clang can't fuse the two (see below) and leave the last bit to the platform. On macOS the draws changed too, so every random test ran on new data. One more thing came out of that: the stage-1 XML candidate loaded a file cut inside its root's start tag, which JUCE reads as an empty root. The built format has refused that since M1.10 ([preset-format.md](../interop/preset-format.md#as-built)); the candidate now has the same check.

**Fused multiply-add.** Apple Clang on arm64 fuses `a + b * c` into one rounding, and GCC on x86-64 rounds twice. A build of the tests on the Mac with `-ffp-contract=off` reproduced two failures:

- **The init-patch benchmark's compressor threshold** was written as `-0x1.7ffffep+3`, what `-30 + 30 x 0.6` gives fused; unfused it is exactly -12, and the benchmark's render differed from the table's at -139 dB. It is now computed with the law's own function. Its other hex values are one multiplication of a correctly rounded `pow` each, the same on both (checked against `pow` in double precision).
- **The count of off-grid defaults** is 5 fused and 4 unfused; the test now asks for at least 4, and still checks every one it finds.

**The maths library.** A solo test's last differing sample after a resonant filter's return came 2,250 samples after it on Linux, against 1,622 here, past its bound of 25 % more. It passed in the unfused build, so the difference is glibc's. The bound is now twice stage 1's figure: a state that came back wrong differs for the rest of the second.

With the changes, the plugin, interop and DSP tests passed in both builds on the Mac, the normal one and the unfused one.

### The sixth version run

Dispatched on 2026-12-18 at 5df3cc3 (run 50380621890). **Both Linux legs passed**: `debug` in 1h09m with pluginval, Steinberg's validator and every VST3 host, and `asan` in 2h07m, the first time GCC's sanitizers ran the whole suite. So did the checks job.

**Windows stopped after 5 minutes**, 251 of 709 files compiled, on MSVC warning C4459, "declaration of 'rate' hides global declaration", in two test sources. The local is in `Voice::beginSegment` ([voice.hpp](../../libs/dsp/include/anoesis/dsp/voice/voice.hpp)); the "global" was a test's own `rate`, once in an anonymous namespace and once in `anoesis::test::arp_pattern`, which `Voice`'s code can't even see. MSVC checks a template where it is instantiated, against every namespace-scope name the source has declared by then, in any namespace. GCC and Clang check where the template is written, and only names it can see: neither warns about the same code, even with `-Wshadow-all`.

A scan of every source against the templates it includes found about 72 template locals and 128 outer names that could meet that way, some of them public constants in `libs/interop` and the plugin (`slot`, `index`, `rows`, `root`). Rather than rename names on either side, **C4459 is off for MSVC** (`/wd4459` in [AnoesisCompiler.cmake](../../cmake/AnoesisCompiler.cmake)), chosen by the project owner. Real hiding is still an error: C4456, C4457 and C4458 on MSVC (a local that hides a local, a parameter or a member), and `-Wshadow` on GCC and Clang. JUCE's recommended `/W4` comes later on the command line, but CMake drops the repeat, so it can't undo the `/wd`.

**The Windows build now keeps going** past a file that fails (`ninja -k 0`), also chosen by the project owner: Ninja stopped after the first two errors, and MSVC is the one compiler nothing on the Mac stands in for. The next failing run lists every MSVC error at once. Linux, already green at this commit, is switched off for the next dispatch ([running selected jobs](../development/ci.md#running-selected-jobs)); the tag run at 0.2.0 runs every job again.

### The seventh version run

Dispatched on 2026-12-19 at b88c698 with Linux off (run 50490100673; an earlier dispatch the same day, 50449142224, had Linux on and was replaced). **Windows compiled every file this time**, kept going past the failures, and stopped after 23 minutes with 14 of 709 failed, all in tests and the test hosts: the plugin, the libraries and every JUCE unit built cleanly under `/W4 /WX`. MSVC found six things, none in the synth:

| What | Where | Fix |
|---|---|---|
| `windows.h` defines `min` and `max` as macros, which break `std::numeric_limits<T>::max()` | the three VST3 hosts: [vst3_host.hpp](../../tests/plugin/hosts/vst3_host.hpp) had `#define NOMINMAX`, but the SDK's `funknown.cpp`, included first, had already included `windows.h` | `NOMINMAX` as a compile definition on Windows ([hosts/CMakeLists.txt](../../tests/plugin/hosts/CMakeLists.txt)), ahead of every include |
| C4702, unreachable code: a `return` after Catch2's `FAIL`, which throws | five lookup helpers in the plugin tests | `FAIL_CHECK`, which records the failure and lets the helper return |
| `std::find` over a `std::array` typed `auto*` | [legato_candidates.hpp](../../tests/dsp/voice/legato_candidates.hpp) (the stage-1 held-key stack) | a loop by index. The iterator is a pointer only in libc++; the search before the version run missed this one |
| A `for` over a braced list inside a generic lambda: MSVC can't deduce the list's type there | [lfo_report.cpp](../../tests/dsp/control/lfo_report.cpp), [filter_stability_report.cpp](../../tests/dsp/filters/filter_stability_report.cpp) | a named `std::array` before the loop. The same loop outside a generic lambda compiles, and the code has about 100 of those |
| C4244 on `std::vector<float>` built from a range of `double`: the narrowing happens inside the library's constructor | [pitch_drift_test.cpp](../../tests/dsp/oscillators/pitch_drift_test.cpp) | a `std::ranges::transform` with the cast written out |

Clang and GCC accept all of them: the `FAIL` and the vector constructor aren't warned about there, and the rest are MSVC's library and parser. Turning C4459 off (the sixth run) let the build reach these.

### The eighth version run

Dispatched on 2026-12-19 at 4acb1eb with Linux off (run 50510954251). **Windows built everything and ran the tests for the first time: 1,096 of 1,657 passed.** 554 of the 561 failures were stack overflows, and so were pluginval's, Steinberg's validator's and the three VST3 hosts': **the plugin itself overflowed its stack while being created**, a real bug, only on Windows.

pluginval's stack trace ended in `VoiceAllocator<Voice<64>, 16>::make<0, ..., 15>`, called from the allocator's constructor inside `Synth`'s. `make` built the 16 voices as one `std::array` from a pack expansion, `return {V{args..., voiceSeed(seed, I)}...};`, and returned it. The language builds each voice straight into the array and the array straight into the allocator, and Clang does: nothing about it shows on macOS or Linux. MSVC's debug build reserved stack for them anyway: a `Voice<64>` is 35.5 KB, the allocator 578 KB, and `make`'s frame went past the 1 MB of the thread pluginval created the plugin on. The `Synth` was already on the heap; the stack only held the construction.

**The voices are now built one at a time, each in its own `std::optional` slot** (`emplace`), in [voice_allocator.hpp](../../libs/dsp/include/anoesis/dsp/voice/voice_allocator.hpp), so none is ever a temporary on any compiler; `voice(i)` reads them. The test that would have caught it runs where a host would: "Synth: made and played on a host's thread, whose stack may be 512 KB" builds the engine and plays a chord on a thread with that stack ([stack.hpp](../../tests/support/include/anoesis/test/stack.hpp), `runWithStack()`). It passes on macOS with the old code too, since Clang never needed the stack; MSVC is where it would have failed. A Clang build with `-Wframe-larger-than=65536` found no frame over 64 KB in the plugin or the libraries; the largest are four test cases, at 73 to 441 KB.

The other failure: the `AllocationCounter` test counted 3 allocations for a `std::unique_ptr` and a `std::vector`, where macOS counts 2. MSVC's debug library gives each vector one more, for checking iterators; the test now counts the two apart and asks the vector for at least one.

### The ninth version run

Dispatched on 2026-12-19 at f8f7fdb with Linux off (run 50554237507). **The plugin was created and validated on Windows: pluginval, Steinberg's validator and the offset, contract and state hosts all passed, and 1,636 of 1,660 tests did.** The 24 failures had four causes. MSVC's debug library was behind three of them.

| Failures | What happened | Fixed |
|---|---|---|
| 15 timeouts, all through the modulation-state prototype ("State prototype", "Synth modulation", "Synth effects", "EffectsEngine") | The prototype searched `events.subspan(e)` and compared the result with `events.end()`, the end of another span over the same memory. libc++'s and libstdc++'s span iterators are pointers, so it worked. MSVC's debug library refuses iterators of two spans and stops in a dialog, which nobody closes on a CI runner, so each test waited for the 600 s limit. On macOS they take 0.8 to 66 s and on Linux 1.2 to 1.8 times that; the prototype's tests without modulation passed. | Compared with the end of the span searched ([state_candidates.hpp](../../tests/dsp/engine/state_candidates.hpp)) |
| 5 plugin tests that count allocations on the audio thread: 18 to 306,747 | The plugin converted every value through `rangeOf(row)`, which built an `anoesis::interop::ParameterSpec`: two empty `std::string`s and an empty `std::vector`. libc++ and libstdc++ allocate nothing for an empty container; MSVC's debug library allocates a small object for each, to check iterators. A Mac build instrumented to record every container built inside an `AllocationCounter`'s block found that call alone, three per value, and the count matched Windows' in every test. Nothing allocated in a release build, but the audio thread was building a table row to read four numbers. | `ParameterRange` in [parameter_spec.hpp](../../libs/interop/anoesis_interop/parameters/parameter_spec.hpp): the kind, range, default and steps, trivially copyable, which `denormalise()`, `normalise()`, `valueAt()` and `intervalOf()` also take; the plugin's `rangeOf()` returns one |
| 2 DSP tests that count allocations: 4 each | The count included the test's `render()` helper, which takes a `Buffer` (two vectors) by value and returns it: four vectors moved into, four allocations in MSVC's debug library. | `renderInPlace()` in [chain_support.hpp](../../tests/dsp/effects/chain_support.hpp), counted alone |
| 1 stack overflow: "VoiceAllocator: matches the stage-1 prototype's decided configuration bit for bit" | The test's prototype allocator built its 16 voices as one `std::array`, as the library's did before the eighth run. | Each voice built in its own `std::optional` slot ([allocation_candidates.hpp](../../tests/dsp/voice/allocation_candidates.hpp)) |

So no other check can wait out the limit in silence, **every test program on Windows now sends the debug library's reports to stderr and stops**, and Windows shows no dialog when one crashes ([windows_reports.cpp](../../tests/support/src/windows_reports.cpp), built into each program by `anoesis_register_tests`). A scan of the code found no other search result compared with another range's end.

### The tenth version run

Dispatched on 2026-12-20 at 6e570a3 with Linux off (run 50626793669). **It stopped compiling [windows_reports.cpp](../../tests/support/src/windows_reports.cpp)**, the one source built only on Windows, so no compiler had seen it before. Its loop `for (const int type : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT})` ranges over a braced list, which is a `std::initializer_list`, so the file must include `<initializer_list>`. libc++ brings that header in through others; MSVC's `<cstdlib>` and `<crtdbg.h>` don't. The six test programs that build the file failed, and nothing else did: the plugin's formats and the other sources all built. The loop now goes over a `std::array`.

A source built on one platform alone is checked there first. Before this one was committed again, it was compiled on the Mac with `-D_WIN32`, with and without `-D_DEBUG`, against two small stand-in headers declaring the Windows functions and constants it uses. That checks its C++, not MSVC's view of it.

### The eleventh version run

Dispatched on 2026-12-20 at 971e858 with Linux off (run 50673973678). **Windows passed: every test, pluginval, Steinberg's validator and the offset, contract and state hosts.** macOS then built and passed all 1,665 tests in its debug leg, and failed in the clang-tidy step after them; the sanitizer leg was cancelled with it.

clang-tidy reported `bugprone-macro-parentheses` on two command-line macros, `JucePlugin_CFBundleIdentifier` and `JucePlugin_AAXIdentifier`, defined as `com.example.brutalis-dev`. CI builds with the placeholder identity, whose bundle ID has a `-`, so clang-tidy reads it as a subtraction. [tidy.sh](../../tools/tidy.sh) already skipped the plugin's shared-code target for this reason, but the VST3 and AU entry-point shims added for the offset hosts compile in JUCE's format targets, which get the same macros. The local gate never saw it, because the real bundle ID has no `-`. tidy.sh now takes every `-DJucePlugin_*` out of the commands it analyses; the shims use none. A copy of the compilation database with the placeholder in it gave the same four errors before the change and none after ([code-quality.md](../development/code-quality.md#static-analysis-clang-tidy-23)).

### The twelfth version run

Dispatched on 2026-12-21 at 0174a59 with Linux and Windows off (run 50698135531). **Both macOS legs passed: the debug tests and clang-tidy, and the sanitizer build's tests.** The release build (universal, `-O3`, real identity from CI's secrets) built and failed one test of 1,665: the allocation counter's own, "AllocationCounter counts heap allocations made while it is alive", which counted 0 for a `std::make_unique<int>` and a 100-element vector. Neither allocation's memory was used, and since C++14 an optimizer may remove a `new`/`delete` pair like that; Clang does at `-O3`. The local release build failed the same way. The test now writes each address to a `volatile` variable, which the compiler must keep, and passes there ([allocation_counter_test.cpp](../../tests/dsp/core/allocation_counter_test.cpp)). The tests that count the plugin's and the library's allocations use what they allocate, and passed.

### The thirteenth version run

Dispatched on 2026-12-21 at bf32fe7 with the release build alone (run 50722112691). **It passed: the universal release build, with the real identity, built and passed all 1,665 tests.** With it every job had passed on `main`: Linux at 5df3cc3, Windows at 971e858, both macOS legs at 0174a59 and the release build at bf32fe7. The changes between those commits were each checked by the full local gate, and the `v0.2.0` tag run runs every job on one commit.

### The v0.2.0 tag run

The project owner tagged a6cdb60 on 2026-12-21, which ran every job (run 50762020113). **It stopped compiling on Linux after 90 seconds**, in [stack.cpp](../../tests/support/src/stack.cpp), the test support that runs work on a thread with a small stack. It was written after the eighth run, and every run from the sixth's fix to the tag left Linux out, so GCC had never seen it. It built `std::size_t{PTHREAD_STACK_MIN}`. macOS defines that name as a number. In glibc 2.34 and later it is a call to `sysconf()`, which returns `long`, and braces refuse a conversion that may lose the sign. It is now a `static_cast`.

GCC 12 on the Mac wouldn't have found it, because it reads macOS's `<pthread.h>`. With the name redefined as glibc has it, the old line gave CI's error and the new one compiles. GCC 12 then checked everything Linux had not seen, with and without the sanitizer, and found one more fault, in the same line: the file never included `<climits>`, which declares the name, and only Clang's library brought it in by another header.

The project owner moved the tag to c47de51 the same day (run 50830838158). **Every job passed.** Linux (both legs) and Windows passed on the first attempt. GitHub then found no macOS machine within its 15 minutes for the three macOS jobs, twice, at 18:48 and 21:03 UTC on a Monday, with a notice of limited capacity for arm64 runners; no step ran, so nothing failed. Rerun with `gh run rerun 50830838158 --failed` that evening, they started within ten minutes and passed: 1,665 tests in debug, 1,655 under the sanitizers and 1,665 in the universal release build. Every earlier macOS job, queued between 21:40 and 03:35 UTC, had a machine within seconds.

### What it cost

The window tests add about 8 s to the gate, and pluginval takes 53 s in debug against 33 s for 1.0.4.

**The tests' time limit** went from 120 s (360 s in sanitizer builds) to 600 s for both, chosen by the project owner on 2026-12-16. The development machine, a virtual one, slows down 4 to 14 times under sustained load, and two gate runs failed only because the longest tests ("Each benchmark patch plays what it says", "Synth effects: bit for bit the decided prototype") ran past 120 s. Both pass without a limit. The limit is there to catch a hang, and a slow CI runner could have met it too.

### Still to see

- **The version run:** done. Every leg passed on GCC 12 and MSVC, and on macOS, on the `v0.2.0` tag at c47de51 (run 50830838158).
- **By hand in task 4:** focus, hover, VoiceOver listened to, and the Standalone.

## References

- Steinberg, [VST 3 SDK](https://github.com/steinbergmedia/vst3sdk) at `v3.8.1_build_84`: `CMakeLists.txt` (`SMTG_ENABLE_VST3_HOSTING_EXAMPLES`), `public.sdk/samples/vst-hosting/editorhost/CMakeLists.txt` (X11, GTK 3, gtkmm on Linux), `public.sdk/samples/vst-hosting/validator/CMakeLists.txt`.
- Tracktion, [pluginval](https://github.com/Tracktion/pluginval) `develop` (`VERSION` 2.0.0): `source/tests/EditorTests.cpp` (`EditorDPITest`, `EditorStressTest`), `source/tests/ExtremeTests.cpp`, `source/tests/LocaleTest.cpp`, `CMakeLists.txt`; its [releases](https://github.com/Tracktion/pluginval/releases) (`v2.0.0-beta1`–`beta3`, `v1.0.4`).
- JUCE 9.0.5: `juce_PopupMenu.cpp` (`MenuWindow`, `findLookAndFeel()`, `windowIsStillValid()`, `MouseSourceState::checkButtonState()`, `showWithOptionalCallback()`), `juce_PopupMenu.h` (`Options`' weak references, `withDeletionCheck()`), `juce_TooltipWindow.cpp` (`timerCallback()`, `displayTipInternal()`), `juce_FileChooser.cpp` and `juce_FileChooser_mac.mm` (`~FileChooser`, `Native::~Native`, `launch()`), `juce_Component.cpp` (`getAccessibilityHandler()`), `juce_ButtonAccessibilityHandler.h` (press calls `triggerClick()`), `juce_WindowingHelpers.h` (`isForegroundOrEmbeddedProcess()`), `juce_Threads_mac.mm` and `juce_Process_mac.mm` (`isForegroundProcess()`, `makeForegroundProcess()`, `setDockIconVisible()`), `juce_Windowing_windows.cpp` (`ScopedDPIAwarenessDisabler`), `juce_Displays.h` (`userBounds`).
- GCC, [libstdc++ C++23 status](https://gcc.gnu.org/onlinedocs/libstdc++/manual/status.html#status.iso.2023) (P2302 `ranges::contains`, P1223 `ranges::find_last`: GCC 13).
- Apple, `CGWindow.h` (`CGWindowListCopyWindowInfo`); `NSApplication`'s `activateIgnoringOtherApps:` (cooperative activation from macOS 14).
- This project: [ci.md](../development/ci.md), [plugin-validation.md](../development/plugin-validation.md), [validators-and-state.md](validators-and-state.md), [editor.md](../gui/editor.md), [design.md](../gui/design.md), [resizing.md](../gui/resizing.md), [browser.md](../gui/browser.md), [session-state.md](../interop/session-state.md).
