// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// CPU cost of the arpeggiator pattern's stage-1 prototype (M1.6 task 2;
// docs/dsp/arpeggiator-pattern.md). One step each (ns per step, not per
// sample):
//
// - Up over 3 keys, and over all 128 keys at Octave 4 (the set's select);
// - Ordered, Chord and a shuffle over 128 keys at Octave 4;
// - by pitch's search after a change at every step (128 keys alternating
//   with 127, Up/Down at Octave 4, a 1022-step cycle): the worst case;
// - a key pressed and released in the set;
// - the stand-in clock with keys held and no event in the block (x512).
//
// Tagged [!benchmark][arp-pattern]: run with
// tools/bench.sh "[arp-pattern]" in relwithdebinfo.

#include "../sequencing/arp_pattern_candidates.hpp"

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <span>
#include <string>

namespace
{

using namespace anoesis::test::arp_pattern;

HeldNotes keys(int count)
{
    HeldNotes h;
    for (int k = 0; k < count; ++k)
    {
        h.press(k, 100);
    }
    return h;
}

void stepBenchmark(const std::string& name, const Settings& s, HeldNotes held, bool changing = false)
{
    auto pattern = std::make_unique<Pattern>(1);
    (*pattern).reset();
    auto notes = std::make_unique<StepNotes>();
    HeldNotes other = held;
    other.release(64);
    bool flip = false;
    BENCHMARK(std::string{name})
    {
        flip = changing && !flip;
        pattern->next(flip ? other : held, s, *notes);
        return notes->count;
    };
}

} // namespace

TEST_CASE("Arp pattern: CPU per step", "[!benchmark][arp-pattern]")
{
    Settings up;
    up.mode = Mode::up;
    stepBenchmark("arp pattern: Up, 3 keys", up, keys(3));
    auto wide = up;
    wide.octaves = 4;
    stepBenchmark("arp pattern: Up, 128 keys, Octave 4", wide, keys(128));
    auto ordered = wide;
    ordered.mode = Mode::ordered;
    stepBenchmark("arp pattern: Ordered, 128 keys, Octave 4", ordered, keys(128));
    auto chord = up;
    chord.mode = Mode::chord;
    stepBenchmark("arp pattern: Chord, 128 keys", chord, keys(128));
    auto shuffle = wide;
    shuffle.mode = Mode::random;
    shuffle.randomDraw = RandomDraw::shuffle;
    stepBenchmark("arp pattern: Random shuffle, 128 keys, Octave 4", shuffle, keys(128));
    auto pitch = wide;
    pitch.mode = Mode::upDown;
    pitch.continuation = Continuation::byPitch;
    stepBenchmark("arp pattern: by pitch, a change every step, Up/Down, 128 keys, Octave 4", pitch, keys(128), true);
    auto index = pitch;
    index.continuation = Continuation::byIndex;
    stepBenchmark("arp pattern: by index, a change every step, Up/Down, 128 keys, Octave 4", index, keys(128), true);

    HeldNotes h = keys(16);
    BENCHMARK("arp pattern: a key pressed and released, 16 held")
    {
        h.press(100, 90);
        h.release(100);
        return h.size();
    };

    auto arp = std::make_unique<Arp>(up, Timing{.step = 6000000, .gate = 3000000}, 1);
    (*arp).reset();
    auto events = std::make_unique<VoiceEvents>();
    const std::array<KeyEvent, 3> chordKeys{
        KeyEvent{.offset = 0, .key = 48},
        KeyEvent{.offset = 0, .key = 52},
        KeyEvent{.offset = 0, .key = 55},
    };
    arp->process(512, chordKeys, *events);
    BENCHMARK("arp pattern: the stand-in clock, keys held, no event x512")
    {
        arp->process(512, std::span<const KeyEvent>{}, *events);
        return events->count;
    };
}
