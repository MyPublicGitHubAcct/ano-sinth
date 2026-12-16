// The module's single compilation unit. It includes every implementation file
// in the module (JUCE module format: docs/development/project-structure.md).

#include "anoesis_gui.hpp"

#include "controls/control.cpp"
#include "controls/controls.cpp"
#include "controls/interaction.cpp"
#include "controls/tile.cpp"
#include "core/library.cpp"
#include "displays/displays.cpp"
#include "displays/read_only_text.cpp"
#include "files/asker.cpp"
#include "files/worker.cpp"
#include "menus/menu.cpp"
#include "refresh/refresher.cpp"
#include "sizing/zoom.cpp"
#include "testing/headless.cpp"
#include "theme/theme.cpp"
#include "theme/theme_look.cpp"
