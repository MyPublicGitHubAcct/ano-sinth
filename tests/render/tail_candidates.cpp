// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "tail_candidates.hpp"

#include "render.hpp"

#include <anoesis/dsp/engine/synth.hpp>

#include <anoesis/test/buffer.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

namespace anoesis::test::render
{

namespace
{

lib::EngineEvent key(lib::MidiKind kind, int number)
{
    lib::EngineEvent e{.kind = lib::EventKind::midi};
    e.midi = {.kind = kind, .channel = 0, .number = number, .value = kind == lib::MidiKind::noteOn ? 100 : 0};
    return e;
}

BenchPatch with(const BenchPatch& patch, const std::string& suffix, const std::vector<Setting>& extra)
{
    auto p = patch;
    p.base.name += " + " + suffix;
    p.base.patch.insert(p.base.patch.end(), extra.begin(), extra.end());
    p.automation.clear();
    return p;
}

} // namespace

Tail measureTail(const BenchPatch& patch, const TailSettings& settings)
{
    const auto& c = patch.base;
    auto engine = std::make_unique<lib::Synth>(minBlepTable(), c.seed);
    engine->setOversampling(settings.factor);
    engine->voices().forEachVoice([&](lib::Synth::Voice& v) { v.drift().setDepthCents(c.driftCents); });
    for (const auto& s : c.patch)
    {
        engine->setImmediately(s.param, s.value, s.index);
    }
    const auto block = std::max<std::size_t>(settings.block, 1);
    engine->prepare({.sampleRate = static_cast<float>(settings.sampleRate), .maxBlockSize = block, .numChannels = 2});
    Buffer out(2, block);
    std::vector<lib::EngineEvent> events;
    events.reserve(patch.keys.size() + 1);

    lib::EngineEvent tempo{.kind = lib::EventKind::tempo};
    tempo.bpm = c.bpm;
    events.push_back(tempo);
    for (const int k : patch.keys)
    {
        events.push_back(key(lib::MidiKind::noteOn, k));
    }
    const auto hold = static_cast<std::size_t>(std::llround(settings.holdSeconds * settings.sampleRate));
    for (std::size_t t = 0; t < hold; t += block)
    {
        engine->process(out.block(), events);
        events.clear();
    }
    for (const int k : patch.keys)
    {
        events.push_back(key(lib::MidiKind::noteOff, k));
    }
    const auto cap = static_cast<std::size_t>(std::llround(settings.capSeconds * settings.sampleRate));
    const float level96 = std::pow(10.0f, -96.0f / 20.0f);
    const float level120 = std::pow(10.0f, -120.0f / 20.0f);
    std::size_t last96 = 0;
    std::size_t last120 = 0;
    Tail tail;
    std::size_t t = 0;
    for (; t < cap; t += block)
    {
        engine->process(out.block(), events);
        events.clear();
        for (std::size_t i = 0; i < block; ++i)
        {
            const float a = std::max(std::abs(out.channel(0)[i]), std::abs(out.channel(1)[i]));
            if (a >= level96)
            {
                last96 = t + i + 1;
            }
            if (a >= level120)
            {
                last120 = t + i + 1;
            }
        }
        if (engine->isAtRest())
        {
            tail.reachedRest = true;
            t += block;
            break;
        }
    }
    tail.above96 = static_cast<double>(last96) / settings.sampleRate;
    tail.above120 = static_cast<double>(last120) / settings.sampleRate;
    tail.atRest = static_cast<double>(t) / settings.sampleRate;
    return tail;
}

std::vector<BenchPatch> longestTails(const BenchPatch& patch)
{
    using lib::Param;
    const std::vector<Setting> release{
        {.param = Param::ampRelease, .index = 0, .value = 25.0f},
        {.param = Param::ampRelease, .index = 1, .value = 25.0f},
    };
    const std::vector<Setting> reverb{
        {.param = Param::reverbOn, .index = 0, .value = 1.0f},
        {.param = Param::reverbSize, .index = 0, .value = 10.0f},
        {.param = Param::reverbMix, .index = 0, .value = 1.0f},
    };
    const std::vector<Setting> delay{
        {.param = Param::delayOn, .index = 0, .value = 1.0f},
        {.param = Param::delaySync, .index = 0, .value = 0.0f},
        {.param = Param::delayTime, .index = 0, .value = 1.0f},
        {.param = Param::delayTime, .index = 1, .value = 1.0f},
        {.param = Param::delayFeedback, .index = 0, .value = 1.0f},
        {.param = Param::delayMix, .index = 0, .value = 1.0f},
    };
    auto all = release;
    all.insert(all.end(), reverb.begin(), reverb.end());
    all.insert(all.end(), delay.begin(), delay.end());
    return {
        with(patch, "release 25 s", release),
        with(patch, "reverb Size 10", reverb),
        with(patch, "delay Feedback 100 %", delay),
        with(patch, "all three", all),
    };
}

} // namespace anoesis::test::render
