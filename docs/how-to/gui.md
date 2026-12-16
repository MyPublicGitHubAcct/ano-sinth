# How to build the GUI

GUI work (M1.11) is the editor Brutalis is played and edited through: a component library in `libs/gui` that knows nothing about this synth, and the synth's own editor in `plugin/`. It differs from interop work in three ways:
- **The cost is in the window, not the block.** The audio thread must never notice the editor. What the editor costs is the message thread's time, decided mostly by how much it repaints and how its platform draws, and a headless test can't see that part.
- **Much of it is a matter of look,** which the project owner judges from rendered images, not numbers.
- **The GUI adds no behaviour:** every edit is a processor call already tested headless, so the GUI's own tests are about showing, reaching and sending, not about what an edit does.

This guide is the GUI-specific part of the process. Read [the common process](component-process.md) and [the interop guide](interop.md) first (the library/plugin split, front ends on the previous task's plugin, threads named for every operation); this guide doesn't repeat them.

Begun 2026-12-12 from M1.11 task 1's stage 1, and added to by its stage 2 ([editor.md](../gui/editor.md)), by task 2's stages 1 and 2 ([design.md](../gui/design.md)) by task 3's stages 1 and 2 ([resizing.md](../gui/resizing.md)) and by task 4's stages 1 and 2 ([layout.md](../gui/layout.md)). Each later task adds to it.

## What is different about GUI work

- **Two places for every piece of code**, as in interop: `libs/gui` is a JUCE module that knows nothing about Brutalis, so its components take a model (a control's value, default, steps, text and gestures) and its tests use a model of their own (`ToyRows`). Brutalis's names, layout and menus stay in `plugin/`. A component that needs a Brutalis row to be tested knows too much.
- **Polling, not listening.** The editor reads every value it shows on its own timer and repaints only what changed (M1.9 task 1, recommendation 10; task 1's recommendation 2). It registers nothing with the processor, so a host can destroy it at any moment and the processor is left as it was.
- **The window is half the system.** The display cycle, how the platform merges marked areas, and the renderer decide the cost. Read them in `external/JUCE` (`juce_NSViewComponentPeer_mac.mm` on macOS), and measure them in a window, in a hidden report, never in a test.
- **The sound is an invariant:** the plugin's output with the editor open is its output without one, to the bit. Every task keeps that test.
- **Original design only** (the clean room, D9). No Sylenth1 graphic, skin, layout, colour scheme or font, and no file of it read. What the demo shows is recorded as text in the inventory.

## Step 1 for the GUI: where the evidence is

- **The manual and the changelog** for what a user does: the interactions on p. 10 (inventory §13), v3.0's rewritten interface and v3.000's resizable, high-DPI and skinnable one (§15).
- **The manual's own text, read whole, before a hypothesis about it stands.** Extract it with `pdftotext -layout` into the scratchpad and search it; each page ends in a "- N -" line, so a quote's page is the next marker below it. Task 4 found the keyboard section (p. 29) that task 1 had said wasn't there, and the four sections and their placement (pp. 8–20). Record what it says in words, with pages; never describe or copy its figures.
- **The developer's forum answers** for the failures a user saw: v2.0's constant redraw at 70–80 % of a core, v2.x's memory growing at each reopen (inventory §13, task 1). A defect the developer confirmed says what the behaviour was meant to be.
- **The demo, observed by the owner,** recorded as text only: what a drag, a double-click or a menu does, and how the editor looks at rest (UI1–UI4).
- **JUCE 9.0.5's source:** an editor's lifetime (`juce_AudioProcessor.cpp`), the peer's repaints (`juce_NSViewComponentPeer_mac.mm`), the cached image (`juce_Component.cpp`), the vblank (`juce_VBlankAttachment.cpp`), the keyboard's state (`juce_MidiKeyboardState.cpp`), the WebView (`juce_WebBrowserComponent.h`). Task 1's surprises were all here: every repaint on macOS re-sends every area not yet drawn; CoreGraphics draws the bounding box of what was marked; a child's cached drawing is dropped only by its own `repaint()`; the keyboard state adds its keys only with `injectIndirectEvents` true.
- **Other products** as design evidence only, named as such in the write-up. Where Sylenth1's sources are silent (the wheel, the keys, Cmd-click), the common convention across products is the working value until the demo is observed (task 2: Serum's and Massive's manuals on the reset and menu clicks).
- **Each format's wrapper, read before a behaviour is assumed:** `juce_audio_plugin_client_VST3.cpp`, `juce_audio_plugin_client_AU_1.mm` and `juce_StandaloneFilterWindow.h`, and the hosting side in `juce_VST3PluginFormat.cpp` and `juce_AudioUnitPluginFormat.mm`. Task 3 found there that VST3's `checkSizeConstraint()` never calls the constrainer's `checkBounds()` and that a JUCE AU never takes a host's size.
- **A validator's own source, at its pinned tag,** before a plan counts on it: pluginval 1.0.4 opens editors but never resizes one (task 3).
- **JUCE's own widget, read before it is used or rejected:** `juce_Slider.cpp` told task 2 that a full drag is 250 px, Shift does nothing for one value, Alt-click resets, the gesture opens on the press, and a wheel notch moves by the platform's delta.

## Step 2 for the GUI: the prototype

- **Two test assemblies**, as for interop: `tests/gui/<x>_candidates.*` holds the generic part on the toy model (the bindings, a knob, the ticks, the harness); `tests/plugin/<x>_candidates.*` holds the editor on the real processor, in front of the previous task's plugin, unchanged. The plugin one includes the gui one.
- **Every candidate a setting:** the binding as a template parameter, the refresh and the repaint as enums on the editor, each keyboard way in behind one interface.
- **Headless first.** `render()` draws a component into an image; `dragBy()` and `doubleClick()` drive it with hand-built mouse events. What needs a window (the display cycle, the vblank, the platform's merging) goes into a hidden report that opens one.
- **The look as data.** Each candidate direction is a theme (colours by role, metrics, shapes, typefaces) and every component reads it, so the directions are the same code with different values, and their contrast is checked without drawing (task 2).
- **The interaction apart from the drawing.** A small class (task 2's `Gesturer`) takes the presses, moves, wheels and keys and sends the gestures, every rule a setting; the tests drive it directly and through one component.
- **Images for the owner come from a hidden report**, written to a folder an environment variable names, never into the repo; fonts that aren't decided yet are loaded the same way. The images go to a private artifact for the owner to compare.
- **A probe plugin and host for what a wrapper does** (task 3, `tests/gui/resize/`): a plugin with placeholder codes of its own, built as VST3, AU and Standalone, and a host that loads it through JUCE's own hosting (the AU registered in its process, nothing installed). They share one process, so they talk through its environment: a host's state formats wrap the plugin's own state. The Standalone drives its own editor and prints what happened.
- **A whole layout as data** (task 4): each item's place and the view it needs (a part, a page, a step page) as plain values, so reach, clicks, collisions and size are measured without drawing; a view that composes the real components from that data over the real processor, every action a processor call that already exists; and every candidate built from the same panel functions, so they differ only in arrangement.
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
| Is it readable? | Every text and state colour pair's WCAG 2.2 contrast ratio per theme (4.5:1 text, 3:1 states), as a test | Task 2, table 1 |
| What does each component cost? | Each component and a whole panel into an image at 1× and 2×, per direction | Task 2, table 2 |
| What does each action send? | The begin, set and end calls of a click, a double-click, a drag, a sideways drag, a wheel notch and a key, per candidate | Task 2, table 5 |
| Does the real text fit? | Every row's name and every value text it shows (sampled over 0–1), measured in each candidate's font against the control's width | Task 2, table 7 |
| Does a zoom draw the design? | The design under a transform at a scale against the design drawn at that density, pixel for pixel; a fresh layout against both | Task 3, tests and tables 1 and 2 |
| What does a resize do in each format? | The host's size and the editor's after a host's resize and after the plugin asks, per format and sizing, through a probe plugin and host | Task 3, tables 7 and 8 |
| Is it sharp at fractional scales? | A rule at several positions per scale (rows touched, rows with no full ink, its contrast); text's ink width against the scale | Task 3, tables 4 and 5 |
| Does it fit the screens? | The largest scale and step at which the editor fits common displays' logical sizes, less the bars | Task 3, table 6 |
| Is every control on the editor? | Every row, menu, cell, readout and key placed exactly once, or listed elsewhere with a reason; every name the session keeps accounted for | Task 4, tests |
| Does anything overlap? | Every pair of places shown together, in every view | Task 4, tests |
| How many clicks to each control? | From the editor as it opens, the clicks to a view that shows each item, by kind: the counts, the mean and the most | Task 4, table 2 |
| What is shown at once? | The rows of each group shown at home, per candidate | Task 4, table 3 |
| Does the text fit its place? | Every caption and every value text a control can show, against the width its place gives, squeezed or cut | Task 4, table 4 |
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

## A worked example: the double-click (M1.11 task 2)

1. **Identify.** Task 1 found that a double-click on its knob sent seven calls: JUCE delivers both presses and releases before `mouseDoubleClick()`, and the knob opened a gesture on each press. A host in touch mode may write a point for each empty gesture.
2. **Read.** `juce::Slider` does the same (`ScopedDragNotification` on the press). The manual asks that a click show the value and change nothing.
3. **Prototype the rule as a setting.** The gesture opens on the press, or on the first move that changes the value. Table 5 counted the calls for each action: a click 2 or 0, a double-click 7 or 3, a sideways drag 2 or 0, a real drag the same either way.
4. **Recommend** the gesture on the first change: no empty gestures, and a click that sends nothing is the manual's click.

## Step 4 for the GUI: building it

- **What `libs/gui` gives** (task 1, [editor.md](../gui/editor.md#as-built)): `ControlTable`, the indexed model a control is bound through, with each row's full name and a parse of typed text; `LiveComponent`, a component whose `update()` reads what it shows and says whether it changed; `Refresher`, the editor's tick, which repaints up to 16 changed components each and past that their union once; and `headless::`, the harness (`render`, `dragBy`, `click`, `wheel`, `doubleClick`).
- **And since task 2** ([design.md](../gui/design.md#as-built)): `Theme`, the palette, sizes, shapes and typefaces a product passes in, with `contrastFailures()`; `ThemeLook`, the `LookAndFeel` for what JUCE draws (menus, buttons, labels); `Interaction`, the numbers of the decided mouse rules, and `Gesturer`, the rules themselves; `Control` and its five kinds (`Knob`, `Fader`, `Stepper`, `Toggle`, `MenuButton`), each readable by a screen reader; and the displays: `LcdPanel`, `Meter`, `Wheel`, `Panel`, and `paintKey()` for a keyboard drawn by the product.
- **And since task 3** ([resizing.md](../gui/resizing.md#as-built)): `Zoom`, which holds an editor's one design at 100 % and draws it under a transform, a chosen scale met exactly and any other size fitted; `ScaleConstrainer`, the limits and the design's aspect for JUCE's corner and a host; `ScaleRange`, the scales allowed (75–200 %, steps of 25 %) and its clamp; `sizeMenu()`, the steps and "Set as default"; and `ThemeLook`'s corner. Nothing below the editor knows the zoom, so a new component needs nothing for it.
- **And since task 4** ([layout.md](../gui/layout.md#as-built)):
  - a control's `Form`: `compact` draws a knob's dial alone or a menu's box alone, filling the bounds;
  - `onTouch`, called on every press;
  - `ControlTable::heading()`: each new heading starts a column of a menu;
  - `Selector`: a few entries side by side, as segments or tabs, with room for a control drawn over each tab;
  - `DisplayLine`: the touched control's name and value, read at each tick.
- **And since task 5** ([browser.md](../gui/browser.md#as-built)):
  - menus as data (`MenuEntry`, `Menu`, `find()`, `choose()`, `texts()`), shown by `showMenu()` through JUCE's popup: a test reads and chooses what a click would show;
  - `Asker`, the file questions answered by callbacks (`ChooserAsker` asks JUCE's choosers asynchronously; `headless::ScriptedAsker` answers a test at once);
  - `Worker`, one background job whose last part runs on the message thread at `poll()` (the editor's tick), so a file's reading or writing never holds the message thread;
  - `Tile`, a drawn area a click presses and a right-click opens a menu on, a screen reader's button;
  - a control's padlock (`setLocked()`) and learn ring (`setLearning()`), drawn over it; a panel's ▼ (`Panel::onMenu`); a display line's notice, cut with an ellipsis, the whole in its tooltip.
- **And since M1.12 task 3** ([platforms-and-window.md](../plugin/platforms-and-window.md#as-built)):
  - `showMenu()` and `MenuButton` give a popup its target's LookAndFeel, which JUCE doesn't. Whoever owns that LookAndFeel calls `PopupMenu::dismissAllActiveMenus()` before it goes;
  - `readOnlyTextHandler()` makes a display a screen reader's text, its value read when asked; `Meter` and `DisplayLine` use it (`spoken()`). A component that is only drawn returns `createIgnoredAccessibilityHandler(*this)`, and its children are still read;
  - a component with neither fails the window test that no handler is untitled.
- **A menu built at the click:** a product's menus are functions returning `Menu`, built from the processor's state when opened, never kept. The editor shows them through one sink, so a test swaps the sink and reads the menu a click would have shown.
- **A layout as data:** the product's places, each with its bounds, caption, form and the view it needs, built once. The editor composes the components from it in its order, and a view's change shows and hides them at the tick. The tests measure the data (reach, overlaps, clicks) and the editor against it, so the two can't drift apart.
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

- **JUCE's widget or our own** (task 2): a JUCE widget owns its value and reports changes; ours is polled. Take JUCE's where it is a window or a whole widget (the popup menu, the keyboard) and colour it with a LookAndFeel built from the theme; draw our own controls.
- **When a gesture opens** (task 2): on the press sends empty gestures for a click and a double-click; on the first change sends none.
- **A transform or a fresh layout** (task 3): a transform draws exactly what a display of that density draws, with no code below the editor; a fresh layout needs the zoom in every pixel size the components draw with, or it departs from the design.
- **Steps or a fixed aspect for a drag** (task 3): steps hold in the Standalone but disagree with a VST3 host (its `checkSizeConstraint()` sees only the limits and the aspect); a menu of steps beside an aspect-locked drag agrees everywhere.
- **One part shown or both** (task 4): a part view reaches everything in fewer clicks and leaves room for the modulation beside it; both parts side by side compare at a glance but push the modulation behind a page.
- **A deck or pages** (task 4): a deck changes one area and keeps the rest still, so what is edited often stays shown; whole pages fit a smaller screen but separate a control from what it acts on.
- **A browser line or a page** (task 5): a line in the header keeps the panels in view and reaches a program in 1–2 clicks; a page shows category and author and never scrolls, but hides what is being edited.
- **Settings on a page or in menus** (task 5): a page can group by scope (this instance, every instance) and set any value with a knob; menus cover nothing but hold fixed values and lengthen MENU.
- **The system's font or an embedded one** (task 2): the system's differs per platform and may be missing on a Linux runner; an embedded one needs a licence that allows bundling (OFL 1.1) and its licence text beside it.

## Things to watch out for

- **A headless number isn't a window's.** `repaint()` returns at once without a peer; a tick that costs 1 µs headless cost 7 ms in a window.
- **A count that drops to zero.** When paints per second fall to nothing with values moving, check that the screen still changes before celebrating.
- **Two builds compared.** The test runner and a probe differ in optimisation, window and class. Task 1 found the same knob three times as dear to draw in one as in the other. Compare within a table, not across.
- **Images hashed across platforms.** CoreGraphics, Direct2D and the software renderer anti-alias differently. Hash only a platform's own goldens; otherwise check what an image contains.
- **Ctrl means two things.** JUCE's `isPopupMenu()` is a right-click *or* a Ctrl-click on macOS; `isCommandDown()` is Cmd on macOS and Ctrl elsewhere. A rule written as "Ctrl-click" is the context menu on a Mac (task 2).
- **A wheel's notch differs by platform:** 0.234 on Windows, 0.039 on macOS (task 2). Count notches; scale only a trackpad's smooth deltas.
- **Full names don't fit panels.** A row's name is its full name; a panel's caption is short. A screen reader needs the full one (task 2, table 7).
- **An empty caption is a caption.** When a layout gives a control no caption, set it empty; falling back to the table's name squeezes a full name into a column (task 4). A screen reader reads the title, not the caption.
- **Look at the editor as built, not only its tests.** A hidden report that writes its views as images outside the repo found what no test did (task 4).
- **A colour against two backgrounds.** A held key must stand out from white keys and black keys at once, so its luminance has a window (about 0.16–0.24 for 3:1 each way). Check such pairs before drawing (task 2).
- **The editor may not transform itself.** JUCE asserts in `editorResized()` unless the editor's transform is the host's; a zoom goes on a child (task 3).
- **A host may not resize the editor at all.** A JUCE AU takes no size from its host; only the editor's corner or its own `setSize()` resize it. The Standalone reads `isResizable()` once, when its window is made (task 3).
- **A scale that rounds to the same size.** `setSize()` with the editor's own size calls no `resized()`, so a scale chosen by a menu or a session is fitted after `setSize()` as well, or the editor keeps the old one (task 3).
- **No component at a point without a window.** `Component::getComponentAt()` on a headless editor found nothing, so a test that clicks "what is there" reads the view's own map of places instead (task 4).
- **Build a menu as data.** A list of entries (text, action, enabled, ticked, submenu) that a test reads and chooses from by path, turned into a `PopupMenu` only when shown. A shown popup needs a window and a modal loop a test can't drive (task 5).
- **Ask for files through a seam.** Every chooser through `FileChooser::launchAsync()`, behind an interface a test answers at once. JUCE compiles the modal choosers out (`JUCE_MODAL_LOOPS_PERMITTED` is 0), so nothing may wait on one (task 5).
- **A popup's columns are JUCE's.** It adds columns only until the menu is half the screen wide, so a long list scrolls on a laptop. Ask for them with `withMinimumNumColumns()`, and remember the popup grows with the editor's zoom (task 5, table 2).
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
| **Enter and Esc that never arrive** | `TextEditor` posts Enter and Esc to its listeners as messages, so a headless test that types them sees nothing happen (task 5). | The rename box's test. | Call the `Label`'s protected `textEditorReturnKeyPressed()` and `textEditorEscapeKeyPressed()` through a subclass. |
| **A click elsewhere that applies** | JUCE's `Label` applies its text when focus leaves, unless `setEditable()`'s third argument is true; the manual wants a click elsewhere to cancel (task 5). | A test of both settings. | `setEditable(false, false, true)`. |
| **A right-click seen as a left one** | A headless click's `mouseUp` carries no button, so a component that reads the right button there opens the left-click's popup (task 5). | The strip's right-click test. | Read `isPopupMenu()` in `mouseDown`, as `libs/gui`'s controls do, and act on it at the release. |
| **A click that posts** | `Button::triggerClick()` posts the click, so a headless test sees nothing until the message loop runs (task 5). | The settings page's buttons. | Call `onClick()` as the click would. |
| **`processor` is taken** | `AudioProcessorEditor` has a member `processor`, a reference to the `AudioProcessor`; an editor's own pointer of that name fails `-Wshadow-field` (task 1). | The build. | Call it `plugin`. |
| **No handler without a window** | `Component::getAccessibilityHandler()` returns null when the component has no window, so a headless test of a screen reader's view read nothing (task 2). | The first accessibility test. | Call the component's own `createAccessibilityHandler()` (public, as JUCE declares it), and check a real window in M1.12. |
| **`juce::String(x, 0)` is every digit** | Zero decimal places means no limit, not none: an envelope time showed "158.489 ms" (task 2). | The rendered panel. | Round to an integer and convert that. |
| **One name in two files** | The module is one unity build: each folder's `.cpp` is `#include`d into `anoesis_gui.cpp`, so two anonymous-namespace helpers called `sweepStart` (and `sameBits`) clashed (task 2). | The build. | Share a helper through a `detail` header; give file-local ones names of their own. |
| **A cached image rounds differently** | A component drawn through `setBufferedToImage` anti-aliases its edges a little differently from one drawn straight; 118 pixels differed between two grids that showed the same values (task 2). | The cached-grid test. | Compare a cached grid with a cached grid. |
| **`triggerClick()` doesn't click yet** | `Button::triggerClick()` posts a message; without a dispatch loop the button's `onClick` never runs in a test (task 2). | The keyboard button's test saw no change. | Call `onClick()` in a test; click a real window in M1.12. |
| **A host's state isn't the plugin's** | The probe host read the editor's size from `getStateInformation()` and got nothing: JUCE's VST3 and AU hosts wrap the plugin's own state in theirs (task 3). | Every row read 0 × 0. | Talk through something both sides share (the process's environment), or parse the host format's wrapper. |
| **A timing of nothing** | The placeholder's `resized()` timed at 0.6 µs for 220 controls: it gives each the same bounds, and JUCE returns at once (task 3). | The number was too small for 220 calls. | Time the work a resize really does: bounds that change. |
| **JUCE's fixed aspect picks a side** | A corner that moves both edges keeps the side that grew more; 760 × 500 became 1077 × 500, not 760 × 353 (task 3). | The constrainer's test. | Expect JUCE's rule, or constrain from one side. |
| **The constrainer after the corner** | `setConstrainer()` decides whether a host may resize the editor from the constrainer's limits; in the constructor the design's size isn't known, so they are equal, and called after `setResizable(true, true)` it turns a host's resizing off (task 3). | JUCE's `juce_AudioProcessorEditor.cpp`, read while building. | `setConstrainer()` first, then `setResizable()`; a test that the editor is resizable from its constructor. |
| **`getScaleFactor()` is deprecated** | JUCE 9.0.5 deprecates `Component::getScaleFactor()`, so a test reading the zoom with it fails `-Werror` (task 3). | The build. | Read the transform: `getTransform().mat00`. |
| **A hypothesis the source contradicts** | Task 1 wrote that the manual describes no keyboard (UI1); its p. 29 describes a 5-octave keyboard with pitch and mod wheels. PLAN.md's scope repeated the reason (task 4). | Reading the manual's whole text for the layout. | Read the source whole before writing "it says nothing"; correct the inventory, the write-up and the plan in one change, and keep the old hypothesis visible as corrected. |
| **A PDF fetched as text** | A web fetch of the manual came back as undecoded bytes, and the agent reading it reported nothing (task 4). | The empty report. | Save the PDF and run `pdftotext -layout` on it locally; search the text. |
| **One readout placed twice** | Candidate C placed the meter and Voices in its header and again in its mixer row (task 4). | The reach test: every item exactly once. | Panel functions that place only their own items; shared ones placed by the arrangement. |
| **An iterator over a temporary menu** | `PopupMenu::MenuItemIterator` keeps a pointer to its menu; `MenuItemIterator it(button.menu())` walks a menu already destroyed, so a ticked item was never found (task 4). | The test of the ticked item failed against the real code. | Walk a named copy: `const auto m = button.menu(); MenuItemIterator it(m);`. |
| **A fallback that hides an intent** | The editor left a control's caption as the table's name when its place gave none, so each step's Velocity showed "Arp Step 1 Velocity" squeezed under its column (task 4). | The images of the editor as built. | Set every caption from its place, empty included, and test every place's caption. |
| **No modal loop in the test runner** | `MessageManager::runDispatchLoopUntil()` exists only with `JUCE_MODAL_LOOPS_PERMITTED`, off in our targets (task 1). | The report didn't compile. | On macOS, run the main run loop (`CFRunLoopRunInMode`), which JUCE's queue, timers and drawing use; the probe turns the option on for itself. |
| **A mark tested only by its input** | The panel's ▼ opened its menu on a click but was never drawn; only the test comparing a panel's image with and without its menu saw it (task 5). | That image test. | Test what a mark draws as well as what it does. |
| **A "free" CC that isn't** | A learn test meant to take an unmapped CC took CC 21, Osc B1 Phase's default, and CC 0 is bank select, read before the map (task 5). | The notice's text. | Find a free CC from the map at run time, in MIDI's undefined 102–119. |
| **Two free functions, one argument type** | The prototype's `bankNotice` and the plugin's both take the processor's `BankReport`; with both headers in scope, argument-dependent lookup made an unqualified call ambiguous (task 5). | The build. | Qualify the call in the prototype; give a prototype's helpers its own namespace from the start. |
| **`getTooltip()` isn't `const`** | `SettableTooltipClient::getTooltip()` is a non-const override, so a test reading a component through a const reference can't ask it (task 5). | The build. | Give the editor a non-const accessor beside the const one. |
| **Two pages that close each other** | Opening the browser page called `openSettings(false)` and the settings page `openBrowser(false)`: a call chain clang-tidy's `misc-no-recursion` refuses (task 5). | clang-tidy. | A `hide…()` per page that calls nothing back; each `open…(true)` hides the other. |

## Checklist (stage 1)

- [ ] The task's hand-offs read in PLAN.md; each is a requirement in the prototype.
- [ ] The manual's text read whole (extracted with `pdftotext`) for what the task asks, before an earlier hypothesis is relied on.
- [ ] Sylenth1's evidence in the inventory as text (no screenshot or graphic in the repo); JUCE 9.0.5 read in `external/JUCE` and recorded in the write-up.
- [ ] The generic part on the toy model in `tests/gui/`, the editor on the real processor in `tests/plugin/`, in front of the previous task's plugin, unchanged.
- [ ] Every candidate a setting; what needs a window or a JUCE option measured in a hidden report or a probe of its own.
- [ ] The sound to the bit with the editor open; the thread of every operation named; `tsan` for the editor's lifetime.
- [ ] Anything that is a matter of look rendered for the owner, the images kept out of the repo (a hidden report writing to a folder outside it, published as a private artifact).
- [ ] Every theme's text and state colours measured for contrast (WCAG 2.2 AA), as a test; the real rows' text measured in each candidate's font.
- [ ] A font's licence read before it is used even for an image; none committed before the decision.
- [ ] What a wrapper or a validator does read in its source, and measured through a probe where the plan depends on it.
- [ ] The report's tables; the write-up in its house order; the split between `libs/gui`, `libs/interop` and `plugin/` a recommendation.
- [ ] PLAN.md's status; the docs index; this guide.

## Checklist (stage 2)

- [ ] The prototype's settings are the decision.
- [ ] Library tests on their own model; each run against an inert stub first, the breaks counted.
- [ ] The prototype's exact answers kept: the values a scripted drag sends, the gestures in order, the text shown.
- [ ] `tools/check.sh` and `tools/check.sh --tsan`; pluginval (which opens the editor) and auval.
- [ ] The editor's MIDI, if any, sent where a host's would be and compared to the bit with the host sending it; no allocation in a block that takes it (`AllocationCounter`).
- [ ] The write-up's As built and What this pushes on; PLAN.md; this guide.
