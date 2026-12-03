// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// MIDI in (M1.8 task 2; docs/dsp/engine-midi.md): what the router and the
// merge cost on top of task 1's engine, at 48 kHz in stereo blocks of 512 on
// the init saw: the stage-1 prototype's candidates, and (stage 2) the library.
//
// - Keys through: the arpeggiator off, a 16-note chord held; the floor is the
//   library Synth holding the same chord with no events.
// - A busy arpeggiator: Chord over 8 keys, a step every 24 samples, Gate 50%,
//   Velocity Step (Step Velocity changes at every onset and gate end); the
//   floor is the library Synth replaying the notes the prototype sent, block
//   for block.

#include "../engine/midi_support.hpp"

#include <anoesis/dsp/engine/synth.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <vector>

using namespace anoesis::test::midi;
using anoesis::test::Buffer;
namespace eng = anoesis::test::engine;

namespace
{

constexpr std::size_t blockSize = 512;
constexpr float rate = 48000.0f;
constexpr std::size_t replayBlocks = 375; // 4 s

Arp busyArp()
{
    Arp a;
    a.steps.enabled = true;
    a.pattern.mode = seq::ArpMode::chord;
    a.steps.velocity = seq::VelocityMode::step;
    for (std::size_t i = 0; i < seq::stepCount; ++i)
    {
        a.steps.steps[i].velocity = 40 + static_cast<int>(i * 5);
    }
    a.clock.source = seq::ArpTimeSource::milliseconds;
    a.clock.milliseconds = 0.5;
    a.clock.gate = 0.5;
    return a;
}

std::vector<In> keys(int count)
{
    std::vector<In> k;
    k.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i)
    {
        k.push_back(key(0, 40 + (i * 3)));
    }
    return k;
}

class Prototype
{
public:
    Prototype(const Settings& settings, const Arp& arp, int keyCount)
        : unit(std::make_unique<MidiEngine>(eng::table(), settings)), out(2, blockSize)
    {
        unit->voices().forEachVoice([&](MidiEngine::Voice& v) { eng::apply(v, eng::initPatch); });
        unit->configureArp(arp.pattern, arp.steps, arp.clock);
        unit->prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
        const auto first = keys(keyCount);
        unit->process(out.block(), first);
        for (int i = 0; i < 100; ++i)
        {
            run();
        }
    }
    float run()
    {
        unit->process(out.block(), {});
        return out.channel(0)[0];
    }
    /// The notes it sends over `blocks` blocks, block by block.
    std::vector<std::vector<lib::EngineEvent>> capture(std::size_t blocks)
    {
        unit->record(1U << 20U);
        const auto start = unit->engine().time();
        std::vector<std::vector<lib::EngineEvent>> perBlock(blocks);
        for (std::size_t b = 0; b < blocks; ++b)
        {
            run();
        }
        for (const auto& s : unit->sent())
        {
            const auto rel = static_cast<std::size_t>(s.at - start);
            perBlock[std::min(rel / blockSize, blocks - 1)].push_back(
                {.offset = rel % blockSize, .kind = lib::EventKind::note, .note = s.event});
        }
        return perBlock;
    }

private:
    std::unique_ptr<MidiEngine> unit;
    Buffer out;
};

/// The library's MIDI path (stage 2): the same keys as MIDI, then nothing.
class Library
{
public:
    Library(const Arp& arp, int keyCount) : unit(std::make_unique<lib::Synth>(eng::table())), out(2, blockSize)
    {
        unit->voices().forEachVoice([&](lib::Synth::Voice& v) { eng::apply(v, eng::initPatch); });
        unit->configureArp(arp.pattern, arp.steps, arp.clock);
        unit->prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
        std::vector<lib::EngineEvent> first;
        for (const auto& k : keys(keyCount))
        {
            first.push_back({
                .offset = k.offset,
                .kind = lib::EventKind::midi,
                .midi = {.kind = lib::MidiKind::noteOn, .number = k.midi.number, .value = k.midi.value},
            });
        }
        unit->process(out.block(), first);
        for (int i = 0; i < 100; ++i)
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
    std::unique_ptr<lib::Synth> unit;
    Buffer out;
};

/// Task 1's library Synth: a held chord, or replaying captured blocks.
class Floor
{
public:
    explicit Floor(int chord, std::vector<std::vector<lib::EngineEvent>> blocks = {})
        : unit(std::make_unique<lib::Synth>(eng::table())), replay(std::move(blocks)), out(2, blockSize)
    {
        unit->voices().forEachVoice([&](lib::Synth::Voice& v) { eng::apply(v, eng::initPatch); });
        unit->prepare({.sampleRate = rate, .maxBlockSize = blockSize, .numChannels = 2});
        std::vector<lib::EngineEvent> notes;
        notes.reserve(static_cast<std::size_t>(chord));
        for (int i = 0; i < chord; ++i)
        {
            notes.push_back(noteEvent(0, dsp::VoiceEventKind::noteOn, 40 + (i * 3), 100));
        }
        unit->process(out.block(), notes);
        for (int i = 0; i < 100; ++i)
        {
            run();
        }
    }
    float run()
    {
        if (replay.empty())
        {
            unit->process(out.block(), {});
        }
        else
        {
            unit->process(out.block(), replay[next]);
            next = (next + 1) % replay.size();
        }
        return out.channel(0)[0];
    }

private:
    std::unique_ptr<lib::Synth> unit;
    std::vector<std::vector<lib::EngineEvent>> replay;
    std::size_t next = 0;
    Buffer out;
};

Settings with(Pieces p, bool splits = true)
{
    Settings s;
    s.pieces = p;
    s.stepVelocitySplits = splits;
    return s;
}

} // namespace

TEST_CASE("MIDI in: the router and the merge on task 1's engine", "[!benchmark][engine-midi]")
{
    {
        Floor floor(16);
        BENCHMARK("keys through: the Synth alone (floor) x512")
        {
            return floor.run();
        };
    }
    for (const auto p : {Pieces::stream, Pieces::splitVoices})
    {
        const Arp off;
        Prototype proto(with(p), off, 16);
        BENCHMARK(p == Pieces::stream ? "keys through: stream x512" : "keys through: splitVoices x512")
        {
            return proto.run();
        };
    }
    {
        const Arp off;
        Library library(off, 16);
        BENCHMARK("keys through: the library x512")
        {
            return library.run();
        };
    }
    {
        const Settings decided;
        Prototype source(decided, busyArp(), 8);
        Floor floor(0, source.capture(replayBlocks));
        BENCHMARK("busy arpeggiator: the Synth replaying its notes (floor) x512")
        {
            return floor.run();
        };
    }
    {
        Prototype proto(with(Pieces::stream), busyArp(), 8);
        BENCHMARK("busy arpeggiator: stream x512")
        {
            return proto.run();
        };
    }
    {
        Prototype proto(with(Pieces::stream, false), busyArp(), 8);
        BENCHMARK("busy arpeggiator: stream, Step Velocity unsplit x512")
        {
            return proto.run();
        };
    }
    {
        Library library(busyArp(), 8);
        BENCHMARK("busy arpeggiator: the library x512")
        {
            return library.run();
        };
    }
    {
        Prototype proto(with(Pieces::splitVoices), busyArp(), 8);
        BENCHMARK("busy arpeggiator: splitVoices x512")
        {
            return proto.run();
        };
    }
    {
        Prototype proto(with(Pieces::wholeBlock), busyArp(), 8);
        BENCHMARK("busy arpeggiator: wholeBlock x512")
        {
            return proto.run();
        };
    }
}
