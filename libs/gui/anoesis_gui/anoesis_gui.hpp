/*
 BEGIN_JUCE_MODULE_DECLARATION

  ID:                 anoesis_gui
  vendor:             anoesis
  version:            0.1.0
  name:               Anoesis GUI
  description:        Reusable JUCE UI components: knobs, LCD panel, meters, look-and-feel.
  license:            See the repository LICENSE
  minimumCppStandard: 23

  dependencies:       juce_gui_basics

 END_JUCE_MODULE_DECLARATION
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "controls/control_table.hpp"
#include "controls/knob.hpp"
#include "core/library.hpp"
#include "refresh/refresher.hpp"
#include "testing/headless.hpp"
