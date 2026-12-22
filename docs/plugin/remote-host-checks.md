# Host checks on another Mac: the tester's brief

This page is for **the tester**: the person who runs Brutalis's host checks in Logic Pro, Ableton Live and the Standalone, on their own Mac, and reports back. Brutalis is a software synthesizer plug-in (VST3 and Audio Unit) by Anoesis Audio.

**Why there is a second Mac.** The development Mac tests only one DAW, REAPER (the project owner's decision, 2026-12-22). Every other host is checked by you, on a Mac with those hosts installed. You build Brutalis from its source, install it, run the numbered checks in [host-checks.md](host-checks.md), and send back what each host did, check by check. The development side records your results, fixes what fails, and may ask you to run a check again.

You don't need to know C++ or how the plug-in works. You need to be comfortable in Logic Pro and Live, and able to paste commands into Terminal.

## What you need

- **A Mac**, Apple silicon or Intel, with a recent macOS.
- **Logic Pro** and **Ableton Live 12**. Free trials of both are enough. Any Live 12 edition works, as long as it hosts plug-ins.
- **For check F8 only:** a 13" laptop. If your Mac isn't one, mark F8 as n/a.
- **Optional:** a MIDI keyboard. The hosts' on-screen keyboards work instead.
- **Tools to build Brutalis**, installed once:
  - Xcode's command-line tools: `xcode-select --install`
  - CMake 3.25 or newer, Ninja and git. With Homebrew: `brew install cmake ninja git`
- **Access to the repository.** The project owner gives you access and tells you which commit or tag to build.
- **A network connection** the first time you configure the build. It downloads two validator tools.

## 1. Build Brutalis

In Terminal, in a folder of your choice:

```sh
git clone --recurse-submodules <the repository's URL> brutalis
cd brutalis
git checkout <the commit or tag the project owner named>
git submodule update --init --recursive
cmake --preset relwithdebinfo
cmake --build --preset relwithdebinfo --target brutalis_All
```

The build takes a while the first time. It produces the VST3, the AU and the Standalone app for your Mac's architecture.

**What to expect:**

- **The build uses placeholder identity codes.** That is deliberate: the real ones are kept off the repository. Hosts see the plug-in as "Brutalis" by "Anoesis Audio" all the same.
- **A project saved with your build opens only with your build**, because of those codes. That's fine for these checks.
- **If a host runs under Rosetta** (Intel code on Apple silicon), it won't find this build. Run the host natively, or ask the project owner.

## 2. Install it

From the `brutalis` folder:

```sh
out=build/relwithdebinfo/plugin/brutalis_artefacts/RelWithDebInfo
rm -rf ~/Library/Audio/Plug-Ins/VST3/Brutalis.vst3 ~/Library/Audio/Plug-Ins/Components/Brutalis.component
cp -R "$out/VST3/Brutalis.vst3" ~/Library/Audio/Plug-Ins/VST3/
cp -R "$out/AU/Brutalis.component" ~/Library/Audio/Plug-Ins/Components/
killall -9 AudioComponentRegistrar 2>/dev/null; auval -a > /dev/null
```

This installs the build for your user only, replacing any Brutalis already there. The last line makes macOS read the Components folder again. The Standalone app stays where it was built, in `$out/Standalone/Brutalis.app`.

**To build a newer commit** (when asked to run a check again after a fix): `git fetch`, `git checkout <the new commit>`, `git submodule update --init --recursive`, run the build command again, then the install commands.

**To uninstall** when you're finished: run the `rm -rf` line, then the last line.

## 3. Get ready

Read these parts of [host-checks.md](host-checks.md) first:

- **[Writing a check for someone else to run](host-checks.md#writing-a-check-for-someone-else-to-run):** how each check is laid out.
- **[Before you start](host-checks.md#before-you-start), steps 4–6 only:** keeping a log, the settings to start from, and the three patches the checks use (Init, Long tail, Pad). Steps 2 and 3 are this page's sections 1 and 2.
- **[The result codes](host-checks.md#the-result-codes):** ok, differs, fail, n/a, to do.

Skip everything about REAPER, including [Running REAPER by script](host-checks.md#running-reaper-by-script). REAPER is checked on the development Mac.

## 4. What to run, in this order

| Order | Host and format | Checks | Not run there |
|---|---|---|---|
| 1 | **Logic Pro**, AU | A1–A6, B1–B3, C1–C4, D1–D6, E1–E4, F1–F7, F9, F10 | C5 (Live only) |
| 2 | **Ableton Live**, VST3 | A1–A6, B1–B3, C1–C5, D1–D6, E1–E4, F1–F6, F9, F10 | F7 (AU only) |
| 3 | **Ableton Live**, AU | A1–A6, B1–B3, C1–C5, D1–D6, E1–E4, F1–F7, F9, F10 | |
| 4 | **The Standalone**, and the laptop | G1–G3; F8 in any one host | |

Run each section from A to F in order: later checks reuse earlier setups (E1 uses C2's learned CC, for example). In Live, switch each format on first (Settings > Plug-Ins: the VST3 system folders, and Audio Units; Brutalis is a version 2 Audio Unit) and rescan. Then run the whole list in one format before starting the other, so you never mix them up in one project.

If you check GarageBand as well (F7 mentions it), report it as its own host.

### Where the procedure names REAPER

A few steps were written with REAPER in mind. Do these instead:

- **Nulling two renders (E1 step 5, E3 step 3).** Do it in the host you're checking. Import the two files onto two audio tracks, both starting at the same point. Invert the polarity of one:
  - in Logic, insert the Gain plug-in and turn on its phase invert for both channels;
  - in Live, insert Utility and turn on its Ø buttons for both channels.

  Play both, and read the peak on the master. A peak of −∞, or below −120 dBFS, means they null.
- **G2 (the Standalone's keyboard against a host's MIDI).** Send the held chord from Logic or Live, not REAPER. Logic: an External MIDI track whose output is the IAC Driver bus. Live: a MIDI track with MIDI To set to the IAC Driver.
- **F10 (keyboard focus).** Ignore the REAPER-only retry. If keys go to Logic or Live, record which keys and what the host did.
- **Measuring a file's length (B1, B3).** Use the host's waveform view, or any audio editor. Record seconds after the note's end.

If a menu or button in your host version doesn't match the step, do the nearest equivalent and say what you did.

## 5. When something goes wrong

- **Record it and carry on.** A difference isn't yours to explain. Write what you saw, then go to the next check.
- **For anything that differs or fails, record:** the check number and format, what should have happened, what happened, whether it repeats when you try again, and a screenshot if it shows on screen.
- **If a host crashes,** send the crash report: open Console, go to Crash Reports, and pick the newest report named after the host. A host that hangs: force-quit it and record that it hung, at which step.
- **If the build or install fails,** send the last 30 lines of Terminal's output and stop there. Don't change any code to work around it.

## 6. Report back

Send a report after each host, or one for all of them. Partial reports are welcome. Send it to the project owner directly, by email or a message, not as a GitHub issue. Use this layout:

```text
Brutalis host checks: report
Date:
Mac: (model; Apple silicon or Intel; screen size)
macOS: (version)
Commit built: (output of: git log -1 --format=%h)
Host: (Logic Pro 11.x / Ableton Live 12.x and edition / the Standalone)
Format: (AU / VST3 / -)

A1: ok
A2: ok
A3: differs. The sound dropped out for about half a second on the 4th open.
    Repeats: yes, 2 times in 3.
...
F8: n/a (not a laptop)

Not run, and why:
Files attached: (screenshots, renders, crash reports, each named by check number)
```

Give one line per check, with its result code. Add indented notes under any check that isn't ok, and under any check whose "Should" asks you to record something (B1's lengths, C1–C3's lanes, D1's menu, D5's slot numbers, F9's four CPU figures, F7's sandbox). A check whose "Should" asks you to record something is ok when you've recorded it, whatever the host did.

**Keep it private.** Send logs, project files, renders and screenshots only to the project owner. Never upload the build anywhere or pass it to anyone: the project publishes source only.

## 7. What happens with your report

1. Your results go into the host's table in [host-checks.md](host-checks.md#the-results), with your notes by check number.
2. Each difference is read on the development side. It is either the host's own policy (recorded, nothing to fix) or the plug-in's (a fix).
3. A fix is made and tested on the development side. You then get a commit to build and the check numbers to run again in each host where they failed.
4. Your part is done when every check you ran is ok, n/a, or a difference recorded as the host's policy.
