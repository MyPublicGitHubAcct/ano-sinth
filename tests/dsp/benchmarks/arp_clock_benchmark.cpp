// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// CPU cost of the arpeggiator clock's stage-1 candidates (M1.6 task 3;
// docs/dsp/arpeggiator-clock.md):
//
// - one onset's sample from the clock, by the 64-bit phase and by the exact
//   ratio, and the 128-bit division under each (native, portable);
// - the arpeggiator on each clock with one key held and no event in a
//   512-sample block, against task 2's stand-in clock;
// - a 512-sample block with a step every 24 samples (Time 0.5 ms, Sync
//   off), one key, and 16 keys in Chord (16 notes sounding), the ends
//   positional (moved by a tempo change) or fixed: the cost per event;
// - the slot's noteOn() against noteOn(since);
// - the library as built (dsp::sequencing::ArpClock and Arpeggiator, the
//   rows marked "library"): one onset's sample, and the same blocks.
//
// Tagged [!benchmark][arp-clock]: run with
// tools/bench.sh "[arp-clock]" in relwithdebinfo.

#include "../oscillators/oscillator_support.hpp"
#include "../sequencing/arp_clock_candidates.hpp"

#include <anoesis/dsp/oscillators/oscillator_slot.hpp>
#include <anoesis/dsp/sequencing/arp_clock.hpp>
#include <anoesis/dsp/sequencing/arpeggiator.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace
{

using namespace anoesis::test::arp_clock;

void blockBenchmark(const std::string& name, const ClockSettings& c, int keys,
                    anoesis::dsp::sequencing::ArpMode mode = anoesis::dsp::sequencing::ArpMode::up)
{
    anoesis::dsp::sequencing::PatternSettings ps;
    ps.mode = mode;
    auto arp = std::make_unique<ClockArp>(ps, c, 48000.0, 1);
    (*arp).reset();
    auto events = std::make_unique<VoiceEvents>();
    std::vector<KeyEvent> press;
    press.reserve(static_cast<std::size_t>(keys));
    for (int k = 0; k < keys; ++k)
    {
        press.push_back({.offset = 0, .on = true, .key = 40 + k, .velocity = 100});
    }
    const std::array<TempoEvent, 1> tempo{TempoEvent{.offset = 0, .bpm = 120.0}};
    const ClockInput first{.tempo = tempo};
    arp->process(512, press, first, *events);
    const ClockInput in{};
    BENCHMARK(name + " x512")
    {
        arp->process(512, {}, in, *events);
        return events->count;
    };
}

void libraryBlock(const std::string& name, const anoesis::dsp::sequencing::ArpClockSettings& c, int keys,
                  anoesis::dsp::sequencing::ArpMode mode = anoesis::dsp::sequencing::ArpMode::up)
{
    namespace ds = anoesis::dsp::sequencing;
    auto arp = std::make_unique<ds::Arpeggiator>(1);
    arp->setPattern({.mode = mode});
    arp->setClock(c);
    arp->prepare(48000.0);
    auto out = std::make_unique<std::array<anoesis::dsp::VoiceEvent, 2048>>();
    std::vector<ds::ArpKey> press;
    press.reserve(static_cast<std::size_t>(keys));
    for (int k = 0; k < keys; ++k)
    {
        press.push_back({.offset = 0, .on = true, .key = 40 + k, .velocity = 100});
    }
    const ds::ArpInput none;
    arp->process(512, press, none, *out);
    BENCHMARK(name + " x512")
    {
        return arp->process(512, std::span<const ds::ArpKey>{}, none, *out).count;
    };
}

} // namespace

TEST_CASE("Arp clock: CPU", "[!benchmark][arp-clock]")
{
    StepClock phase;
    const ClockSettings defaults;
    phase.configure(defaults, 48000.0);
    phase.start(0, 0.0, false);
    ClockSettings ratioSettings;
    ratioSettings.position = Position::exactRatio;
    StepClock ratio;
    ratio.configure(ratioSettings, 48000.0);
    ratio.start(0, 0.0, false);
    std::uint64_t k = 0;
    BENCHMARK("an onset's sample, 64-bit phase")
    {
        k = (k + 1) & 1023U;
        return phase.onsetSample(k, 0);
    };
    BENCHMARK("an onset's sample, exact ratio")
    {
        k = (k + 1) & 1023U;
        return ratio.onsetSample(k, 0);
    };
    U128 x{.hi = 12345, .lo = 0x9E3779B97F4A7C15U};
    BENCHMARK("128-bit division, native")
    {
        x.lo += 1;
        return divMod(x, 0x0000123456789ABCU).quotient;
    };
    BENCHMARK("128-bit division, portable")
    {
        x.lo += 1;
        return divModPortable(x, 0x0000123456789ABCU).quotient;
    };

    {
        anoesis::dsp::sequencing::PatternSettings const ps;
        auto arp =
            std::make_unique<anoesis::test::arp_pattern::LibraryArp>(ps, anoesis::test::arp_pattern::defaultTiming, 1);
        (*arp).reset();
        auto events = std::make_unique<VoiceEvents>();
        const std::array<KeyEvent, 1> on{KeyEvent{.offset = 0, .on = true, .key = 48, .velocity = 100}};
        arp->process(512, on, *events);
        BENCHMARK("the stand-in clock, one key, no event x512")
        {
            arp->process(512, {}, *events);
            return events->count;
        };
    }
    blockBenchmark("64-bit phase, one key, no event", defaults, 1);
    blockBenchmark("exact ratio, one key, no event", ratioSettings, 1);

    ClockSettings fast;
    fast.source = TimeSource::milliseconds;
    fast.milliseconds = 0.5; // 24 samples a step: about 21 steps and 21 gate ends a block
    blockBenchmark("64-bit phase, a step every 24 samples, one key", fast, 1);
    auto fastRatio = fast;
    fastRatio.position = Position::exactRatio;
    blockBenchmark("exact ratio, a step every 24 samples, one key", fastRatio, 1);
    blockBenchmark("64-bit phase, a step every 24 samples, Chord over 16 keys, ends positional", fast, 16,
                   anoesis::dsp::sequencing::ArpMode::chord);
    auto fixedEnds = fast;
    fixedEnds.gateTempo = GateTempo::fixed;
    blockBenchmark("64-bit phase, a step every 24 samples, Chord over 16 keys, ends fixed", fixedEnds, 16,
                   anoesis::dsp::sequencing::ArpMode::chord);

    using Slot = anoesis::dsp::OscillatorSlot<anoesis::dsp::minBlepTaps>;
    Slot slot{anoesis::test::d6::minBlepTable64()};
    slot.prepare({.sampleRate = 48000.0f, .maxBlockSize = 512, .numChannels = 2});
    slot.setWaveform(anoesis::dsp::Waveform::saw);
    anoesis::test::Buffer out{2, 32};
    BENCHMARK("slot: noteOn() and 32 samples")
    {
        slot.noteOn();
        slot.process(out.block(), 60.0f);
        return out.channel(0)[0];
    };
    BENCHMARK("slot: noteOn(since) and 32 samples")
    {
        slot.noteOn(0.37f);
        slot.process(out.block(), 60.0f);
        return out.channel(0)[0];
    };
    namespace ds = anoesis::dsp::sequencing;
    ds::ArpClock libraryClock;
    libraryClock.prepare(48000.0);
    libraryClock.start(0);
    BENCHMARK("library: an onset's sample")
    {
        k = (k + 1) & 1023U;
        return libraryClock.onsetSample(k);
    };
    const ds::ArpClockSettings libraryDefaults;
    libraryBlock("library: one key, no event", libraryDefaults, 1);
    ds::ArpClockSettings libraryFast;
    libraryFast.source = ds::ArpTimeSource::milliseconds;
    libraryFast.milliseconds = 0.5;
    libraryBlock("library: a step every 24 samples, one key", libraryFast, 1);
    libraryBlock("library: a step every 24 samples, Chord over 16 keys", libraryFast, 16, ds::ArpMode::chord);
}
