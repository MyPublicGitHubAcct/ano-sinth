// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "voice_internals.hpp"

// Explicit instantiation may name private members ([temp.spec]), which is how
// a test reaches the voice's without changing it.
namespace anoesis::test::state
{

namespace
{

using V = dsp::Voice<>;

// A tag per member, none a template: GCC warns about a template's friend
// that isn't one (-Wnon-template-friend).
struct GridPosition
{
    using Type = std::size_t V::*;
    friend Type reach(GridPosition member) noexcept;
};
struct SegmentBegun
{
    using Type = bool V::*;
    friend Type reach(SegmentBegun member) noexcept;
};
struct Lfos
{
    using Type = std::array<dsp::Lfo, 2> V::*;
    friend Type reach(Lfos member) noexcept;
};
struct LfosAtStart
{
    using Type = std::array<dsp::Lfo, 2> V::*;
    friend Type reach(LfosAtStart member) noexcept;
};
struct LfoWave
{
    using Type = std::array<std::array<float, 32>, 2> V::*;
    friend Type reach(LfoWave member) noexcept;
};
struct LfoOffsetBefore
{
    using Type = std::array<float, 2> V::*;
    friend Type reach(LfoOffsetBefore member) noexcept;
};
struct LfoOffset
{
    using Type = std::array<float, 2> V::*;
    friend Type reach(LfoOffset member) noexcept;
};
struct Compiler
{
    using Type = dsp::modulation::RouteCompiler V::*;
    friend Type reach(Compiler member) noexcept;
};
struct FadeFrom
{
    using Type = dsp::modulation::CompiledRoutes V::*;
    friend Type reach(FadeFrom member) noexcept;
};
struct Fading
{
    using Type = bool V::*;
    friend Type reach(Fading member) noexcept;
};
struct GridSums
{
    using Type = dsp::modulation::Sums V::*;
    friend Type reach(GridSums member) noexcept;
};
struct Live
{
    using Type = std::array<bool, dsp::modulation::sourceCount> V::*;
    friend Type reach(Live member) noexcept;
};

template <typename M, M::Type Pointer>
struct Expose
{
    friend M::Type reach(M /*member*/) noexcept
    {
        return Pointer;
    }
};

template struct Expose<GridPosition, &V::gridPosition>;
template struct Expose<SegmentBegun, &V::segmentBegun>;
template struct Expose<Lfos, &V::lfos>;
template struct Expose<LfosAtStart, &V::lfoAtSegmentStart>;
template struct Expose<LfoWave, &V::lfoWave>;
template struct Expose<LfoOffsetBefore, &V::lfoOffsetBefore>;
template struct Expose<LfoOffset, &V::lfoOffsetNow>;
template struct Expose<Compiler, &V::compiler>;
template struct Expose<FadeFrom, &V::fadeFrom>;
template struct Expose<Fading, &V::fading>;
template struct Expose<GridSums, &V::gridSums>;
template struct Expose<Live, &V::live>;

} // namespace

VoiceInternals internalsOf(dsp::Voice<>& voice) noexcept
{
    return {
        .gridPosition = voice.*reach(GridPosition{}),
        .segmentBegun = voice.*reach(SegmentBegun{}),
        .lfos = voice.*reach(Lfos{}),
        .lfoAtSegmentStart = voice.*reach(LfosAtStart{}),
        .lfoWave = voice.*reach(LfoWave{}),
        .lfoOffsetBefore = voice.*reach(LfoOffsetBefore{}),
        .lfoOffsetNow = voice.*reach(LfoOffset{}),
        .gridSums = voice.*reach(GridSums{}),
        .compiler = voice.*reach(Compiler{}),
        .fadeFrom = voice.*reach(FadeFrom{}),
        .fading = voice.*reach(Fading{}),
        .live = voice.*reach(Live{}),
    };
}

} // namespace anoesis::test::state
