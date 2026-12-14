# Resizing and high DPI

M1.11 task 3: how Brutalis's editor meets a size. It covers whether one fixed design is scaled whole or laid out afresh, which sizes a drag may give, the limits, where the size is kept, and what each format's wrapper does with a resize. This page covers:

- **Theory:** logical and physical pixels; a display's density and an editor's zoom; a transform against a layout; constraining a size; how each plugin format sizes a view.
- **The evidence:** what Sylenth1's sources say about its resizable GUI (inventory §13, UI14–UI19); what JUCE 9.0.5's editor, constrainer and VST3, AU and Standalone wrappers do, read in `external/JUCE`; what pluginval 1.0.4 does with an editor.
- **The prototype:** a toy editor of libs/gui's own components in a frame that scales by a transform or by a fresh layout, under free, fixed-aspect or stepped sizing; Brutalis's editor measured at each scale; a probe plugin and host that resize through each format's wrapper.
- **What it measured**, **the recommendations** for the project owner, the decision, **what was built** in stage 2, and what this pushes on.

**Status:** stage 1 done (2026-12-13): the evidence gathered, the candidates measured, the crops rendered for the owner ([the comparison](https://claude.ai/artifact/DE7RawLgpwLyH3vn5xCm9q), private; the images are not in the repo). The project owner chose every recommendation the same day ([the decision](#the-project-owners-decision-2026-12-13)). Stage 2 is done (2026-12-13, [as built](#as-built)): the zoom, its constrainer and the size menu in `libs/gui`, and Brutalis's editor resizable from 75 % to 200 %, its scale kept per session with a per-user default.

## Theory

### Logical and physical pixels

An editor is laid out in **logical pixels** (macOS's points; Windows's device-independent pixels). The system draws each one as one or more **physical pixels**: two by two on a Retina display (a *backing scale* of 2), 1.25, 1.5 or more on a Windows display scaled to 125 % or 150 %. A plugin that draws vectors (paths, arcs, text) is drawn at the physical resolution with no work of its own. A plugin that draws bitmaps needs an image per density, or the system enlarges a 1× image and it blurs.

### A display's density and an editor's zoom

These are two different scales that multiply:

- **The density** is the system's. JUCE reads it on macOS from the window's `backingScaleFactor`, and the CoreGraphics context arrives already scaled. On Windows it follows the monitor's DPI (JUCE is per-monitor DPI aware by default, `JUCE_WIN_PER_MONITOR_DPI_AWARE`), or the scale a VST3 host reports with `IPlugViewContentScaleSupport::setContentScaleFactor()`. The editor's logical size doesn't change with it.
- **The zoom** is the user's: "make the editor 150 %". The editor's logical size changes, and so does everything in it.

On a Retina display at a 150 % zoom, one design pixel is three physical pixels.

### A transform or a layout

An editor can meet a zoom in two ways:

- **One fixed design under a transform:** the whole design is laid out once at 100 %, and an `AffineTransform::scale(s)` on its component draws it, hit-tests it and maps the mouse into it. Everything scales together because nothing knows the zoom.
- **Laid out afresh at each size:** each component is placed at its 100 % rectangle times the zoom, and every size it draws with (rules, text, insets, the dot in a knob's centre) must be multiplied by the zoom too. A layout can also *reflow*: show more controls in more space rather than larger ones. That fits documents, not an instrument whose panels the hand learns.

### Constraining a size

A **constrainer** (JUCE's `ComponentBoundsConstrainer`) answers "what size may I be?" when a window's edge or corner is dragged. It applies a minimum and maximum, optionally a fixed aspect ratio, and, through its virtual `checkBounds()`, any rule of its own, such as snapping to a list of sizes. Three policies:

- **Free:** any width and height in the limits. A fixed design fits the smaller ratio and leaves bands.
- **A fixed aspect:** any scale; the design always fills the window.
- **Steps:** a list (100 %, 125 %, …); a drag snaps to the nearest.

### How each format sizes a view

- **VST3:** the host owns the window. It asks the view whether it can resize (`canResize()`), asks it to check a size (`checkSizeConstraint()`), then tells it the size (`onSize()`). The view asks for a size of its own with `IPlugFrame::resizeView()`, and the host answers with `onSize()`.
- **AU (v2, Cocoa):** the plugin returns an `NSView`. The host places it and follows the view's frame when the plugin changes it. Hosts generally don't resize an AU's view from their own window.
- **Standalone:** JUCE's own window, which resizes when the editor says it may.

## The evidence

### Sylenth1

Gathered into the inventory (§13, [Resizing: what is known](../reference/sylenth1-features.md#resizing-what-is-known), questions UI14–UI19):

- **v3.000: "Added GUI resizing to any size."** and "New high resolution skins for high DPI monitors." Later lines: v3.052 "Now fully compatible with Retina displays", v3.055 "Fixes skin resizing issues", v3.063 "Improved image rendering on Retina displays", v3.072 "Fixes initial scaling issues" and "Added GUI scaling check (Windows)", v3.073 "Added larger scales to skin sizes menu".
- **The developer, 2020:** "just drag Sylenth1 by the lower right corner to any size you want. Or click MENU -> Size and select your preferred size there." So there are two ways: the plugin's own corner (free, by his words), and a menu of sizes.
- **The developer, 2019:** not every skin has "200% scale images"; a skin with only 100 % images "resize[d] to 150 or even 200%" looks blurry. Sylenth1's skins are bitmaps scaled whole, so a size between a skin's image sets is drawn from a resampled image. Sylenth1 scales one fixed design.
- **The developer, 2019:** "MENU -> 'Set skin as default..'" sets "the currently selected skin and size as the default skin and size". So the size has a per-user default.
- **A host's developer (Renoise), 2020:** Sylenth1 on Windows "claims to support (HiDPI) scaling via the Juce framework … but actually doesn't apply it". This is one third-party report, from before v3.072's Windows scaling fixes.
- **Nothing says:** whether the corner keeps the aspect, the limits, the sizes the menu lists, whether a project restores a size other than the default, whether a host's window edge resizes it, or whether a drag's distance grows with the size. These are questions for the demo (UI14–UI19).

### JUCE 9.0.5

Read in `external/JUCE`:

- **The editor may not transform itself.** `AudioProcessorEditor::editorResized()` asserts that the editor's transform is the host's (`juce_AudioProcessorEditor.cpp`): "If you want to scale the whole of your UI use Desktop::setGlobalScaleFactor(), or … put the component you want to transform in a child of the editor". A fixed design under a transform is a child of the editor.
- **`setResizable(host, corner)` and `setResizeLimits()`** set `resizableByHost` and the default constrainer; `setConstrainer()` takes our own. The corner is a `ResizableCornerComponent` of 18 px that drags through the editor's constrainer.
- **VST3** (`juce_audio_plugin_client_VST3.cpp`): `canResize()` is `isResizable()`. **`checkSizeConstraint()` reads only the constrainer's minimum, maximum and fixed aspect ratio; it never calls `checkBounds()`.** `onSize()` then calls the editor's `setBoundsConstrained()`, which does call `checkBounds()`, inside a guard that stops the wrapper telling the host the result. A constrainer that snaps to steps therefore leaves the host's window at the size it asked for and the editor smaller (measured below). **`setContentScaleFactor()` is honoured on Windows and Linux only** (it returns `kResultFalse` on macOS). The scale goes to the peer (`setCustomPlatformScaleFactor()`) through `PluginScaleFactorManager`, not to the editor's `setScaleFactor()`, so the editor's logical size stays the same.
- **AU** (`juce_audio_plugin_client_AU_1.mm`): the `EditorCompHolder` follows the editor (`childBoundsChanged()` sets the host view's frame), but nothing passes the host view's size to the editor. A host can't resize a JUCE AU's editor. Only the editor itself can, by its corner or by its own `setSize()`.
- **Standalone** (`juce_StandaloneFilterWindow.h`): the window is resizable if `editor->isResizable()` *when the window is made*. Its `DecoratorConstrainer` forwards to the editor's constrainer, `checkBounds()` included, so steps hold. It saves the window's position in its properties, not its size.
- **The density:** `NSViewComponentPeer` takes the screen's `backingScaleFactor`; `Component::getApproximateScaleFactorForComponent()` multiplies every transform up the tree with the desktop scale, which is what a cached image would be drawn at.

### pluginval 1.0.4

Read at its tag (`Source/tests/BasicTests.cpp`, `EditorTests.cpp`, `TestUtilities.h`): its editor tests ("Editor", "Open editor whilst processing", "Editor Automation", "Editor stress") **create, show and destroy the editor; none resizes it.** The only scale test, "Editor DPI Awareness", opens the editor with DPI awareness off and exists on Windows only. PLAN.md's invariant ("pluginval … which opens and resizes the editor") overstated it: the resize is ours to test.

## The prototype

**On a toy design** ([tests/gui/resize_candidates.hpp](../../tests/gui/resize_candidates.hpp)), knowing nothing about Brutalis:

- **`ToyDesign`**, 560 × 260: libs/gui's own components as built in task 2 on the toy table, with the toy theme (Drafting's metrics: 1.25 px rules, 11.5 px captions). An oscillator panel (two knobs, a stepper, a menu, a switch), a filter panel (a menu, a fader, a knob), the LCD, the meter and a wheel. `layOut(s)` places each child at its 100 % rectangle times `s` (edges rounded, so neighbours stay neighbours) and multiplies the theme's sizes by `s`.
- **`Scaling`**: `transform` keeps the design at 100 % and sets `AffineTransform::scale(s)` on it, centred; `reflow` lays it out at `s`.
- **`Sizing`** and **`ScaleConstrainer`**: `free` (limits only), `aspect` (the design's ratio fixed) and `steps` (75 % to 200 % in quarters, snapped in `checkBounds()`), with the limits as sizes.
- **`ResizableFrame`**: meets any size with the largest scale at which the design fits, the bands drawn as the background; `setScale()` sizes it through the constrainer.

**On Brutalis** ([tests/plugin/resize_report.cpp](../../tests/plugin/resize_report.cpp)): the editor as task 2 built it (1362 × 856 with the keyboard, 220 controls, the embedded IBM Plex) drawn at each scale, its controls moved as a reflow would, its type through a transform at each scale, and which scales fit common displays.

**Through each format's wrapper** ([tests/gui/resize/](../../tests/gui/resize/)): a project of its own, built and run by `try-resize.sh`, as task 1's WebView probe is. The **probe plugin** is a silent synth with placeholder codes of its own (not Brutalis's). Its editor is `ResizableFrame` with JUCE's corner and a `ScaleConstrainer`, the candidate chosen by an environment variable. It is built as VST3, AU and Standalone. The **probe host** loads the VST3 and the AU through JUCE 9.0.5's own hosting (the AU registered in the host's process only; nothing is installed). It opens each candidate's editor in a window and resizes it from both sides: the host's window to 137 % and to twice as wide, and the plugin asking for 150 %, as a size menu or a restored session would. Host and plugin share the process, so they talk through its environment, because the host's state formats wrap the plugin's own state. **In the Standalone** the editor drives itself: it asks for 150 %, has its window dragged and its corner dragged, and prints what each gave.

### Tests

In [resize_candidates_test.cpp](../../tests/gui/resize_candidates_test.cpp) (`[gui][resize-candidates]`, 6 cases):
- **The arithmetic:** the fit is the smaller ratio; the nearest step; a design's size at a scale; two rectangles that touch at 100 % touch at 110 %, 125 %, 133 %, 150 % and 175 %.
- **The constrainer:** free keeps any size in the limits and clamps to 420 × 195 and 1120 × 520; a fixed aspect keeps the ratio (JUCE's rule when a corner moves both edges: the side that grew more wins, 760 × 500 becoming 1077 × 500); steps snap 760 × 353 to 125 % (700 × 325) and 800 × 372 to 150 %. **What JUCE's VST3 wrapper answers `checkSizeConstraint()`** (its arithmetic, from the constrainer's getters) is 760 × 353, which isn't a step.
- **A transform keeps the design, a reflow lays it out:** at 125 % the transform's knob is still 64 × 84 at (20, 40), and 80 px wide at x = 25 on the frame; the reflow's is (25, 50, 80, 105), its caption 14.4 px.
- **What each draws:** the two are the same to the pixel at 100 %. **A 200 % zoom under a transform draws exactly what a display of density 2 draws** (0 pixels differ). At 200 % a reflow differs from the design in more than 1000 pixels (table 1: 91,293).
- **A drag at 200 %:** 100 px of the frame moves a knob 0.2 under a transform (the design's 50 px) and 0.4 under a reflow (the screen's 100 px).
- **Bands:** a free frame at 1120 × 260 stays at 100 % with half its area unused; a fixed aspect turns the same request into 1120 × 520.

## What it measured

From the hidden reports, run in `relwithdebinfo` on an idle machine (Apple silicon, macOS, a Retina display): [resize_report.cpp](../../tests/gui/resize_report.cpp) (`[gui-resize-report]`, which also writes the crops outside the repo) and [tests/plugin/resize_report.cpp](../../tests/plugin/resize_report.cpp) (`[resize-report]`). Then from `tests/gui/resize/try-resize.sh`.

### Table 1: the toy design drawn whole at a scale (µs; median of 101)

| Scale | Size | Transform, software | Reflow, software | Transform, native | Reflow, native | Pixels differing |
|---|---|---|---|---|---|---|
| 100 % | 560 × 260 | 274 | 278 | 427 | 423 | 0 of 145,600 |
| 125 % | 700 × 325 | 373 | 360 | 558 | 554 | 28,554 of 227,500 |
| 150 % | 840 × 390 | 415 | 423 | 642 | 679 | 46,077 of 327,600 |
| 175 % | 980 × 455 | 484 | 499 | 734 | 779 | 68,012 of 445,900 |
| 200 % | 1120 × 520 | 528 | 594 | 1,039 | 998 | 91,293 of 582,400 |
| 250 % | 1400 × 650 | 806 | 779 | 1,289 | 1,350 | 140,084 of 910,000 |
| 300 % | 1680 × 780 | 944 | 995 | 1,698 | 1,772 | 206,424 of 1,310,400 |

The two cost the same. What differs is what they draw: a reflow moves 13 % (125 %) to 16 % (200 %) of the pixels away from the design, because the components' own drawing holds about 36 lines of fixed pixel sizes (a caption row of 15 px, a 4 px centre dot, 3 px arrow heads, a 13 px tick box; `grep` of the float literals in `controls.cpp` and `displays.cpp`). Each would need the zoom. The crops show it: at 200 % the reflowed dial swells into its caption and the stepper's arrows stay small ([the comparison](https://claude.ai/artifact/DE7RawLgpwLyH3vn5xCm9q)).

### Table 2: Brutalis's whole editor (1362 × 856, 220 controls, the keyboard shown) drawn at a scale (ms; median of 21)

| Scale | Pixels | Software | Native |
|---|---|---|---|
| 100 % | 1.17 M | 15.1 | 14.1 |
| 125 % | 1.82 M | 16.2 | 16.0 |
| 150 % | 2.62 M | 15.5 | 14.8 |
| 175 % | 3.57 M | 16.8 | 18.5 |
| 200 % | 4.66 M | 19.3 | 16.6 |
| 250 % | 7.29 M | 19.8 | 21.8 |
| 300 % | 10.49 M | 22.3 | 24.3 |

Nine times the pixels cost half again as much: the editor's cost is in its shapes and text, not its fill. On a Retina display at 150 % (a density of 3) the whole editor draws in about 22–24 ms: one frame of a live drag at 40 frames a second, and rare otherwise (task 1's limited repaints). **The editor under a transform at 150 % and the editor drawn at a density of 1.5 differ in 0 of 2,623,212 pixels.**

### Table 3: meeting a new size, without drawing (µs; median of 101 or 201)

| What | Transform | Reflow |
|---|---|---|
| the toy frame, one resize | 0.1 | 0.3–0.4 |
| Brutalis's 220 controls moved and resized / one transform set | 0.04 | 2.8 |

Both are negligible headless. In a window a reflow's step also repaints every control it moves. Task 1 found that macOS re-sends every area not yet drawn at each `repaint()`, which made 220 repaints in one tick cost 7 ms (task 1, table 5). That wasn't measured here.

### Table 4: a horizontal rule at a scale, at 8 positions of the design (y = 10 to 17; ink on the panel)

| Scale | Rule at 100 % | Transform: rows | Soft-edged positions | Positions with no full row | That rule's darkest row, contrast | Snapped: rows | Snapped: width drawn |
|---|---|---|---|---|---|---|---|
| 100 % | 1.00 px | 1 | 0 of 8 | 0 of 8 | 1.00, 14.94:1 | 1 | 1.00 of 1.00 |
| 125 % | 1.00 px | 2 | 8 of 8 | 4 of 8 | 0.75, 6.88:1 | 1 | 1.00 of 1.25 |
| 150 % | 1.00 px | 2 | 8 of 8 | 0 of 8 | 1.00, 14.94:1 | 2 | 2.00 of 1.50 |
| 175 % | 1.00 px | 2–3 | 8 of 8 | 0 of 8 | 1.00, 14.94:1 | 2 | 2.00 of 1.75 |
| 200 % | 1.00 px | 2 | 0 of 8 | 0 of 8 | 1.00, 14.94:1 | 2 | 2.00 of 2.00 |
| 100 % | 1.25 px | 2 | 8 of 8 | 0 of 8 | 1.00, 14.94:1 | 1 | 1.00 of 1.25 |
| 125 % | 1.25 px | 2–3 | 8 of 8 | 2 of 8 | 0.82, 8.57:1 | 2 | 2.00 of 1.56 |
| 150 % | 1.25 px | 2–3 | 8 of 8 | 0 of 8 | 1.00, 14.94:1 | 2 | 2.00 of 1.88 |
| 200 % | 1.25 px | 3 | 8 of 8 | 0 of 8 | 1.00, 14.94:1 | 2 | 2.00 of 2.50 |

(250 % and 300 % in the report: no rule loses its full row.) What it shows:
- **Only 125 % costs a rule its full strength**, at half the positions for a 1 px rule, and even then it keeps 6.9:1 against the panel (3:1 is WCAG's floor for a control's boundary).
- **Drafting's 1.25 px rule is already soft at 100 %:** it always spreads over two rows. On a Retina display (density 2) it is 2.5 physical rows.
- **Snapping keeps every edge hard but changes the widths:** a 1 px rule is 2 px at 150 % and 175 %, and 1.25 px is 2 px from 125 % to 200 %, so lines thicken and thin in steps as the size changes.

### Table 5: the embedded type through a transform at a scale (IBM Plex; ink on the panel)

| Text | Scale | Ink width (px) | Against 100 % × the scale | Ink pixels at 90 % or more |
|---|---|---|---|---|
| caption (11.5 px) "Resonance" | 75 % | 30 | 1.000 | 0 % |
| | 100 % | 40 | 1.000 | 3 % |
| | 125 % | 50 | 1.000 | 11 % |
| | 150 % | 59 | 0.983 | 31 % |
| | 200 % | 79 | 0.988 | 34 % |
| value (11 px) "12.3 kHz" | 75 % | 30 | 1.000 | 0 % |
| | 100 % | 40 | 1.000 | 0 % |
| | 125 % | 50 | 1.000 | 2 % |
| | 150 % | 60 | 1.000 | 15 % |
| | 200 % | 79 | 0.988 | 22 % |

Text scales in proportion to within 1.7 %, so a caption that fits at 100 % fits at every scale. At 100 % and below the strokes are almost all anti-aliased (0–3 % of the ink solid); from 150 % a third is. At 75 % a caption is 8.6 px tall.

### Table 6: the largest scale at which the placeholder editor (1362 × 856 with the keyboard) fits, less 100 px of height for the host's and the system's bars

| Display (logical size) | Fits up to | Largest step |
|---|---|---|
| 1280 × 800 (13" laptop, default) | 82 % | 75 % |
| 1440 × 900 (13" laptop, more space) | 93 % | 75 % |
| 1512 × 982 (14" laptop) | 103 % | 100 % |
| 1920 × 1080 at 100 % | 114 % | 100 % |
| 1920 × 1080 at 125 % (1536 × 864) | 89 % | 75 % |
| 1920 × 1080 at 150 % (1280 × 720) | 72 % | 50 % |
| 2560 × 1440 at 100 % | 157 % | 150 % |
| 3840 × 2160 at 150 % (2560 × 1440) | 157 % | 150 % |
| 3840 × 2160 at 200 % (1920 × 1080) | 114 % | 100 % |

The placeholder is task 2's grid, not the synth's layout. Its size doesn't fit a 13" laptop at 100 %, nor a 1080p display at Windows's 150 %. That is task 4's to answer with the layout's size, and it decides the minimum.

### Table 7: through JUCE's VST3 and AU hosting (the probe host; the host's size / the editor's)

| Step | VST3, free | VST3, aspect | VST3, steps | VST3, steps re-announced | AU, any |
|---|---|---|---|---|---|
| opened | 560 × 260 / same | 560 × 260 / same | 560 × 260 / same | 560 × 260 / same | 560 × 260 / same |
| the host asks for 137 % (767 × 356) | same / same | same / same | 767 × 356 / **700 × 325** | 700 × 325 / same | 767 × 356 / **560 × 260** |
| the host asks for 1120 × 260 | same / same, bands | 560 × 260 / same | 560 × 260 / same | 560 × 260 / same | 1120 × 260 / **560 × 260** |
| the plugin asks for 150 % | 840 × 390 / same | 840 × 390 / same | 840 × 390 / same | 840 × 390 / same | 840 × 390 / same |

Transform and reflow behaved identically in every cell. What it shows:
- **VST3 resizes from the host**, and the wrapper's `checkSizeConstraint()` keeps a fixed aspect: the too-wide request came back at the design's ratio.
- **Steps under VST3 don't agree:** the host keeps 767 × 356 while the editor snaps to 700 × 325, and the wrapper paints the rest black. **Re-announced** fixes it: the editor, once the resize's stack unwinds, tells the wrapper its size again (its parent's `childBoundsChanged()`), and the wrapper sends `resizeView()` with the snapped size, which JUCE's host follows. Whether every host takes a `resizeView()` in the middle of its own drag wasn't measured.
- **AU never resizes from the host.** The host's component took the size, but the plugin's view didn't. In an AU the editor's own corner and its own `setSize()` (a size menu, a restored session) are the only ways in.
- **A size the plugin asks for is followed in both formats.**

### Table 8: the Standalone (the editor driving itself; the window's content / the editor, and the scale)

| Step | Free | Aspect | Steps |
|---|---|---|---|
| opened | 560 × 260 (100 %) | 560 × 260 (100 %) | 560 × 260 (100 %) |
| the plugin asks for 150 % | 840 × 390 (150 %) | 840 × 390 (150 %) | 840 × 390 (150 %) |
| the window dragged 57 × 23 larger | 897 × 413 (158.8 %) | 897 × 416 (160 %) | 840 × 390 (150 %) |
| its corner dragged 41 narrower, 90 taller | 856 × 503 (152.9 %, bands) | 1090 × 506 (194.6 %) | 980 × 455 (175 %) |

The window and the editor agreed after every step, under both scalings: the Standalone's constrainer forwards to the editor's, `checkBounds()` included.

### What wasn't measured

- **The demo** (UI14–UI19): the corner's aspect, the menu's sizes and limits, whether the drag's distance grows with the size, where the size is kept, whether a host's window resizes it.
- **Real hosts:** the probe host is JUCE's own hosting code. Logic, Live, REAPER, Cubase and Bitwig each handle `checkSizeConstraint()`, `resizeView()` during a drag and AU views in their own way. That is M1.12's manual smoke test, with a row per format for a resize from each side.
- **Windows and Linux:** a VST3 host's `setContentScaleFactor()` (Windows 125 %, 150 %), per-monitor DPI changes when a window moves between displays, and pluginval's "Editor DPI Awareness" test, which runs only in Version CI's Windows leg.
- **A live drag in a window:** the frames per second of a corner drag over the 220-control editor, and a reflow's repaints in a window (table 3).

## Recommendations

| # | Question | Recommendation | Why | Alternatives |
|---|---|---|---|---|
| 1 | **How the editor scales** *(a choice for the owner)* | **One fixed design under a transform.** The editor holds one child, the design, laid out once at 100 % by task 4. The editor sets `AffineTransform::scale(s)` on it, and nothing below the editor knows the zoom. | A zoom under a transform draws exactly what a display of that density draws (0 pixels differ, toy and Brutalis's editor), and the components are vectors, so every scale is sharp. A reflow costs the same (table 1) but needs the zoom in every one of about 36 fixed pixel sizes in libs/gui's drawing and in every layout constant of task 4; without that, 13–16 % of the pixels leave the design ([the comparison](https://claude.ai/artifact/DE7RawLgpwLyH3vn5xCm9q)). JUCE forbids the editor's own transform, so the child carries it. | **Laid out afresh**, with a scale threaded through `Theme` and every component: pixel-snapped edges (table 4), at the cost of every constant and a repaint per moved control. **A reflow showing more controls:** for documents, not panels the hand learns. |
| 2 | **What sizes a drag may give** *(a choice)* | **A fixed aspect at any scale in the limits** for a drag (the editor's corner, a VST3 host's edge, the Standalone's window), **and a size menu of steps** (75 %, 100 %, 125 %, 150 %, 175 %, 200 %) as Sylenth1's MENU → Size. | A fixed aspect never leaves bands and every host agrees with it (tables 7, 8). A drag that snaps to steps disagrees with a VST3 host unless re-announced, and re-announcing during a host's drag is untested in real hosts. Fractional scales cost a rule its full row only near 125 %, and it keeps 6.9:1 (table 4); text scales in proportion (table 5). | **Steps for every drag, re-announced** under VST3: only the menu's sizes ever show, with the risk above. **Free:** bands (half the window in the test). |
| 3 | **The limits** | **75 % to 200 %**, and task 4's layout sized to fit a 1280 × 800 laptop at 100 % with the keyboard shown (about 1280 × 700 at most). | 75 % keeps a caption 8.6 px tall (table 5). The placeholder needs 75 % on a 13" laptop and 50 % on 1080p at 150 % (table 6), which is too small to read; the layout, not the limit, should fix that. 200 % about fills a 1440p display with a 1280-wide layout. | 50 % to 300 %: unreadable at the bottom; at the top, larger than any display. Sylenth1 added "larger scales" in v3.073 (UI15 asks which). |
| 4 | **Where the size is kept** | **Both:** the session holds the instance's scale (a cell beside `ui.keyboard_hidden`, say `ui.scale`), so a project reopens as it was; the per-user file holds the default for a new instance, written by "Set as default" in the size menu. A new instance with no default opens at 100 %. | Sylenth1's "Set skin as default" saves the size as the default for new instances (the developer). How an instance looks in one project is that project's, as the keyboard's hidden state is (task 2). | Per user only: every project at one size, and a project opened on a smaller laptop too large. Per session only: no way to make every new instance 150 %. |
| 5 | **A drag's distance at a zoom** *(a choice; UI16 asks Sylenth1's)* | **The design's pixels:** 250 px of the design for a knob's range, so 500 screen pixels at 200 %, as the knob is twice as large. It falls out of the transform with no code. | A knob's drag stays in proportion to the knob, as with JUCE's own sliders under a transform (test). | The screen's pixels: `Interaction` divided by the zoom, the same hand movement at every size. |
| 6 | **High DPI** | **Nothing of our own.** macOS's backing scale, Windows's per-monitor DPI and a VST3 host's content scale reach JUCE's peer; the editor's logical size doesn't change, and every component draws vectors. No bitmaps and no cached images (task 2's decision). An image ever cached is drawn at `getApproximateScaleFactorForComponent()`. | The zoom and the density multiply (Theory); the test shows the transform composes with a density exactly. | Bitmap skins per density, as Sylenth1's: Phase 2's skins, if ever. |
| 7 | **The corner and the menu** | **JUCE's corner** (`setResizable(true, true)`), coloured by `ThemeLook`, on in every format. It is an AU's only drag. **The size menu** in the editor's menu (task 5), with "Set as default". The editor is resizable from its constructor, as the Standalone reads it once. | Tables 7 and 8. | A host's edges only: nothing for AU. |
| 8 | **The tests stage 2 keeps** | The prototype's cases against the editor as built: the constrainer's limits, aspect and the menu's steps; the design's bounds unchanged and its pixels the same as at a density, at each scale; a drag's value at 200 %; the session's scale round trip and the default; the editor resizable at construction; each case first against an inert stub. A probe-like check of the plugin's VST3 resize from the host (a host-side test in the offsets host's style) if the owner wants it in `tools/check.sh`. | The invariants, and the prototype's exact answers. | |
| 9 | **The demo** | UI14–UI19 (inventory §13). | Recommendations 2, 3 and 5 copy Sylenth1 where it is known and are working values where it isn't. | |

**Choices for the project owner:**
- 1, a transform or a fresh layout ([the comparison](https://claude.ai/artifact/DE7RawLgpwLyH3vn5xCm9q) shows both at 100 %, 125 %, 150 % and 200 %);
- 2, a fixed aspect with a menu of steps, steps for every drag, or free;
- 3, the limits;
- 5, a drag in the design's pixels or the screen's.

## The project owner's decision (2026-12-13)

The project owner chose every recommendation (Decisions log), the four choices included:
- **How the editor scales (1): one fixed design under a transform** on a child of the editor; nothing below the editor knows the zoom.
- **What sizes a drag may give (2): a fixed aspect** at any scale in the limits, **and a size menu of steps**, 75 %, 100 %, 125 %, 150 %, 175 % and 200 %.
- **The limits (3): 75 % to 200 %**, with task 4's layout sized to fit 1280 × 800 at 100 %.
- **A drag's distance at a zoom (5): the design's pixels.**
- Where the size is kept (4), high DPI (6), the corner and the menu (7), the tests (8) and the demo (9) as recommended.

## What stage 2 needs

- **`libs/gui`:** a scaled holder (the design as a child under `AffineTransform::scale`, fit to its parent); a constrainer with the limits, the fixed aspect and a list of steps for a menu; nothing in the components.
- **`plugin/`:** the editor resizable from its constructor with the corner and the constrainer; its layout (task 4) inside the holder; the scale as a session cell and the default in `SettingsStore`; the size menu's entries for task 5.
- **Tests,** each first against an inert stub: recommendation 8.

## As built

Stage 2 (2026-12-13) built the decision. The tests were written first. Each was then run against an inert stub: a `ScaleRange` that clamps nothing; `fitScale()`, `sizeAt()` and `scaleText()` that give 1, the design's size and nothing; a constrainer that only records the design; a `Zoom` that never transforms its design; a size menu with no items; JUCE's own corner; a settings store with no default that saves nothing; a processor whose scale is always 1; and an editor that is not resizable and always at 100 %. What failed:
- **the library's:** all 7 new cases.
- **the plugin's:** 6 of the 7 new editor cases. The one that passed, "the scale's names are in the tracked lists", checks the names `ui.scale` and `default_scale`, which are constants in the headers; a stub can't change them.

As in task 2, the stubs ran after the code was written, not before it: they were written first, but the run waited until the real code built.

Then 25 deliberate breaks were each built alone, and all 25 failed at least one test:
- **in the zoom** ([zoom.cpp](../../libs/gui/anoesis_gui/sizing/zoom.cpp)):
  - a scale that isn't a number kept;
  - the fit by the larger ratio;
  - no fixed aspect;
  - the upper limit at the lower end;
  - a chosen scale not met exactly;
  - the design not centred;
  - a fitted scale not kept in the range;
  - the design laid out at the zoom;
  - no step ticked;
  - no "Set as default";
  - every step's item choosing the first step.
- **in the theme:** the corner always in the accent.
- **in the settings and the processor:**
  - the default scale saved as 1;
  - the processor's scale not clamped;
  - a new instance not at the default;
  - the scale not saved with the session;
  - an older session at 100 %, not the default;
  - the session's scale not restored.
- **in the editor:**
  - the tick not following the session;
  - not resizable;
  - the constrainer not the zoom's;
  - a resize not telling the session;
  - the keyboard's toggle at 100 %;
  - "Set as default" saving nothing;
  - a chosen scale not fitted when the editor's size doesn't change.

**One break first went uncaught and closed a test gap: a chosen scale not fitted when the editor's size doesn't change.** Two scales can round to the same size (0.75 and 0.7501 both give the design's size at 75 %). Without the fit, `setSize()` changes nothing, so `resized()` never runs: the design stays at the old scale, and the session's scale and the editor's differ at every tick, so each tick sets the scale again. The test now loads 0.7501 behind an editor at 75 % and checks that the editor, its design's transform and the session all hold 0.7501 after one tick. Four breaks first failed to compile (each left a parameter unused, which `-Werror` refuses), and one missed its text in the source; they were rewritten in forms that build.

**What the build found.**
- **`Component::getScaleFactor()` is deprecated** in JUCE 9.0.5, which `-Werror` makes an error. The tests read the zoom from the design's transform (`getTransform().mat00`).
- **`setConstrainer()` goes before `setResizable()`.** `setConstrainer()` decides whether a host may resize the editor from the constrainer's limits, and in the constructor the design's size isn't known yet, so the limits are equal (0 × 0). Called after `setResizable(true, true)`, it would turn a host's resizing off. JUCE's corner follows either order.
- **A host may give a size off the aspect** (a VST3 host that ignores `checkSizeConstraint()`). The design is then fitted at the largest scale in the range that fits and centred on whole pixels, with the panel's colour around it. Each side is rounded at a fractional scale, so the band is never more than a pixel when the aspect is kept.

**What changed from the plan.**
- **The size menu has a button of its own for now,** "Size", above the keyboard's hide button in the placeholder layout. Task 5 moves its items into the editor's menu. The items come from `sizeMenu()` in `libs/gui`, so the move changes only where they are shown.
- **An older session without `ui.scale` opens at the user's default,** not at 100 %: the scale wasn't chosen for that project, so the user's choice for a new instance stands.
- **Every scale is kept in the range** on every way in: the menu, a drag, a session, a default file. A scale that isn't a number becomes 1, and one past an end becomes that end.
- **The per-user default is a name of its own, `default_scale`,** in the settings file. It has a tracked list, [editor_names.txt](../../tests/golden/parameters/editor_names.txt), as the session's names do, because it is permanent once released.
- **The tick follows the session's scale.** A session loaded behind an open editor resizes it at the next tick, as the keyboard's hidden state does.
- **Hiding the keyboard keeps the scale** and changes the design's height, so the constrainer's aspect and limits follow the new design.

**In `libs/gui`**, knowing nothing about Brutalis ([zoom.hpp](../../libs/gui/anoesis_gui/sizing/zoom.hpp)):
- `ScaleRange`: the minimum, maximum and steps (75–200 %, steps of 25 %), with `clamp()`.
- `fitScale()`, `sizeAt()` and `scaleText()` ("125 %").
- `ScaleConstrainer`: a `ComponentBoundsConstrainer` with the design's size at the range's ends as its limits and the design's aspect fixed.
- `Zoom`: one design, the editor's child, kept at its size at 100 % and drawn under `AffineTransform::scale`, centred. `choose()` gives the editor's size for a scale; `fit()` meets the chosen scale exactly when the area is its size, and otherwise the largest scale in the range that fits.
- `sizeMenu()`: an item per step, the current one ticked, then "Set as default".
- [theme_look.hpp](../../libs/gui/anoesis_gui/theme/theme_look.hpp): `ThemeLook::drawCornerResizer()`, JUCE's corner as three lines in the panel's edge colour, the accent while the mouse is over it or dragging it.

**In `plugin/`**:
- [plugin_editor.hpp](../../plugin/source/plugin_editor.hpp): the editor holds one child, `Design`, which paints and lays out what the editor did before; its `Zoom` and constrainer; resizable from the constructor, with JUCE's corner; `setScale()`, `scale()` and `sizeMenu()`; the "Size" button; the tick following the session's scale.
- [plugin_processor.hpp](../../plugin/source/plugin_processor.hpp) and [session_layout.hpp](../../plugin/source/session_layout.hpp): `setEditorScale()`, `editorScale()` and `saveScaleAsDefault()` on a 29th cell, saved in the session as `ui.scale` and added to the tracked names. A new instance opens at the user's default.
- [instance_settings.hpp](../../plugin/source/instance_settings.hpp): `defaultScale()` and `saveDefaultScale()`, under `default_scale` in the per-user file.

**The tests.**
- [tests/gui/zoom_test.cpp](../../tests/gui/zoom_test.cpp) (`[gui][zoom]`, 7 cases), on stage 1's toy design: the decided range, its clamp and arithmetic; the constrainer's limits and aspect, following the design; a chosen scale met exactly, any other size fitted in the range and centred; the zoom drawing what a display of that density draws, at 150 % and 200 %; a drag in the design's pixels; the size menu's items, tick and actions; the corner in the theme's colours, with none of JUCE's greys.
- [tests/plugin/editor_test.cpp](../../tests/plugin/editor_test.cpp) (`[plugin][editor][resize]`, 7 cases): the editor resizable from its constructor, with one corner, the aspect and the limits, and a corner drag to 150 %; the size menu, the session's round trip, a session loaded behind the editor followed at the next tick, a scale that rounds to the same size, and the clamp; "Set as default" and a new instance opening at it, an older session at the default, and a default that is missing, not a number or out of the range; hiding the keyboard; at 200 % the editor drawing what a display of twice the density draws, outside the corner; a knob's drag at 200 %; the names in the tracked lists.

## What this pushes on

- **Task 4 (the layout):** a design size that fits 1280 × 800 at 100 % with the keyboard (table 6). Lines at whole pixels of the design where they must look hard; Drafting's 1.25 px rule is soft at every scale but 200 % multiples (table 4). The keyboard's hide button changes the design's height, so it changes the aspect: the constrainer takes the shown design's size.
- **Task 5 (the menus):** the size menu (75–200 %) and "Set as default".
- **M1.12 (validation):** in each host, a resize from the host's edge, the corner and the menu, in VST3 and AU, and on Windows at 125 % and 150 %; pluginval's DPI test in Version CI's Windows leg. PLAN.md's line that pluginval resizes the editor is corrected: it opens it.
- **Phase 3 (optimization):** the frames per second of a live drag over the whole editor (table 2's 15–24 ms a draw).

## References

- LennarDigital, [What's new](https://lennardigital.com/sylenth1/whatsnew.php) (v3.000, v3.052, v3.055, v3.063, v3.072, v3.073), read 2026-12-13.
- KVR, LennarDigital forum: [Logic Pro x Sylenth1 resize window](https://www.kvraudio.com/forum/viewtopic.php?t=557500) (Lennard, 16 December 2020); [Sylenth1 v3.050 Beta, page 4](https://www.kvraudio.com/forum/viewtopic.php?t=518048&start=45) (Lennard, 28 February and 5 March 2019); [Sylenth1 V3.0 beta for Mac OSX, page 3](https://www.kvraudio.com/forum/viewtopic.php?t=445860&start=30) (users, September 2015). Renoise forum, [SynLen VST GUI is tiny on 4k screen](https://forum.renoise.com/t/windows-synlen-vst-gui-is-tiny-on-4k-screen/59437) (2020). Text read; no skin or image opened.
- JUCE 9.0.5: `juce_AudioProcessorEditor.h/.cpp` (`setResizable()`, `setResizeLimits()`, `setConstrainer()`, `editorResized()`'s assertion, `setScaleFactor()`); `juce_audio_plugin_client_VST3.cpp` (`canResize()`, `checkSizeConstraint()`, `onSize()`, `setContentScaleFactor()`, `ContentWrapperComponent`); `juce_PluginScaleFactorUtilities.h`; `juce_audio_plugin_client_AU_1.mm` (`EditorCompHolder`); `juce_StandaloneFilterWindow.h` (`DecoratorConstrainer`); `juce_ComponentBoundsConstrainer.cpp`, `juce_BorderedComponentBoundsConstrainer.cpp`; `juce_Component.cpp` (`getApproximateScaleFactorForComponent()`); `juce_NSViewComponentPeer_mac.mm` (`backingScaleFactor`); the hosting side, `juce_VST3PluginFormat.cpp` (`VST3PluginWindow`) and `juce_AudioUnitPluginFormat.mm` (`AudioUnitPluginWindowCocoa`).
- Tracktion, [pluginval](https://github.com/Tracktion/pluginval) v1.0.4: `Source/tests/BasicTests.cpp`, `Source/tests/EditorTests.cpp`, `Source/TestUtilities.h`.
- Steinberg, VST 3 SDK: `IPlugView` (`canResize`, `checkSizeConstraint`, `onSize`), `IPlugFrame::resizeView`, `IPlugViewContentScaleSupport`, as bundled with JUCE.
- [design.md](design.md): the components and theme this scales; [editor.md](editor.md): the refresh and the repaints a resize triggers.
