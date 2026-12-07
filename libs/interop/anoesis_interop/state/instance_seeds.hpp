// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <cstdint>

namespace anoesis::interop
{

/// The random seeds the live instances in this process hold
/// (docs/interop/session-state.md#as-built). A host duplicates a track by
/// copying an instance's state into a new one while the original lives: a
/// restored seed some other instance already holds is that case, and the
/// copy keeps its own seed (and so its own drift). Thread-safe (a lock; never
/// the audio thread).
class InstanceSeeds
{
public:
    /// An instance takes `seed` (a seed may be held more than once).
    static void hold(std::uint64_t seed);
    /// An instance lets go of one hold of `seed`.
    static void release(std::uint64_t seed);
    /// An instance moves from `from` to `to`.
    static void move(std::uint64_t from, std::uint64_t to);
    /// Whether any instance holds `seed`.
    [[nodiscard]] static bool isHeld(std::uint64_t seed);
};

} // namespace anoesis::interop
