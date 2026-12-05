# The engine: architecture overview

The engine (M1.8) is the `Synth` in `libs/dsp` that combines everything M1.1–M1.7 built: the voices and their allocator, the modulation state, the arpeggiator, the master effects, and the output stages. It takes MIDI and parameter events in, at samples, and produces stereo audio out. It knows nothing about the host. The plugin (M1.12), through the parameter layer (M1.9), turns host values into the library units the engine takes.

This page is the map. Each task's write-up holds its theory, measurements and decisions:

| Task | Write-up | Status |
|---|---|---|
| 1. The frame: events, the block split, the mixer and the output stages | [engine-events.md](engine-events.md) | Done (2026-12-03): [`Synth`](../../libs/dsp/include/anoesis/dsp/engine/synth.hpp) |
| 2. MIDI in: the arpeggiator router, the allocator's events, the tempo | [engine-midi.md](engine-midi.md) | Stage 1 done and decided (2026-12-03): notes per MIDI channel, then stage 2 |
| 3. The modulation state, and the modulation knobs | [engine-modulation.md](engine-modulation.md) | Done (2026-12-04) |
| 4. The master effects, the global destinations and the at-rest check | [engine-effects.md](engine-effects.md) | Done (2026-12-04) |
| 5. The v3 oversampling options | [engine-oversampling.md](engine-oversampling.md) | Done (2026-12-04) |
| 6. The render tool and golden renders | [golden-renders.md](golden-renders.md) | Done (2026-12-05) |
| 7. The CPU baselines | [engine-baselines.md](../performance/engine-baselines.md) | Done (2026-12-05): every patch at 1× and 2× tracked, `tools/bench.sh "[engine-patches]"` |

## The signal and control flow

The signal flows top to bottom; the control (events and ramps) comes in from the left. Dashed parts belong to later tasks.

```
 host block (n samples, any n)                  events at samples (sorted)
        │                                        │
        │      ┌─────────────────────────────────┴───────────────────────────────┐
        │      │ the engine splits its block at each event that changes what a   │
        │      │ stage reads, and applies the event there (task 1)               │
        │      └──┬──────────────┬───────────────────┬──────────────────────┬────┘
        │         │ MIDI         │ voice knobs        │ effect knobs,         │ Main Volume
        │         ▼              ▼                    │ switches (task 4)     │
        │  ┌ ─ ─ ─ ─ ─ ─ ┐  global ramps the        │                       │
        │    ArpRouter     voices read: Cutoff,      │                       │
        │  │ (task 2)    │  Resonance, Filter        │                       │
        │   ─ ─ ─ ┬ ─ ─ ─   Control, Mix A/B, Solo;  │                       │
        │         │ notes   setters on every voice   │                       │
        │         ▼         (oscillators, amp envs,  │                       │
        │  ┌──────────────┐ filters)                 │                       │
        └─►│VoiceAllocator│◄────────┘                │                       │
           │ 16 × Voice   │◄─ ─ ─ modulation state (Patch, SourceContext,    │
           └──────┬───────┘       wheel, pressure, free LFOs; task 3)        │
                  │ summed stereo bus                                        │
                  ▼                                                          │
           ┌─────────────────────┐◄──────────────────┘                       │
           │ MasterEffects       │    global destinations on the absolute    │
           │ (task 4: 7 effects) │    32-sample grid (task 4)                │
           └──────────┬──────────┘                                           │
                      ▼                                                      │
                 Decimator (task 5: everything above runs at N×)             │
                      ▼                                                      │
               ┌────────────┐◄────────────────────────────────────────────────┘
               │ MainVolume │
               └─────┬──────┘
                     ▼
             ┌───────────────┐   ┌─────────────┐
             │StereoPeakMeter│──►│ OutputGuard │──► out (nothing clips)
             └───────────────┘   └─────────────┘
```

## What holds across the engine

M1.8's invariants (PLAN.md):
- the output doesn't depend on the host's block size, across a long silence too;
- nothing allocates after `prepare()`;
- with every effect off and the init patch, the engine renders exactly as the test assemblies it replaces;
- `libs/dsp` stays free of JUCE;
- nothing clips, and `OutputGuard`'s count is 0 in every test;
- one seed makes every render the same on every run.

## References

- PLAN.md, M1.8: the tasks, the invariants, and every hand-off each task absorbs.
- [engine-events.md](engine-events.md): task 1.
- [engine-midi.md](engine-midi.md): task 2.
- [engine-modulation.md](engine-modulation.md): task 3.
- [engine-effects.md](engine-effects.md): task 4.
- [engine-oversampling.md](engine-oversampling.md): task 5.
- [golden-renders.md](golden-renders.md): task 6.
- [engine-baselines.md](../performance/engine-baselines.md): task 7.
