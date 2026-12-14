# How-to guides

The write-ups in [docs/dsp/](../dsp/) record **what** was built and **why**: the theory, the evidence, the candidates, the measurements and the decision for each component. The guides here record **how**: the process used to take a component from "Sylenth1 has one of these" to a tested class in `libs/dsp`. A reader should be able to take a new component of the same kind through the same process in this codebase by following its guide.

## The guides

| Guide | Covers | Status |
|---|---|---|
| [The common process](component-process.md) | The five steps every component goes through (identify, prototype, measure, build, document), the stage 1 → decision → stage 2 rhythm, the three commits of a task, and the techniques every kind shares: the test harness, bit-for-bit renders, block-size independence, deliberate breaks, the click measure, CPU baselines, and the tooling's traps. | Written 2026-11-29 |
| [Effects](effects.md) | A master effect (M1.7): the invariants every effect keeps, the prototype's standard axes and process loop, the measurements that decided each question, the reverb worked through all five steps, the decisions every effect raised and what decided them, and the pitfalls tasks 1–5 found. | Written 2026-11-29 from tasks 1–5; tasks 6–8 add to it |
| [The engine](engine.md) | Integrating decided parts into the engine (M1.8): hand-offs as requirements, the test assemblies as references, the event script and its busy form, what the framework delivers, the measurements of wiring, block independence, order, buffers and splits, building it against the decision, and the pitfalls task 1 found. | Begun 2026-12-03 from task 1 (both stages); each task adds to it |
| [Interop and presets](interop.md) | The layer between the host and the engine (M1.9) and presets (M1.10): the library/plugin split, the host and JUCE as evidence, permanent names on tracked lists, front ends on the previous task's plugin, the measurements that decided each question, the parameter table worked through all five steps, the common decisions, and the pitfalls M1.9 and M1.10 found. | Begun 2026-12-07 from M1.9's seven tasks and M1.10 task 1's stage 1; M1.10 task 2's stage 1 added to it (2026-12-08), task 3's stage 1 (2026-12-11) and task 4's stage 1 (2026-12-11); each task adds to it |
| [The GUI](gui.md) | The editor and `libs/gui` (M1.11): polling not listening, the window as half the system, headless images and synthetic events beside hidden reports that open a window, probes of their own for what the build can't hold, the repaint worked through, the common decisions, and the pitfalls task 1 found. | Begun 2026-12-12 from M1.11 task 1's stage 1; each task adds to it |
| [Validation](validation.md) | The plugin where users meet it (M1.12): the built bundle through its real entry points, the formats' specifications and JUCE's wrappers as evidence, probe hosts that print what a host reads and never the identity, renders compared byte for byte, offline rendering worked through. | Begun 2026-12-14 from M1.12 task 1's stage 1; each task adds to it |

Planned (PLAN.md, Phase 4, How-to guides): oscillators and waveforms (M1.1), envelopes, LFOs and tempo sync (M1.2), filters (M1.3), the voice (M1.4), modulation (M1.5), the arpeggiator and step sequencer (M1.6), and later Phase 2 additions, Phase 3 optimisation and Phase 5's Rack modules.

## What every guide covers

- **The process, step by step**, in the order the work runs. The common process holds the steps every kind shares; a kind's guide adds only what differs for that kind, and links back rather than repeating.
- **Worked examples** from this codebase, with file and commit links: at least one real component followed through all five steps, quoting its actual evidence, numbers and decision.
- **Common decisions:** the questions every component of the kind raises, the options seen so far, and what decided each.
- **Things to watch out for:** the checks that catch a problem before it ships.
- **Pitfalls to avoid:** problems measurement found here, each with what went wrong, how it was found, and the fix.
- **A checklist**, and links to the write-ups the guide draws on.

## Reading order

1. [The common process](component-process.md), once.
2. The guide for the kind you're building, with its worked example open beside it.
3. The `docs/dsp/` write-ups the guide links to, for the theory.

## Keeping them current

A guide changes in the same commit as any work that teaches it something new: a new example, a decision that went another way, a check that caught something, a pitfall (PLAN.md, Definition of done, item 5). If a task's process differed from the guide, either the guide was wrong or the task was; say which in the commit.
