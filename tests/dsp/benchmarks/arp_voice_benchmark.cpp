// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// CPU cost of the router between the keys and the allocator, stage 1 (M1.6
// task 5; docs/dsp/arpeggiator-voices.md): a 512-sample block with a step
// every 24 samples (Time 0.5 ms, Sync off) and three keys held:
//
// - the library's arpeggiator alone;
// - the router around it, the arpeggiator on (the pedal a latch), with each
//   overrun rule;
// - the router with the arpeggiator off: the keys straight through, the
//   arpeggiator running for Step Velocity;
// - stage 2: the library's sequencing::ArpRouter, on and off, beside the
//   prototype in the same build.
//
// Tagged [!benchmark][arp-voices]: run with
// tools/bench.sh "[arp-voices]" in relwithdebinfo.

#include "../sequencing/arp_voice_candidates.hpp"

#include <anoesis/dsp/sequencing/arp_router.hpp>
#include <anoesis/dsp/sequencing/arpeggiator.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <vector>

namespace
{

using namespace anoesis::test::arp_voice;

seq::ArpClockSettings fastClock()
{
    seq::ArpClockSettings c;
    c.source = seq::ArpTimeSource::milliseconds;
    c.milliseconds = 0.5; // 24 samples a step: about 21 steps and 21 gate ends a block
    return c;
}

} // namespace

TEST_CASE("Arp voices: CPU", "[!benchmark][arp-voices]")
{
    const std::array<seq::ArpTempo, 1> tempo{seq::ArpTempo{.offset = 0, .bpm = 120.0}};
    std::vector<dsp::VoiceEvent> out(4096);
    std::vector<seq::StepVelocityEvent> values(4096);
    const seq::ArpInput none{};
    {
        const std::array keys{
            seq::ArpKey{.offset = 0, .on = true, .key = 48, .velocity = 100},
            seq::ArpKey{.offset = 0, .on = true, .key = 52, .velocity = 100},
            seq::ArpKey{.offset = 0, .on = true, .key = 55, .velocity = 100},
        };
        auto arp = std::make_unique<seq::Arpeggiator>(1);
        arp->setClock(fastClock());
        arp->prepare(48000.0);
        arp->process(512, keys, {.tempo = tempo}, out, values);
        BENCHMARK("library arpeggiator alone, three keys")
        {
            return arp->process(512, {}, none, out, values).count;
        };
    }
    const auto routed = [&](const char* name, bool on, Overrun rule)
    {
        const std::array keys{
            InEvent{.offset = 0, .kind = InKind::key, .on = true, .key = 48},
            InEvent{.offset = 0, .kind = InKind::key, .on = true, .key = 52},
            InEvent{.offset = 0, .kind = InKind::key, .on = true, .key = 55},
        };
        auto router = std::make_unique<ArpRouter>(1, RouterSettings{.overrun = rule});
        seq::ArpSteps steps;
        steps.enabled = on;
        router->setSteps(steps);
        router->setClock(fastClock());
        router->prepare(48000.0);
        router->process(512, keys, {.tempo = tempo}, out, values);
        BENCHMARK(name)
        {
            return router->process(512, {}, none, out, values).count;
        };
    };
    routed("router, arpeggiator on, overruns as is", true, Overrun::asIs);
    routed("router, arpeggiator on, same-key guard", true, Overrun::sameKey);
    routed("router, arpeggiator on, overruns ended at the onset", true, Overrun::nextOnset);
    routed("router, arpeggiator off (keys through, Step Velocity)", false, Overrun::asIs);
    const auto library = [&](const char* name, bool on)
    {
        const std::array keys{
            seq::RouterEvent{.offset = 0, .key = 48},
            seq::RouterEvent{.offset = 0, .key = 52},
            seq::RouterEvent{.offset = 0, .key = 55},
        };
        auto router = std::make_unique<seq::ArpRouter>(1);
        router->setSwitchAtReset(on);
        router->setClock(fastClock());
        router->prepare(48000.0);
        router->process(512, keys, {.tempo = tempo}, out, values);
        BENCHMARK(name)
        {
            return router->process(512, {}, none, out, values).count;
        };
    };
    library("library router, arpeggiator on", true);
    library("library router, arpeggiator off (keys through, Step Velocity)", false);
}
