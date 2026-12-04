// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// For task 3's prototype only (state_candidates.hpp): the parts of dsp::Voice
// that a tempo-synced LFO and a ramped LFO Offset need and that the voice
// doesn't offer yet. The prototype runs the library's voice as it is and
// corrects these at its grid points, so stage 1 changes nothing in libs/dsp.
// Reached through an explicit instantiation (which may name private members),
// in one source file.

#pragma once

#include <anoesis/dsp/control/lfo.hpp>
#include <anoesis/dsp/modulation/registry.hpp>
#include <anoesis/dsp/modulation/route_compiler.hpp>
#include <anoesis/dsp/modulation/routing.hpp>
#include <anoesis/dsp/voice/voice.hpp>

#include <array>
#include <cstddef>

namespace anoesis::test::state
{

/// References into one voice, made and dropped within a call.
struct VoiceInternals // NOLINTBEGIN(cppcoreguidelines-avoid-const-or-ref-data-members)
{
    std::size_t& gridPosition;
    bool& segmentBegun;
    std::array<dsp::Lfo, 2>& lfos;
    std::array<dsp::Lfo, 2>& lfoAtSegmentStart;
    std::array<std::array<float, 32>, 2>& lfoWave;
    std::array<float, 2>& lfoOffsetBefore;
    std::array<float, 2>& lfoOffsetNow;
    dsp::modulation::Sums& gridSums;
    dsp::modulation::RouteCompiler& compiler;
    dsp::modulation::CompiledRoutes& fadeFrom;
    bool& fading;
    std::array<bool, dsp::modulation::sourceCount>& live; ///< a mod envelope or LFO running
}; // NOLINTEND(cppcoreguidelines-avoid-const-or-ref-data-members)

[[nodiscard]] VoiceInternals internalsOf(dsp::Voice<>& voice) noexcept;

} // namespace anoesis::test::state
