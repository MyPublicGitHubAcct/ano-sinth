// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The golden-render report (M1.8 task 6, stage 1; docs/dsp/golden-renders.md):
// what each case costs to render and to keep, and which small, deliberate
// changes each comparison catches. Run it with
//   build/relwithdebinfo/tests/render/anoesis_render_tests "[golden-report]"
// The cross-compiler measurements are the tool's (anoesis_render compare),
// run on builds with other flags; the doc gives the commands.

#include "fingerprint.hpp"
#include "render.hpp"
#include "render_case.hpp"
#include "sha256.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <functional>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::render;

namespace
{

void casesTable()
{
    std::cout << "\n### Table 1: the cases\n\n"
                 "| Case | Seconds | Rate | Factor | Render, s | Float WAV, KiB | Fingerprint, KiB (3 / 2 decimals) |\n"
                 "|---|---:|---:|---:|---:|---:|---:|\n";
    double totalSeconds = 0.0;
    double totalRender = 0.0;
    double totalWav = 0.0;
    double totalPrint3 = 0.0;
    double totalPrint2 = 0.0;
    for (const auto& c : referenceCases())
    {
        const auto start = std::chrono::steady_clock::now();
        const auto r = renderCase(c);
        const std::chrono::duration<double> took = std::chrono::steady_clock::now() - start;
        const double wav = (58.0 + (8.0 * static_cast<double>(r.audio.numSamples()))) / 1024.0;
        const auto print = fingerprintOf(r.audio, r.sampleRate);
        const double print3 = static_cast<double>(toText(print, 3).size()) / 1024.0;
        const double print2 = static_cast<double>(toText(print, 2).size()) / 1024.0;
        totalSeconds += c.seconds;
        totalRender += took.count();
        totalWav += wav;
        totalPrint3 += print3;
        totalPrint2 += print2;
        std::cout << std::fixed << "| " << c.name << " | " << std::setprecision(1) << c.seconds << " | "
                  << std::setprecision(0) << r.sampleRate << " | " << c.oversampling << " | " << std::setprecision(2)
                  << took.count() << " | " << std::setprecision(0) << wav << " | " << std::setprecision(1) << print3
                  << " / " << print2 << " |\n";
    }
    std::cout << std::fixed << "| **all** | " << std::setprecision(1) << totalSeconds << " | | | "
              << std::setprecision(2) << totalRender << " | " << std::setprecision(0) << totalWav << " | "
              << std::setprecision(1) << totalPrint3 << " / " << totalPrint2 << " |\n";
}

/// A knob's value as the case sets it (the last setting wins).
float valueIn(const RenderCase& c, lib::Param p, float fallback)
{
    float v = fallback;
    for (const auto& s : c.patch)
    {
        if (s.param == p && s.index == 0)
        {
            v = s.value;
        }
    }
    return v;
}

/// The same knob set again, `by` from the case's own value (or `times` it).
void moved(RenderCase& c, lib::Param p, float fallback, float by, float times = 1.0f)
{
    c.patch.push_back({.param = p, .index = 0, .value = (valueIn(c, p, fallback) * times) + by});
}

struct Change
{
    std::string what;
    std::function<void(RenderCase&)> apply;
};

void detectionTable()
{
    const auto later = [](RenderCase& c)
    {
        for (auto& e : c.script)
        {
            if (e.event.kind == lib::EventKind::midi && e.event.midi.kind == lib::MidiKind::noteOn)
            {
                e.seconds += 1.0 / c.sampleRate;
                break;
            }
        }
    };
    const auto louder = [](float times)
    {
        return [times](RenderCase& c)
        {
            moved(c, lib::Param::mainVolume, 1.0f, 0.0f, times);
        };
    };
    const std::vector<Change> changes{
        {.what = "Main Volume +0.01 dB", .apply = louder(1.0011520f)},
        {.what = "Main Volume +0.1 dB", .apply = louder(1.0115795f)},
        {.what = "Cutoff A +0.01 (of 10)", .apply = [](RenderCase& c) { moved(c, lib::Param::cutoff, 5.0f, 0.01f); }},
        {.what = "A1 detune +0.01", .apply = [](RenderCase& c) { moved(c, lib::Param::slotDetune, 0.0f, 0.01f); }},
        {.what = "the first note 1 sample later", .apply = later},
    };
    std::cout << "\n### Table 2: what each comparison sees of a small change\n\n"
                 "| Case | Change | Hash | Difference dB | Worst 10 ms dB | Fingerprint dB |\n"
                 "|---|---|---|---:|---:|---:|\n";
    const auto cases = referenceCases();
    for (const auto* name : {"init", "unison", "fx-reverb", "hoover", "arpeggiator"})
    {
        const auto* base = findCase(cases, name);
        const auto reference = renderCase(*base);
        const auto referenceHash = hashOf(reference.audio);
        for (const auto& change : changes)
        {
            auto changed = *base;
            change.apply(changed);
            const auto r = renderCase(changed);
            const auto d = compare(r.audio, reference.audio, reference.sampleRate);
            std::cout << std::fixed << "| " << name << " | " << change.what << " | "
                      << (hashOf(r.audio) == referenceHash ? "same" : "differs") << " | " << std::setprecision(1)
                      << d.differenceDb << " | " << d.worstWindowDb << " | " << std::setprecision(4) << d.fingerprintDb
                      << " |\n";
        }
    }
}

} // namespace

TEST_CASE("Golden-render report: the cases, their cost and what a comparison catches", "[.][golden-report]")
{
    casesTable();
    detectionTable();
    SUCCEED();
}
