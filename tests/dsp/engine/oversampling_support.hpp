// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Renders through the oversampling prototype (oversampling_candidates.hpp),
// for its tests, its report and its benchmark (M1.8 task 5, stage 1).

#pragma once

#include "effects_events.hpp"
#include "oversampling_candidates.hpp"

#include <anoesis/test/buffer.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace anoesis::test::os
{

using engine::Setup;

/// The prototype as fx::renderSynth() configures and runs the Synth.
template <typename F>
fx::SynthRender renderOversampled(const Settings& settings, const Setup& s, const std::vector<fx::FxIn>& script,
                                  const F& configure, const midi::Arp& arp = midi::arpOff())
{
    auto unit = std::make_unique<OversampledSynth>(engine::table(), settings);
    unit->engine().voices().forEachVoice([&](lib::Synth::Voice& v) { engine::apply(v, s.patch); });
    unit->engine().voices().setPolyphony(s.polyphony);
    for (std::uint8_t k = 0; k < 2; ++k)
    {
        unit->setImmediately(lib::Param::cutoff, s.patch.cutoff, k);
        unit->setImmediately(lib::Param::resonance, s.patch.resonance, k);
    }
    unit->engine().configureArp(arp.pattern, arp.steps, arp.clock);
    configure(*unit);
    unit->prepare({.sampleRate = s.sampleRate, .maxBlockSize = s.maxBlock, .numChannels = 2});
    auto timed = fx::sorted(script);
    timed.insert(timed.begin(), fx::in(state::input(midi::tempo(0, arp.bpm))));
    const auto events = fx::toLibrary(timed);
    const auto blocks = engine::intoBlocks(std::span<const lib::EngineEvent>{events}, s.length, s.hostBlock);
    fx::SynthRender r;
    r.out = Buffer{2, s.length};
    for (std::size_t b = 0; b < blocks.size(); ++b)
    {
        const auto start = b * s.hostBlock;
        const auto n = std::min(s.hostBlock, s.length - start);
        const AllocationCounter counter;
        unit->process(r.out.block().subBlock(start, n), blocks[b]);
        r.allocations += counter.count();
    }
    r.dropped = unit->engine().dropped();
    r.guard = unit->guardCount();
    return r;
}

inline fx::SynthRender renderOversampled(const Settings& settings, const Setup& s, const std::vector<fx::FxIn>& script,
                                         const midi::Arp& arp = midi::arpOff())
{
    return renderOversampled(settings, s, script, [](OversampledSynth&) {}, arp);
}

} // namespace anoesis::test::os
