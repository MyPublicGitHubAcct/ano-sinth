// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The library's step sequencer (dsp::sequencing::Arpeggiator with ArpSteps,
// M1.6 task 4 stage 2; docs/dsp/arpeggiator-steps.md, "As built") driven as
// the stage-1 prototype's StepArp is in render(): the same Spec, the same
// script and host blocks. Its notes go to the real VoiceAllocator, and its
// Step Velocity values to the engine's ControllerRamp, which the voices read
// at absolute samples through SourceContext::stepVelocity, as M1.8's engine
// will. The prototype's decided settings (its defaults) are the library's
// only ones, so the two can be compared to the bit.

#pragma once

#include "arp_step_candidates.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/modulation/controller_ramp.hpp>
#include <anoesis/dsp/sequencing/arp_steps.hpp>
#include <anoesis/dsp/sequencing/arpeggiator.hpp>

#include <anoesis/test/buffer.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace anoesis::test::arp_step
{

/// The library's steps from the prototype's (velocities, holds, the mode,
/// on/off; the transposes go to the pattern).
inline seq::ArpSteps libraryStepsOf(const StepSettings& s)
{
    seq::ArpSteps out;
    for (std::size_t i = 0; i < seq::stepCount; ++i)
    {
        out.steps[i] = {.velocity = s.steps[i].velocity, .hold = s.steps[i].hold};
    }
    out.velocity = static_cast<seq::VelocityMode>(static_cast<std::uint8_t>(s.velocity));
    out.enabled = s.enabled;
    return out;
}

inline seq::PatternSettings libraryPatternOf(const Spec& spec)
{
    auto ps = spec.pattern;
    for (std::size_t i = 0; i < seq::stepCount; ++i)
    {
        ps.transpose[i] = spec.steps.steps[i].transpose;
    }
    return ps;
}

/// The engine's side of Step Velocity, as M1.8 will hold it: the allocator,
/// a patch of one route (Step Velocity to Mix AB at +10, the Mix knobs at
/// 0) when `gater` is on, and one ControllerRamp the voices read. Blocks are
/// split only at voice events and Step Velocity's values.
class LibraryStepEngine
{
public:
    LibraryStepEngine(std::uint64_t seed, bool gaterOn, const Pad& pad, double rampMs, float mix = 0.0f)
        : gater(gaterOn),
          allocator(std::make_unique<Allocator>(seed, anoesis::test::d6::minBlepTable64())),
          stepVelocity(rampMs)
    {
        allocator->forEachVoice([&](Voice& v) { padPatch(v, pad); });
        mixKnob.setCurrentAndTarget(mix);
        patch.set(0, {.source = mod::Source::stepVelocity, .destination = mod::Destination::mixAB, .amount = 10.0f});
        context.patch = &patch;
        context.stepVelocity = &stepVelocity;
    }

    [[nodiscard]] Allocator& voices() noexcept
    {
        return *allocator;
    }

    void prepare(double sampleRate, std::size_t maxBlock)
    {
        allocator->prepare({.sampleRate = static_cast<float>(sampleRate), .maxBlockSize = maxBlock, .numChannels = 2});
        stepVelocity.prepare(sampleRate);
        time = 0;
    }

    void process(const dsp::AudioBlock& out, std::span<const dsp::VoiceEvent> events,
                 std::span<const seq::StepVelocityEvent> values) noexcept
    {
        out.clear();
        const auto n = out.numSamples();
        std::size_t done = 0;
        std::size_t e = 0;
        std::size_t v = 0;
        while (done < n)
        {
            while (v < values.size() && values[v].offset <= done)
            {
                stepVelocity.set(time + done, values[v].value);
                ++v;
            }
            std::array<dsp::VoiceEvent, 64> here{};
            std::size_t count = 0;
            while (e < events.size() && events[e].offset <= done)
            {
                if (count < here.size())
                {
                    here[count] = events[e];
                    here[count].offset = 0;
                    ++count;
                }
                ++e;
            }
            std::size_t next = n;
            if (e < events.size())
            {
                next = std::min(next, events[e].offset);
            }
            if (v < values.size())
            {
                next = std::min(next, values[v].offset);
            }
            dsp::VoiceKnobs k;
            k.time = time + done;
            if (gater)
            {
                k.mix = {&mixKnob, &mixKnob};
                k.sources = &context;
            }
            allocator->process(out.subBlock(done, next - done), std::span{here}.first(count), k);
            done = next;
        }
        time += n;
    }

private:
    bool gater = false;
    std::unique_ptr<Allocator> allocator;
    dsp::LinearSmoother mixKnob;
    mod::Patch patch;
    mod::SourceContext context;
    mod::ControllerRamp stepVelocity;
    std::uint64_t time = 0;
};

/// The script through the library's arpeggiator and LibraryStepEngine, as
/// render() does for the prototype.
inline Render renderLibrary(const Spec& spec, const std::vector<ScriptKey>& script, std::size_t valueCapacity = 65536)
{
    Render r;
    if (spec.audio)
    {
        r.out = Buffer{2, spec.length};
    }
    auto arp = std::make_unique<seq::Arpeggiator>(spec.seed);
    arp->setPattern(libraryPatternOf(spec));
    arp->setSteps(libraryStepsOf(spec.steps));
    arp->setClock(spec.clock);
    arp->prepare(spec.sampleRate);
    auto engine = std::make_unique<LibraryStepEngine>(spec.seed, spec.gater, spec.pad, spec.rampMs, spec.mixKnob);
    if (spec.audio)
    {
        engine->prepare(spec.sampleRate, spec.hostBlock);
    }
    struct Block
    {
        std::vector<seq::ArpKey> keys;
        std::vector<seq::ArpTempo> tempo;
        std::vector<dsp::VoiceEvent> direct;
    };
    std::vector<Block> blocks;
    std::size_t next = 0;
    for (std::size_t start = 0; start < spec.length; start += spec.hostBlock)
    {
        const auto n = std::min(spec.hostBlock, spec.length - start);
        Block b;
        while (next < script.size() && script[next].at < start + n)
        {
            const auto& k = script[next];
            const auto off = static_cast<std::size_t>(k.at - start);
            b.keys.push_back({.offset = off, .on = k.on, .key = k.key, .velocity = k.velocity});
            b.direct.push_back({
                .offset = off,
                .kind = k.on ? dsp::VoiceEventKind::noteOn : dsp::VoiceEventKind::noteOff,
                .value = k.key,
                .velocity = k.velocity,
            });
            ++next;
        }
        if (start == 0)
        {
            b.tempo.push_back({.offset = 0, .bpm = spec.bpm});
        }
        if (spec.tempoAt >= start && spec.tempoAt < start + n)
        {
            b.tempo.push_back({.offset = static_cast<std::size_t>(spec.tempoAt - start), .bpm = spec.tempoTo});
        }
        blocks.push_back(std::move(b));
    }
    std::vector<dsp::VoiceEvent> events(65536);
    std::vector<seq::StepVelocityEvent> values(valueCapacity);
    const std::size_t room = std::min<std::size_t>((spec.length / 4) + 4096, std::size_t{1} << 20U);
    r.events.reserve(room);
    r.levels.reserve(room);
    {
        const AllocationCounter counter;
        std::size_t b = 0;
        for (std::size_t start = 0; start < spec.length; start += spec.hostBlock, ++b)
        {
            const auto n = std::min(spec.hostBlock, spec.length - start);
            const seq::ArpInput in{.tempo = blocks[b].tempo};
            const auto w = arp->process(n, blocks[b].keys, in, events, values);
            r.dropped += w.dropped + w.valuesDropped;
            const std::span<const dsp::VoiceEvent> notes = spec.steps.enabled
                                                               ? std::span<const dsp::VoiceEvent>{events}.first(w.count)
                                                               : std::span<const dsp::VoiceEvent>{blocks[b].direct};
            for (const auto& e : notes)
            {
                if (r.events.size() < r.events.capacity())
                {
                    r.events.push_back({.at = start + e.offset, .event = e});
                }
            }
            for (std::size_t i = 0; i < w.values; ++i)
            {
                if (r.levels.size() < r.levels.capacity())
                {
                    r.levels.push_back({.at = start + values[i].offset, .level = values[i].value});
                }
            }
            if (spec.audio)
            {
                engine->process(r.out.block().subBlock(start, n), notes, std::span{values}.first(w.values));
            }
        }
        r.allocations = counter.count();
    }
    return r;
}

} // namespace anoesis::test::arp_step
