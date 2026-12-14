# The editor, the bindings and the thread boundary

M1.11 task 1: how a control in `libs/gui` is bound to the value it shows and edits, how the editor keeps up with a host and the audio without touching the audio thread, how the readouts reach it, how an on-screen keyboard's notes reach the block, how the editor is tested without a screen, and whether it should be native components or a web page. This page covers:

- **Theory:** what a plugin's editor is and how long it lives; two threads and one value; polling against listening; how a repaint becomes a frame; a readout read whole; a keyboard's notes as a history and a wheel as a state; native components against a WebView; testing a GUI without a screen.
- **The evidence:** what Sylenth1's sources say about its editor (inventory §13, UI1–UI4); what JUCE 9.0.5 gives an editor, read in `external/JUCE`; the plugin as built.
- **The prototype:** three bindings, a knob and a refresh on a toy model; a 220-knob editor on the real processor; three ways in for the keyboard and one for the wheels; a WebView probe.
- **What it measured**, **the recommendations** for the project owner, the decision, **what was built**, and what this pushes on.

**Status:** stage 1 done (2026-12-12): the evidence gathered and the candidates measured. Decided (2026-12-12): every recommendation. Stage 2 done (2026-12-13): [built as decided](#as-built); task 1 done.

## Theory

### What a plugin's editor is

A plugin is two things a host holds apart: the **processor**, which lives as long as the plugin is in the project and runs on the audio thread, and the **editor**, a window the host opens and closes when the user asks. A host may destroy the editor at any moment, while audio runs, and open a new one later; some hosts keep the window but hide it; a host can have the processor without ever opening an editor (a render on a server, a validator). Everything the editor shows must therefore live in the processor, and the editor must be able to start from nothing and show the current state at once.

In JUCE a processor makes its editor in `createEditor()`, and the format wrapper calls it through `createEditorIfNeeded()` and keeps at most one **active editor** per processor (`getActiveEditor()`, guarded by `activeEditorLock`; a second `createEditorAndMakeActive()` asserts). The editor's destructor calls `editorBeingDeleted()`, which clears it. Everything the editor does happens on the **message thread**.

### Two threads, one value

Each row's value lives in one atomic in the processor's parameter (M1.9 task 1: our own `Parameter`, no `AudioProcessorValueTreeState`). Four things write it: the host (automation, on the audio thread or on its own thread), a MIDI CC (on the audio thread, M1.9 task 5), a load (M1.9 task 6) and the editor (a drag). The editor has to show whatever the latest write was.

There are two ways for the editor to learn of a write:

- **Listening.** A listener on the parameter is called with each change, on whichever thread made it. JUCE's `ParameterAttachment` does this: it registers a listener and bounces each call to the message thread with `AsyncUpdater`. The cost grows with the number of changes, and the listener runs on the audio thread under the parameter's `listenerLock` for a VST3 host's automation, so the audio thread contends with the editor's adding and removing of listeners. M1.9 task 1 measured it and decided against it (recommendation 10).
- **Polling.** On its own clock, the editor reads every value it shows and compares it with what it drew. The cost is fixed: one atomic load and one comparison per control per tick, however many writes happened in between, and the audio thread never knows the editor exists. A value written twice between ticks shows its last value once; a value written and written back shows nothing, which is right, because nothing on the screen would change.

A value is a **state**, not a history: only the latest matters to the screen. Polling fits states. It's also what the processor's other readers already do (the drain of the dirty bits, M1.9 task 1).

### From a repaint to a frame

A component that has changed calls `repaint()`, which only marks its area as needing to be drawn. The window's peer collects the marked areas, and the operating system asks the window to draw them at its next frame (on macOS through the view's display cycle, at most once per display refresh). So many repaints between frames cost one paint, and a component that never calls `repaint()` costs nothing to draw. The expensive part is the paint itself: every marked area is drawn by every component that overlaps it.

What decides the editor's cost is therefore **how much it repaints**, not how often it looks. Sylenth1's own v2.0 had the failure this predicts: its developer found that "the whole GUI gets redrawn over and over again", at 70–80 % of a core with no note playing (inventory §13).

The clock for polling can be a **timer** (`juce::Timer`, `juce::TimedCallback`: a message posted to the message thread at a rate) or the **display's vertical blank** (`juce::VBlankAttachment`: called once per frame of the display the component is on). The vblank keeps step with the frames, at the display's rate (60, 120 or more), and stops when the window is hidden or the component isn't on a display. A timer runs at the rate it's given, with or without a window.

### A readout read whole

The meter's two levels and two over lights, and the Voices display's counts, are written by the audio thread after each block as one record (M1.9 task 4: `Published<Readout>`, a sequence lock). The reader copies the record and checks that no write started or finished during the copy; if one did, it copies again. The editor reads one whole block's readout, never the left level of one block and the right of the next.

### A keyboard is a history; a wheel is a state

An on-screen keyboard is the opposite of a knob: its messages are a **history**. A note-on that is lost is a missed note; a note-off that is lost is a stuck one. Every message must arrive, in order, and the audio thread must take them at the start of a block without waiting for the message thread. Three ways in:

- **`juce::MidiKeyboardState`**, the model of JUCE's keyboard component: the message thread's `noteOn()` and the audio thread's `processNextMidiBuffer()` share a `CriticalSection`. The audio thread can wait for the message thread (priority inversion).
- **`juce::MidiMessageCollector`**: timestamped messages, spread over the next block by their arrival time; also under a `CriticalSection`.
- **A lock-free single-producer, single-consumer queue** (`juce::AbstractFifo` over a fixed array): the message thread writes, the audio thread reads, neither waits. Its one failure is a full queue, which needs a rule: a press refused (the key isn't shown down), a release kept by the message thread and tried again at its next tick.

The pitch and mod wheels are **states**: a wheel dragged through 60 positions between two blocks only needs its last position played. The same dirty-bit pattern as the parameters (an atomic value and a changed flag) sends one message per block at most.

### Native components or a web page

A **native** editor is JUCE components drawn with JUCE's `Graphics` in the plugin's process: on macOS through CoreGraphics (or JUCE's own software renderer), on Windows through Direct2D, on Linux through JUCE's software renderer. Reading a value is a function call.

A **WebView** editor is an HTML page in the platform's browser engine (WebKit on macOS through `WKWebView`, WebView2 on Windows, WebKitGTK on Linux), hosted by JUCE 9's `WebBrowserComponent` with its native integration: the page and the plugin exchange events and call each other's functions through a message bridge, and JUCE's relays (`WebSliderRelay` and its kin) bind a parameter to a page element. On macOS and Windows the page runs in separate processes the engine starts (the web content, the GPU and the network processes). Every value the plugin shows crosses the bridge as a message, and every drag comes back as one.

### Testing a GUI without a screen

A component doesn't need a window to be drawn or driven. `paintEntireComponent()` draws it into any `Graphics`, such as one on a `juce::Image`; its mouse calls (`mouseDown()`, `mouseDrag()`, `mouseUp()`, `mouseDoubleClick()`) can be called with a `juce::MouseEvent` built by hand. What needs a window is what the operating system does: the display cycle, the vblank, a real mouse, and whatever a host does with the window.

An image can be checked two ways: by a **hash** of its pixels, which is exact but tied to one renderer, its fonts and its anti-aliasing, so it holds on one platform only (as the golden renders' hashes hold on Apple Clang for arm64, M1.8 task 6); or by **what it contains** (a colour at a point, a difference between two values), which holds everywhere.

## The evidence

### Sylenth1

Gathered into the inventory (§13, [The editor: what is known](../reference/sylenth1-features.md#the-editor-what-is-known), UI1–UI4):

- **A redraw that never stopped cost most of a core in v2.0** (2008): "the whole GUI gets redrawn over and over again for some reason" (the developer), 70–80 % at rest on a user's machine, traced to 16-bit colour; "Knob positions now update much slower when changing presets or moving a knob on my Xboard49 controller".
- **Memory grew each time the editor was closed and reopened** in v2.x, confirmed by the developer in five hosts' reports.
- **v3.0 rewrote the interface** ("a complete rewrite of the user interface") and improved "responsiveness of VU meter and many other controls"; v3.000 made it resizable, high-DPI aware, and skinnable.
- **Whether Sylenth1 has an on-screen keyboard is open** (UI1): the manual shows none; one user's post in the developer's Ideabox thread describes "the virtual keyboard" without saying whose. Ours has one either way (the project owner, 2026-12-12). *Corrected in task 4 (2026-12-13): the manual does describe one. Its p. 29 has "a 5-octave keyboard, a pitch bender, a modulation wheel and portamento controls" (UI1, settled; [layout.md](layout.md#sylenth1)).*
- **Nothing says** how often the editor refreshes or what it costs at rest in v3 (UI2, UI3): questions for the demo.

### JUCE 9.0.5

Read in `external/JUCE`:

- **One active editor per processor** (`juce_AudioProcessor.cpp`: `createEditorAndMakeActive()` asserts if one is active; `editorBeingDeleted()` clears it, both under `activeEditorLock`). Two editors on one processor aren't a case a host reaches through JUCE's wrappers. The lock is the message thread's and the wrappers'; the audio thread doesn't take it.
- **`VBlankAttachment` needs a window**: it listens to the component's peer, and with no peer (headless, or hidden) it never fires. A test can't drive it; a `Timer` it can (or the tick called directly).
- **`runDispatchLoopUntil()` exists only with `JUCE_MODAL_LOOPS_PERMITTED`**, which is off in our targets; a test that runs a window on macOS runs the main run loop itself (`CFRunLoopRunInMode`), which JUCE's message queue, timers and the window's drawing all use.
- **Linux without a display:** `XWindowSystem` marks X unavailable when `XOpenDisplay` fails and carries on (`juce_XWindowSystem_linux.cpp`), so components and images work without one; only a peer (a window) needs it. The headless tests should run in Linux CI without Xvfb; Version CI is where that is confirmed.
- **The renderers:** macOS's peer offers JUCE's software renderer and CoreGraphics (`getAvailableRenderingEngines()`, CoreGraphics the default); an `Image` is CoreGraphics-backed by default on macOS and JUCE's own with `SoftwareImageType`.
- **The WebView:** `WebBrowserComponent::Options::withNativeIntegrationEnabled()`, `withNativeFunction()`, `withEventListener()`, `withResourceProvider()` (pages served from memory), `emitEventIfBrowserIsVisible()`; the page calls a native function by emitting `__juce__invoke` and receives `__juce__complete` (`native/typescript/webview-interop`). `JUCE_WEB_BROWSER` must be on (ours is off in `anoesis_configure_juce_target()`); Linux needs WebKitGTK's development package, Windows the WebView2 SDK.
- **A repaint on macOS** (`juce_NSViewComponentPeer_mac.mm`): `repaint()` adds the area to the peer's `deferredRepaints` and calls `setNeedsDisplayRectangles()`, which marks every area still in the list for the view (`setNeedsDisplayInRect`); `drawRect()` subtracts what it drew. The view's layer draws asynchronously. CoreGraphics merges the marked areas into one before drawing (the comment by `getRectsBeingDrawn`); `JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS` (off by default) draws through a Metal layer, an area at a time.
- **A cached drawing** (`setBufferedToImage()`): a parent draws the child's image instead of calling its `paint()` (`paintWithinParentContext()`), and only the child's own `repaint()` drops it.
- **The keyboard's JUCE classes lock:** `MidiKeyboardState::processNextMidiBuffer()` and `MidiMessageCollector::removeNextBlockOfMessages()` both take a `CriticalSection` the message thread's calls take.

### The plugin as built

`createEditor()` returns `juce::GenericAudioProcessorEditor`. The processor already has every call the editor needs: the rows' atomics (`parameter(row).value()`), the table's text (`getText()`), the drag's gestures (`beginDrag()`, `drag()`, `endDrag()`, which open the linked partner's with its own), the cells (`solo()`, `selectedPart()`, …), and `readout()` through the sequence lock.

## The prototype

**The generic part** ([tests/gui/binding_candidates.hpp](../../tests/gui/binding_candidates.hpp)) knows nothing about Brutalis. It works on `ToyRows`, a model of its own: atomics, defaults, a stepped control every fifth row, text, and a log of the gestures under a mutex.
- **Three bindings**, the same seven calls each (value, default, steps, text, begin, set, end):
  - **`ControlModel`**: one object per control, the calls virtual;
  - **`ControlTable`**: one object for every control, each call taking the control's index, plus a bulk `values(span)`. A knob holds the table and its index (`Indexed`);
  - **`ControlFunctions`**: seven `std::function`s per control.
- **`Knob<Binding>`**: 48 × 64 pixels, drawing about what a real knob does (a body, a track arc, a value arc, a pointer and a line of text).
  - `refresh()` reads the value and repaints only if its bits differ from those shown. `update()` does the same without the repaint, and drops a cached drawing (`setBufferedToImage`) when the value changed.
  - A vertical drag opens the gesture on the press, sends a value per move (200 pixels for the full range, a stepped control snapped to its steps), and closes it on the release. A double-click sets the default inside a gesture of its own.
- **Two ticks** over a set of knobs:
  - `tick()`: each changed knob repaints itself;
  - `tickGathered(…, eachUpTo)`: every knob reads; if no more than `eachUpTo` changed, each of those repaints itself, otherwise the parent repaints the union of their bounds once. `eachUpTo` = 0 always gathers (*gathered*); 16 is *limited*.

  Either tick can skip knobs that aren't showing (a hidden page).
- **The headless harness:**
  - `render()` draws a component into an image at a scale, with the platform's renderer or JUCE's software one;
  - `dragBy()` and `doubleClick()` send it hand-built mouse events;
  - `pixelHash()` hashes the pixels (FNV-1a).

**On Brutalis** ([tests/plugin/editor_candidates.hpp](../../tests/plugin/editor_candidates.hpp)), in front of M1.10's processor, unchanged:
- **`ProcessorTable`**, the `ControlTable` adapter: `parameter(i).value()`, `getDefaultValue()`, the table's steps (a toggle counts as 2), `getText(v, 64)`, and the processor's `beginDrag()`, `drag()` and `endDrag()`.
- **`PrototypeEditor`**: an `AudioProcessorEditor` with a knob for each of the 220 rows (20 columns) and the readouts beside them. It refreshes by hand, by a `juce::TimedCallback` at 30 or 60 Hz, or by a `juce::VBlankAttachment`, and repaints each changed knob or gathers them.
- **`Readouts`**: reads `readout()` through the sequence lock, and repaints if the record differs from the one shown.
- **The keyboard's ways in** (`KeyboardInput`: `press()` and `release()` on the message thread, `take()` on the audio thread):
  - JUCE's `MidiKeyboardState`;
  - JUCE's `MidiMessageCollector`;
  - a lock-free queue (`juce::AbstractFifo` over a fixed array). A full queue refuses a press. A release that doesn't fit is kept by the message thread and tried again at its next tick (`retry()`).
- **`WheelState`**: the bend and the mod wheel, each an atomic value and a changed flag. `take()` sends each wheel's last value once, if it changed.
- **`KeyboardFront`**: in front of `processBlock()`, it adds the keyboard's and the wheels' messages to the block's MIDI at sample 0, before the host's.

**The WebView probe** ([tests/gui/webview/](../../tests/gui/webview/)) is a project of its own, built by [try-webview.sh](../../tests/gui/webview/try-webview.sh) outside the build. The build turns `JUCE_WEB_BROWSER` off for every target, and the probe turns it on for itself alone. It shows 220 knobs on the toy model in a window, five ways:
- **native**, each knob repainting itself;
- **gathered** or **limited** (16), as the ticks above;
- any of those three with **cached** knobs (`setBufferedToImage`);
- **native-software** (JUCE's renderer);
- **web**: a page of 220 SVG knobs drawn alike, served from memory by a resource provider. The tick emits a `values` event when anything changed, and a drag calls native functions back.

The native modes but the software one are built twice: once as JUCE ships, and once with `JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS`. Each run is a fresh process that measures three phases of 3 s at a 30 Hz refresh: at rest, four rows far apart moving, and every row moving. It also measures the time to the first paint, memory, and the WebKit processes it started (from `ps`).

### Tests

In [binding_candidates_test.cpp](../../tests/gui/binding_candidates_test.cpp) (`[gui][binding-candidates]`) and [editor_candidates_test.cpp](../../tests/plugin/editor_candidates_test.cpp) (`[plugin][editor-candidates]`):
- **Every binding shows, refreshes and drags the same.** A host's change shows at the next tick, once; a change set back before the tick shows nothing; a 100-pixel drag from 0.25 gives 0.75 in one begin, ten sets and one end. A stepped control sends only its steps.
- **A knob not showing isn't read** by a refresh that skips them. Headless, nothing is showing.
- **A gathered tick** shows each changed value with no knob repainting itself, and repaints the union of their bounds. Past its limit it gathers, and below it each knob repaints itself. **A cached knob shows its new value after a gathered tick**, drawing as a fresh grid does. This test was written after the probe's cached modes showed 0 paints with every row moving: the first `update()` left the cached drawing in place.
- **A double-click resets to the default inside a gesture of its own.** JUCE delivers both presses and releases before `mouseDoubleClick()`, so a knob that opens its gesture on the press sends two empty ones first (seven calls in all); the test pins that, for task 2 to settle.
- **The harness:** an image is the same twice, a knob's dial is opaque where it is drawn, and a changed value changes the hash.
- **The output with an editor open is the output without one, to the bit:** M1.9's busy script (every row automated) rendered twice, once with the editor ticked after every block.
- **A host's change shows at the next tick, in the table's text**, gathered or not, and every row's text is `getText()`'s.
- **A drag on a linked amp envelope knob opens its partner's gesture** (M1.9 task 7): one begin and one end for A and for B, in a listener on the processor, and B's value follows after a block.
- **The readouts show the last block's, read whole**, after a held chord.
- **Editors open, edit and close while the audio thread plays:** 20 editors in turn, each ticking and dragging Cutoff A five times while another thread runs blocks with notes. It passes under `tsan` (2026-12-12).
- **Each way in delivers a key in the next block, or the one after** (the collector spreads its messages by their arrival time). A full queue of capacity 9 holds 8 messages, refuses the ninth press, and keeps the releases until there is room.
- **60 wheel moves between two blocks are one message each:** a bend of 8192 + 5900, and CC 1 at 59. The next block is empty.

## What it measured

From the hidden reports, run in `relwithdebinfo` on an idle machine (Apple silicon, macOS, a Retina display): [binding_report.cpp](../../tests/gui/binding_report.cpp) (`[gui-binding-report]`) and [editor_report.cpp](../../tests/plugin/editor_report.cpp) (`[editor-report]`, which opens a window for each row of table 5). Then from three runs of the probe. CPU is a percentage of one core.

### Table 1: one tick over 220 knobs on the toy model, no window (µs; median of 2001)

| Binding | At rest | Per knob at rest (ns) | Every value changed |
|---|---|---|---|
| `ControlModel` (per control) | 0.54 | 2.5 | 1.17 |
| `ControlTable` (indexed) | 0.54 | 2.5 | 1.21 |
| `ControlFunctions` (closures) | 0.50 | 2.3 | 1.12 |
| `ControlTable`, read in one call (no compare) | 0.08 | 0.4 | |

"Every value changed" includes setting the 220 values. With no window, `repaint()` returns at once.

The three bindings cost the same. Polling every control costs half a microsecond a tick: 15 µs a second at 30 Hz.

### Table 2: drawing one toy knob into an image (µs; median of 2001)

| Renderer | 1× | 2× | 220 knobs at 2× (ms) |
|---|---|---|---|
| native (CoreGraphics on macOS) | 40.7 | 114.2 | 25.13 |
| software (JUCE's) | 27.8 | 36.8 | 8.09 |

Held at one value (table 2b), a knob takes 30 µs at 0 and 45 µs at 1 natively, and 21 and 33 µs in software. The value arc's length is the difference.

### Table 3: one tick of the editor on the processor, no window (µs; median of 2001)

| Load | Tick |
|---|---|
| at rest | 0.83 |
| every row changed (setting them included) | 4.25 |
| the text of every row (`getText()`, no tick; µs per row) | 0.22 |

### Table 4: building and drawing the whole editor (1090 × 704, 220 knobs; ms, median of 51)

| What | ms |
|---|---|
| construct (no window) | 0.05 |
| draw whole at 1×, native | 21.40 |
| draw whole at 1×, software | 17.35 |
| draw whole at 2×, native | 80.45 |
| draw whole at 2×, software | 23.07 |
| the 220 knobs one by one at 1×, native | 21.68 |
| the 220 knobs' text alone at 1×, native, the table's text | 0.60 |
| the same with a number like the toy's ("5.00") | 0.54 |

Into an image, JUCE's software renderer is 3.5 times as fast as CoreGraphics at 2×. The whole editor is the sum of its knobs, and their text is 3 % of it.

### Table 5: the editor in a window for 3 s

| Refresh | Repaint | Load | Ticks/s | µs per tick | Knob paints/s | Message thread | Other threads |
|---|---|---|---|---|---|---|---|
| timer, 30 Hz | each | at rest | 24.0 | 8.2 | 0 | 0.5 | 0.5 |
| timer, 30 Hz | each | playing a chord | 21.0 | 25.3 | 0 | 0.9 | 0.0 |
| timer, 30 Hz | each | silent, 4 rows automated | 24.7 | 78.3 | 4607 | 41.5 | 5.4 |
| timer, 30 Hz | each | playing, 4 rows automated | 25.3 | 81.5 | 4836 | 43.7 | 4.5 |
| timer, 30 Hz | each | playing, every row automated | 25.3 | 7042.9 | 5427 | 74.4 | 17.7 |
| timer, 30 Hz | gathered | playing, 4 rows automated | 25.3 | 63.2 | 4931 | 43.2 | 14.1 |
| timer, 30 Hz | gathered | playing, every row automated | 25.3 | 74.6 | 5573 | 54.7 | 17.6 |
| timer, 60 Hz | each | at rest | 47.7 | 9.2 | 0 | 0.7 | 0.7 |
| timer, 60 Hz | each | playing a chord | 49.3 | 23.5 | 0 | 1.5 | 0.3 |
| timer, 60 Hz | each | playing, 4 rows automated | 50.3 | 68.2 | 6491 | 61.5 | 7.3 |
| timer, 60 Hz | each | playing, every row automated | 44.0 | 7227.3 | 6673 | 94.4 | 19.7 |
| timer, 60 Hz | gathered | playing, every row automated | 44.0 | 59.9 | 8947 | 79.4 | 26.9 |
| vblank | each | at rest | 60.0 | 9.7 | 0 | 0.6 | 0.6 |
| vblank | each | playing a chord | 60.0 | 21.6 | 0 | 1.7 | 0.3 |
| vblank | each | playing, 4 rows automated | 60.3 | 59.2 | 7237 | 68.7 | 8.3 |
| vblank | each | playing, every row automated | 42.7 | 7623.1 | 6087 | 94.5 | 19.9 |
| vblank | gathered | playing, every row automated | 44.7 | 55.1 | 9753 | 82.9 | 27.9 |

"Other threads" is the process's CPU less the message thread's, the audio thread's and the host thread's. Rows omitted here are in the report: at 60 Hz and the vblank, silent with 4 rows automated, and gathered with 4 rows automated, each within 3 points of the "playing, 4 rows automated" row shown for its refresh.

What it shows:
- **At rest the editor costs nothing:** half a percent at 30 Hz, about 1 % at 60 Hz or the vblank, the meter included while a chord plays.
- **Four rows automated repaint almost every knob.** About 190 knobs are drawn per tick for four that changed: CoreGraphics draws the bounding box of the areas marked, not the areas, and four knobs far apart span the editor. The audio thread has no part in it: the same four rows silent cost the same.
- **Every row automated, each knob repainting itself, takes 7–8 ms a tick in `repaint()` alone.** It isn't drawing: each `repaint()` on macOS adds its area to the peer's list, then marks every area in the list for the display again (`NSViewComponentPeer::setNeedsDisplayRectangles`). So n repaints in one tick make about n²/2 calls, 24,000 for 220. Gathered, the tick takes 55–75 µs.
- **A 30 Hz `Timer` ticks 21–25 times a second**, not 30. The vblank keeps its 60. A refresh at the display's rate costs one and a half to two times a 30 Hz one whenever anything changes.
- **The knob costs about three times as much to draw here as in the probe** (about 90 µs a paint against 26), with the same code. Ruled out: the text (table 4), the value (table 2b), the composition (table 4's knobs one by one) and the audio thread (the silent row). The two builds differ in optimisation (`-O2` with the test runner, `-O3` with the probe), in the window's content and size, and in the editor's class. Comparisons hold within each table, not between them.

### Table 6: the keyboard's way in, the message thread pressing keys as fast as it can for 2 s

| Way in | Keys pressed | Presses refused | Blocks taken | `take()` median (µs) | 99.9 % (µs) | Longest (µs) |
|---|---|---|---|---|---|---|
| `MidiKeyboardState` (locked) | 509,646 | 0 | 734,797 | 0.04 | 747 | 20,737 |
| `MidiMessageCollector` (locked) | 85,689 | 0 | 314 | 0.08 | 87,560 | 88,567 |
| lock-free queue of 256 | 6,970,238 | 28,362,752 | 1,243,157 | 0.12 | 42 | 191 |

A message thread that never lets go of the lock (as here) makes the audio thread wait up to 21 ms behind `MidiKeyboardState`, and 89 ms behind the collector. The audio thread then takes 314 blocks in 2 s where it should take 1.5 million. The queue never waits. Its 42 µs at 99.9 % is a block taking a full queue's 256 messages. The refusals are the hammering thread finding the queue full, not lost keys: each was refused, and so never shown down.

Two things the prototype found in JUCE's keyboard state:
- **`processNextMidiBuffer()` adds the keys only with `injectIndirectEvents` true.** The first prototype passed false and its keys never arrived.
- **Its keys are spread over the block by their arrival times in milliseconds,** and a press or release clears events older than 500 ms. If the audio thread doesn't run for half a second (a host stopped), a press is lost and its release isn't.

### Table 7: native against WebView, the probe (median of three runs; 220 knobs, a 30 Hz refresh)

Main thread and helpers in % of a core, paints per second, open in ms, memory in MiB. "Helpers" are the WebKit processes the WebView starts.

| Editor | Build | Open | At rest | 4 rows: main | 4 rows: paints | All: main | All: paints | Own memory | Helpers' memory |
|---|---|---|---|---|---|---|---|---|---|
| native, each | JUCE as shipped | 68 | 1.2 | 14.3 | 5,464 | 39.4 | 5,940 | 78 | |
| native, gathered | JUCE as shipped | 94 | 1.3 | 14.4 | 6,051 | 14.5 | 6,087 | 67 | |
| native, limited (16) | JUCE as shipped | 66 | 1.3 | 15.6 | 5,977 | 14.3 | 6,013 | 80 | |
| native, each, cached | JUCE as shipped | 98 | 1.2 | 7.2 | 101 | 73.2 | 3,740 | 118 | |
| native, gathered, cached | JUCE as shipped | 72 | 1.2 | 6.3 | 98 | 63.6 | 4,767 | 118 | |
| native, limited, cached | JUCE as shipped | 100 | 1.3 | 7.2 | 100 | 64.4 | 4,913 | 118 | |
| native, each | multiple paint calls | 63 | 1.2 | 4.3 | 109 | 86.5 | 5,940 | 64 | |
| native, gathered | multiple paint calls | 60 | 1.3 | 73.3 | 5,977 | 70.4 | 6,013 | 64 | |
| native, limited (16) | multiple paint calls | 60 | 1.3 | 4.2 | 104 | 66.1 | 5,573 | 64 | |
| native, each, cached | multiple paint calls | 67 | 1.2 | 4.4 | 101 | 89.4 | 5,427 | 92 | |
| native, gathered, cached | multiple paint calls | 65 | 1.2 | 9.3 | 100 | 72.9 | 5,353 | 92 | |
| native, limited, cached | multiple paint calls | 67 | 1.3 | 4.3 | 100 | 74.0 | 5,500 | 92 | |
| native, JUCE's software renderer | JUCE as shipped | 55 | 1.3 | 24.6 | 5,537 | 46.7 | 5,573 | 112 | |
| **WebView** | JUCE as shipped | **1,072** | 1.3 | 3.1 + 9.0 | | 3.2 + 20.3 | | 72 | **110** (3 processes) |

What it shows:
- **No native setting wins both loads.** As JUCE ships, gathered or limited costs about 14 % either way, because CoreGraphics draws the bounding box. **`JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS`** draws each area through a Metal layer: four knobs then cost 4 % (about 100 paints a second, only those that changed), but a large area costs four to five times as much to draw (gathered, all moving: 70 % against 14.5 %). That also prices every whole-editor draw: opening, resizing, a preset load.
- **Caching each knob's drawing** saves the four-row case as JUCE ships (6–7 %), costs 40 MiB more, and doubles the cost when everything moves (each changed knob is drawn into its cache, then copied).
- **The WebView** costs little on the plugin's main thread (3 %), and 9–20 % in its helpers, about what native costs in total. But it takes **1.1 s to open** against 0.07 s, and adds **110 MiB in three helper processes** per editor. The page round trip (a native function's call and its answer) is 0.23 ms. JUCE draws nothing of it (`NSViewComponent::paint()` is empty), so none of the headless harness reaches it: a test sees a blank image.

### What wasn't measured

- **pluginval with a WebView editor:** that needs the plugin built with one. pluginval at strictness 10 already opens today's generic editor in three tests ("Editor", "Open editor whilst processing", "Editor Automation"), which every task's editor must pass.
- **Windows and Linux:** no window was opened there. Whether JUCE's console runners can draw images without a display on Linux is read from the source (below), and is confirmed in Version CI by the headless tests themselves.
- **Two editors on one processor** isn't a case JUCE's wrappers reach (one active editor, asserted).

## Recommendations

| # | Question | Recommendation | Why | Alternatives |
|---|---|---|---|---|
| 1 | **The binding** | **`libs/gui` defines one indexed model of the controls**, as `ControlTable`: for control i, its value (0–1), default, steps, text (and, from task 2, its parse), and begin, set and end. A component holds the model and an index. The plugin's adapter is one class over the processor: the rows' atomics, `getDefaultValue()`, the table's steps, `getText()`, and `beginDrag()`, `drag()` and `endDrag()` (so the AmpEnv link stays the processor's). Menus and cells (tasks 4 and 5) get models of the same shape. | The three cost the same (table 1). One object for the table, against 220 adapters or 1,540 closures; a bulk read is there if Phase 3 wants one. The index is the row the processor already knows. | One object per control; closures. |
| 2 | **The refresh** *(a choice for the owner)* | **A `juce::TimedCallback` at 30 Hz on the editor, polling every control** (not only those showing), repainting only on a change, the readouts in the same tick. | Half a percent at rest, and about 1 % with the meter moving (table 5); a tick at rest is under 10 µs in a window. A timer runs headless, so the tests drive it, and the same everywhere. Every control polled keeps a hidden page right when shown, for 0.8 µs a tick. | **60 Hz** or **the vblank**: smoother meters and drags, for one and a half to two times the cost of every change; the vblank also needs a window, and follows a 120 Hz display. |
| 3 | **The repaint** *(a choice for the owner)* | **Limited: up to 16 changed controls repaint themselves; past that, the editor repaints their union once.** JUCE's renderer as it ships (CoreGraphics on macOS), no multiple paint calls, no cached drawings. | 14–16 % in the probe's dense grid at 30 Hz whatever moves (table 7), where repainting each costs 39 % and 7 ms a tick in `repaint()` alone when everything moves (table 5). It costs a few lines in `libs/gui`. Whole-editor draws stay cheap (opening, task 3's resizing). | **Multiple paint calls with the limit:** 4 % for a few controls, 66 % for all, and every whole draw four to five times as dear. **Cached drawings:** 6–7 % for a few, 64–73 % for all, 40 MiB more. Revisited with the real design (task 2) and layout (task 4), and in Phase 3. |
| 4 | **The readouts** | **Read through `readout()`** (the sequence lock) in the same tick; each readout repaints only when its record differs. | A torn read is impossible by construction (M1.9 task 4), and the tests read whole blocks. | |
| 5 | **The editor's lifetime** | **The editor holds the processor and its own components, registers nothing with it, and keeps no state the processor needs.** Everything it shows starts from the processor's state at construction (the first tick). Its destructor stops its timer first. | Nothing to undo when a host destroys it, and nothing shared with the audio thread but atomics, the sequence lock and the processor's calls (`tsan`, 20 editors while playing). | |
| 6 | **The keyboard** | **A lock-free queue of 256 messages**, written by the message thread, read at the start of each block before the host's MIDI. A full queue refuses a press (the key isn't shown down) and keeps a release for the message thread's next tick. The keys a host plays are not shown on the keyboard in this task. | The audio thread never waits (table 6). JUCE's two classes lock, and the state drops a press older than 500 ms. | `MidiKeyboardState` (task 2 can still use JUCE's `MidiKeyboardComponent`, its state touched only on the message thread, feeding the queue from its listener). |
| 7 | **The wheels** | **One state per wheel** (an atomic value and a changed flag); its last value, once, at the start of the next block, as a pitch bend and CC 1. | A wheel is a state, not a history (test). As MIDI, the wheels behave exactly as a controller's: bend range, the mod wheel's routing, a learned CC 1. | Every move sent: up to 60 messages a block, none heard. |
| 8 | **Native or WebView** *(a choice for the owner)* | **Native JUCE components**, as CLAUDE.md has it. | The WebView takes 1.1 s to open and 110 MiB in three processes per editor (table 7); the headless harness sees none of it, so every task's tests would need a window; it adds WebView2 (Windows) and WebKitGTK (Linux) to the build and to users' machines. Its CPU is about native's in total. | **WebView:** a web designer's tools and CSS for the look (task 2), animations by the browser engine. |
| 9 | **The test harness** | **Components drawn headless into images with JUCE's software renderer**, the same code on every platform, and **checked by what they contain** (a colour at a point, a change between two values). Hashes only for a platform's own goldens, as the renders' are. Mouse and key events built by hand. The window's costs stay in hidden reports, never in a test. No Xvfb in Linux CI: confirmed when Version CI first runs the GUI tests. | Deterministic and headless on all three platforms (as read); the window's numbers vary with the machine. | Hashes everywhere: CoreGraphics, Direct2D and the software renderer anti-alias differently. |
| 10 | **The code's split** | **`libs/gui`**: the control model, the components' refresh and the limited tick, the harness's helpers. **`libs/interop`**: the keyboard's queue and the wheels' state, which the processor drains on the audio thread (generic: MIDI in, MIDI out). **`plugin/`**: the adapter, the editor, the drain in `processBlock()`, `createEditor()`. | `libs/gui` knows nothing about Brutalis, and the audio thread's side belongs beside the host's MIDI. | The queue in `libs/gui`. |
| 11 | **The tests stage 2 keeps** | The prototype's cases against the editor as built: the sound to the bit with the editor open, a host's change shown at the next tick, the linked drag's gestures, the readouts read whole, editors opening and closing under `tsan`, the keyboard's queue full and the wheels as a state; each run first against an inert stub. | The invariants. | |
| 12 | **The demo** | UI1–UI4 (inventory §13). | Nothing says how often Sylenth1's editor refreshes or what it costs. | |

**Choices for the project owner:**
- 2, the refresh: a 30 Hz timer, 60 Hz, or the display's vblank;
- 3, the repaint: limited as JUCE ships, multiple paint calls, or cached drawings;
- 8, native components or a WebView.

## The project owner's decision (2026-12-12)

The project owner chose every recommendation (Decisions log), the three choices included:
- **The binding (1):** one indexed control model in `libs/gui`, and one adapter over the processor in `plugin/`.
- **The refresh (2): a `juce::TimedCallback` at 30 Hz** on the editor, polling every control, repainting only on a change, the readouts in the same tick.
- **The repaint (3): limited.** Up to 16 changed controls repaint themselves; past that, the editor repaints their union once. JUCE's renderer as it ships: no multiple paint calls, no cached drawings.
- **Native components (8)**, not a WebView. CLAUDE.md's `libs/gui` stands.
- The readouts (4), the editor's lifetime (5), the keyboard's queue (6), the wheels' states (7), the harness (9), the split (10), the tests (11) and the demo (12) as recommended.

## What stage 2 needs

- **`libs/gui`**, knowing nothing about Brutalis: the control model (`ControlTable`'s shape); a refresh that polls a set of components and repaints at most 16 of them, or their union; the harness's helpers (an image at a scale with the software renderer, mouse events, a pixel check) for every later task's tests.
- **`libs/interop`**: a lock-free MIDI queue with its refusal and retry rule, and a wheel state.
- **`plugin/`**: the adapter over the processor; a first editor (a plain grid of knobs, the readouts and the keyboard, before task 2's design and task 4's layout) in `createEditor()`, replacing the generic one; the queue's and the wheels' drain at the start of `processBlock()`.
- **Tests**, each run first against an inert stub: the cases above, and pluginval and auval with the editor.

## As built

Stage 2 (2026-12-13) built the decision. Each test ran first against an inert stub and failed:
- **the library's:** all 6 refresh cases (26 of 39 assertions) and the 4 queue cases then written (6 of 8). The stubs: a knob that never reads, draws or drags, a tick that does nothing, a harness whose images are one pixel and whose events go nowhere, a queue that refuses every press and drains nothing.
- **the plugin's:** 9 of 12 cases, 1,060 of 1,378 assertions. The stubs: an adapter that answers 0 and empty text, an editor with unbound knobs that never ticks and ignores its keyboard and wheels, a processor that drains nothing and still makes JUCE's generic editor. The three that passed are guards a stub keeps too: the sound to the bit with the editor open, no allocation in a block, and editors opened and closed while playing. The breaks below catch each.

Then the real code went in, and 21 deliberate breaks were each built alone. 20 failed at least one test:
- **in `libs/gui`:**
  - past the limit, each repainting itself: 2 refresh cases, 1 editor case;
  - a changed component's cached image not dropped: 1 refresh case;
  - the area in the component's parent's coordinates, not the editor's: 1 refresh case;
  - a stepped drag not on its steps: 1 refresh case;
  - a double-click outside a gesture: 1 refresh case.
- **in `libs/interop`:**
  - a press taken while a release waits: 1 queue case;
  - a release sent past the ones waiting: 1 queue case;
  - the queue one short: 1 queue case, 1 editor case;
  - a wheel sent every block: 1 queue case, 1 editor case;
  - no room reserved for the editor's MIDI: 1 queue case.
- **in `plugin/`:**
  - the adapter in the row's units: 3 editor cases;
  - the adapter's drag outside a gesture: 1 editor case;
  - the readouts never read: 1 editor case;
  - a refused key shown down: 1 editor case;
  - the editor's keys left down when it closes: 1 editor case;
  - the pitch wheel left where it was let go: 1 editor case;
  - the editor's tick setting a row: 2 editor cases, the sound to the bit among them;
  - the generic editor: 1 editor case;
  - the editor's MIDI after the host's: 1 editor case;
  - no retry of the kept releases: 1 editor case.

**One break went uncaught: the editor's MIDI sent before the host's points at sample 0, not after.** No test hears it. A Polyphony point and then an oscillator's phase point (Retrig on), each at the sample of the key's note, sound the same in either order. The code keeps the host's own order, the point first.

**Three breaks first went uncaught and closed test gaps:**
- **A press taken while a release waits, and a release sent past the ones waiting.** The queue test filled the queue before releasing, so neither rule could act. It now drains the queue between the releases, which leaves room while releases still wait.
- **No room reserved for the editor's MIDI.** `AllocationCounter` counts `operator new`, but a `MidiBuffer` grows with `malloc`, so the processor's allocation test couldn't see it. The buffer and its reserve moved into `libs/interop` (`EditorMidi`), whose test checks that a full queue and both wheels leave the buffer's storage where it was.

A first form of the stepped-drag break didn't compile (it left `snapped()` unused). The form above passes no steps.

**What the build found.**
- **The adapter must read the row's host value, `getValue()`, not `value()`.** Both read the row's one atomic, but `value()` gives the row's own units (Volume 10, Octave 0), and the control model is 0–1. The adapter test caught it at once (116 assertions). The stage-1 prototype's `ProcessorTable` reads `value()`, so its knobs drew and labelled the row's units. Its costs stand (the drawing is the same work), but its knobs showed wrong values; it stays as measured.
- **`AllocationCounter` can't see JUCE's buffers.** It replaces `operator new`; `juce::Array`, under `MidiBuffer`, allocates with `malloc`. A block that grew a `MidiBuffer` counted no allocation. A test checks a buffer's storage directly instead (above).
- **A test must close an editor as a wrapper does:** `editorBeingDeleted()` before deleting it, or JUCE asserts in both destructors.
- **`AudioProcessorEditor` already has a member named `processor`** (a reference to the `AudioProcessor`). The editor's own pointer to `PluginProcessor` is `plugin`, or `-Wshadow-field` fails the build.
- **CC 1 is reserved** for the engine's mod wheel: it is never learned or mapped (M1.9 task 5). So nothing the editor sends (notes, the bend, CC 1) is anything to the program change reader or the CC map, and the editor's MIDI goes to the engine alone. Recommendation 7's "a learned CC 1" can't happen.

**What changed from the plan.**
- **The editor's MIDI isn't merged into the host's buffer.** Copying both into one buffer could allocate when a host sends more MIDI than its room. The keyboard and the wheels drain into a buffer of their own (`EditorMidi`), sized at construction for a full queue and both wheels; the block sends it to the engine after the host's points at sample 0 and before the host's MIDI, which is where a merged buffer would put it. A test compares the result with the host sending the same messages first, to the bit.
- **A press is refused while a release waits for room**, as well as when the queue is full. Otherwise the press would reach the block before the waiting release of the same key, which would silence it while it is shown down.
- **The kept releases are retried by the processor's own 30 Hz tick** (`messageTick()`), not the editor's: a release kept when the editor closes still goes.
- **The editor releases its keys when it closes**, so a note held with the mouse doesn't stick.
- **The placeholder knob is in `libs/gui`** (`anoesis::gui::Knob`), so the first editor and its tests use the library's component; task 2 replaces its look and settles its double-click.
- **The keyboard and wheels aren't hideable yet.** Hiding is a layout and settings matter (tasks 4 and 5).

**In `libs/gui`**, knowing nothing about Brutalis ([anoesis_gui.hpp](../../libs/gui/anoesis_gui/anoesis_gui.hpp)):
- [control_table.hpp](../../libs/gui/anoesis_gui/controls/control_table.hpp): `ControlTable`, the indexed model: `size()`, `value(i)`, `defaultValue(i)`, `steps(i)` (0 continuous, 2 a switch), `text(i, v)`, and `begin(i)`, `set(i, v)`, `end(i)`.
- [refresher.hpp](../../libs/gui/anoesis_gui/refresh/refresher.hpp): `LiveComponent` (a component with `update()`, which reads what it shows and says whether it changed) and `Refresher`, the editor's tick over them. Up to 16 changed components repaint themselves; past that, the parent repaints the union of their areas once, in its own coordinates, however deep they are. A changed component's cached image is dropped. `tick()` returns what changed, what repainted itself and the area.
- `knob.hpp`: `Knob`, the placeholder: the prototype's drawing, drag and double-click on a `ControlTable` and an index. Task 2 replaced it with the designed `Knob` in [controls.hpp](../../libs/gui/anoesis_gui/controls/controls.hpp) ([design.md](design.md#as-built)).
- [headless.hpp](../../libs/gui/anoesis_gui/testing/headless.hpp): `render()` (the software renderer, at a scale), `colourAt()`, `differingPixels()`, `dragBy()` and `doubleClick()`, for every later task's tests.

**In `libs/interop`** ([key_queue.hpp](../../libs/interop/anoesis_interop/midi/key_queue.hpp)):
- `KeyQueue`: 256 three-byte messages in a `juce::AbstractFifo`, one writer and one reader. `press()` (velocity 0–1 sent as 1–127) refuses when full or while a release waits; `release()` sends or keeps; `retry()` sends the kept ones in order; `drain()` adds everything waiting to a buffer at sample 0.
- `WheelState`: the bend (0–16383) and the mod wheel (0–127), each an atomic and a bit of one moved flag; `drain()` sends each moved wheel's last value once, as a pitch-wheel message and CC 1 on channel 1.
- `EditorMidi`: a `KeyQueue`, a `WheelState` and the audio thread's buffer, with room for a full queue and both wheels reserved at construction; `take()` drains the keys and then the wheels into it.

**In `plugin/`**:
- [plugin_editor.hpp](../../plugin/source/plugin_editor.hpp):
  - `EditorControls`, the adapter: `getValue()`, `getDefaultValue()`, the table's steps (a toggle 2, a continuous row 0), `getText(v, 64)`, and `beginDrag()`, `drag()` and `endDrag()`;
  - `ReadoutDisplay`, the meter and Voices through `readout()`, changed when anything it draws differs (not the block count);
  - `PluginEditor`: a knob per row in 20 columns, the readouts, and a strip with the pitch and mod wheels (`juce::Slider`s, the bend springing back to 8192) and JUCE's `MidiKeyboardComponent` on a `MidiKeyboardState` the message thread alone touches. Its listener presses and releases through the processor's queue; a refused press is taken off the keyboard. A `juce::TimedCallback` at 30 Hz calls `tick()`. The destructor stops the timer and releases every key.
- [plugin_processor.hpp](../../plugin/source/plugin_processor.hpp): an `EditorMidi`, and `keyQueue()` and `wheelState()` from it; `createEditor()` makes `PluginEditor`; `processBlock()` takes it after the channel check and forwards it as above; `messageTick()` calls `retry()`.

**The tests.**
- [tests/gui/refresh_test.cpp](../../tests/gui/refresh_test.cpp) (`[gui][refresh]`, 6 cases), on a toy table of its own:
  - a knob shows what its last `update()` read, and says when it changed;
  - a drag is one gesture, 0.025 a move for 40 pixels in 8, clamped at both ends; a stepped control sends only its steps;
  - a double-click sets the default in a gesture of its own;
  - **the limit:** 2 and 16 changed repaint each; 17 repaint their union once, `(0, 0, 192, 320)`; knobs nested in a panel give their area in the parent's coordinates;
  - every control is read, shown or not;
  - **the harness:** a knob drawn at 1 and 2 is its size times the scale; 0 and 1 differ in more than 50 pixels; the value arc's colour is where it ends at 1 and not at 0, at both scales; cached knobs past the limit draw as a fresh grid does.
- [tests/interop/key_queue_test.cpp](../../tests/interop/key_queue_test.cpp) (`[interop][key-queue]`, 5 cases): order, channels and velocities at sample 0; 256 held and the 257th refused; with room in the queue and releases waiting, a release queued behind them and a press refused; the releases sent in order; 10,000 notes through a queue of 16 between two threads, none lost or reordered; a wheel moved 60 times is one message at its last value, nothing new is nothing, out-of-range values clamp; `EditorMidi` takes a full queue and both wheels, keys first, without its buffer's storage moving.
- [tests/plugin/editor_test.cpp](../../tests/plugin/editor_test.cpp) (`[plugin][editor]`, 12 cases):
  - `createEditorAndMakeActive()` makes `PluginEditor`, with a knob bound to every row inside it;
  - the adapter's value, default, steps and text for every row, against the parameter's;
  - **the sound to the bit with the editor open**, ticked after every block of M1.9's busy script;
  - a host's change shown at the next tick, one knob repainting itself; every row moved, one union; the knob drawn headless shows it;
  - the linked drag's gestures, A's and B's, and B's knob following;
  - the readouts read whole, and no change when nothing shown changed;
  - **a key on the editor's keyboard to the bit as the host's note at sample 0, before the host's MIDI:** the host's note-off of the same key at sample 0 silences it; a phase point at the sample of a later key's note;
  - **the wheels, moved 11 times between blocks, to the bit as one bend and one CC 1** at sample 0; let go, the bend back at 8192;
  - a full queue: the 257th key not shown down, a release kept and sent by the processor's tick, to the bit;
  - closing the editor releases its keys, to the bit;
  - a block taking a full queue and both wheels allocates nothing (`AllocationCounter`);
  - **editors open, edit, play and close while the audio thread plays:** two editors at once, 20 times, ticking, dragging, playing keys and moving both wheels. It passes under `tsan`.

## What this pushes on

- **Task 2 (the components):** a double-click sends two empty gestures (begin, end) from its two presses before the reset's, because JUCE delivers both presses and releases before `mouseDoubleClick()`. Opening the gesture on the first move, not the press, would remove them. The knob's paint cost sets the editor's (table 4): the design's drawing is measured as this knob's was. Whether a component caches its drawing is decided with the design.
- **Task 2, as built:** `anoesis::gui::Knob` is a placeholder. Its drawing, its drag (200 pixels, no fine mode), its double-click's empty gestures and its accessibility are the design's. The keyboard and the wheels are JUCE's own `MidiKeyboardComponent` and two `Slider`s until the design draws its own; the keyboard shows only its own keys, not a host's.
- **Tasks 4 and 5 (the layout, the settings):** the keyboard and the wheels hideable (the owner's scope), and whether that is saved per user or per session.
- **Task 3 (resizing):** a whole draw at 2× natively takes 80 ms into an image (table 4), and resizing draws the whole editor at every step. Under multiple paint calls it would cost four to five times that.
- **Task 4 (the layout):** CoreGraphics repaints the bounding box of what changed. Controls that change together and often (the meter, the Voices display, the LCD) are best placed close together, so a playing editor's box stays small.
- **M1.12 (validation):** the editor's CPU in real hosts at rest, playing and automated; pluginval and auval with the editor as built; the keyboard against a host's MIDI in the Standalone.
- **Phase 3 (optimisation):** the probe's three-to-one difference with the test runner's window (table 5); multiple paint calls with a design whose areas are small; a cached drawing per panel.
- **Version CI:** the headless GUI tests on Linux (no display) and on Windows (the software renderer's images, hashed per platform).

## References

- KVR, LennarDigital forum: "Sylenth1 version 2.0 update" (August 2008), "gui memory leak?" (December 2008), "Ideabox" (November 2019); inventory §13.
- LennarDigital, [What's new](https://lennardigital.com/sylenth1/whatsnew.php), read 2026-12-12: v3.0, v3.000.
- JUCE 9.0.5: `juce_AudioProcessor.cpp` (`createEditorAndMakeActive()`, `editorBeingDeleted()`); `juce_NSViewComponentPeer_mac.mm` (`repaint()`, `setNeedsDisplayRectangles()`, `drawRect()`, `JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS`); `juce_VBlankAttachment.cpp`; `juce_Component.cpp` (`paintWithinParentContext()`, the cached image); `juce_MidiKeyboardState.cpp`; `juce_MidiMessageCollector.cpp`; `juce_AbstractFifo.h`; `juce_WebBrowserComponent.h` and `native/typescript/webview-interop`; `juce_NSViewComponent_mac.mm`; `juce_XWindowSystem_linux.cpp`.
- Tracktion, [pluginval](https://github.com/Tracktion/pluginval) 1.0.4: the editor tests at strictness 10.
- [parameters.md](../interop/parameters.md) (polling, recommendation 10), [session-state.md](../interop/session-state.md) (the readouts' sequence lock), [amp-envelope-link.md](../interop/amp-envelope-link.md) (the drag's gestures): what this builds on.

