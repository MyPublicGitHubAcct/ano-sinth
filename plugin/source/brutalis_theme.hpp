// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <anoesis_gui/anoesis_gui.hpp>

namespace brutalis
{

/// Brutalis's look (D9, decided 2026-12-13: C. Drafting;
/// docs/gui/design.md#as-built): paper panels, ink outlines, a needle, one
/// blue, a vermilion focus ring, and IBM Plex Sans Condensed with IBM Plex
/// Mono, embedded (plugin/fonts, OFL 1.1). Each call loads the fonts afresh:
/// the editor holds one.
[[nodiscard]] anoesis::gui::Theme brutalisTheme();

} // namespace brutalis
