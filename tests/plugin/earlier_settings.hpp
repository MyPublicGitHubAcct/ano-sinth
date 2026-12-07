// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The settings the plugin ran at before M1.9 task 4 applied the decided ones
// (docs/interop/session-state.md#as-built): drift off, the engine at the
// host's rate. The earlier stages' prototypes model that engine, so the
// tests that compare the plugin with them to the bit give it these.

#pragma once

#include "instance_settings.hpp"

namespace anoesis::test
{

[[nodiscard]] inline brutalis::InstanceSettings earlierSettings() noexcept
{
    return brutalis::InstanceSettings{.masterTuneHz = 440.0f, .driftCents = 0.0f, .realtime = 1, .render = 1};
}

} // namespace anoesis::test
