// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The engine's frame, stage 1 (M1.8 task 1): the measurements behind
// docs/dsp/engine-events.md, printed as its Markdown tables. Hidden; run in
// relwithdebinfo:
//
//   build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[engine-report]"
//
// CPU is in benchmarks/engine_benchmark.cpp.

#include "engine_support.hpp"

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::engine;

namespace
{

Settings with(Split split, SameSample order = SameSample::parametersFirst)
{
    Settings s;
    s.split = split;
    s.order = order;
    return s;
}

const char* splitName(Split s)
{
    switch (s)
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

const Settings defaults;

const char* orderName(SameSample o)
{
    switch (o)
    {
    case SameSample::parametersFirst:
        return "parametersFirst";
    case SameSample::notesFirst:
        return "notesFirst";
    case SameSample::listOrder:
        return "listOrder";
    }
    return "?";
}

std::string fixed(double x, int places)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(places) << x;
    return s.str();
}

std::string db(double x)
{
    if (x <= -998.0)
    {
        return "identical";
    }
    return fixed(x, 1);
}

std::string sci(double x)
{
    if (x <= 0.0)
    {
        return "0";
    }
    std::ostringstream s;
    s << std::setprecision(2) << x;
    return s.str();
}

} // namespace

TEST_CASE("Engine report", "[.][engine-report]")
{
    // --- Table 1: the frame against the assembly ---------------------------------------------
    std::cout << "\n#### Table 1: the frame against LibrarySoloEngine (the assembly's script: notes, Mix, Solo, Part "
                 "select, slot Volume and Pan), 48 kHz, 0.5 s\n\n";
    std::cout << "| Patch | Candidate | Host block 1 | 37 | 4096 |\n|---|---|---|---|---|\n";
    const auto script = assemblyScript();
    using Named = std::pair<const char*, const Patch*>;
    const std::array patches{
        Named{"init", &initPatch},
        Named{"two parts", &twoParts},
        Named{"pad", &pad},
    };
    for (const auto& [name, patch] : patches)
    {
        for (const auto split : {Split::everyEvent, Split::perStage, Split::grid32, Split::blockStart})
        {
            std::cout << "| " << name << " | " << splitName(split) << " |";
            for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
            {
                Setup s;
                s.patch = *patch;
                s.hostBlock = block;
                const auto reference = renderAssembly(s, script);
                const auto r = renderCandidate(with(split), s, script);
                std::cout << " "
                          << (sameBits(r.out, reference.out) ? "to the bit" : db(differenceDb(r.out, reference.out)))
                          << " |";
            }
            std::cout << "\n";
        }
    }

    // --- Table 2: the host's blocks -------------------------------------------------------------
    std::cout << "\n#### Table 2: the output against the same events in host blocks of 4096 (pad patch, every "
                 "parameter moving at random among random notes, then 0.75 s with no event and a last note), 48 kHz, "
                 "1.5 s: the largest sample difference\n\n";
    std::cout << "| Candidate | Order | Host block 1 | 37 | 512 |\n|---|---|---|---|---|\n";
    Setup busy;
    busy.patch = pad;
    busy.length = 72000;
    const auto busyEvents = busyScript(7, busy.length, 36000);
    for (const auto split : {Split::everyEvent, Split::perStage, Split::grid32, Split::blockStart})
    {
        for (const auto order : {SameSample::parametersFirst, SameSample::notesFirst, SameSample::listOrder})
        {
            if (split == Split::blockStart && order != SameSample::parametersFirst)
            {
                continue;
            }
            busy.hostBlock = 4096;
            const auto reference = renderCandidate(with(split, order), busy, busyEvents);
            std::cout << "| " << splitName(split) << " | " << orderName(order) << " |";
            for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{512}})
            {
                busy.hostBlock = block;
                const auto r = renderCandidate(with(split, order), busy, busyEvents);
                std::cout << " " << sci(maxAbsDifference(r.out, reference.out)) << " |";
            }
            std::cout << "\n";
        }
    }

    // --- Table 3: what sample accuracy is worth ---------------------------------------------------
    std::cout << "\n#### Table 3: the changes late against their samples, and the output against everyEvent's (the "
                 "busy script of table 2, its 0.75 s of events), 48 kHz\n\n";
    std::cout << "| Candidate | Host block | Mean lateness (samples) | Largest | Output difference (dB re the output) "
                 "|\n|---|---|---|---|---|\n";
    busy.hostBlock = 512;
    const auto exact = renderCandidate(defaults, busy, busyEvents);
    const auto lateness = [&](Split split, std::size_t block)
    {
        double total = 0.0;
        std::size_t worst = 0;
        std::size_t count = 0;
        for (const auto& e : busyEvents)
        {
            if (e.kind != EventKind::parameter)
            {
                continue;
            }
            std::size_t moved = e.offset;
            if (split == Split::grid32)
            {
                moved = ((e.offset + 31) / 32) * 32;
            }
            else if (split == Split::blockStart)
            {
                moved = (e.offset / block) * block;
            }
            const auto late = moved > e.offset ? moved - e.offset : e.offset - moved;
            total += static_cast<double>(late);
            worst = std::max(worst, late);
            ++count;
        }
        return std::pair{total / static_cast<double>(std::max<std::size_t>(count, 1)), worst};
    };
    for (const auto& [split, block] : std::array{
             std::pair{Split::grid32, std::size_t{512}},
             std::pair{Split::blockStart, std::size_t{64}},
             std::pair{Split::blockStart, std::size_t{256}},
             std::pair{Split::blockStart, std::size_t{512}},
             std::pair{Split::blockStart, std::size_t{4096}},
         })
    {
        busy.hostBlock = block;
        const auto r = renderCandidate(with(split), busy, busyEvents);
        const auto [mean, worst] = lateness(split, block);
        std::cout << "| " << splitName(split) << " | " << block << " | " << fixed(mean, 1) << " "
                  << (split == Split::blockStart ? "early" : "late") << " | " << worst << " | "
                  << db(differenceDb(r.out, exact.out, 0, 36000)) << " |\n";
    }

    // --- Table 4: a parameter at a note-on's sample -------------------------------------------------
    std::cout << "\n#### Table 4: a parameter changed at a note-on's sample: notesFirst against parametersFirst (pad "
                 "patch, one note from silence at 1000; the difference over the note's first 10 and 100 ms, dB re "
                 "parametersFirst's)\n\n";
    std::cout << "| Parameter | Change | First 10 ms | First 100 ms |\n|---|---|---|---|\n";
    struct Change
    {
        const char* name;
        const char* what;
        Param p;
        float value;
        std::uint8_t index;
    };
    const auto change = [](const char* name, const char* what, Param p, float value)
    {
        return Change{.name = name, .what = what, .p = p, .value = value, .index = 0};
    };
    for (const auto& c : {
             change("Amp attack A", "0.05 → 0.2 s", Param::ampAttack, 0.2f),
             change("Amp sustain A", "0.7 → 0.2", Param::ampSustain, 0.2f),
             change("Osc A1 waveform", "saw → triangle", Param::slotWaveform, 4.0f),
             change("Osc A1 volume", "1 → 0.3", Param::slotVolume, 0.3f),
             change("Osc A1 pan", "0 → -1", Param::slotPan, -1.0f),
             change("Osc A1 voices", "4 → 8", Param::slotVoices, 8.0f),
             change("Osc A1 detune", "0.3 → 0.9", Param::slotDetune, 0.9f),
             change("Osc A1 octave", "0 → +1", Param::slotOctave, 1.0f),
             change("Osc A1 phase", "0 → 180°", Param::slotPhase, 180.0f),
             change("Filter A response", "LP24 → HP12", Param::filterResponse, 5.0f),
             change("Filter A drive", "1 → 4", Param::filterDrive, 4.0f),
             change("Cutoff A", "2 → 8", Param::cutoff, 8.0f),
             change("Mix A", "10 → 3", Param::mix, 3.0f),
             change("Master tune", "440 → 466.16 Hz", Param::masterTune, 466.16f),
         })
    {
        Setup s;
        s.patch = pad;
        s.length = 12000;
        s.hostBlock = 512;
        const std::vector<EngineEvent> events{
            param(1000, c.p, c.value, c.index),
            noteOn(1000, 60),
            noteOff(9000, 60),
        };
        const auto first = renderCandidate(defaults, s, events);
        const auto notes = renderCandidate(with(Split::everyEvent, SameSample::notesFirst), s, events);
        std::cout << "| " << c.name << " | " << c.what << " | " << db(differenceDb(notes.out, first.out, 1000, 1480))
                  << " | " << db(differenceDb(notes.out, first.out, 1000, 5800)) << " |\n";
    }

    // --- Table 5: the note buffer -------------------------------------------------------------------
    std::cout << "\n#### Table 5: a block of 4096 with 3003 note events (an on and an off every 2 samples, 3 at one "
                 "sample), against a buffer of 8192\n\n";
    std::cout << "| Room per allocator call | Rule | Dropped | Output |\n|---|---|---|---|\n";
    std::vector<EngineEvent> dense;
    for (std::size_t i = 0; i < 1500; ++i)
    {
        const int key = 36 + static_cast<int>(i % 48);
        dense.push_back(noteOn(i * 2, key));
        dense.push_back(noteOff((i * 2) + 1, key));
    }
    dense.push_back(noteOn(3000, 40));
    dense.push_back(noteOn(3000, 41));
    dense.push_back(noteOn(3000, 42));
    dense = sorted(std::move(dense));
    Setup d;
    d.length = 8192;
    d.hostBlock = 4096;
    Settings roomy;
    roomy.noteCapacity = 8192;
    const auto reference = renderCandidate(roomy, d, dense);
    for (const std::size_t room : {std::size_t{2}, std::size_t{64}, std::size_t{256}, std::size_t{2048}})
    {
        for (const auto rule : {NoteRoom::splitWhenFull, NoteRoom::dropWhenFull})
        {
            Settings s;
            s.noteCapacity = room;
            s.room = rule;
            const auto r = renderCandidate(s, d, dense);
            std::cout << "| " << room << " | " << (rule == NoteRoom::splitWhenFull ? "splitWhenFull" : "dropWhenFull")
                      << " | " << r.dropped << " | "
                      << (sameBits(r.out, reference.out) ? "to the bit" : db(differenceDb(r.out, reference.out)))
                      << " |\n";
        }
    }
}
