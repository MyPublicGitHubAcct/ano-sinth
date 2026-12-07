# The AmpEnv A/B link: mirroring edits

M1.9 task 7: the link between the two amp envelopes, on the plugin's side. M1.4 task 6 decided what the link is ([dsp/amp-envelope-link.md](../dsp/amp-envelope-link.md#the-decision)): a **parameter link**. While it is on, the two envelopes' eight knobs hold equal values, and `dsp::Voice` runs both envelopes unchanged. That decision left this task three things to settle: how an edit of one knob reaches the other part's on each edit path, how the host is told, and whether a host recording automation loops on the mirrored knob. This page covers:

- **Theory:** what mirroring an edit means for a plugin with a host on the other side; the edit paths and the thread each arrives on; the three ways a plugin tells a host about a change (a gesture, a value, nothing); how hosts record automation from what they're told; and VST3's rule that no automated parameter may move another.
- **The evidence:** nothing new from Sylenth1's sources. Steinberg's VST 3 portal; what developers report hosts doing (REAPER, Bitwig, Live, Reason); what JUCE 9.0.5's VST3 and AU wrappers send and drop; and what the plugin as built cannot tell apart (a load's rows from an edit's).
- **The prototype:** a front end in front of task 6's plugin, unchanged, that mirrors at each edit's source, with the candidates as settings, and a host model that receives what the plugin tells a host through JUCE's own listener calls and records automation as hosts do.
- **What it measured**, what the build found, **the recommendations** for the project owner (two of them choices), **the project owner's decision** (every recommendation), and **as built**.

**Status:** done (2026-12-07). Stage 1 gathered the evidence and measured the candidates; the project owner chose every recommendation the same day ([the decision](#the-project-owners-decision-2026-12-07)); stage 2 built it ([as built](#as-built)). One host by hand is left for the project owner.

## Theory

### Mirroring an edit

The link keeps two parameters equal. When one changes, the other is set to the same value. A parameter, though, is not just a value inside the plugin. The host holds a copy (it shows it, draws it on a lane, records it), and the change can come from several places. Mirroring has to answer three questions for every place a change can come from:

1. **Does the change reach the partner?** And at which sample: the change's own, or the next block's start?
2. **Is the host told about the partner?** With a gesture, as a value, or not at all?
3. **Which changes are edits?** The link mirrors edits, not loads (AL7). A preset load, Init, Randomize and Copy to Part set many rows at once, and their values must stay as loaded. So must a locked row's: a lock keeps its row through a load (task 6).

### The edit paths

| Path | Where it arrives | Thread |
|---|---|---|
| The editor's drag (M1.11; JUCE's generic editor until then) | `beginChangeGesture()`, `setValueNotifyingHost()` per move, `endChangeGesture()` | message |
| The host setting a value while it isn't playing (its own generic view, a lane edited at rest) | VST3: the controller's `setParamNormalized()`. AU: `SetParameter()`. JUCE sets the parameter inside the host's call | message (VST3), any (AU) |
| The host's automation while playing | points before the block: the shims' `hostPoint()` (task 3), then JUCE sets the row to the last point | audio |
| A CC the user's map gives a knob (the default 76–83, or learned) | `takeControlChanges()`: a point at the CC's sample, the row set, the host told from the timer (task 5) | audio |
| A load (task 6) and a session restore (task 4) | `applyLoad()` sets the rows on the audio thread; `restore()` sets them on the message thread and rebuilds | either |

In the plugin as built, every one of these ends the same way: the row's dirty bit, which the audio thread drains at the block's start. A load's rows and an edit's rows look the same once they reach the drain. That is why the decision on task 6 left this task the question of how mirroring tells a load's changes from an edit's.

### Two places to mirror

- **At the source:** each edit path mirrors as it delivers. The drag sets both parameters. The host's points for a row are added for its partner at the same samples. A CC adds the partner's point at the CC's sample. A load mirrors nothing, because it isn't an edit path. The drain still sees everything, but by then each mirror is done.
- **By diff:** at the block's start, an envelope row that changed since the last block has its partner set to it, whoever changed it. This is one rule in one place, but it can't tell a load from an edit. It also moves the partner at the block's start rather than at the point's sample.

### Telling the host

A plugin tells its host about a parameter in three ways. In VST3 these are the controller's `IComponentHandler` calls (the Steinberg portal's "Parameters and Automation"). In AU they are `AUEventListenerNotify` events:

- **a gesture:** `beginEdit`, then one or more `performEdit`s, then `endEdit` (AU: begin and end gesture events around value events). A drag is one gesture. The portal asks for begin, perform and end in a row for a button or a menu;
- **a value alone:** `performEdit` with no gesture around it (AU: a value event). The portal allows this for a mouse wheel, and leaves the host to time it out;
- **nothing:** the parameter changes inside the plugin and the host keeps its old copy.

### How hosts record

Hosts record automation in modes. The names are common to most DAWs; what triggers them is not.

- **Read:** lanes play; nothing is recorded.
- **Touch:** a parameter is recorded while it is touched. For a plugin, "touched" means between `beginEdit` and `endEdit`.
- **Latch:** recording starts at the first touch and continues to the stop. Some hosts take a bare `performEdit` as a touch.
- **Write:** every armed parameter is recorded throughout.
- **Override:** some hosts treat a change the plugin reports, while a parameter's lane is playing, as the user taking it over. They stop playing that lane until the user re-enables it (Live's "Re-Enable Automation").

### VST3's rule

The VST 3 portal's "Parameters and Automation" page states one rule about a change causing another: **"No automated parameter must influence another automated parameter!"** Its example is a program change. A link whose host automation of one knob moves the other is exactly what the rule forbids. That bears directly on the decision's "every edit path mirrors … and the host is told about both".

## The evidence

### Sylenth1

Nothing new. The changelog line (v3.053) and the 2018 request are all there is ([dsp/amp-envelope-link.md](../dsp/amp-envelope-link.md#sylenth1-what-is-known)). A search (2026-12-07) found no description of the option, of what automation does to it, or of what a host records. AL2, AL5 and AL7 stay for the demo (inventory).

### Steinberg and the hosts

| What | Source |
|---|---|
| "Automation recording is performed by the host." `beginEdit` on mouse-down, `performEdit` while dragging, `endEdit` on mouse-up; buttons, menus and text input call all three in a row; a mouse wheel may send `performEdit` alone, and the host must handle it with its own timeout. | Steinberg, VST 3 Developer Portal, [Parameters and Automation](https://steinbergmedia.github.io/vst3_dev_portal/pages/Technical+Documentation/Parameters+Automation/Index.html) (read 2026-12-07) |
| **"No automated parameter must influence another automated parameter!"** (the page's example: why automating program changes is not allowed by default). `kIsReadOnly` requires `kCanAutomate` unset. The page says nothing about a plugin reporting changes through `outputParameterChanges`, or about feedback. | The same page |
| A program change reported through `performEdit` with no gesture: hosts did not all record it. Wrapped in `beginEdit`/`endEdit`: REAPER records it in latch, but in touch mode "instantly resets the parameter back to the old value"; Bitwig 3.1.2 the same, and "the first change to the plugin program kicks Bitwig out of the Automation read mode"; Live 10.1.2's automation read stopped as if the user had touched the parameter, traced to `performEdit` calls from the processor's parameter changes, which JUCE then fixed. | JUCE forum, [VST3 program parameter does not record automation](https://forum.juce.com/t/bug-vst3-program-parameter-does-not-record-automation/43254) (December 2020 – January 2021; JUCE's developer replying) |
| Reason records automation from a `performEdit` "even if it did not receive a beginEdit before"; one user adds "same issue in ableton live". | JUCE forum, [VST3 parameter updates: automation vs. host refresh](https://forum.juce.com/t/vst3-parameter-updates-automation-vs-host-refresh/67373) (October 2025) |
| Live's lag when a plugin calls `performEdit` for every parameter after a preset recall: "Live needs time to react to performEdit calls in its parameter mapping system". | Ableton, [Lag/CPU spikes when changing presets in VST3 plugins](https://ableton.github.io/plugins/vst3-preset-recall-lag) |
| Live: a change to an automated parameter while not recording overrides its automation, which the Re-Enable Automation button restores. Users report plugins that re-send values (NI's macros after a preset change, Melda's display updates) disabling automation this way. | Ableton, Live 12 manual, [Automation](https://www.ableton.com/en/live-manual/12/automation/); users' reports on the NI community and Ableton forums (found by search; Ableton's help article refused automated reading) |

Together these say that a host may record a value the plugin reports with no gesture (Reason; latch elsewhere), and that a host may stop playing a lane when the plugin reports a change to it (Live; Bitwig in read mode). None of this is documented host by host. The host model below treats each behaviour as a separate kind of host.

### JUCE 9.0.5

Read in `external/JUCE`:

- **A value the host sets is never echoed back.** VST3: `Param::setNormalized()` and `processParameterChanges()` call `setValueAndNotifyIfChanged()`, which sets a thread-local `inParameterChangedCallback` around `setValueNotifyingHost()`. `paramChanged()` returns early while it is set. AU: `SetParameter()` sets the same flag, and `audioProcessorParameterChanged()` clears it and returns. So a mirror written **inside** the host's call would be dropped on the same thread, without the plugin knowing. Mirroring in the plugin's own drain or timer is outside it.
- **A value the plugin reports on the message thread** reaches VST3's `paramChanged()`, which calls `setParamNormalized()` and `performEdit()`. A gesture adds `beginEdit()`/`endEdit()`, but only on the message thread (`beginGesture()` checks). AU sends a value event, and begin and end gesture events.
- **A value the plugin reports on the audio thread** goes, in VST3, to a cache sent at the end of `process()` as `outputParameterChanges` at offset 0. The plugin never reports on the audio thread: task 5's CCs and task 6's loads flag the row, and the timer reports it.
- **VST3's controller keeps its own copy** of each value (`Param::valueNormalized`). A host's `setNormalized()` to a value approximately equal to that copy changes nothing. If the plugin moves a parameter without telling the host, the copy goes stale. A host setting it back to the stale value is then dropped (stated from the code, not measured).
- **Not automatable:** `isAutomatable()` false leaves `kCanAutomate` unset in VST3 and sets `kAudioUnitParameterFlag_NonRealTime` in AU. The parameter is still listed and still settable.

### The plugin as built

- **Every row feeds the engine.** The table's compile-time check counts a row that no output reads as an error, and every row is automatable (task 2). A link switch reads nothing in the engine, because the link is mirroring, so as a row it breaks the check. The 20 modulation menus are already the patch's **cells**: preset state that isn't a host parameter, loaded with the patch (task 6) and lockable as cells.
- **A load sets its rows with `setValue()` on the audio thread before the block**, and the drain then sees them as changes (task 6). An edit from the host or the editor reaches the same drain.
- **Part B is silent in the init patch**: B1 and B2 start at 0 voices (V9). A test of B's envelope must give B a voice.

## The prototype

[link_candidates.hpp](../../tests/plugin/link_candidates.hpp) and [link_candidates.cpp](../../tests/plugin/link_candidates.cpp), in front of task 6's plugin, unchanged.

- **The rows:** the eight amp envelope knobs, each with its partner (A's Attack with B's, and so on; the same pairs as task 6's `counterpart()`).
- **`Front`** holds the switch and mirrors at each edit's source. `setLink()` (turning it on copies the part shown, Part select, to the other). `beginDrag()`, `drag()`, `endDrag()` (the editor). `hostSet()` (the host while it isn't playing, inside its call). `hostPoints()` (the host's automation: the shim's points, then the row set to the last inside the host's call). `process()` (a CC the user's map gives a knob, mirrored as the partner's point at its sample, then the plugin's block). `load()` (task 6's, mirrored never). `tick()` (the plugin's timer, then the host told of each mirrored row by a notification alone, task 5's path). Mirroring writes the partner only when it differs, bitwise.
- **The candidates are settings:**
  - the host's automation **mirrored and told**, **mirrored and not told**, or **not mirrored**;
  - a drag in **both gestures** (the partner's opened and closed with the dragged one's) or in **the dragged gesture alone** (the partner told outside one);
  - after an unequal load, an edit equalising **the knob edited** or **its part's four**;
  - turning on, each copied knob told **with a gesture** (begin, set, end in a row) or **by a notification**;
  - mirroring **at the source** or **by diff**.
- **The host model** (`Host`) is a `juce::AudioProcessorListener` on the processor. It receives exactly what JUCE's two wrappers receive, and drops what they drop inside the host's own call. It plays lanes of steps as points, at their samples. It records as one of four kinds of host: **read**, **touch** (values inside a gesture), **latch** (from the first value, gesture or not, to the stop) and **override** (a value reported for a row whose lane is playing disables that lane). It runs the plugin's timer every 25 blocks of 64, 30 Hz at 48 kHz. A recording replaces the lane from its first value.

The tests ([link_candidates_test.cpp](../../tests/plugin/link_candidates_test.cpp), 10 cases, `[plugin][link]`) pin what each candidate does:

- the eight rows and their partners;
- turning on copies the part shown, and the host hears each copied knob once, with a gesture or a notification;
- a drag mirrors inside both gestures, or the partner outside one, and a touch host then records the partner's lane or doesn't;
- **the host's lane mirrored plays as both lanes do, to the bit**; not mirrored it doesn't;
- **a CC on one part's knob plays as both parts' CCs do, to the bit**, and the host hears of both from the timer;
- **a load is no edit**: mirrored at the source, a locked partner keeps its value through a load that moves its pair; mirrored by diff, the load's move reaches it a block later;
- after an unequal load, an edit equalises its knob, or its part's four;
- a latching host records the partner's lane one timer tick late, and the same lane on every pass;
- a host that overrides loses the partner's lane when the two lanes differ;
- mirroring allocates nothing on the audio thread.

The hidden `[link-report]` ([link_report.cpp](../../tests/plugin/link_report.cpp)) prints the tables below. The validator experiment ([tests/plugin/link/](../../tests/plugin/link/)) is a patch to the plugin's processor and a script that applies it to a scratch copy.

## What it measured

From `[link-report]` in relwithdebinfo, 48 kHz, one run. The candidates' labels name the host's automation first, then the drag. The 2 s scenario: a four-note chord on both parts (B1 given A1's one voice); the link on from the start, except where it is turned on. A drag of A's Decay: 0.5 s, a move every 12 blocks (about 60 Hz). A host lane on A's Sustain: five steps off the blocks' starts. CC 78 (A's Sustain): every 10 ms for 1 s. The link turned on at 1 s with B's Attack and Release different from A's, Part A shown.

### Table 1: what the host is told of the other part's knob

Each cell: values the host hears for the partner (of them, outside a gesture); gestures.

| Edit path | lanes mirrored, told; drag in both gestures (decided) | lanes mirrored, told; drag in the dragged gesture | lanes mirrored, not told; drag in both | lanes not mirrored; drag in both |
|---|---|---|---|---|
| a drag of A's Decay | 32 (0); 1 | 32 (32); 0 | 32 (0); 1 | 32 (0); 1 |
| the host's lane on A's Sustain (5 steps) | 5 (5); 0 | 5 (5); 0 | 0 (0); 0 | 0 (0); 0 |
| CC 78, A's Sustain | 30 (30); 0 | 30 (30); 0 | 30 (30); 0 | 30 (30); 0 |
| the link turned on (two knobs differ) | 2 (0); 2 | 2 (0); 2 | 2 (0); 2 | 2 (0); 2 |

The drag, the CCs and the switch are the same in every column but the second, because only the host's automation differs between the last three. A drag in both gestures tells the partner's 32 values inside its own gesture. With the dragged gesture alone, all 32 come outside any gesture. The CCs' 30 values come from the timer, outside a gesture, as task 5 decided for the CC's own row. Turning on tells each copied knob in a gesture of its own.

### Table 2: what a recording host ends with (one pass)

| Edit path | Host | lanes mirrored, told; both gestures (decided) | lanes mirrored, told; dragged gesture | lanes mirrored, not told | lanes not mirrored |
|---|---|---|---|---|---|
| a drag | touch | B's lane, 32 points, at A's samples | no B lane | B's lane, 32, at A's samples | B's lane, 32, at A's samples |
| a drag | latch | B's lane, 32, at A's samples | B's lane, 32, at A's samples | the same | the same |
| the host's lane on A | touch | no B lane | no B lane | no B lane | no B lane |
| the host's lane on A | latch | **B's lane, 5 points, up to 33.3 ms late** | **the same** | no B lane | no B lane |
| CC 78 | touch | no B lane | no B lane | no B lane | no B lane |
| CC 78 | latch | B's lane, 30 points | the same | the same | the same |

- **A drag in both gestures** gives a touch host both lanes, at the same samples. **The dragged gesture alone** gives it A's lane only, but a latch host still records B's, from the values told outside a gesture.
- **Host automation mirrored and told** makes a latch host record a copy of A's lane on B. The copy is **late by up to one timer tick** (33.3 ms at 30 Hz), because the plugin tells the host from its timer, and the host stamps the value with the time it hears it. Mirrored and not told, or not mirrored, nothing is recorded.
- **The CC's two lanes** are both stamped at the timer's ticks: B's lane agrees with A's (0.0 ms between them), and both are as late against the CCs as task 5's own CC lanes (MC5).

### Table 3: the sound

The left channel over 2 s. Each difference is the difference's RMS re the reference's.

| Case | Candidate | Against | Difference |
|---|---|---|---|
| A's lane alone, linked | lanes mirrored, told (either drag) | both lanes, unlinked | identical |
| A's lane alone, linked | lanes mirrored, not told | both lanes, unlinked | identical |
| A's lane alone, linked | lanes not mirrored | both lanes, unlinked | −7.2 dB |
| A's lane and the latched copy on B, linked | lanes mirrored, told | both lanes, unlinked | identical |
| A's lane and the latched copy on B, **unlinked later** | – | both lanes, unlinked | **−19.3 dB** |
| A's lane and a different B lane, linked | any lanes mirrored | A's lane on both | −10.9 dB (against B's on both: −25.3 dB) |
| A's lane and a different B lane, linked | lanes not mirrored | A's lane on both | −16.8 dB (against B's on both: −16.1 dB) |
| A's lane alone, block 64 | mirrored by diff | both lanes, unlinked | −46.9 dB |
| A's lane alone, block 512 | mirrored by diff | both lanes, unlinked | −33.2 dB |

- **Mirroring at the source is exact.** Every mirroring candidate, told or not, plays A's lane as both lanes would, to the bit, and the tests show the same for CCs. Not mirrored, part B keeps its own sustain: −7.2 dB from the linked sound while the switch says linked.
- **A latched copy is harmless while linked and wrong once unlinked.** While the link is on, A's lane moves both parts at the right sample, and B's late lane then arrives at a value already set. Unlink, and B follows its own late copy: −19.3 dB from both parts together.
- **Two lanes that differ, while linked, fight.** Every step of either lane moves both parts, and where both lanes deliver in the same block the one delivered last wins. The result is neither lane's sound (−10.9 dB from A's, −25.3 from B's, B's lane being delivered second in this host). Not mirrored, each part follows its own lane.
- **Mirroring by diff is late**: the partner takes each point at the next block's start, −46.9 dB at a block of 64 and −33.2 at 512.

### Table 4: pass after pass

A's lane; the host records in latch on passes 1 and 2, then plays as a host that overrides on passes 3 and 4.

| Candidate | Pass | Host | Partner's values told | Recorded | Lanes overridden | B's lane after |
|---|---|---|---|---|---|---|
| lanes mirrored, told | 1 | latch | 5 | 5 | 0 | 5 points |
| | 2 | latch | 5 | 5 | 0 | 5 points |
| | 3 | override | 5 | 0 | **1** | 5 points, **disabled** |
| | 4 | override | 5 | 0 | 0 | disabled |
| lanes mirrored, not told | 1–4 | | 0 | 0 | 0 | none |
| lanes not mirrored | 1–4 | | 0 | 0 | 0 | none |

The two "told" candidates (either drag) gave the same rows. **Nothing loops without end:** mirroring writes the partner only when it differs, so a pass converges. Mirrored and told, though, every pass tells the host five values, because A's lane leads B's late copy by up to a tick. A latching host records the same copy again on every pass. A host that overrides then disables B's lane the first time it plays, with no edit by the user. That is harmless while linked, but it is exactly the symptom users report against plugins in Live.

### Table 5: cost

A held chord, block 64, A's four knobs given a point every block. The median of 2,000 blocks on the audio thread: **67.8 µs with the link off and 67.8 µs on**. Mirroring adds four points and a comparison, below the timing's resolution. It allocates nothing (the test).

### The validators

[try-link.sh](../../tests/plugin/link/try-link.sh) applies [experiment.patch](../../tests/plugin/link/experiment.patch) to a scratch copy of the repository and builds the VST3 and the AU in debug. The patch adds 63 lines to `plugin_processor.cpp` and `.hpp`: the link on from construction, each envelope row's partner, the host's points and a CC's point copied to the partner, a drained change of an envelope row mirrored into its partner (the host told from the timer), and a load's rows marked so that the drain doesn't mirror them. Both validators then ran, unchanged:

| Validator | Result |
|---|---|
| pluginval, strictness 10 (VST3) | **passed** (29.3 s) |
| `auval -strict` (AU) | **passed** (12.6 s) |

Both validators set parameters from the host's side, the envelope rows among them. The experiment doesn't count how often that made it mirror, so this shows that the link built in breaks neither validator, not how much of it they exercised. Neither validator records automation, so neither can show the recording behaviour of Tables 2 and 4. That needs a host. **One host by hand is left for the project owner:** REAPER is installed on the development Mac (procedure below).

**As built (2026-12-07).** The plugin as built has the link off until something turns it on, which nothing can until M1.11's button. So `try-link.sh` now applies [link-on.patch](../../tests/plugin/link/link-on.patch) by default (`tests/plugin/link/try-link.sh <scratch dir>`): three lines that turn the link on in the constructor. The stage-1 experiment is `try-link.sh <scratch dir> tests/plugin/link/experiment.patch`, against stage 1's commit. With the link built in and on:

| Validator | Result |
|---|---|
| pluginval, strictness 10 (VST3) | **passed** (31.5 s) |
| `auval -strict` (AU) | **passed** (12.7 s) |

The plugin's own runs of both, with the link off, pass in `tools/check.sh`.

## What the build found

- **Part B is silent in the init patch.** The first sound test found the not-mirrored candidate identical to the mirrored ones: B1 and B2 start at 0 voices, so B's envelope moved nothing audible. Every test and table now gives B1 A1's one voice.
- **A lane on the block grid hid mirroring by diff.** With the lane's steps at multiples of 64, the diff candidate measured identical at a block of 64, because a step at a block's start is all a diff can see. Moved off the grid, it is −46.9 dB.
- **The timer makes a recorded copy late.** Telling the host from the message thread's timer (task 5's path, which keeps the audio thread free of JUCE's listener lock) stamps a mirrored value up to a tick after the point that caused it. For CCs both lanes are equally late (MC5). For mirrored host automation only the copy is late, and that difference is what keeps it re-recorded and overridden (Table 4).

## Recommendations

| # | Question | Recommendation | Why | The alternative | Questions |
|---|---|---|---|---|---|
| 1 | **The switch** *(choice for the owner)* | **A patch cell**, like the 20 modulation menus: preset state saved with the patch and the session (`amp_env.link`, a new tracked session name), loaded by task 6's load, lockable as a cell. Not a host parameter, so not automatable, not MIDI-learnable, no CC. | The decision (2026-11-22) asks for a preset parameter that isn't automatable. A row must feed an engine output (task 2's check) and every row is automatable; a row that is neither needs two new concepts in the table and `libs/interop`. A VST3 or AU host still lists a non-automatable parameter and can set it. An automatable switch that changes what other parameters do is what VST3's rule forbids. | A non-automatable row (`isAutomatable()` false; a row no output reads). | AL2 |
| 2 | **Where mirroring happens** | **At each edit's source**: the editor's drag, the host's value outside playback, the host's points, a CC. A load (preset, program, Init, Randomize, Copy to Part, Paste) and a session restore mirror nothing. In the drain, only rows not set by the block's load are mirrored. | Exact to the bit (Table 3, the tests). A locked partner keeps its value through a load (task 6's decision). By diff, the load's move reaches the locked row a block later, and points arrive late (−46.9 dB at 64, −33.2 at 512). | By diff. | AL7 |
| 3 | **The editor's drag** | **Both rows inside a gesture each, opened and closed together** (the decision's "inside one gesture"). The partner's values are told as they are set. | A touch host records both lanes at the same samples (Table 2). On playback they agree and nothing is told. The user did edit both: the link is their choice. | The dragged gesture alone (the partner's values outside a gesture: a touch host records A only, a latch host both). | AL5 |
| 4 | **Turning the link on** | **Each copied knob begin, set and end in a row**, the portal's rule for a button. Turning off changes nothing (decided). | The host records it as the user's edit (Table 1: two gestures for two knobs). | A notification alone. | AL3 |
| 5 | **CCs** (76–83, learned) | **Mirrored as the partner's point at the CC's sample; the host told of both from the timer**, task 5's path for the CC's own row. | To the bit as both CCs (the test). It is the plugin's own edit, as a drag is, and both lanes come out equally late (Table 2). | – | AL5 |
| 6 | **The host's automation** *(choice for the owner)* | **Mirrored, the host not told.** The partner takes the lane's points at their samples. Its parameter is set so the plugin, its session and its editor show it, but the host isn't told. | It sounds as decided (identical, Table 3) and the host records nothing it didn't send: no late copy, no lane re-recorded on every pass, no lane overridden (Tables 2 and 4). The plugin never reports a change that one automated parameter caused in another (VST3's rule). Cost: while the host plays A's lane, the host's own view of B (its generic editor, the value it caches; in VST3, JUCE's controller copy) stays at B's last told value until B's next edit or a session reload. A host that sets B back to exactly that stale value is ignored by JUCE's VST3 controller. | **Mirrored and told** (as decided 2026-11-22): the host told of B from the timer; a latch host records a copy of A's lane on B up to 33 ms late, and re-records it every pass; a host that overrides then disables B's lane (Table 4); unlinked later, the copy plays 33 ms late (−19.3 dB). **Not mirrored**: VST3's rule kept to the letter; the host's lane moves its own row, so the pair parts under automation (−7.2 dB) while the switch says linked. | AL5 |
| 7 | **Two lanes that differ while linked** | **Accepted, and documented for the user**: linked, automate one part. Each lane's steps move both parts, and where both deliver in one block the one delivered last wins. | No rule gives either lane's sound (−10.9 / −25.3 dB, Table 3). A priority (part A's lane wins) would silence a lane the host plays, the trap task 6 found in refusing the host's values. | Part A's lane wins; not mirrored (recommendation 6's alternative). | AL5 |
| 8 | **After a load leaves a linked pair unequal** (a locked row) | **The next edit equalises the knob edited**, not its part's other three. | The lock was the user's; one edit shouldn't undo three of its knobs. Both behave as designed (the test). | Its part's four. | AL7 |
| 9 | **Where it is built** | **`libs/interop`**: a generic link of row pairs and an on flag: a point mirrored, a change mirrored, a load's rows marked so the drain skips them; the gesture helpers for a drag. **`plugin/`**: the four pairs, the cell and its session name, the switch's copy from the part shown. | The library knows nothing about Brutalis. The pairs are the plugin's, as task 6's parts are. | | |
| 10 | **Validation** | pluginval and auval as the plugin's tests run them (done here, with the link on: passed). **One host by hand**, for the owner: REAPER (below). M1.12 repeats it in the hosts it validates. | The validators don't record automation. | | |
| 11 | **The demo** | AL2, AL3, AL5 and AL7 (inventory) as before; AL5's "does B's lane record too?" now names what each answer would mean. | | | AL2, AL5, AL7 |

**Choices for the project owner:** 1 (the switch: a cell, or a non-automatable row) and 6 (the host's automation: mirrored and not told, mirrored and told as decided, or not mirrored).

### One host by hand (REAPER)

With the experiment's build (`tests/plugin/link/try-link.sh <dir>`, then the VST3 in `<dir>/build/debug/plugin/brutalis_artefacts/Debug/VST3`), the link on from construction, mirrored and told:

1. A track with Brutalis, a held chord, B1 given one voice (B1 Voices 1).
2. Arm "AmpEnv A Sustain" and "AmpEnv B Sustain" for automation. Draw steps on A's lane only. Track mode **Read**: play. B's knob in REAPER's generic view follows A's. Check that no B lane appears.
3. Mode **Latch**: play. Does B's lane fill with A's steps, and how late? (Table 2: up to a timer tick.)
4. Mode **Touch**: drag A's Sustain in the generic view. Does REAPER record B too? (The generic view sets A only, so the experiment's B is mirrored and told outside a gesture: Table 1's second column.)
5. Play again in **Read**: does anything move by itself?

## The project owner's decision (2026-12-07)

The project owner chose every recommendation ("do recommended"; Decisions log), both choices included:
- **The switch (1): a patch cell**, as the 20 modulation menus are: saved with the patch and the session (`amp_env.link`, a tracked session name), loaded by task 6's load, lockable as a cell. Not a host parameter: not automatable, not learnable, no CC.
- **Where mirroring happens (2): at each edit's source**: the editor's drag, the host's value outside playback, the host's points, a CC. A load (a preset, a program change, Init, Randomize, Copy to Part, a panel's Paste) and a session restore mirror nothing.
- **The editor's drag (3): both rows inside a gesture each**, opened and closed together, both values told as set.
- **Turning on (4):** each copied knob begin, set and end in a row. Turning off changes nothing.
- **CCs (5):** mirrored as the partner's point at the CC's sample, both rows told from the timer.
- **The host's automation (6): mirrored, the host not told.** The partner takes the lane's points at their samples and its parameter is set, but the host isn't told of it; its view of the partner stays at the last value it was told until the partner's next edit or a session reload.
- **Two lanes that differ while linked (7):** accepted, and documented for the user.
- **After a load leaves a linked pair unequal (8):** the next edit equalises the knob edited only.
- **The code (9):** a generic row link in `libs/interop`; the four pairs, the cell and its session name in `plugin/`.
- **Validation (10):** pluginval and auval as the plugin's tests run them; one host by hand (REAPER, [the procedure](#one-host-by-hand-reaper)) for the project owner, repeated in M1.12's hosts.
- **The demo (11):** AL2, AL3, AL5 and AL7 for M1.13.

## As built

Stage 2 (2026-12-07) built the decision, with the tests written before the code was compiled. The plugin, with the link in it, is the stage-1 prototype's decided settings to the bit: the audio, every message the host hears in order, and every row's value at the end. The script runs every edit path in turn with a chord held:
- turning on with two of B's knobs apart;
- the host's lane on A's Sustain;
- CC 77;
- the host setting B's Release;
- a drag of A's Attack;
- a load with B's Attack and the switch locked;
- the host then setting A's Attack.

All 19 deliberate breaks were caught, two of them only after a test was strengthened (marked):
- the host's points not mirrored;
- a CC not mirrored;
- the drain not mirroring;
- the drain's mirror telling the host;
- a CC's partner not told;
- a load's rows mirrored;
- a restore's rows mirrored;
- the switch not saved;
- the switch not restored;
- a load ignoring the switch;
- `patch()` without the switch;
- turning on ignoring the part shown;
- turning off copying the values back (missed at first: the test turned the link off only with every pair equal; it now leaves a pair apart first);
- no gesture for the partner;
- the dragged partner not told;
- turning on without a gesture;
- a load's mark left behind while unlinked (missed by the plugin's tests at first; a new case loads unlinked, links, then edits);
- an edit equalising its part's four;
- the switch on a panel.

Two more breaks were written wrongly at first: one that the compiler rejected as dead code, and one whose pattern matched nothing. Both were rewritten and caught.

**In `libs/interop`** (`anoesis::interop`, [parameters/row_link.hpp](../../libs/interop/anoesis_interop/parameters/row_link.hpp)), knowing nothing about Brutalis:
- `RowLink`: pairs of rows (`pair()`, before any thread uses it; a row in one pair at most) and an atomic switch (`setOn()`, `on()`). `mirrorOf(row)` is the row's partner while on and none otherwise. The owner calls it where an edit arrives as points (the host's, a CC's).
- **A load's rows:** `markLoaded(row)`, called before the row is set, so the change's dirty mark publishes it. `mirrorChange()`, called by the drain for each changed row, takes the mark (on or off) and mirrors nothing for it. Otherwise, while on, it sets the partner to the row's host value with `setValue()` if the two differ, which doesn't tell the host. The partner's own change then drains and finds the pair equal.
- **The editor's drag:** `beginEdit()`, `edit()` and `endEdit()` open the partner's gesture with the dragged row's, tell both values as they are set (`setValueNotifyingHost()`), and close the partner's with the dragged row's. A partner whose gesture the link opened is closed even if the link has been turned off since.
- **`turnOn(from)`:** each pair's other row takes the `from` side's value, each row that changes in a gesture of its own (begin, set and end in a row), and then the switch goes on. Already on, nothing moves.
- Every call but the editor's and `turnOn()` is lock-free and allocates nothing, on any thread.

**In `plugin/`**:
- [amp_link.hpp](../../plugin/source/amp_link.hpp): `ampEnvelopePairs()`, each of part A's four amp envelope rows with part B's same knob (task 6's `counterpart()`), A's first.
- [locking.hpp](../../plugin/source/locking.hpp): **the switch is the patch's 21st cell** (`linkCell`, after the 20 menus; 0 off, 1 on), named `amp_env.link`. `initPatch()` has it off. `lockLayout()` names it, so it is lockable on its own, but no part or panel holds it: an amp envelope panel's lock doesn't lock the link.
- [session_layout.hpp](../../plugin/source/session_layout.hpp): `amp_env.link` in the session's `menus` section, `on` or `off`, in the tracked list [session_names.txt](../../tests/golden/parameters/session_names.txt).
- [plugin_processor.hpp](../../plugin/source/plugin_processor.hpp) holds a `RowLink` over the four pairs:
  - **`setAmpLink(on)`** (the message thread): on, `turnOn()` from the part shown (Part select); off, the switch alone.
  - **`beginDrag()`, `drag()`, `endDrag()`**: the editor's drag of any row, through the link (M1.11's knobs call them).
  - **The host's points** (`hostPoint()`, the shims): while linked, the partner takes the same point at the same sample. JUCE's wrapper then sets the row to its last point, and the drain sets the partner to it. The host is told of neither.
  - **A CC** (`takeControlChanges()`): while linked, the partner's point at the CC's sample, and the partner set at the block's end and told from the timer, as the CC's own row is.
  - **The drain**: `mirrorChange()` for each changed row, so a host's value or the generic editor's reaches the partner at the block's start, the host not told. A partner that takes points this block keeps them.
  - **Loads and restores**: `applyLoad()` marks each row it sets, on the audio thread or the timer's. A session restore marks every row. So neither mirrors, and a pair a load or a session left apart stays apart until the next edit of one of its knobs.
  - **The switch in the patch**: `patch()` holds it; a load sets it as stored (`setPatchCell()`) and copies nothing; a patch without the cell (an older one) keeps it, as task 6's load keeps any cell a short patch lacks.
  - **The session**: saved and restored under `amp_env.link`. A session without it restores unlinked, as a menu it lacks restores at None.

**The tests.**
- [tests/interop/row_link_test.cpp](../../tests/interop/row_link_test.cpp) (`[link]`, 6 cases): pairs; the switch; the drain's mirror (off, on and quiet, a load's change once, the mark taken while off, an unequal pair equalising one row); the drag's gestures (on, off, turned off mid-drag, a partner already equal); turning on from either side; no allocation.
- [tests/plugin/amp_link_test.cpp](../../tests/plugin/amp_link_test.cpp) (`AmpEnv link:`, 10 cases):
  - the pairs and the cell;
  - **the prototype to the bit**;
  - a host's lane on one part plays as both lanes, and the host hears nothing of either;
  - a CC plays as both parts' CCs, both told once from the timer;
  - turning on with either part shown, each copied knob in a gesture of its own, and off leaving both;
  - the drag's six messages;
  - a load, by a block or by the timer, mirroring nothing, then the next edit equalising its own knob;
  - a load while unlinked leaving no mark behind: linked afterwards, the next edit mirrors;
  - the switch in the session, in a load and in a short patch;
  - no allocation.
- Task 6's tests: the patch's cells now end with the switch (off), and the layout test checks that every menu is on one panel and the switch on none.

Mirroring is the prototype's, line for line, so stage 1's cost stands (Table 5: nothing measurable).

**Not yet seen:** one host by hand (REAPER, [the procedure](#one-host-by-hand-reaper)), left for the project owner and repeated in each host M1.12 validates. The procedure still uses the stage-1 experiment build (the link told, on from construction); against the plugin as built, turn the link on first (it has no control until M1.11: a session saved with `amp_env.link` on, or a test build), and expect B's view in step 2 to stay where it was told last.

## What this pushes on

- **M1.10 (presets):** the cell (`linkCell`, `amp_env.link`) travels in the patch, so Init, Randomize and Copy to Part set it as they set a menu. Randomize draws A's four and mirrors them (decided 2026-11-22). That makes Randomize an edit of the envelope as well as a load: it must build an equal pair in the patch it loads, not rely on mirroring, because a load mirrors nothing (recommendation 2). A preset with the link on and A ≠ B loads as stored. The decided rule that part A wins is the preset loader's job (in the patch it builds), not the link's.
- **M1.11 (the GUI):** the link button by the amp envelopes calls `setAmpLink()`. Every knob's drag goes through `beginDrag()`, `drag()` and `endDrag()`, not JUCE's generic editor, so a linked envelope knob opens its partner's gesture. The other part's knobs read their parameters, which the link moves.
- **M1.12 (validation):** what hosts record when the plugin tells them of a change (LK6, MC5, and here Tables 2 and 4), in each host validated. Recommendation 6 was chosen: also check what each host shows for B while A's lane plays (its last told value), and the REAPER procedure above.
- **Task 5's timer lateness (MC5):** a CC's own lane is recorded up to a tick late. Recommendation 6's alternative has the same cause.

## References

- Steinberg, VST 3 Developer Portal, [Parameters and Automation](https://steinbergmedia.github.io/vst3_dev_portal/pages/Technical+Documentation/Parameters+Automation/Index.html) (read 2026-12-07).
- JUCE forum: [VST3 program parameter does not record automation](https://forum.juce.com/t/bug-vst3-program-parameter-does-not-record-automation/43254) (2020–2021); [VST3 parameter updates: automation vs. host refresh](https://forum.juce.com/t/vst3-parameter-updates-automation-vs-host-refresh/67373) (2025).
- Ableton: [Lag/CPU spikes when changing presets in VST3 plugins](https://ableton.github.io/plugins/vst3-preset-recall-lag); Live 12 manual, [Automation](https://www.ableton.com/en/live-manual/12/automation/).
- JUCE 9.0.5: `juce_audio_plugin_client_VST3.cpp` (`setValueAndNotifyIfChanged`, `inParameterChangedCallback`, `Param::setNormalized`, `paramChanged`, `beginGesture`, `processParameterChanges`, `outputParameterChanges`), `juce_audio_plugin_client_AU_1.mm` (`SetParameter`, `audioProcessorParameterChanged`, `sendAUEvent`, the parameter flags), `juce_AudioProcessorParameter.cpp`.
- [dsp/amp-envelope-link.md](../dsp/amp-envelope-link.md) (M1.4 task 6: the parameter link and its decision); [locking.md](locking.md) (loads, locks, the load's snapshot); [midi-control.md](midi-control.md) (CCs as points, the host told from the timer); [host-bridge.md](host-bridge.md) (points at their samples, the shims); [session-state.md](session-state.md) (the cells).
- Inventory: [§4, AmpEnv A/B link](../reference/sylenth1-features.md#ampenv-ab-link) (AL1–AL10).
