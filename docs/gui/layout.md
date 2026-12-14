# The synth's layout

M1.11 task 4: where every control of Brutalis's editor sits, what is always shown and what is behind a click, and how big the whole is. This page covers:

- **Theory:** what a synth's layout has to do; views and pages; how to measure a layout before anyone has used it.
- **The evidence:** what Sylenth1's manual says about how its interface is grouped (inventory §13, [The layout: what is known](../reference/sylenth1-features.md#the-layout-what-is-known), UI20–UI24), which also answers UI1: Sylenth1 has an on-screen keyboard. What the editor must hold, from the table and the session.
- **The prototype:** three original arrangements of the real components over the real processor, on task 3's frame.
- **What it measured**, **the recommendations** for the project owner, and what stage 2 needs.

**Status:** stage 1 done (2026-12-13): the evidence gathered, three candidates measured and rendered for the owner ([the comparison](https://claude.ai/artifact/7DFU68UaCwAEBDTPuPXKAW), private; the images are not in the repo). The project owner chose every recommendation on 2026-12-14 ([the decision](#the-project-owners-decision-2026-12-14)).

## Theory

### What a layout has to do

A synth's editor is a control surface that people learn by hand. A layout serves that in four ways:
- **Grouping follows the sound's path.** Oscillators feed the filter, the filter feeds the amplifier, the mix feeds the effects. A panel per stage, in that order, lets a reader follow the sound across the screen.
- **What moves together sits together.** A modulation slot's destination and its amount, an effect's switch and its knobs, a step's three values.
- **What is edited often is always shown.** Each click to reach a control costs attention as well as time, and a control on another page can't be seen while its effect is heard.
- **It must fit the screen.** Task 3 decided that the design is one fixed drawing under a zoom, sized to fit a 1280 × 800 laptop at 100 % with the keyboard. That leaves about 1280 × 700 once the host's and the system's bars are counted.

Those pull against each other. Showing more needs smaller controls or more of the screen, so a layout always trades size, density and clicks.

### Views and pages

When there is more than fits, a layout chooses what to hide, and how:
- **A view selector** shows one of several things that share a shape: Sylenth1's Part select shows part A or part B in the same panels. The hand learns one panel, which serves both parts.
- **Pages** (tabs) show one of several different things in the same area: an effect each, or "Voice" and "Modulation".
- **A deck** is a page area inside an otherwise fixed layout: most things stay put and one area changes.

Which view or page is shown is interface state. It is kept with the session (as `ui.part` and `ui.step_page` already are), never in the patch.

### Measuring a layout before it is used

A layout can be measured on the code before anyone has used it:
- **Reach:** every control placed exactly once, or a reason why not (PLAN.md's invariant). Each place is shown in a view: a part, a page and a step page.
- **Clicks from home:** for each control, the clicks needed to reach a view that shows it, starting from the editor as it opens (part A, the first page, the first step page).
- **Collisions:** no two things shown together overlap, in any view.
- **Size:** the design's size at 100 %, and the largest scale at which it fits common displays.
- **Text:** every caption and every value text a control can show, in the embedded font, against the room its place gives.

What can't be measured this way is how it feels to use. The rendered views are for the owner to judge that.

## The evidence

### Sylenth1

Gathered into the inventory (§13, [The layout: what is known](../reference/sylenth1-features.md#the-layout-what-is-known), questions UI20–UI24), from the manual's text only (no screenshot):

- **Four sections, each a colour** (p. 8): the **Part section** (two oscillators, a filter and an amp envelope; "only one of them is shown at a time", A red, B yellow); the **Main section** (Filter Control and the Mixer, "control the sound from both parts"); the **Modulation section** ("the blue panel at the bottom of the interface"); and the **LCD display**, which "contains the master effects". The **keyboard section** sits below them: "a keyboard, pitchbend and modulation wheel and portamento control".
- **The top bar** holds Part Select and Solo beside it (p. 9), Polyphony and the Voices indicator (p. 11), and Sync (p. 12).
- **The LCD** is "in the middle of the user interface". It holds the seven effects and the arpeggiator, "its own settings panel" each, chosen by "the name of the effect on the left side of the screen", with "the checkbox next to the effect's name" to turn it on and off (p. 20). Its top shows the sub-bank and program, the program arrows and the MENU button (pp. 11–12). A knob's value shows on the LCD when it is changed or clicked (p. 10).
- **The modulation section:** each source "can be linked to two different parameters, which can be chosen from a popup menu that appears when you click on one of the destination displays", with "the small rotary knobs next to the destination displays" as the amounts (p. 19).
- **The mixer:** Mix A, Mix B and Main Volume, with "on the right side of the Mixer panel … a VU meter" (p. 18).
- **Within panels:** the pitch controls "on the left part of the oscillator panel"; C and P "in the right upper corner of each oscillator" (pp. 14–15); the 12/24 dB switch "on the right side of the filter panel" (p. 16).
- **The keyboard section** (p. 29): "a 5-octave keyboard, a pitch bender, a modulation wheel and portamento controls"; the pitch bender is "the leftmost wheel", with the BendRange control; then the mod wheel, Mono Legato, and the Portamento knob with its Normal/Slide switch.

**This answers UI1, against its working hypothesis.** Task 1 wrote "the manual shows none". Sylenth1 has an on-screen five-octave keyboard with pitch and mod wheels, according to its own manual (pp. 8, 29). The project owner's decision (2026-12-12) stands: Brutalis has a hideable keyboard and wheels. Only the reason given in PLAN.md's scope ("Sylenth1 has none") was wrong.

**The clean room.** The manual says where things are, and gives no dimensions. The candidates below take Sylenth1's **groupings and behaviours**: Part select shows one part, the effects are pages with their switches always shown, a slot is a destination with its amount beside it, and there is a five-octave keyboard. Their **placement** is our own, in signal-flow order, and no graphic of Sylenth1 was looked at for this task.

### What the editor holds

From the table and the session ([layout_candidates.cpp](../../tests/plugin/layout_candidates.cpp), `editorItems()`), 251 items:
- **220 rows:** each oscillator 12 (Wave, Voices, Octave, Note, Fine, Volume, Pan, Detune, Stereo, Phase, Retrig, Invert), each filter 6, Filter Control 4, the amp envelopes 4 each, Mix A, Mix B and Main Volume, the mod envelopes 4 each, the LFOs 5 each, 16 amounts, Voice 5, Sync, the arpeggiator 8 and its 16 steps × 3, and the effects 49 (each with its on switch).
- **20 modulation menus:** a destination for each of the 16 slots, and a source for each of the four misc slots.
- **6 cells:** Solo, Part select, the step page, the AmpEnv link, the keyboard's hidden state and the scale.
- **2 readouts** (the meter and Voices) and **3 keys** (the keyboard and its two wheels).

**Elsewhere** (`elsewhere()`): the tuning, drift and the two oversampling factors go on task 5's settings page; the bank file, the program number and the factory bank go in task 5's browser; the engine's seed is never shown. A test checks that every name the session keeps is either an item of the editor or one of these, with its reason.

## The prototype

[tests/plugin/layout_candidates.hpp](../../tests/plugin/layout_candidates.hpp), on task 3's editor, unchanged:
- **`arrange()`** gives each candidate as data: every item's place (a rectangle at 100 %) and the view it needs (a part, a page, a step page, or any), the panels, the tabs, and the design's size. Every candidate is built from the same panel functions (an oscillator, a filter, a modulation panel, an effect's row), so they differ only in arrangement.
- **`CandidateView`** turns an arrangement into components over a `PluginProcessor`. Each row gets the control the editor gives its kind (task 2's `Knob`, `Toggle`, `Stepper` or `MenuButton`), with the layout's short caption. The modulation menus go through an adapter, `ModMenus` (`setDestination()`, `setMiscSource()`); Solo and the link through `CellSwitches` (`setSolo()`, `setAmpLink()`). Part select and the step page are a two-way `Segments` (`selectPart()`, `showStepPage()`). The pages are a `TabStrip`, and the display line is a `DisplayStrip` fed by each control's `onShowValue`. Everything the view does is a processor call that already exists.
- **Two compact candidate components** for the modulation slots, which task 2's controls are too tall for: **`MiniKnob`**, a 28 px dial with no caption or value text, and **`SlotMenu`**, a 94 × 26 box with no caption. The slot's popup is `destinationPopup()`: "-", then the 27 destinations in three columns headed Oscillators, Filters and Misc (M1.5 task 5's M1), built with JUCE's `addColumnBreak()` and `addSectionHeader()`.
- **Sizes for every candidate:** a knob 46 × 64 (a 32 px dial; task 2 drew 64 × 84 with a 52 px dial), a stepper 60 × 44, a menu 92 × 44 (72 for a choice of two), a switch 64 × 22, a 22 px panel title (Drafting's own), a 32 px header and a 64 px keyboard strip. The keyboard shows five octaves and a C (C1–C6, 61 keys), as the manual's does.

### The three candidates

- **A. Part view.** Part select shows one part: Osc 1, Osc 2, Filter and Amp Env in one band, then the Filter Control. Below it, the six modulation panels in two rows, with the mixer (Mix A, Mix B, Main, the meter and Voices) beside them. Below that, Voice (Polyphony, Bend, Glide, Mode, Legato) and a **deck** of eight tabs: the arpeggiator and the seven effects, each tab with its on box. The keyboard is at the bottom.
- **B. Both parts.** Both parts' bands at once, with the Filter Control and Voice beside them. Below them, a deck of nine tabs: Modulation (the six panels), the arpeggiator and the seven effects, with the mixer beside the deck. Part select only chooses what Solo plays.
- **C. Pages.** One header, four pages and the keyboard. The pages are **Voice** (both parts, Filter Control, Voice, the mixer), **Modulation**, **Effects** (all seven at once, each panel with its on box) and **Arpeggiator**. The meter and Voices are in the header.

All three share the header: the wordmark, Part select, Solo, Sync, the display line (the program on its left, task 5's browser; the last touched control's name and value on its right), and the Size and Keys buttons.

### Tests

In [layout_candidates_test.cpp](../../tests/plugin/layout_candidates_test.cpp) (`[plugin][layout-candidates]`, 6 cases):
- **What the editor holds:** 220 rows, 20 menus, 6 cells, 2 readouts, 3 keys. Every name the session keeps is on the editor or elsewhere with a reason.
- **Each candidate reaches everything once, without a collision, in 1280 × 700:** nothing missing, twice or unknown; no two things shown together overlap in any view; every place inside the design.
- **The clicks:** for example, A's Osc B1 Volume is 1 click, its Delay Feedback 1 and its Delay switch 0, and A needs at most 1 click to reach anything. B's step 9 is 2 clicks, and C's LFO 1 amount is 1. The header and the keyboard need 0 in every candidate.
- **A view's controls are processor calls:** a click on Part select's B selects part B and shows its oscillators; a 50 px drag on Cutoff A moves it by 0.2; a 25 px drag on a slot's dial moves its amount from 0.5 to 0.6; a slot set to Cutoff B sets the processor's destination and shows "Cutoff B"; a source set to Step Velocity; Solo and the link switched; the step page and the Delay tab each shown by a click; a click on Resonance A shows "Filter A Resonance" and its value on the display line without changing it.
- **The destination popup:** 28 items, headed Oscillators, Filters and Misc, in columns of 13 ("-" and 12), 6 and 9, the current one ticked.
- **Cutoff in Hz:** a knob's own term is 146.16 Hz at 5; the two knobs together give 4,677 Hz at their defaults and 23,760 Hz (0.495 × 48 kHz) at the top.

## What it measured

From the hidden report [layout_report.cpp](../../tests/plugin/layout_report.cpp) (`[layout-report]`), run in `relwithdebinfo` on an idle machine (Apple silicon, macOS). It also writes the views to a folder named by `ANOESIS_LAYOUT_OUT`, outside the repo.

### Table 1: each candidate's size at 100 % and what it shows at home

| Candidate | With the keyboard | Without | Pages | Items shown at home (of 251) | Rows shown at home (of 220) | Components shown | Home view drawn, software (ms; median of 21) |
|---|---|---|---|---|---|---|---|
| A. Part view | 1252 × 676 | 1252 × 606 | 8 | 151 | 120 | 165 | 3.5 |
| B. Both parts | 1252 × 698 | 1252 × 628 | 9 | 153 | 123 | 171 | 3.5 |
| C. Pages | 1088 × 578 | 1088 × 508 | 4 | 91 | 81 | 102 | 2.3 |

All three fit the 1280 × 700 budget. B fits with 2 px to spare. Task 3's placeholder grid was 1362 × 856 and drew in 15 ms. The candidates draw in 2–4 ms because they show fewer controls at once (102–171 against 220), each smaller.

### Table 2: the clicks from home to each item

| Candidate | What | 0 clicks | 1 | 2 | Mean | Most |
|---|---|---|---|---|---|---|
| A. Part view | every item | 151 | 100 | 0 | 0.40 | 1 |
| A. Part view | rows | 120 | 100 | 0 | 0.45 | 1 |
| A. Part view | menus | 20 | 0 | 0 | 0.00 | 0 |
| B. Both parts | every item | 153 | 74 | 24 | 0.49 | 2 |
| B. Both parts | rows | 123 | 73 | 24 | 0.55 | 2 |
| B. Both parts | menus | 20 | 0 | 0 | 0.00 | 0 |
| C. Pages | every item | 91 | 136 | 24 | 0.73 | 2 |
| C. Pages | rows | 81 | 115 | 24 | 0.74 | 2 |
| C. Pages | menus | 0 | 20 | 0 | 1.00 | 1 |

A is the only candidate that reaches everything in one click: part B through Part select, each effect and the arpeggiator through its tab, and the second step page through the page switch, because the arpeggiator is the deck's first page. In B and C the second step page is two clicks (the tab, then the page).

### Table 3: the rows of each group shown at home

| Group | Rows | A. Part view | B. Both parts | C. Pages |
|---|---|---|---|---|
| oscillators | 48 | 24 | 48 | 48 |
| filters | 16 | 10 | 16 | 16 |
| envelopes | 8 | 4 | 8 | 8 |
| mixer | 3 | 3 | 3 | 3 |
| modulation | 35 | 35 | 35 | 1 |
| voicing | 5 | 5 | 5 | 5 |
| arpeggiator | 56 | 32 | 1 | 0 |
| effects | 49 | 7 | 7 | 0 |

(Sync counts as modulation in the table, which is why C shows one.) This shows what each candidate gives up:
- **A** hides the other part.
- **B** hides the arpeggiator behind the modulation.
- **C** hides the modulation from the sounds it modulates: a slot's destination and amount are never on screen with the oscillators or filters they move.

### Table 4: captions and values against their places (IBM Plex, Drafting's sizes)

| Candidate | Controls | Captions squeezed | Captions cut | Values squeezed | Values cut |
|---|---|---|---|---|---|
| A. Part view | 242 | 0 | 0 | 5 | 0 |
| B. Both parts | 242 | 0 | 0 | 5 | 0 |
| C. Pages | 242 | 0 | 0 | 5 | 0 |

Every short caption fits its place. The five squeezed values are the four oscillators' Phase ("108.00 deg", 51 px in a 46 px knob) and the chorus's Rate at its bottom ("0.01000 Hz", 51 px). JUCE's fitted text draws each at 90 % width, above the 75 % floor task 2 set. No value is cut. The texts are the table's own, so they are the same in every candidate.

### Table 5: the largest scale at which each candidate fits a display (with the keyboard, less 100 px of height for the bars), and the size menu's largest step that fits

| Display | A. Part view | B. Both parts | C. Pages |
|---|---|---|---|
| 1280 × 800 (13" laptop) | 102 % (100 %) | 100 % (100 %) | 118 % (100 %) |
| 1440 × 900 | 115 % (100 %) | 115 % (100 %) | 132 % (125 %) |
| 1920 × 1080 at 125 % (1536 × 864) | 113 % (100 %) | 109 % (100 %) | 132 % (125 %) |
| 1920 × 1080 at 150 % (1280 × 720) | 92 % (75 %) | 89 % (75 %) | 107 % (100 %) |
| 1920 × 1080 at 100 % | 145 % (125 %) | 140 % (125 %) | 170 % (150 %) |
| 2560 × 1440 at 100 % | 198 % (175 %) | 192 % (175 %) | 232 % (200 %) |

The placeholder fitted the 13" laptop only at 75 % (task 3, table 6). Every candidate now fits it at 100 %. Only C fits a 1080p display at Windows's 150 % at 100 %; A and B need the 75 % step there, or a drag to about 90 %.

### Table 6: a cutoff knob's Hz as v3.040's option would show it

| Knob | Its own term (F27) | With the Filter Control at 5 | With the Filter Control at 0 |
|---|---|---|---|
| 0.0 | 4.6 Hz | 146.2 Hz | 4.6 Hz |
| 2.5 | 25.8 Hz | 826.8 Hz | 25.8 Hz |
| 5.0 | 146.2 Hz | 4.68 kHz | 146.2 Hz |
| 7.5 | 826.8 Hz | 23.76 kHz | 826.8 Hz |
| 10.0 | 4.68 kHz | 23.76 kHz | 4.68 kHz |

Under the cutoff law (`FilterControlLaw`: 4.5675 Hz × 2^S, S the sum of the two knobs in knob units), a knob's own term reads five octaves below the actual cutoff at the defaults. This is the "faulty" scale the developer describes (F27). Taking the two knobs together gives the actual static cutoff, but then the Filter Control's own knob has no single Hz, because it moves both filters. The widest of these texts is 46 px in the value font, exactly a knob's width.

### What wasn't measured

- **The demo** (UI20–UI24): where Sylenth1 keeps its LCD's page, where its Hz option lives, its keyboard's range and velocity, what Part select changes besides the view, and whether its knobs show their values.
- **Use:** how long a real edit takes in each candidate, and how readable a 32 px dial is on a 13" screen at 100 %. The owner judges these from [the comparison](https://claude.ai/artifact/7DFU68UaCwAEBDTPuPXKAW).
- **A window:** the candidates were drawn headless. Task 1's repaint findings apply unchanged, since the refresh doesn't depend on where controls sit.

## Recommendations

| # | Question | Recommendation | Why | Alternatives |
|---|---|---|---|---|
| 1 | **The arrangement** *(a choice for the owner)* | **A. Part view.** Part select shows one part; the Filter Control, the modulation, the mixer, Voice and the header are always shown; the arpeggiator and the seven effects are a deck of eight tabs, each tab with its effect's on box. | It is the only candidate that reaches everything in one click (table 2: mean 0.40, most 1). The modulation is always on screen with the part it modulates, and so are all 20 menus. Part select keeps the meaning the manual gives it ("only one of them is shown at a time"), and its cell is the one Solo already follows. Every effect's on box stays visible, as the manual's checkboxes beside the names do. It fits 1280 × 800 at 102 % (table 5). | **B:** both parts side by side, but the modulation shares a deck with the effects and the arpeggiator (2 clicks to steps 9–16), and it fits with 2 px to spare. **C:** the smallest (1088 × 578, fits 1080p at 150 %), but modulation is never on screen with what it moves, and every menu is a click away. |
| 2 | **Inside each panel** | As prototyped. **Oscillator:** Wave, Voices, Octave and Note, then Fine, Volume, Pan, Detune, Stereo and Phase; Retrig and Invert in the title. **Filter:** Input and Type; Cutoff, Reso, Drive and Slope. **Amp Env:** Link A/B (A's panel, shown with either part); Attack, Decay, Sustain and Release. **Filter Control:** Warm Drive; Cutoff, Reso and Keytrack. **Mixer:** Mix A, Mix B and Main in a column, then the meter and Voices. **Voice:** Polyphony and Bend; Glide and Mode; Legato in the title. **Mod Env, LFO:** the source's knobs (an LFO's Wave first, Free in the title), then two slots of a destination box and its dial. **Misc:** two sources, each a menu over its two slots. **Arpeggiator:** Mode and Velocity, Octave and Wrap, Time, Swing and Gate, the step page, and 8 step columns of Hold, Transpose and Velocity. **Effects:** one row each, in the table's order, with Sylenth1's knob set (AR19, DS, PH, CH, EQ, RV, DL, CP hand-offs). | Signal-flow order. Every caption fits (table 4). Polyphony sits with the other voicing controls, not in the header (the manual's top bar), so hiding the keyboard keeps every voicing control together. The hand-offs of M1.5–M1.7 and M1.9 are all placed: the slot as "-" and three headed columns, the source as "-" and 11, steps as two pages of 8 with a page switch, every effect's switch, the link by the amp envelopes. | Faders for the envelopes (a fader is 140 px tall, two knob rows, and won't fit). |
| 3 | **The controls' sizes** *(a choice)* | **Knobs at 46 × 64** (a 32 px dial). Two compact forms in `libs/gui` for the slots: **a dial alone** (`Knob` without caption or value text, 28 px) and **a menu box without a caption** (`MenuButton` using its whole height, 94 × 26). A compact control's value shows on the display line when it is touched. | With task 2's 64 × 84 knob, a part's band alone is 1,418 px wide and A is 1,648 px wide (worked from the panel functions), beyond the 1280 × 800 budget task 3 set. The manual's amounts are "small rotary knobs next to the destination displays". As options of the existing classes, the screen-reader handlers and the gestures stay the same. | Task 2's sizes, with the budget given up (a 13" laptop at 75 %, as the placeholder needed). |
| 4 | **The display line** | In the header: the program on its left (task 5's browser fills it) and, on its right, the last touched control's full name and value, read at the tick. A click shows it through `onShowValue`; a drag shows it too, which a compact dial needs, since it shows no value of its own. | The manual's p. 10: a value shows on the LCD when changed or clicked. The polling rule (task 1) covers it: the line reads the touched control's value at each tick. | Task 2's `LcdPanel` with pages, holding the effects as Sylenth1's LCD does: it puts a second page system in the editor beside the deck. |
| 5 | **The deck's page and Part select** | **The deck's page is an interface cell in the session, `ui.page`** (a new permanent name in `session_names.txt`), followed at the tick as `ui.step_page` is. Part select stays the one cell `ui.part`: in A it chooses both the part shown and the part Solo plays. | A project reopens as it was left, as for the step page, the keyboard and the scale. UI20 asks what Sylenth1 does. | Not kept: every instance opens on the arpeggiator page. |
| 6 | **The keyboard and the wheels** | **Five octaves and a C (C1–C6, 61 keys)** in a 64 px strip, the pitch wheel leftmost and the mod wheel beside it; hidden, the design is 70 px shorter (task 3 already follows the change of aspect). **Bend Range, Legato, Glide and Mode go in the Voice panel,** not the keyboard strip. | The manual's p. 29: "a 5-octave keyboard", the pitch bender "the leftmost wheel". Hiding the keyboard mustn't hide the controls Sylenth1 keeps beside it. | Ten octaves, as the placeholder showed: keys 18 px wide. |
| 7 | **Cutoff in Hz (v3.040)** *(a choice)* | **Kept, as a per-user setting, off by default** (task 5's settings page). With it on, each Cutoff knob shows **its own term in Hz**, 4.5675 × 2^knob: 146.2 Hz at 5, as F27's hypothesis reads Sylenth1's. | It is a feature of the target (§15). Its own term is a text law of one row, as the table's texts are, and it is the same for all three knobs. The static cutoff needs two rows and has no meaning on the Filter Control's own knob (table 6). | **The static cutoff** of the knob with the Filter Control: the actual cutoff before keytrack and modulation (4.68 kHz at the defaults), more useful, but not Sylenth1's. **Not kept.** |
| 8 | **The split for stage 2** | **In `libs/gui`:** the compact `Knob` and `MenuButton` forms; a menu's headed columns (the table gives a heading per entry, and a heading starts a column); a two-way selector (Part select, the step page) and a tab strip with on boxes, both with screen-reader handlers (a radio group, tabs). **In `plugin/`:** the layout in `Design`, the modulation-menu and cell adapters over the processor, `ui.page`, and the Hz setting if kept. | `libs/gui` stays free of Brutalis: each new piece takes a table or a list of names. | |
| 9 | **The tests stage 2 keeps** | The prototype's cases against the editor as built: every item placed once or elsewhere with its reason; no collision at any view; the size within 1280 × 700; the clicks; Part select, the step page and the tabs showing what they should; every control a processor call; the destination popup's three columns; the display line; and the existing editor tests (the sound to the bit, the screen reader over every control, the resize) on the new layout. Each case first against an inert stub. | The invariants, and the prototype's exact answers. | |
| 10 | **The demo** | UI20–UI24 (inventory §13). | Recommendations 5–7 copy Sylenth1 where the manual says and are working values where it doesn't. | |

**Choices for the project owner:**
- 1, the arrangement: A, B or C ([the comparison](https://claude.ai/artifact/7DFU68UaCwAEBDTPuPXKAW) shows each one's views);
- 3, the smaller knob and the two compact slot forms;
- 7, cutoff in Hz: each knob's own term, the static cutoff, or not kept.

## The project owner's decision (2026-12-14)

The project owner chose every recommendation (Decisions log), the three choices included:
- **The arrangement (1): A. Part view.** Part select shows one part; the Filter Control, the modulation, the mixer, Voice and the header are always shown; the arpeggiator and the seven effects are a deck of eight tabs, each tab with its effect's on box.
- **The controls' sizes (3): knobs at 46 × 64** (a 32 px dial), and **two compact forms** in `libs/gui` for the slots: a dial alone (28 px) and a menu box without a caption (94 × 26), their values on the display line.
- **Cutoff in Hz (7): kept, as a per-user setting, off by default**, each Cutoff knob showing its own term, 4.5675 Hz × 2^knob. Task 5 puts the switch on its settings page.
- Each panel (2), the display line (4), `ui.page` (5), the keyboard and the wheels (6), the split (8), the tests (9) and the demo (10) as recommended.

## What stage 2 needs

- **`libs/gui`:** `Knob`'s and `MenuButton`'s compact forms; headed columns in a menu; a two-way selector and a tab strip with their screen-reader handlers; each tested on the toy table.
- **`plugin/`:** `Design` laid out as decided, a control per row with its short caption, the modulation menus and the cells through adapters on the processor, `ui.page`, and the display line; the Hz setting if kept.
- **Tests,** each first against an inert stub: recommendation 9.

## What this pushes on

- **Task 5 (the browser, menus and settings):** the display line's left half for the program, the sub-bank buttons and the arrows; the ▼ menus of each panel (Copy, Paste, Init, Lock), the effects' and arpeggiator's included, from the panel titles; the Hz setting on the settings page, if kept; the Size button's menu moved into the editor's menu.
- **The inventory:** UI1 is answered by the manual. PLAN.md's scope line, "Sylenth1 has none in the inventory", is corrected.
- **M1.12:** a 32 px dial and 11 px values on a 13" laptop at 100 %, checked by hand in a host.

## References

- LennarDigital, Sylenth1 manual v2.5: pp. 8–12 (the overview, parts, knobs, programs, polyphony, sync, the MENU button), pp. 14–20 (the panels), p. 29 (the keyboard section); [What's new](https://lennardigital.com/sylenth1/whatsnew.php) (v3.040's cutoff in Hz). Text read; no figure described.
- JUCE 9.0.5: `juce_PopupMenu.h` (`addColumnBreak()`, `addSectionHeader()`, `MenuItemIterator`); `juce_MidiKeyboardComponent.h` (`setAvailableRange()`, `setKeyWidth()`, `setScrollButtonsVisible()`); `juce_GlyphArrangement.h` (`getStringWidth()`).
- [editor.md](editor.md), [design.md](design.md), [resizing.md](resizing.md): the refresh, the components and theme, and the frame this lays out; [modulation-hand-offs.md](../dsp/modulation-hand-offs.md), [arpeggiator-voices.md](../dsp/arpeggiator-voices.md), [filter-control.md](../dsp/filter-control.md): the hand-offs and the cutoff law.
