# MIDI program change and bank select

M1.10 task 3: what a MIDI program change selects, how a bank select picks the sub-bank, and how a message that arrives on the audio thread becomes a load. This page covers:

- **Theory:** what program change and bank select are in MIDI 1.0, and the ways hosts deliver them; why a program change can't simply be loaded where it arrives; three ways to hand it over, and what each costs in a live performance and in an offline render.
- **The evidence:** Sylenth1's manual, its support pages, the developer's forum answers and the changelog; what JUCE 9.0.5's VST3 and AU wrappers do with a program change and a bank select.
- **The prototype:** a reader of program changes, bank selects and the learned program and bank CCs under each candidate rule, a lock-free mailbox, and a router in front of task 2's processor with two hand-offs.
- **What it measured**, **the recommendations** for the project owner (four of them choices), the decision, **what was built**, and what this pushes on.

**Status:** done (2026-12-11). Stage 1 gathered the evidence, the project owner chose every recommendation the same day ([the decision](#the-project-owners-decision-2026-12-11)), and stage 2 built it ([as built](#as-built)).

## Theory

### Program change and bank select

A MIDI 1.0 **program change** is two bytes: a status byte with the channel (1–16) and a program number (0–127). It has no bank, so on its own it can reach 128 programs.

**Bank select** is two control changes: **CC 0** (the bank's MSB) and **CC 32** (its LSB), together a 14-bit bank number. The specification says a bank select takes effect at the **next program change**, not by itself, and that a new MSB resets the LSB. In practice instruments read it in different ways. Some use CC 0 alone, some CC 32 alone, some both, and their MIDI implementation charts say which.

Brutalis's bank has 4 sub-banks of 128 slots. So the 128 programs a program change can reach fit one sub-bank exactly, and bank select only has to name one of four.

### How a plugin receives them

A plugin doesn't see the MIDI cable. It sees what its host and the plugin format pass on:

- **As MIDI in the block.** An AU receives every MIDI message with its sample offset. A VST3 plugin's MIDI CCs arrive as hidden parameters, which JUCE turns back into CC messages at their offsets. VST3 defines no program-change input event, but a host may still send one as a legacy MIDI event.
- **As the host's own program selection.** A host that knows the plugin's program list (task 2's 512 programs) may turn a program change into a selection: a VST3 host sets the program-change parameter, and an AU host sets the present preset. The plugin then sees `setCurrentProgram(n)`, not MIDI.

Which path a host takes is the host's choice. The second path gives program n of the whole list, so only the first 128 of 512 are reachable, with no bank select.

### Why the audio thread can't just load it

A MIDI program change arrives in `processBlock()`, on the audio thread. A selection in task 2's processor (`selectProgram()`) does five things: it keeps the edit in the slot it leaves, finds the slot's preset, resolves it over the locks, posts it as one `load()`, and tells the host. It takes two mutexes, copies vectors, and calls `updateHostDisplay()`. None of that is allowed on the audio thread. So something has to cross, and there are three ways:

- **Post it, and let the message thread's timer select.** The audio thread writes the request into a lock-free box. The processor's 30 Hz timer takes it and calls `selectProgram()`. The load then lands at the next block. The delay is up to one tick of *wall-clock* time.
- **Ask the message thread at once.** JUCE's `AsyncUpdater::triggerAsyncUpdate()` or `MessageManager::callAsync()` would wake the message thread sooner than the next tick. JUCE's own documentation warns against `triggerAsyncUpdate()` on a real-time thread, because it posts to the system's message queue, which may block. `callAsync()` also allocates. Both are ruled out.
- **Select on the audio thread itself, from state prepared for it.** If the bank's patches and the locks are kept where the audio thread can read them without a lock, the audio thread can resolve the slot's patch into a preallocated load and apply it before the block, as it already applies a posted load. The message thread is told afterwards and does the rest: it stores the kept edit, sets the current slot, and tells the host.

The difference that matters is **offline rendering**. A host that bounces a project runs blocks faster than real time, often many times faster, while the message thread's timer still ticks in wall-clock time. A delay of one tick, 33 ms in a live performance, is then 33 ms × the render's speed *of audio*. A program change in a MIDI clip then lands in the wrong place in the bounce. Only the third way lands in the same place at every speed.

### Notes held across a change

A synth can do three things with the notes it is playing when the program changes:

- **Keep them**, so they continue with the new patch;
- **release them**, so they decay under the new patch's release;
- **finish them with the old patch**, which needs two patches at once.

Brutalis has one engine and one patch, so the choice is between the first two.

## The evidence

### Sylenth1

From the manual (v2.5, p. 11): one of four ways to change the program is MIDI program change, and "you can only select the first 128 programs this way."

From LennarDigital's troubleshooting pages for macOS and Windows (read 2026-12-11), under "Sylenth1 keeps changing to another preset":
- "Sylenth1 responds to MIDI Program Change and Bank Select messages, which are used to switch the preset to a certain number."
- For Ableton Live: "make sure the Pgm, Bank and Sub fields in your MIDI clip are all set to None."
- To disable this: open `Settings.xml` in the data folder's `Config`, and "Change the "programchanges" value in the MIDI section to "0" and restart Sylenth1."

From the developer on KVR:
- **2020-03-03** ([t=522470](https://www.kvraudio.com/forum/viewtopic.php?p=7352926)). A user asked for "lsb msb bank change, so we can switch 4 banks (4x128) via midi cc". Lennard answered:
  - "This is already available, just make sure to use the latest version of Sylenth1."
  - "If it doesn't already work out of the box, then right-click the bank numbers (1 to 4) and select "Midi Learn"."
  - "Then use MSB (=CC0) on your midi controller and the link will be made."
  - "(You don't need LSB as there are only 4 banks.)"

  The user replied: "works now".
- **2025-06-29** ([t=621425](https://www.kvraudio.com/forum/viewtopic.php?t=621425)). Lennard:
  - "Sylenth1 responds to standard ProgramChange midi messages and CC0 to change the sub-banks."
  - "you can also use any other midi controller, just right-click the preset name on the LCD screen and select 'Midi Learn' to link it."
  - "Same goes for the sub-bank numbers and left-right arrows."

From a user in 2009 ([t=271876](https://www.kvraudio.com/forum/viewtopic.php?t=271876), Live 8): several instances "all reset to ARP presets at the beginning of the soundbank" at each play, because a third-party MIDI file held program changes. A reply said the same can be used "to change to different sylenth presets and banks on each clip when it plays."

From the changelog ([whatsnew.php](https://lennardigital.com/sylenth1/whatsnew.php)), every line on the subject:

| Version | Line |
|---|---|
| v3.010 (2016) | "Midi Bank Select bug fixed." |
| v3.063 (2019) | "Added Midi learn for bank- and program selection." |
| v3.064 (2019) | "Midi bank select bug fixed." |
| v3.075 (2026) | "Fixes preset change hangs in Reason VST3." |
| v3.077 (2026) | "Added MIDI bankselect (CC0) option." |

What they add up to:

- **Program change and bank select have been answered since at least 2016**, behind one per-user switch, `programchanges`. It is in the same `<MIDI>` element as `controlchanges` and `pitchbend` (inventory §17, MC1–MC9).
- **CC 0's value names the sub-bank directly**, and CC 32 isn't needed. This is the developer's description in 2020 and 2025. A bank select by CC 0 then has a switch of its own in v3.077, which no source describes.
- **The program, the sub-bank buttons and the arrows can each be learned to a CC** (v3.063). Only the first two are targets in our map (M1.9 task 5).
- **Nothing says which channel is read**, whether a bank select alone changes anything, what happens to notes held across a change, or how a learned bank CC's 128 values map onto four sub-banks.
- **The manual's "first 128"** predates the bank select fixes. In v3, with bank select, all 512 can be reached.

Inventory §11 now holds these, with PC1–PC7.

### JUCE 9.0.5

Read in `external/JUCE` (tag 9.0.5):

| | What it does |
|---|---|
| **AU** (`juce_audio_plugin_client_AU_1.mm`) | `HandleMIDIEvent()` is overridden, so the SDK's own `HandleProgramChange()` is never reached. Every MIDI message, program change included, goes into the block's `MidiBuffer` at its sample (three bytes added; `MidiBuffer` keeps a program change's two). An AU host may instead set `kAudioUnitProperty_PresentPreset`, which calls `setCurrentProgram()` on the host's thread (task 2). |
| **VST3 input events** (`juce_VST3Common.h`, `toMidiMessage()`) | A `kLegacyMIDICCOutEvent` with `kCtrlProgramChange` (130) becomes `MidiMessage::programChange()` at its offset. The SDK documents that event as "reserved for generating MIDI CC as output", but JUCE reads it on input. **JUCE's own VST3 hosting sends a program change exactly this way**, so pluginval and a JUCE-based host deliver it as MIDI in the block. |
| **VST3 CCs** (`JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS`, on) | CC 0 and CC 32, like every CC 0–127 on every channel, are hidden parameters. Each point of their queues becomes a CC message at its offset. So a bank select reaches the block as MIDI, in order with the program change. `midiControllerToParameter` has room for controller numbers 0–129 only. Program change (130) isn't one of them, so a host can't map it to a parameter through `IMidiMapping`. |
| **VST3 program parameter** | A host that sets it on the controller reaches `setCurrentProgram()` on the message thread (task 2). A value for it in `process()` only sets JUCE's owned `AudioParameterInt`, and nothing reaches the processor. |
| **`processBlock()`** | Brutalis's processor forwards a program change to the engine, which ignores it (`MidiKind::programChange`, "M1.10's"). CC 0 and CC 32 go through the CC map (neither is mapped by default) and on to the engine, which ignores them too. |
| **`AsyncUpdater::triggerAsyncUpdate()`** | Documented as thread-safe but not for a real-time thread: it "involves posting a message to the system queue, which means it may block". |

### The plugin as built

- `selectProgram(slot)` keeps the edit in the current slot, then loads the slot's preset, with part A winning, as one `load()`, and tells the host with `withProgramChanged`. It returns false for the slot already playing. It takes `programAccess` and `lockAccess`, and is for the message thread ([banks.md](banks.md#as-built)).
- `setCurrentProgram()` is the host's own selection, and the host isn't told.
- `learnedProgram()` and `learnedBank()` keep the last value of a CC learned to the program or the bank (M1.9 task 5). Nothing reads them yet.
- The processor's timer ticks at 30 Hz. It applies a load no block has taken after two ticks, for a host that isn't running the audio (M1.9 task 6).

## The prototype

**The reader** ([tests/interop/program_change_candidates.hpp](../../tests/interop/program_change_candidates.hpp)) is generic over any number of sub-banks and slots, and uses no MIDI library. On the audio thread it reads each program change, bank select and learned CC in order, and gives one request per block, the last. A request is a program number, plus the sub-bank a bank select chose, if any. Its options are the candidates:

| Option | Candidates |
|---|---|
| **What a program change selects** (`Selects`) | program n of the first sub-bank (the manual's "first 128"); of the current sub-bank; of the sub-bank bank select chose, else the current one |
| **Bank select** (`BankCcs`) | not read; CC 0's value as the sub-bank (the developer's); CC 0's value, or CC 32's while CC 0 is 0; CC 0 × 128 + CC 32 as one bank number (MIDI 1.0). A new CC 0 resets CC 32. A sub-bank past the fourth chooses nothing, and the last choice stands. |
| **A learned bank CC** (`LearnedBank`) | its value as the sub-bank (as CC 0's); its 128 values in four equal bins (a fader, M1.9 task 5's rule for menus) |
| **The channel** | every channel; one channel |
| **The switch** | on; off, which reads nothing and takes nothing |

**The mailbox** is one 32-bit atomic word: a request posted replaces one not yet taken. **`slotOf()`** turns a request into a slot, given the slot playing.

**On Brutalis** ([tests/plugin/program_change_router.hpp](../../tests/plugin/program_change_router.hpp)), a router sits in front of task 2's processor, unchanged. It reads each block's MIDI before the processor does, and the CCs the user's map gives the program and the bank. A selection is task 2's `selectProgram()`. There are two hand-offs:
- **timer:** the block's last request goes into the mailbox, and the message thread's tick takes it and selects;
- **before the block:** the router selects on the audio thread, before the block, so the load lands at the start of the event's own block. As written this is **not real-time safe** (`selectProgram()` locks). It measures the earliest a load can land, which a real-time-safe version (recommendation 6) would match.

**The tests:**

[program_change_candidates_test.cpp](../../tests/interop/program_change_candidates_test.cpp) (`[interop][program-change]`, 8 cases, a toy bank of 3 × 5):
- each rule's slot;
- each reading of bank select over eight sequences;
- which CCs each reading consumes;
- a request carrying the sub-bank chosen before it, the choice standing afterwards;
- the block's last request;
- the channel and the switch;
- the learned CCs, index and bins;
- the mailbox across two threads, the last request never lost.

[program_change_candidates_test.cpp](../../tests/plugin/program_change_candidates_test.cpp) (`[plugin][program-change]`, 12 cases):
- **as built, a program change does nothing**;
- program n of the sub-bank CC 0 chose, through the timer, the load at the block after the tick;
- the three rules on Brutalis's bank;
- **before the block, the load in the event's own block**;
- five program changes across three blocks before one tick: one selection, the last; the edit kept in the slot left, and no slot between touched;
- **a host that runs no message thread**: the timer never selects, and before-the-block does;
- the host told once per selection, and not for the program already playing;
- notes held across a change;
- the switch off;
- a channel of its own;
- the learned program and bank CCs;
- **3,000 blocks with program changes, bank selects and notes on one thread while another ticks** (`tsan`), ending on the last program asked for.

The report ([program_change_report.cpp](../../tests/plugin/program_change_report.cpp), hidden, `[program-change-report]`, relwithdebinfo) prints tables 1 to 4.

## What it measured

### Table 1: from a program change to the block that plays the new patch (ms; 40 changes at random samples, 48 kHz)

The host's blocks run at the given speed, and the message thread ticks at 30 Hz of wall-clock time. A negative delay is a load that lands before the event's sample, at the start of its block.

| Hand-off | Block | Speed | Changes landed | Earliest | Median | Latest |
|---|---|---|---|---|---|---|
| timer (30 Hz) | 64 | real time | 40 of 40 | 0.06 | 16.33 | 33.04 |
| timer (30 Hz) | 64 | 10× | 40 of 40 | 12.62 | 206.27 | 329.96 |
| timer (30 Hz) | 64 | 100× | 40 of 40 | 46.42 | 2034.08 | 3322.98 |
| timer (30 Hz) | 512 | real time | 40 of 40 | 0.48 | 21.10 | 36.81 |
| timer (30 Hz) | 512 | 10× | 40 of 40 | 1.96 | 202.42 | 320.02 |
| timer (30 Hz) | 512 | 100× | 40 of 40 | 50.42 | 2038.08 | 3332.31 |
| before the block | 64 | real time | 40 of 40 | −1.29 | −0.71 | −0.04 |
| before the block | 64 | 10× | 40 of 40 | −1.31 | −0.67 | −0.08 |
| before the block | 64 | 100× | 40 of 40 | −1.31 | −0.67 | −0.08 |
| before the block | 512 | real time | 40 of 40 | −10.50 | −5.98 | −0.23 |
| before the block | 512 | 10× | 40 of 40 | −10.65 | −6.19 | −0.08 |
| before the block | 512 | 100× | 40 of 40 | −10.60 | −7.02 | −0.25 |

- **Through the timer, a program change lands up to 33 ms late in real time** (37 ms at blocks of 512). The median is 16 ms, half a tick. That is audible on a change placed right before a note, but tolerable in a live performance.
- **In an offline render it lands up to the tick × the speed late.** At 10× that is 330 ms of audio, and at 100× 3.3 s. The same project bounces differently at different speeds, and differently from how it plays. A host whose message thread is blocked during a render never applies it at all (the next case).
- **Before the block, a change lands at the start of its own block at every speed**: up to one block early (1.3 ms at 64, 10.7 ms at 512), never late.

### Table 2: a chord held across a program change (one block of 64 at 48 kHz)

Four notes are held at slot 1 (the init patch). The program change selects slot 0, the init patch with Osc A1 an octave up and Filter A's cutoff lower. A click shows as a step larger than both patches' own largest steps.

| Case | Largest step, 50 ms before (dBFS) | Largest step, 2 ms after (dBFS) | Largest step, 50–100 ms after (dBFS) | Level 50–100 ms after (dBFS RMS) | Notes held after |
|---|---|---|---|---|---|
| no change (the program playing) | −7.8 | −9.2 | −6.9 | −1.4 | 4 |
| the notes kept (as built) | −7.8 | −16.5 | −22.2 | −10.9 | 4 |
| the notes released at the change | −7.8 | **−0.8** | −inf | −inf | 0 |

- **Kept, the notes continue with the new patch with no click.** The largest step after the change (−16.5 dBFS) is below the old patch's own (−7.8). The load sets the engine at once, and the voices' oscillators and envelopes carry on.
- **Released at the change, they click.** The step is 7 dB above anything either patch makes, because the init patch's release is short. Releasing would need a fade of its own to be clean.

### Table 3: the sub-bank each reading of bank select chooses (1–4; none: the last choice stands)

| Messages | CC 0 only | CC 0, else CC 32 | 14-bit |
|---|---|---|---|
| CC 0 = 1 | 2 | 2 | none |
| CC 32 = 2 | none | 3 | 3 |
| CC 0 = 0, CC 32 = 2 | 1 | 3 | 3 |
| CC 0 = 2, CC 32 = 0 | 3 | 3 | none |
| CC 0 = 3, CC 32 = 3 | 4 | 4 | none |
| CC 32 = 2, CC 0 = 0 | 1 | 1 | 1 |
| CC 0 = 4 | none | none | none |
| CC 0 = 127 | none | none | none |

- **The strict 14-bit reading fails the developer's own use**: a lone CC 0 = 1 is bank 128, which doesn't exist. A controller that sends only CC 0, as Lennard describes, then reaches nothing past the first sub-bank.
- **"CC 0, else CC 32" agrees with "CC 0 only" on every message that holds a non-zero CC 0.** It also reaches the sub-banks from a sender that puts the bank in CC 32 with CC 0 at 0, which "CC 0 only" sends to the first sub-bank.

### Table 4: what selecting on the audio thread would add to it (median of 2,001)

| What | Value |
|---|---|
| one slot resolved over the locks into a load's storage | 375 ns |
| values per patch | 241 |
| the bank's patches as floats | 493,568 bytes |

Resolving one slot is cheap enough for the audio thread: it is the same `resolve()` `load()` runs on the message thread today, into storage that is already the right size. The bank the audio thread would read is about half a megabyte per instance.

## What the build found

- **A program change past the slots of a smaller sub-bank selects nothing.** The toy bank of 3 × 5 showed that `slotOf()` must refuse a program number past a sub-bank's slots. Brutalis's 128 slots per sub-bank match MIDI's 128 programs, so this never happens there. The generic code has to handle it anyway.
- **A learned CC 20 or 21 loses its default knob.** The learned-CC test assigns CC 20 and 21 to the program and the bank. Both are default CCs of oscillator knobs (manual p. 31), and a learn is one to one (MC3), so those knobs lose their CC. This is the expected rule, but the GUI should say so when the user learns over a default (M1.11).
- **The router can't stop a bank select reaching the CC map.** In the prototype CC 0 still goes on to the processor's CC map and the engine. Neither does anything with it today. But if a user learned CC 0 to a knob, the knob would move too. Stage 2 has to take a bank select before the map sees it (recommendation 4).

## Recommendations

| # | Question | Recommendation | Why | Alternatives | Questions |
|---|---|---|---|---|---|
| 1 | **What a program change selects** *(a choice for the owner)* | **Program n of the sub-bank the last bank select chose, else of the sub-bank playing.** A bank select's choice stands for later program changes (MIDI 1.0). A program change to the program already playing does nothing, because its edit is already in its slot. | Every slot is reachable, as in Sylenth1 v3 (the developer: "ProgramChange … and CC0 to change the sub-banks"). Without a bank select, a program change stays in the sub-bank the user is in, which is what EN9 expects of Sylenth1. | **The first 128 only** (the manual, v2.5, before bank select). **The current sub-bank**, ignoring bank select. | PC1, PC2, EN9 |
| 2 | **Which channel** | **Every channel** (omni), as the engine plays (EN4) and CCs are read (MC2). | One instance per track already gets its own MIDI. A channel setting is what the 2009 report's user would have needed, but nothing says Sylenth1 has one. | A channel setting, per instance. | PC3 |
| 3 | **The switch** *(a choice for the owner)* | **Per user**, in the settings file: `midi_program_changes`, on for a new user, beside `midi_respond` (Sylenth1's `programchanges`, beside `controlchanges`). Off: program changes, bank selects and the learned program and bank CCs are ignored, and CC 0 and CC 32 are ordinary CCs again. **A host's own program selection (`setCurrentProgram()`) isn't affected**: the host chose it. | It is the user's remedy for MIDI files that switch presets unasked (the support page's), and should hold in every project. | **Per instance**, saved with the session: one project can follow its program changes and another not, but the remedy must be repeated in every project. | |
| 4 | **Bank select** *(a choice for the owner)* | **CC 0's value names the sub-bank (0–3), or CC 32's while CC 0 is 0.** A new CC 0 resets CC 32. A value past the fourth sub-bank chooses nothing. **A bank select alone loads nothing**: it waits for the next program change. Behind **its own per-user switch**, `midi_bank_select` (on), as v3.077's option. While the switch is on, CC 0 and CC 32 are **taken before the CC map**: not learnable, not mapped, not the engine's. | It agrees with "CC 0 only", the developer's description, wherever CC 0 is non-zero (table 3). It also serves a sender that puts the bank in CC 32. The 14-bit reading reaches nothing past the first sub-bank from a lone CC 0. | **CC 0 only**, Sylenth1's as described. **14-bit**, MIDI's strict reading. | PC4, PC5 |
| 5 | **The learned CCs** | **The learned program CC is a program change** with the CC's value. **The learned bank CC is a bank select**, its value the sub-bank (0–3, past it nothing), and loads nothing alone, as CC 0. **Two new targets, `program_next` and `program_previous`** (the LCD's arrows, which the developer says are learnable): each steps the program when the CC rises to 64 or above from below, as a button's press, wrapping the bank (task 2's arrows). | The developer's example learns the bank buttons from CC 0, so the learned bank reads like CC 0. The arrows let a footswitch step through presets. | **The learned bank in four equal bins**, M1.9 task 5's rule for a menu, which suits a fader. **No arrow targets**. | PC6 |
| 6 | **The hand-off** *(a choice for the owner)* | **Select on the audio thread from a prepared bank.** The message thread publishes, lock-free, a snapshot of what a selection needs: the bank's patches (part A winning) and the locks as masks, republished when a slot or a lock changes. On a program change, the audio thread first copies the patch playing into preallocated storage (the edit to keep). It then resolves the slot's patch over the locks (375 ns) into the load slot's storage, applies it before the block, and publishes the new slot number at once. At its next tick, the message thread keeps the copied edit in the slot left and tells the host. A selection from the message thread (the GUI, the host) still goes through `load()`. | The load lands at the start of the event's block, **at any render speed** (table 1): a bounce sounds as the project plays. Through the timer, a change lands up to 33 ms late live and up to 3.3 s late in a render at 100×. In a host whose message thread is blocked during a render, it never lands at all. | **The timer** (the plan's): simple, no state shared with the audio thread, but late live and wrong offline. **At its sample**, splitting the block: up to a block more precise, at the cost of a block split for every change. | |
| 7 | **Several changes before one is applied** | **The last wins**: within a block, the reader keeps the last request; between blocks, a newer request replaces one waiting. No slot between is selected, so none keeps an edit or is touched (the test). | Only the last can be heard. A selection per change would store and restore the same patch through every slot between. | Every change in order (a FIFO), all but the last inaudible. | |
| 8 | **Notes held across a change** | **Kept**: they continue with the new patch, set at once, with no click (table 2). | One engine and one patch; releasing them at the change clicks (a step 7 dB above either patch's own). | Released at the change, with a fade of their own. | PC7 |
| 9 | **The host's view** | **Told once per selection that changed the program**, from the message thread, with `withProgramChanged` (task 2's call, the test). `getCurrentProgram()` and the session read the published slot number, so a session saved before the message thread catches up holds the new program. A host that turns MIDI program change into its own selection reaches `setCurrentProgram()`, which gives program n of the 512 (the first 128 only, with no bank select), and the switch can't see it. That is recorded for M1.12. | Task 2's rule: the processor's own selections tell the host, and the host's don't. | | |
| 10 | **The code's split** | **`libs/interop`**: the reader (the rule, bank select, the learned CCs, the switches as options), the mailbox for the published slot and the edit to keep, `slotOf()`, and the audio thread's snapshot of the bank and the locks with its lock-free publication. **`plugin/`**: the two switches' keys, the two new targets' names on the tracked lists, and the processor's wiring before `takeControlChanges()`. | `libs/interop` knows nothing about Brutalis. The reader is already generic and tested on a toy bank. | | |
| 11 | **The tests stage 2 keeps** | The prototype's cases against the processor as built; **a render at 1× and at 100× with program changes in the MIDI, the same to the bit**; a program change with no message thread, its load applied and its bookkeeping done at the next tick; `tsan` with the GUI selecting while program changes arrive; no allocation on the audio thread at a program change. | The invariant that the audio thread is real-time safe, and table 1's finding. | | |
| 12 | **The demo** | PC1–PC7 (inventory §11). | The sources leave the channel, a bank select alone, held notes and v3.077's option unsaid. | | |

**Choices for the project owner:** 1 (what a program change selects: the bank select's sub-bank, the current sub-bank, or the first 128), 3 (the switch: per user or per instance), 4 (bank select: CC 0 or CC 32, CC 0 only, or 14-bit), 6 (the hand-off: on the audio thread from a prepared bank, or the timer).

## The project owner's decision (2026-12-11)

The project owner chose every recommendation ("do recommended"; Decisions log), the four choices included:
- **What a program change selects (1): program n of the sub-bank the last bank select chose, else of the sub-bank playing.** A bank select's choice stands for later program changes. The program already playing does nothing.
- **The channel (2): every channel.**
- **The switch (3): per user**, `midi_program_changes` in the settings file, on for a new user. Off, program changes, bank selects and the learned program and bank CCs are ignored, and CC 0 and CC 32 are ordinary CCs. A host's own selection (`setCurrentProgram()`) isn't affected.
- **Bank select (4): CC 0's value names the sub-bank (0–3), or CC 32's while CC 0 is 0**; a new CC 0 resets CC 32; a value past the fourth sub-bank chooses nothing; a bank select alone loads nothing. Behind its own per-user switch, `midi_bank_select`, on for a new user. While it is on, CC 0 and CC 32 are taken before the CC map: not learnable, not mapped, not the engine's.
- **The learned CCs (5):** the learned program CC is a program change, the learned bank CC a bank select; two new targets, `program_next` and `program_previous`, each stepping the program when its CC rises to 64 or above from below, wrapping the bank.
- **The hand-off (6): the selection made on the audio thread from a prepared bank**, published lock-free by the message thread with the locks; the edit left copied into preallocated storage, the new slot published at once; the kept edit and the host told by the message thread at its next tick. A selection from the message thread still goes through `load()`.
- **Several changes (7): the last wins. Held notes (8): kept. The host (9): told once per selection that changed the program.** The split (10), the tests (11) and the demo (12) as recommended.

## What stage 2 needs

The plan, as written before the build. The build kept to it except in two places: the switch is held rather than published, and a kept edit is flagged in its slot rather than queued ([as built](#as-built)).

- **`libs/interop`**, knowing nothing about Brutalis:
  - **a reader** of program changes, bank selects and the learned program, bank and step CCs under the two switches, giving the block's last request;
  - **the slot a request selects**, against the slot playing;
  - **a switch on the audio thread's side**: the bank's patches and the locks, published by the message thread without a lock; the slot playing and whether the rows are yet its patch, in one atomic word both threads change only by compare-and-swap; the edits the audio thread keeps, in a fixed ring the message thread drains in order, which the audio thread also reads for a slot it left and comes back to before the message thread has caught up; a replaced bank dropping the old bank's kept edits.
- **`plugin/`**: the two switches' keys in the settings file; `program_next` and `program_previous` among the map's targets; the processor reading the block's program changes before its CCs, CC 0 and CC 32 taken before the map; a selection before the block, applied as a load is; the bank republished whenever a slot or a lock changes; the kept edits and the host told from the timer; the slot playing and the session reading the published slot.
- **Tests**, each run first against an inert stub: the reader and the switch on a toy bank; the prototype's cases against the processor as built; a render with the message thread's ticks after every block and with none, the same to the bit; a program change with no message thread, its load applied in its block and its bookkeeping at the next tick; `tsan` with the message thread selecting while program changes arrive; no allocation on the audio thread at a program change.

## As built

Stage 2 (2026-12-11) built the decision. Each test ran first against an inert stub and failed:
- **the library's:** all 12 cases (95 of 129 assertions). Two of them, a selection allocating nothing and the switch from two threads, first passed against the stub, because a stub that never selects allocates nothing and races with nothing. Each now first requires that the selections happen.
- **the plugin's:** all 17 cases (53 of 183 assertions). The stub read no program change, took no bank select before the CC map, didn't name the two new targets, and kept neither switch. The message thread's own selections are real in the stub, so the test with both threads selecting now also requires selections from the audio thread. The other 227 plugin tests passed against the stub, task 2's bank tests included, over the processor's new bookkeeping.

Then the real code went in. Seven deliberate breaks, each failing the tests that pin it, are listed with the tests below.

**What the build found.**
- **A check that no test could reach.** The first build took the posted load, then tried the switch, and put the request back if a load was waiting: a load posted in the gap between the two would otherwise land a block after the MIDI selection and overwrite it. Removing that check failed no test, because no single-threaded test can open the gap. The build closes the gap instead: the block tries the switch before it takes the load, so the check is gone.
- **Three tests that passed against the stub, and should not have.** A selection that allocates nothing, and two threads that race on nothing, pass for a stub that never selects. Each now first requires that selections happen.
- **A patch shorter than the switch's always counts as edited when left.** The capture has every row, so it never matches a slot holding fewer. Kept, it is the whole patch playing, which is what the slot should hold anyway. Brutalis's bank holds whole patches, so this happens only on a toy bank.

**What changed from the plan.** "What stage 2 needs" planned a snapshot published without a lock, a slot number changed by compare-and-swap, and a ring of kept edits. The build is simpler, and it differs in two ways:
- **The switch is held, not published.** One flag guards it. The message thread holds it (`hold()`), yielding while the audio thread is in a selection, which takes microseconds. The audio thread only tries (`tryHold()`, one exchange), and **never waits**: if the message thread holds the switch, the request is put back for the next block. So a program change can land a block late while the message thread is changing the bank, never later.
- **A kept edit is written into its slot in the switch**, flagged, not queued. A slot left and selected again before the message thread's tick therefore plays its edit with no lookup. The message thread copies the flagged slots into its own bank (`collect()`) whenever it holds the switch: at its tick, and before anything reads or replaces the bank.

The decision's rule is kept: the audio thread allocates nothing, locks nothing and never waits, and only the bookkeeping (the kept edit, the host told) crosses to the message thread.

**In `libs/interop`** (`anoesis::interop`), knowing nothing about Brutalis, in [presets/program_change.hpp](../../libs/interop/anoesis_interop/presets/program_change.hpp):
- **`ProgramRequest`**: a program (0–127) with the sub-bank a bank select chose (-1 for none), or a step to the next or the previous slot.
- **`slotOf(layout, request, playing)`**: program n of the request's sub-bank, else of the sub-bank playing. A step wraps the bank (`stepSlot()`). A program past a sub-bank's slots, or a sub-bank past the bank's, selects nothing.
- **`ProgramChangeReader`**, the audio thread's, constructed with the bank's sub-bank count:
  - **the switches** (`ProgramSwitches`, set each block). Off, `programChanges` reads nothing; `bankSelect` off, or `programChanges` off, leaves CC 0 and CC 32 as ordinary CCs.
  - **`takes(number)`**: CC 0 and CC 32, while both switches are on. The plugin asks it before the CC map.
  - **`controller()`**: CC 0's value, or CC 32's while CC 0 is 0 or unsent. A new CC 0 resets CC 32. A value past the last sub-bank leaves the last choice. A bank select requests nothing.
  - **`programChange()`**, **`learnedProgram()`**, **`learnedBank()`** and **`learnedStep(direction, value)`**, which steps when the value rises to 64 or above from below. The edge is followed while the switch is off, so turning it on with the CC held high steps nothing.
  - **`take()`** gives the last request since the last take; `replaced()` counts the ones replaced before they were taken. **`putBack()`** keeps a request the switch couldn't take, unless a newer one has replaced it first.
- **`ProgramSwitch`**: every slot's patch (as the bank holds it, unmasked), the locks as two masks, and the slot playing, sized at construction.
  - The message thread, holding it: `setSlot()` (a slot's patch; its kept edit forgotten), `setLocks()`, `setPlaying()`, and `collect(keep)`, which gives each kept edit once, in slot order.
  - The audio thread, holding it: **`select(slot, capture, form, out)`**. The slot playing, or one past the bank, is unchanged. Otherwise it captures the patch playing into storage it owns. If that differs from the slot's patch, bit for bit, it becomes the slot's, flagged as kept. Then the new slot's patch goes into `out` (a `ResolvedLoad` of the switch's sizes), `form` is applied to it (the owner's rule, before the locks), and every locked row or cell, or one the patch lacks, is masked as `resolve()` masks it. Last, the slot is published.
  - **`playing()`**, from any thread.
  - **`pause()`**: while a pause lives, `tryHold()` is empty. A selection already in progress ends before `pause()` returns. It is for work that changes what a selection reads but can't hold the switch throughout, such as a session restore, which calls the host back as it sets each row.

**In `plugin/`**:
- [instance_settings.hpp](../../plugin/source/instance_settings.hpp): **`midi_program_changes`** and **`midi_bank_select`** in the per-user file, both on for a new user (`respondsToProgramChanges()`, `readsBankSelect()`, `setProgramChanges()`, `setBankSelect()`). Each setter writes the file only if the value changed.
- [midi_control.hpp](../../plugin/source/midi_control.hpp): two new targets, **`program_next`** (-5) and **`program_previous`** (-6), saved by name. All four program targets and both keys are on the tracked [program_change_names.txt](../../tests/golden/parameters/program_change_names.txt).
- [preset_layout.hpp](../../plugin/source/preset_layout.hpp): **`partAWins(rows, cells)`**, the owner's rule in place, for the audio thread. Its pairs are built once, at the first call, which the processor's constructor makes.
- [plugin_processor.hpp](../../plugin/source/plugin_processor.hpp):
  - **The block tries the switch first** and holds it across a posted load's take and the MIDI selection. Every load is posted while the message thread holds the switch, so none can be posted between the two.
  - **`selectFromMidi()`** reads every program change and CC in the block, on every channel, then takes the last request. If the block holds the switch, it selects with `capturePatch()` and `partAWins()` into its own `ResolvedLoad`. It applies that as a posted load is applied (`applyLoad(…, true)`: the engine set at once, each row's host told from the timer) and flags the host to be told. The learned program, bank and step CCs are read only while CCs are (`midi_respond`).
  - **CC 0 and CC 32 are taken before the CC map** while both switches are on: `takeControlChanges()` skips them, so they can't be learned or move a knob, and `forward()` keeps them from the engine.
  - **`messageTick()`** collects the kept edits into the bank, then tells the host once (`withProgramChanged`) for each selection since the last tick.
  - **The slot playing is the switch's** (`currentProgram()`, any thread), so `getCurrentProgram()` and a session saved before the tick show the new program.
  - **The message thread holds the switch** wherever it reads or changes the bank. A selection (the GUI, the host, the arrows) keeps the edit, sets the slot and posts its load under one hold, so the audio thread can't select in between. A bank loaded or opened, preset files loaded, and a restored session republish every slot. A lock changed republishes the masks. `bank()`, a save and the session collect first.
  - **A session restore pauses** selections, then republishes the bank and the slot at its end.
  - Task 2's `currentSlot` is gone.

**The tests.**
- [tests/interop/program_change_test.cpp](../../tests/interop/program_change_test.cpp) (`[program-change]`, 12 cases, on a toy bank of 3 × 5):
  - the slot rule;
  - bank select's reading;
  - the two switches;
  - the learned CCs and the steps' edge;
  - the last request winning, and one put back;
  - a slot's patch over the locks, a short patch, an empty switch;
  - the owner's rule before the locks;
  - the edit kept, played when its slot is selected again, collected once, and forgotten by `setSlot()`;
  - the hold;
  - the pause;
  - no allocation;
  - two threads, 20,000 tries, every kept edit collected as the audio thread last left it.
- [tests/plugin/program_change_test.cpp](../../tests/plugin/program_change_test.cpp) (`[program-change]`, 17 cases, on the processor):
  - **program n of the sub-bank playing, at the start of its own block**;
  - bank select by CC 0 or CC 32, alone loading nothing;
  - the program playing does nothing;
  - of several in one block, the last selects and no slot between is touched;
  - **a host that runs no message thread**: the load in its block, the bookkeeping at the next tick, and a session saved before it holding the new program and the kept edit;
  - the host told once per selection;
  - held notes sounding on;
  - a slot left and selected again before the tick plays its edit;
  - a load the message thread posted landing first;
  - the switch off (CC 0 then learnable; a host's own selection unaffected);
  - bank selects taken before the CC map, and ordinary again with `midi_bank_select` off;
  - every channel;
  - the learned program, bank, next and previous CCs, previous wrapping from the first slot to the last;
  - the switches persisting, and the names tracked;
  - **a render with the message thread's ticks after every block and with none, the same to the bit** (300 blocks);
  - nothing allocating on the audio thread at a program change;
  - under `tsan`, the message thread selecting, saving and reading the bank while program changes arrive.
- Stage 1's prototype tests still run, against the processor with `midi_program_changes` off, so the router's candidates are measured alone as they were.
- **Deliberate breaks**, each restored:

  | Broken | Tests that failed |
  |---|---|
  | `slotOf()` ignores a bank select's sub-bank | 4: the slot rule (library); bank select, the learned CCs, no allocation (plugin) |
  | A new CC 0 keeps CC 32 | 1: bank select's reading (library) |
  | The edit a selection leaves is not kept | 5: the kept edit, two threads (library); several in one block, no message thread, a slot left and selected again (plugin) |
  | The locks applied before the owner's rule | 1: the owner's rule (library) |
  | `tryHold()` ignores a pause | 1: the pause (library) |
  | CC 0 reaches the CC map | 1: bank selects before the map (plugin) |
  | The tick never tells the host | 3: the host told, no message thread, the program playing (plugin) |

## What this pushes on

- **The invariants.** M1.10's invariant says "the only thing that starts on [the audio thread] is a program change, which crosses to the message thread lock-free". Recommendation 6 keeps that, but changes what crosses: the load starts on the audio thread, and only its bookkeeping (the kept edit, the host told) crosses. As built, the audio thread never waits: it only tries the switch, and a selection that finds it held waits for the next block.
- **Task 4 (the actions):** every action that changes a slot (paste, insert, delete, Clear, Randomize, Reset) or a lock must hold the switch, collect the kept edits first, and update the switch: `setSlot()` for each slot it changes, `publishBank()` for the whole bank, `setLocks()` for a lock. A load goes through `load()`, which posts it while holding the switch.
- **M1.11 (the GUI):** the two switches on the settings page; MIDI learn on the preset name (the program), on the sub-bank buttons (the bank) and on the arrows (`program_next`, `program_previous`); a warning when a learn takes a default CC from a knob.
- **M1.12 (validation):** what REAPER, Live, Logic, Cubase and Bitwig do with a MIDI program change: MIDI in the block, or their own program selection (`setCurrentProgram()`, the first 128 only); an offline bounce with program changes in a clip.

## References

- MIDI Manufacturers Association, *MIDI 1.0 Detailed Specification*: Program Change; Bank Select (controllers 0 and 32), which takes effect at the next program change; a new MSB resetting its LSB.
- LennarDigital, *Sylenth1 User Manual*, v2.5, 2015, p. 11 (3.5 Changing Programs).
- LennarDigital, troubleshooting, [macOS](https://lennardigital.com/support/osx/trouble.php) and [Windows](https://www.lennardigital.com/support/windows/trouble.php?display=4), read 2026-12-11: "Sylenth1 keeps changing to another preset".
- LennarDigital, [What's new](https://lennardigital.com/sylenth1/whatsnew.php), read 2026-12-11: v3.010, v3.063, v3.064, v3.075, v3.077.
- KVR forum: [t=522470](https://www.kvraudio.com/forum/viewtopic.php?p=7352926) (2020, bank select by CC 0, no LSB); [t=621425](https://www.kvraudio.com/forum/viewtopic.php?t=621425) (2025, program change, CC 0, learning the preset name, the sub-banks and the arrows); [t=271876](https://www.kvraudio.com/forum/viewtopic.php?t=271876) (2009, program changes in a MIDI file).
- JUCE 9.0.5: `juce_audio_plugin_client_AU_1.mm` (`HandleMIDIEvent`), `juce_audio_plugin_client_VST3.cpp` (`getMidiControllerAssignment`, `ProgramChangeParameter`, `processParameterChanges`), `juce_VST3Common.h` (`toMidiMessage`, `createProgramChangeEvent`), `juce_AsyncUpdater.h`.
- Steinberg, VST 3 SDK: `ivstevents.h` (`LegacyMIDICCOutEvent`), `ivstmidicontrollers.h` (`kCtrlProgramChange`), `ParameterInfo::kIsProgramChange`.
- [banks.md](banks.md), [midi-control.md](midi-control.md), [locking.md](locking.md): what this builds on.
