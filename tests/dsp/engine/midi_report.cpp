// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// MIDI in, stage 1 (M1.8 task 2): the measurements behind
// docs/dsp/engine-midi.md, printed as its Markdown tables. Hidden; run in
// relwithdebinfo:
//
//   build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[engine-midi-report]"
//
// CPU is in benchmarks/midi_benchmark.cpp.

#include "midi_support.hpp"

#include "../sequencing/arp_voice_candidates.hpp"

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
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::midi;

namespace
{

const Settings defaults;

std::string fixed(double x, int places)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(places) << x;
    return s.str();
}

std::string db(double x)
{
    return x <= -998.0 ? std::string{"to the bit"} : fixed(x, 1);
}

Setup setupFor(std::size_t length, const Patch& patch = engine::initPatch)
{
    Setup s;
    s.patch = patch;
    s.length = length;
    return s;
}

Arp arpOn()
{
    Arp a;
    a.steps.enabled = true;
    return a;
}

/// The largest step between neighbouring samples in [from, to), dBFS.
double largestStepDb(const Buffer& b, std::size_t from, std::size_t to)
{
    float worst = 0.0f;
    for (std::size_t c = 0; c < 2; ++c)
    {
        for (std::size_t i = std::max<std::size_t>(from, 1); i < std::min(to, b.numSamples()); ++i)
        {
            worst = std::max(worst, std::abs(b.channel(c)[i] - b.channel(c)[i - 1]));
        }
    }
    return 20.0 * std::log10(std::max(static_cast<double>(worst), 1e-12));
}

// --- Table 2's candidates ---

struct Named
{
    const char* name;
    Settings settings;
};

std::vector<Named> candidates()
{
    std::vector<Named> c;
    c.push_back({.name = "stream (default)", .settings = defaults});
    {
        Settings s;
        s.pieces = Pieces::splitVoices;
        c.push_back({.name = "splitVoices", .settings = s});
    }
    {
        Settings s;
        s.pieces = Pieces::wholeBlock;
        c.push_back({.name = "wholeBlock", .settings = s});
    }
    {
        Settings s;
        s.direct = DirectAt::last;
        c.push_back({.name = "direct last", .settings = s});
    }
    {
        Settings s;
        s.switchAt = SwitchAt::listed;
        c.push_back({.name = "switch listed", .settings = s});
    }
    {
        Settings s;
        s.channels = Channels::omni;
        c.push_back({.name = "omni", .settings = s});
    }
    {
        Settings s;
        s.channels = Channels::omniCounted;
        c.push_back({.name = "omniCounted", .settings = s});
    }
    {
        Settings s;
        s.stepVelocitySplits = true;
        c.push_back({.name = "Step Velocity split", .settings = s});
    }
    {
        Settings s;
        s.tempo = Tempo::blockStart;
        c.push_back({.name = "tempo at block start", .settings = s});
    }
    return c;
}

// --- Table 5: two channels ---

const char* piecesName(Pieces p)
{
    switch (p)
    {
    case Pieces::stream:
        return "stream";
    case Pieces::splitVoices:
        return "splitVoices";
    case Pieces::wholeBlock:
        return "wholeBlock";
    }
    return "";
}

const char* channelsName(Channels c)
{
    switch (c)
    {
    case Channels::perChannel:
        return "perChannel";
    case Channels::omni:
        return "omni";
    case Channels::single:
        return "single (1)";
    case Channels::omniCounted:
        return "omniCounted";
    }
    return "";
}

struct Note
{
    std::uint8_t channel;
    int key;
    std::size_t on;
    std::size_t off;
};

/// Two parts on channels 1 and 2 playing random notes over one octave, so
/// they share keys.
std::vector<Note> twoParts(std::uint64_t seed, std::size_t length)
{
    dsp::Random random(seed);
    std::vector<Note> notes;
    for (std::uint8_t ch = 0; ch < 2; ++ch)
    {
        std::size_t t = 0;
        while (t + 9600 < length)
        {
            const auto r = random.nextUint32();
            // Legato-ish: each note ends before the part's next starts.
            const auto gap = 2400 + ((r >> 20U) % 9600);
            const auto duration = (gap * (50 + ((r >> 8U) % 46))) / 100;
            notes.push_back({.channel = ch, .key = 60 + static_cast<int>(r % 12), .on = t, .off = t + duration});
            t += gap;
        }
    }
    return notes;
}

struct ChannelResult
{
    std::size_t played = 0;
    std::size_t cut = 0;
    std::size_t extended = 0;
    std::size_t ignored = 0;
    double cutMs = 0.0;
    double extendedMs = 0.0;
};

/// Each note's end in the allocator: the first note-off for its note after
/// its own note-on (with keys merged, its key; per channel, its channel's).
ChannelResult channelAnalysis(const Settings& c, const std::vector<Note>& notes, std::size_t length)
{
    std::vector<In> script;
    for (const auto& n : notes)
    {
        script.push_back(key(n.on, n.key, 100, n.channel));
        script.push_back(release(n.off, n.key, n.channel));
    }
    script = sorted(std::move(script));
    auto s = setupFor(length);
    s.hostBlock = 512;
    const auto r = renderMidi(c, s, arpOff(), script);
    ChannelResult out;
    for (const auto& n : notes)
    {
        bool started = false;
        std::uint64_t end = length;
        for (const auto& e : r.sent)
        {
            const bool otherChannel =
                c.channels == Channels::perChannel && std::cmp_not_equal(e.event.channel, n.channel);
            if (e.event.value != n.key || otherChannel)
            {
                continue;
            }
            if (!started && e.at == n.on && e.event.kind == dsp::VoiceEventKind::noteOn)
            {
                started = true;
                continue;
            }
            if (started && e.event.kind == dsp::VoiceEventKind::noteOff)
            {
                end = e.at;
                break;
            }
        }
        if (!started)
        {
            ++out.ignored;
            continue;
        }
        ++out.played;
        if (end < n.off)
        {
            ++out.cut;
            out.cutMs += static_cast<double>(n.off - end) / 48.0;
        }
        else if (end > n.off)
        {
            ++out.extended;
            out.extendedMs += static_cast<double>(end - n.off) / 48.0;
        }
    }
    return out;
}

} // namespace

TEST_CASE("MIDI report", "[.][engine-midi-report]")
{
    // --- Table 1 ---
    std::cout << "\n**Table 1: the wiring: the prototype against what it must reproduce**\n\n";
    std::cout << "| Reference | Script | Host block 1 | 37 | 4096 |\n|---|---|---|---|---|\n";
    {
        const std::vector<In> script{
            key(0, 48, 90),    key(0, 55, 64),    bend(700, 12000),  key(1201, 60, 110), cc(2000, 64, 127),
            release(2500, 48), key(3001, 64, 0),  key(3500, 67, 20), bend(4100, 8192),   cc(6000, 64, 0),
            release(9000, 55), release(9100, 60), release(9400, 67), key(15000, 50),     release(18000, 50),
        };
        std::vector<lib::EngineEvent> notes{
            noteEvent(0, dsp::VoiceEventKind::noteOn, 48, 90),
            noteEvent(0, dsp::VoiceEventKind::noteOn, 55, 64),
            noteEvent(700, dsp::VoiceEventKind::pitchBend, 12000),
            noteEvent(1201, dsp::VoiceEventKind::noteOn, 60, 110),
            noteEvent(2000, dsp::VoiceEventKind::pedal, 127),
            noteEvent(2500, dsp::VoiceEventKind::noteOff, 48),
            noteEvent(3500, dsp::VoiceEventKind::noteOn, 67, 20),
            noteEvent(4100, dsp::VoiceEventKind::pitchBend, 8192),
            noteEvent(6000, dsp::VoiceEventKind::pedal, 0),
            noteEvent(9000, dsp::VoiceEventKind::noteOff, 55),
            noteEvent(9100, dsp::VoiceEventKind::noteOff, 60),
            noteEvent(9400, dsp::VoiceEventKind::noteOff, 67),
            noteEvent(15000, dsp::VoiceEventKind::noteOn, 50, 100),
            noteEvent(18000, dsp::VoiceEventKind::noteOff, 50),
        };
        for (const auto* patch : {&engine::initPatch, &engine::pad})
        {
            auto s = setupFor(24000, *patch);
            s.hostBlock = 4096;
            const auto reference = renderSynthNotes(s, notes);
            std::cout << "| task 1's Synth, given the notes | keys, pedal, bend, arpeggiator off ("
                      << (patch == &engine::pad ? "pad" : "init") << ")";
            for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
            {
                s.hostBlock = block;
                std::cout << " | "
                          << db(engine::differenceDb(renderMidi(defaults, s, arpOff(), script).out, reference));
            }
            std::cout << " |\n";
        }
        using arp_voice::lift;
        using arp_voice::pedalAt;
        using arp_voice::press;
        using arp_voice::switchAt;
        struct Case
        {
            const char* name;
            arp_voice::Spec spec;
            std::vector<arp_voice::ScriptIn> script;
        };
        std::vector<Case> cases;
        {
            arp_voice::Spec spec;
            spec.length = 36000;
            spec.steps.enabled = true;
            cases.push_back({
                .name = "Up, keys under the pedal",
                .spec = spec,
                .script =
                    {
                        press(0, 60),
                        press(10, 64),
                        press(3000, 67),
                        lift(9000, 64),
                        pedalAt(12000, true),
                        lift(14000, 60),
                        lift(15000, 67),
                        pedalAt(24000, false),
                    },
            });
        }
        {
            arp_voice::Spec spec;
            spec.length = 36000;
            spec.steps.enabled = false;
            spec.pattern.mode = seq::ArpMode::chord;
            spec.clock.gate = 1.0;
            cases.push_back({
                .name = "Chord, Gate 100%, switched on and off",
                .spec = spec,
                .script =
                    {
                        press(0, 48),
                        press(0, 55),
                        switchAt(4096, true),
                        press(5000, 60),
                        switchAt(12000, false),
                        press(13000, 62),
                        lift(20000, 48),
                        lift(20000, 55),
                        lift(20000, 60),
                        lift(20000, 62),
                    },
            });
        }
        {
            arp_voice::Spec spec;
            spec.length = 30000;
            spec.steps.enabled = true;
            spec.pattern.mode = seq::ArpMode::random;
            spec.steps.velocity = seq::VelocityMode::stepKey;
            spec.steps.steps[2].velocity = 0;
            spec.steps.steps[5].hold = true;
            spec.monoLegato = true;
            spec.portamentoSeconds = 0.02f;
            cases.push_back({
                .name = "Random, Step+Key, a rest and a tie, Mono Legato",
                .spec = spec,
                .script =
                    {
                        press(100, 50),
                        press(200, 57),
                        press(300, 62),
                        lift(20000, 50),
                        lift(20000, 57),
                        lift(20000, 62),
                    },
            });
        }
        for (const auto& c : cases)
        {
            std::cout << "| M1.6's router and allocator (`render<seq::ArpRouter>`) | " << c.name;
            for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
            {
                auto spec = c.spec;
                spec.hostBlock = block;
                const auto harness = arp_voice::render<seq::ArpRouter>(spec, c.script);
                auto s = setupFor(spec.length);
                s.hostBlock = block;
                Arp arp;
                arp.pattern = spec.pattern;
                arp.steps = spec.steps;
                arp.clock = spec.clock;
                std::vector<In> in;
                for (const auto& x : c.script)
                {
                    const auto at = static_cast<std::size_t>(x.at);
                    if (x.kind == seq::RouterInput::key)
                    {
                        in.push_back(x.on ? key(at, x.key, x.velocity) : release(at, x.key));
                    }
                    else if (x.kind == seq::RouterInput::pedal)
                    {
                        in.push_back(cc(at, 64, x.on ? 127 : 0));
                    }
                    else
                    {
                        in.push_back(control(at, Ctl::arpSwitch, x.on ? 1.0f : 0.0f));
                    }
                }
                Settings listed;
                listed.switchAt = SwitchAt::listed;
                const auto r = renderMidi(
                    listed, s, arp, sorted(std::move(in)),
                    [&](MidiEngine& e)
                    {
                        e.voices().forEachVoice([&](MidiEngine::Voice& v) { arp_step::padPatch(v, spec.pad); });
                        e.voices().setMonoLegato(spec.monoLegato);
                        e.voices().setPortamento(spec.portamentoSeconds);
                    },
                    spec.seed, spec.seed);
                std::cout << " | " << db(engine::differenceDb(r.out, harness.out));
            }
            std::cout << " |\n";
        }
    }

    // --- Table 2 ---
    std::cout
        << "\n**Table 2: the output against the same inputs in host blocks of 4096 (pad patch, the busy "
           "script: every input at random for 1.4 s, then 0.5 s with none, then a last key), 48 kHz, 2 s: the largest "
           "sample difference, and the events the allocator got**\n\n";
    std::cout << "| Candidate | Host block 1 | 37 | 512 | Events the same at every block | Dropped |\n"
                 "|---|---|---|---|---|---|\n";
    {
        auto s = setupFor(96000, engine::pad);
        const auto script = busyScript(5, s.length, 24000);
        for (const auto& c : candidates())
        {
            s.hostBlock = 4096;
            const auto reference = renderMidi(c.settings, s, arpOff(), script);
            std::cout << "| " << c.name;
            bool sameEvents = true;
            std::size_t dropped = reference.dropped;
            for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{512}})
            {
                s.hostBlock = block;
                const auto r = renderMidi(c.settings, s, arpOff(), script);
                sameEvents = sameEvents && sameSent(r.sent, reference.sent);
                dropped += r.dropped;
                std::cout << " | " << fixed(engine::maxAbsDifference(r.out, reference.out), 3);
            }
            std::cout << " | " << (sameEvents ? "yes" : "no") << " | " << dropped << " |\n";
        }
        s.hostBlock = 4096;
        const auto reference = renderMidi(defaults, s, arpOff(), script);
        std::size_t ons = 0;
        for (const auto& e : reference.sent)
        {
            ons += e.event.kind == dsp::VoiceEventKind::noteOn ? 1U : 0U;
        }
        std::cout << "\n(The script: " << script.size() << " inputs; the allocator got " << reference.sent.size()
                  << " events, " << ons << " note-ons; Step Velocity " << reference.levels.size() << " values.)\n";
    }

    // --- Table 3 ---
    std::cout << "\n**Table 3: two events at one sample, in each order (pad patch, a host block of 37): the "
                 "difference over the next 10 and 100 ms, dB re the decided order's**\n\n";
    std::cout << "| Events at sample 1000 | Decided order | The other | First 10 ms | First 100 ms |\n"
                 "|---|---|---|---|---|\n";
    {
        auto s = setupFor(12000, engine::pad);
        s.hostBlock = 37;
        Settings last;
        last.direct = DirectAt::last;
        Settings listed;
        listed.switchAt = SwitchAt::listed;
        struct Row
        {
            const char* events;
            const char* decided;
            const char* other;
            std::vector<In> script;
            const Settings* alternative;
        };
        const std::vector<Row> rows{
            {
                .events = "a 3-note chord, Mono Legato on",
                .decided = "direct first",
                .other = "direct last",
                .script =
                    {
                        key(1000, 48),
                        key(1000, 52),
                        key(1000, 55),
                        control(1000, Ctl::monoLegato, 1.0f),
                        release(9000, 48),
                        release(9000, 52),
                        release(9000, 55),
                    },
                .alternative = &last,
            },
            {
                .events = "a 3-note chord, Polyphony 16 → 1",
                .decided = "direct first",
                .other = "direct last",
                .script =
                    {
                        key(1000, 48),
                        key(1000, 52),
                        key(1000, 55),
                        control(1000, Ctl::polyphony, 1.0f),
                        release(9000, 48),
                        release(9000, 52),
                        release(9000, 55),
                    },
                .alternative = &last,
            },
            {
                .events = "a note during a chord, Polyphony 16 → 2",
                .decided = "direct first",
                .other = "direct last",
                .script =
                    {
                        key(0, 48),
                        key(0, 52),
                        key(1000, 55),
                        control(1000, Ctl::polyphony, 2.0f),
                        release(9000, 48),
                        release(9000, 52),
                        release(9000, 55),
                    },
                .alternative = &last,
            },
            {
                .events = "a note, the bend to +2 semitones (range 2)",
                .decided = "direct first",
                .other = "direct last",
                .script =
                    {
                        key(1000, 60),
                        bend(1000, 16383),
                        release(9000, 60),
                    },
                .alternative = &last,
            },
            {
                .events = "a key, the arpeggiator switched on",
                .decided = "switch first",
                .other = "listed (key first)",
                .script =
                    {
                        key(1000, 60),
                        control(1000, Ctl::arpSwitch, 1.0f),
                        release(9000, 60),
                    },
                .alternative = &listed,
            },
            {
                .events = "a key, the arpeggiator switched off",
                .decided = "switch first",
                .other = "listed (key first)",
                .script =
                    {
                        control(0, Ctl::arpSwitch, 1.0f),
                        key(0, 55),
                        key(1000, 60),
                        control(1000, Ctl::arpSwitch, 0.0f),
                        release(9000, 60),
                        release(9000, 55),
                    },
                .alternative = &listed,
            },
        };
        for (const auto& row : rows)
        {
            const auto a = renderMidi(defaults, s, arpOff(), row.script);
            const auto b = renderMidi(*row.alternative, s, arpOff(), row.script);
            std::cout << "| " << row.events << " | " << row.decided << " | " << row.other << " | "
                      << db(engine::differenceDb(b.out, a.out, 1000, 1480)) << " | "
                      << db(engine::differenceDb(b.out, a.out, 1000, 5800)) << " |\n";
        }
    }

    // --- Table 4 ---
    std::cout << "\n**Table 4: the router's buffer: every key held in Chord at a 22-sample step under Swing 200, "
                 "48 kHz, 2 s, 2048 events of room per router call, Step Velocity splitting the voices' call**\n\n";
    std::cout << "| Pieces | Host block | Events dropped | Synth calls per block |\n|---|---|---|---|\n";
    {
        Arp arp = arpOn();
        arp.pattern.mode = seq::ArpMode::chord;
        arp.clock.source = seq::ArpTimeSource::milliseconds;
        arp.clock.milliseconds = 22.0 / 48.0;
        arp.clock.swing = 200.0;
        std::vector<In> script;
        script.reserve(128);
        for (int k = 0; k < 128; ++k)
        {
            script.push_back(key(0, k));
        }
        for (const auto p : {Pieces::stream, Pieces::splitVoices, Pieces::wholeBlock})
        {
            for (const std::size_t block : {std::size_t{512}, std::size_t{4096}})
            {
                auto s = setupFor(96000);
                s.hostBlock = block;
                Settings c;
                c.pieces = p;
                c.stepVelocitySplits = true;
                const auto r = renderMidi(c, s, arp, script);
                // A call ends at each Step Velocity value and, for
                // splitVoices, each piece.
                const double values = static_cast<double>(r.levels.size()) / (96000.0 / static_cast<double>(block));
                const double pieces = p == Pieces::splitVoices ? static_cast<double>(block) / 64.0 : 1.0;
                std::cout << "| " << piecesName(p) << " | " << block << " | " << r.dropped << " | "
                          << fixed(values + pieces, 1) << " |\n";
            }
        }
    }

    // --- Table 5 ---
    std::cout
        << "\n**Table 5: two parts on MIDI channels 1 and 2 sharing keys (random notes over one octave, "
           "each part never overlapping itself, 60 s): each note's end in the allocator against its own note-off**\n\n";
    std::cout << "| Channels | Notes played | Ignored | Ended early | Mean early (ms) | Held late | Mean late (ms) |\n"
                 "|---|---|---|---|---|---|---|\n";
    {
        const std::size_t length = std::size_t{48000} * 60;
        const auto notes = twoParts(21, length);
        for (const auto ch : {Channels::perChannel, Channels::omni, Channels::single, Channels::omniCounted})
        {
            Settings c;
            c.channels = ch;
            const auto r = channelAnalysis(c, notes, length);
            std::cout << "| " << channelsName(ch) << " | " << r.played << " | " << r.ignored << " | " << r.cut << " | "
                      << fixed(r.cut > 0 ? r.cutMs / static_cast<double>(r.cut) : 0.0, 0) << " | " << r.extended
                      << " | " << fixed(r.extended > 0 ? r.extendedMs / static_cast<double>(r.extended) : 0.0, 0)
                      << " |\n";
        }
    }

    // --- Table 6 ---
    std::cout << "\n**Table 6: a host's stop: a chord held, a note under the pedal, the bend at +2 semitones, the "
                 "arpeggiator on or off; the host sends the messages at 0.2 s; a key (C4) plays at 1.0 s (pad "
                 "patch, 0.3 s release, 48 kHz)**\n\n";
    std::cout << "| Arpeggiator | The host sends | Rule | Level 0.6-0.8 s after the stop (dBFS) | C4 against the "
                 "same history unbent (dB) | Largest step at the stop (dBFS) |\n|---|---|---|---|---|---|\n";
    {
        struct Rule
        {
            const char* name;
            Settings settings;
        };
        Settings honoured;
        honoured.allNotesOff = AllNotesOff::pedalHonoured;
        Settings ignored;
        ignored.allNotesOff = AllNotesOff::ignored;
        ignored.allSoundOff = AllSoundOff::ignored;
        ignored.resetControllers = ResetControllers::ignored;
        Settings cut;
        cut.allSoundOff = AllSoundOff::cut;
        const std::vector<Rule> rules{
            Rule{.name = "the defaults (released, asAllNotesOff, rp15)", .settings = defaults},
            Rule{.name = "CC 123 pedalHonoured", .settings = honoured},
            Rule{.name = "CC 120 cut", .settings = cut},
            Rule{.name = "all ignored", .settings = ignored},
        };
        struct Send
        {
            const char* name;
            std::vector<int> ccs;
        };
        const std::vector<Send> sends{
            Send{.name = "CC 123", .ccs = {123}},
            Send{.name = "CC 120", .ccs = {120}},
            Send{.name = "CC 121, then CC 123", .ccs = {121, 123}},
        };
        auto s = setupFor(60000, engine::pad);
        s.hostBlock = 512;
        const auto peakDb = [](const Buffer& b, std::size_t from, std::size_t to)
        {
            float peak = 0.0f;
            for (std::size_t c = 0; c < 2; ++c)
            {
                for (std::size_t i = from; i < to; ++i)
                {
                    peak = std::max(peak, std::abs(b.channel(c)[i]));
                }
            }
            return peak > 0.0f ? fixed(20.0 * std::log10(static_cast<double>(peak)), 1) : std::string{"silent"};
        };
        for (const bool arped : {false, true})
        {
            for (const auto& send : sends)
            {
                for (const auto& rule : rules)
                {
                    const auto scriptWith = [&](bool bent)
                    {
                        std::vector<In> script{
                            key(0, 48), key(0, 52), cc(100, 64, 127), key(200, 67), release(2000, 67),
                        };
                        if (bent)
                        {
                            script.push_back(bend(300, 16383));
                        }
                        if (arped)
                        {
                            script.insert(script.begin(), control(0, Ctl::arpSwitch, 1.0f));
                        }
                        for (const int n : send.ccs)
                        {
                            script.push_back(cc(9600, n, 0));
                        }
                        script.push_back(key(48000, 60));
                        script.push_back(release(57600, 60));
                        return sorted(script);
                    };
                    const auto r = renderMidi(rule.settings, s, arpOff(), scriptWith(true));
                    const auto unbent = renderMidi(rule.settings, s, arpOff(), scriptWith(false));
                    std::cout << "| " << (arped ? "on" : "off") << " | " << send.name << " | " << rule.name << " | "
                              << peakDb(r.out, 9600 + 28800, 9600 + 38400) << " | "
                              << db(engine::differenceDb(r.out, unbent.out, 48000, 57600)) << " | "
                              << fixed(largestStepDb(r.out, 9599, 9602), 1) << " |\n";
                }
            }
        }
    }

    // --- Table 7 ---
    std::cout << "\n**Table 7: 200 notes whose note-offs are note-ons at velocity 0 (running status), init "
                 "patch**\n\n";
    std::cout << "| Velocity 0 | Notes left open | Voices busy at the end |\n|---|---|---|\n";
    {
        std::vector<In> script;
        dsp::Random random(3);
        for (std::size_t i = 0; i < 200; ++i)
        {
            const int k = 40 + static_cast<int>(random.nextUint32() % 40);
            script.push_back(key(i * 480, k, 100));
            script.push_back(key((i * 480) + 300, k, 0));
        }
        script = sorted(std::move(script));
        auto s = setupFor((200 * 480) + 9600);
        s.hostBlock = 512;
        for (const auto v : {VelocityZero::noteOff, VelocityZero::velocityOne})
        {
            Settings c;
            c.velocityZero = v;
            const auto r = renderMidi(c, s, arpOff(), script);
            std::cout << "| " << (v == VelocityZero::noteOff ? "a note-off" : "velocity 1") << " | "
                      << openNotes(r.sent) << " | " << r.busyAtEnd << " |\n";
        }
    }

    // --- Table 8 ---
    std::cout << "\n**Table 8: a tempo ramp, 120 → 180 BPM over 10 s with a value every 100 samples, an "
                 "arpeggiator at 1/16: each note-on against the ramp's own sample-accurate one**\n\n";
    std::cout << "| Tempo | Host block | Notes | Mean (samples) | Largest | Mean (ms) |\n|---|---|---|---|---|---|\n";
    {
        const std::size_t length = std::size_t{48000} * 10;
        std::vector<In> script{key(0, 60), key(0, 64), key(0, 67)};
        for (std::size_t t = 100; t < length; t += 100)
        {
            script.push_back(tempo(t, 120.0 + (60.0 * static_cast<double>(t) / static_cast<double>(length))));
        }
        auto s = setupFor(length);
        s.hostBlock = 1;
        const auto reference = renderMidi(defaults, s, arpOn(), script);
        const auto onsets = [](const MidiRender& r)
        {
            std::vector<std::uint64_t> o;
            for (const auto& e : r.sent)
            {
                if (e.event.kind == dsp::VoiceEventKind::noteOn)
                {
                    o.push_back(e.at);
                }
            }
            return o;
        };
        const auto ideal = onsets(reference);
        for (const auto t : {Tempo::atSample, Tempo::blockStart})
        {
            for (const std::size_t block : {std::size_t{64}, std::size_t{512}, std::size_t{4096}})
            {
                Settings c;
                c.tempo = t;
                s.hostBlock = block;
                const auto got = onsets(renderMidi(c, s, arpOn(), script));
                const auto count = std::min(got.size(), ideal.size());
                double sum = 0.0;
                double worst = 0.0;
                for (std::size_t i = 0; i < count; ++i)
                {
                    const double d = std::abs(static_cast<double>(got[i]) - static_cast<double>(ideal[i]));
                    sum += d;
                    worst = std::max(worst, d);
                }
                const double mean = count > 0 ? sum / static_cast<double>(count) : 0.0;
                std::cout << "| " << (t == Tempo::atSample ? "at its sample" : "at the next block's start") << " | "
                          << block << " | " << count << " | " << fixed(mean, 1) << " | " << fixed(worst, 0) << " | "
                          << fixed(mean / 48.0, 2) << " |\n";
            }
        }
    }
    CHECK(true);
}
