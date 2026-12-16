// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The parameter table prototype's measurements (M1.9 task 2, stage 1),
// printed as docs/interop/parameter-table.md's tables. Hidden; run in
// relwithdebinfo:
//   brutalis_plugin_tests "[table-report]"

#include "table_candidates.hpp"
#include "table_processor.hpp"

#include "allocation_counter.hpp"
#include "plugin_processor.hpp"

#include <anoesis/dsp/control/note_value.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <locale>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace tb = anoesis::test::table;
namespace lib = anoesis::dsp::engine;

namespace
{

/// printf's "%.Nf" or "%.Ng" and a suffix ("%%" a percent sign), without
/// varargs.
std::string fmt(std::string_view pattern, double v)
{
    const int places = pattern.at(2) - '0';
    std::ostringstream out;
    out.imbue(std::locale::classic());
    if (pattern.at(3) == 'f')
    {
        out << std::fixed;
    }
    out << std::setprecision(places) << v;
    const auto rest = pattern.substr(4);
    for (std::size_t i = 0; i < rest.size(); ++i)
    {
        out << rest[i];
        i += rest[i] == '%' ? 1U : 0U;
    }
    return out.str();
}

const tb::Row& rowNamed(const tb::Table& t, std::string_view id)
{
    for (const auto& r : t.rows)
    {
        if (r.id == id)
        {
            return r;
        }
    }
    return t.rows.front();
}

const char* groupName(tb::Group g)
{
    constexpr std::array<const char*, tb::groupCount> names{
        "Oscillators", "Filters", "Envelopes", "Mixer", "Modulation", "Voicing", "Arpeggiator", "Effects",
    };
    return names.at(static_cast<std::size_t>(g));
}

double median(std::vector<double> v)
{
    std::ranges::sort(v);
    return v[v.size() / 2];
}

/// The output of the outputs reading `row`, at its row value `value`.
float outputAt(const tb::Table& t, std::string_view id, lib::Param p, float hostValue, float b = 0.0f)
{
    const auto& r = rowNamed(t, id);
    for (const auto& o : t.outputs)
    {
        if (o.param == p && &t.rows[static_cast<std::size_t>(o.a)] == &r)
        {
            return o.law(tb::rowValueOf(r, hostValue), b);
        }
    }
    return 0.0f;
}

void counts()
{
    std::cout << "\n### Table 1: the table's size\n\n";
    std::cout
        << "| Group | Rows | Continuous | Stepped | Toggles | Choices | Outputs |\n|---|---|---|---|---|---|---|\n";
    const auto& t = tb::tableFor({});
    std::array<std::array<int, 5>, tb::groupCount> c{};
    for (const auto& r : t.rows)
    {
        auto& g = c.at(static_cast<std::size_t>(r.group));
        ++g[0];
        ++g.at(1 + static_cast<std::size_t>(r.kind));
    }
    std::array<int, tb::groupCount> outs{};
    for (const auto& o : t.outputs)
    {
        ++outs.at(static_cast<std::size_t>(t.rows[static_cast<std::size_t>(o.a)].group));
    }
    std::array<int, 6> total{};
    for (std::size_t g = 0; g < tb::groupCount; ++g)
    {
        std::cout << "| " << groupName(static_cast<tb::Group>(g)) << " | " << c[g][0] << " | " << c[g][1] << " | "
                  << c[g][2] << " | " << c[g][3] << " | " << c[g][4] << " | " << outs[g] << " |\n";
        for (std::size_t k = 0; k < 5; ++k)
        {
            total.at(k) += c[g].at(k);
        }
        total[5] += outs[g];
    }
    std::cout << "| **All** | **" << total[0] << "** | " << total[1] << " | " << total[2] << " | " << total[3] << " | "
              << total[4] << " | **" << total[5] << "** |\n";
    std::size_t excluded = 0;
    for (const auto& x : tb::exclusions)
    {
        excluded += tb::indexCount(x.param);
    }
    std::size_t inputs = 0;
    for (std::size_t p = 0; p < tb::paramCount; ++p)
    {
        inputs += tb::indexCount(static_cast<lib::Param>(p));
    }
    std::cout << "\nEngine inputs (Param x index): " << inputs << "; outputs " << t.outputs.size() << "; excluded "
              << excluded << ". Rows with a placeholder law or default: ";
    int placeholders = 0;
    for (const auto& r : t.rows)
    {
        placeholders += r.placeholder.empty() ? 0 : 1;
    }
    std::cout << placeholders << ".\n";
    const auto& two = tb::tableFor({.synced = tb::SyncedKnobs::twoRows});
    std::cout << "Rows with two rows per synced control: " << two.rows.size() << " (one knob: " << t.rows.size()
              << ").\n";
}

void laws()
{
    std::cout << "\n### Table 2: each law at five host values (library units)\n\n";
    std::cout << "| Row | Output | 0 | 0.25 | 0.5 | 0.75 | 1 | Placeholder |\n|---|---|---|---|---|---|---|---|\n";
    const auto& t = tb::tableFor({});
    struct Line
    {
        const char* id;
        lib::Param p;
        const char* unit;
        float scale;
        float b;
        const char* as;
    };
    const auto line = [](const char* id, lib::Param p, const char* unit, float scale, float b, const char* as)
    {
        return Line{.id = id, .p = p, .unit = unit, .scale = scale, .b = b, .as = as};
    };
    const std::array lines{
        line("osc.a1.volume", lib::Param::slotVolume, "gain", 1.0f, 0.0f, nullptr),
        line("osc.a1.pan", lib::Param::slotPan, "-1..1", 1.0f, 0.0f, nullptr),
        line("osc.a1.detune", lib::Param::slotDetune, "st, 2 voices", 1.0f, 2.0f, nullptr),
        line("osc.a1.detune", lib::Param::slotDetune, "st, 8 voices", 1.0f, 8.0f, nullptr),
        line("amp_env.a.attack", lib::Param::ampAttack, "s", 1.0f, 0.0f, nullptr),
        line("filter.a.drive", lib::Param::filterDrive, "dB", 1.0f, 0.0f, "dB"),
        line("mix.a", lib::Param::mix, "internal", 1.0f, 0.0f, nullptr),
        line("main.volume", lib::Param::mainVolume, "gain", 1.0f, 0.0f, nullptr),
        line("voice.portamento", lib::Param::portamento, "s", 1.0f, 0.0f, nullptr),
        line("lfo.1.rate", lib::Param::lfoRate, "Hz (Sync off)", 1.0f, 0.0f, "lfoHz"),
        line("fx.delay.time_l", lib::Param::delayTime, "ms (Sync off)", 1000.0f, 0.0f, nullptr),
        line("arp.time", lib::Param::arpTimeMilliseconds, "ms (Sync off)", 1.0f, 0.0f, nullptr),
        line("fx.chorus.rate", lib::Param::chorusRate, "Hz", 1.0f, 0.0f, nullptr),
        line("fx.comp.ratio", lib::Param::compressorRatio, "R", 1.0f, 0.0f, nullptr),
        line("fx.comp.attack", lib::Param::compressorAttack, "ms", 1000.0f, 0.0f, nullptr),
        line("fx.eq.bass_freq", lib::Param::eqBassFrequency, "Hz", 1.0f, 0.0f, nullptr),
    };
    for (const auto& l : lines)
    {
        const auto& r = rowNamed(t, l.id);
        std::cout << "| " << l.id << " | " << l.unit;
        for (const float v : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f})
        {
            float x = outputAt(t, l.id, l.p, v, l.b) * l.scale;
            if (l.as != nullptr && std::string_view{l.as} == "dB")
            {
                x = 20.0f * std::log10(x);
            }
            else if (l.as != nullptr)
            {
                x = tb::law::lfoHz(tb::rowValueOf(r, v), 0.0f);
            }
            std::cout << " | " << fmt("%.4g", static_cast<double>(x));
        }
        std::cout << " | " << (r.placeholder.empty() ? std::string{"no"} : std::string{r.placeholder}) << " |\n";
    }
}

/// Two decimals of a law's unit, as the LCD shows its 0-10 knobs.
std::string twoDecimals(const tb::Row& r, float value, bool sync)
{
    if (r.text == tb::Text::hzLaw || r.text == tb::Text::msLaw || r.text == tb::Text::ratioLaw ||
        ((r.text == tb::Text::lfoRate || r.text == tb::Text::delayTime || r.text == tb::Text::arpTime) && !sync))
    {
        return fmt("%.2f", static_cast<double>(r.shown(value, 0.0f)));
    }
    return tb::toText(r, value, sync);
}

void text()
{
    std::cout << "\n### Table 3: the text, and what reads back\n\n";
    std::cout << "Each row's text at host value 0, 0.5 and 1 (Sync off; a synced row with Sync on in brackets).\n\n";
    std::cout << "| Row | 0 | 0.5 | 1 |\n|---|---|---|---|\n";
    const auto& t = tb::tableFor({});
    for (const char* id : {
             "osc.a1.wave",
             "osc.a1.octave",
             "osc.a1.fine",
             "osc.a1.phase",
             "osc.a1.retrig",
             "filter.a.type",
             "amp_env.a.attack",
             "lfo.1.rate",
             "arp.time",
             "arp.wrap",
             "arp.step_01.velocity",
             "arp.gate",
             "fx.delay.time_l",
             "fx.chorus.rate",
             "fx.eq.bass",
             "fx.comp.ratio",
             "fx.comp.attack",
             "fx.phaser.lfo_rate",
         })
    {
        const auto& r = rowNamed(t, id);
        std::cout << "| " << id;
        for (const float v : {0.0f, 0.5f, 1.0f})
        {
            const float value = tb::rowValueOf(r, v);
            std::cout << " | " << tb::toText(r, value, false);
            if (r.text == tb::Text::lfoRate || r.text == tb::Text::delayTime || r.text == tb::Text::arpTime)
            {
                std::cout << " (" << tb::toText(r, value, true) << ")";
            }
        }
        std::cout << " |\n";
    }

    std::cout << "\nThe round trip host value -> text -> host value, the worst over 2,001 host values: the LCD's "
                 "two decimals against four significant digits, for the rows whose text is a law's Hz, ms or R.\n\n";
    std::cout << "| Row | Two decimals: worst error (host value) | at | Four significant digits |\n|---|---|---|---|\n";
    for (const auto& r : t.rows)
    {
        const bool law = r.text == tb::Text::hzLaw || r.text == tb::Text::msLaw || r.text == tb::Text::ratioLaw ||
                         r.text == tb::Text::lfoRate || r.text == tb::Text::delayTime || r.text == tb::Text::arpTime;
        if (!law)
        {
            continue;
        }
        float worst2 = 0.0f;
        float at2 = 0.0f;
        float worst4 = 0.0f;
        for (int i = 0; i <= 2000; ++i)
        {
            const float v = static_cast<float>(i) / 2000.0f;
            const float value = tb::rowValueOf(r, v);
            const auto back2 = tb::fromText(r, twoDecimals(r, value, false), false);
            const auto back4 = tb::fromText(r, tb::toText(r, value, false), false);
            const float e2 = back2 ? std::abs(tb::normalisedOf(r, *back2) - v) : 1.0f;
            const float e4 = back4 ? std::abs(tb::normalisedOf(r, *back4) - v) : 1.0f;
            if (e2 > worst2)
            {
                worst2 = e2;
                at2 = v;
            }
            worst4 = std::max(worst4, e4);
        }
        std::cout << "| " << r.id << " | " << fmt("%.4f", static_cast<double>(worst2)) << " | "
                  << fmt("%.3f", static_cast<double>(at2)) << " | " << fmt("%.6f", static_cast<double>(worst4))
                  << " |\n";
    }
    // Every other row: the worst error.
    float worstLinear = 0.0f;
    std::string worstRow;
    for (const auto& r : t.rows)
    {
        if (r.kind != tb::Kind::continuous || r.shown != nullptr)
        {
            continue;
        }
        for (int i = 0; i <= 2000; ++i)
        {
            const float v = static_cast<float>(i) / 2000.0f;
            const auto back = tb::fromText(r, tb::toText(r, tb::rowValueOf(r, v), false), false);
            const float e = back ? std::abs(tb::normalisedOf(r, *back) - v) : 1.0f;
            if (e > worstLinear)
            {
                worstLinear = e;
                worstRow = std::string{r.id};
            }
        }
    }
    std::cout << "\nEvery other continuous row (two decimals of its own range): worst "
              << fmt("%.5f", static_cast<double>(worstLinear)) << " (" << worstRow
              << "). Stepped rows, toggles and choices read back exactly.\n";
}

void choices()
{
    std::cout << "\n### Table 4: reading a menu's host value\n\n";
    std::cout << "| Entries | Rounded and bands disagree (share of the host range) | Rounded against JUCE's "
                 "AudioParameterChoice: disagree |\n|---|---|---|\n";
    for (const int n : {2, 3, 4, 5, 8, 11, 16, 32})
    {
        int differ = 0;
        int juceDiffer = 0;
        juce::StringArray names;
        for (int k = 0; k < n; ++k)
        {
            names.add(juce::String{k});
        }
        const juce::AudioParameterChoice choice{juce::ParameterID{"c", 1}, "c", names, 0};
        constexpr int points = 100000;
        for (int i = 0; i <= points; ++i)
        {
            const float v = static_cast<float>(i) / static_cast<float>(points);
            const int a = tb::choiceEntry(v, n, tb::ChoiceMapping::rounded);
            const int b = tb::choiceEntry(v, n, tb::ChoiceMapping::bands);
            differ += a == b ? 0 : 1;
            const int j = juce::roundToInt(choice.convertFrom0to1(v));
            juceDiffer += a == j ? 0 : 1;
        }
        std::cout << "| " << n << " | " << fmt("%.1f %%", 100.0 * differ / (points + 1)) << " | " << juceDiffer
                  << " |\n";
    }
}

void capacity()
{
    std::cout << "\n### Table 5: the menus Phase 2 extends\n\n";
    std::cout << "| Menu | Entries | Dead travel, exact | 16 | 32 | Entries whose host value moves when one is "
                 "appended: exact | 16 |\n|---|---|---|---|---|---|---|\n";
    struct Menu
    {
        const char* name;
        int n;
    };
    const std::array menus{
        Menu{.name = "Oscillator waveform", .n = 8}, Menu{.name = "LFO waveform", .n = 11},
        Menu{.name = "Filter type", .n = 4},         Menu{.name = "Arpeggiator mode", .n = 10},
        Menu{.name = "Distortion type", .n = 5},
    };
    for (const auto m : menus)
    {
        const auto dead = [&](tb::Capacity c)
        {
            const int cap = tb::capacityOf(c, m.n);
            return 100.0 * static_cast<double>(cap - m.n) / static_cast<double>(cap - 1);
        };
        std::cout << "| " << m.name << " | " << m.n << " | " << fmt("%.0f %%", dead(tb::Capacity::exact)) << " | "
                  << fmt("%.0f %%", dead(tb::Capacity::sixteen)) << " | "
                  << fmt("%.0f %%", dead(tb::Capacity::thirtyTwo)) << " | " << (m.n - 1) << " of " << m.n << " | 0 |\n";
    }
}

/// The fresh Synth, and the Synth given `group`'s defaults (every group's if
/// none), rendering the same held chord: the difference re the first.
void defaults()
{
    std::cout << "\n### Table 6: the defaults against the engine's fresh state\n\n";
    std::cout << "A C major chord at velocity 100 held for 0.5 s, 48 kHz, every row at its default. Each line "
                 "applies one group's defaults to the fresh Synth (with the fixed sources, slotOwners).\n\n";
    std::cout << "| Defaults applied | Peak (dBFS) | RMS (dBFS) | Difference from the fresh Synth, re its RMS "
                 "|\n|---|---|---|---|\n";
    const auto& t = tb::tableFor({});
    constexpr int n = 24000;
    const auto render = [&](int group, int onlyRow = -1)
    {
        lib::Synth synth{brutalis::sharedMinBlepTable(), 1};
        std::vector<float> values;
        values.reserve(t.rows.size());
        for (const auto& r : t.rows)
        {
            values.push_back(r.defaultValue);
        }
        for (const auto& o : t.outputs)
        {
            const auto g = static_cast<int>(t.rows[static_cast<std::size_t>(o.a)].group);
            if (group == -2 || (group >= 0 && g != group) || (onlyRow >= 0 && o.a != onlyRow && o.b != onlyRow))
            {
                continue;
            }
            synth.setImmediately(o.param, tb::outputValue(t, o, values), o.index);
        }
        for (std::size_t slot = 0; slot < anoesis::dsp::modulation::slotCount; ++slot)
        {
            synth.setImmediately(lib::Param::routeSource,
                                 static_cast<float>(anoesis::dsp::modulation::slotOwners[slot]),
                                 static_cast<std::uint8_t>(slot));
        }
        synth.prepare({.sampleRate = 48000.0f, .maxBlockSize = static_cast<std::size_t>(n), .numChannels = 2});
        std::vector<float> l(n);
        std::vector<float> r(n);
        std::vector<lib::EngineEvent> events;
        for (const int key : {60, 64, 67})
        {
            lib::EngineEvent e;
            e.kind = lib::EventKind::midi;
            e.midi = {.kind = lib::MidiKind::noteOn, .channel = 0, .number = key, .value = 100};
            events.push_back(e);
        }
        std::array<float*, 2> ch{l.data(), r.data()};
        const juce::ScopedNoDenormals noDenormals;
        synth.process(anoesis::dsp::AudioBlock{ch.data(), 2, static_cast<std::size_t>(n)}, events);
        l.insert(l.end(), r.begin(), r.end());
        return l;
    };
    const auto db = [](double x)
    {
        return x > 0.0 ? 20.0 * std::log10(x) : -999.0;
    };
    const auto fresh = render(-2);
    double freshPower = 0.0;
    for (const float x : fresh)
    {
        freshPower += static_cast<double>(x) * static_cast<double>(x);
    }
    const auto line = [&](const char* name, int group)
    {
        const auto out = group == -2 ? fresh : render(group);
        double peak = 0.0;
        double power = 0.0;
        double diff = 0.0;
        for (std::size_t i = 0; i < out.size(); ++i)
        {
            peak = std::max(peak, std::abs(static_cast<double>(out[i])));
            power += static_cast<double>(out[i]) * static_cast<double>(out[i]);
            const double d = static_cast<double>(out[i]) - static_cast<double>(fresh[i]);
            diff += d * d;
        }
        const auto count = static_cast<double>(out.size());
        std::cout << "| " << name << " | " << fmt("%.2f", db(peak)) << " | "
                  << fmt("%.2f", db(std::sqrt(power / count))) << " | "
                  << (diff > 0.0 ? fmt("%.1f dB", 10.0 * std::log10(diff / freshPower))
                                 : std::string{"none (identical)"})
                  << " |\n";
    };
    line("none (the fresh Synth)", -2);
    for (std::size_t g = 0; g < tb::groupCount; ++g)
    {
        line(groupName(static_cast<tb::Group>(g)), static_cast<int>(g));
    }
    line("every group", -1);

    std::cout << "\nThe rows whose default alone changes the fresh Synth's chord:\n\n";
    std::cout << "| Row | Default | Difference, re the fresh RMS |\n|---|---|---|\n";
    for (std::size_t r = 0; r < t.rows.size(); ++r)
    {
        const auto out = render(-1, static_cast<int>(r));
        double diff = 0.0;
        for (std::size_t i = 0; i < out.size(); ++i)
        {
            const double d = static_cast<double>(out[i]) - static_cast<double>(fresh[i]);
            diff += d * d;
        }
        if (diff > 0.0)
        {
            std::cout << "| " << t.rows[r].id << " | " << tb::toText(t.rows[r], t.rows[r].defaultValue, false) << " | "
                      << fmt("%.1f dB", 10.0 * std::log10(diff / freshPower)) << " |\n";
        }
    }
}

void cost()
{
    std::cout << "\n### Table 7: what the table costs\n\n";
    const auto& t = tb::tableFor({});
    std::cout << "A block of 512 at 48 kHz with no notes (the engine idle), the processor's processBlock(); medians "
                 "of 15 runs of 200 blocks.\n\n";
    std::cout << "| Rows changed before the block | Events sent | us a block | Over nothing changed (ns) "
                 "|\n|---|---|---|---|\n";
    tb::TableProcessor p;
    p.setRateAndBufferSizeDetails(48000.0, 512);
    p.prepareToPlay(48000.0, 512);
    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    double base = 0.0;
    for (const int changed : {0, 1, 16, static_cast<int>(t.rows.size())})
    {
        std::vector<double> runs;
        std::size_t events = 0;
        for (int run = 0; run < 15; ++run)
        {
            double total = 0.0;
            for (int b = 0; b < 200; ++b)
            {
                const float v = (b % 2 == 0) ? 0.31f : 0.69f;
                for (int r = 0; r < changed; ++r)
                {
                    p.parameter(static_cast<std::size_t>(r)).setValueNotifyingHost(v);
                }
                const auto start = std::chrono::steady_clock::now();
                p.processBlock(buffer, midi);
                total += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
                events = p.lastEvents();
            }
            runs.push_back(total / 200.0);
        }
        const double us = median(runs);
        if (changed == 0)
        {
            base = us;
        }
        std::cout << "| " << changed << " | " << events << " | " << fmt("%.2f", us) << " | "
                  << fmt("%.0f", (us - base) * 1000.0) << " |\n";
    }

    // The Synth alone, given every output as an event at 0 each block.
    {
        lib::Synth synth{brutalis::sharedMinBlepTable(), 1};
        std::vector<float> sent;
        tb::applyDefaults(synth, t, sent);
        synth.prepare({.sampleRate = 48000.0f, .maxBlockSize = 512, .numChannels = 2});
        std::vector<float> l(512);
        std::vector<float> r(512);
        std::array<float*, 2> ch{l.data(), r.data()};
        std::array<std::vector<lib::EngineEvent>, 2> lists;
        std::vector<float> values(t.rows.size());
        for (std::size_t k = 0; k < 2; ++k)
        {
            for (std::size_t row = 0; row < t.rows.size(); ++row)
            {
                values[row] = tb::rowValueOf(t.rows[row], k == 0 ? 0.31f : 0.69f);
            }
            for (const auto& o : t.outputs)
            {
                lib::EngineEvent e;
                e.kind = lib::EventKind::parameter;
                e.param = o.param;
                e.index = o.index;
                e.value = tb::outputValue(t, o, values);
                lists.at(k).push_back(e);
            }
        }
        const juce::ScopedNoDenormals noDenormals;
        std::vector<double> runs;
        std::vector<double> idle;
        for (int run = 0; run < 15; ++run)
        {
            double total = 0.0;
            double none = 0.0;
            for (int b = 0; b < 200; ++b)
            {
                auto start = std::chrono::steady_clock::now();
                synth.process(anoesis::dsp::AudioBlock{ch.data(), 2, 512}, lists.at(static_cast<std::size_t>(b % 2)));
                total += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
                start = std::chrono::steady_clock::now();
                synth.process(anoesis::dsp::AudioBlock{ch.data(), 2, 512}, {});
                none += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
            }
            runs.push_back(total / 200.0);
            idle.push_back(none / 200.0);
        }
        std::cout << "\nThe Synth alone, idle, given every output as an event each block: "
                  << fmt("%.2f us", median(runs)) << " a block; with no events " << fmt("%.2f us", median(idle))
                  << ".\n";
    }
    std::vector<double> build;
    std::size_t allocations = 0;
    for (int run = 0; run < 15; ++run)
    {
        (void)brutalis::sharedMinBlepTable();
        const auto start = std::chrono::steady_clock::now();
        {
            const anoesis::test::AllocationCounter counter;
            const tb::TableProcessor q;
            allocations = counter.count();
        }
        build.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    }
    std::cout << "\nConstructing the processor (" << t.rows.size()
              << " parameters, the minBLEP table already built): " << fmt("%.2f ms", median(build)) << ", "
              << allocations << " allocations.\n";
}

void synced()
{
    std::cout << "\n### Table 8: one knob per synced control, read both ways\n\n";
    std::cout << "At 120 BPM, the knob's host value read with Sync off (its free law) and with Sync on (its note "
                 "value).\n\n";
    std::cout << "| Control | Host value | Sync off | Sync on | Sync on, at 120 BPM |\n|---|---|---|---|---|\n";
    const auto& t = tb::tableFor({});
    for (const char* id : {"lfo.1.rate", "fx.delay.time_l", "arp.time"})
    {
        const auto& r = rowNamed(t, id);
        for (const float v : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f})
        {
            const float value = tb::rowValueOf(r, v);
            const auto n = static_cast<float>(tb::noteCount(r.notes) - 1);
            const auto note = tb::noteOf(r.notes, static_cast<std::size_t>(std::floor((value * n) + 0.5f)));
            const bool hz = r.text == tb::Text::lfoRate;
            const double at120 =
                hz ? anoesis::dsp::noteHertz(note, 120.0) : 1000.0 * anoesis::dsp::noteSeconds(note, 120.0);
            std::cout << "| " << id << " | " << fmt("%.2f", static_cast<double>(v)) << " | "
                      << tb::toText(r, value, false) << " | " << tb::toText(r, value, true) << " | "
                      << fmt(hz ? "%.4g Hz" : "%.4g ms", at120) << " |\n";
        }
    }
}

} // namespace

TEST_CASE("table report", "[.][table-report]")
{
    counts();
    laws();
    text();
    choices();
    capacity();
    defaults();
    cost();
    synced();
    SUCCEED();
}
