// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio
//
// Includes every public header, so that:
//   - each header is proven self-contained (it compiles with nothing before it);
//   - header-only code is compiled with the library's own flags, including
//     -Wdouble-promotion (cmake/AnoesisCompiler.cmake), which the tests skip.
// Add every new public header here.

#include <anoesis/dsp/control/adsr.hpp>
#include <anoesis/dsp/control/host_tempo.hpp>
#include <anoesis/dsp/control/lfo.hpp>
#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/control/smoother.hpp>
#include <anoesis/dsp/control/stereo_gain.hpp>
#include <anoesis/dsp/core/audio_block.hpp>
#include <anoesis/dsp/core/denormals.hpp>
#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/core/simd.hpp>
#include <anoesis/dsp/effects/chorus.hpp>
#include <anoesis/dsp/effects/compressor.hpp>
#include <anoesis/dsp/effects/delay.hpp>
#include <anoesis/dsp/effects/delay_line.hpp>
#include <anoesis/dsp/effects/distortion.hpp>
#include <anoesis/dsp/effects/effects_chain.hpp>
#include <anoesis/dsp/effects/eq.hpp>
#include <anoesis/dsp/effects/phaser.hpp>
#include <anoesis/dsp/effects/reverb.hpp>
#include <anoesis/dsp/effects/waveshapers.hpp>
#include <anoesis/dsp/engine/effects_stage.hpp>
#include <anoesis/dsp/engine/engine_event.hpp>
#include <anoesis/dsp/engine/global_sources.hpp>
#include <anoesis/dsp/engine/synth.hpp>
#include <anoesis/dsp/filters/filter_control.hpp>
#include <anoesis/dsp/filters/keytrack.hpp>
#include <anoesis/dsp/filters/ladder_filter.hpp>
#include <anoesis/dsp/filters/ladder_solver.hpp>
#include <anoesis/dsp/generators/held_noise.hpp>
#include <anoesis/dsp/generators/white_noise.hpp>
#include <anoesis/dsp/library.hpp>
#include <anoesis/dsp/math/decibels.hpp>
#include <anoesis/dsp/math/fast_math.hpp>
#include <anoesis/dsp/math/pan.hpp>
#include <anoesis/dsp/math/pitch.hpp>
#include <anoesis/dsp/math/random.hpp>
#include <anoesis/dsp/math/wide.hpp>
#include <anoesis/dsp/modulation/controller_ramp.hpp>
#include <anoesis/dsp/modulation/registry.hpp>
#include <anoesis/dsp/modulation/route_compiler.hpp>
#include <anoesis/dsp/modulation/routing.hpp>
#include <anoesis/dsp/modulation/source_bound.hpp>
#include <anoesis/dsp/modulation/source_context.hpp>
#include <anoesis/dsp/oscillators/min_blep.hpp>
#include <anoesis/dsp/oscillators/oscillator_slot.hpp>
#include <anoesis/dsp/oscillators/phase.hpp>
#include <anoesis/dsp/oscillators/pitch_drift.hpp>
#include <anoesis/dsp/oscillators/slot_modulation.hpp>
#include <anoesis/dsp/oscillators/unison.hpp>
#include <anoesis/dsp/oscillators/volume_law.hpp>
#include <anoesis/dsp/oscillators/waveform.hpp>
#include <anoesis/dsp/output/main_volume.hpp>
#include <anoesis/dsp/output/output_guard.hpp>
#include <anoesis/dsp/output/peak_meter.hpp>
#include <anoesis/dsp/resampling/decimator.hpp>
#include <anoesis/dsp/resampling/halfband.hpp>
#include <anoesis/dsp/resampling/oversampler.hpp>
#include <anoesis/dsp/sequencing/arp_clock.hpp>
#include <anoesis/dsp/sequencing/arp_modes.hpp>
#include <anoesis/dsp/sequencing/arp_pattern.hpp>
#include <anoesis/dsp/sequencing/arp_router.hpp>
#include <anoesis/dsp/sequencing/arp_steps.hpp>
#include <anoesis/dsp/sequencing/arpeggiator.hpp>
#include <anoesis/dsp/sequencing/held_notes.hpp>
#include <anoesis/dsp/voice/mix_law.hpp>
#include <anoesis/dsp/voice/part_solo.hpp>
#include <anoesis/dsp/voice/voice.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>
