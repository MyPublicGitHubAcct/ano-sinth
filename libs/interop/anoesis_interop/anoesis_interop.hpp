/*
 BEGIN_JUCE_MODULE_DECLARATION

  ID:                 anoesis_interop
  vendor:             anoesis
  version:            0.1.0
  name:               Anoesis Interop
  description:        Parameter binding, preset and bank I/O, MIDI learn, and host sync.
  license:            See the repository LICENSE
  minimumCppStandard: 23

  dependencies:       juce_audio_processors

 END_JUCE_MODULE_DECLARATION
*/

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "core/library.hpp"
#include "host/automation_timeline.hpp"
#include "host/transport_reader.hpp"
#include "midi/cc_laws.hpp"
#include "midi/cc_map.hpp"
#include "midi/cc_pickup.hpp"
#include "midi/key_queue.hpp"
#include "parameters/dirty_bits.hpp"
#include "parameters/parameter.hpp"
#include "parameters/parameter_binding.hpp"
#include "parameters/parameter_spec.hpp"
#include "parameters/row_link.hpp"
#include "presets/patch_load.hpp"
#include "presets/preset_actions.hpp"
#include "presets/preset_bank.hpp"
#include "presets/preset_file.hpp"
#include "presets/program_change.hpp"
#include "state/instance_seeds.hpp"
#include "state/published.hpp"
#include "state/session_state.hpp"
#include "state/state_cells.hpp"
#include "state/user_settings_file.hpp"
