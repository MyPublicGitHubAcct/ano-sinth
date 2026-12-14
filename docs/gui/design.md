# The visual design, the look and the components

M1.11 task 2: what Brutalis looks like (D9), the components the editor is built from, how they answer the mouse, the wheel and the keyboard, the font, what a screen reader reads, where the theme lives, and whether the keyboard and wheels can be hidden. This page covers:

- **Theory:** a theme as data; drawing as vectors; a drag as a gesture; modifiers on three platforms; a wheel's notch; contrast (WCAG); accessibility in JUCE; fonts in a plugin.
- **The evidence:** what Sylenth1's sources say about its interaction and skins (inventory §13, UI5–UI13); other products' conventions, as design evidence only; what JUCE 9.0.5 does, read in `external/JUCE`.
- **The prototype:** three original directions as themes, the components drawn from a theme, the interaction as settings, the accessibility handlers, on a toy model; the text of Brutalis's 220 rows measured in each direction's type.
- **What it measured**, **the recommendations** for the project owner, and what this pushes on.

**Status:** stage 1 done (2026-12-13): the evidence gathered, the candidates measured, the three directions rendered for the owner ([the canvas](https://claude.ai/artifact/3P3o7vH5KCx5dC45BuutPD), private; the images are not in the repo). Decided (2026-12-13): **C. Drafting**, and every other recommendation ([the decision](#the-project-owners-decision-2026-12-13)). Stage 2 done (2026-12-13): built as decided ([as built](#as-built)).

## Theory

### A theme is data

A **theme** is every choice that makes a design look like itself, held as values: the colours by role (a panel's face, a caption, the value arc, the focus ring), the metrics (corner radius, rule width, text sizes), the shapes (which knob, which switch) and the typefaces. A component asks the theme for "the caption colour", never for `#a7acb2`. Two things follow. The design changes in one place, and a **skin** (Sylenth1's v3.000; ours a Phase 2 item) is a theme read from a file instead of from code. A theme also makes the design testable: its colours can be checked for contrast without drawing anything.

JUCE's own version of this is `LookAndFeel` (`LookAndFeel_V4`, with its `ColourScheme` of nine roles): a class whose virtual functions draw each standard widget (`drawRotarySlider()`, `drawPopupMenuItem()`, `drawToggleButton()`) and whose colour IDs a widget reads. A LookAndFeel draws JUCE's widgets; a theme is the values both a LookAndFeel and our own components read.

### Drawing as vectors

A component drawn with paths, arcs, rectangles and text (`juce::Graphics`) is resolution-independent: the same `paint()` serves 1×, 2× (Retina), and any fractional scale task 3 chooses, and costs what its shapes cost. A component drawn from bitmaps (a filmstrip of knob positions, as many plugins do) needs an image per scale and a frame per position, and copies pixels rather than drawing. Vectors cost more per paint and nothing in memory; task 1 measured the placeholder knob at 28 µs in software at 1×.

### A drag is a gesture

Every edit reaches the host as a **gesture**: `beginChangeGesture()`, any number of values, `endChangeGesture()` (task 1's `begin`, `set`, `end`). A host records automation between them ("touch"). So *when* a component opens the gesture matters:

- **On the press** (task 1's knob, and `juce::Slider` through `ScopedDragNotification`): a click with no movement sends an empty gesture, and a double-click sends two before the reset's own. A host in touch mode may write a point for each.
- **On the first move that changes the value:** a click sends nothing, which is what the manual asks of a click (show the value, change nothing), and a double-click sends only the reset.

### Modifiers on three platforms

JUCE names the platform's keys by role. `isCommandDown()` is Cmd on macOS and Ctrl elsewhere; `isPopupMenu()` is a right-click everywhere **and Ctrl-click on macOS** (`popupMenuClickModifier = rightButtonModifier | ctrlModifier` under `JUCE_MAC`). A design that says "Ctrl-click" therefore means two different things: on Windows a modified click, on macOS the context menu. Products ported to macOS commonly say "Cmd-click (macOS) or Ctrl-click (Windows)" for the same action.

### A wheel's notch

A mouse wheel sends **notches**; a trackpad sends **continuous deltas**. JUCE reports both as `MouseWheelDetails::deltaY`, with `isSmooth` set for the trackpad, but scales a notch differently per platform: Windows sends `0.5 × 120 / 256 = 0.234` (`juce_Windowing_windows.cpp`), macOS `10 / 256 = 0.039` for one line (`juce_NSViewComponentPeer_mac.mm`). A control that moves by `delta × k` moves six times as far per notch on Windows as on macOS.

### Contrast

WCAG 2.2's contrast ratio compares the **relative luminance** L of two colours (sRGB linearised, weighted 0.2126 R + 0.7152 G + 0.0722 B): (L₁ + 0.05) / (L₂ + 0.05), from 1:1 to 21:1. Level AA asks **4.5:1 for text** (1.4.3; 3:1 for large text) and **3:1 for what identifies a control or its state** (1.4.11: the value arc against its track, a pointer, a focus ring, a lit switch against an unlit one). A synth's small grey captions on dark panels are where designs usually fail.

### Accessibility in JUCE

A screen reader (VoiceOver, Narrator) reads a component through its `AccessibilityHandler`: a **role** (slider, toggle button, combo box), a **title**, a **value interface** (the value as a number and as text, a range and its interval, and a setter for both), **actions** (press, toggle, show menu), and a **state** (focusable, checkable, checked). JUCE's own widgets build theirs (`SliderAccessibilityHandler`); a custom component overrides `createAccessibilityHandler()`. Keyboard access is the other half: a component that wants focus (`setWantsKeyboardFocus`) and answers keys.

### Fonts in a plugin

A plugin can draw with **the system's font** (each platform's own, so the editor looks different on each, and a Linux machine or CI runner may have none installed) or **embed one** as binary data in the plugin and load it with `Typeface::createSystemTypefaceFor(data, size)`. An embedded font must be licensed for redistribution: the **SIL Open Font License 1.1** allows bundling with any software, requires its licence text to travel with it, and forbids only selling the font alone and using a Reserved Font Name for a modified version.

## The evidence

### Sylenth1

Gathered into the inventory (§13, [The interaction and the look: what is known](../reference/sylenth1-features.md#the-interaction-and-the-look-what-is-known), questions UI5–UI13):

- **The manual's p. 10:** a vertical drag; Shift-drag for fine; Alt for a rotary drag; double-click or Ctrl-click resets "to its center or default value"; a click shows the value on the LCD without changing it.
- **v3.040: "improved Shift-drag sensitivity".** The fine drag was changed once; how, nothing says.
- **v3.008: "MIDI learn by Ctrl-click"**, beside the manual's Ctrl-click reset: the two sources give Ctrl-click two jobs. Learn and Forget are in the right-click menu (manual pp. 10–11).
- **Skins (v3.000, v3.010 "fully customizable skinning options"):** third-party skins are installed into a skins folder in Sylenth1's data folder and chosen in the interface; their files "are not conventional JPEGs"; a skin carries a version (an error reads "This version of Sylenth1 requires skin version v3000"), so an older plugin can't load a newer skin. No skin format is published. Read from forum posts and sellers' pages; no skin file was opened.
- **Nothing says:** the pixels of a full drag, Shift's ratio, whether Alt's rotary drag follows the pointer's angle, what the mouse wheel does, what Ctrl-click does on macOS, keyboard focus or arrow keys, or anything about screen readers. These are questions for the demo (UI5–UI12).

### Other products (design evidence only)

- **Serum 2's manual:** "Reset Control" is the same as Cmd-click on macOS or Ctrl-click on Windows; Shift-drag fine-tunes after a drag.
- **Native Instruments' Massive manual:** Ctrl-click on a Mac wherever it says right-click; double-click resets.
- **Steinberg's HALion manual:** Shift for a fine drag and a fine wheel.
- The convention is consistent: double-click resets, Shift is fine, the context menu is a right-click (Ctrl-click on a Mac), and a reset by click is the platform's command key.

### JUCE 9.0.5

Read in `external/JUCE`:

- **`juce::Slider`** (`juce_Slider.cpp`): a full drag is 250 px by default (`pixelsForFullDragExtent`); Shift does nothing for a one-value drag (only a two-value slider reads it); a velocity mode swaps in under a modifier; a single click with `singleClickModifiers` (Alt by default, which is our rotary key) sets the double-click value; `isPopupMenu()` opens the slider's own menu; the gesture opens on the press. **The wheel** moves `0.15 × delta` of the range (an incdec stepper one interval), so a notch is 3.5 % on Windows and 0.6 % on macOS. The slider owns its value (a `juce::Value`) and reports changes, which task 1's polled model doesn't fit.
- **Modifiers** (`juce_ModifierKeys.h`): `commandModifier` is Cmd on macOS and Ctrl elsewhere; `popupMenuClickModifier` adds Ctrl on macOS.
- **Accessibility** (`juce_AccessibilityHandler.h`, `juce_AccessibilityValueInterface.h`): the role, title, value interface, actions and state above. **`Component::getAccessibilityHandler()` returns null for a component without a window** (`getWindowHandle() == nullptr`), so a headless test must build the handler through the component's own `createAccessibilityHandler()`.
- **Fonts** (`juce_Typeface.h`, `juce_FontOptions.h`): `Typeface::createSystemTypefaceFor(const void*, size_t)` loads a font from memory, and `FontOptions(typeface).withHeight(h)` uses it. JUCE ships no font of its own.
- **Popup menus** (`juce_PopupMenu.h`): `addSectionHeader()` and `addColumnBreak()` give headed columns; the LookAndFeel draws them (`drawPopupMenuSectionHeader()`, `drawPopupMenuItem()`). A popup is a window of its own, so headless tests reach its model, not its pixels.

## The prototype

**On a toy model** ([tests/gui/design_candidates.hpp](../../tests/gui/design_candidates.hpp)), knowing nothing about Brutalis:

- **`DesignRows`**, a `ControlTable` with two calls more: `name(i)` (the full name a screen reader reads) and `parse(i, text)` (a typed value). 22 toy controls: an oscillator, a filter, an envelope, with continuous, bipolar, exponential (Hz, ms) and listed rows.
- **`Theme`**: a `Palette` of 27 colours by role, `Metrics` (corner, rule, arc width, four text sizes, capitals, a segmented meter), a `KnobShape`, a `SwitchShape` and three `Typefaces` (caption, strong, mono). Three directions, each original:
  - **A. Concrete:** concrete greys, 2 px black rules, a square knob inside a square-capped gauge, one signal orange (`#b83a00`), a black-on-paper LCD, a segmented meter, monospaced capitals in Space Mono.
  - **B. Instrument:** graphite panels, a round cap on a lit amber arc (`#e8a93a`), lamp switches, a green-on-black LCD, a continuous meter, Barlow Semi Condensed with Share Tech Mono.
  - **C. Drafting:** paper panels, ink outlines, a needle with ticks at 0, ½ and 1, tick boxes, one blue (`#1f5bc4`), a red focus ring, a white LCD with a blue selection, IBM Plex Sans Condensed with IBM Plex Mono.

  None takes a colour, shape or layout from Sylenth1; no image of it was opened.
- **`Gesturer`**: the interaction apart from any drawing, every choice a setting (`Interaction`): the full drag (250 px), Shift's ratio (1/10) and whether Shift mid-drag continues from where the value is, Alt's rotary drag, when the gesture opens (on the press or on the first change), the reset click (none, Cmd/Ctrl as JUCE's command key, Ctrl, or Alt), a stepped control's drag (snapped or 16 px a step), the wheel (2 % or one step a notch; a trackpad's delta × ½), and the keys (an arrow 1 %, Shift 0.1 %, Page ×10, Home and End, Delete the default).
- **The components** (`ThemedKnob`, `ThemedFader`, `ThemedStepper`, `ThemedToggle`, `ThemedMenuButton`, `PopupSheet`, `ThemedLcd`, `ThemedMeter`, `ThemedKeyboard`, `ThemedWheel`, `ThemedPanel`), every one drawn as vectors from a theme. The controls are `LiveComponent`s on the table (task 1), with a focus ring, keys, and an accessibility handler over the table: a slider for a knob, fader or stepper (the interval its steps'), a toggle button (checkable, checked, its toggle action), a combo box for a menu (read only, its show-menu action). `PopupSheet` draws the menu's look (headed columns, a ticked entry); the real popup is JUCE's, drawn by the same theme.
- **`ComponentSheet`** (every component in its states: a knob at 0, 0.62, 1, focused and bipolar; faders; steppers; toggles off and on; a menu and its popup; the LCD; the meter; the wheels and the keyboard) and **`WholePanel`** (an oscillator, a filter, an amp envelope, the LCD with the delay's page, the meter, the wheels and five octaves), the same controls and values in every direction.
- **The fonts** are loaded at run time from a folder (`FontSet::load()`), for the report's images only; none is in the repo before the decision. Missing, the system's font is used, which is what the tests draw with.

**On Brutalis** ([tests/plugin/design_report.cpp](../../tests/plugin/design_report.cpp)): every row's name and every value text it shows (401 values each), measured in each direction's caption and value fonts against a 60-pixel fit.

### Tests

In [design_candidates_test.cpp](../../tests/gui/design_candidates_test.cpp) (`[gui][design-candidates]`, 10 cases):
- **Every direction's text and states meet WCAG 2.2 AA:** 14 pairs each (table 1), with the formula pinned (21:1, 1:1, #767676 on white 4.54:1).
- **A drag:** 100 px up from 0.25 is 0.65 at 250 px, through the knob, in one gesture of 10 sets; Shift 0.29; **Shift pressed mid-drag** continues from 0.45 to 0.466 when it re-anchors and jumps back to 0.274 when it doesn't; **Alt** follows the angle: 12 o'clock 0.5, 3 o'clock ⅚, 9 o'clock ⅙, below the sweep 0.
- **A click** sends nothing when the gesture opens on the first change, and an empty gesture when it opens on the press; either way it asks to show the value. A sideways move changes nothing and sends nothing.
- **A double-click** resets in one gesture (3 calls), or in three (7 calls) opened on the press.
- **The reset and menu clicks:** Cmd-click (Ctrl-click off macOS) resets in one gesture and doesn't drag; a right-click asks for the menu and sends nothing; **Ctrl-click as the reset is the menu click on macOS** (the test's two branches by platform).
- **A stepped control** sends only its steps, each once: 50 px is 3 of Octave's 9 at 16 px a step and 2 snapped; a switch needs 125 px snapped and 16 at 16 px a step.
- **A wheel's notch** is 2 % whatever its delta (Windows 0.234, macOS 0.039), one step on a stepped control, and a trackpad's delta × ½, each one gesture.
- **Keys:** arrows, Shift, Page, Delete, an unknown key unanswered; a stepped control one step; each one gesture.
- **A screen reader:** JUCE gives no handler without a window; a knob is a slider titled "Volume" reading "7.00", set to 0.3 and by "5" in one gesture each; a stepper reads "Saw", its interval 1/7, set by "Sine"; a toggle is checkable, toggled by its action; a menu button is a read-only combo box with its menu.
- **Every direction draws every component headless:** a knob at 0 and 1 differ, its focus ring shows, the sheet and panel draw, the panel's background is the theme's, and the panel holds its 22 controls.

## What it measured

From the hidden reports, run in `relwithdebinfo` on an idle machine (Apple silicon, macOS) with the candidate fonts: [design_report.cpp](../../tests/gui/design_report.cpp) (`[gui-design-report]`, which also writes the images to a folder outside the repo) and [tests/plugin/design_report.cpp](../../tests/plugin/design_report.cpp) (`[design-report]`).

### Table 1: contrast (WCAG 2.2; the minimum in brackets)

| Pair | A. Concrete | B. Instrument | C. Drafting |
|---|---|---|---|
| heading on panel (4.5) | 11.87 | 12.95 | 14.94 |
| caption on panel (4.5) | 10.48 | 6.99 | 7.23 |
| value on panel (4.5) | 11.87 | 12.95 | 14.94 |
| caption on background (4.5) | 5.77 | 8.15 | 5.88 |
| text on accent (4.5) | 5.76 | 9.02 | 6.27 |
| LCD text (4.5) | 16.71 | 13.09 | 16.58 |
| LCD dim text (4.5) | 6.63 | 5.95 | 6.28 |
| LCD selected text (4.5) | 16.71 | 10.77 | 6.27 |
| value arc on its track (3.0) | 4.83 | 5.06 | 3.76 |
| accent on panel (3.0) | 3.62 | 7.73 | 5.65 |
| pointer on knob (3.0) | 5.48 | 11.68 | 16.58 |
| focus ring on panel (3.0) | 3.95 | 8.21 | 4.17 |
| held white key (3.0) | 5.10 | 3.01 | 4.79 |
| held black key (3.0) | 3.17 | 4.87 | 3.46 |

Two first palettes failed and were changed before any image was made: Concrete's value gauge on its track (1.67:1; the track lightened) and a held key, which must stand apart from a white key and a black key at once, so its luminance must lie between about 0.16 and 0.24. Amber on white was 1.83:1. Instrument's panel edges (1.5:1) are decoration, not a control's boundary, and aren't a pair.

### Table 2: drawing one component into an image (µs; median of 201; software renderer)

| Component | Size | A 1× | A 2× | B 1× | B 2× | C 1× | C 2× |
|---|---|---|---|---|---|---|---|
| knob | 64 × 84 | 24.8 | 36.4 | 37.8 | 68.5 | 38.2 | 55.2 |
| fader | 44 × 140 | 12.3 | 30.6 | 16.8 | 26.8 | 12.8 | 21.7 |
| stepper | 86 × 44 | 8.2 | 12.6 | 11.9 | 19.4 | 12.0 | 17.2 |
| toggle | 76 × 26 | 7.4 | 11.7 | 5.8 | 9.2 | 8.0 | 12.3 |
| menu button | 120 × 44 | 15.0 | 23.1 | 17.5 | 29.6 | 16.5 | 27.3 |
| LCD (1 line) | 260 × 75 | 30.3 | 50.6 | 33.3 | 58.5 | 30.7 | 57.0 |
| meter | 34 × 150 | 3.2 | 4.3 | 10.8 | 31.0 | 11.1 | 31.0 |
| keyboard (5 octaves) | 631 × 70 | 70.5 | 154.9 | 72.2 | 155.1 | 72.5 | 155.5 |
| wheel | 28 × 90 | 7.8 | 12.2 | 8.0 | 13.9 | 7.6 | 12.7 |
| whole panel (22 controls and the rest) | 1000 × 490 | 836 | 1,460 | 1,147 | 1,849 | 945 | 1,740 |
| whole panel, native renderer | 1000 × 490 | 1,472 | 2,442 | 1,448 | 3,377 | 1,295 | 2,548 |

What it shows:
- **Every direction is cheap to draw.** Instrument's and Drafting's knobs are 38 µs at 1×, Concrete's 25, against the placeholder's 28 (task 1, table 2). A whole panel of 22 controls is 0.8–1.1 ms at 1× and 1.5–1.8 ms at 2× in software; the 220-control editor will be about ten times that, which task 1's limited repaints keep rare.
- **Gradients cost.** Instrument's knob cap and the gradient meters (B and C) cost two to seven times the flat ones at 2×; Concrete's segmented meter is the cheapest component.
- **Into an image, CoreGraphics is slower than the software renderer** for the whole panel at 2× (1.4 to 1.8 times), as task 1 found.

### Table 3: a 100 px drag from 0 on a continuous control, and the pixels for the range

| Full drag (px) | 100 px | Shift ratio | 100 px with Shift | Shift's full range (px) |
|---|---|---|---|---|
| 200 | 0.500 | 1/4 | 0.1250 | 800 |
| 200 | 0.500 | 1/10 | 0.0500 | 2000 |
| 250 | 0.400 | 1/4 | 0.1000 | 1000 |
| 250 | 0.400 | 1/10 | 0.0400 | 2500 |
| 300 | 0.333 | 1/4 | 0.0833 | 1200 |
| 300 | 0.333 | 1/10 | 0.0333 | 3000 |

A 1/10 fine drag moves 0.0004 of the range a pixel at 250 px: a Cutoff of 20 Hz–20 kHz moves about 0.3 % in frequency a pixel, finer than a semitone in 20.

### Table 4: the pixels a stepped control needs for its first step and its whole range

| Steps | Snapped from 250 px: first | whole | 16 px a step: first | whole |
|---|---|---|---|---|
| 2 | 125 | 125 | 16 | 16 |
| 4 | 42 | 209 | 16 | 48 |
| 8 | 18 | 233 | 16 | 112 |
| 9 | 16 | 235 | 16 | 128 |
| 15 | 9 | 242 | 16 | 224 |

Snapped, a switch needs half the full drag to move and a 15-step control moves every 9 px; at a fixed 16 px each step feels the same whatever the count, and a long list (Wave's 8, a 28-entry destination) takes proportionally longer.

### Table 5: the calls each action sends, by when the gesture opens

| Action | Opened on the press | Opened on the first change |
|---|---|---|
| a click | 2 | 0 |
| a double-click | 7 | 3 |
| a drag of 40 px in 8 moves | 10 | 10 |
| a sideways drag (no change) | 2 | 0 |
| a wheel's notch | 3 | 3 |
| an arrow key | 3 | 3 |

### Table 6: one wheel notch

| Platform | deltaY a notch | `juce::Slider` (0.15 × delta) | Candidate |
|---|---|---|---|
| Windows (WHEEL_DELTA 120) | 0.2344 | 3.52 % | 2.00 % |
| macOS, a wheel's line | 0.0391 | 0.59 % | 2.00 % |

### Table 7: Brutalis's 220 rows in each direction's type (a fit is 60 px of a 64 px control)

| Direction | Value texts over | Widest value text | Names over | Widest name |
|---|---|---|---|---|
| A. Concrete (10 px mono) | 0 | 41.3 px ("100.80 deg", Osc A1 Phase) | 94 | 99.2 px ("FILTER CONTROL RESONANCE") |
| B. Instrument (12 px) | 0 | 57.5 px (the same) | 95 | 96.5 px ("Filter Control Resonance") |
| C. Drafting (11 px) | 0 | 50.8 px (the same) | 86 | 90.2 px ("Filter Control Resonance") |

Every value text every row shows fits a 64-pixel control in all three. **The rows' names don't:** 86–95 of 220 are wider than the control, because a row's name is its full name ("Osc A1 Phase", "Filter Control Resonance") and a panel's caption is the short one ("Phase", "Resonance") with the panel saying the rest. The table has one name; the design needs both.

### What wasn't measured

- **The demo** (UI5–UI13): every number above that copies Sylenth1's feel (the 250 px, Shift's 1/10, Alt's angle, the wheel's step) is a working value until the owner observes the demo.
- **A screen reader in a window:** the handlers are read by the tests directly; VoiceOver over a real editor is M1.12's (with pluginval and a host).
- **Windows and Linux:** the fonts' rendering there, and the headless tests with the system's font on a Linux runner with no fonts installed (Version CI).
- **The editor's CPU in a window with the design** (task 1's table 5): the costs above are per paint; the 220-control layout is task 4's, measured there.

## Recommendations

| # | Question | Recommendation | Why | Alternatives |
|---|---|---|---|---|
| 1 | **D9, the direction** *(the owner's choice)* | **B. Instrument**, as rendered: graphite panels, a round cap on a lit amber arc, lamp switches, a green-on-black LCD, condensed type. | The widest contrast margins of the three for text (captions 6.99:1; every text pair 5.95:1 or more), the largest captions (12 px) for a dense editor, and the darkness a studio's long sessions favour; distinctly not Sylenth1's (its LCD and palette aren't reused). Its one tight pair (a held white key, 3.01:1) is a key colour, which task 4 can darken. | **A. Concrete:** the most distinctive and the name's own (brutalist), the cheapest to draw; its 10 px monospaced capitals are the hardest to read and the widest names. **C. Drafting:** a light theme, the clearest at small sizes on a bright screen; light editors are rare in studios. Any one with parts of another (Concrete's segmented meter in B, say): the theme makes each a value. |
| 2 | **The components** | **Our own components in `libs/gui`, each a `LiveComponent` on the `ControlTable`, drawn as vectors from the theme:** knob, fader, stepper (a selector is a stepper whose entries are words), toggle, menu button, LCD panel, meter, pitch and mod wheels. **JUCE's own** for what is a window or a widget: the popup menu (`PopupMenu` with section headers and column breaks) and the keyboard (`MidiKeyboardComponent`, its notes drawn by overriding `drawWhiteNote()` and `drawBlackNote()`), both coloured by a `LookAndFeel_V4` built from the theme. | `juce::Slider` owns its value and reports changes (task 1 polls), opens its gesture on the press, has no Shift fine drag, moves a wheel notch six times as far on Windows, and resets on Alt-click, our rotary key (JUCE read). Our controls cost 6–38 µs at 1× (table 2). | `juce::Slider` and its kin under a LookAndFeel: less code, every behaviour above to override. |
| 3 | **The interaction** *(the numbers wait on the demo)* | **A vertical drag of 250 px** for the range; **Shift 1/10**, continuing from where the value is when Shift is pressed or released mid-drag; **Alt a rotary drag** following the pointer's angle over the 270° sweep; **the gesture opened on the first move that changes the value**; **reset on double-click and on Cmd-click (macOS) or Ctrl-click (Windows, Linux)**, JUCE's command key; **the context menu on a right-click** (and Ctrl-click on macOS, as JUCE has it); **a click shows the value** on the LCD (task 4) and sends nothing; **a stepped control 16 px a step**; **a wheel's notch 2 % or one step**, a trackpad's delta × ½, each a gesture; **keys** on a focused control: arrows 1 % (Shift 0.1 %) or one step, Page ×10, Home and End, Delete the default; every value set inside its own gesture. | The manual's interactions (p. 10) with each gap filled by the common convention (other products). Opened on the change, a click and a double-click send no empty gestures (table 5), which settles task 1's hand-off. Re-anchoring Shift removes the jump (test) that v3.040's "improved Shift-drag sensitivity" may have fixed. Cmd-click keeps the manual's reset on macOS, where Ctrl-click is the menu (test). A notch moves the same on every platform (table 6). A step a fixed distance keeps switches and lists usable (table 4). | 200 or 300 px; Shift 1/4; the gesture on the press (JUCE's); Ctrl-click as the reset everywhere (the menu's on macOS); snapped steps. |
| 4 | **The font** | **Embedded, openly licensed: the direction's own** (for B, Barlow Semi Condensed and Share Tech Mono; A, Space Mono; C, IBM Plex Sans Condensed and IBM Plex Mono; all OFL 1.1), each as binary data in `plugin/` with its `OFL.txt` beside it and recorded in a `NOTICE` or the licence list, loaded once with `Typeface::createSystemTypefaceFor()`. | The same letters on every platform and in every headless render; a Linux runner has no font of its own. Three to four files of 43–137 KB. The OFL allows bundling with the MIT code and the AGPL or commercial binary; only the fonts' own names are reserved for modified versions, and these are used unmodified. | The system's font: no files, but a different editor on each platform, and Linux CI's text drawn by whatever is installed, or nothing. |
| 5 | **Accessibility** | **`ControlTable` gains `name(i)` (the row's full name) and `parse(i, text)`.** Every control's handler: a slider (knob, fader, stepper) with the table's text, its range 0–1 and its steps' interval, set in one gesture by value or typed text; a toggle button, checkable and checked, toggled by its action; a combo box for a menu, read only, with show-menu. Every control takes keyboard focus and draws a focus ring. The **caption** a panel shows is the layout's (task 4) and short; the full name is the handler's title. Tests build the handler through the component's own factory. | What a screen reader needs (tests). Table 7: the full names don't fit a panel, and the short ones don't say which part. JUCE gives no handler without a window. | A handler title of the short caption: "Resonance" four times on one page. |
| 6 | **The theme** | **`anoesis::gui::Theme` in `libs/gui`:** a palette by role, the metrics, the shapes and the typefaces, as the prototype's; every component reads it, none holds a colour. Brutalis's theme is one instance in `plugin/`, with its fonts. A `LookAndFeel_V4` built from a theme colours JUCE's popup menus, keyboard and other widgets. A test checks every theme's text and state pairs for WCAG AA (table 1). | The one place the plan asks for; a Phase 2 skin is a theme read from a file, and every skin gets the contrast test. | A LookAndFeel subclass holding the values: JUCE's widgets only, and the values tied to a class. |
| 7 | **The keyboard and the wheels as shown** | **Hideable by a button on the editor, saved as interface state with the session** (as Solo, Part select and the step page, M1.9 task 4), shown by default. | How the editor looks for one instance in one project; the Standalone keeps its own session. A per-user default can join the settings page (task 5) if wanted. | A per-user setting only: every project the same. |
| 8 | **Drawing and caching** | Every component drawn as vectors each paint; **no cached drawings** (task 1's decision stands). | A whole panel is 1.5–1.8 ms at 2× (table 2); task 1's limited repaints keep whole draws rare. | Cached drawings per panel: Phase 3, measured with the layout. |
| 9 | **The tests stage 2 keeps** | The prototype's cases against `libs/gui` as built (contrast of the chosen theme; the drag, Shift, Alt, the click, the double-click, the reset and menu clicks, stepped drags, the wheel and the keys, by their exact values and gestures; the handlers; every component drawn headless at 1× and 2×); on the plugin, every row reachable by a screen reader with its name and text, and the sound to the bit with the editor open; each run first against an inert stub. | The invariants, and the prototype's exact answers. | |
| 10 | **The demo** | UI5–UI13 (inventory §13). | The numbers in 3 are working values. | |

**Choices for the project owner:**
- 1, the direction: A. Concrete, B. Instrument or C. Drafting, or one with parts of another ([the canvas](https://claude.ai/artifact/3P3o7vH5KCx5dC45BuutPD) shows each as a whole panel and a sheet of every component);
- 3, the interaction's values where they differ from JUCE's or the manual's: the gesture on the first change, Cmd-click as the reset on macOS, 16 px a step, a notch of 2 %;
- 4, an embedded font or the system's;
- 7, the keyboard's hidden state per session or per user.

## The project owner's decision (2026-12-13)

The project owner chose (Decisions log):
- **The direction (1): C. Drafting**, over the recommended B: the light, paper-white panel (#f5f3ed), the blue accent (#1f5bc4), the vermilion focus ring, fine 1.25 px rules and a line-drawn knob, IBM Plex Sans Condensed for captions and headings and IBM Plex Mono for values and the LCD, as rendered. Its tightest pairs (the value arc on its track 3.76:1, a held black key 3.46:1, table 1) pass AA, and stage 2's contrast test keeps them there.
- **The interaction (3) as recommended:** a 250 px drag, Shift 1/10 re-anchored, Alt by angle, **the gesture opened on the first change**, reset on double-click and **Cmd-click on macOS** (Ctrl-click elsewhere), the menu on a right-click, **16 px a step**, **a wheel's notch 2 %** or one step, keys on focus. Working values until the demo answers UI5–UI13.
- **The font (4): embedded,** IBM Plex Sans Condensed and IBM Plex Mono (OFL 1.1, used unmodified, "Plex" a Reserved Font Name), their `OFL.txt` beside them.
- **The keyboard and the wheels (7): hideable, the hidden state saved with the session,** shown by default.
- The components (2), accessibility (5), the theme (6), drawing (8), the tests (9) and the demo (10) as recommended.

## What stage 2 needs

- **`libs/gui`:** `Theme` (and the LookAndFeel built from it); `name()` and `parse()` on `ControlTable`; the gesture logic (`Gesturer`'s rules as decided) shared by every control; the knob (replacing task 1's placeholder), fader, stepper, toggle, menu button, LCD panel, meter and wheels, each with its handler and focus; the contrast check as a function for tests.
- **`plugin/`:** Brutalis's theme and its fonts (binary data, licences); the adapter's `name()` from the parameter table and `parse()` from the parameter's `getValueForText()`; the keyboard drawn by the theme; the hide button and its session cell.
- **Tests,** each first against an inert stub: the cases in 9.

## As built

Stage 2 (2026-12-13) built the decision. The tests were written first. Each was then run against an inert stub: a theme whose colours are black and whose contrast is 1, a `ThemeLook` that sets nothing, a `Gesturer` that ignores every event, controls that draw, read and say nothing, displays that never change, an adapter with no names and no parsing, a processor that keeps no keyboard state and wheels that send 0, and a `valueForText()` that reads nothing. What failed:
- **the library's:** 27 cases: 21 of the 22 new ones and all 6 of task 1's refresh cases, now on the designed `Knob`. The one that passed, "the decided numbers", checks `Interaction`'s values, which live in the header; a stub can't change them.
- **the plugin's:** the 5 new editor cases and 3 changed ones (a host's change at the next tick, the linked envelope's drag, the wheels at the block's start).
- **the interop's:** the new case and the text-parsing case built on it.

The stubs ran after the code was written, not before it. They were written first, but the run waited until the real code built, so its counts are by case.

Then 35 deliberate breaks were each built alone, and all 35 failed at least one test:
- **in the interaction** ([interaction.cpp](../../libs/gui/anoesis_gui/controls/interaction.cpp)):
  - the gesture opened on the press;
  - no re-anchor when Shift changes mid-drag;
  - Shift not fine;
  - Cmd-click not a reset;
  - Ctrl-click on macOS not the menu;
  - a stepped drag by the continuous distance;
  - Alt not rotary;
  - a click not shown;
  - the wheel by the platform's delta;
  - a trackpad's carry kept after a step;
  - Shift-arrow not fine.
- **in the controls:**
  - a menu click not passed on;
  - unreadable text setting 0;
  - a menu not read-only;
  - a toggle not checkable;
  - no focus ring;
  - a toggle that only switches on;
  - a stepper's arrows reversed;
  - a menu's item one off;
  - a bipolar knob's arc drawn from the start.
- **in the theme and displays:**
  - the contrast check inverted;
  - luminance with green's weight for blue;
  - the popup's highlight not the accent;
  - a pitch wheel that doesn't spring back;
  - a meter always changed;
  - a stale cached image kept.
- **in `plugin/`:**
  - the bend's centre 8191;
  - the keyboard's state not saved;
  - the keyboard's state not loaded;
  - the editor not following the session;
  - the adapter's name the parameter ID;
  - a choice shown as a stepper;
  - the mono face the sans;
  - the hide button not hiding the wheels.
- **in `libs/interop`:** unreadable text read as the current value.

**One break first went uncaught and closed a test gap: a trackpad's carry kept after a step.** The test stopped at the step, so the carry left behind never mattered. It now sends one more half step and checks that nothing is sent. Three breaks first failed to compile (a variable left unused, an unused function), so they were rewritten in forms that build.

**What the build found.**
- **The module is one unity build.** Each folder's `.cpp` is included into `anoesis_gui.cpp`, so anonymous-namespace helpers with the same name in two files clash. `sweepStart` and `sweepEnd` moved to [sweep.hpp](../../libs/gui/anoesis_gui/controls/sweep.hpp) (`detail::`); the displays' `sameBits` became `sameLevel`.
- **A cached image rounds differently.** A grid of knobs drawn through `setBufferedToImage` differed from one drawn straight in 118 anti-aliased edge pixels, with the same values. The refresh test now compares a cached grid with a cached grid.
- **`Button::triggerClick()` posts a message,** so without a dispatch loop `onClick` never runs. The tests call `onClick()`; M1.12 clicks a real window.
- **A JUCE assertion in the smoke test.** "Processor provides an editor" deleted its editor without `editorBeingDeleted()` (task 1's pitfall). It now calls it, and the assertion no longer prints.

**What changed from the plan.**
- **The interaction's rules are code; only its numbers are settings.** `Interaction` holds the pixels, ratios and steps. `Gesturer` carries the decided rules (the gesture on the first change, Cmd-click, the menu click, Shift's re-anchor, Alt by angle), so a product can't configure away a decision.
- **A control reports a click and a menu click through hooks** (`onShowValue`, `onMenu`). It doesn't show the value itself: where it shows is the layout's (task 4), and what the menu holds is task 5's.
- **A stepper steps by its arrows:** a click on its upper half goes up a step, the lower half down. A toggle flips on a click, or on a 16 px drag like any stepped control.
- **The keyboard is drawn in `plugin/`.** `ThemedKeyboard` derives from JUCE's `MidiKeyboardComponent` and draws each key with `paintKey()` from `libs/gui`, so `libs/gui` needs no `juce_audio_utils`.
- **The wheels are our own** (`Wheel`), not `juce::Slider`s. `bendOf()` maps a position to the bend exactly: 0 to 0, ½ to 8192, 1 to 16383.
- **The editor's layout is still a placeholder:** 22 columns of 56×76 cells, a 130 px readout column and a 96 px keyboard strip (task 4 lays out the synth).
- **Three font files,** about 350 KB: Plex Sans Condensed Medium (captions) and SemiBold (headings), and Plex Mono Regular (values and the LCD). Plex Mono Medium wasn't needed.
- **`valueForText()` in `libs/interop`.** A row's parse that fails gives none. `getValueForText()`, the host's call, keeps the current value, so typed nonsense changes nothing.

**In `libs/gui`**, knowing nothing about Brutalis ([anoesis_gui.hpp](../../libs/gui/anoesis_gui/anoesis_gui.hpp)):
- [theme.hpp](../../libs/gui/anoesis_gui/theme/theme.hpp): `Palette` (26 colours), `Metrics`, `KnobShape` (slab, cap, line), `SwitchShape` (block, LED, box), `Typefaces` (caption, strong, mono); `Theme`, with its fonts at its sizes (the system's when a typeface is missing); `luminance()`, `contrast()`, the 14 `contrastPairs()` and `contrastFailures()`.
- [theme_look.hpp](../../libs/gui/anoesis_gui/theme/theme_look.hpp): `ThemeLook`, the `LookAndFeel_V4` for what JUCE draws (the popup menu with its section headers, buttons, labels, text editors, scroll bars).
- [control_table.hpp](../../libs/gui/anoesis_gui/controls/control_table.hpp): `ControlTable` gains `name(i)`, the row's full name, and `parse(i, text)`, none when the text can't be read.
- [interaction.hpp](../../libs/gui/anoesis_gui/controls/interaction.hpp): `Interaction`, the numbers (250 px, 1/10, 16 px a step, 2 % a notch, 0.5 for a trackpad, keys 1 % and 0.1 %); `Gesturer`, the rules as decided, for any control on a `ControlTable` row.
- [control.hpp](../../libs/gui/anoesis_gui/controls/control.hpp): `Control`, a `LiveComponent` with a `Gesturer`, a caption (the row's name unless set; the title stays the full name), the focus ring, and its accessibility handler: the row's name, its text as the value, the range in steps, read-only for a menu, checkable for a toggle, and the toggle, press and show-menu actions.
- [controls.hpp](../../libs/gui/anoesis_gui/controls/controls.hpp): `Knob` (64×84; a continuous row whose default is ½ draws its arc from the centre), `Fader` (44×140), `Stepper` (86×44), `Toggle` (76×26) and `MenuButton` (120×44; its `menu()` with the current item ticked, `choose()` in one gesture, JUCE's popup through `ThemeLook`).
- [displays.hpp](../../libs/gui/anoesis_gui/displays/displays.hpp): `LcdPanel` (a page of a title, name-value lines, a selected line and a footer; repainted only when the page differs), `Meter` (two levels and their overs), `Wheel` (a 68 px drag over its face, a centred one springing back, readable as a percentage), `Panel` (a titled frame and its content area), and `paintKey()`.
- [headless.hpp](../../libs/gui/anoesis_gui/testing/headless.hpp) gains `click()` (with modifiers) and `wheel()`.

**In `libs/interop`** ([parameter.hpp](../../libs/interop/anoesis_interop/parameters/parameter.hpp)): `Parameter::valueForText()`, as above.

**In `plugin/`**:
- [plugin/fonts/](../../plugin/fonts/): the three font files, unmodified from Google Fonts' repository, their `OFL.txt`, and a README with their source and SHA-256s; compiled in with `juce_add_binary_data` as `brutalis_fonts`.
- [brutalis_theme.hpp](../../plugin/source/brutalis_theme.hpp): `brutalisTheme()`, Drafting's palette and metrics, the line knob, the box switch and the embedded faces.
- [plugin_editor.hpp](../../plugin/source/plugin_editor.hpp): the adapter's `name()` (the parameter table's) and `parse()` (`valueForText()`); a control for each row by its kind (a knob, a toggle, a stepper, a menu button); `ReadoutDisplay` with a `Meter`; `ThemedKeyboard`; the two `Wheel`s with `bendOf()` and `modOf()`; the "Hide keys" button. It sets `ThemeLook` on itself and follows the processor's keyboard state at each tick.
- [plugin_processor.hpp](../../plugin/source/plugin_processor.hpp) and [session_layout.hpp](../../plugin/source/session_layout.hpp): `showKeyboard()` and `keyboardShown()` on a 28th cell, saved in the session as `ui.keyboard_hidden` (absent means shown), and added to the tracked names.

**The tests.**
- [tests/gui/theme_test.cpp](../../tests/gui/theme_test.cpp) (`[gui]`, 4 cases): WCAG's ratio for known pairs; the failures are exactly the pairs below their minimum; a theme's fonts at its sizes, or the system's; `ThemeLook`'s menu and button colours and fonts.
- [tests/gui/interaction_test.cpp](../../tests/gui/interaction_test.cpp) (`[gui]`, 8 cases), on a toy table of its own ([toy_table.hpp](../../tests/gui/toy_table.hpp)): the decided numbers; a drag's values (250 px for the range, Shift re-anchored, Alt by angle); a click sends nothing and asks to show; the reset by double-click or Cmd-click, one gesture each; the menu click (right, and Ctrl on macOS); 16 px a step; the wheel's notch on both platforms' deltas and a trackpad's carry; keys on a focused control.
- [tests/gui/controls_test.cpp](../../tests/gui/controls_test.cpp) (`[gui]`, 10 cases): each control's mouse, its value as last read, the stepper's arrows, the toggle, the menu's entries, the screen reader's view of each kind, the focus ring, every control drawn in every shape at 1× and 2×, the bipolar arc, and the displays.
- [tests/gui/refresh_test.cpp](../../tests/gui/refresh_test.cpp): task 1's 6 cases on the designed `Knob`, with the decided numbers (0.02 a move; three steps; a double-click's 3 calls).
- [tests/plugin/editor_test.cpp](../../tests/plugin/editor_test.cpp) (`[plugin][editor]`, 17 cases): task 1's 12, now with a control of the right kind per row, plus Brutalis's theme (Drafting, AA, the embedded faces), the adapter's names and parsing, the screen reader over every control, the hide button and the session's round trip, and `bendOf()` and `modOf()`.
- [tests/interop/parameter_binding_test.cpp](../../tests/interop/parameter_binding_test.cpp): text a row can't read is none, and the host's call keeps the value.

## What this pushes on

- **Task 3 (resizing):** the components are vectors, so every scale draws from the same code; text sizes (10–14 px) at 75 % or below are where a fractional scale will hurt. The editor's size is set in `PluginEditor::layOut()`, which the keyboard's button already calls with a new height.
- **Task 4 (the layout):** a short caption per control on its panel (table 7; `Control::setCaption()`); a click's value shown on the LCD (`onShowValue`, `LcdPanel::show()`); the keyboard's hide button placed; the held-key colour checked against the chosen keys; the meter and LCD near each other (task 1's bounding box); `Panel`s in place of the placeholder grid; which continuous rows are faders.
- **Task 5 (the menus):** the context menu on a right-click (Ctrl-click on macOS) holds Learn, Forget, Lock and Unlock (M1.9's), through `Control::onMenu`, which is called on the press; v3.008's "MIDI learn by Ctrl-click" is not copied as a click, since Cmd/Ctrl-click resets.
- **M1.12 (validation):** VoiceOver over the editor in a host (the tests read the handlers directly, since JUCE gives none without a window); a real click on the keyboard's button (`triggerClick()` is asynchronous); the editor's CPU with the design in a window.
- **Phase 2 (skins):** a skin is a `Theme` from a file; every skin passes the contrast test before it loads, and carries a format version (Sylenth1's skins do).
- **Version CI:** the headless tests on Linux with the embedded font, so no system font is needed.

## References

- LennarDigital, Sylenth1 manual v2.5, p. 10–11; [What's new](https://lennardigital.com/sylenth1/whatsnew.php) (v3.000, v3.008, v3.010, v3.040), read 2026-12-13.
- KVR, LennarDigital forum: [Can't open sylenth after update because of skin](https://kvraudio.com/forum/viewtopic.php?p=7369018), [Sylenth1 3.02 skins](https://www.kvraudio.com/forum/viewtopic.php?p=6647240); a skin seller's [install notes](https://isotonikstudios.com/product/sylenthon-skin-for-sylenth1-by-killihu) (text read; no skin opened).
- Xfer Records, [Serum 2: Using knobs and sliders](https://xferrecords.com/web-manual/serum-2/using-knobs-and-sliders); Native Instruments, [Massive: interaction with the user interface](https://www.native-instruments.com/ni-tech-manuals/massive-manual/en/interaction-with-the-user-interface.html); Steinberg, [HALion: knobs and sliders](https://steinberg.help/halion/v7/en/halion/topics/common_editing_methods/encoders_and_sliders_r.html). Design evidence only.
- W3C, [WCAG 2.2](https://www.w3.org/TR/WCAG22/): 1.4.3 Contrast (Minimum), 1.4.11 Non-text Contrast, the relative luminance and contrast ratio definitions.
- SIL, [Open Font License 1.1](https://openfontlicense.org/); Google Fonts' copies of Space Mono, Barlow Semi Condensed, Share Tech Mono, IBM Plex Sans Condensed and IBM Plex Mono (their `OFL.txt` read; Plex and Share carry Reserved Font Names).
- JUCE 9.0.5: `juce_Slider.cpp` (the drag, the wheel, `singleClickModifiers`, `SliderAccessibilityHandler`); `juce_ModifierKeys.h`; `juce_NSViewComponentPeer_mac.mm` and `juce_Windowing_windows.cpp` (the wheel's delta); `juce_Component.cpp` (`getAccessibilityHandler()`); `juce_AccessibilityHandler.h`, `juce_AccessibilityValueInterface.h`, `juce_AccessibilityState.h`, `juce_AccessibilityActions.h`; `juce_Typeface.h`, `juce_FontOptions.h`; `juce_PopupMenu.h`.
- [editor.md](editor.md): the control model, the refresh and the harness this builds on.
