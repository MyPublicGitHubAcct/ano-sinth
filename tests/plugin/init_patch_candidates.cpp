// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "init_patch_candidates.hpp"

#include "bank_layout.hpp"
#include "locking.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"
#include "preset_layout.hpp"
#include "render.hpp"
#include "session_layout.hpp"

#include <anoesis/dsp/engine/synth.hpp>
#include <anoesis/dsp/modulation/routing.hpp>

#include <anoesis/test/buffer.hpp>

#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>

namespace anoesis::test::init_patch
{

namespace bt = brutalis;
namespace mod = anoesis::dsp::modulation;

namespace
{

bool sameBits(float a, float b) noexcept
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

std::size_t rowOf(std::string_view id)
{
    return bt::rowIndex(id).value_or(0);
}

/// "osc.*.wave" matches "osc.a1.wave": `*` is one dot-separated part.
bool matches(std::string_view pattern, std::string_view id)
{
    while (!pattern.empty() || !id.empty())
    {
        const auto pd = pattern.find('.');
        const auto idd = id.find('.');
        const auto p = pattern.substr(0, pd);
        const auto i = id.substr(0, idd);
        if (p != "*" && p != i)
        {
            return false;
        }
        const bool pEnd = pd == std::string_view::npos;
        const bool iEnd = idd == std::string_view::npos;
        if (pEnd != iEnd)
        {
            return false;
        }
        if (pEnd)
        {
            return true;
        }
        pattern.remove_prefix(pd + 1);
        id.remove_prefix(idd + 1);
    }
    return true;
}

bool anyMatches(std::string_view patterns, std::string_view id)
{
    while (!patterns.empty())
    {
        const auto space = patterns.find(' ');
        if (matches(patterns.substr(0, space), id))
        {
            return true;
        }
        if (space == std::string_view::npos)
        {
            break;
        }
        patterns.remove_prefix(space + 1);
    }
    return false;
}

constexpr std::array checks{
    DefaultCheck{
        .rows = "osc.*.wave",
        .verdict = "confirmed",
        .sources = "IP4: A1 a saw (Attack Magazine 2015), B1's 'default sawtooth' (ModeAudio 2016)",
    },
    DefaultCheck{
        .rows = "osc.a1.voices",
        .verdict = "confirmed",
        .sources = "IP2: one voice (Learning Sylenth); V9",
    },
    DefaultCheck{
        .rows = "osc.a2.voices osc.b1.voices osc.b2.voices",
        .verdict = "confirmed",
        .sources = "IP2: 'the others are turned off' (Learning Sylenth); V9",
    },
    DefaultCheck{
        .rows = "osc.*.volume",
        .verdict = "a hypothesis",
        .sources = "V9 (A1 at 10, Attack Magazine), O4, O5",
    },
    DefaultCheck{
        .rows = "osc.*.retrig",
        .verdict = "ours",
        .sources = "on at Phase 0 (oscillator-phase.md); no source",
    },
    DefaultCheck{
        .rows = "osc.*.octave osc.*.note osc.*.fine osc.*.pan osc.*.detune osc.*.stereo osc.*.phase osc.*.invert",
        .verdict = "ours",
        .sources = "the neutral value; no source says otherwise",
    },
    DefaultCheck{
        .rows = "filter.*.input",
        .verdict = "confirmed",
        .sources = "IP5: each fed by its own part 'by default' (MusicRadar 2015)",
    },
    DefaultCheck{
        .rows = "filter.*.type filter.*.slope",
        .verdict = "a hypothesis",
        .sources = "V9: Lowpass 24 dB",
    },
    DefaultCheck{
        .rows = "filter.*.cutoff filter_control.cutoff",
        .verdict = "confirmed",
        .sources = "F26: 5 (two users); 'down a little from the default' (ModeAudio 2016)",
    },
    DefaultCheck{
        .rows = "filter.*.resonance filter_control.resonance filter_control.keytrack filter.*.drive",
        .verdict = "a hypothesis",
        .sources = "F26: 0; no source",
    },
    DefaultCheck{
        .rows = "filter_control.warm_drive",
        .verdict = "a placeholder",
        .sources = "V9: on, the engine's fresh state",
    },
    DefaultCheck{
        .rows = "amp_env.*.attack amp_env.*.decay amp_env.*.sustain amp_env.*.release",
        .verdict = "a hypothesis, supported",
        .sources = "IP6: 'the abrupt level changes of the default settings' (ModeAudio 2016); E1, E4",
    },
    DefaultCheck{
        .rows = "mix.*",
        .verdict = "a placeholder",
        .sources = "X1, X2",
    },
    DefaultCheck{
        .rows = "main.volume",
        .verdict = "a placeholder",
        .sources = "X6",
    },
    DefaultCheck{
        .rows = "mod.*.*",
        .verdict = "confirmed",
        .sources = "every amount 0: velocity reaches nothing until routed (V10, E14)",
    },
    DefaultCheck{
        .rows = "mod_env.*.* lfo.*.* tempo.sync",
        .verdict = "ours",
        .sources = "routed nowhere in the init patch, so unheard; E1-E4, L6, S1",
    },
    DefaultCheck{
        .rows = "voice.polyphony",
        .verdict = "changed by the evidence",
        .sources = "IP1: 3 (Learning Sylenth; MusicRadar 2014; Attack Magazine 2015)",
    },
    DefaultCheck{
        .rows = "voice.bend_range",
        .verdict = "a placeholder",
        .sources = "K13",
    },
    DefaultCheck{
        .rows = "voice.*",
        .verdict = "ours",
        .sources = "poly, no glide, Normal; no source",
    },
    DefaultCheck{
        .rows = "arp.* arp.*.*",
        .verdict = "ours",
        .sources = "M1.6 task 5: off, Up, Key, 1/16, 50 %, the steps 0, 127, off (AR20)",
    },
    DefaultCheck{
        .rows = "fx.*.on",
        .verdict = "confirmed",
        .sources = "CN6, IP3: every tutorial turns its effects on from Init (Attack Magazine 2015, twice)",
    },
    DefaultCheck{
        .rows = "fx.chorus.mode",
        .verdict = "changed by the evidence",
        .sources = "IP7: Dual ('disable dual mode, which is its default state', Learning Sylenth; "
                   "'Dual Mode: Off' from Init, Attack Magazine 2015)",
    },
    DefaultCheck{
        .rows = "fx.reverb.size",
        .verdict = "questioned by the evidence",
        .sources = "IP8: 'bring the Size setting down to half way' from Init (Attack Magazine 2015): above 5; no value",
    },
    DefaultCheck{
        .rows = "fx.comp.attack fx.eq.treble fx.eq.treble_freq",
        .verdict = "consistent",
        .sources = "IP9: from Init, the attack 'down ... to 0.10ms', the Treble 'up' to 3/4, its frequency 'down' "
                   "to 1/4 (Attack Magazine 2015)",
    },
    DefaultCheck{
        .rows = "fx.chorus.*",
        .verdict = "ours",
        .sources = "Attack Magazine's setting 'from the init patch' (2015), a pad's; CH2, CH4",
    },
    DefaultCheck{
        .rows = "fx.*.*",
        .verdict = "ours",
        .sources = "the values M1.7's write-ups used; DS2, PH6, RV2, RV6, DL1, DL2",
    },
};

} // namespace

std::vector<InitCandidate> initCandidates()
{
    return {
        InitCandidate{
            .name = "as built",
            .about = "the table's defaults before the decision (V9's hypothesis): Polyphony 16, the chorus in Single",
            .changes =
                {
                    RowValue{.id = "voice.polyphony", .value = 16.0f},
                    RowValue{.id = "fx.chorus.mode", .value = 0.0f},
                },
        },
        InitCandidate{
            .name = "the evidence",
            .about = "as built, with Polyphony 3 (IP1) and the chorus in Dual (IP7)",
            .changes =
                {
                    RowValue{.id = "voice.polyphony", .value = 3.0f},
                    RowValue{.id = "fx.chorus.mode", .value = 1.0f},
                },
        },
    };
}

io::Patch candidatePatch(const InitCandidate& c)
{
    auto p = bt::initPatch();
    const auto& rows = bt::parameterTable().rows;
    for (const auto& change : c.changes)
    {
        const auto r = rowOf(change.id);
        p.rows[r] = bt::normalisedOf(rows[r], change.value);
    }
    return p;
}

std::span<const DefaultCheck> defaultChecks()
{
    return checks;
}

std::size_t checkOf(std::string_view id)
{
    for (std::size_t g = 0; g < checks.size(); ++g)
    {
        if (anyMatches(checks[g].rows, id))
        {
            return g;
        }
    }
    return checks.size();
}

// ---------------------------------------------------------------------------
// Inversion.

namespace
{

const bt::Table& table()
{
    return bt::parameterTable();
}

float outputOf(const bt::Output& o, const io::Patch& p)
{
    const auto& rows = table().rows;
    const auto a = static_cast<std::size_t>(o.a);
    const float av = bt::rowValueOf(rows[a], p.rows[a]);
    float bv = 0.0f;
    if (o.b >= 0)
    {
        const auto b = static_cast<std::size_t>(o.b);
        bv = bt::rowValueOf(rows[b], p.rows[b]);
    }
    return o.law(av, bv);
}

std::optional<std::size_t> outputIndex(lib::Param p, std::uint8_t index)
{
    const auto& outs = table().outputs;
    for (std::size_t i = 0; i < outs.size(); ++i)
    {
        if (outs[i].param == p && outs[i].index == index)
        {
            return i;
        }
    }
    return std::nullopt;
}

bool discrete(const bt::Row& r)
{
    return r.kind != bt::Kind::continuous;
}

/// A discrete row's host values, in order.
std::vector<float> stepsOf(const bt::Row& r)
{
    std::vector<float> v;
    const int n = r.kind == bt::Kind::toggle ? 2 : r.steps;
    v.reserve(static_cast<std::size_t>(n));
    for (int k = 0; k < n; ++k)
    {
        v.push_back(bt::normalisedOf(r, r.minimum + static_cast<float>(k)));
    }
    return v;
}

/// Row `a`'s host value giving `target` through `o` (row `b` as `p` holds
/// it): exact if any is, else the nearest. Continuous rows by bisection,
/// then the neighbouring floats.
float solveRow(const bt::Output& o, float target, io::Patch& p, bool& exact)
{
    const auto a = static_cast<std::size_t>(o.a);
    const auto& row = table().rows[a];
    const auto at = [&](float n)
    {
        p.rows[a] = n;
        return outputOf(o, p);
    };
    float best = p.rows[a];
    // A row another output already set to give this one too stays.
    if (sameBits(at(best), target))
    {
        exact = true;
        return best;
    }
    float bestError = std::numeric_limits<float>::infinity();
    const auto consider = [&](float n)
    {
        const float v = at(n);
        if (sameBits(v, target))
        {
            best = n;
            bestError = -1.0f;
            return true;
        }
        const float e = std::abs(v - target);
        if (bestError >= 0.0f && e < bestError)
        {
            best = n;
            bestError = e;
        }
        return false;
    };
    if (discrete(row))
    {
        for (const float n : stepsOf(row))
        {
            if (consider(n))
            {
                break;
            }
        }
    }
    else
    {
        float lo = 0.0f;
        float hi = 1.0f;
        const bool rising = at(1.0f) >= at(0.0f);
        for (int i = 0; i < 60; ++i)
        {
            const float mid = 0.5f * (lo + hi);
            const bool below = at(mid) < target;
            if (below == rising)
            {
                lo = mid;
            }
            else
            {
                hi = mid;
            }
        }
        float down = lo;
        float up = lo;
        bool found = consider(lo) || consider(hi);
        for (int k = 0; k < 4096 && !found; ++k)
        {
            down = std::nextafter(down, 0.0f);
            up = std::nextafter(up, 1.0f);
            found = consider(down) || consider(up);
        }
    }
    p.rows[a] = best;
    exact = bestError < 0.0f;
    return best;
}

/// Both rows of a two-row output whose rows are both discrete (the filter's
/// Type and 12/24 dB).
bool solvePair(const bt::Output& o, std::span<const float> targets, io::Patch& p)
{
    // Every output reading either row must give its target: the filter's
    // response and its bypass both read Type and 12/24 dB.
    const auto& outs = table().outputs;
    const auto allHold = [&]
    {
        for (std::size_t j = 0; j < outs.size(); ++j)
        {
            const auto& q = outs[j];
            const bool reads = q.a == o.a || q.a == o.b || q.b == o.a || q.b == o.b;
            if (reads && !sameBits(outputOf(q, p), targets[j]))
            {
                return false;
            }
        }
        return true;
    };
    const auto a = static_cast<std::size_t>(o.a);
    const auto b = static_cast<std::size_t>(o.b);
    const auto& rows = table().rows;
    const float keepB = p.rows[b];
    // Row b as it is first, so a pair that needs no change of it wins.
    std::vector<float> bs{keepB};
    for (const float n : stepsOf(rows[b]))
    {
        if (!sameBits(n, keepB))
        {
            bs.push_back(n);
        }
    }
    for (const float nb : bs)
    {
        p.rows[b] = nb;
        for (const float na : stepsOf(rows[a]))
        {
            p.rows[a] = na;
            if (allHold())
            {
                return true;
            }
        }
    }
    p.rows[b] = keepB;
    return false;
}

} // namespace

Inversion invert(std::span<const render::Setting> settings, const io::Patch& base)
{
    Inversion inv;
    inv.patch = base;
    inv.settings = settings.size();
    const auto& outs = table().outputs;

    // What each output must give: the base patch's, then the settings'.
    std::vector<float> targets;
    targets.reserve(outs.size());
    for (const auto& o : outs)
    {
        targets.push_back(outputOf(o, base));
    }

    // The last value each output is asked for, in the order last asked.
    struct Want
    {
        std::size_t output = 0;
        float value = 0.0f;
    };
    std::vector<Want> wants;
    for (const auto& s : settings)
    {
        if (s.param == lib::Param::routeDestination || s.param == lib::Param::routeSource)
        {
            continue;
        }
        const auto o = outputIndex(s.param, s.index);
        if (!o.has_value())
        {
            ++inv.notARow;
            continue;
        }
        std::erase_if(wants, [&](const Want& w) { return w.output == *o; });
        wants.push_back({.output = *o, .value = s.value});
        targets[*o] = s.value;
    }

    // One-row outputs first, then those reading a second row (Detune reads
    // Voices; the filter's response reads Type and 12/24 dB).
    for (const bool second : {false, true})
    {
        for (const auto& w : wants)
        {
            const auto& o = outs[w.output];
            if ((o.b >= 0) != second)
            {
                continue;
            }
            const bool bothDiscrete = o.b >= 0 && discrete(table().rows[static_cast<std::size_t>(o.a)]) &&
                                      discrete(table().rows[static_cast<std::size_t>(o.b)]);
            if (bothDiscrete)
            {
                (void)solvePair(o, targets, inv.patch);
            }
            else
            {
                bool exact = false;
                (void)solveRow(o, w.value, inv.patch, exact);
            }
        }
    }

    // What each asked-for output now gives: a later row may have moved an
    // earlier one (a row feeding several outputs).
    for (const auto& w : wants)
    {
        const auto& o = outs[w.output];
        const float got = outputOf(o, inv.patch);
        if (sameBits(got, w.value))
        {
            ++inv.exact;
            continue;
        }
        bool exact = false;
        auto probe = inv.patch;
        (void)solveRow(o, w.value, probe, exact);
        inv.misses.push_back({
            .param = o.param,
            .index = o.index,
            .wanted = w.value,
            .got = got,
            .why = exact ? "moved by another setting through a shared row" : "the nearest the law reaches",
        });
    }

    // The modulation's menus: a slot's destination is its cell; a misc
    // slot's source its pair's cell; the other slots' sources are fixed.
    for (const auto& s : settings)
    {
        if (s.param == lib::Param::routeDestination && s.index < bt::destinationMenus)
        {
            inv.patch.cells[s.index] = s.value;
            ++inv.exact;
        }
        else if (s.param == lib::Param::routeSource && s.index < mod::slotCount)
        {
            if (s.index < bt::firstMiscSlot)
            {
                const bool fixed = sameBits(static_cast<float>(mod::slotOwners[s.index]), s.value);
                inv.exact += fixed ? 1 : 0;
                if (!fixed)
                {
                    inv.misses.push_back({
                        .param = s.param,
                        .index = s.index,
                        .wanted = s.value,
                        .got = static_cast<float>(mod::slotOwners[s.index]),
                        .why = "a fixed source (slotOwners)",
                    });
                }
            }
            else
            {
                const auto m = (s.index - bt::firstMiscSlot) / 2;
                inv.patch.cells[bt::destinationMenus + m] = s.value;
                ++inv.exact;
            }
        }
    }
    // A misc pair whose two slots asked for different sources: the second
    // won, the first missed.
    for (const auto& s : settings)
    {
        if (s.param == lib::Param::routeSource && s.index >= bt::firstMiscSlot && s.index < mod::slotCount)
        {
            const auto m = (s.index - bt::firstMiscSlot) / 2;
            const float got = inv.patch.cells[bt::destinationMenus + m];
            if (!sameBits(got, s.value))
            {
                --inv.exact;
                inv.misses.push_back({
                    .param = s.param,
                    .index = s.index,
                    .wanted = s.value,
                    .got = got,
                    .why = "a misc pair's two slots share one source",
                });
            }
        }
    }
    return inv;
}

std::vector<render::Setting> freshContext()
{
    using P = lib::Param;
    return {
        {.param = P::lfoSync, .index = 0, .value = 0.0f},       {.param = P::delaySync, .index = 0, .value = 1.0f},
        {.param = P::arpSync, .index = 0, .value = 1.0f},       {.param = P::phaserLfoTime, .index = 0, .value = 12.0f},
        {.param = P::delaySyncTime, .index = 0, .value = 8.0f}, {.param = P::delaySyncTime, .index = 1, .value = 8.0f},
        {.param = P::polyphony, .index = 0, .value = 16.0f},    {.param = P::chorusDual, .index = 0, .value = 0.0f},
    };
}

Inversion benchAsPreset(const render::BenchPatch& patch)
{
    // One Sync switch feeds the LFOs, the delay and the arpeggiator; the
    // fresh engine has the LFOs' off and the others on. The one the patch
    // uses goes last, so it wins: the LFOs' if a route reads an LFO.
    const auto routesAnLfo = std::ranges::any_of(patch.base.patch,
                                                 [](const render::Setting& s)
                                                 {
                                                     const auto lfo1 = static_cast<float>(mod::Source::lfo1);
                                                     const auto lfo2 = static_cast<float>(mod::Source::lfo2);
                                                     return s.param == lib::Param::routeSource &&
                                                            (sameBits(s.value, lfo1) || sameBits(s.value, lfo2));
                                                 });
    auto all = freshContext();
    if (routesAnLfo)
    {
        std::ranges::rotate(all, all.begin() + 1); // the LFOs' Sync last
    }
    all.insert(all.end(), patch.base.patch.begin(), patch.base.patch.end());
    return invert(all, bt::initPatch());
}

// ---------------------------------------------------------------------------
// Rendering.

namespace
{

std::size_t samplesOf(double seconds, double rate)
{
    return static_cast<std::size_t>(std::llround(seconds * rate));
}

class HostPlayHead final : public juce::AudioPlayHead
{
public:
    [[nodiscard]] juce::Optional<PositionInfo> getPosition() const override
    {
        return info;
    }
    PositionInfo info;
};

} // namespace

Rendered renderEngine(std::span<const render::Setting> settings, std::uint64_t seed, const Play& play)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto block = static_cast<std::size_t>(play.block);
    lib::Synth engine{render::minBlepTable(), seed};
    engine.setOversampling(1);
    engine.voices().forEachVoice([](lib::Synth::Voice& v) { v.drift().setDepthCents(0.0f); });
    for (const auto& s : settings)
    {
        engine.setImmediately(s.param, s.value, s.index);
    }
    engine.prepare({.sampleRate = static_cast<float>(play.sampleRate), .maxBlockSize = block, .numChannels = 2});
    const auto total = samplesOf(play.heldSeconds + play.tailSeconds, play.sampleRate);
    const auto release = samplesOf(play.heldSeconds, play.sampleRate);
    Rendered r;
    r.left.reserve(total);
    r.right.reserve(total);
    Buffer out{2, block};
    std::vector<lib::EngineEvent> events;
    for (std::size_t start = 0; start < total; start += block)
    {
        events.clear();
        if (start == 0)
        {
            lib::EngineEvent tempo{.kind = lib::EventKind::tempo};
            tempo.bpm = play.bpm;
            events.push_back(tempo);
            for (const int k : play.keys)
            {
                lib::EngineEvent e{.kind = lib::EventKind::midi};
                e.midi = {.kind = lib::MidiKind::noteOn, .channel = 0, .number = k, .value = 100};
                events.push_back(e);
            }
        }
        if (release >= start && release < start + block)
        {
            for (const int k : play.keys)
            {
                lib::EngineEvent e{.kind = lib::EventKind::midi};
                e.midi = {.kind = lib::MidiKind::noteOff, .channel = 0, .number = k, .value = 0};
                e.offset = release - start;
                events.push_back(e);
            }
        }
        engine.process(out.block(), events);
        const auto n = std::min(block, total - start);
        r.left.insert(r.left.end(), out.channel(0).begin(), out.channel(0).begin() + static_cast<std::ptrdiff_t>(n));
        r.right.insert(r.right.end(), out.channel(1).begin(), out.channel(1).begin() + static_cast<std::ptrdiff_t>(n));
    }
    return r;
}

Rendered renderProcessor(const io::Patch& patch, std::uint64_t seed, const Play& play, std::vector<double>* blockMicros)
{
    const auto root = juce::File::createTempFile("brutalis-init-patch");
    (void)root.createDirectory();
    Rendered r;
    {
        bt::SettingsStore store{root.getChildFile("Brutalis.settings")};
        io::MemoryClipboard clipboard;
        const bt::InstanceSettings settings{.masterTuneHz = 440.0f, .driftCents = 0.0f, .realtime = 1, .render = 1};
        bt::PluginProcessor p{bt::PluginProcessor::Options{
            .seed = seed,
            .store = &store,
            .settings = settings,
            .clipboard = &clipboard,
        }};
        HostPlayHead head;
        head.info.setBpm(play.bpm);
        p.setPlayHead(&head);
        p.setRateAndBufferSizeDetails(play.sampleRate, play.block);
        p.prepareToPlay(play.sampleRate, play.block);
        p.load(patch);
        const auto total = samplesOf(play.heldSeconds + play.tailSeconds, play.sampleRate);
        const auto release = samplesOf(play.heldSeconds, play.sampleRate);
        r.left.reserve(total);
        r.right.reserve(total);
        juce::AudioBuffer<float> buffer{2, play.block};
        juce::MidiBuffer midi;
        const auto block = static_cast<std::size_t>(play.block);
        for (std::size_t start = 0; start < total; start += block)
        {
            midi.clear();
            if (start == 0)
            {
                for (const int k : play.keys)
                {
                    midi.addEvent(juce::MidiMessage::noteOn(1, k, static_cast<juce::uint8>(100)), 0);
                }
            }
            if (release >= start && release < start + block)
            {
                for (const int k : play.keys)
                {
                    midi.addEvent(juce::MidiMessage::noteOff(1, k), static_cast<int>(release - start));
                }
            }
            buffer.clear();
            const auto t0 = std::chrono::steady_clock::now();
            p.processBlock(buffer, midi);
            if (blockMicros != nullptr)
            {
                blockMicros->push_back(
                    std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count());
            }
            const auto n = std::min(block, total - start);
            for (std::size_t i = 0; i < n; ++i)
            {
                r.left.push_back(buffer.getSample(0, static_cast<int>(i)));
                r.right.push_back(buffer.getSample(1, static_cast<int>(i)));
            }
        }
        p.setPlayHead(nullptr);
    }
    (void)root.deleteRecursively();
    return r;
}

double peakDb(const Rendered& r)
{
    float peak = 0.0f;
    for (const auto* ch : {&r.left, &r.right})
    {
        for (const float v : *ch)
        {
            peak = std::max(peak, std::abs(v));
        }
    }
    return peak > 0.0f ? 20.0 * std::log10(static_cast<double>(peak)) : -200.0;
}

double rmsDb(const Rendered& r)
{
    double sum = 0.0;
    std::size_t n = 0;
    for (const auto* ch : {&r.left, &r.right})
    {
        for (const float v : *ch)
        {
            sum += static_cast<double>(v) * static_cast<double>(v);
        }
        n += ch->size();
    }
    return sum > 0.0 && n > 0 ? 10.0 * std::log10(sum / static_cast<double>(n)) : -200.0;
}

Difference compare(const Rendered& a, const Rendered& b)
{
    Difference d;
    d.samples = std::min(a.left.size(), b.left.size());
    double diff = 0.0;
    double ref = 0.0;
    for (std::size_t i = 0; i < d.samples; ++i)
    {
        const float dl = a.left[i] - b.left[i];
        const float dr = a.right[i] - b.right[i];
        if (!sameBits(a.left[i], b.left[i]) || !sameBits(a.right[i], b.right[i]))
        {
            ++d.differing;
        }
        d.maxAbs = std::max({d.maxAbs, std::abs(dl), std::abs(dr)});
        diff += (static_cast<double>(dl) * dl) + (static_cast<double>(dr) * dr);
        ref += (static_cast<double>(b.left[i]) * b.left[i]) + (static_cast<double>(b.right[i]) * b.right[i]);
    }
    d.peakDb = peakDb(b);
    d.rmsDb = rmsDb(b);
    d.differenceDb = diff > 0.0 && ref > 0.0 ? 10.0 * std::log10(diff / ref) : -200.0;
    return d;
}

// ---------------------------------------------------------------------------
// The factory content.

namespace
{

constexpr std::array exampleList{
    Example{
        .benchName = "",
        .name = "Init",
        .category = "Init",
        .comment = "The init patch: one saw on Osc A1.",
    },
    Example{
        .benchName = "pad",
        .name = "Pad",
        .category = "Pad",
        .comment = "Four oscillators of eight unison voices on both parts, through both filters.",
    },
    Example{
        .benchName = "arp-bass",
        .name = "Arp Bass",
        .category = "Bass",
        .comment = "A mono bass through the arpeggiator.",
    },
    Example{
        .benchName = "effects",
        .name = "Effects",
        .category = "Effects",
        .comment = "The init patch's saw through all seven effects.",
    },
    Example{
        .benchName = "modulation",
        .name = "Modulation",
        .category = "Modulation",
        .comment = "All 16 modulation slots routed, both LFOs and both mod envelopes running.",
    },
    Example{
        .benchName = "everything",
        .name = "Everything",
        .category = "Pad",
        .comment = "The pad's voices, every modulation slot and every effect.",
    },
};

io::PresetMetadata metaOf(const Example& e)
{
    return {
        .name = std::string{e.name},
        .author = "Anoesis Audio",
        .category = std::string{e.category},
        .comment = std::string{e.comment},
        .build = {},
    };
}

} // namespace

std::span<const Example> examples()
{
    return exampleList;
}

std::vector<io::Preset> examplePresets(std::span<const render::BenchPatch> patches)
{
    std::vector<io::Preset> out;
    out.reserve(exampleList.size());
    for (const auto& e : exampleList)
    {
        io::Preset p{.meta = metaOf(e), .patch = bt::initPatch()};
        if (!e.benchName.empty())
        {
            if (const auto* b = render::findPatch(patches, e.benchName); b != nullptr)
            {
                p.patch = benchAsPreset(*b).patch;
            }
        }
        out.push_back(std::move(p));
    }
    return out;
}

io::Bank factoryBank(std::span<const io::Preset> presets)
{
    auto b = io::initBank(bt::banks::layout(), bt::presets::layout(), "Factory");
    b.author = "Anoesis Audio";
    b.comment = "Brutalis's examples: the init patch and five representative patches.";
    b.subBankNames.at(0) = "Examples";
    for (std::size_t s = 0; s < presets.size() && s < b.presets.size(); ++s)
    {
        b.presets[s] = presets[s];
    }
    return b;
}

std::string bankText(const io::Bank& bank, bool onlyNotInit)
{
    const auto& bl = bt::banks::layout();
    const auto& pl = bt::presets::layout();
    if (!onlyNotInit)
    {
        return io::encodeBank(bl, pl, bank);
    }
    const auto init = io::initPreset(pl);
    std::vector<std::uint8_t> only(bank.presets.size(), 0);
    for (std::size_t s = 0; s < bank.presets.size(); ++s)
    {
        only[s] = io::samePreset(bank.presets[s], init) ? 0 : 1;
    }
    return io::encodeBank(bl, pl, bank, only);
}

} // namespace anoesis::test::init_patch
