# Real hosts by hand

M1.12 task 4: Brutalis played, automated, saved and reopened in the DAWs users will meet it in. Tasks 1–3 checked the plugin through its formats' entry points with probe hosts, validators and a window on the desktop. This page is what only a real host can show. It covers:

- **Theory:** what a check by hand can show that a test can't, and how such a check is written so that two people get the same answer.
- **The setup:** the build, its installation, and the hosts and formats in scope.
- **The procedure:** every check as numbered steps with what should happen. The project owner follows it in REAPER, and a tester on another Mac follows it in Logic Pro, Live and the Standalone.
- **The results:** a table per host, filled in from the REAPER runs and the tester's reports.
- What isn't seen: what no host on macOS can show, and what no check by hand can.
- What writing the procedure found, and what happens next.

**Status:** stage 1 written (2026-12-21): the procedure below, every expectation read against the code as built, which found one gap, now fixed ([below](#found-while-writing-the-procedure)). REAPER run on the development Mac (2026-12-22, [below](#reaper)). Logic Pro begun (2026-12-24, [below](#logic-pro)): A2 fails, the factory Pad out of CPU at a 128-sample buffer, and Phase 3's filter work was brought forward for it; built 2026-12-25 ([filter-simd.md](../performance/filter-simd.md#as-built), the pad's cost at 2× more than halved), so A2 is to be run again on a build from that commit on. Only REAPER is tested in this project; Logic Pro, Live and the Standalone are run by a tester on another Mac ([the tester's brief](remote-host-checks.md)). **Next:** the project owner runs what is left in REAPER, and the tester runs the brief and reports what each host did; the results go in the tables; every failure becomes a fix, test first where a test can reach it, and its check is run again.

## Theory

### What a host shows that a test can't

The probe hosts in [tests/plugin/hosts/](../../tests/plugin/hosts/) are minimal hosts. Each calls the entry points the format defines, in an order its SDK allows, and checks the answers. A real DAW makes its own choices inside what the SDK allows, and those choices are what users meet:

- **when it asks.** A host may read the tail at load time, at each bounce, or never. It may re-read program names when told, when the index changes, or only when the plugin is reloaded.
- **what it records.** Whether a parameter change the plugin reports outside a gesture writes a lane is the host's policy ([amp-envelope-link.md](../interop/amp-envelope-link.md#how-hosts-record)). The SDKs leave it open.
- **how it routes MIDI.** A program change in a clip may reach the plugin as MIDI in the block, or as the host's own program selection ([program-change.md](../interop/program-change.md)).
- **its windows.** The host owns the plugin window: its edges, its focus, its keyboard shortcuts, whether it runs the plugin in its own process or a sandboxed one.
- **its project file.** When it saves the state, when it restores it, and what it does with a duplicated track.

None of this is in a specification. So each check states what the plugin does, what a host might do, and what is recorded either way.

### Writing a check for someone else to run

A check by hand stands in for a test, so it has a test's parts:

- **a starting state anyone can reach:** a new project, a named patch, a named setting. Never "a patch like the last one".
- **steps, one action each,** named by what is on the screen (the menu's item, the knob's caption).
- **what should happen,** stated before the step is run, so that a result is a match or a difference and not an impression.
- **what to record** when the result differs: what the host did, the host's version, and whether it repeats.

A difference isn't a failure until it's read. Some are the host's policy (a host that never records a value reported outside a gesture), and the plugin can't change them; they're recorded. The rest are the plugin's, and each becomes a fix.

## The setup

### The hosts and formats in scope

The project owner's scope (2026-12-14): **by hand on macOS only**, in three hosts. Narrowed on 2026-12-22: **REAPER is the only host tested in this project**, on the development Mac. The other hosts are tested by a tester on another Mac, who follows [the tester's brief](remote-host-checks.md) (building from a clone, installing, which checks to run, and a report template) and reports back by check number.

| Host | Formats | Where | Notes |
|---|---|---|---|
| **REAPER** | VST3, AU | the development Mac | Each check is run in both formats unless it says otherwise. |
| **Logic Pro** | AU | the tester's Mac | Logic hosts only AU. It validates each AU with its own auval run before loading it. |
| **Ableton Live** | VST3, AU | the tester's Mac | Live 12 hosts both; each format is switched on in its Plug-Ins settings. |
| **The Standalone** | | the tester's Mac | Section G only, with F8 on a 13" laptop. |

The development Mac has REAPER 7.82 installed, and neither Logic Pro nor Live.

Linux and Windows are checked by Version CI (the build, every test, pluginval), not by hand. What only a Windows or Linux host can show is listed under [not yet seen](#not-yet-seen).

### Before you start

1. **Record the setup** at the top of each host's results table: the macOS version, the Mac (Apple silicon or Intel), the host's version, and the commit built (`git log -1 --format=%h`).
2. **Build the formats** in `relwithdebinfo`. It is optimized, so the CPU checks mean something, and it keeps symbols for a crash report:
   ```sh
   cmake --preset relwithdebinfo
   cmake --build --preset relwithdebinfo --target brutalis_All
   ```
   The build is for this Mac's architecture only. A host running under Rosetta (Intel code on Apple silicon) won't find it; use the `release` preset, which builds a universal binary, for that host.
3. **Install the build** for the current user. This replaces any Brutalis already in those folders:
   ```sh
   out=build/relwithdebinfo/plugin/brutalis_artefacts/RelWithDebInfo
   rm -rf ~/Library/Audio/Plug-Ins/VST3/Brutalis.vst3 ~/Library/Audio/Plug-Ins/Components/Brutalis.component
   cp -R "$out/VST3/Brutalis.vst3" ~/Library/Audio/Plug-Ins/VST3/
   cp -R "$out/AU/Brutalis.component" ~/Library/Audio/Plug-Ins/Components/
   killall -9 AudioComponentRegistrar 2>/dev/null; auval -a > /dev/null
   ```
   The last line makes macOS read the Components folder again. To uninstall, run the `rm -rf` line and the last line. Nothing is uploaded anywhere: these copies are local, as every build is.
4. **Keep a log of what you see**, by check number. A screenshot of anything unexpected helps. **Don't paste auval's or a host's scan log into a tracked file or an issue:** they print the plugin's identity codes.
5. **Settings to start from:** open Brutalis in any host, MENU > Settings...: under MIDI, Respond to CCs **on**, Pick Up Knobs **off**, Program Changes **on**, Bank Select (CC 0) **on**. Done. The MIDI settings are per user, so they hold in every host. Drift and Tuning are this instance's own; a new instance starts from the defaults saved with Save as Default (Drift 1.5 cents, with the instance's own seed, and 440 Hz unless changed). Drift is why a check comparing two instances (E3) differs; D6 is easiest to judge with Drift at 0.
6. **The patches named below:**
   - **Init:** MENU > Preset > Init.
   - **Long tail:** Init, then the reverb's On, Size 10 and Dry/Wet 50 %, and AmpEnv A Release turned until its value reads about 1 s. Its reported tail is about 20 s ([host-contract.md](host-contract.md#as-built), table 5).
   - **Pad:** any factory preset with a slow release. Note its number and name.

### The result codes

Each cell of the results tables holds one of:

- **ok:** what should happen happened.
- **differs:** something else happened, recorded in the notes under the table with the check's number.
- **fail:** a crash, a hang, silence where there should be sound, a lost setting, or anything a user would call broken.
- **n/a:** the host has no such feature (a host with no program menu, say). Say which feature in the notes.
- **to do:** not yet run. The notes say what is left.

## The procedure

Each check names the formats it applies to. "Both" means VST3 and AU in REAPER and Live, and AU in Logic.

### A. Scanning, loading and playing

**A1. The scan** (both).
1. Start the host. Let it scan, or rescan: REAPER, Settings (Preferences) > Plug-ins > VST, Re-scan (AU has its own page); Logic, Logic Pro > Settings > Plug-in Manager; Live, Settings > Plug-Ins > Rescan.
2. Find Brutalis in the host's plug-in list.

*Should:* Brutalis is listed under Anoesis Audio as an instrument (VST3 category Instrument|Synth, AU type music device). Where the host shows a version, it is 0.2.0. Logic's Plug-in Manager shows it as passed.

**A2. Loading and playing** (both).
1. A new project at 48 kHz. Insert Brutalis on an instrument track, with the **Init** patch.
2. Play single notes and a four-note chord from a MIDI keyboard or the host's on-screen keyboard. Then play an 8-bar clip with notes in it.

*Should:* sound at every note, at the pitch played; the Voices readout counts the notes held; no clicks at the start or end of a note beyond the patch's own.

**A3. The editor opened and closed while playing** (both).
1. Play the 8-bar clip on a loop with the **Pad** patch.
2. Open and close the plugin window ten times, quickly.

*Should:* the sound never stops, glitches or changes; the editor shows the current patch each time it opens; the host doesn't hang.

**A4. Two instances** (both).
1. A second track with Brutalis. Open both editors.
2. Turn a knob in one.

*Should:* only that instance changes; each editor shows its own patch.

**A5. A rebuilt plugin at the same version** (both).
1. Close the host. Change nothing in the code, but rebuild and reinstall (step 3 of [before you start](#before-you-start)).
2. Start the host and open the project from A4.

*Should:* the project opens with the rebuilt plugin. Record whether the host scanned it again. In Logic, if it didn't, Plug-in Manager > select Brutalis > Reset & Rescan Selection, and record that it was needed ([host-contract.md](host-contract.md#what-this-pushes-on)).

**A6. Removing an instance while playing** (both).
1. Play the clip. Delete the track (or the plugin) while it plays.

*Should:* no hang, no crash, no noise.

### B. Tails and offline renders

**B1. A bounce's end** (both).
1. One track, the **Long tail** patch, one clip of a single 1 s note at bar 1.
2. Bounce the project offline from bar 1 to the clip's end, with the host's own tail option at its default. REAPER: File > Render, "Tail" unticked, then ticked; Logic: File > Bounce > Project or Section, "Include Audio Tail" on; Live: File > Export Audio/Video.
3. Open each file and measure how long it sounds after the note's end.

*Should:* the plugin reports about 20 s for this patch. A host that reads the tail renders the reverb to silence, about 20 s past the note; a host that doesn't cuts it at the selection's end. Record the length of each file and which option made it.

**B2. Freezing** (both).
1. The same track. Freeze it (REAPER: Track > Freeze tracks; Logic: the track's Freeze button; Live: Freeze Track).
2. Play the frozen track to the end of the reverb.

*Should:* the frozen audio keeps the whole tail, as B1 does. Record where it ends.

**B3. Init's tail** (both).
1. Repeat B1 with **Init** (no effects, release 0).

*Should:* the file ends within a fraction of a second of the note: Init has no effects on and Release at 0, so the reported tail is the release's own time plus 0.05 s.

### C. What hosts record

These answer MC5 and LK6 in the inventory ([sylenth1-features.md](../reference/sylenth1-features.md)) for our plugin, and the AmpEnv link's open questions ([amp-envelope-link.md](../interop/amp-envelope-link.md#one-host-by-hand-reaper)). In all three cases the plugin tells the host of a change **from the message thread, with a value notification alone and no gesture** ([midi-control.md](../interop/midi-control.md), recommendation 10; [locking.md](../interop/locking.md), recommendation 7), up to one timer tick (33 ms) after the change. Whether a host records that is the host's policy. Record every mode the host offers.

**C1. A default CC moves a knob** (both).
1. One track, **Init**. A clip with CC 74 (Filter Control Cutoff's default CC) moving from 0 to 127 and back over 4 bars. Or move a hardware knob sending CC 74.
2. Show the automation lane for **Filter Control Cutoff** in the host. Put the track in **Read** and play.
3. Repeat with the track in **Touch**, then **Latch**, then **Write**, each from an empty lane.
4. After each, stop, remove the CC clip, and play the lane back in Read.

*Should, in Read (2):* the editor's knob follows the CC, and the host's view of the parameter (its lane value, or its generic view) follows within a tick. *In each recording mode (3):* record whether a lane is written, whether it follows the CC's shape, and how late it starts. *On playback (4):* the knob follows the recorded lane, if one was written.

**C2. A learned CC** (both).
1. Right-click Filter A Cutoff > MIDI Learn, then move CC 102 (from a clip or a hardware knob).
2. Repeat C1's steps 2–4 with CC 102 and **Filter A Cutoff**.

*Should:* the notice "CC 102 now moves Filter A Cutoff"; then as C1.

**C3. A program change while recording** (both; LK6).
1. Lanes shown for Filter A Cutoff, Osc A1 Volume and AmpEnv A Release. Lock AmpEnv A Release (right-click > Lock).
2. Track in **Latch** (then **Write**). Play, and press the browser line's ▶ arrow to step to the next program twice. Stop.

*Should:* the sound and the editor change at each step. Record whether lanes were written for the controls that changed, and that none was written for AmpEnv A Release (locked rows aren't told: they don't change).

**C4. The AmpEnv link** (both).
1. One track, **Init**, Osc B1 Voices 1, a held four-note chord. Turn on the **Link A/B** button in the amp envelope panel (a screen reader calls it AmpEnv Link).
2. Lanes shown for **AmpEnv A Sustain** and **AmpEnv B Sustain**. Draw steps on A's lane only (0, 10, 5, 2 over 4 bars). Track in **Read**. Play.
3. Track in **Latch**. Play.
4. Track in **Touch**. Play, and drag AmpEnv A Sustain in the plugin's editor.
5. Track in **Read**. Play again.

*Should:*
- *(2)* the editor's B Sustain follows A's lane, and B's part follows by ear (A's steps on both parts); **the host's view of B stays at the value it was last told** (the host isn't told of B while A's lane plays); no lane appears for B.
- *(3)* record whether B's lane fills, and how late.
- *(4)* B is recorded with A: the editor's drag opens B's gesture beside A's ([amp-envelope-link.md](../interop/amp-envelope-link.md#as-built)).
- *(5)* nothing moves that isn't on a lane. Record anything that does.

**C5. A lane taken over** (Live only).
1. After C1's Read pass, move the knob in the editor while the lane plays.

*Should:* Live may stop playing the lane and light Re-Enable Automation. Record what it does after a CC moves the knob, as against the mouse.

### D. Programs

The plugin offers its 512 slots to the host as programs (VST3's program list; AU's factory presets) ([banks.md](../interop/banks.md)). It doesn't tell the host when the names change (no `notifyProgramListChange`).

**D1. The host's program menu** (both).
1. One track, the factory bank. Open the host's own preset or program menu for the plugin (REAPER: the FX window's preset menu; Logic: the plugin window's settings menu; Live: the device's preset menu, if shown).

*Should:* record whether it lists Brutalis's programs, how many, and how it names them. The names should match the popup of 128 (click the program name in the editor).

**D2. The host's selection** (both).
1. Choose a program from the host's menu (D1).

*Should:* that slot plays, and the editor's line shows its number and name.

**D3. Names after a bank load** (both).
1. MENU > Bank > Load... and choose a bank whose names differ from the current one (save one with a renamed slot first if needed: Rename..., then MENU > Bank > Save As...).
2. Open the host's program menu again.

*Should:* the editor shows the new names at once. Record whether the host's menu shows the new names, the old ones, or the new ones only after the project is reopened.

**D4. Names after Insert and Delete** (both).
1. Slot 3 selected. MENU > Preset > Copy. Select slot 5. MENU > Preset > Insert.
2. Open the host's program menu. Then MENU > Preset > Delete, and open it again.

*Should:* the editor's popup of 128 shows the copy at 5 and the rest moved down one, then back. Record when the host's menu follows (VST3 hosts are only obliged to re-read the names when the program index changes).

**D5. A MIDI program change** (both).
1. Select slot 1 (sub-bank A) in the editor. A clip with, at bar 1, a program change to program 10, and at bar 3, CC 0 = 1 followed by a program change to program 10. REAPER: the MIDI editor's Bank/Program Select lane; Logic: the Event List; Live: the clip's Program Change boxes (Bank, Sub, Pgm).
2. Play it once from bar 1, in real time. Note the program the editor's line shows after each event.

*Should:* at bar 1, slot 11 (programs count from 0 in MIDI and from 1 on the line). At bar 3, the same place in sub-bank B, slot 139, **if the program change reaches the plugin as MIDI in the block** (CC 0's value names the sub-bank, 0–3). If the host turns it into its own program selection, bar 3 stays at slot 11: a selection reaches only the first 128, and bank select plays no part. Record which.
3. Select slot 1 again. Settings > Program Changes off. Play again from bar 1.

*Should (3):* the patch doesn't change at either event, if the host sends MIDI. The switch covers MIDI only, so a host making its own selection still changes it: record which. Turn the setting back on.

**D6. An offline bounce with program changes** (both).
1. The D5 clip with a held chord across both events, rendered offline (B1's bounce).
2. Record the same clip in real time to an audio track. Compare the two by ear, and by eye in the waveform.

*Should:* the bounce changes patch at the same places as the real-time recording, within a block. Record any program change that's late, early or missing in the bounce.

### E. Sessions

**E1. A project saved, closed and reopened** (both).
1. One track: a factory preset edited (two knobs moved); a control locked; Filter A Cutoff learned to CC 102 (C2); the editor at 125 % (MENU > Size); the AmpEnv link on; Settings > this instance's Tuning at 442 Hz.
2. Render 4 bars of a chord to a file (B1's way). Render it a second time.
3. Save the project. Quit the host. Reopen the project.
4. Check each item of step 1. Render the same 4 bars again.
5. Null the renders: in a new REAPER project, the first render on one track and the third on another, polarity inverted on one (the track's Ø button), and read the master's peak.

*Should:* every item of step 1 is back as it was, including the program number and the "edited" mark. Renders 1 and 2 null; if they don't, record it, and compare 3 with 1 by ear only. Render 3 nulls with render 1 (peak −∞ dBFS, or below −120 dBFS).

**E2. Saved with the editor open, and with it closed** (both).
1. E1's step 3 with the editor open; then again with it closed.

*Should:* both reopen as E1. With the editor open, it reopens at its saved size if the host reopens plugin windows.

**E3. A duplicated track** (both).
1. Settings > Drift at its maximum, 10 cents (this instance's own). A chord clip.
2. Duplicate the track (REAPER: Track > Duplicate tracks; Logic: Track > Other > New Track With Duplicate Settings, then copy the region; Live: Duplicate).
3. Render each track alone (solo) to its own file, and null the two (E1's step 5).
4. Save, reopen, and render each again.

*Should:* the duplicate has the same patch and settings. With drift on, the two renders **don't** null: the duplicate has its own seed ([session-state.md](../interop/session-state.md)). After reopening, each track renders as it did before (each nulls with its own earlier render).

**E4. A project reopened with its bank file missing** (both).
1. Copy a bank file to a temporary folder and load it (MENU > Bank > Load...). Rename one slot.
2. Save the project, quit the host, and move the bank file somewhere other than the banks folder (a restore looks there for a file of the same name).
3. Reopen the project.

*Should:* the patch plays as saved. The bank keeps its saved name, with the renamed slot and the program as saved, and Init presets in the other slots ([banks.md](../interop/banks.md#as-built)). When the editor opens, the display line says "Bank not loaded: *name* (not found); the project's own slots are kept, the others are Init", in the warning colour, once ([fixed while writing this procedure](#found-while-writing-the-procedure)). Move the file back afterwards.

### F. The editor

**F1. Resizing** (both).
1. With the editor open, resize it from the host's window edge (where the host offers one), then from the editor's corner, then with MENU > Size > 75 %, 150 % and 200 %.
2. Close and reopen the editor.

*Should:* the aspect stays fixed (a band of at most one pixel, in the panel's colour, if the host gives a size off the aspect); the host's window follows the editor's size with MENU > Size; the drawing is sharp at every size; the size holds when the editor is reopened. Record a host that offers no edge, or whose window doesn't follow.

**F2. The popup of 128 and MENU** (both, at 100 % and at 150 %).
1. Click the program name: the popup of 128 opens. Move the mouse over it, then choose a program.
2. Open it again and click outside it, on the host.
3. Open it again and close the plugin window while it is open (the host's close button or shortcut).
4. Repeat 1–3 with MENU, through its submenus.

*Should:* the popup wears the editor's theme, has four columns of 32, fits on the screen, and stays open while the mouse moves over it; a choice loads that program; a click outside closes it; **closing the plugin window closes the popup**. Record a popup that closes by itself, opens behind the host's window, or stays after the plugin window closes.

**F3. A file chooser** (both).
1. MENU > Preset > Load...: the system's chooser opens. Choose a preset file.
2. MENU > Preset > Load... again. While the chooser is open, close the plugin window.
3. Choose a file in the chooser, or cancel it.

*Should:* (1) the preset loads. (2–3) nothing happens when the chooser is answered after the window has closed, no crash, and the editor reopens normally.

**F4. A file dropped from Finder** (both).
1. Drag a `.brutalis` preset file from Finder onto the editor.
2. Drag a `.brutalisbank` bank file onto it.

*Should:* the preset loads into the current slot, and the bank loads, each with its notice on the display line. Record a host that takes the drop itself (making a new track, say).

**F5. The tooltip** (both).
1. Make a notice the line has to cut: drop a file that isn't a preset onto the editor (any text file, renamed with a long name ending `.brutalis`). The line shows "Not loaded: …" with an ellipsis.
2. Hover the mouse over the notice on the display line.

*Should:* after a moment the tooltip shows the whole notice, in the editor's theme, at the editor's size (larger at 150 %). It stays inside the editor.

**F6. VoiceOver** (both).
1. Turn VoiceOver on (Cmd-F5). Move into the plugin window (VO-arrow keys).
2. Walk through the header, a panel and its knobs. Interact with a knob and change it (VO-Shift-Down to interact, then VO-Up/Down).
3. Move to MENU and press it (VO-Space).

*Should:* every control is read with its title and value; a knob changes and the new value is read; MENU opens. Record what's silent, misread, or unreachable.

**F7. The clipboard** (AU in each host; also in GarageBand if it's installed).
1. Note whether the host runs the plugin sandboxed: Activity Monitor, View > Columns > Sandbox, and find the host's process (or the plug-in service it runs AUs in).
2. In one instance, MENU > Preset > Copy. Paste into TextEdit.
3. In a second instance, MENU > Preset > Paste.
4. Copy the text back from TextEdit and paste it into the first instance.

*Should:* TextEdit shows the preset as text; Paste in the other instance loads it; and the text pasted back loads too. Record which host is sandboxed, and any step where Paste says "the clipboard holds no preset".

**F8. A 13" laptop at 100 %** (one host is enough).
1. On a 13" laptop's built-in display at its default resolution, open the editor at MENU > Size > 100 %, with the keyboard shown.

*Should:* the editor fits on the screen, under the host's bars. The 32 px dials can be read and turned, and the 11 px values can be read at a normal distance. Record anything too small to read or hit.

**F9. The editor's CPU** (both).
1. One track, the **Pad** patch. Read the host's CPU for the plugin (REAPER: View > Performance Meter, or the FX window's figure; Logic: the CPU meter; Live: the track's CPU meter if shown) and Activity Monitor's figure for the host.
2. Four cases, 10 s each: the editor closed, at rest; the editor open, at rest; the editor open with an 8-note chord held; and the editor open with lanes moving 8 knobs (draw sweeps on the lanes).

*Should:* the editor adds little at rest; the 2026-12-15 window report measured 0.7 % of a core at rest and 12 % with every row automated ([platforms-and-window.md](platforms-and-window.md), table 8). Record the four figures.

**F10. Keyboard focus** (both).
1. MENU > Preset > Rename... Type a name including letters the host uses as shortcuts (Space, R, S, M), then Enter.

*Should:* every key goes to the rename box, none to the host (no transport start, no record, no mute), and Enter applies the name. In REAPER, if keys go to the host, record it, then try again with the FX window's "Send all keyboard input to plug-in" on.

### G. The Standalone

**G1. Launch and settings.**
1. Open `Brutalis.app` from `build/relwithdebinfo/plugin/brutalis_artefacts/RelWithDebInfo/Standalone`. Options > Audio/MIDI Settings: choose an output device and a MIDI input.
2. Play the on-screen keyboard. Play the MIDI input.

*Should:* sound from both, the Voices readout counting.

**G2. The keyboard against a host's MIDI.**
1. Enable the IAC Driver bus in Audio MIDI Setup. In the Standalone, choose it as a MIDI input.
2. Send a held chord from REAPER to the IAC bus. Play other notes on the on-screen keyboard at the same time.

*Should:* both play together; the on-screen keyboard lights only its own keys, not the host's (as built: [editor.md](../gui/editor.md#what-this-pushes-on)).

**G3. Quitting.**
1. Edit the patch and set the editor to 125 %. Quit with Cmd-Q. Relaunch.
2. Edit again. Quit by closing the window. Relaunch.

*Should:* each relaunch restores the edited patch, the size, and the audio and MIDI settings.

## Running REAPER by script

Most of REAPER's checks above were run by script on the development Mac (2026-12-22), and the reusable part is in [tools/host-checks/](../../tools/host-checks/). The per-check scripts were one-offs and aren't kept: a new check is a few lines of Lua sent to the command server. This doesn't replace the procedure. A drag, the tooltip, VoiceOver, keyboard focus and a Finder drop still need a person, and nothing here runs in `tools/check.sh` or CI, because it needs REAPER, a desktop and the Accessibility permission.

**The parts:**

- [reaper/run.sh](../../tools/host-checks/reaper/run.sh) starts REAPER with a resource folder of its own (`build/host-checks/reaper/res`), never the user's. It copies only the licence and the audio device's settings from the user's REAPER, and points REAPER's VST3 path at the `relwithdebinfo` build. It turns off REAPER's version check (`verchk=0`). `run.sh script.lua` runs one ReaScript and waits for REAPER to quit; the script finds its folders in `HOST_CHECKS_WORK` and `HOST_CHECKS_LIB` (`local L = dofile(os.getenv("HOST_CHECKS_LIB") .. "/lib.lua")`). `run.sh serve` starts the command server.
- [reaper/serve.lua](../../tools/host-checks/reaper/serve.lua) and [reaper/cmd.sh](../../tools/host-checks/reaper/cmd.sh), the command server: REAPER stays open, and each `cmd.sh` sends a piece of Lua that runs in REAPER and prints what it wrote. A command may return a number of seconds; the server then waits without blocking REAPER (playback, the editor's timer) before running `G.after` and answering. `G.quit = true` saves the project as `work/last.rpp` and reopens it, so REAPER quits without asking to save. That is how a check plays a passage and then reads the lanes, while an accessibility tool reads the editor in the meantime.
- [reaper/lib.lua](../../tools/host-checks/reaper/lib.lua), the helpers: a track with Brutalis (`track_with`, the format from `BRUTALIS_KIND`), parameters by name (`set`, `get`), MIDI items with notes, CCs and program changes, a program selected and its load taken, a render of the master with REAPER's tail on or off, a recorder track for a real-time pass, and the procedure's Long tail patch.
- [ax/](../../tools/host-checks/ax/), five Swift tools built by `ax/build.sh` into `build/host-checks/ax/`: `axtree` prints a window's accessibility tree with each element's frame; `axpress` acts on an element found by its title or description (press, increment, set, get); `axact` and `axpoint` act on, or read repeatedly, the element at a screen point; `keypid` sends one key to one process. They read the editor through the accessibility handlers it already has: every control's title and value, the display line's notice.

**A session:**

```sh
tools/host-checks/ax/build.sh                      # once
BRUTALIS_KIND=VST3 tools/host-checks/reaper/run.sh serve &
tools/host-checks/reaper/cmd.sh - <<'LUA'
G.tr, G.fx = L.track_with(nil, "one")
L.put("Filter A Cutoff", select(2, L.get(G.tr, G.fx, "Filter A Cutoff")))
reaper.TrackFX_Show(G.tr, G.fx, 3)                 -- open the editor
LUA
ax=build/host-checks/ax
$ax/axtree "$(pgrep -x REAPER)" Brutalis 3 | grep "Filter A Cutoff"
tools/host-checks/reaper/cmd.sh - <<< 'G.quit = true'
```

For the AU, install the build first ([before you start](#before-you-start), step 3), since REAPER finds an AU only where macOS does, and set `BRUTALIS_KIND=AU`.

**Cautions:**

- **Keep everything REAPER writes under `build/`.** Its plug-in cache, its project files and a plug-in's state chunk hold the identity codes in hex. The helpers never print a chunk or a class ID; a script that reads either must not print it.
- **An accessibility action is an instant gesture.** It can't stand in for a held drag (C4 step 4).
- **Read the accessibility API directly.** System Events (AppleScript, JXA) can return stale values, and it took about a minute to find one element in the editor's tree.
- **A selection is a load the next block takes.** Wait for a block after `TrackFX_SetPresetByIndex` before writing a parameter, or the load overwrites it (`L.select` waits).
- **A fresh instance has drift at 1.5 cents, with its own seed.** Two instances never render alike; set Drift to 0 (MENU > Settings) before comparing a real-time pass with a render (D6).
- **With an evaluation licence, REAPER opens its About window at start.** It doesn't block a script; leave it.
- **Find REAPER's process with `pgrep -x REAPER`.** `pgrep -f` also matches the shells that started it.

## The results

Fill in one table per host from the procedure's codes, with notes by check number under it.

### REAPER

Setup: macOS 27.0.1 in a virtual machine; Apple silicon; REAPER 7.82 (arm64, evaluation licence); commit 58cd4e9, with the line's description fixed ([found while running it](#found-while-running-it-in-reaper)). Run on 2026-12-22. REAPER was scripted (ReaScript, with its own resource folder), and the editor was read and pressed through the macOS accessibility API, so most checks were measured, not looked at ([running REAPER by script](#running-reaper-by-script)). The checks marked **to do** need a hand on the mouse, an ear, or a rebuild; the project owner runs them on this Mac.

| Check | VST3 | AU | | Check | VST3 | AU |
|---|---|---|---|---|---|---|
| A1 scan | ok | ok | | D4 Insert, Delete | differs | differs |
| A2 load, play | ok | ok | | D5 MIDI program change | differs | ok |
| A3 editor while playing | ok | ok | | D6 offline bounce, programs | differs | ok |
| A4 two instances | ok | ok | | E1 reopened | ok | ok |
| A5 rebuilt, same version | to do | to do | | E2 editor open, closed | ok | to do |
| A6 removed while playing | ok | ok | | E3 duplicate | ok | to do |
| B1 bounce's end | differs | differs | | E4 bank file missing | ok | to do |
| B2 freeze | differs | differs | | F1 resizing | ok | to do |
| B3 Init's tail | ok | ok | | F2 popups, 100 % / 150 % | ok | to do |
| C1 default CC | differs | ok | | F3 file chooser | ok | to do |
| C2 learned CC | ok | to do | | F4 drop from Finder | to do | to do |
| C3 program change recorded | ok | ok | | F5 tooltip | to do | to do |
| C4 AmpEnv link | to do | to do | | F6 VoiceOver | to do | to do |
| D1 program menu | ok | ok | | F7 clipboard | n/a | ok |
| D2 host's selection | ok | ok | | F9 editor's CPU | ok | to do |
| D3 names after bank load | differs | differs | | F10 keyboard focus | to do | to do |

Notes:

- **A1.** Listed as "VST3i: Brutalis (Anoesis Audio)" and "AUi: Brutalis (Anoesis Audio)". The VST3 shows 2,305 parameters (the 223 of ours, then JUCE's stand-ins for MIDI CCs) and 512 programs. The AU shows 223 parameters and 512 factory presets, with none chosen (index −1) until one is.
- **A2.** A4 played at 440.1 Hz; a chord's notes all sounded, with no gaps. Init's four-note chord peaks at +9.6 dBFS (REAPER's float path, so no clipping).
- **A3.** The clip recorded with the editor opened and closed ten times is sample for sample the same as one recorded with it closed.
- **A6.** The sound stops within about 45 ms of the track's deletion; no noise; REAPER carries on.
- **B1 (the host's policy).** REAPER doesn't read the plugin's tail. A render stops at its bounds plus REAPER's own tail setting (Render > Tail, off or a fixed length). With a 30 s tail set, the Long tail patch's reverb ends at 18.9–19.4 s, inside the ~20 s the plugin reports.
- **B2 (the host's policy).** Freezing adds a fixed 1 s past the item and cuts the Long tail's reverb at about −6 to −8 dBFS. Freeze can't be told the tail.
- **B3.** Init ends about 3.5 ms after the note off.
- **C1, VST3 (differs; the owner decides).** In Read, REAPER's view of the parameter follows the CC within a tick (mean error 0.045 against the CC's own value, no lag beyond the tick). It **records** the CC's moves in Touch (118 points), Latch and Write **only while the plugin window is open**. With the window closed, no lane is written in any mode; in Write with the lane shown, it writes the lane's own constant value. The wrapper tells the host through `performEdit` alone, from the message thread, with no begin and end (the plugin's design, as in [midi-control.md](../interop/midi-control.md), recommendation 10); REAPER seems to accept such an edit as a touch only while the editor's view exists. On playback (4) the knob follows the recorded lane to 0.7 %, about 0.24 s ahead of the play cursor (REAPER's anticipative FX processing, so not late).
- **C1, AU.** Touch, Latch and Write each record the CC's moves (161 points, error 0.000 against the CC), with the window open or closed and with or without the lane shown.
- **C2, VST3.** With CC 102 learned to Filter A Cutoff, Latch and Write record it exactly (159 points), with the window open. The learn was made through the settings file, not the right-click menu, so the notice "CC 102 now moves Filter A Cutoff" is **to do** by hand, as is the AU's C2.
- **C3, VST3.** AmpEnv A Release locked. Latch and Write record Filter A Cutoff's steps (5 → 6 → 3.5) about 0.15 s after each ▶ press, and write nothing for the locked row, which stays at 0.00.
- **C3, AU.** Part B locked (MENU > Locks), Latch: Filter A Cutoff is recorded 0.5 → 0.6 at 1.91 s and 0.6 → 0.35 at 3.47 s; Filter B Cutoff and AmpEnv B Release (both locked) have no points.
- **C4, both.** (2) In Read, the editor's B Sustain follows A's lane (0, 10, 5, 2). REAPER's view of B differs by format: the VST3's stays at 1.00 (as it should), the AU's follows A (the AU wrapper tells listeners of B's change; that's harmless, since B has no lane). (3) In Latch, B's lane stays empty in both. (4) **to do:** an accessibility action is an instant gesture, not a held drag. One VST3 pass wrote points for B at A's gesture times, but all at B's stale 1.00, so the drag needs a hand to settle it. (5) **to do.**
- **D1.** Both list 512 programs named as the factory bank (Init, Pad, Arp Bass, Effects, Modulation, Everything, then Init to the end).
- **D2.** The host's slot 5 shows "5: Modulation" on the line. Two things a tester might take for faults, both by design ([banks.md](../interop/banks.md#as-built)): choosing the slot that is already current reloads nothing (slots keep their edits), and a host parameter written straight after a selection is overwritten, because the next block takes the load.
- **D3, D4 (the plugin's design; the owner decides).** The editor shows the new names at once. The VST3 host's menu keeps the old names until the next program change, then reads the new ones. The AU host's menu never re-reads them: it keeps the names it read at insertion. This is the documented gap above (no `notifyProgramListChange`; the AU wrapper doesn't send a factory-presets change either). Delete asks no confirmation, as designed.
- **D5, VST3 (the host's policy).** The program change at bar 1 gives slot 11. CC 0 = 1 then the program change at bar 3 stays at slot 11, and with Program Changes off the patch still changes: REAPER turns the MIDI program change into its own program selection for a VST3.
- **D5, AU.** Slot 11 at bar 1, slot 139 at bar 3; with Program Changes off, neither changes. The AU gets the MIDI.
- **D6, VST3 (differs; the owner decides).** In real time, the patch changes about 16 ms after each event. In the offline render it changes **0.2–0.4 s late, and by a different amount in each render** (judged with drift off, so renders are otherwise identical). The selection reaches the plugin through REAPER's own program handling (D5), outside the render's timeline, so the plugin can't place it. Whether that is acceptable, or worth a note in the manual ("render program changes in real time, or use the AU"), is the owner's call.
- **D6, AU.** The offline render and the real-time recording are identical: each change lands at the start of the 512-sample block holding its event (1.9947 s and 4.9920 s).
- **E1.** Both formats: every item back, including the size (1565 × 845 at 125 %), the link, the lock, 442 Hz, the learned CC, and the program number. The VST3's renders 1, 2 and 3 are bit for bit the same; the AU's 1 and 3 are. The "edited" mark was drawn on the line, but a screen reader was told "2: Pad" without it: fixed ([found while running it](#found-while-running-it-in-reaper)).
- **E2, VST3.** Saved with the editor open, and closed: both reopen as E1, render 3 nulls with 1. REAPER reopens the plugin window closed either way.
- **E3, VST3.** The duplicate renders differently (difference signal +10.4 dBFS: its own seed); after reopening, each track renders bit for bit as before.
- **E4, VST3.** After the fix: "Bank not loaded: E4 Test (not found); the project's own slots are kept, the others are Init", in the warning colour with the "!" mark, once; the renamed slot "1: Renamed E4" kept. REAPER's own program name for the slot stays "Init" (D3's staleness).
- **F1, VST3.** MENU > Size 75 %, 150 %, 200 % and 100 %: REAPER's window follows each. 200 % is held to the screen with the aspect kept. 150 % holds on reopening. Dragging the window's edge is **to do**.
- **F2, VST3.** At 150 % the popup of 128 shows four columns of 32 and fits on the screen. The popup, and MENU with a submenu open, close when the plugin window closes. Choosing a program from the popup is **to do**.
- **F3, VST3.** Closing the plugin window while "Load a bank" is open closes the chooser; no crash, and the editor reopens. Choosing a file in the chooser is **to do**.
- **F6, both (partly).** Every control has a title and a value in the accessibility tree, and the display line its notice text. Hearing it with VoiceOver is **to do**.
- **F7, AU.** Copy puts the preset on the clipboard as XML text; Paste works in another instance and back from the text. REAPER loads AUs in its own process (not sandboxed), so this doesn't test a sandboxed host.
- **F9, VST3.** Pad, REAPER's process, as a share of one core in this virtual machine: at rest 8.0 % with the window closed, 8.8 % open; a held chord 59.6 % closed, 62.5 % open; eight lanes moving 100.7 % closed, 114.2 % open. So the editor adds about 0.8 % at rest and about 13.5 % with eight lanes moving, against the window report's 0.7 % at rest, 8 % with four rows and 12 % with every row ([platforms-and-window.md](platforms-and-window.md), table 8). Figures from a virtual machine are relative only.

### Logic Pro

Run by the project owner on another Mac ([the brief](remote-host-checks.md)). Setup: macOS 27.2.1; Mac Studio (M1 Ultra, Mac13,2); Logic Pro 12.4; I/O buffer 128, process buffer range Medium; commit — (not recorded).

| Check | AU | | Check | AU |
|---|---|---|---|---|
| A1 scan | | | D4 Insert, Delete | |
| A2 load, play | fail | | D5 MIDI program change | |
| A3 editor while playing | | | D6 offline bounce, programs | |
| A4 two instances | | | E1 reopened | |
| A5 rebuilt, same version | | | E2 editor open, closed | |
| A6 removed while playing | | | E3 duplicate | |
| B1 bounce's end | | | E4 bank file missing | |
| B2 freeze | | | F1 resizing | |
| B3 Init's tail | | | F2 popups, 100 % / 150 % | |
| C1 default CC | | | F3 file chooser | |
| C2 learned CC | | | F4 drop from Finder | |
| C3 program change recorded | | | F5 tooltip | |
| C4 AmpEnv link | | | F6 VoiceOver | |
| D1 program menu | | | F7 clipboard | |
| D2 host's selection | | | F9 editor's CPU | |
| D3 names after bank load | | | F10 keyboard focus | |

Notes:

- **A2, fail (2026-12-24): the factory Pad overloads Logic at a 128-sample buffer.** Playing the Pad patch with several notes sounding, Logic stopped with "System Overload" (two tracks, Pad and Arp Bass) and with "Error while trying to synchronize Audio and MIDI. Sample Rate 18,196 recognized" (the Pad track alone). It repeats wherever several notes sound. Logic's CPU meter showed little load. A 10 s spindump taken while it happened showed:
  - **Logic 12.4 runs Brutalis out of process**, in Apple's `AUHostingServiceXPC_arrow`, not in Logic. Logic's meter counts only Logic's own threads, which is why it showed little: Logic's audio thread used 0.13 s of CPU in the 10 s.
  - **The thread rendering Brutalis (`AUOOPRenderingServer`) used 6.65 s of CPU in the 10 s** (66% of a core at 3.1 GHz). It was rendering in 613 of 1,001 samples and waiting for Logic in the other 388, never on a lock.
  - **82% of its rendering was the ladder filter's Newton solve** (505 of 613 samples in `LadderSolver::solveByNewton`), 14% the oscillators.

  So the plugin ran out of CPU at the 128-sample deadline (2.9 ms a render, less the trip between processes). It wasn't blocking. The same patch rendered through the AU by a scratch host at 44.1 kHz in blocks of 128 on the development machine took 45% of each block's time with eight notes sounding, and never overran. The cost is the Pad's, recorded in [engine-baselines.md](../performance/engine-baselines.md). **Response:** the project owner brought Phase 3's first item forward (2026-12-24; [filter-simd.md](../performance/filter-simd.md)), over a lighter factory Pad or a 1× real-time default. A2 runs again on that work's build.

### Ableton Live

Run by the tester on another Mac ([the brief](remote-host-checks.md)). Setup: macOS —; Mac —; Live —; commit —.

| Check | VST3 | AU | | Check | VST3 | AU |
|---|---|---|---|---|---|---|
| A1 scan | | | | D4 Insert, Delete | | |
| A2 load, play | | | | D5 MIDI program change | | |
| A3 editor while playing | | | | D6 offline bounce, programs | | |
| A4 two instances | | | | E1 reopened | | |
| A5 rebuilt, same version | | | | E2 editor open, closed | | |
| A6 removed while playing | | | | E3 duplicate | | |
| B1 bounce's end | | | | E4 bank file missing | | |
| B2 freeze | | | | F1 resizing | | |
| B3 Init's tail | | | | F2 popups, 100 % / 150 % | | |
| C1 default CC | | | | F3 file chooser | | |
| C2 learned CC | | | | F4 drop from Finder | | |
| C3 program change recorded | | | | F5 tooltip | | |
| C4 AmpEnv link | | | | F6 VoiceOver | | |
| C5 lane taken over | | | | F7 clipboard | n/a | |
| D1 program menu | | | | F9 editor's CPU | | |
| D2 host's selection | | | | F10 keyboard focus | | |
| D3 names after bank load | | | | | | |

Notes: none yet.

### The Standalone and the laptop

Run by the tester on another Mac ([the brief](remote-host-checks.md)). Setup: macOS —; Mac —; commit —.

| Check | Result |
|---|---|
| G1 launch and settings | |
| G2 keyboard against a host's MIDI | |
| G3 quitting | |
| F8 13" laptop at 100 % (host: —) | |

Notes: none yet.

## Not yet seen

No Windows or Linux host is checked by hand (the project owner's scope, 2026-12-14). Version CI builds every format on both and runs every test and pluginval there, but these remain unseen, and are recorded as such:

- **Windows at 125 % and 150 % display scaling**, and the editor's size at each ([resizing.md](../gui/resizing.md#what-this-pushes-on)).
- **A plug-in window on Windows:** its popups and menus over a host's floating window ([browser.md](../gui/browser.md#what-this-pushes-on)).
- **File managers other than Finder:** a file dropped from Explorer or from a Linux file manager.
- **Cubase and Bitwig:** their program menus, what they do with a MIDI program change, and whether they re-read program names after Insert and Delete ([program-change.md](../interop/program-change.md#what-this-pushes-on), [preset-actions.md](../interop/preset-actions.md#what-this-pushes-on)).

## What a check by hand can't see

- **The thread a host restores on.** A restore allocates and takes 1.6–2.0 ms ([validators-and-state.md](validators-and-state.md), recommendation 6). VST3 forbids a restore on the audio thread and no known host does it, but nothing on the screen shows which thread a host uses. Seeing it would take an instrumented build, which this procedure doesn't use.
- **How late a lane is to the sample.** C1–C4 record whether a lane is written and roughly how late it starts. The plugin's side of that (up to a 33 ms tick) is measured in the interop tests.
- **The render factor in a bounce.** That a bounce reaches the render oversampling setting is checked through both formats by `contract:VST3` and `contract:AU` ([host-contract.md](host-contract.md#the-contract-hosts)). It isn't audible enough to check by ear.

## Found while writing the procedure

Each check's "should" was read against the code as built. One didn't hold, and it is fixed:

- **A restore that found its bank file missing told no one.** The decided behaviour ([banks.md](../interop/banks.md#recommendations), recommendation 6) restores the session's slots over a bank of Init presets under the saved name, "reported". The processor did that, and recorded the report (`PluginProcessor::lastBankLoad()`: not found, error "missing"). But the editor turned a report into a notice only after a load it had started itself, and nothing else read `lastBankLoad()`. So a user who reopened a project whose bank file had moved saw the bank's saved name and wasn't told that every slot the session didn't hold was now Init. A new instance whose default bank was missing (the factory bank opened instead, "reported" by the same decision's recommendation 9) had the same gap.

  **Fixed (2026-12-22, the project owner's request).** The processor keeps the news of a bank it opened without the editor asking: a session restore's, or a new instance's default bank (`PluginProcessor::BankNews`: the report, the file's name, which of the two). `takeBankNews()` gives it once, and only while no bank has been loaded, restored or saved since. At each tick the editor takes it and, if it went wrong, shows it on the display line as a warning (`bankNewsNotice()` in [browser.cpp](../../plugin/source/browser.cpp)):
  - a session's bank not read: "Bank not loaded: Gone (not found); the project's own slots are kept, the others are Init";
  - a default bank not read: "Default bank not loaded: Mine (not found); the factory bank is open instead";
  - a bank read with damaged slots, or from a newer Brutalis: the load's own notice;
  - a bank read cleanly, or none named: nothing.

  So the editor opened after a restore tells it at its first tick, and an editor open during a restore at its next. An editor opened later says nothing more. Tests in [browser_test.cpp](../../tests/plugin/browser_test.cpp): the text of each case; a session's bank gone, told once to an editor opened after the restore and to one open during it; a clean restore and a stale one (a bank loaded since) saying nothing; a new instance's default bank gone. They failed against inert stubs (`takeBankNews()` and `bankNewsNotice()` returning nothing). Three deliberate breaks were each caught: stale news told, news never taken, a clean read told.

## Found while running it in REAPER

One difference was the plugin's, and it is fixed:

- **An editor opened on an edited patch didn't tell a screen reader it was edited.** The browser line's name tile draws the "edited" mark, and its accessible description ("2: Pad, edited") was set from each change after the line was built, but the line's constructor set it from the title alone. So after a project reopened with an edited patch (E1), the line looked right while VoiceOver read "2: Pad". Seen through the accessibility tree in both formats.

  **Fixed (2026-12-22).** One function, `spokenTitle()` in [browser.cpp](../../plugin/source/browser.cpp), gives the description from the line's first state and from every change after it. Test in [browser_test.cpp](../../tests/plugin/browser_test.cpp): "an editor opened on an edited patch says so to a screen reader" restores an edited session into a new instance, opens the editor, and reads the description before and after a tick. It failed before the fix ("2: Pad"), and a deliberate break (the constructor back on the title alone) was caught.

The procedure itself had one error: it gave a new instance's drift as 0 (step 5 of [before you start](#before-you-start)). The default is 1.5 cents, with each instance's own seed.

The other differences are the host's policy (B1, B2, D5's VST3) or the plugin's design as documented (D3, D4), and two are left to the project owner:

1. **C1, VST3: a CC's moves are recorded only while the plugin window is open.** The AU records them either way. A fix would have to change how the wrapper tells the host of a value the plugin moved (with a gesture around it), which [midi-control.md](../interop/midi-control.md), recommendation 10, decided against.
2. **D6, VST3: an offline render places a program change 0.2–0.4 s late, differently each time.** REAPER makes its own selection of a VST3's program, which the plugin can't place in the render. The AU is exact.

## What happens next

1. The project owner runs what is left in REAPER. The tester runs [the brief](remote-host-checks.md) in Logic Pro, Live and the Standalone. Each reports, by check number, what each host did.
2. The results go into the tables above, each difference with a note: the host's policy (recorded, no change), or the plugin's (a fix).
3. Each fix is built test first where a test can reach it (the probe hosts, the `window` tests, or the headless editor tests), with the test run against a deliberate break to prove it can fail. Its check is then run again in every host where it failed: in REAPER here, and by the tester, at the fix's commit, elsewhere.
4. The task is done when every check is ok, n/a, or a difference recorded as the host's.

## References

- Steinberg, [VST 3 Developer Portal: Parameters and Automation](https://steinbergmedia.github.io/vst3_dev_portal/pages/Technical+Documentation/Parameters+Automation/Index.html).
- Apple, [Audio Unit Programming Guide](https://developer.apple.com/library/archive/documentation/MusicAudio/Conceptual/AudioUnitProgrammingGuide/).
- Cockos, [REAPER User Guide](https://www.reaper.fm/userguide.php): automation modes, rendering, freezing, plug-in settings.
- Apple, [Logic Pro User Guide](https://support.apple.com/guide/logicpro/welcome/mac): automation modes, bouncing, the Plug-in Manager.
- Ableton, [Live Reference Manual](https://www.ableton.com/en/manual/welcome-to-live/): automation and Re-Enable Automation, Freeze, plug-in settings.
- The hand-offs this task absorbs: [PLAN.md](../../PLAN.md), M1.12 task 4.
