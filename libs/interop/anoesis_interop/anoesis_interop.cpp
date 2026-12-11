// The module's single compilation unit. It includes every implementation file
// in the module (JUCE module format: docs/development/project-structure.md).

#include "anoesis_interop.hpp"

#include "core/library.cpp"
#include "host/automation_timeline.cpp"
#include "host/transport_reader.cpp"
#include "midi/cc_laws.cpp"
#include "midi/cc_map.cpp"
#include "midi/cc_pickup.cpp"
#include "parameters/dirty_bits.cpp"
#include "parameters/parameter.cpp"
#include "parameters/parameter_binding.cpp"
#include "parameters/parameter_spec.cpp"
#include "parameters/row_link.cpp"
#include "presets/patch_load.cpp"
#include "presets/preset_bank.cpp"
#include "presets/preset_file.cpp"
#include "presets/program_change.cpp"
#include "state/instance_seeds.cpp"
#include "state/session_state.cpp"
#include "state/state_cells.cpp"
#include "state/user_settings_file.cpp"
