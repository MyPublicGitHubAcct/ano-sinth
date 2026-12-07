// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The AmpEnv A/B link's measurements (M1.9 task 7, stage 1;
// docs/interop/amp-envelope-link.md): the tables in the write-up. Hidden: run
// with
//   brutalis_plugin_tests "[link-report]"
// (timings in relwithdebinfo).

#include "link_candidates.hpp"

#include "parameter_table.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ln = anoesis::test::link;

namespace
{

using Clock = std::chrono::steady_clock;
using Lane = std::vector<std::pair<std::int64_t, float>>;

constexpr int block = 64;
/// The plugin's 30 Hz timer at 48 kHz, in blocks of 64.
constexpr std::size_t tick30 = 25;
/// Two seconds.
constexpr std::size_t blocks = 1500;
const ln::Settings decided;
const std::function<void(std::size_t)> noActions;

std::string fixed(double x, int places)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(places) << x;
    return s.str();
}

std::size_t row(std::string_view id)
{
    return brutalis::rowIndex(id).value_or(0);
}

const std::size_t aSus = row("amp_env.a.sustain");
const std::size_t bSus = row("amp_env.b.sustain");
const std::size_t aDec = row("amp_env.a.decay");
const std::size_t bDec = row("amp_env.b.decay");

bool identical(const std::vector<float>& a, const std::vector<float>& b)
{
    return a.size() == b.size() &&
           std::ranges::equal(a, b, [](float x, float y)
                              { return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y); });
}

/// The difference's RMS re the reference's, in dB; "identical" for none.
std::string difference(const std::vector<float>& out, const std::vector<float>& ref)
{
    if (identical(out, ref))
    {
        return "identical";
    }
    double d = 0.0;
    double r = 0.0;
    for (std::size_t i = 0; i < std::min(out.size(), ref.size()); ++i)
    {
        d += (static_cast<double>(out[i]) - ref[i]) * (static_cast<double>(out[i]) - ref[i]);
        r += static_cast<double>(ref[i]) * ref[i];
    }
    return fixed(10.0 * std::log10(d / r), 1) + " dB";
}

juce::MidiBuffer chord()
{
    juce::MidiBuffer m;
    for (const int key : {48, 55, 60, 64})
    {
        m.addEvent(juce::MidiMessage::noteOn(1, key, std::uint8_t{100}), 0);
    }
    return m;
}

void soundBothParts(ln::Front& f)
{
    f.hostSet(row("osc.b1.voices"), f.plugin().parameter(row("osc.a1.voices")).getValue());
}

/// A host's sustain lane: steps through two seconds, off the blocks' starts.
Lane sustainLane()
{
    return {{0, 0.8f}, {19230, 0.3f}, {38411, 0.6f}, {57650, 0.1f}, {76833, 0.9f}};
}

struct Candidate
{
    std::string_view name;
    ln::Settings settings;
};

const std::vector<Candidate>& candidates()
{
    static const std::vector<Candidate> c{
        {.name = "lanes mirrored, told; drag in both gestures (decided)", .settings = {}},
        {.name = "lanes mirrored, told; drag in the dragged gesture", .settings = {.gesture = ln::Gesture::editedOnly}},
        {.name = "lanes mirrored, not told; drag in both", .settings = {.host = ln::HostPath::mirrorSilent}},
        {.name = "lanes not mirrored; drag in both", .settings = {.host = ln::HostPath::notMirrored}},
    };
    return c;
}

enum class Path : std::uint8_t
{
    drag,
    lane,
    cc,
    switchOn,
};

std::string_view pathName(Path p)
{
    switch (p)
    {
    case Path::drag:
        return "a drag of A's Decay (0.5 s, 60 Hz)";
    case Path::lane:
        return "the host's lane on A's Sustain (5 steps)";
    case Path::cc:
        return "CC 78, A's Sustain (every 10 ms, 1 s)";
    case Path::switchOn:
        return "the link turned on (two knobs differ)";
    }
    return "";
}

/// One pass of a path through a host, the link on from the start (but for
/// switchOn); the left channel.
std::vector<float> run(ln::Front& f, ln::Host& h, Path p)
{
    soundBothParts(f);
    if (p == Path::lane)
    {
        h.draw(aSus, sustainLane());
    }
    if (p == Path::cc)
    {
        h.midiEach(
            [](std::size_t b, juce::MidiBuffer& m)
            {
                // Every 10 ms from 0.2 s to 1.2 s, a slow triangle.
                const auto start = static_cast<std::int64_t>(b) * block;
                for (std::int64_t t = start; t < start + block; ++t)
                {
                    if (t >= 9600 && t < 57600 && t % 480 == 0)
                    {
                        const auto step = (t - 9600) / 480;
                        const auto v = static_cast<int>(step < 50 ? step * 2 : 200 - (step * 2));
                        m.addEvent(juce::MidiMessage::controllerEvent(1, 78, std::clamp(v, 0, 127)),
                                   static_cast<int>(t - start));
                    }
                }
            });
    }
    if (p == Path::switchOn)
    {
        f.hostSet(row("amp_env.b.attack"), 0.4f);
        f.hostSet(row("amp_env.b.release"), 0.7f);
    }
    else
    {
        f.setLink(true);
    }
    h.tickEvery(tick30);
    return h.play(
        blocks, block,
        [&](std::size_t b)
        {
            if (p == Path::drag && b >= 300 && b < 675 && (b - 300) % 12 == 0)
            {
                if (b == 300)
                {
                    f.beginDrag(aDec);
                }
                f.drag(aDec, 0.1f + (0.5f * static_cast<float>(b - 300) / 375.0f));
            }
            if (p == Path::drag && b == 675)
            {
                f.endDrag(aDec);
            }
            if (p == Path::switchOn && b == 750)
            {
                f.setLink(true);
            }
        },
        chord());
}

/// The partner of the path's row: the row the host may learn of.
std::size_t partnerOf(Path p)
{
    switch (p)
    {
    case Path::drag:
        return bDec;
    case Path::switchOn:
        return row("amp_env.a.attack");
    case Path::lane:
    case Path::cc:
        break;
    }
    return bSus;
}
std::size_t ownRow(Path p)
{
    return p == Path::drag ? aDec : aSus;
}

/// How late a recorded lane's points come after the source's, in ms
/// (the largest).
double lateness(const Lane& recorded, const Lane& source)
{
    double worst = 0.0;
    for (const auto& [t, v] : recorded)
    {
        // The source's latest step at or before t with the same value.
        std::int64_t best = -1;
        for (const auto& [s, w] : source)
        {
            if (s <= t && std::bit_cast<std::uint32_t>(w) == std::bit_cast<std::uint32_t>(v))
            {
                best = s;
            }
        }
        if (best >= 0)
        {
            worst = std::max(worst, static_cast<double>(t - best) * 1000.0 / ln::rate);
        }
    }
    return worst;
}

// ---------------------------------------------------------------------------

void tableTold()
{
    std::cout << "\n### Table 1: what the host is told of the other part's knob (48 kHz, block 64, the plugin's "
                 "30 Hz timer; 2 s)\n\n";
    std::cout << "Each cell: values the host hears for the partner (outside a gesture); gestures.\n\n";
    std::cout << "| Edit path |";
    for (const auto& c : candidates())
    {
        std::cout << " " << c.name << " |";
    }
    std::cout << "\n|---|";
    for (std::size_t i = 0; i < candidates().size(); ++i)
    {
        std::cout << "---|";
    }
    std::cout << "\n";
    for (const auto p : {Path::drag, Path::lane, Path::cc, Path::switchOn})
    {
        std::cout << "| " << pathName(p) << " |";
        for (const auto& c : candidates())
        {
            ln::Front f{c.settings};
            // A host that records nothing, playing the lane; then the
            // partner's messages counted alone (replacing the host's sink).
            std::size_t changes = 0;
            std::size_t outside = 0;
            std::size_t gestures = 0;
            bool open = false;
            const auto other = partnerOf(p);
            ln::Host h{f, ln::Recorder::read};
            f.attach(
                [&](const ln::HostMessage& m)
                {
                    const bool envelopeRow = p == Path::switchOn && ln::partner(m.row).has_value();
                    if (m.row != other && !envelopeRow)
                    {
                        return;
                    }
                    if (m.kind == ln::HostMessage::Kind::begin)
                    {
                        ++gestures;
                        open = true;
                    }
                    else if (m.kind == ln::HostMessage::Kind::end)
                    {
                        open = false;
                    }
                    else
                    {
                        ++changes;
                        outside += open ? 0 : 1;
                    }
                });
            (void)run(f, h, p);
            std::cout << " " << changes << " (" << outside << "); " << gestures << " |";
        }
        std::cout << "\n";
    }
}

void tableRecorded()
{
    std::cout << "\n### Table 2: what a recording host ends with (one pass; 30 Hz timer)\n\n";
    std::cout << "| Edit path | Host | Candidate | Partner's lane recorded (points) | Its lateness, worst (ms) |\n"
                 "|---|---|---|---|---|\n";
    for (const auto p : {Path::drag, Path::lane, Path::cc})
    {
        for (const auto r : {ln::Recorder::touch, ln::Recorder::latch})
        {
            for (const auto& c : candidates())
            {
                ln::Front f{c.settings};
                ln::Host h{f, r};
                (void)run(f, h, p);
                const auto other = partnerOf(p);
                const auto own = ownRow(p);
                std::string recorded = "no";
                std::string late = "–";
                if (h.lanes().contains(other))
                {
                    const auto& l = h.lanes().at(other);
                    recorded = "yes (" + std::to_string(l.size()) + ")";
                    // Against the source: the host's own lane, or what it
                    // recorded of the edited row.
                    Lane source = p == Path::lane ? sustainLane() : Lane{};
                    if (p != Path::lane && h.lanes().contains(own))
                    {
                        source = h.lanes().at(own);
                    }
                    if (!source.empty())
                    {
                        late = fixed(lateness(l, source), 1);
                    }
                }
                std::cout << "| " << pathName(p) << " | " << (r == ln::Recorder::touch ? "touch" : "latch") << " | "
                          << c.name << " | " << recorded << " | " << late << " |\n";
            }
        }
    }
}

void tableSound()
{
    std::cout << "\n### Table 3: the sound (the left channel over 2 s, a chord on both parts; the difference's "
                 "RMS re the reference's)\n\n";
    // The reference: the link off, both parts' rows given A's lane.
    const auto reference = [](const Lane& a, const Lane& b)
    {
        ln::Front f{decided};
        soundBothParts(f);
        ln::Host h{f, ln::Recorder::read};
        h.draw(aSus, a);
        h.draw(bSus, b);
        h.tickEvery(tick30);
        return h.play(blocks, block, noActions, chord());
    };
    const auto linked = [](ln::Settings s, const Lane& a, const std::optional<Lane>& b, bool on = true)
    {
        ln::Front f{s};
        soundBothParts(f);
        f.setLink(on);
        ln::Host h{f, ln::Recorder::read};
        h.draw(aSus, a);
        if (b.has_value())
        {
            h.draw(bSus, *b);
        }
        h.tickEvery(tick30);
        return h.play(blocks, block, noActions, chord());
    };
    const auto both = reference(sustainLane(), sustainLane());
    std::cout << "| Case | Candidate | Against | Difference |\n|---|---|---|---|\n";
    for (const auto& c : candidates())
    {
        std::cout << "| A's lane alone, linked | " << c.name << " | both lanes, unlinked | "
                  << difference(linked(c.settings, sustainLane(), std::nullopt), both) << " |\n";
    }

    // A latch pass recorded B's lane late; played back.
    Lane late;
    {
        ln::Front f{decided};
        soundBothParts(f);
        f.setLink(true);
        ln::Host h{f, ln::Recorder::latch};
        h.draw(aSus, sustainLane());
        h.tickEvery(tick30);
        (void)h.play(blocks, block, noActions, chord());
        late = h.lanes().at(bSus);
    }
    std::cout << "| A's lane and the latched B lane, linked | lanes mirrored, told | both lanes, unlinked | "
              << difference(linked(decided, sustainLane(), late), both) << " |\n";
    std::cout << "| A's lane and the latched B lane, unlinked later | – | both lanes, unlinked | "
              << difference(linked(decided, sustainLane(), late, false), both) << " |\n";

    // B's lane edited by hand: two lanes that differ.
    auto edited = sustainLane();
    edited[2].second = 0.2f;
    edited[3].first += 9600;
    const auto aOnly = reference(sustainLane(), sustainLane());
    const auto bOnly = reference(edited, edited);
    for (const auto& c : candidates())
    {
        const auto out = linked(c.settings, sustainLane(), edited);
        std::cout << "| A's lane and a different B lane, linked | " << c.name << " | A's lane on both | "
                  << difference(out, aOnly) << " (B's on both: " << difference(out, bOnly) << ") |\n";
    }

    // Mirrored by diff: the partner takes the point's value at the next
    // block's start.
    for (const int n : {64, 512})
    {
        const auto play = [&](ln::Settings s, bool on, bool bothLanes)
        {
            ln::Front f{s, 7, n};
            soundBothParts(f);
            f.setLink(on);
            ln::Host h{f, ln::Recorder::read};
            h.draw(aSus, sustainLane());
            if (bothLanes)
            {
                h.draw(bSus, sustainLane());
            }
            h.tickEvery(std::max<std::size_t>(1, tick30 * block / static_cast<std::size_t>(n)));
            return h.play(blocks * block / static_cast<std::size_t>(n), n, noActions, chord());
        };
        std::cout << "| A's lane alone, block " << n << " | mirrored by diff | both lanes, unlinked | "
                  << difference(play({.detect = ln::Detect::byDiff}, true, false), play(decided, false, true))
                  << " |\n";
    }
}

void tablePasses()
{
    std::cout << "\n### Table 4: pass after pass (A's lane; the host records in latch twice, then plays twice as a "
                 "host that overrides; 30 Hz timer)\n\n";
    std::cout << "| Candidate | Pass | Host | Partner's values told | Recorded | Lanes overridden | B's lane after "
                 "(points) |\n|---|---|---|---|---|---|---|\n";
    for (const auto& c : candidates())
    {
        ln::Front f{c.settings};
        soundBothParts(f);
        f.setLink(true);
        ln::Host h{f, ln::Recorder::latch};
        h.draw(aSus, sustainLane());
        h.tickEvery(tick30);
        for (int pass = 1; pass <= 4; ++pass)
        {
            const auto r = pass <= 2 ? ln::Recorder::latch : ln::Recorder::readOverride;
            h.setRecorder(r);
            (void)h.play(blocks, block, noActions, chord());
            const auto bLane = h.lanes().contains(bSus) ? std::to_string(h.lanes().at(bSus).size()) : "none";
            // A's own changes come from the host and aren't told back: every
            // value told is B's.
            std::cout << "| " << c.name << " | " << pass << " | " << (r == ln::Recorder::latch ? "latch" : "override")
                      << " | " << h.counts().changes << " | " << h.counts().recorded << " | " << h.counts().overrides
                      << " | " << bLane << (h.lanes().contains(bSus) && !h.enabled(bSus) ? ", disabled" : "") << " |\n";
        }
    }
}

void tableCost()
{
    std::cout << "\n### Table 5: cost (relwithdebinfo; a held chord, block 64, A's four knobs automated each "
                 "block; median of 2,000 blocks)\n\n";
    std::cout << "| Link | Audio thread, a block (us) |\n|---|---|\n";
    for (const bool on : {false, true})
    {
        ln::Front f{decided};
        soundBothParts(f);
        f.setLink(on);
        juce::AudioBuffer<float> buffer{2, block};
        std::vector<double> us;
        for (int b = 0; b < 2100; ++b)
        {
            for (const auto r : ln::envelopeRows(0))
            {
                f.hostPoints(r, {{.offset = 10, .value = 0.3f + (0.001f * static_cast<float>(b % 100)), .ramp = 0}});
            }
            juce::MidiBuffer midi = b == 0 ? chord() : juce::MidiBuffer{};
            const auto t0 = Clock::now();
            f.process(buffer, midi);
            const auto t1 = Clock::now();
            if (b >= 100)
            {
                us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
            }
            f.tick();
        }
        std::ranges::sort(us);
        std::cout << "| " << (on ? "on (mirrored)" : "off") << " | " << fixed(us[us.size() / 2], 1) << " |\n";
    }
}

} // namespace

TEST_CASE("The AmpEnv link's measurements", "[.][link-report]")
{
    tableTold();
    tableRecorded();
    tableSound();
    tablePasses();
    tableCost();
    SUCCEED();
}
