// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The engine's frame, stage 1 (M1.8 task 1; docs/dsp/engine-events.md): what
// splitting the block at events costs. 16 voices of the init saw sustain a
// chord at 48 kHz in blocks of 512, while a parameter moves every N samples:
// the cutoff (which the voices read, so every candidate but blockStart
// splits them), or Main Volume (which only the output stage reads). The
// assembly the frame replaces (LibrarySoloEngine) is the floor. Stage 2: the
// library's Synth against the prototype's decided setting.

#include "../engine/engine_support.hpp"

#include <anoesis/dsp/engine/synth.hpp>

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

/// The library's engine, as Frame runs the prototype.
class Library
{
public:
    explicit Library(const std::vector<EngineEvent>& perBlock)
        : engine(std::make_unique<anoesis::dsp::engine::Synth>(table())), out(2, blockSize)
    {
        events.reserve(perBlock.size());
        for (const auto& e : perBlock)
        {
            events.push_back(converted(e));
        }
        engine->voices().forEachVoice([&](anoesis::dsp::engine::Synth::Voice& v) { apply(v, initPatch); });
        engine->prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
        std::vector<anoesis::dsp::engine::EngineEvent> notes;
        for (const auto& e : chord())
        {
            notes.push_back(converted(e));
        }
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
    static anoesis::dsp::engine::EngineEvent converted(const EngineEvent& e)
    {
        return {
            .offset = e.offset,
            .kind = e.kind == EventKind::note ? anoesis::dsp::engine::EventKind::note
                                              : anoesis::dsp::engine::EventKind::parameter,
            .note = e.note,
            .param = static_cast<anoesis::dsp::engine::Param>(e.param),
            .index = e.index,
            .value = e.value,
        };
    }

    std::unique_ptr<anoesis::dsp::engine::Synth> engine;
    std::vector<anoesis::dsp::engine::EngineEvent> events;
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

TEST_CASE("Engine frame as built: the library against the prototype's decision", "[!benchmark][engine]")
{
    struct Row
    {
        const char* name;
        Param p;
        std::size_t every;
        float a;
        float b;
    };
    for (const auto& row : {
             Row{.name = "no events", .p = Param::cutoff, .every = 0, .a = 0.0f, .b = 0.0f},
             Row{.name = "cutoff every 32", .p = Param::cutoff, .every = 32, .a = 3.0f, .b = 7.0f},
             Row{.name = "cutoff every 1", .p = Param::cutoff, .every = 1, .a = 3.0f, .b = 7.0f},
             Row{.name = "Main Volume every 1", .p = Param::mainVolume, .every = 1, .a = 0.5f, .b = 1.0f},
             Row{.name = "Osc A1 volume every 1", .p = Param::slotVolume, .every = 1, .a = 0.5f, .b = 1.0f},
         })
    {
        const auto events = moving(row.p, row.every, row.a, row.b);
        Frame prototype(defaults, events);
        Library library(events);
        const auto prototypeName = std::string{row.name} + ", prototype (decided) x512";
        BENCHMARK(prototypeName.c_str())
        {
            return prototype.run();
        };
        const auto libraryName = std::string{row.name} + ", Synth (library) x512";
        BENCHMARK(libraryName.c_str())
        {
            return library.run();
        };
    }
}
