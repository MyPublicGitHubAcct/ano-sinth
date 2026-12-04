// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The modulation state (M1.8 task 3; docs/dsp/engine-modulation.md): what the
// routes, the controllers and the moving knobs cost on 16 sounding voices, at
// 48 kHz in stereo blocks of 512 on the init saw. The stage-1 prototype
// renders an LFO twice where a knob moves it (Sync, Offset), so those rows
// are an upper bound.

#include "../engine/state_events.hpp"
#include "../engine/state_support.hpp"

#include <anoesis/test/buffer.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::state;

namespace
{

constexpr std::size_t blockSize = 512;

/// 16 notes, one on each of `channels` channels in turn, then `events` in
/// every block (their values move by `turn`, so each block's differ).
class Held
{
public:
    Held(const Settings& settings, std::size_t channels, const std::vector<StateIn>& setup, std::vector<StateIn> moving)
        : unit(std::make_unique<StateEngine>(engine::table(), settings)), events(std::move(moving)), out(2, blockSize)
    {
        unit->voices().forEachVoice([](StateVoice& v) { engine::apply(v, engine::initPatch); });
        unit->prepare({.sampleRate = 48000.0f, .maxBlockSize = blockSize, .numChannels = 2});
        std::vector<StateIn> first = setup;
        for (std::size_t i = 0; i < 16; ++i)
        {
            first.push_back(press(0, 40 + static_cast<int>(i), 100, static_cast<std::uint8_t>(i % channels)));
        }
        unit->process(out.block(), first);
        for (int i = 0; i < 100; ++i)
        {
            run();
        }
    }
    float run()
    {
        for (auto& e : events)
        {
            if (e.kind == StateKind::input)
            {
                e.in.midi.value = (e.in.midi.value + 37) % 128;
            }
            else
            {
                e.value = e.value > 9.0f ? 1.0f : e.value + 0.37f;
            }
        }
        unit->process(out.block(), events);
        return out.channel(0)[0];
    }

private:
    std::unique_ptr<StateEngine> unit;
    std::vector<StateIn> events;
    Buffer out;
};

/// The same on the library's Synth (stage 2).
class HeldLibrary
{
public:
    HeldLibrary(std::size_t channels, const std::vector<StateIn>& setup, const std::vector<StateIn>& moving)
        : unit(std::make_unique<lib::Synth>(engine::table())), events(toLibrary(moving)), out(2, blockSize)
    {
        unit->voices().forEachVoice([](lib::Synth::Voice& v) { engine::apply(v, engine::initPatch); });
        unit->prepare({.sampleRate = 48000.0f, .maxBlockSize = blockSize, .numChannels = 2});
        std::vector<StateIn> first = setup;
        for (std::size_t i = 0; i < 16; ++i)
        {
            first.push_back(press(0, 40 + static_cast<int>(i), 100, static_cast<std::uint8_t>(i % channels)));
        }
        unit->process(out.block(), toLibrary(first));
        for (int i = 0; i < 100; ++i)
        {
            run();
        }
    }
    float run()
    {
        for (auto& e : events)
        {
            if (e.kind == lib::EventKind::midi)
            {
                e.midi.value = (e.midi.value + 37) % 128;
            }
            else
            {
                e.value = e.value > 9.0f ? 1.0f : e.value + 0.37f;
            }
        }
        unit->process(out.block(), events);
        return out.channel(0)[0];
    }

private:
    std::unique_ptr<lib::Synth> unit;
    std::vector<lib::EngineEvent> events;
    Buffer out;
};

/// `make(at)` every `every` samples of the block.
template <typename F>
std::vector<StateIn> every(std::size_t samples, const F& make)
{
    std::vector<StateIn> e;
    for (std::size_t t = 5; t < blockSize; t += samples)
    {
        e.push_back(make(t));
    }
    return e;
}

} // namespace

TEST_CASE("Modulation state CPU (M1.8 task 3)", "[!benchmark][engine-state]")
{
    const Settings defaults;
    const auto wheelOn = [](std::uint8_t channel)
    {
        return [channel](std::size_t t)
        {
            return wheel(t, 0, channel);
        };
    };
    Settings alwaysSplits;
    alwaysSplits.splits = Splits::always;
    Settings stepped;
    stepped.gain = Knob::step;
    stepped.offset = Knob::step;
    Settings global;
    global.controllers = Controllers::global;
    const std::vector<StateIn> none;
    const std::vector<StateIn> vibrato{route(0, 0, Source::lfo1, Dest::pitchAB, 0.05f)};
    const std::vector<StateIn> cutoff{route(0, 0, Source::modWheel, Dest::cutoffAB, 3.0f)};
    std::vector<StateIn> wheels;
    for (std::size_t c = 0; c < 16; ++c)
    {
        const auto one = every(128, wheelOn(static_cast<std::uint8_t>(c)));
        wheels.insert(wheels.end(), one.begin(), one.end());
    }
    wheels = sorted(wheels);

    const auto bench = [](const char* name, const Settings& s, std::size_t channels, const std::vector<StateIn>& setup,
                          const std::vector<StateIn>& moving)
    {
        Held held{s, channels, setup, moving};
        BENCHMARK(name)
        {
            return held.run();
        };
    };
    bench("no modulation x512", defaults, 1, none, none);
    bench("the wheel every 32 samples, unread x512", defaults, 1, none, every(32, wheelOn(0)));
    bench("the wheel every 32 samples, unread, splits always x512", alwaysSplits, 1, none, every(32, wheelOn(0)));
    bench("the wheel on Cutoff, still x512", defaults, 1, cutoff, none);
    bench("the wheel on Cutoff, every 32 samples x512", defaults, 1, cutoff, every(32, wheelOn(0)));
    bench("16 channels' wheels on Cutoff, each every 128 samples x512", defaults, 16, cutoff, wheels);
    bench("the same, one global wheel x512", global, 16, cutoff, wheels);
    bench("LFO 1 on Pitch, still x512", defaults, 1, vibrato, none);
    const auto gain = every(32, [](std::size_t t) { return knob(t, StateKnob::gain, 5.0f); });
    const auto offset = every(32, [](std::size_t t) { return knob(t, StateKnob::offset, 5.0f); });
    bench("LFO 1 on Pitch, Gain every 32 samples, ramp x512", defaults, 1, vibrato, gain);
    bench("LFO 1 on Pitch, Gain every 32 samples, step x512", stepped, 1, vibrato, gain);
    bench("LFO 1 on Pitch, Offset every 32 samples, ramp x512", defaults, 1, vibrato, offset);
    bench("LFO 1 on Pitch, Offset every 32 samples, step x512", stepped, 1, vibrato, offset);
    auto synced = vibrato;
    synced.push_back(knob(0, StateKnob::sync, 1.0f));
    bench("LFO 1 on Pitch, synced x512", defaults, 1, synced, none);

    // The library as built.
    const auto built = [](const char* name, std::size_t channels, const std::vector<StateIn>& setup,
                          const std::vector<StateIn>& moving)
    {
        HeldLibrary held{channels, setup, moving};
        BENCHMARK(name)
        {
            return held.run();
        };
    };
    built("Synth: no modulation x512", 1, none, none);
    built("Synth: the wheel every 32 samples, unread x512", 1, none, every(32, wheelOn(0)));
    built("Synth: the wheel on Cutoff, still x512", 1, cutoff, none);
    built("Synth: the wheel on Cutoff, every 32 samples x512", 1, cutoff, every(32, wheelOn(0)));
    built("Synth: 16 channels' wheels on Cutoff, each every 128 samples x512", 16, cutoff, wheels);
    built("Synth: LFO 1 on Pitch, still x512", 1, vibrato, none);
    built("Synth: LFO 1 on Pitch, Gain every 32 samples x512", 1, vibrato, gain);
    built("Synth: LFO 1 on Pitch, Offset every 32 samples x512", 1, vibrato, offset);
    built("Synth: LFO 1 on Pitch, synced x512", 1, synced, none);
}
