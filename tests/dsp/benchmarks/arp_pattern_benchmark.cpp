// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// CPU cost of the arpeggiator pattern (M1.6 task 2;
// docs/dsp/arpeggiator-pattern.md): the stage-1 prototype, and beside it the
// library as built (dsp::sequencing, the rows marked "library"). One step
// each (ns per step, not per sample):
//
// - Up over 3 keys, and over all 128 keys at Octave 4 (the set's select);
// - Ordered, Chord and a shuffle over 128 keys at Octave 4;
// - by pitch's search after a change at every step (128 keys alternating
//   with 127, Up/Down at Octave 4, a 1022-step cycle): the worst case;
// - a key pressed and released in the set;
// - the stand-in clock with keys held and no event in the block (x512).
//
// The library rows repeat the decided ones: Up, Ordered, Chord, an
// independent Random draw (with the prototype's own for comparison), by
// index under a change at every step, the held set, and the stand-in clock
// on the library (arp_library_clock.hpp).
//
// Tagged [!benchmark][arp-pattern]: run with
// tools/bench.sh "[arp-pattern]" in relwithdebinfo.

#include "../sequencing/arp_library_clock.hpp"
#include "../sequencing/arp_pattern_candidates.hpp"

#include <anoesis/dsp/sequencing/arp_modes.hpp>
#include <anoesis/dsp/sequencing/arp_pattern.hpp>
#include <anoesis/dsp/sequencing/held_notes.hpp>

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

seq::HeldNotes libraryKeys(int count)
{
    seq::HeldNotes h;
    for (int k = 0; k < count; ++k)
    {
        h.press(k, 100);
    }
    return h;
}

void libraryStepBenchmark(const std::string& name, const seq::PatternSettings& s, seq::HeldNotes held,
                          bool changing = false)
{
    auto pattern = std::make_unique<seq::Pattern>(1);
    (*pattern).reset();
    auto notes = std::make_unique<seq::StepNotes>();
    seq::HeldNotes other = held;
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
    auto independent = wide;
    independent.mode = Mode::random;
    stepBenchmark("arp pattern: Random independent, 128 keys, Octave 4", independent, keys(128));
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

    // The library as built (dsp::sequencing), on the decided settings.
    const seq::PatternSettings libUp{};
    libraryStepBenchmark("arp pattern (library): Up, 3 keys", libUp, libraryKeys(3));
    auto libWide = libUp;
    libWide.octaves = 4;
    libraryStepBenchmark("arp pattern (library): Up, 128 keys, Octave 4", libWide, libraryKeys(128));
    auto libOrdered = libWide;
    libOrdered.mode = seq::ArpMode::ordered;
    libraryStepBenchmark("arp pattern (library): Ordered, 128 keys, Octave 4", libOrdered, libraryKeys(128));
    auto libChord = libUp;
    libChord.mode = seq::ArpMode::chord;
    libraryStepBenchmark("arp pattern (library): Chord, 128 keys", libChord, libraryKeys(128));
    auto libRandom = libWide;
    libRandom.mode = seq::ArpMode::random;
    libraryStepBenchmark("arp pattern (library): Random independent, 128 keys, Octave 4", libRandom, libraryKeys(128));
    auto libIndex = libWide;
    libIndex.mode = seq::ArpMode::upDown;
    libraryStepBenchmark("arp pattern (library): by index, a change every step, Up/Down, 128 keys, Octave 4", libIndex,
                         libraryKeys(128), true);

    seq::HeldNotes libHeld = libraryKeys(16);
    BENCHMARK("arp pattern (library): a key pressed and released, 16 held")
    {
        libHeld.press(100, 90);
        libHeld.release(100);
        return libHeld.size();
    };

    auto libArp = std::make_unique<LibraryArp>(libUp, Timing{.step = 6000000, .gate = 3000000}, 1);
    (*libArp).reset();
    libArp->process(512, chordKeys, *events);
    BENCHMARK("arp pattern (library): the stand-in clock, keys held, no event x512")
    {
        libArp->process(512, std::span<const KeyEvent>{}, *events);
        return events->count;
    };
}
