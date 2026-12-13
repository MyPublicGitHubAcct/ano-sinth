# How to build the GUI

GUI work (M1.11) is the editor Brutalis is played and edited through: a component library in `libs/gui` that knows nothing about this synth, and the synth's own editor in `plugin/`. It differs from interop work in three ways:
- **The cost is in the window, not the block.** The audio thread must never notice the editor. What the editor costs is the message thread's time, decided mostly by how much it repaints and how its platform draws, and a headless test can't see that part.
- **Much of it is a matter of look,** which the project owner judges from rendered images, not numbers.
- **The GUI adds no behaviour:** every edit is a processor call already tested headless, so the GUI's own tests are about showing, reaching and sending, not about what an edit does.

This guide is the GUI-specific part of the process. Read [the common process](component-process.md) and [the interop guide](interop.md) first (the library/plugin split, front ends on the previous task's plugin, threads named for every operation); this guide doesn't repeat them.

Begun 2026-12-12 from M1.11 task 1's stage 1, and added to by its stage 2 ([editor.md](../gui/editor.md)). Each later task adds to it.

## What is different about GUI work

- **Two places for every piece of code**, as in interop: `libs/gui` is a JUCE module that knows nothing about Brutalis, so its components take a model (a control's value, default, steps, text and gestures) and its tests use a model of their own (`ToyRows`). Brutalis's names, layout and menus stay in `plugin/`. A component that needs a Brutalis row to be tested knows too much.
- **Polling, not listening.** The editor reads every value it shows on its own timer and repaints only what changed (M1.9 task 1, recommendation 10; task 1's recommendation 2). It registers nothing with the processor, so a host can destroy it at any moment and the processor is left as it was.
- **The window is half the system.** The display cycle, how the platform merges marked areas, and the renderer decide the cost. Read them in `external/JUCE` (`juce_NSViewComponentPeer_mac.mm` on macOS), and measure them in a window, in a hidden report, never in a test.
- **The sound is an invariant:** the plugin's output with the editor open is its output without one, to the bit. Every task keeps that test.
- **Original design only** (the clean room, D9). No Sylenth1 graphic, skin, layout, colour scheme or font, and no file of it read. What the demo shows is recorded as text in the inventory.

## Step 1 for the GUI: where the evidence is

- **The manual and the changelog** for what a user does: the interactions on p. 10 (inventory §13), v3.0's rewritten interface and v3.000's resizable, high-DPI and skinnable one (§15).
- **The developer's forum answers** for the failures a user saw: v2.0's constant redraw at 70–80 % of a core, v2.x's memory growing at each reopen (inventory §13, task 1). A defect the developer confirmed says what the behaviour was meant to be.
- **The demo, observed by the owner,** recorded as text only: what a drag, a double-click or a menu does, and how the editor looks at rest (UI1–UI4).
- **JUCE 9.0.5's source:** an editor's lifetime (`juce_AudioProcessor.cpp`), the peer's repaints (`juce_NSViewComponentPeer_mac.mm`), the cached image (`juce_Component.cpp`), the vblank (`juce_VBlankAttachment.cpp`), the keyboard's state (`juce_MidiKeyboardState.cpp`), the WebView (`juce_WebBrowserComponent.h`). Task 1's surprises were all here: every repaint on macOS re-sends every area not yet drawn; CoreGraphics draws the bounding box of what was marked; a child's cached drawing is dropped only by its own `repaint()`; the keyboard state adds its keys only with `injectIndirectEvents` true.
- **Other products** as design evidence only, named as such in the write-up.

## Step 2 for the GUI: the prototype

- **Two test assemblies**, as for interop: `tests/gui/<x>_candidates.*` holds the generic part on the toy model (the bindings, a knob, the ticks, the harness); `tests/plugin/<x>_candidates.*` holds the editor on the real processor, in front of the previous task's plugin, unchanged. The plugin one includes the gui one.
- **Every candidate a setting:** the binding as a template parameter, the refresh and the repaint as enums on the editor, each keyboard way in behind one interface.
- **Headless first.** `render()` draws a component into an image; `dragBy()` and `doubleClick()` drive it with hand-built mouse events. What needs a window (the display cycle, the vblank, the platform's merging) goes into a hidden report that opens one.
- **A probe of its own for what the build can't hold.** The build turns `JUCE_WEB_BROWSER` off, and a JUCE option such as `JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS` applies to a whole binary. Task 1's WebView probe is a project of its own under `tests/gui/webview/`, built by its script outside the build, each option its own build.

## Step 3 for the GUI: the measurements

| Question | Measurement | Where it is |
|---|---|---|
| Does the editor change the sound? | The plugin's output over the busy script with the editor ticked after every block, against none, to the bit | Task 1's first plugin test |
| What does a tick cost? | µs per tick over every control, at rest and with every value changed, headless | Task 1, tables 1 and 3 |
| What does a frame cost? | The message thread's CPU in a window for 3 s per refresh and load (at rest, playing, a few rows automated, every row automated), with the paints counted per second | Task 1, tables 5 and 7 |
| What does drawing cost? | One component and the whole editor into an image at 1× and 2×, per renderer, and broken down (the components one by one, the text alone, one value held) | Task 1, tables 2, 2b and 4 |
| Does a value cross whole and in time? | The readouts read through the sequence lock; a key in the next block; a wheel as one message a block; the audio thread's wait under a hammering message thread | Task 1, tests and table 6 |
| Is it safe to open and close? | Editors created, ticked, dragged and destroyed while another thread plays, under `tsan` | Task 1's lifetime test |
| Native or web? | The time to the first paint, the main thread and the helpers' CPU, memory and helper processes, from `ps`, three fresh runs each | Task 1, table 7 |

## A worked example: the repaint (M1.11 task 1)

The repaint shows the GUI's kind of question best: the answer was in the window, and the first numbers pointed the wrong way.

1. **Identify.** Sylenth1's v2.0 redrew its whole GUI constantly and cost most of a core (inventory §13). The plan asked: a timer or the vblank, at which rate, repainting only on a change.
2. **Prototype.** A knob that repaints only when its value's bits change, and a tick over all of them. Headless, the tick cost half a microsecond for 220 knobs (table 1): polling was free.
3. **Measure in a window, and find the surprises.** With every row automated, one tick took 7 ms, all in `repaint()`. Reading the macOS peer showed why: each repaint re-sends every area not yet drawn, so 220 repaints are 24,000 calls. A gathered tick (one repaint over the union) took 70 µs. Then four rows far apart repainted about 190 knobs a tick: CoreGraphics draws the bounding box. The probe measured the alternatives:
   - JUCE's option to draw each area separately: 4 % for a few rows, but 70 % when everything moves;
   - cached drawings: 6–7 % for a few, 64–73 % for all.

   The first cached run showed no paints at all with every row moving. That was a bug in the prototype, not a saving: a gathered tick never called the knob's own `repaint()`, which is what drops its cached drawing. A test that draws a cached grid after a gathered tick now pins it.
4. **Decide.** Limited (up to 16 changes repaint themselves, more are gathered) as JUCE ships: about 14 % for the dense grid whatever moves, a choice for the owner beside the other two.

## Step 4 for the GUI: building it

- **What `libs/gui` gives** (task 1, [editor.md](../gui/editor.md#as-built)): `ControlTable`, the indexed model a control is bound through; `LiveComponent`, a component whose `update()` reads what it shows and says whether it changed; `Refresher`, the editor's tick, which repaints up to 16 changed components each and past that their union once; `Knob`, a placeholder; and `headless::`, the harness.
- **A new component that shows something live** derives from `LiveComponent`, reads its value only in `update()`, never repaints itself there, and is added to the editor's `Refresher`. It listens to nothing.
- **Its tests draw it headless** with `headless::render()` (the software renderer, the same on every platform) and check what the image contains: `colourAt()` where something must be drawn, `differingPixels()` between two states. They drive it with `headless::dragBy()` and `doubleClick()`, on a toy model of their own.
- **The editor's tests on the processor**: the sound to the bit with the editor open and ticked; every row reachable; a host's change shown at the next tick; the gestures in order; anything the editor sends to the block compared, to the bit, with a host sending the same; editors opened and closed while playing, under `tsan`.
- **Tests against an inert stub first, then breaks**, as in [the interop guide](interop.md). A test the stub passes is a guard (the sound, no allocation, no race): a break must fail it.

## Common decisions

- **The binding:** per control, indexed or closures. They cost the same, so the decision is about shape: an indexed model is one adapter over the processor, and the index is the row it already knows (task 1).
- **The refresh:** a timer runs headless and the same everywhere; the vblank follows the display (60 or 120 Hz) and needs a window. A 30 Hz `Timer` on macOS ticks 21–25 times a second (task 1).
- **The repaint:** each control, gathered, or limited; the platform's merging decides which wins (task 1).
- **A history or a state:** a keyboard's notes are a history (every message, in order, through a lock-free queue); a wheel or a knob is a state (only the last value, through an atomic and a flag) (task 1).
- **What crosses to the audio thread:** only atomics, the readouts' sequence lock, the processor's calls, and the keyboard's queue. Never a lock the message thread holds: JUCE's keyboard state made the audio thread wait 21 ms (task 1, table 6).

## Things to watch out for

- **A headless number isn't a window's.** `repaint()` returns at once without a peer; a tick that costs 1 µs headless cost 7 ms in a window.
- **A count that drops to zero.** When paints per second fall to nothing with values moving, check that the screen still changes before celebrating.
- **Two builds compared.** The test runner and a probe differ in optimisation, window and class. Task 1 found the same knob three times as dear to draw in one as in the other. Compare within a table, not across.
- **Images hashed across platforms.** CoreGraphics, Direct2D and the software renderer anti-alias differently. Hash only a platform's own goldens; otherwise check what an image contains.
- **A JUCE option is per binary.** Measure it in a probe of its own, not in the test runner the rest of the suite shares.

## Pitfalls

| Pitfall | What went wrong | How it was found | The fix |
|---|---|---|---|
| **Quadratic repaints on macOS** | Each `repaint()` adds its area to the peer's list and marks every area in it again, so 220 repaints in one tick made about 24,000 calls: 7 ms a tick (task 1). | Table 5's µs per tick in a window, against table 1's headless half microsecond. | Gather: past a limit, one repaint over the union of what changed. |
| **The bounding box** | CoreGraphics merges every marked area into one before drawing; four knobs far apart redrew about 190 (task 1). | Paints counted per second in the window. | Recorded for the layout (task 4): what changes together sits together. JUCE's multiple paint calls fix it at a cost. |
| **A cached drawing never dropped** | A gathered tick repainted the parent, which copies each child's cached image; only a child's own `repaint()` drops it, so the knobs showed their old values (task 1). | The probe's cached modes counted no paints with every row moving. | `update()` drops the cache when the value changes; a test draws a cached grid after a gathered tick against a fresh one. |
| **Keys that never arrive** | `MidiKeyboardState::processNextMidiBuffer()` adds the keyboard's own keys only with `injectIndirectEvents` true; with false it only reads the block's MIDI (task 1). | The key-reaches-the-block test, for that way in alone. | Read the call's parameters in the source, not its name. |
| **A row's units for its host value** | `Parameter::value()` is the row's own units (Volume 10); a control model is 0–1, `getValue()`. Both read the one atomic, so nothing looked wrong: the stage-1 prototype drew and labelled the units (task 1). | Stage 2's adapter test, every row's value against `getValue()`. | Read the host value; test the adapter row by row against the parameter's own calls. |
| **A rule no test reaches** | The key queue refuses a press, and queues a release, while a release waits for room. Its test filled the queue first, so both rules were moot and two breaks went uncaught (task 1). | The breaks. | Drive the state the rule is for: room in the queue *and* a release waiting. |
| **An allocation the counter can't see** | `AllocationCounter` replaces `operator new`, but `juce::Array` (under `MidiBuffer`) allocates with `malloc`, so a block that grew a `MidiBuffer` counted nothing (task 1). | A break that removed the reserve went uncaught. | Keep the buffer and its reserve in a library class, and test that its storage doesn't move when it is filled to its limit. |
| **An editor deleted behind the processor's back** | JUCE asserts in the editor's and the processor's destructors unless `editorBeingDeleted()` is called first, as a wrapper does (task 1). | The assertions printed by an otherwise passing test. | A test that makes an editor with `createEditorAndMakeActive()` closes it with `editorBeingDeleted()`. |
| **`processor` is taken** | `AudioProcessorEditor` has a member `processor`, a reference to the `AudioProcessor`; an editor's own pointer of that name fails `-Wshadow-field` (task 1). | The build. | Call it `plugin`. |
| **No modal loop in the test runner** | `MessageManager::runDispatchLoopUntil()` exists only with `JUCE_MODAL_LOOPS_PERMITTED`, off in our targets (task 1). | The report didn't compile. | On macOS, run the main run loop (`CFRunLoopRunInMode`), which JUCE's queue, timers and drawing use; the probe turns the option on for itself. |

## Checklist (stage 1)

- [ ] The task's hand-offs read in PLAN.md; each is a requirement in the prototype.
- [ ] Sylenth1's evidence in the inventory as text (no screenshot or graphic in the repo); JUCE 9.0.5 read in `external/JUCE` and recorded in the write-up.
- [ ] The generic part on the toy model in `tests/gui/`, the editor on the real processor in `tests/plugin/`, in front of the previous task's plugin, unchanged.
- [ ] Every candidate a setting; what needs a window or a JUCE option measured in a hidden report or a probe of its own.
- [ ] The sound to the bit with the editor open; the thread of every operation named; `tsan` for the editor's lifetime.
- [ ] Anything that is a matter of look rendered for the owner, the images kept out of the repo.
- [ ] The report's tables; the write-up in its house order; the split between `libs/gui`, `libs/interop` and `plugin/` a recommendation.
- [ ] PLAN.md's status; the docs index; this guide.

## Checklist (stage 2)

- [ ] The prototype's settings are the decision.
- [ ] Library tests on their own model; each run against an inert stub first, the breaks counted.
- [ ] The prototype's exact answers kept: the values a scripted drag sends, the gestures in order, the text shown.
- [ ] `tools/check.sh` and `tools/check.sh --tsan`; pluginval (which opens the editor) and auval.
- [ ] The editor's MIDI, if any, sent where a host's would be and compared to the bit with the host sending it; no allocation in a block that takes it (`AllocationCounter`).
- [ ] The write-up's As built and What this pushes on; PLAN.md; this guide.
