// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// CPU cost of the step sequencer's stage-1 prototype (M1.6 task 4;
// docs/dsp/arpeggiator-steps.md):
//
// - a 512-sample block with a step every 24 samples (Time 0.5 ms, Sync
//   off), one key: the library's arpeggiator, the prototype with neutral
//   steps, and the prototype with Step+Key, rests and ties on;
// - the same with the arpeggiator off: Step Velocity's clock alone;
// - 16 voices held under the gater (Step Velocity to Mix AB) over a
//   512-sample block with no change of Step Velocity, and with 4 (a hard
//   edge splits every voice's block there);
// - the library as built (stage 2): the arpeggiator with the steps (neutral,
//   busy, off), and 16 voices reading the engine's 2 ms ramp with 4 edges a
//   block.
//
// Tagged [!benchmark][arp-steps]: run with
// tools/bench.sh "[arp-steps]" in relwithdebinfo.

#include "../sequencing/arp_step_candidates.hpp"
#include "../sequencing/arp_steps_library.hpp"

#include <anoesis/dsp/sequencing/arpeggiator.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace
{

using namespace anoesis::test::arp_step;

seq::ArpClockSettings fastClock()
{
    seq::ArpClockSettings c;
    c.source = seq::ArpTimeSource::milliseconds;
    c.milliseconds = 0.5; // 24 samples a step: about 21 steps and 21 gate ends a block
    return c;
}

StepSettings busySteps(bool enabled)
{
    StepSettings s;
    s.enabled = enabled;
    s.velocity = VelocityMode::stepKey;
    for (std::size_t i = 0; i < seq::stepCount; ++i)
    {
        s.steps[i] = {
            .transpose = 0,
            .velocity = (i % 4) == 3 ? 0 : 40 + static_cast<int>(5 * i),
            .hold = (i % 3) == 1,
        };
    }
    return s;
}

} // namespace

TEST_CASE("Arp steps: CPU", "[!benchmark][arp-steps]")
{
    const std::array<seq::ArpKey, 1> on{seq::ArpKey{.offset = 0, .on = true, .key = 48, .velocity = 100}};
    const std::array<seq::ArpTempo, 1> tempo{seq::ArpTempo{.offset = 0, .bpm = 120.0}};
    std::vector<dsp::VoiceEvent> out(4096);
    std::vector<LevelEvent> levels(4096);
    const seq::ArpInput none{};
    {
        auto arp = std::make_unique<seq::Arpeggiator>(1);
        arp->setClock(fastClock());
        arp->prepare(48000.0);
        arp->process(512, on, {.tempo = tempo}, out);
        BENCHMARK("library, a step every 24 samples, one key")
        {
            return arp->process(512, {}, none, out).count;
        };
    }
    const auto prototype = [&](const char* name, const StepSettings& s)
    {
        auto arp = std::make_unique<StepArp>(1);
        arp->setSteps(s);
        arp->setClock(fastClock());
        arp->prepare(48000.0);
        arp->process(512, on, {.tempo = tempo}, out, levels);
        BENCHMARK(name)
        {
            return arp->process(512, {}, none, out, levels).notes;
        };
    };
    const auto library = [&](const char* name, const StepSettings& s)
    {
        auto arp = std::make_unique<seq::Arpeggiator>(1);
        arp->setSteps(libraryStepsOf(s));
        arp->setClock(fastClock());
        arp->prepare(48000.0);
        std::vector<seq::StepVelocityEvent> values(4096);
        arp->process(512, on, {.tempo = tempo}, out, values);
        BENCHMARK(name)
        {
            return arp->process(512, {}, none, out, values).count;
        };
    };
    library("library, Step+Key, rests and ties", busySteps(true));
    library("library, the arpeggiator off (Step Velocity alone)", busySteps(false));
    prototype("prototype, neutral steps", StepSettings{});
    prototype("prototype, Step+Key, rests and ties", busySteps(true));
    prototype("prototype, the arpeggiator off (Step Velocity alone)", busySteps(false));

    // 16 voices under the gater.
    const auto voices = [&](const char* name, std::size_t changes)
    {
        auto engine = std::make_unique<StepEngine>(1, true, Pad{.wave = dsp::Waveform::saw}, 0);
        engine->prepare(48000.0, 512);
        anoesis::test::Buffer buffer{2, 512};
        std::array<dsp::VoiceEvent, 16> keys{};
        for (std::size_t k = 0; k < keys.size(); ++k)
        {
            keys[k] = {.offset = 0, .kind = dsp::VoiceEventKind::noteOn, .value = 40 + static_cast<int>(k)};
        }
        const std::array<LevelEvent, 1> first{LevelEvent{.offset = 0, .level = 1.0f}};
        engine->process(buffer.block(), keys, first);
        std::array<LevelEvent, 4> edges{};
        for (std::size_t i = 0; i < changes && i < edges.size(); ++i)
        {
            edges[i] = {.offset = 64 + (i * 128), .level = (i % 2) == 0 ? 0.25f : 1.0f};
        }
        BENCHMARK(name)
        {
            engine->process(buffer.block(), {}, std::span{edges}.first(changes));
            return buffer.channel(0)[0];
        };
    };
    voices("16 voices, the gater, no change in the block", 0);
    voices("16 voices, the gater, 4 hard edges in the block", 4);

    // The library: the voices read the engine's 2 ms ramp, each case on a
    // fresh engine.
    const auto libraryVoices = [&](const char* name, std::size_t changes)
    {
        auto engine = std::make_unique<LibraryStepEngine>(1, true, Pad{.wave = dsp::Waveform::saw}, 2.0);
        engine->prepare(48000.0, 512);
        anoesis::test::Buffer buffer{2, 512};
        std::array<dsp::VoiceEvent, 16> keys{};
        for (std::size_t k = 0; k < keys.size(); ++k)
        {
            keys[k] = {.offset = 0, .kind = dsp::VoiceEventKind::noteOn, .value = 40 + static_cast<int>(k)};
        }
        const std::array<seq::StepVelocityEvent, 1> first{seq::StepVelocityEvent{.offset = 0, .value = 1.0f}};
        engine->process(buffer.block(), keys, first);
        std::array<seq::StepVelocityEvent, 4> edges{};
        for (std::size_t i = 0; i < changes && i < edges.size(); ++i)
        {
            edges[i] = {.offset = 64 + (i * 128), .value = (i % 2) == 0 ? 0.25f : 1.0f};
        }
        BENCHMARK(name)
        {
            engine->process(buffer.block(), {}, std::span{edges}.first(changes));
            return buffer.channel(0)[0];
        };
    };
    libraryVoices("library, 16 voices, the gater, no change in the block", 0);
    libraryVoices("library, 16 voices, the gater, 4 ramped edges in the block", 4);
}
