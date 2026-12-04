// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The master effects' prototype events (effects_candidates.hpp) as the
// library's engine::EngineEvents, and the Synth rendered from them, for the
// tests and the benchmark of the built Synth (M1.8 task 4, stage 2).

#pragma once

#include "effects_support.hpp"
#include "state_events.hpp"

#include <anoesis/dsp/engine/synth.hpp>

#include <anoesis/test/buffer.hpp>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace anoesis::test::fx
{

/// The library lists the effects' parameters in the prototype's order.
[[nodiscard]] constexpr lib::Param paramOf(FxParam p) noexcept
{
    return static_cast<lib::Param>(static_cast<std::size_t>(lib::Param::distortionOn) + static_cast<std::size_t>(p));
}
static_assert(paramOf(FxParam::count) == lib::Param::count);

[[nodiscard]] inline std::vector<lib::EngineEvent> toLibrary(const std::vector<FxIn>& script)
{
    std::vector<lib::EngineEvent> out;
    for (const auto& e : sorted(script))
    {
        if (e.isEffect)
        {
            out.push_back(state::parameter(e.offset, paramOf(e.param), e.value, e.index));
            continue;
        }
        auto in = e.state;
        in.offset = e.offset;
        in.in.offset = e.offset;
        const auto converted = state::toLibrary({in});
        out.insert(out.end(), converted.begin(), converted.end());
    }
    return out;
}

struct SynthRender
{
    Buffer out{2, 1};
    std::size_t dropped = 0;
    std::size_t guard = 0;
    std::size_t allocations = 0;
};

/// The Synth, configured as renderFx() configures the prototype; `each` sees
/// it after every host block, with the samples so far.
template <typename F, typename G>
SynthRender renderSynth(const Setup& s, const midi::Arp& arp, const std::vector<FxIn>& script, const F& configure,
                        const G& each)
{
    auto unit = std::make_unique<lib::Synth>(engine::table());
    unit->voices().forEachVoice([&](lib::Synth::Voice& v) { engine::apply(v, s.patch); });
    unit->voices().setPolyphony(s.polyphony);
    for (std::uint8_t k = 0; k < 2; ++k)
    {
        unit->setImmediately(lib::Param::cutoff, s.patch.cutoff, k);
        unit->setImmediately(lib::Param::resonance, s.patch.resonance, k);
    }
    unit->configureArp(arp.pattern, arp.steps, arp.clock);
    configure(*unit);
    unit->prepare({.sampleRate = s.sampleRate, .maxBlockSize = s.maxBlock, .numChannels = 2});
    auto timed = sorted(script);
    timed.insert(timed.begin(), in(state::input(midi::tempo(0, arp.bpm))));
    const auto events = toLibrary(timed);
    const auto blocks = engine::intoBlocks(std::span<const lib::EngineEvent>{events}, s.length, s.hostBlock);
    SynthRender r;
    r.out = Buffer{2, s.length};
    for (std::size_t b = 0; b < blocks.size(); ++b)
    {
        const auto start = b * s.hostBlock;
        const auto n = std::min(s.hostBlock, s.length - start);
        {
            const AllocationCounter counter;
            unit->process(r.out.block().subBlock(start, n), blocks[b]);
            r.allocations += counter.count();
        }
        each(*unit, start + n);
    }
    r.dropped = unit->dropped();
    r.guard = unit->guardCount();
    return r;
}

inline SynthRender renderSynth(const Setup& s, const std::vector<FxIn>& script, const midi::Arp& arp = midi::arpOff())
{
    return renderSynth(s, arp, script, [](lib::Synth&) {}, [](lib::Synth&, std::size_t) {});
}

} // namespace anoesis::test::fx
