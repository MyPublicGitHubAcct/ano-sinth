// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The arpeggiator pattern's candidates, measured (M1.6 task 2, stage 1;
// docs/dsp/arpeggiator-pattern.md). Hidden: run with
//   build/debug/tests/dsp/anoesis_dsp_tests "[arp-pattern-report]"
// Prints Markdown tables:
//
// 1. each mode's cycle under each Up/Down reading and octave order;
// 2. Wrap (restarts or only shortens), and the developer's example;
// 3. Random's draws: repeats, shares, the longest absence, reproducibility;
// 4. the step modes' base note under a legato melody and a pedal tone;
// 5. a changing set: scripted cases, and 2000 random changes per mode;
// 6. the end of a sequence: chord-change styles under each silence rule,
//    and the last note's end;
// 7. a loose chord: spreads x orders x gather windows;
// 8. notes past the MIDI range;
// 9. renders through the real VoiceAllocator: each question's candidates
//    diffed, every candidate at host blocks 1/37/4096, allocations.

#include "arp_pattern_candidates.hpp"
#include "arp_pattern_support.hpp"

#include <anoesis/dsp/math/random.hpp>

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace
{

using namespace anoesis::test::arp_pattern;
using anoesis::test::bitIdentical;
using anoesis::test::Buffer;
namespace dsp = anoesis::dsp;

constexpr int c2 = 36;
constexpr int c3 = 48;
constexpr int d3 = 50;
constexpr int e3 = 52;
constexpr int f3 = 53;
constexpr int g3 = 55;
constexpr int a3 = 57;
constexpr int c4 = 60;

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

std::string percent(std::size_t part, std::size_t whole)
{
    return fixed(whole == 0 ? 0.0 : 100.0 * static_cast<double>(part) / static_cast<double>(whole), 1) + "%";
}

Settings mode(Mode m)
{
    Settings s;
    s.mode = m;
    return s;
}

const char* modeName(Mode m)
{
    static constexpr std::array<const char*, modeCount> labels{
        "Up", "Down", "Up/Down", "Up/Down2", "Down/Up", "Down/Up2", "Random", "Ordered", "Step", "Chord",
    };
    return labels[static_cast<std::size_t>(m)];
}

const char* continuationName(Continuation c)
{
    switch (c)
    {
    case Continuation::byCounter:
        return "by counter";
    case Continuation::byIndex:
        return "by index";
    case Continuation::byPitch:
        return "by pitch";
    case Continuation::restart:
        return "restart";
    }
    return "";
}

constexpr std::array<Continuation, 4> continuations{
    Continuation::byCounter,
    Continuation::byIndex,
    Continuation::byPitch,
    Continuation::restart,
};

const char* drawName(RandomDraw d)
{
    switch (d)
    {
    case RandomDraw::noRepeat:
        return "no repeat";
    case RandomDraw::shuffle:
        return "shuffle";
    case RandomDraw::walk:
        return "walk";
    case RandomDraw::independent:
        break;
    }
    return "independent";
}

const char* baseName(StepBase b)
{
    switch (b)
    {
    case StepBase::lowest:
        return "lowest";
    case StepBase::highest:
        return "highest";
    case StepBase::oldest:
        return "oldest";
    case StepBase::newest:
        break;
    }
    return "newest";
}

// --- 1. The modes --------------------------------------------------------------------------------

void printModes()
{
    std::cout << "\n## 1. Each mode's cycle\n\nC3 E3 G3 held (pressed G3, C3, E3), Octave 1, Wrap 0, 12 steps. "
                 "Reading (a): the plain variant skips the repeated ends, \"2\" repeats them; (b): the reverse.\n\n"
                 "| Mode | (a) | (b) | cycle (a) | cycle (b) |\n|---|---|---|---:|---:|\n";
    HeldNotes held;
    for (const int k : {g3, c3, e3})
    {
        held.press(k, 100);
    }
    for (std::size_t m = 0; m < modeCount; ++m)
    {
        const auto md = static_cast<Mode>(m);
        if (md == Mode::random)
        {
            continue;
        }
        auto a = mode(md);
        a.transpose = {0, 7, 12, 7};
        a.wrap = md == Mode::step || md == Mode::chord ? 4 : 0;
        auto b = a;
        b.turns = Turns::plainRepeatsEnds;
        std::cout << "| " << modeName(md) << " | " << names(play(a, {g3, c3, e3}, 12)) << " | "
                  << names(play(b, {g3, c3, e3}, 12)) << " | " << Pattern::cycleLength(held, a) << " | "
                  << Pattern::cycleLength(held, b) << " |\n";
    }
    std::cout << "\n(Step and Chord with Transpose 0, 7, 12, 7 and Wrap 4; Step from the newest key, E3, and Chord "
                 "lists only its lowest note.)\n\n";

    std::cout << "Cycle lengths of the turning modes, reading (a), by held keys n at Octave 1:\n\n"
                 "| n | Up | Up/Down | Up/Down2 |\n|---:|---:|---:|---:|\n";
    for (std::size_t n = 1; n <= 4; ++n)
    {
        HeldNotes h;
        for (std::size_t i = 0; i < n; ++i)
        {
            h.press(48 + (4 * static_cast<int>(i)), 100);
        }
        std::cout << "| " << n << " | " << Pattern::cycleLength(h, mode(Mode::up)) << " | "
                  << Pattern::cycleLength(h, mode(Mode::upDown)) << " | "
                  << Pattern::cycleLength(h, mode(Mode::upDown2)) << " |\n";
    }

    std::cout
        << "\nOctave 2: note-major against octave-major.\n\n| Mode | note-major | octave-major |\n|---|---|---|\n";
    for (const auto md : {Mode::up, Mode::upDown, Mode::ordered})
    {
        auto s = mode(md);
        s.octaves = 2;
        auto o = s;
        o.octaveOrder = OctaveOrder::octaveMajor;
        std::cout << "| " << modeName(md) << " | " << names(play(s, {g3, c3, e3}, 10)) << " | "
                  << names(play(o, {g3, c3, e3}, 10)) << " |\n";
    }
    std::cout << "\nThe mean interval between consecutive notes over a cycle (the return included), Up, C3 E3 G3: ";
    for (const std::size_t oct : {2U, 3U, 4U})
    {
        for (const auto order : {OctaveOrder::noteMajor, OctaveOrder::octaveMajor})
        {
            auto s = mode(Mode::up);
            s.octaves = oct;
            s.octaveOrder = order;
            const auto keys = play(s, {c3, e3, g3}, (3 * oct) + 1);
            int total = 0;
            for (std::size_t i = 1; i < keys.size(); ++i)
            {
                total += std::abs(keys[i] - keys[i - 1]);
            }
            std::cout << "Octave " << oct << (order == OctaveOrder::noteMajor ? " note-major " : " octave-major ")
                      << fixed(static_cast<double>(total) / static_cast<double>(keys.size() - 1), 1) << " st; ";
        }
    }
    std::cout << "\n";
}

// --- 2. Wrap -------------------------------------------------------------------------------------

void printWrap()
{
    std::cout << "\n## 2. Wrap\n\nC3 E3 G3, Octave 2 (6 notes), 16 steps.\n\n"
                 "| Mode | Wrap | restarts every N | only shortens |\n|---|---:|---|---|\n";
    for (const auto md : {Mode::up, Mode::upDown2})
    {
        for (const std::size_t w : {0U, 4U, 5U, 7U, 8U, 12U})
        {
            auto s = mode(md);
            s.octaves = 2;
            s.wrap = w;
            auto o = s;
            o.wrapCount = WrapCount::shortensOnly;
            std::cout << "| " << modeName(md) << " | " << (w == 0 ? std::string{"-"} : std::to_string(w)) << " | "
                      << names(play(s, {c3, e3, g3}, 16)) << " | " << names(play(o, {c3, e3, g3}, 16)) << " |\n";
        }
    }
    std::cout << "\nThe developer's example, 4 keys (C3 E3 G3 C4) at Wrap 4, 16 steps, both readings:\n\n";
    for (const auto turns : {Turns::plainSkipsEnds, Turns::plainRepeatsEnds})
    {
        std::set<std::vector<int>> distinct;
        for (const auto md : {Mode::up, Mode::upDown, Mode::upDown2})
        {
            auto s = mode(md);
            s.turns = turns;
            s.wrap = 4;
            distinct.insert(play(s, {c3, e3, g3, c4}, 16));
        }
        std::cout << "- reading " << (turns == Turns::plainSkipsEnds ? "(a)" : "(b)")
                  << ": Up, Up/Down and Up/Down2 give " << distinct.size() << " distinct sequence(s).\n";
    }
    std::cout << "\nWrap above a short pattern: 3 keys (Up, Octave 1) at Wrap 8, a 16-step bar:\n\n";
    for (const auto wc : {WrapCount::restarts, WrapCount::shortensOnly})
    {
        auto s = mode(Mode::up);
        s.wrap = 8;
        s.wrapCount = wc;
        std::cout << "- " << (wc == WrapCount::restarts ? "restarts: " : "only shortens: ")
                  << names(play(s, {c3, e3, g3}, 16)) << "\n";
    }
    std::cout << "\nStep, Transpose 0..15 by step, Wrap 0, 8, 16: ";
    for (const std::size_t w : {0U, 8U, 16U})
    {
        auto s = mode(Mode::step);
        for (std::size_t i = 0; i < stepCount; ++i)
        {
            s.transpose[i] = static_cast<int>(i);
        }
        s.wrap = w;
        const auto keys = play(s, {c3}, 32);
        std::size_t period = 1;
        while (period < keys.size() && keys[period] != keys[0])
        {
            ++period;
        }
        std::cout << "Wrap " << w << " repeats every " << period << " steps; ";
    }
    std::cout << "\n";
}

// --- 3. Random -----------------------------------------------------------------------------------

void printRandom()
{
    std::cout << "\n## 3. Random\n\nC3 E3 G3 C4 (n = 4), Octave 1, 4000 steps, 10 seeds (means; the worst seed for "
                 "the longest absence).\n\n| Draw | immediate repeats | largest share | longest absence (steps) | "
                 "mean move (places) | same twice from one seed |\n|---|---:|---:|---:|---:|---|\n";
    constexpr std::size_t steps = 4000;
    const std::array<int, 4> order{c3, e3, g3, c4};
    for (const auto d : {RandomDraw::independent, RandomDraw::noRepeat, RandomDraw::shuffle, RandomDraw::walk})
    {
        double repeats = 0.0;
        double largest = 0.0;
        std::size_t absence = 0;
        double moves = 0.0;
        bool same = true;
        for (std::uint64_t seed = 1; seed <= 10; ++seed)
        {
            auto s = mode(Mode::random);
            s.randomDraw = d;
            const auto keys = play(s, {c3, e3, g3, c4}, steps, seed);
            same = same && keys == play(s, {c3, e3, g3, c4}, steps, seed);
            std::array<std::size_t, 4> count{};
            std::array<std::size_t, 4> last{};
            std::size_t r = 0;
            double move = 0.0;
            for (std::size_t i = 0; i < keys.size(); ++i)
            {
                const auto k = static_cast<std::size_t>(std::ranges::find(order, keys[i]) - order.begin());
                ++count[k];
                absence = std::max(absence, i - last[k]);
                last[k] = i;
                if (i > 0)
                {
                    const auto p = static_cast<std::size_t>(std::ranges::find(order, keys[i - 1]) - order.begin());
                    r += k == p ? 1 : 0;
                    move += std::abs(static_cast<double>(k) - static_cast<double>(p));
                }
            }
            repeats += static_cast<double>(r) / static_cast<double>(steps - 1);
            largest += static_cast<double>(*std::ranges::max_element(count)) / static_cast<double>(steps);
            moves += move / static_cast<double>(steps - 1);
        }
        const char* label = drawName(d);
        std::cout << "| " << label << " | " << fixed(100.0 * repeats / 10.0, 1) << "% | "
                  << fixed(100.0 * largest / 10.0, 1) << "% | " << absence << " | " << fixed(moves / 10.0, 2) << " | "
                  << (same ? "yes" : "no") << " |\n";
    }

    std::cout << "\nOctave 3 with C3 E3 G3 (independent, 9000 steps): each octave's share: ";
    auto s = mode(Mode::random);
    s.octaves = 3;
    const auto keys = play(s, {c3, e3, g3}, 9000, 11);
    std::array<std::size_t, 3> octave{};
    for (const int k : keys)
    {
        ++octave[static_cast<std::size_t>((k - c3) / 12)];
    }
    for (std::size_t o = 0; o < 3; ++o)
    {
        std::cout << percent(octave[o], keys.size()) << " ";
    }
    auto w = mode(Mode::random);
    w.wrap = 4;
    w.wrapRepeatsRandom = true;
    std::cout << "\n\nWrap 4 repeating the draws (a locked riff), 12 steps: " << names(play(w, {c3, e3, g3, c4}, 12, 9))
              << "; without: ";
    w.wrapRepeatsRandom = false;
    std::cout << names(play(w, {c3, e3, g3, c4}, 12, 9)) << "\n";
}

// --- 4. Step's base note -------------------------------------------------------------------------

/// A legato melody: a new key every step, pressed `lead` samples before the
/// step, the previous one released `overlap` samples after the new press.
std::vector<ScriptKey> legatoMelody(std::size_t notes, std::size_t lead, std::size_t overlap, std::uint64_t seed)
{
    dsp::Random rng{seed};
    std::vector<ScriptKey> script;
    int previous = -1;
    for (std::size_t i = 0; i < notes; ++i)
    {
        int key = previous;
        while (key == previous)
        {
            key = 48 + static_cast<int>(rng.nextUint32() % 13U);
        }
        const std::uint64_t at = (6000 * (i + 1)) - lead;
        script.push_back(press(i == 0 ? 0 : at, key));
        if (previous >= 0)
        {
            script.push_back(lift(at + overlap, previous));
        }
        previous = key;
    }
    script.push_back(lift((6000 * (notes + 1)) - lead + overlap, previous));
    sortScript(script);
    return script;
}

/// The newest key held at each sample (from the script).
int newestAt(const std::vector<ScriptKey>& script, std::uint64_t at)
{
    HeldNotes held;
    for (const auto& k : script)
    {
        if (k.at > at)
        {
            break;
        }
        if (k.on)
        {
            held.press(k.key, k.velocity);
        }
        else
        {
            held.release(k.key);
        }
    }
    return held.newest();
}

void printStepBase()
{
    std::cout << "\n## 4. Step: the base note\n\nA legato melody of 200 random keys (C3-C4), each pressed 5 ms before "
                 "its step, the previous released after an overlap; Step with Transpose 0. The share of steps "
                 "playing the newest key (the melody's note).\n\n| Base | overlap 2 ms (released before the step) "
                 "| 10 ms | 60 ms |\n|---|---:|---:|---:|\n";
    for (const auto b : {StepBase::newest, StepBase::lowest, StepBase::highest, StepBase::oldest})
    {
        const char* label = b == StepBase::newest ? "newest (last pressed)" : baseName(b);
        std::cout << "| " << label << " |";
        for (const std::size_t overlap : {96U, 480U, 2880U})
        {
            const auto script = legatoMelody(200, 240, overlap, 3);
            auto s = mode(Mode::step);
            s.stepBase = b;
            const auto steps = stepsOf(s, script, std::size_t{6000} * 202);
            std::size_t follow = 0;
            for (const auto& st : steps)
            {
                follow += st.notes.count > 0 && st.notes.notes[0].key == newestAt(script, st.at) ? 1U : 0U;
            }
            std::cout << " " << percent(follow, steps.size()) << " |";
        }
        std::cout << "\n";
    }

    std::cout << "\nA pedal tone: C2 held throughout, a melody (E3 G3 A3 G3, one per two steps, legato) on top; "
                 "Step, Transpose 0, 12, 0, 12; 8 steps.\n\n| Base | steps |\n|---|---|\n";
    std::vector<ScriptKey> script{
        press(0, c2),     press(0, e3),    press(12000, g3), lift(12100, e3),
        press(24000, a3), lift(24100, g3), press(36000, g3), lift(36100, a3),
    };
    sortScript(script);
    for (const auto b : {StepBase::newest, StepBase::lowest, StepBase::highest, StepBase::oldest})
    {
        auto s = mode(Mode::step);
        s.stepBase = b;
        s.transpose = {0, 12, 0, 12, 0, 12, 0, 12, 0, 12, 0, 12, 0, 12, 0, 12};
        const char* label = baseName(b);
        std::cout << "| " << label << " | " << names(firstKeys(stepsOf(s, script, 48000))) << " |\n";
    }
}

// --- 5. A changing set ---------------------------------------------------------------------------

struct Case
{
    const char* label;
    Mode mode;
    std::vector<int> start;
    std::size_t at; ///< the step before which the set changes
    std::vector<int> add;
    std::vector<int> remove;
};

void printChanges()
{
    std::cout << "\n## 5. A changing set\n\nThe set changes between two steps; 10 steps, the change before step "
                 "*k* (marked |).\n\n| Case | by counter | by index | by pitch | restart |\n|---|---|---|---|---|\n";
    const std::vector<Case> cases{
        {
            .label = "Up C3 E3 G3, D3 added after E3",
            .mode = Mode::up,
            .start = {c3, e3, g3},
            .at = 5,
            .add = {d3},
            .remove = {},
        },
        {
            .label = "Up C3 E3 G3, A3 added after E3",
            .mode = Mode::up,
            .start = {c3, e3, g3},
            .at = 5,
            .add = {a3},
            .remove = {},
        },
        {
            .label = "Up C3 E3 G3, E3 released while it plays",
            .mode = Mode::up,
            .start = {c3, e3, g3},
            .at = 5,
            .add = {},
            .remove = {e3},
        },
        {
            .label = "Up C3 E3 G3, C3 released after E3",
            .mode = Mode::up,
            .start = {c3, e3, g3},
            .at = 5,
            .add = {},
            .remove = {c3},
        },
        {
            .label = "Up C3 E3 G3 -> D3 F3 A3 (legato)",
            .mode = Mode::up,
            .start = {c3, e3, g3},
            .at = 5,
            .add = {d3, f3, a3},
            .remove = {c3, e3, g3},
        },
        {
            .label = "Up/Down C3 E3 G3 C4, D3 added on the way down",
            .mode = Mode::upDown,
            .start = {c3, e3, g3, c4},
            .at = 5,
            .add = {d3},
            .remove = {},
        },
        {
            .label = "Ordered G3 C3 E3, C3 released and pressed again",
            .mode = Mode::ordered,
            .start = {g3, c3, e3},
            .at = 4,
            .add = {c3},
            .remove = {c3},
        },
    };
    for (const auto& c : cases)
    {
        std::cout << "| " << c.label << " |";
        for (const auto cont : continuations)
        {
            auto s = mode(c.mode);
            s.continuation = cont;
            HeldNotes held;
            for (const int k : c.start)
            {
                held.press(k, 100);
            }
            Pattern pattern{1};
            pattern.reset();
            StepNotes notes;
            std::string out;
            for (std::size_t i = 0; i < 10; ++i)
            {
                if (i == c.at)
                {
                    for (const int k : c.remove)
                    {
                        held.release(k);
                    }
                    for (const int k : c.add)
                    {
                        held.press(k, 100);
                    }
                    out += " |";
                }
                pattern.next(held, s, notes);
                out += " " + noteName(notes.notes[0].key);
            }
            std::cout << out << " |";
        }
        std::cout << "\n";
    }

    std::cout << "\n2000 random changes per row: 3-5 keys from C3-C5, 4-11 steps, then one key added or released "
                 "(at least 2 stay), then two of the new cycles. *Repeat*: the note after the change is the note "
                 "before it. *Unheard*: a key held throughout goes unplayed for more than a cycle (the longer of the "
                 "two). *Off course*: the note after the change isn't the one after the last note played, on its way "
                 "(by pitch's note, by definition).\n\n"
                 "| Mode | Rule | repeat | unheard | off course |\n|---|---|---:|---:|---:|\n";
    for (const auto md : {Mode::up, Mode::upDown, Mode::upDown2})
    {
        for (const std::size_t oct : {1U, 2U})
        {
            for (const auto cont : continuations)
            {
                std::size_t repeats = 0;
                std::size_t unheard = 0;
                std::size_t off = 0;
                constexpr std::size_t trials = 2000;
                for (std::size_t trial = 0; trial < trials; ++trial)
                {
                    dsp::Random rng{trial + 100};
                    HeldNotes held;
                    const auto size = 3 + (rng.nextUint32() % 3U);
                    while (held.size() < size)
                    {
                        held.press(48 + static_cast<int>(rng.nextUint32() % 25U), 100);
                    }
                    auto s = mode(md);
                    s.octaves = oct;
                    s.continuation = cont;
                    auto ideal = s;
                    ideal.continuation = Continuation::byPitch;
                    Pattern pattern{1};
                    Pattern reference{1};
                    pattern.reset();
                    reference.reset();
                    StepNotes notes;
                    StepNotes ref;
                    const auto before = 4 + (rng.nextUint32() % 8U);
                    std::vector<int> played;
                    for (std::size_t i = 0; i < before; ++i)
                    {
                        pattern.next(held, s, notes);
                        reference.next(held, ideal, ref);
                        played.push_back(notes.notes[0].key);
                    }
                    const auto oldLength = Pattern::cycleLength(held, s);
                    const HeldNotes old = held;
                    if ((rng.nextUint32() & 1U) != 0 && held.size() > 2)
                    {
                        held.release(held.sorted(rng.nextUint32() % held.size()));
                    }
                    else
                    {
                        int k = 0;
                        do
                        {
                            k = 48 + static_cast<int>(rng.nextUint32() % 25U);
                        } while (held.contains(k));
                        held.press(k, 100);
                    }
                    const auto newLength = Pattern::cycleLength(held, s);
                    for (std::size_t i = 0; i < 2 * newLength; ++i)
                    {
                        pattern.next(held, s, notes);
                        reference.next(held, ideal, ref);
                        if (i == 0)
                        {
                            repeats += notes.notes[0].key == played.back() ? 1U : 0U;
                            off += notes.notes[0].key != ref.notes[0].key ? 1U : 0U;
                        }
                        played.push_back(notes.notes[0].key);
                    }
                    // A key held throughout, unplayed for longer than a cycle across the change.
                    const auto limit = std::max(oldLength, newLength);
                    bool gap = false;
                    for (std::size_t i = 0; i < old.size() && !gap; ++i)
                    {
                        const int base = old.sorted(i);
                        if (!held.contains(base))
                        {
                            continue;
                        }
                        for (std::size_t o = 0; o < oct && !gap; ++o)
                        {
                            const int k = base + (12 * static_cast<int>(o));
                            std::size_t last = 0;
                            bool seen = false;
                            for (std::size_t j = 0; j < played.size(); ++j)
                            {
                                if (played[j] != k)
                                {
                                    continue;
                                }
                                if (seen && j - last > limit && j >= before && last < before + newLength)
                                {
                                    gap = true;
                                }
                                last = j;
                                seen = true;
                            }
                            if (seen && last < before && played.size() - last > limit)
                            {
                                gap = true;
                            }
                        }
                    }
                    unheard += gap ? 1 : 0;
                }
                std::cout << "| " << modeName(md) << ", Octave " << oct << " | " << continuationName(cont) << " | "
                          << percent(repeats, trials) << " | " << percent(unheard, trials) << " | "
                          << percent(off, trials) << " |\n";
            }
        }
    }
}

// --- 6. The end of a sequence --------------------------------------------------------------------

struct Style
{
    const char* label;
    std::vector<ScriptKey> script;
};

std::vector<Style> changeStyles()
{
    // C3 E3 G3 from 0 (steps at 0, 6000, ...); D3 F3 A3 from about step 4.
    std::vector<Style> out;
    const auto make = [](const char* label, std::uint64_t offAt, std::uint64_t onAt, bool onFirst)
    {
        std::vector<ScriptKey> s = chordOn(0, {c3, e3, g3});
        if (onFirst)
        {
            append(s, chordOn(onAt, {d3, f3, a3}));
            append(s, chordOff(offAt, {c3, e3, g3}));
        }
        else
        {
            append(s, chordOff(offAt, {c3, e3, g3}));
            append(s, chordOn(onAt, {d3, f3, a3}));
        }
        append(s, chordOff(60000, {d3, f3, a3}));
        sortScript(s);
        return Style{.label = label, .script = s};
    };
    out.push_back(make("quantised, offs then ons on the step", 24000, 24000, false));
    out.push_back(make("quantised, ons then offs on the step", 24000, 24000, true));
    out.push_back(make("legato, 10 ms overlap across the step", 24240, 23760, true));
    out.push_back(make("a 20 ms gap, the new chord 3 ms late", 23184, 24144, false));
    out.push_back(make("a 50 ms gap, the new chord 5 ms late", 21840, 24240, false));
    out.push_back(make("a 20 ms gap, the new chord 3 ms early", 22896, 23856, false));
    out.push_back(make("a rest of 2 steps, then 3 ms late", 21000, 36144, false));
    return out;
}

void printEnd()
{
    std::cout << "\n## 6. The end of a sequence\n\nUp, C3 E3 G3 from 0 (a step every 6000 samples), then D3 F3 A3 "
                 "near step 4 (24000); by index. The first step of the new chord: its sample, its index in the "
                 "sequence (0 is a restart) and the notes from there.\n\n| Style | after each event | after each "
                 "sample | until the next step |\n|---|---|---|---|\n";
    for (const auto& style : changeStyles())
    {
        std::cout << "| " << style.label << " |";
        for (const auto rule : {Silence::perEvent, Silence::perSample, Silence::untilNextStep})
        {
            auto s = mode(Mode::up);
            s.silence = rule;
            const auto steps = stepsOf(s, style.script, 60000);
            std::size_t first = 0;
            while (first < steps.size() && steps[first].notes.notes[0].key != d3 &&
                   steps[first].notes.notes[0].key != f3 && steps[first].notes.notes[0].key != a3)
            {
                ++first;
            }
            if (first >= steps.size())
            {
                std::cout << " none |";
                continue;
            }
            std::string notes;
            for (std::size_t i = first; i < std::min(first + 4, steps.size()); ++i)
            {
                notes += " " + noteName(steps[i].notes.notes[0].key);
            }
            std::cout << " " << steps[first].at << ", #" << steps[first].index << ":" << notes << " |";
        }
        std::cout << "\n";
    }

    std::cout << "\nThe last note's end: one key, released at 30% of its step at Gate 80% (step 6000, gate 4800); "
                 "the note's length through the allocator (to the start of its release).\n\n";
    for (const auto rule : {LastNote::atGate, LastNote::atRelease})
    {
        auto s = mode(Mode::up);
        s.lastNote = rule;
        const std::vector<ScriptKey> script{press(0, c3), lift(1800, c3)};
        const auto r = render(s, script, 8000, 512, Timing{.step = 6000, .gate = 4800});
        // The release starts where the sine's envelope first falls below 1.
        const auto ch = r.out.channel(0);
        std::size_t end = 0;
        float peak = 0.0f;
        for (std::size_t i = 0; i < ch.size(); ++i)
        {
            peak = std::max(peak, std::abs(ch[i]));
            if (std::abs(ch[i]) > 0.0f)
            {
                end = i;
            }
        }
        std::cout << "- " << (rule == LastNote::atGate ? "at its gate" : "at the release") << ": sound until sample "
                  << end << " (" << fixed(static_cast<double>(end) / 48.0, 1) << " ms; the release is 5 ms).\n";
    }
}

// --- 7. A loose chord ----------------------------------------------------------------------------

void printLoose()
{
    std::cout << "\n## 7. A loose chord\n\nC3 E3 G3 pressed one after another, `spread` apart, in each of the 6 "
                 "orders; Up, Octave 1. *Lowest first*: the first note is C3. *Whole first cycle*: the first 3 steps "
                 "play C3, E3 and G3 once each. *Delay*: the first note after the first press.\n\n"
                 "| Spread | gather | delay | lowest first | whole first cycle: by counter / by index / by pitch / "
                 "restart |\n|---:|---:|---:|---:|---|\n";
    const std::array<std::array<int, 3>, 6> orders{
        std::array{c3, e3, g3}, std::array{c3, g3, e3}, std::array{e3, c3, g3},
        std::array{e3, g3, c3}, std::array{g3, c3, e3}, std::array{g3, e3, c3},
    };
    for (const std::size_t spreadMs : {0U, 1U, 2U, 5U, 10U, 20U, 40U})
    {
        for (const std::size_t gatherMs : {0U, 5U, 10U, 20U})
        {
            if (gatherMs > 0 && spreadMs == 0)
            {
                continue;
            }
            const auto spread = 48 * spreadMs;
            std::size_t lowest = 0;
            std::array<std::size_t, 4> whole{};
            std::uint64_t delay = 0;
            for (const auto& order : orders)
            {
                std::vector<ScriptKey> script;
                script.reserve(6);
                for (std::size_t i = 0; i < 3; ++i)
                {
                    script.push_back(press(i * spread, order[i]));
                }
                append(script, chordOff(40000, {c3, e3, g3}));
                for (std::size_t ci = 0; ci < continuations.size(); ++ci)
                {
                    auto s = mode(Mode::up);
                    s.gather = 48 * gatherMs;
                    s.continuation = continuations[ci];
                    const auto keys = firstKeys(stepsOf(s, script, 40000));
                    std::vector<int> first(keys.begin(), keys.begin() + 3);
                    std::ranges::sort(first);
                    whole[ci] += first == std::vector<int>{c3, e3, g3} ? 1U : 0U;
                    if (ci == 1)
                    {
                        lowest += keys[0] == c3 ? 1U : 0U;
                        delay = stepsOf(s, script, 40000)[0].at;
                    }
                }
            }
            std::cout << "| " << spreadMs << " ms | " << gatherMs << " ms | "
                      << fixed(static_cast<double>(delay) / 48.0, 1) << " ms | " << lowest << "/6 | " << whole[0]
                      << " / " << whole[1] << " / " << whole[2] << " / " << whole[3] << " (of 6) |\n";
        }
    }
}

// --- 8. Out of range -----------------------------------------------------------------------------

void printRange()
{
    std::cout << "\n## 8. Notes past the MIDI range (0-127)\n\n| Case | clamp | skip | fold |\n|---|---|---|---|\n";
    const auto row = [](const char* label, Settings s, std::initializer_list<int> keys, std::size_t steps)
    {
        std::cout << "| " << label << " |";
        for (const auto rule : {OutOfRange::clamp, OutOfRange::skip, OutOfRange::fold})
        {
            s.outOfRange = rule;
            std::cout << " " << names(play(s, keys, steps)) << " |";
        }
        std::cout << "\n";
    };
    auto up = mode(Mode::up);
    up.octaves = 4;
    row("Up, Octave 4, C7 E7 (96, 100)", up, {96, 100}, 8);
    auto st = mode(Mode::step);
    st.transpose = {0, 12, 24, -24};
    st.wrap = 4;
    row("Step from C9 (120), Transpose 0 +12 +24 -24", st, {120}, 4);
    row("Step from A#-1 (10), Transpose 0 +12 +24 -24", st, {10}, 4);
}

// --- 9. Renders ----------------------------------------------------------------------------------

std::vector<ScriptKey> busyScript()
{
    std::vector<ScriptKey> script;
    append(script, chordOn(1000, {c3, e3, g3}));
    script.push_back(press(20011, d3));
    script.push_back(lift(31000, e3));
    append(script, chordOff(50000, {c3, d3, g3}));
    script.push_back(press(56003, g3));
    script.push_back(press(56099, c4));
    script.push_back(press(56150, e3));
    append(script, chordOff(70000, {g3, c4, e3}));
    sortScript(script);
    return script;
}

void printRenders()
{
    constexpr std::size_t length = 76000;
    const auto script = busyScript();
    std::cout << "\n## 9. Renders through the real VoiceAllocator\n\nA script with a chord, a key added and one "
                 "released, silence, and a loose chord (76000 samples at 48 kHz); a sine per note (instant attack, "
                 "5 ms release, filters bypassed). Each candidate against the first of its group: the first sample "
                 "that differs, and the largest difference.\n\n| Question | Candidate | first difference | peak "
                 "|\n|---|---|---:|---:|\n";
    struct Pair
    {
        const char* question;
        const char* label;
        Settings s;
    };
    std::vector<Pair> pairs;
    auto ud = mode(Mode::upDown);
    ud.octaves = 2;
    pairs.push_back({.question = "Up/Down's reading", .label = "(a) plain skips the ends", .s = ud});
    auto b = ud;
    b.turns = Turns::plainRepeatsEnds;
    pairs.push_back({.question = "Up/Down's reading", .label = "(b) plain repeats the ends", .s = b});
    auto om = ud;
    om.octaveOrder = OctaveOrder::octaveMajor;
    pairs.push_back({.question = "Octave order", .label = "note-major", .s = ud});
    pairs.push_back({.question = "Octave order", .label = "octave-major", .s = om});
    for (const auto c : continuations)
    {
        auto s = ud;
        s.continuation = c;
        pairs.push_back({.question = "A changing set", .label = continuationName(c), .s = s});
    }
    auto atRelease = ud;
    atRelease.lastNote = LastNote::atRelease;
    pairs.push_back({.question = "The last note", .label = "at its gate", .s = ud});
    pairs.push_back({.question = "The last note", .label = "at the release", .s = atRelease});
    auto gather = ud;
    gather.gather = 240;
    pairs.push_back({.question = "A loose chord", .label = "at the press", .s = ud});
    pairs.push_back({.question = "A loose chord", .label = "gathered 5 ms", .s = gather});

    const char* group = "";
    Buffer reference{2, length};
    for (const auto& p : pairs)
    {
        const auto r = render(p.s, script, length, 512);
        if (std::string{group} != p.question)
        {
            group = p.question;
            reference = r.out;
            std::cout << "| " << p.question << " | " << p.label << " | (reference) | |\n";
            continue;
        }
        const auto d = difference(reference, r.out);
        std::cout << "| " << p.question << " | " << p.label << " | "
                  << (d.identical ? std::string{"identical"} : std::to_string(d.first)) << " | "
                  << (d.identical ? std::string{"-"} : fixed(d.peakDb, 1) + " dBFS") << " |\n";
    }

    std::size_t same = 0;
    std::size_t total = 0;
    std::size_t allocations = 0;
    for (std::size_t m = 0; m < modeCount; ++m)
    {
        for (const auto c : continuations)
        {
            for (const std::size_t oct : {1U, 3U})
            {
                auto s = mode(static_cast<Mode>(m));
                s.continuation = c;
                s.octaves = oct;
                s.transpose = {0, 12, 7, -5, 3};
                s.wrap = 5;
                const auto x = render(s, script, length, 4096);
                const auto y = render(s, script, length, 37);
                const auto z = render(s, script, length, 1);
                same += bitIdentical(x.out, y.out) && bitIdentical(x.out, z.out) ? 1U : 0U;
                allocations += x.allocations + y.allocations + z.allocations;
                ++total;
            }
        }
    }
    std::cout << "\nEvery mode x every changing-set rule x Octave 1 and 3 (Wrap 5): " << same << " of " << total
              << " the same to the bit at host blocks of 1, 37 and 4096; " << allocations << " allocations.\n";
}

} // namespace

TEST_CASE("Arp pattern: the candidates, measured", "[.][arp-pattern-report]")
{
    std::cout << "# The arpeggiator's pattern (M1.6 task 2, stage 1), 48 kHz, a step every 6000 samples (1/16 at "
                 "120 BPM), Gate 50% unless stated\n";
    printModes();
    printWrap();
    printRandom();
    printStepBase();
    printChanges();
    printEnd();
    printLoose();
    printRange();
    printRenders();
    SUCCEED();
}
