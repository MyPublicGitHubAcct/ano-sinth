// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The master effects in the engine (M1.8 task 4; docs/dsp/engine-effects.md):
// what the events' splits, the global routes and an idle engine cost, at
// 48 kHz in stereo blocks of 512 on the init saw.

#include "../engine/effects_support.hpp"

#include <anoesis/test/buffer.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::fx;

namespace
{

constexpr std::size_t blockSize = 512;

/// `setup` in the first block, then `events` in every block, their values
/// moving between two.
class Running
{
public:
    Running(const Settings& settings, const std::vector<FxIn>& setup, std::vector<FxIn> moving, int settle = 100)
        : unit(std::make_unique<EffectsEngine>(engine::table(), settings)), events(std::move(moving)), out(2, blockSize)
    {
        unit->voices().voices().forEachVoice([](state::StateVoice& v) { engine::apply(v, engine::initPatch); });
        unit->prepare({.sampleRate = 48000.0f, .maxBlockSize = blockSize, .numChannels = 2});
        unit->process(out.block(), setup);
        for (int i = 0; i < settle; ++i)
        {
            run();
        }
    }
    float run()
    {
        for (auto& e : events)
        {
            e.value = e.value > 0.5f ? 0.4f : 0.6f;
        }
        unit->process(out.block(), events);
        return out.channel(0)[0];
    }

private:
    std::unique_ptr<EffectsEngine> unit;
    std::vector<FxIn> events;
    Buffer out;
};

std::vector<FxIn> every(std::size_t samples, FxParam p)
{
    std::vector<FxIn> e;
    for (std::size_t t = 5; t < blockSize; t += samples)
    {
        e.push_back(set(t, p, 0.4f));
    }
    return e;
}

} // namespace

TEST_CASE("The master effects in the engine, CPU (M1.8 task 4)", "[!benchmark][engine-effects]")
{
    const std::vector<FxIn> none;
    Settings chain;
    chain.split = Split::chain;
    Settings grid;
    grid.skip = Skip::grid;
    const auto with = [](std::vector<FxIn> e, const std::vector<FxIn>& more)
    {
        e.insert(e.end(), more.begin(), more.end());
        return e;
    };
    const std::vector<FxIn> lfo{route(0, 0, Source::lfo1, Dest::phaserFrequency, 3.0f)};
    const std::vector<FxIn> envelopes{
        route(0, 0, Source::modEnv1, Dest::phaserFrequency, 3.0f),
        route(0, 2, Source::modEnv2, Dest::distortionAmount, 3.0f),
        route(0, 4, Source::lfo1, Dest::phaserFrequency, 3.0f),
        route(0, 6, Source::lfo2, Dest::distortionAmount, 3.0f),
    };
    auto resting = everyEffect();
    std::erase_if(resting, [](const FxIn& e) { return e.param == FxParam::phaserOn; });

    const auto bench = [](const char* name, const Settings& s, const std::vector<FxIn>& setup,
                          const std::vector<FxIn>& moving, int settle = 100)
    {
        Running r{s, setup, moving, settle};
        BENCHMARK(name)
        {
            return r.run();
        };
    };
    bench("idle, every effect off x512", recommended, none, none);
    bench("idle, every effect on x512", recommended, everyEffect(), none);
    bench("idle, every effect on, a knob every 32 samples, per effect x512", recommended, everyEffect(),
          every(32, FxParam::chorusMix));
    bench("idle, every effect on, a knob every 32 samples, the chain x512", chain, everyEffect(),
          every(32, FxParam::chorusMix));
    bench("idle, every effect on, LFO 1 on CenterFreq, per effect x512", recommended, with(everyEffect(), lfo), none);
    bench("idle, every effect on, LFO 1 on CenterFreq, the chain x512", chain, with(everyEffect(), lfo), none);
    bench("idle, every effect on, four global routes x512", recommended, with(everyEffect(), envelopes), none);
    bench("at rest, all but the phaser on, no skip x512", recommended, resting, none, 3000);
    bench("at rest, all but the phaser on, asleep x512", grid, resting, none, 3000);
}
