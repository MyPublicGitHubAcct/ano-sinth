// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "render.hpp"

#include "fingerprint.hpp"

#include <anoesis/dsp/engine/synth.hpp>
#include <anoesis/dsp/oscillators/min_blep.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace anoesis::test::render
{

const dsp::MinBlepTable& minBlepTable()
{
    static const dsp::MinBlepTable residuals{dsp::minBlepTaps};
    return residuals;
}

namespace
{

/// The distance between two floats in representable values (same sign; else
/// through zero).
std::uint32_t ulpsBetween(float a, float b)
{
    const auto ordered = [](float x)
    {
        const auto bits = std::bit_cast<std::int32_t>(x);
        return bits < 0 ? static_cast<std::int64_t>(std::int32_t{-2147483647 - 1} - bits) : std::int64_t{bits};
    };
    const auto d = ordered(a) - ordered(b);
    return static_cast<std::uint32_t>(std::min<std::int64_t>(d < 0 ? -d : d, 0xFFFFFFFF));
}

} // namespace

Rendered renderCase(const RenderCase& c, const RenderOptions& options)
{
    const double rate = options.sampleRate.value_or(c.sampleRate);
    const auto factor = options.oversampling.value_or(c.oversampling);
    const auto length = static_cast<std::size_t>(std::llround(c.seconds * rate));
    const auto hostBlock = std::max<std::size_t>(options.hostBlock, 1);

    auto synth = std::make_unique<lib::Synth>(minBlepTable(), c.seed);
    synth->setOversampling(factor);
    synth->voices().forEachVoice([&](lib::Synth::Voice& v) { v.drift().setDepthCents(c.driftCents); });
    for (const auto& s : c.patch)
    {
        synth->setImmediately(s.param, s.value, s.index);
    }
    const dsp::ProcessSpec spec{
        .sampleRate = static_cast<float>(rate),
        .maxBlockSize = std::min<std::size_t>(hostBlock, 4096),
        .numChannels = 2,
    };
    synth->prepare(spec);

    auto events = eventsAt(c, rate);
    lib::EngineEvent tempo{.kind = lib::EventKind::tempo};
    tempo.bpm = c.bpm;
    events.insert(events.begin(), tempo);

    Rendered r;
    r.sampleRate = rate;
    r.audio = Buffer{2, length};
    const auto out = r.audio.block();
    std::vector<lib::EngineEvent> blockEvents;
    blockEvents.reserve(events.size());
    std::size_t next = 0;
    for (std::size_t start = 0; start < length; start += hostBlock)
    {
        const auto n = std::min(hostBlock, length - start);
        blockEvents.clear();
        while (next < events.size() && events[next].offset < start + n)
        {
            auto e = events[next++];
            e.offset -= start;
            blockEvents.push_back(e);
        }
        if (options.beforeProcess)
        {
            options.beforeProcess();
        }
        synth->process(out.subBlock(start, n), blockEvents);
        if (options.afterProcess)
        {
            options.afterProcess();
        }
    }
    r.guard = synth->guardCount();
    r.dropped = synth->dropped();
    r.atRest = synth->isAtRest();
    return r;
}

Comparison compare(const Buffer& candidate, const Buffer& reference, double sampleRate)
{
    Comparison result;
    if (candidate.numChannels() != reference.numChannels() || candidate.numSamples() != reference.numSamples())
    {
        result.differing = std::max(candidate.numSamples(), reference.numSamples());
        result.differenceDb = 999.0;
        result.worstWindowDb = 999.0;
        result.fingerprintDb = 999.0;
        return result;
    }
    const auto windowLength = static_cast<std::size_t>(std::llround(0.01 * sampleRate));
    const auto length = reference.numSamples();
    // A window's reference energy is held at or above -120 dBFS's (a full-scale
    // sine's power is 0.5 a sample).
    const double floorPower = 0.5 * 1e-12 * static_cast<double>(windowLength * reference.numChannels());
    double difference = 0.0;
    double energy = 0.0;
    bool first = true;
    for (std::size_t from = 0; from < length; from += windowLength)
    {
        const auto to = std::min(length, from + windowLength);
        double windowDifference = 0.0;
        double windowEnergy = 0.0;
        for (std::size_t i = from; i < to; ++i)
        {
            for (std::size_t c = 0; c < reference.numChannels(); ++c)
            {
                const float a = candidate.channel(c)[i];
                const float b = reference.channel(c)[i];
                const double d = static_cast<double>(a) - static_cast<double>(b);
                windowDifference += d * d;
                windowEnergy += static_cast<double>(b) * static_cast<double>(b);
                if (std::bit_cast<std::uint32_t>(a) != std::bit_cast<std::uint32_t>(b))
                {
                    ++result.differing;
                    if (first)
                    {
                        result.firstDiffering = i;
                        first = false;
                    }
                    result.maxAbs = std::max(result.maxAbs, std::abs(d));
                    result.maxUlps = std::max(result.maxUlps, ulpsBetween(a, b));
                }
            }
        }
        difference += windowDifference;
        energy += windowEnergy;
        if (windowDifference > 0.0)
        {
            result.worstWindowDb = std::max(result.worstWindowDb,
                                            10.0 * std::log10(windowDifference / std::max(windowEnergy, floorPower)));
        }
    }
    result.identical = result.differing == 0;
    if (difference > 0.0)
    {
        result.differenceDb = 10.0 * std::log10(difference / std::max(energy, 1e-300));
    }
    result.fingerprintDb = maxDeviationDb(fingerprintOf(candidate, sampleRate), fingerprintOf(reference, sampleRate));
    return result;
}

} // namespace anoesis::test::render
