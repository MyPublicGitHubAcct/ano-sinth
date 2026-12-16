# The browser, the menus and the settings page

M1.11 task 5: how Brutalis's editor shows and changes the program, the bank and the presets, what every right-click and ▼ menu holds, and where the settings that aren't in a preset are set. This page covers:

- **Theory:** two ways to browse a bank; menus as data; reports a user can act on; where a setting belongs; files and choosers off the audio thread.
- **The evidence:** what Sylenth1's manual (pp. 10–13) and changelog say about the program line, the menus, drag-and-drop and the options (inventory §13, [The browser, menus and settings: what is known](../reference/sylenth1-features.md#the-browser-menus-and-settings-what-is-known), UI25–UI31). What the processor already offers the editor, and what it lacks.
- **The prototype:** two browsers, two settings forms and three lock marks over the real processor, on task 4's editor.
- **What it measured**, **the recommendations** for the project owner, and what stage 2 needs.

**Status:** stage 1 done (2026-12-14): the evidence gathered, the candidates measured and rendered for the owner ([the comparison](https://claude.ai/artifact/2vsRvHrUp2xHPFAaHJLueH), private; the images are not in the repo). The project owner chose B, the page, for the browser and every other recommendation on 2026-12-14 ([the decision](#the-project-owners-decision-2026-12-14)). Stage 2 built it the same day, so task 5 is done ([as built](#as-built)), and with it M1.11.

## Theory

### Two ways to browse a bank

A bank of 512 presets can be browsed in two ways:
- **By number.** The program is a slot, and the editor shows "137: Name". Arrows step through the slots, and a popup lists a sub-bank's 128 by number. This is how hardware and VST2-era synths work, Sylenth1 among them (p. 11). It is fast when you know where a sound is, and costs no room: one line.
- **By what a preset is.** A page or panel lists presets with their category and author, often with search and filters. This is how most current synths work. It is better for finding an unknown sound, but it needs room, so it either covers the panels or takes a column from them.

Brutalis's presets carry a name, category and author ([preset-format.md](../interop/preset-format.md)), so either works. The question is what the editor is for most of the time. In a part view (task 4's decision) the panels are the instrument, and a page over them hides what is being edited.

### Menus as data

A menu is a list of entries: text, an action, enabled or not, ticked or not, a submenu. Building that list as data, apart from the `juce::PopupMenu` that shows it, lets a test read every entry's exact text and choose an entry the way a click would, without a window or a modal loop. The prototype's `Menu` is a vector of `Entry` (text, the right-hand text, enabled, ticked, separator, heading, an action, a submenu). `choose(menu, {"Copy To", "Osc B2"})` runs the entry at that path, and `popup()` turns the data into a `PopupMenu` only when one is shown. The tests exercise the same entries a user would see.

### Reports a user can act on

A load can partly fail: a damaged slot, a preset from a newer version, a file that isn't a preset, slots past 512. A good report says what happened, to what, and what it means, in the user's terms: "slot 73 was damaged and is Init", not "decode error 3". It must not interrupt: a modal dialog stops the music and the user's hands. So the prototype shows reports in the header's display line, marked as a warning when something was lost, until the next action replaces them.

### Where a setting belongs

Every setting has a scope, and the place it is set should show that scope:
- **The instance** (kept with the project): the tuning, drift and the two oversampling factors (decided in M1.9 task 4). "Save as Default" makes the current values the ones a new instance starts with.
- **The user** (every instance, every project): the MIDI switches, the learned CCs, the content folder, the default bank and the cutoff in Hz (M1.9 task 5, M1.10 tasks 2 and 3, task 4).
- **The preset:** everything else. It has no settings page.

A settings page can group by scope. A menu can only head the groups.

### Files and choosers off the audio thread

Reading and writing files can block for an unbounded time, so the audio thread never does it (the real-time rules). The processor's file calls (`loadBank`, `saveBank`, `loadPresetFiles`) run on the message thread and hand the result to the audio thread through the existing load path. A file chooser must also not block the message thread: JUCE's `FileChooser::launchAsync()` shows it and calls back later, where a modal `browseForFileToOpen()` would run a nested event loop inside the host's. JUCE 9.0.5 defaults `JUCE_MODAL_LOOPS_PERMITTED` to 0 (`juce_PlatformDefs.h`), so the modal calls aren't even compiled in this project.

## The evidence

### Sylenth1

Gathered into the inventory (§13, [The browser, menus and settings: what is known](../reference/sylenth1-features.md#the-browser-menus-and-settings-what-is-known), questions UI25–UI31), from the manual's text and the changelog only:

- **The program line** (p. 11): "The currently selected sub-bank and program are shown on top of Sylenth's LCD display." Programs change "by using the Program Select arrows on the LCD display", or "by clicking on the program name … a popup menu containing 128 program numbers. You can switch sub-banks by clicking their number to the left of the program name."
- **MENU** (p. 12): "You can load, save and edit presets and soundbanks using the MENU button on the LCD display." A Preset menu with Save As.. and Load.. (several files at once), and a Bank menu with Load.. and Save As... Then (p. 13) Copy, Paste, Insert, Delete, Clear, Randomize and Reset.
- **Rename** (p. 12): "clicking the small dot on the left side of the preset name. To cancel editing, press the Esc key or click anywhere outside the edit box. To apply the changes press Enter."
- **A knob's menu** (pp. 10–11): "clicking them with the right mousebutton. A menu will pop up where you can Learn or Forget a MIDI controller … The knob will instantly be linked to the controller." v3.031 adds a "lock function in right-mousebutton menu", and v3.053 "locking options for all parameters and parts".
- **The Bank menu** (changelog): v3.024 "alphanumeric sorting", v3.031 "displays loaded soundbank in Bank menu (ticked)", v3.032 "menu option to set custom soundbank folder", v3.077 "Bank > Set as Default".
- **Drag-and-drop** (changelog): v3.028 and v3.029 "File drag and drop for fxb and fxp files", then more preset formats (v3.072, v3.073).
- **The options:** `Settings.xml` holds the oversampling factors, tuning, drift, the MIDI switches and `displayCutoffInHz`. MENU has "Open Data Folder". The developer planned "a settings page to the graphical interface" in 2019 (§17, [The state outside presets](../reference/sylenth1-features.md#the-state-outside-presets-what-is-known)). Nothing says which options MENU sets itself (UI30).
- **What nothing says:** MENU's full structure; whether the popup shows anything besides the number and the name; an edited mark (PA7); how a lock or an armed learn looks (LK2, UI28); where load errors show; where a file may be dropped; whether a learn that takes a knob's default CC says so.

**The clean room.** The prototype takes the manual's **behaviours**: "137: Name", the dot that renames, the popup of 128 with the sub-bank numbers beside it, MENU with Preset and Bank, Learn and Forget on a right-click, Esc and Enter. Every look, every entry's wording past the manual's, every report and the settings page are our own. No screenshot of Sylenth1 was opened for this task.

### What the processor offers, and what it lacks

Every action in the prototype is a processor call that already exists and is tested, except where marked. The prototype emulates the missing ones in `Browser` so it can be measured; stage 2 adds each to the processor, test first:
- **Saving one preset to a file** (`savePresetFile()`): the processor loads preset files but has no call to write one. The prototype encodes `patch()` with the slot's meta and writes it atomically.
- **Export and import of presets** (decided in M1.10 task 2): export writes each non-init slot as `NNN Name.brutalis`; import loads a folder's files in natural order, as a drop does.
- **The factory bank on its own** (`loadFactoryBank()`): `bankFiles()` doesn't list it (M1.10 task 5). The prototype shows Factory ticked when the bank is the factory's, but can't load it back.
- **A slot's name, category and author without copying the bank:** `bank()` copies 512 presets (47 µs, table 1b) to read 128 names. `programName()` × 128 takes 1 µs, but there is no category or author call.
- **A load's whole report:** `FilesLoad` keeps each refused file's `PresetLoad` but not which file it was. `BankReport` doesn't say whether any slot was saved by a newer Brutalis or had settings skipped.
- **A learn's displaced target:** when an armed learn completes on the audio thread with a CC that was another control's (its default, or learned), the other control loses it (one to one, MC3). The prototype snapshots the map when it arms and compares after. The map should say so itself.

### JUCE 9.0.5

- **`PopupMenu`'s columns** (`juce_PopupMenu.cpp`, `insertColumnBreaks()`): JUCE adds columns, up to 7, until the menu fits the screen's height. It stops early once the menu is wider than half the screen, so a popup of 128 with categories stays at two columns on a 1280-wide display and scrolls (table 2). `Options::withMinimumNumColumns()` starts the count higher. The parent area is the display's user area divided by the menu's scale (the editor's zoom), less 24 px. An item is 1.3 × the font's height (ThemeLook's 13 px popup font: 17 px). A right-hand text is measured as text + 3 spaces + shortcut.
- **`Label`'s edit box:** `setEditable(false, false, lossOfFocusDiscardsChanges)`. JUCE's default, false, *applies* the text when focus leaves. The manual wants a click elsewhere to cancel, so the box passes true (tested both ways).
- **`TextEditor` posts Enter and Esc** to its listeners as asynchronous command messages. A headless test therefore calls the `Label`'s protected `textEditorReturnKeyPressed()` and `textEditorEscapeKeyPressed()` through a subclass. Showing the editor without a window trips a `grabKeyboardFocus()` assertion (juce_Component.cpp:3079). It prints, but doesn't fail.
- **`Button::triggerClick()` posts** too. The tests call `onClick()` directly, as the click would.
- **`FileChooser::launchAsync()`** keeps the chooser alive in the caller until its callback runs. The prototype's `ChooserAsker` holds it in a member.
- **`FileDragAndDropTarget`** gives `isInterestedInFileDrag()` and `filesDropped()` on the message thread. The prototype's `Browser::wants()` and `drop()` are what they would call.

## The prototype

[tests/plugin/browser_candidates.hpp](../../tests/plugin/browser_candidates.hpp), on task 4's editor, unchanged:
- **`Browser`** reads the line at each tick (`read()`: the slot, "137: Name", the edited mark, the sub-bank, the bank's name) and builds the menus as data: `programs(subBank)` (the popup of 128, the current one ticked, categories at the right), `presetMenu()` and `bankMenu()`. Its actions are processor calls: `select`, `next`, `previous` (wrapping 512 to 1, BK3), `rename`. It also has `drop()`, and the notices (`notice()`).
- **`Asker`** is the seam for files: `openFiles`, `saveFile` and `chooseFolder`, each answering through a callback. `ChooserAsker` uses `FileChooser::launchAsync()`, and `ScriptedAsker` answers tests at once. Nothing in the prototype waits on a chooser.
- **`ControlMenus`** builds each right-click and ▼ menu. A control (`row`): its name as a heading, Lock or Unlock (or "Locked with Filter A" when a group holds it), MIDI Learn (Cancel Learn while armed; disabled with "(CCs are off)"), and Forget CC n. A modulation menu (`cell`): Lock alone. A panel (`panel`): Copy, Paste and Init for the effects and the arpeggiator, Copy To ▸ the twins for an oscillator, filter, envelope or LFO, then Lock Panel. Part select (`part`): Lock Part A and B, Copy to Part A and B. MENU ▸ Locks: the two parts, Unlock All, Save Locks as Default. Learnable non-controls (`learnable`): the program name, the sub-bank buttons and the arrows (M1.10 task 3). `poll()` reports a finished learn that took another control's CC.
- **`mainMenu()`:** Preset ▸, Bank ▸, Locks ▸, Size ▸, Show Keyboard, then Settings… (a page) or Settings ▸ (menus). Size and Show Keyboard move here from the header's buttons (task 4's hand-off).
- **Notices** (`presetNotice`, `filesNotice`, `bankNotice`, `savedNotice`): text from the processor's reports, a warning when something was lost.
- **`RenameBox`**, a `Label` over the name: the dot opens it, Enter applies, and Esc or a click elsewhere cancels.
- **Marks:** `paintLockMark()` (padlock, tint or bar) and `paintLearnRing()` (a dashed ring in the warning colour).
- **`popupSize()`** works out a popup's layout as JUCE 9.0.5 would, and **`drawMenu()`** draws it with ThemeLook, for the owner's images.

### The candidates

**The browser:**
- **A. The line.** In the header, from Sync to the right edge: the arrows, the rename dot, "137: Name" with "edited" at its right, the four sub-bank buttons (the current one lit), the display line (the touched control's name and value, or a notice), and MENU. A click on the name opens the popup of 128. A click on a sub-bank button opens that sub-bank's popup and loads nothing until an entry is chosen (BK2's hypothesis). A right-click on the name, a sub-bank button or an arrow offers MIDI Learn.
- **B. The page.** The same line with Browse in place of the sub-bank buttons. Browse covers the panels with a page: four sub-bank tabs, the 128 in four columns of 32 (number, name, category, author; the current one lit), and eleven buttons (Load..., Save As..., Copy, Paste, Insert, Delete, Rename..., Init, Randomize, Reset, Close). A click on a row selects it.

**The settings:**
- **A. A page,** from MENU ▸ Settings…, over the panels, in four columns:
  - **This instance:** Tuning (400–480 Hz) and Drift (0–10 cents) as knobs, Real Time and Render as steppers (1x, 2x, 4x, 8x, 16x; a factor applies at the drag's end, so the engine rebuilds once), and Save as Default.
  - **MIDI (every instance):** Respond to CCs, Pick Up Knobs, Program Changes, Bank Select (CC 0), and Reset Learned CCs.
  - **Files (every instance):** the folder, Choose Folder..., Default Folder; the default bank, Set Current Bank, Factory.
  - **Display (every instance):** Cutoff in Hz.

  Done closes the page.
- **B. Menus.** MENU ▸ Settings ▸ is headed This Instance (Master Tuning ▸ nine fixed values from 415 to 446 Hz; Oscillator Drift ▸ Off to 10 cents; the two factors ▸ 1x–16x; Save as Default) and Every Instance (MIDI ▸ the four switches and the reset; Files ▸ the folder and the default bank; Cutoff in Hz).

**The lock mark:** a **padlock** beside the caption, a **tint** over the control with an outline, or a **bar** at its left. An armed learn shows a **dashed ring** in every candidate.

### Tests

In [browser_candidates_test.cpp](../../tests/plugin/browser_candidates_test.cpp) (`[plugin][browser-candidates]`, 15 cases), over a real `PluginProcessor` with a temporary settings store and content folder:
- **The line:** slot 136 reads "137: …", sub-bank 2, bank "Factory"; an edit marks it, and Reset clears the mark at the next block.
- **The popup of 128:** sub-bank 2 lists 129–256, the current ticked, the factory presets' categories at the right; choosing "385: …" in sub-bank 4 selects 385.
- **The preset menu's exact entries,** each a processor call: Copy in slot 2 and Paste in 10 give the same patch; Reset is enabled only when edited; Init names the slot "Init"; Rename... opens the box; Save As... and Load... round-trip a patch through a file, reported as "Saved Saved.brutalis" and "Loaded Saved.brutalis into 21", with the chooser asked for `*.brutalis`.
- **The bank menu:** a new instance shows "(no banks in the folder)" and Factory ticked. Three banks list in natural order ("bank 1", "Bank 2", "Bank 10") with the loaded one ticked. Choosing one loads it, and Set as Default writes the store.
- **Export and import:** the factory's named slots and a renamed slot 5 as `005 Five.brutalis`; imported into 301 onward.
- **The reports' text:** slot lists ("73, 90 and 101", "2, 3, 4 and 2 more"), a missing bank, a damaged slot, a preset refused, a newer preset with skipped settings, a set of files with refusals and slots past 512.
- **Drops:** `.brutalis` and `.brutalisbank` wanted (any case), others not. Three presets dropped load into 11–13 in natural order. A bank dropped with a preset loads the bank and says the preset was not loaded.
- **The rename box:** Esc and a click elsewhere keep the name, and Enter applies it. JUCE's default box applies on a click elsewhere.
- **A control's menu:** Lock and Unlock; a panel's lock shows as "Locked with Filter A"; a part's lock as "Locked with Part A"; a modulation menu's Lock; Unlock All; Save Locks as Default writes "part.b".
- **MIDI learn:** armed from the menu (Cancel Learn shown); CC 74 completes it on the audio thread; `poll()` reports "CC 74 now moves Filter A Cutoff; Filter Control Cutoff no longer follows it (its default CC)" once, as a warning; a cancelled learn says nothing; Forget; the program name's own menu; Learn disabled with CCs off.
- **Every panel's menu:** 33 panels, each with Lock Panel. The delay's and the arpeggiator's Copy, Paste and Init; an oscillator's Copy To Osc A2, B1 and B2; an LFO's Copy To its twin. Copy To moves the values, and the delay's Init and Paste round-trip.
- **The settings page:** each text ("440.0 Hz", "1.50 cents", "2x", "4x"); a tuning drag; a real-time drag through three steps rebuilds the engine once; the switches are the store's; Save as Default and Choose Folder... work.
- **The settings as menus and MENU in each form:** the exact entries; 432 Hz and Program Changes chosen through the submenus; Size ▸ 150 % and Show Keyboard.
- **The line driven by clicks:** the arrows wrap from 1 to 512; the name opens 385's sub-bank; a sub-bank button opens its own; a right-click on the name offers Learn; MENU opens MENU.
- **The page driven by clicks:** a tab and a row select 297; every cell inside the page, none under the buttons; Init names it.

## What it measured

From the hidden report [browser_report.cpp](../../tests/plugin/browser_report.cpp) (`[browser-report]`), run in `relwithdebinfo` on an idle machine (Apple silicon, macOS). It writes the images to a folder named by `ANOESIS_BROWSER_OUT`, outside the repo. The bank in the images has sample names from two word lists, and slot 2 holds a 64-character name.

### Table 1: what the line and the marks cost each tick (µs, median of 201)

| Read | Unedited, no locks | Edited, two locks |
|---|---|---|
| `currentProgram()` and `programName()` | 0.04 | 0.04 |
| `edited()` | 0.92 | 0.83 |
| `bankFile()` and `factoryBankVersion()` | 0.04 | 0.04 |
| `Browser::read()`: the whole line | 1.04 | 0.96 |
| `locks()`: a copy, for the lock marks | 0.17 | 0.17 |
| the 252 controls' locks from that copy | 0.62 | 0.62 |
| the armed learn (one atomic) | 0.04 | 0.04 |

The line and every mark cost under 2 µs a tick, at 30 ticks a second.

### Table 1b: what a click builds (µs, median of 51)

| Built | µs |
|---|---|
| `bank()`: a copy of the 512 presets | 47 |
| the popup of 128 as data (one `bank()` inside) | 72 |
| `programName()` × 128 instead | 1 |
| the popup of 128 as JUCE's `PopupMenu` | 77 |
| MENU with its submenus | 95 |
| a control's right-click menu | 1 |

Every menu is built in under 0.1 ms, so building at the click is fine. Most of the popup's cost is the copy of the bank, which a per-slot meta call would remove.

### Table 2: the popups as JUCE 9.0.5 lays them out

The size is on the screen, in logical pixels, at the editor's zoom.

| Menu | Display | 100 % | 150 % | 200 % |
|---|---|---|---|---|
| the popup of 128 (names and categories) | 1280 × 800 (13" laptop), menu bar 25 | 2 col, 700 × 751, scrolls | 1 col, 723 × 738, scrolls | 1 col, 964 × 726, scrolls |
| | 1440 × 900 | 3 col, 912 × 735 | 1 col, scrolls | 1 col, scrolls |
| | 1920 × 1080 at 150 % (1280 × 720) | 2 col, 700 × 664, scrolls | 1 col, scrolls | 1 col, scrolls |
| | 1920 × 1080 at 100 % | 3 col, 912 × 735 | 2 col, 1050 × 996, scrolls | 1 col, scrolls |
| the same, four columns asked | 1280 × 800 | **4 col, 1112 × 548** | 3 col, 1368 × 738, scrolls | 3 col, 1824 × 726, scrolls |
| | 1440 × 900 | **4 col, 1112 × 548** | 3 col, scrolls | 3 col, scrolls |
| | 1920 × 1080 at 150 % | **4 col, 1112 × 548** | 3 col, scrolls | 3 col, scrolls |
| | 1920 × 1080 at 100 % | **4 col, 1112 × 548** | 4 col, 1668 × 822 | 3 col, scrolls |
| names alone, four columns asked | 1280 × 800 | 4 col, 962 × 548 | 3 col, 1197 × 738, scrolls | 3 col, scrolls |
| MENU (9 entries) | any | 116 × 136 | 174 × 204 | 232 × 272 |
| MENU ▸ Settings (B, 11 entries) | any | 170 × 200 | 255 × 300 | 340 × 400 |

With JUCE's own choice of columns, the popup of 128 scrolls on a 13" laptop even at 100 %. Asked for four columns, it fits every display at 100 % (32 rows, 548 px). From 150 % it scrolls on every display but 1080p at 100 %, because the popup grows with the editor's zoom. Dropping the categories doesn't change that.

### Table 3: text against its room (the LCD font, 13 px)

| Text | Width (px) | Room (px) | Fits |
|---|---|---|---|
| "512: Copper Arp Sequence", edited | 144 | 246 | yes |
| a 32-character name, edited | 222 | 246 | yes |
| a 64-character name (the limit), edited | 402 | 246 | no: 36 characters fit beside "512: " and the mark |

| Notice | Width (px) | Room (px) | Fits |
|---|---|---|---|
| Loaded bank Leads and Basses 2026; slots 73, 90, 101 and 1 more were damaged and are Init | 546 | 360 | no |
| Bank not loaded: Leads and Basses 2026 (not found) | 312 | 360 | yes |
| Loaded Glass Pluck.brutalis into 137; saved by a newer Brutalis; 3 settings skipped | 510 | 360 | no |
| Loaded 3 presets into 509–512; 1 refused (not a Brutalis preset); 2 past slot 512 not loaded | 564 | 360 | no |
| CC 74 now moves Filter A Cutoff; Filter Control Cutoff no longer follows it (its default CC) | 564 | 360 | no |

None of the four long ones fits even squeezed to 80 %.

### Table 4: clicks from the editor as it opens

MENU counts as one click. A drag or a typed name is not counted.

| Action | A. The line | B. The page |
|---|---|---|
| Next or previous program | 1 | 1 |
| A program of the current sub-bank | 2 (the name, the entry) | 2 (Browse, the row) |
| A program of another sub-bank | 2 (its button, the entry) | 3 (Browse, the tab, the row) |
| Rename | 1 (the dot) | 1 (the dot) |
| A preset action (Save As..., Load..., Copy, Paste, Init, Randomize, Reset) | 3 (MENU, Preset, the entry) | 2 (Browse, the button) |
| A bank action, or a bank of the folder | 3 | 3 |
| Lock a control | 2 (right-click, Lock) | 2 |
| MIDI Learn a control | 2 and a controller | 2 and a controller |
| Unlock All | 3 | 3 |

| Setting | Settings A. A page | Settings B. Menus |
|---|---|---|
| Master tuning to 432 Hz | 2 and a drag (MENU, Settings…) | 4 |
| Real-time oversampling to 4x | 2 and a drag | 4 |
| Respond to CCs off | 3 | 4 |
| Cutoff in Hz | 3 | 3 |
| The content folder | 3 and the chooser | 4 and the chooser |

Entries reachable from MENU: 28 with the page, 63 with the menus.

### Table 5: the file actions on the message thread (ms, median of 5)

| Action | ms |
|---|---|
| Bank: Save As (512 presets, through a temporary file) | 90.3 |
| Bank: Load, the file read and decoded (just written) | 131.5 |
| Bank: Load, the same file again (the process's `BankCache`) | 0.0 |
| Preset: Save As | 0.6 |
| Preset: Load, one file | 0.3 |
| Preset: Load, 16 files | 3.9 |
| Export Presets (the bank's non-init slots) | 81.3 |
| Settings: a new real-time factor (the engine rebuilt), median of 6 | 1.5 (1.1 to 5.6) |

None of these is on the audio thread. A bank's save, first load and export hold the message thread for 80–130 ms, a visible stall in the editor and in a host's own UI if it shares the thread. Presets and settings are quick.

### Table 6: the lock marks and the learn ring (Drafting)

| Mark | Colour on | Contrast (3:1 for a graphic) | Pixels changed on a 46 × 64 knob at 100 % | at 75 % |
|---|---|---|---|---|
| padlock | 1B1F23 on F5F3ED | 14.94 | 70 | 51 |
| tint | 1F5BC4 on DBE0E8 | 4.73 | 2,944 | 1,632 |
| bar | 1F5BC4 on F5F3ED | 5.65 | 192 | 144 |
| the learn ring (dashed) | D2421A on F5F3ED | 4.17 | 315 | |
| the focus ring, for comparison | D2421A on F5F3ED | 4.17 | | |

The tint changes the whole knob and fades its value (seen in the images). The learn ring shares the focus ring's colour, and only its dashes set it apart.

### What wasn't measured

- **The demo** (UI25–UI31, BK2, PA7, LK2): MENU's structure, what the popup shows, the rename box's limit, where errors show, where a drop lands, how an armed learn looks, and whether Sylenth1 warns when a learn takes a default CC.
- **A real window:** menus were measured as JUCE lays them out, not shown. A host's own popup handling (a plug-in window on Windows, a menu over a host's floating window) is M1.12's.
- **Screen readers** on the menus and the page: JUCE's `PopupMenu` is accessible as built. The line's parts and the page's rows need handlers in stage 2, as task 2's controls have.

## Recommendations

| # | Question | Recommendation | Why | Alternatives |
|---|---|---|---|---|
| 1 | **The browser** *(a choice for the owner)* | **A. The line** in the header: arrows, rename dot, "137: Name" and "edited", the four sub-bank buttons, the display line, MENU. A click on the name opens its sub-bank's popup and a click on a sub-bank button opens that sub-bank's; nothing loads until an entry is chosen (BK2). **The popup asks JUCE for four columns** of 32, categories at the right, the current one ticked. | It follows the manual's p. 11 and keeps the panels in view, which matters in a part view (task 4). A program is 1–2 clicks (table 4). Four columns fit every display tested at 100 % (table 2). The line costs about 1 µs a tick (table 1). | **B. The page:** category and author always shown, the preset actions a click fewer, and no scrolling at any zoom. But it hides the panels, and another sub-bank's program takes 3 clicks. |
| 2 | **The settings** *(a choice)* | **A. A page** from MENU ▸ Settings…, over the panels, its columns headed by scope: this instance (Tuning, Drift, the two factors, Save as Default), MIDI, Files and Display (every instance), and Done. | It shows each setting's scope, which matters since some go with the project and others with the user. Knobs set any tuning and drift. MENU stays at 28 entries rather than 63 (table 4). A factor's rebuild happens once, at the drag's end (1.5 ms). | **B. Menus:** nothing covers the panels, but tuning and drift become fixed values, and MENU holds 63 entries. |
| 3 | **A locked control's mark** *(a choice)* | **A padlock** beside the caption, in the ink colour. A panel's or part's lock marks each control it holds. | It has the highest contrast (14.9:1), changes the fewest pixels (70), and leaves the value readable (table 6). | **A bar** (5.7:1, 192 px): clear, but it reads like a selection. **A tint** (4.7:1): it fades the value under it. |
| 4 | **Load reports** *(a choice)* | Shown in the display line's right part until the next touch or notice, a warning marked "!" in the warning colour. **Text past the room is cut with an ellipsis; the whole report goes in the line's tooltip and its screen-reader text.** | Four of the five reports measured don't fit in 360 px (table 3). Cutting keeps the start, which says what happened. Nothing modal interrupts the music. | Shorter reports ("Bank loaded; 4 slots damaged, now Init"): they fit, but lose which slots. A dialog: interrupts. |
| 5 | **The menus** | As prototyped: a control's (its name, Lock or Unlock or "Locked with …", MIDI Learn or Cancel Learn, Forget CC n); a modulation menu's (Lock); each panel's ▼ (Copy, Paste, Init for the effects and the arpeggiator; Copy To ▸ the twins for an oscillator, filter, envelope or LFO; Lock Panel); Part select's right-click (Lock Part A and B, Copy to Part A and B); **MENU:** Preset ▸, Bank ▸, Locks ▸ (the parts, Unlock All, Save Locks as Default), Size ▸, Show Keyboard, Settings…. | The manual's right-click and MENU, the hand-offs of M1.9 and M1.10, and task 4's Size and Keys buttons moved into MENU (the header needs their room). Every entry is a processor call, built at the click in under 0.1 ms. | The panel's C and P buttons of manual v2.5: the arpeggiator's ▼ already replaced them (AR20). |
| 6 | **The preset and bank menus** | **Preset:** Load..., Save As..., Copy, Paste, Insert, Delete, Rename..., Init, Randomize, Reset (enabled only when edited). **Bank:** Load..., Save As..., the folder's banks in natural order (the loaded one ticked), Factory on its own, Set as Default (ticked when it is), Export Presets..., Import Presets.... | The manual's entries (pp. 12–13) and the changelog's Bank menu (v3.024, v3.031, v3.077). "Init" is ours for the manual's Clear (M1.10 task 4). | |
| 7 | **The rename box** | A click on the dot opens a box over the name: Enter applies; **Esc and a click elsewhere cancel** (`lossOfFocusDiscardsChanges`). A name up to 64 characters (M1.10's limit); the line shows what fits. | The manual's p. 12. JUCE's default applies the text on a click elsewhere, the opposite of the manual (tested). | |
| 8 | **Drag-and-drop** | The whole editor takes `.brutalis` and `.brutalisbank` files. Several presets load in natural order into consecutive slots from the current one, with those past 512 not loaded (BK6). A bank in a drop wins, and the presets dropped with it are reported as not loaded. | The changelog's fxb and fxp drop (v3.028); one rule for one drop. Natural order matches the Bank menu's. | Loading a bank and then the presets: two loads from one gesture, the second over the first. |
| 9 | **MIDI learn's states** | **Armed:** a dashed ring in the warning colour on the control, and Cancel Learn in its menu, in every instance's editor (the map is the process's). **Done:** the ring goes, and if the CC was another control's, a warning on the line: "CC 74 now moves Filter A Cutoff; Filter Control Cutoff no longer follows it (its default CC)". Learn is disabled while CCs are off. | M1.10 task 3's hand-off asked for the warning, since one to one (MC3) silently takes a default CC. The armed state must show, since the learn completes on the audio thread. | Arming in one editor only: the map is one per process, so it would be a lie. |
| 10 | **Files off the threads that matter** | Every chooser through `FileChooser::launchAsync()` behind an asker seam. **A bank's save, load and export, and an import of many files, run as a background job.** The line shows "Loading…" or "Saving…", and the result lands on the message thread, which hands it to the audio thread as now. Presets and settings stay on the message thread. | Table 5: a bank's first load takes 131 ms and a save 90 ms, a visible stall in a host. No file work is on the audio thread in any case. | Everything on the message thread, as the prototype does: simple, with 0.1 s stalls. |
| 11 | **What stage 2 adds to the processor** | `savePresetFile()`; `exportPresets()` and `importPresets()`; `loadFactoryBank()`; a slot's meta without copying the bank; the refused files' names in `FilesLoad`; newer and skipped counts in `BankReport`; the map reporting a learn's displaced target; a background job for the bank's file work. Each tested first. | [What the processor offers](#what-the-processor-offers-and-what-it-lacks). | |
| 12 | **The split** | **In `libs/gui`:** a menu as data (`Entry`, `choose`, `popup`), an asker for files (async), and a lock mark and learn ring on `Control`. **In `plugin/`:** the browser line, the menus' contents, the settings page and its table, the notices' text, the drop target. | `libs/gui` stays free of Brutalis. Its pieces take entries, files and a flag. | |
| 13 | **The demo** | UI25–UI31, BK2, PA7, LK2. | The recommendations copy the manual where it speaks and are working values elsewhere. | |

**Choices for the project owner** ([the comparison](https://claude.ai/artifact/2vsRvHrUp2xHPFAaHJLueH) shows each):
- 1, the browser: A, the line, or B, the page;
- 2, the settings: A, a page, or B, menus;
- 3, the lock mark: padlock, tint or bar;
- 4, long reports: cut with the whole in a tooltip, or shortened.

## The project owner's decision (2026-12-14)

The project owner chose B over the recommended A for the browser, and every other recommendation, the other three choices included (Decisions log):
- **The browser (1): B. the page.** The header's line, from Sync to the right edge, holds the arrows, the rename dot, "137: Name" with the edited mark, **Browse**, the display line and MENU. Browse opens a page over the panels, below the header and above the keyboard:
  - four sub-bank tabs;
  - the sub-bank's 128 in four columns of 32 (number, name, category and author), the current one lit;
  - the preset actions as buttons (Load..., Save As..., Copy, Paste, Insert, Delete, Rename..., Init, Randomize, Reset) and Close.

  A click on a row loads that program and leaves the page open, so presets can be played one after another; Close or Browse again closes it. As prototyped, a click on the name still opens its sub-bank's popup of 128, asking JUCE for four columns, so a program of the current sub-bank stays two clicks from the panels. The line has no sub-bank buttons, so MIDI learn of bank select (M1.10 task 3's hand-off) moves to a right-click on the page's tabs. The browser page and the settings page share the room over the panels: opening one closes the other.
- **The settings (2): A. a page** from MENU ▸ Settings…, its columns headed by scope, as prototyped.
- **The lock mark (3): a padlock** beside the caption in the ink colour, on every control a lock holds.
- **Long reports (4): cut with an ellipsis**, the whole report in the line's tooltip and its screen-reader text.
- The menus (5), the preset and bank menus (6), the rename box (7), drops (8), MIDI learn's states (9), a bank's file work as a background job (10), the processor's new calls (11), the split (12) and the demo (13) as recommended.

## What stage 2 needs

- **The processor:** recommendation 11, each call tested first against an inert stub.
- **`libs/gui`:** the menu data and its popup, the asker, and the lock mark and learn ring on a control, each tested on the toy table.
- **`plugin/`:** the browser line and page (B), in the header from Sync to the right edge, with Size and Keys moved into MENU, and the page's rows and tabs given screen-reader handlers; the menus; the settings as chosen; the drop target on the editor; the notices; the line's tooltip and screen-reader text.
- **Tests:** the prototype's 15 cases against the editor as built, and the existing editor tests (the sound to the bit, the screen reader over every control, the resize) with the new header.

## As built

Stage 2 (2026-12-14) built the decision. The tests were drafted beside the code, in the scratchpad, before either entered the tree, and not run against stubs first, as earlier tasks did. Instead, 23 deliberate breaks were each built alone after the build passed, and all 23 now fail at least one test. Two needed a second try: the learn's displaced target, first written so that it left a variable unused, which `-Werror` refuses, was rewritten as an inverted condition; and a bank load not bumping the save's epoch passed at first, because the test's late save was overtaken by a whole save, which bumps the epoch itself. A new check overtakes a save with a lone bank load, and with the factory bank. The worker's poll not waiting for its job failed one check and then hung the test, which CTest's timeout fails:
- **in `libs/gui`:**
  - a lock not kept;
  - the ring drawn for the padlock;
  - a panel's right-click on its title ignored;
  - a touch leaving the notice;
  - a cut with no ellipsis;
  - no tooltip;
  - the worker's poll not waiting for the job;
  - a heading chosen from a menu;
  - a tile's press and menu swapped.
- **in `libs/interop`:**
  - the learn's displaced target lost;
  - a learn not counted;
  - a refused file's slot given for its place in the list.
- **in the processor:**
  - a bank load not overtaking a save in flight;
  - the factory bank not marked as the factory's;
  - an export's number in two digits;
  - a slot's metadata empty;
  - a bank's skipped settings not counted.
- **in the editor:**
  - a displaced CC's notice not a warning;
  - no padlock at the tick;
  - the browser page opening over the settings page;
  - a factor applied at each step of its drag;
  - no tooltip window on the editor;
  - no MENU.

**What the build found.**
- **The tests' first run found four wrong assumptions, none in the code:**
  - CC 21 is Osc B1 Phase's default CC, so the learn test's "no warning" learned a knob's default. CC 0 is bank select, which the program reader takes first. The test now learns the first free CC from MIDI's undefined 102–119.
  - An export of the factory bank writes its examples beside the renamed slot, so "005 Five" isn't the last file of an import. The test finds its place in the folder's natural order.
  - Sync is the "tempo" lock panel's only control, and it sits in the header, outside any frame. It has no ▼; its own right-click locks it, and that lock is the panel's.
  - Moving Size and Keys into MENU took two items off the panels, so the editor holds 250 items, 150 at home.
- **The panel's ▼ was handled but never drawn.** The test that compares a panel's image with and without its menu caught it.
- **A tooltip needs a window to show in.** JUCE shows a component's tooltip only through a `TooltipWindow`, and a plugin's editor gets none unless it makes one; the decided "whole report in the tooltip" would have shown nothing in a host. Reading the claim back for this write-up found it: the editor now owns one, and a test checks it is there.
- **`juce::SettableTooltipClient::getTooltip()` isn't `const`**, so the editor gives a non-const `displayLine()` beside the const one.
- **Unity builds and ADL:** the prototype's `bankNotice` and the plugin's both take the processor's `BankReport`, so an unqualified call in the prototype became ambiguous once the plugin's header was in scope. The prototype now qualifies it.
- **clang-tidy:** opening one page closed the other through the other's `open…(false)`, a recursion it refuses. Each page now has its own `hide…()`, and each `open…(true)` hides the other. A lambda capturing a `const std::vector<juce::File>` by copy may throw in its closure's move, so the preset loader shares the list through a `shared_ptr`.

**What changed from the plan.**
- **The settings page is the prototype's, at the page's room;** the files' column offers the content folder (Choose Folder..., Default Folder) and the default bank (Set Current Bank, Factory) as buttons, where the prototype's MENU candidate had menus.
- **The background job is one `Worker`, not a queue.** A second file action while one runs says "Busy: the last file action hasn't finished" and does nothing. The prototype measured one action at a time, and a queue would let a load overtake a save the user asked for first.
- **A bank's save is three calls,** so its file is written on the worker: `bankToSave()` (the current slot's edit kept, the bank copied), the static `writeBank()`, and `bankWritten()`, which makes the file the bank's only if no bank was loaded, restored or saved since (an epoch the processor bumps at each). `saveBank()` is the three in a row.
- **A bank's load reads on the worker into the process's bank cache** (`readBank()`), then `loadBank()` on the message thread finds it read. Presets are read and decoded on the worker (`readPresetFiles()`, `decodePresets()`) and placed on the message thread (`placePresets()`).
- **`loadFactoryBank()` returns nothing:** the factory bank is in the binary and always loads; the notice is "Loaded bank Factory".

**In `libs/gui`**, knowing nothing about Brutalis:
- [menu.hpp](../../libs/gui/anoesis_gui/menus/menu.hpp): menus as data.
  - `MenuEntry`: its text, a right-hand text, enabled, ticked, a separator or a heading, its action, and a submenu held by `shared_ptr` (so an entry can hold entries).
  - Makers: `action`, `ticked`, `inactive`, `separator`, `heading`, `submenu`.
  - `popup()` builds JUCE's `PopupMenu`, each entry at its ID; `find()` and `choose()` walk a path of texts; `texts()` and `actions()` list a level for tests.
  - `showMenu(menu, target, minColumns)` shows it asynchronously, the entries kept alive by the callback, with a deletion check on the target.
- [asker.hpp](../../libs/gui/anoesis_gui/files/asker.hpp): `Asker`, the file questions (files to open, a file to save, a folder), each answered by a callback; `ChooserAsker` asks through `FileChooser::launchAsync()`.
- [worker.hpp](../../libs/gui/anoesis_gui/files/worker.hpp): `Worker`, one background job on its own `std::thread`. A job returns its message-thread part, which runs at `poll()` once the job is done; `finish()` waits for it; the destructor joins.
- [tile.hpp](../../libs/gui/anoesis_gui/controls/tile.hpp): `Tile`, a drawn area that a click presses and a right-click opens a menu on, read by a screen reader as a button with press and show-menu actions.
- [control.hpp](../../libs/gui/anoesis_gui/controls/control.hpp): `setLocked()` draws a padlock (8 × 10 px, the theme's heading ink) at the control's top right, and `setLearning()` a dashed ring in the warning colour, both over the control in `paintOverChildren()`.
- [displays.hpp](../../libs/gui/anoesis_gui/displays/displays.hpp):
  - `Panel::onMenu`: while set, a ▼ at the title's right (`menuArea()`) opens it, as does a right-click on the title.
  - `DisplayLine::notify(text, warning)`: a notice in the line's right part until the next touch (`watch()`) or notice; a warning marked "!" in the warning colour. `cut()` fits it with an ellipsis, and the whole notice is the tooltip and the screen reader's description (since M1.12 task 3, its value: [platforms-and-window.md](../plugin/platforms-and-window.md#as-built)).
- [headless.hpp](../../libs/gui/anoesis_gui/testing/headless.hpp): `ScriptedAsker`, a test's answers, given at once, with what was asked.

**In `libs/interop`:**
- [cc_map.hpp](../../libs/interop/anoesis_interop/midi/cc_map.hpp): `lastLearn()`, the last learn completed: its count, its CC, its target and the target the CC drove before. The audio thread packs the four into one 64-bit atomic in `learn()`, so the editor reads them together without a lock. The count wraps at 65,536, which a reader comparing counts doesn't mind; targets fit 16 bits.
- [preset_bank.hpp](../../libs/interop/anoesis_interop/presets/preset_bank.hpp): `FilesLoad::refusedFiles`, each refused file's place in the list; `decodePresets()` and `placePresets()`, `loadPresets()` in two halves.

**In the processor** ([plugin_processor.hpp](../../plugin/source/plugin_processor.hpp)), recommendation 11's calls:
- `programMeta(slot)`, a slot's metadata without a copy of the bank;
- `savePresetFile(file)`, the patch playing with its slot's metadata;
- `readPresetFiles()`, `placePresets()`, `presetFilesIn(folder)` (natural order) and `importPresets(folder)`;
- `exportPresets(bank, folder)`, each slot that isn't the init preset as "NNN Name.brutalis";
- `loadFactoryBank()`;
- `readBank()`, `bankToSave()`, `writeBank()` and `bankWritten()`;
- `BankReport`'s `newerPresets`, `newer` and `skipped`.

**In `plugin/`**:
- [browser.hpp](../../plugin/source/browser.hpp):
  - The notices as text: `programTitle()` ("137: Name"), `slotList()`, `presetNotice()`, `filesNotice()` (naming the first refused file), `bankNotice()` and `savedNotice()`.
  - `Browser`, the browser's model over the processor: the popup of 128 (`programs()`), the preset and bank menus, selecting, next and previous, renaming, drops (`wants()`, `drop()`: a bank wins, presets in natural order), and every file action through the asker and the worker, each saying a notice.
  - `BrowserLine`: the arrows, the rename dot, "137: Name" with the edited mark, and Browse, each a `Tile`. A click on the name opens the popup of 128 asking for four columns; a right-click on the name or an arrow opens its MIDI learn menu.
  - `RenameBox`: a `Label` over the name, Enter applying, Esc and a click elsewhere cancelling (JUCE's default applies on a click elsewhere).
  - `BrowserPage`: four sub-bank tabs (a right-click learns bank select), the sub-bank's 128 in four columns of 32 (number, name, category, author; the current one lit), and the preset actions as buttons with Close. A row's click loads it and leaves the page open.
- [editor_menus.hpp](../../plugin/source/editor_menus.hpp): `ControlMenus`, each control's, cell's, panel's and Part select's menu (Lock and Unlock, naming the group that holds a control; MIDI Learn, Cancel Learn and Forget CC n; Copy, Paste, Init, Copy To a twin, and Lock Panel on a panel), the Locks menu, and the learn's notice from `lastLearn()` ("CC 74 now moves Filter A Cutoff; Filter Control Cutoff no longer follows it (its default CC)", a warning when it displaces). `mainMenu()` is MENU: Preset, Bank, Locks, Size, Show Keyboard and Settings....
- [settings_page.hpp](../../plugin/source/settings_page.hpp): `SettingsTable`, the settings as a control table (a factor applied at its gesture's end, so a drag rebuilds the engine once), and `SettingsPage` in four columns headed by scope: this instance (tuning, drift, the two factors, Save as Default), MIDI (four switches, Reset Learned CCs), files (the content folder, the default bank), the display (cutoff in Hz); Done closes it.
- [plugin_editor.hpp](../../plugin/source/plugin_editor.hpp): the header's browser line and MENU in place of Size and Keys; the browser page and the settings page hidden, not deleted, when closed (Close and Done are their own buttons); a file drop on the editor; at each tick the worker's poll, the learn's notice, the line, the open page, and each control's padlock and ring. The editor waits for the worker in its destructor, and owns the `TooltipWindow` its tooltips show in. An `Asker` can be given for tests; the editor's own asks through JUCE's choosers.
- [editor_layout.hpp](../../plugin/source/editor_layout.hpp): `browserLineId` (440 px after Sync) and `menuId` (56 px at the right edge), the display line between them.

**Tests:**
- [browser_parts_test.cpp](../../tests/gui/browser_parts_test.cpp), 7 cases on the toy table: menus as data and JUCE's popup, the worker, the scripted asker, the tile, the marks' pixels, the panel's ▼ and the display line's notice.
- [browser_test.cpp](../../tests/plugin/browser_test.cpp), 25 cases on the real processor and editor: the prototype's cases against the built browser, the editor driven by clicks (MENU, the line, the page, every control's and panel's menu, the marks at the tick, a long notice and its tooltip, drops), and the processor's new calls.
- Two cases in `libs/interop`'s tests: the learn record, and decode-then-place equal to one load.
- The editor's and the layout's tests updated: Size and Show Keyboard through MENU, 250 items, the line and MENU placed.
- 1,625 tests pass on macOS in debug.

## What this pushes on

- **The inventory:** UI25–UI31 for the demo (M1.13). BK2, PA7 and LK2 are now asked of the line and the marks.
- **M1.12:** the popup of 128 and MENU in a real window in each host, at 100 % and 150 %, and a file dropped from each OS's file manager. As built, the tests answer every file question through `ScriptedAsker`, so `ChooserAsker` (JUCE's asynchronous choosers) is still to be opened in each host. That includes closing the editor while a chooser is open: the editor owns the asker, which owns JUCE's chooser, so the chooser goes with the editor, and its callback must not run after. The notice's tooltip shows through the editor's own `TooltipWindow`, which is still to be seen in each host.
- **M1.13:** the comparison of the line with Sylenth1's LCD top, by listening and by using it.

## References

- LennarDigital, Sylenth1 manual v2.5: pp. 10–11 (MIDI control: Learn and Forget on a right-click), p. 11 (changing programs, the popup of 128, the sub-banks), pp. 12–13 (MENU, the Preset and Bank menus, renaming, the bank's edits); [What's new](https://lennardigital.com/sylenth1/whatsnew.php) (v3.024, v3.028, v3.029, v3.031, v3.032, v3.040, v3.053, v3.077). Text read; no figure described.
- JUCE 9.0.5: `juce_PopupMenu.cpp` (`insertColumnBreaks()`, `workOutBestSize()`, `workOutManualSize()`, `Options::withMinimumNumColumns()`); `juce_Label.h` (`setEditable()`, `textEditorReturnKeyPressed()`, `textEditorEscapeKeyPressed()`); `juce_FileChooser.h` (`launchAsync()`); `juce_FileDragAndDropTarget.h`.
- [layout.md](layout.md) (the header and the display line this fills), [design.md](design.md) (the components and theme), [editor.md](editor.md) (the tick); [banks.md](../interop/banks.md), [preset-format.md](../interop/preset-format.md), [program-change.md](../interop/program-change.md), [preset-actions.md](../interop/preset-actions.md), [init-patch.md](../interop/init-patch.md), [locking.md](../interop/locking.md), [midi-control.md](../interop/midi-control.md), [session-state.md](../interop/session-state.md): the hand-offs.
- WCAG 2.2, 1.4.11 Non-text Contrast (3:1).
