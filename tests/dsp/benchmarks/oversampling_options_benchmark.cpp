// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The v3 oversampling options (M1.8 task 5; docs/dsp/engine-oversampling.md):
// what each factor costs, at 48 kHz in stereo blocks of 512.

#include "../engine/oversampling_support.hpp"

#include <anoesis/dsp/engine/synth.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::os;

namespace
{

constexpr std::size_t blockSize = 512;

std::unique_ptr<OversampledSynth> make(const Settings& s)
{
    auto unit = std::make_unique<OversampledSynth>(engine::table(), s);
    unit->engine().voices().forEachVoice([](lib::Synth::Voice& v) { engine::apply(v, engine::initPatch); });
    return unit;
}

/// The library's, at this factor.
std::unique_ptr<lib::Synth> make(std::size_t factor)
{
    auto unit = std::make_unique<lib::Synth>(engine::table());
    unit->voices().forEachVoice([](lib::Synth::Voice& v) { engine::apply(v, engine::initPatch); });
    unit->setOversampling(factor);
    return unit;
}

template <typename Unit>
class Running
{
public:
    Running(std::unique_ptr<Unit> u, const std::vector<fx::FxIn>& setup) : unit(std::move(u)), out(2, blockSize)
    {
        unit->prepare({.sampleRate = 48000.0f, .maxBlockSize = blockSize, .numChannels = 2});
        unit->process(out.block(), fx::toLibrary(setup));
        for (int i = 0; i < 50; ++i)
        {
            run();
        }
    }
    float run()
    {
        unit->process(out.block(), {});
        return out.channel(0)[0];
    }

private:
    std::unique_ptr<Unit> unit;
    Buffer out;
};

} // namespace

TEST_CASE("The oversampling options, CPU (M1.8 task 5)", "[!benchmark][engine-oversampling]")
{
    std::vector<fx::FxIn> chord;
    chord.reserve(16);
    for (int k = 0; k < 16; ++k)
    {
        chord.push_back(fx::press(0, 40 + (2 * k)));
    }
    const auto bench = [](const std::string& name, const auto& settings, const std::vector<fx::FxIn>& setup)
    {
        Running r{make(settings), setup};
        BENCHMARK(name + " x512")
        {
            return r.run();
        };
    };
    for (const std::size_t ratio : {std::size_t{1}, std::size_t{2}, std::size_t{4}, std::size_t{8}, std::size_t{16}})
    {
        const auto at = std::to_string(ratio) + "x";
        bench("library, 16 voices, effects off, " + at, ratio, chord);
        bench("library, no voice, every effect on, " + at, ratio, fx::everyEffect());
        bench("16 voices, effects off, " + at, Settings{.ratio = ratio}, chord);
        bench("no voice, every effect on, all inside, " + at, Settings{.ratio = ratio}, fx::everyEffect());
        if (ratio > 1)
        {
            bench("no voice, every effect on, three inside, " + at, Settings{.ratio = ratio, .inside = 3},
                  fx::everyEffect());
            bench("no voice, every effect on, none inside, " + at, Settings{.ratio = ratio, .inside = 0},
                  fx::everyEffect());
        }
    }
}
