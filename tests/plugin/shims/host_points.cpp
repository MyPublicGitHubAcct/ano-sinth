// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "host_points.hpp"

namespace brutalis::shim
{

Shim*& creatingShim() noexcept
{
    thread_local Shim* creating = nullptr;
    return creating;
}

} // namespace brutalis::shim
