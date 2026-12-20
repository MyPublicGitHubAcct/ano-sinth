// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Shared by the chain's prototype tests, its report and its benchmark (M1.7
// task 8; docs/dsp/effects-chain.md): a stereo probe, the knobs every test
// uses for "every effect on", and a renderer that splits the host's blocks
// at a script's events.

#pragma once

#include "chain_candidates.hpp"

#include <anoesis/dsp/math/random.hpp>

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/signals.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <vector>

namespace anoesis::test::chain
{

/// Two notes on a decaying envelope on each channel (different on each),
/// a little noise, and `gap` samples of silence between the two halves.
inline Buffer probe(std::size_t n, float sampleRate, std::size_t gap = 0)
{
    Buffer b{2, n};
    const auto a = sine(220.0, sampleRate, n, 0.4);
    const auto c = sine(1367.0, sampleRate, n, 0.15);
    const auto d = sine(331.0, sampleRate, n, 0.45);
    dsp::Random random{29};
    const std::size_t half = (n - std::min(gap, n)) / 2;
    for (std::size_t i = 0; i < n; ++i)
    {
        const bool silent = i >= half && i < half + gap;
        const std::size_t t = i < half ? i : i - half - gap;
        const float env = silent ? 0.0f : std::max(0.0f, 1.0f - (static_cast<float>(t) / (0.6f * sampleRate)));
        b.channel(0)[i] = env * (a[i] + c[i] + (0.03f * random.nextBipolar()));
        b.channel(1)[i] = env * (d[i] - (0.5f * c[i]));
    }
    return b;
}

/// The first three effects' knobs at settings that do something, set at
/// once: on the Chain (the library's) or on Front (the prototypes).
template <typename C>
void configureFrontKnobs(C& chain)
{
    auto& dist = chain.distortion();
    dist.setAmountImmediately(4.0f);
    dist.setDryWetImmediately(0.7f);
    auto& ph = chain.phaser();
    ph.setCenterImmediately(5.0f);
    ph.setSpreadImmediately(4.0f);
    ph.setFeedbackImmediately(0.4f);
    ph.setDryWetImmediately(0.5f);
    ph.setLfoGain(3.0f);
    ph.setLfoRateHz(0.7f);
    auto& ch = chain.chorus();
    ch.setDelayImmediately(8.0f);
    ch.setDepthImmediately(0.5f);
    ch.setRateHz(0.9f);
    ch.setFeedbackImmediately(0.3f);
    ch.setDryWetImmediately(0.5f);
}

/// Every knob of every effect at a setting that does something, set at once:
/// on the prototype's Chain, or on anything with its accessors.
template <typename C>
void configureKnobs(C& chain)
{
    configureFrontKnobs(chain);
    auto& eq = chain.eq();
    eq.setBassImmediately(6.0f);
    eq.setBassFrequencyImmediately(120.0f);
    eq.setTrebleImmediately(4.0f);
    eq.setTrebleFrequencyImmediately(6000.0f);
    auto& rv = chain.reverb();
    rv.setSizeImmediately(0.4f);
    rv.setDampImmediately(0.3f);
    rv.setPredelayImmediately(12.0f);
    rv.setDryWetImmediately(0.3f);
    auto& dl = chain.delay();
    dl.setTimesImmediately(0.125f, 0.1875f);
    dl.setFeedbackImmediately(0.4f);
    dl.setDryWetImmediately(0.3f);
    auto& cp = chain.compressor();
    cp.setThresholdDbImmediately(-14.0f);
    cp.setRatioImmediately(4.0f);
    cp.setAttackSeconds(0.004f);
    cp.setReleaseSeconds(0.08f);
}

/// Every effect's knobs set and every effect switched on, at once.
template <typename C>
void allOn(C& chain)
{
    configureKnobs(chain);
    for (std::size_t i = 0; i < numEffects; ++i)
    {
        chain.setEnabledImmediately(static_cast<Effect>(i), true);
    }
}

/// Something applied to a processor at a host sample.
template <typename P>
struct Event
{
    std::size_t at = 0;
    std::function<void(P&)> apply;
};

/// Renders `x` through `p`, in place, in host blocks of `block` samples, each
/// block split at the events inside it. Nothing here allocates, so an
/// AllocationCounter around it counts only `p`: a Buffer moved in or out
/// allocates in MSVC's debug library (docs/development/testing.md).
template <typename P>
void renderInPlace(P& p, Buffer& x, std::size_t block, const std::vector<Event<P>>& events = {})
{
    const auto n = x.numSamples();
    std::size_t pos = 0;
    std::size_t e = 0;
    while (pos < n)
    {
        while (e < events.size() && events[e].at <= pos)
        {
            events[e].apply(p);
            ++e;
        }
        std::size_t next = std::min(n, pos + block);
        if (e < events.size())
        {
            next = std::min(next, events[e].at);
        }
        p.process(x.block().subBlock(pos, next - pos));
        pos = next;
    }
}

/// renderInPlace on `x`, returned.
template <typename P>
Buffer render(P& p, Buffer x, std::size_t block, const std::vector<Event<P>>& events = {})
{
    renderInPlace(p, x, block, events);
    return x;
}

/// Every switch toggled, with knobs moved during a fade, across ~0.5 s at
/// 48 kHz: for the prototype's Chain, or anything with its accessors and
/// setEnabled(Effect, bool).
template <typename C = Chain>
const std::vector<Event<C>>& chainScript()
{
    static const std::vector<Event<C>> events{
        {.at = 1000, .apply = [](C& c) { c.phaser().setCenter(7.0f); }},
        {.at = 3000, .apply = [](C& c) { c.setEnabled(Effect::distortion, false); }},
        {.at = 3200, .apply = [](C& c) { c.distortion().setAmount(8.0f); }}, // during the fade
        {.at = 6000, .apply = [](C& c) { c.setEnabled(Effect::distortion, true); }},
        {
            .at = 8000,
            .apply =
                [](C& c)
            {
                c.reverb().setSize(0.8f);
                c.delay().setFeedback(0.6f);
            },
        },
        {.at = 10000, .apply = [](C& c) { c.setEnabled(Effect::chorus, false); }},
        {.at = 12000, .apply = [](C& c) { c.setEnabled(Effect::chorus, true); }},
        {.at = 14000, .apply = [](C& c) { c.eq().setBass(9.0f); }},
        {.at = 16000, .apply = [](C& c) { c.compressor().setThresholdDb(-24.0f); }},
        {.at = 18000, .apply = [](C& c) { c.setEnabled(Effect::phaser, false); }},
        {.at = 18300, .apply = [](C& c) { c.setEnabled(Effect::phaser, true); }}, // during the fade
        {.at = 20000, .apply = [](C& c) { c.setEnabled(Effect::delay, false); }},
        {.at = 21000, .apply = [](C& c) { c.setEnabled(Effect::reverb, false); }},
        {.at = 22000, .apply = [](C& c) { c.setEnabled(Effect::delay, true); }},
    };
    return events;
}

} // namespace anoesis::test::chain
