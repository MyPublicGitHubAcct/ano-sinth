// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The engine's frame, stage 1 (M1.8 task 1; docs/dsp/engine-events.md): what
// splitting the block at events costs. 16 voices of the init saw sustain a
// chord at 48 kHz in blocks of 512, while a parameter moves every N samples:
// the cutoff (which the voices read, so every candidate but blockStart
// splits them), or Main Volume (which only the output stage reads). The
// assembly the frame replaces (LibrarySoloEngine) is the floor.

#include "../engine/engine_support.hpp"

#include <anoesis/test/buffer.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

using namespace anoesis::test::engine;
using anoesis::test::Buffer;

namespace
{

constexpr std::size_t blockSize = 512;
constexpr float rate = 48000.0f;
const Settings defaults;
const std::vector<EngineEvent> noEvents;

std::vector<EngineEvent> chord()
{
    std::vector<EngineEvent> c;
    c.reserve(16);
    for (int k = 0; k < 16; ++k)
    {
        c.push_back(noteOn(0, 40 + k));
    }
    return c;
}

/// One block's events: `p` every `every` samples (none at 0), moving
/// between two values.
std::vector<EngineEvent> moving(Param p, std::size_t every, float a, float b)
{
    std::vector<EngineEvent> e;
    if (every == 0)
    {
        return e;
    }
    for (std::size_t t = 0, i = 0; t < blockSize; t += every, ++i)
    {
        e.push_back(param(t, p, (i % 2) == 0 ? a : b));
    }
    return e;
}

class Frame
{
public:
    Frame(const Settings& settings, std::vector<EngineEvent> perBlock)
        : engine(std::make_unique<EngineCandidate>(table(), settings)), events(std::move(perBlock)), out(2, blockSize)
    {
        engine->voices().forEachVoice([&](EngineCandidate::Voice& v) { apply(v, initPatch); });
        engine->prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
        const auto notes = chord();
        engine->process(out.block(), notes);
        for (int i = 0; i < 100; ++i)
        {
            run();
        }
    }
    float run()
    {
        engine->process(out.block(), events);
        return out.channel(0)[0];
    }

private:
    std::unique_ptr<EngineCandidate> engine;
    std::vector<EngineEvent> events;
    Buffer out;
};

class Assembly
{
public:
    Assembly() : engine(std::make_unique<anoesis::test::solo::LibrarySoloEngine>(table())), out(2, blockSize)
    {
        engine->voices().forEachVoice([&](anoesis::test::solo::LibrarySoloEngine::Voice& v) { apply(v, initPatch); });
        engine->prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
        std::vector<anoesis::test::solo::EngineEvent> notes;
        for (const auto& e : chord())
        {
            notes.push_back({.voice = e.note});
        }
        engine->process(out.block(), notes);
        for (int i = 0; i < 100; ++i)
        {
            run();
        }
    }
    float run()
    {
        engine->process(out.block(), {});
        return out.channel(0)[0];
    }

private:
    std::unique_ptr<anoesis::test::solo::LibrarySoloEngine> engine;
    Buffer out;
};

const char* label(Split split)
{
    switch (split)
    {
    case Split::everyEvent:
        return "everyEvent";
    case Split::perStage:
        return "perStage";
    case Split::grid32:
        return "grid32";
    case Split::blockStart:
        return "blockStart";
    }
    return "?";
}

Settings with(Split split)
{
    Settings s;
    s.split = split;
    return s;
}

} // namespace

TEST_CASE("Engine frame: what splitting at events costs", "[!benchmark][engine]")
{
    Assembly assembly;
    BENCHMARK("assembly (LibrarySoloEngine), no events x512")
    {
        return assembly.run();
    };
    Frame quiet(defaults, noEvents);
    BENCHMARK("frame, no events x512")
    {
        return quiet.run();
    };
    for (const std::size_t every : {std::size_t{512}, std::size_t{64}, std::size_t{32}, std::size_t{8}, std::size_t{1}})
    {
        for (const auto split : {Split::everyEvent, Split::grid32, Split::blockStart})
        {
            Frame frame(with(split), moving(Param::cutoff, every, 3.0f, 7.0f));
            const auto name = std::string{"cutoff every "} + std::to_string(every) + ", " + label(split) + " x512";
            BENCHMARK(name.c_str())
            {
                return frame.run();
            };
        }
    }
    for (const std::size_t every : {std::size_t{32}, std::size_t{8}, std::size_t{1}})
    {
        for (const auto split : {Split::everyEvent, Split::perStage})
        {
            Frame frame(with(split), moving(Param::mainVolume, every, 0.5f, 1.0f));
            const auto name = std::string{"Main Volume every "} + std::to_string(every) + ", " + label(split) + " x512";
            BENCHMARK(name.c_str())
            {
                return frame.run();
            };
        }
    }
    for (const std::size_t every : {std::size_t{32}, std::size_t{1}})
    {
        Frame frame(defaults, moving(Param::slotVolume, every, 0.5f, 1.0f));
        const auto name = std::string{"Osc A1 volume (a setter on 16 voices) every "} + std::to_string(every) + " x512";
        BENCHMARK(name.c_str())
        {
            return frame.run();
        };
    }
}
