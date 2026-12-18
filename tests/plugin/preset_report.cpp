// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The preset format's measurements (M1.10 task 1, stage 1;
// docs/interop/preset-format.md), printed as the write-up's tables. Hidden:
// run in relwithdebinfo with
//   build/relwithdebinfo/tests/plugin/brutalis_plugin_tests_artefacts/RelWithDebInfo/brutalis_plugin_tests
//   "[preset-report]"

#include "preset_file_candidates.hpp"

#include "parameter_table.hpp"
#include "session_layout.hpp"

#include <anoesis/test/uniform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <juce_core/juce_core.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iomanip>
#include <iostream>
#include <random>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace io = anoesis::interop;
namespace pp = anoesis::test::plugin_preset;
namespace pr = anoesis::test::preset;

namespace
{

constexpr int runs = 15;
constexpr std::uint64_t patches = 100;

using Clock = std::chrono::steady_clock;

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

template <typename F>
double medianMicroseconds(const F& f)
{
    std::vector<double> t;
    t.reserve(runs);
    for (int i = 0; i < runs; ++i)
    {
        const auto start = Clock::now();
        f();
        t.push_back(std::chrono::duration<double, std::micro>(Clock::now() - start).count());
    }
    std::ranges::sort(t);
    return t[t.size() / 2];
}

std::span<const char> bytesOf(const std::string& s)
{
    return {s.data(), s.size()};
}

bool same(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

std::string_view encodingName(pr::Encoding e)
{
    switch (e)
    {
    case pr::Encoding::xml:
        return "XML";
    case pr::Encoding::json:
        return "JSON";
    case pr::Encoding::binary:
        return "binary (ValueTree)";
    case pr::Encoding::positional:
        return "positional (floats in order)";
    }
    return "";
}

std::string_view unitsName(pr::Units u)
{
    switch (u)
    {
    case pr::Units::host:
        return "host value";
    case pr::Units::both:
        return "host value + panel text";
    case pr::Units::row:
        return "row's own range";
    case pr::Units::shown:
        return "panel text";
    }
    return "";
}

pr::Preset presetOf(std::uint64_t k)
{
    return pr::Preset{
        .meta =
            {
                .name = "Random " + std::to_string(k),
                .author = "Anoesis Audio",
                .category = "Lead",
                .comment = "",
                .build = "0.1.0",
            },
        .patch = pr::randomPatch(pp::layout(), k),
    };
}

std::size_t lineCount(const std::string& s)
{
    return static_cast<std::size_t>(std::ranges::count(s, '\n')) + 1;
}

std::size_t gzipped(const std::string& s)
{
    juce::MemoryOutputStream out;
    {
        juce::GZIPCompressorOutputStream z{out, 9};
        z.write(s.data(), s.size());
    }
    return out.getDataSize();
}

void encodings()
{
    const auto& l = pp::layout();
    std::cout << "\n### Table 1: the encodings, the full patch (220 rows, 21 cells; host values, menus by key; "
                 "median of 15, µs)\n\n";
    std::cout << "| Encoding | Numbers | Bytes | Gzipped | Lines | Save (µs) | Load (µs) | Rows not exact (of 220 × "
                 "100 patches) | Diff, one knob (lines) | Diff, one menu (lines) |\n";
    std::cout << "|---|---|---|---|---|---|---|---|---|---|\n";
    for (const auto& [e, n] : {
             std::pair{pr::Encoding::xml, pr::Numbers::shortest},
             std::pair{pr::Encoding::xml, pr::Numbers::juce},
             std::pair{pr::Encoding::json, pr::Numbers::juce},
             std::pair{pr::Encoding::binary, pr::Numbers::juce},
             std::pair{pr::Encoding::positional, pr::Numbers::juce},
         })
    {
        const pr::Settings s{
            .encoding = e,
            .numbers = n,
            .menus = e == pr::Encoding::positional ? pr::MenuRows::value : pr::MenuRows::key,
        };
        const auto preset = presetOf(1);
        std::string bytes;
        const double save = medianMicroseconds([&] { bytes = pr::encode(l, preset, s); });
        const double load = medianMicroseconds([&] { (void)pr::decode(l, bytesOf(bytes), s); });
        std::size_t notExact = 0;
        for (std::uint64_t k = 1; k <= patches; ++k)
        {
            const auto p = presetOf(k);
            const auto back = pr::decode(l, bytesOf(pr::encode(l, p, s)), s).preset.value_or(pr::Preset{});
            for (std::size_t r = 0; r < p.patch.rows.size(); ++r)
            {
                notExact += (back.patch.rows.size() == p.patch.rows.size() && same(back.patch.rows[r], p.patch.rows[r]))
                                ? 0U
                                : 1U;
            }
        }
        auto knob = preset;
        knob.patch.rows[brutalis::rowIndex("filter.a.cutoff").value_or(0)] = 0.123f;
        auto menu = preset;
        menu.patch.cells[3] = menu.patch.cells[3] >= 1.0f ? 0.0f : 1.0f;
        const bool text = e == pr::Encoding::xml || e == pr::Encoding::json;
        const auto diff = [&](const pr::Preset& other) -> std::string
        {
            if (!text)
            {
                return "binary";
            }
            return std::to_string(pr::diffLines(bytes, pr::encode(l, other, s)));
        };
        const std::string_view numbers = n == pr::Numbers::shortest ? "shortest" : "JUCE's";
        std::cout << "| " << encodingName(e) << " | " << (e == pr::Encoding::positional ? "floats" : numbers) << " | "
                  << bytes.size() << " | " << gzipped(bytes) << " | "
                  << (text ? std::to_string(lineCount(bytes)) : std::string{"—"}) << " | " << fixed(save, 0) << " | "
                  << fixed(load, 0) << " | " << notExact << " | " << diff(knob) << " | " << diff(menu) << " |\n";
    }
}

/// The largest error over the random patches, in the row's own range, and
/// the rows that ever differ.
void units()
{
    const auto& l = pp::layout();
    std::cout << "\n### Table 2: the units, XML, the full patch over 100 random patches\n\n";
    std::cout << "| Units | Bytes | Rows ever not exact (of 220) | Values not exact (of 22,000) | Largest error, "
                 "row's units | Worst row |\n";
    std::cout << "|---|---|---|---|---|---|\n";
    for (const auto u : {pr::Units::host, pr::Units::both, pr::Units::row, pr::Units::shown})
    {
        const pr::Settings s{.units = u};
        std::set<std::size_t> rows;
        std::size_t values = 0;
        double worst = 0.0;
        std::string worstRow = "—";
        for (std::uint64_t k = 1; k <= patches; ++k)
        {
            const auto p = presetOf(k);
            const auto back = pr::decode(l, bytesOf(pr::encode(l, p, s)), s).preset.value_or(pr::Preset{});
            for (std::size_t r = 0; r < p.patch.rows.size(); ++r)
            {
                if (same(back.patch.rows[r], p.patch.rows[r]))
                {
                    continue;
                }
                rows.insert(r);
                ++values;
                const auto& spec = l.rows[r];
                const double err = std::abs(static_cast<double>(io::valueAt(spec, back.patch.rows[r])) -
                                            static_cast<double>(io::valueAt(spec, p.patch.rows[r])));
                if (err > worst)
                {
                    worst = err;
                    worstRow = spec.id;
                }
            }
        }
        std::cout << "| " << unitsName(u) << " | " << pr::encode(l, presetOf(1), s).size() << " | " << rows.size()
                  << " | " << values << " | " << fixed(worst, 6) << " | " << worstRow << " |\n";
    }

    std::cout << "\n### Table 2b: one row as each candidate writes it (XML)\n\n";
    std::cout << "| Units | `filter.a.cutoff` | `lfo.1.rate` (Sync off) | `osc.a1.wave` | `fx.delay.feedback` |\n";
    std::cout << "|---|---|---|---|---|\n";
    auto p = presetOf(3);
    for (const auto& [u, n] : {
             std::pair{pr::Units::host, pr::Numbers::shortest},
             std::pair{pr::Units::host, pr::Numbers::juce},
             std::pair{pr::Units::row, pr::Numbers::shortest},
             std::pair{pr::Units::shown, pr::Numbers::shortest},
         })
    {
        const pr::Settings s{.units = u, .numbers = n};
        // As the file holds it.
        const auto xml = pr::encode(l, p, s);
        const auto cell = [&xml](std::string_view id) -> std::string
        {
            const auto key = " " + std::string{id} + "=\"";
            const auto at = xml.find(key);
            if (at == std::string::npos)
            {
                return "—";
            }
            const auto from = at + key.size();
            return xml.substr(from, xml.find('"', from) - from);
        };
        std::cout << "| " << unitsName(u) << (n == pr::Numbers::juce ? ", JUCE's numbers" : "") << " | `"
                  << cell("filter.a.cutoff") << "` | `" << cell("lfo.1.rate") << "` | `" << cell("osc.a1.wave")
                  << "` | `" << cell("fx.delay.feedback") << "` |\n";
    }
    std::cout << "| (menu rows by value, host units) | | | `"
              << pr::shortestText(p.patch.rows[brutalis::rowIndex("osc.a1.wave").value_or(0)]) << "` | |\n";
}

void kinds()
{
    const auto& rows = brutalis::parameterTable().rows;
    std::cout << "\n### Table 2c: Brutalis's rows by what a change of law or range would move\n\n";
    std::cout << "| Rows | Count | With a placeholder law, range or default | A step needed, in host values / own "
                 "range / panel text |\n|---|---|---|---|\n";
    struct Kind
    {
        std::string name;
        std::size_t count = 0;
        std::size_t placeholders = 0;
        std::string moves;
    };
    std::vector<Kind> k{
        Kind{
            .name = "knobs shown linearly (0-10, %, dB, degrees)",
            .moves = "for a range: yes / no / no. For the law behind the knob (seconds from 0-10): none keeps the "
                     "sound without one",
        },
        Kind{
            .name = "law rows (0-1, shown in Hz, ms, a ratio or a note value)",
            .moves = "for the law: yes / yes / no",
        },
        Kind{.name = "stepped", .moves = "for a range: yes / no / no"},
        Kind{.name = "toggles", .moves = "—"},
        Kind{.name = "menus", .moves = "for a capacity: yes / no / no; by key, no"},
    };
    for (const auto& r : rows)
    {
        std::size_t i = 0;
        switch (r.kind)
        {
        case io::ParameterKind::continuous:
            i = (r.minimum >= 0.0f && r.minimum <= 0.0f && r.maximum >= 1.0f && r.maximum <= 1.0f) ? 1 : 0;
            break;
        case io::ParameterKind::stepped:
            i = 2;
            break;
        case io::ParameterKind::toggle:
            i = 3;
            break;
        case io::ParameterKind::choice:
            i = 4;
            break;
        }
        ++k[i].count;
        k[i].placeholders += r.placeholder.empty() ? 0U : 1U;
    }
    for (const auto& x : k)
    {
        std::cout << "| " << x.name << " | " << x.count << " | " << x.placeholders << " | " << x.moves << " |\n";
    }
}

void evolution()
{
    const auto v1 = pr::toyLayout(1);
    const auto v2 = pr::toyLayout(2);
    std::cout << "\n### Table 3: a version 1 file loaded by version 2 (the toy table; 30 random patches; rows or "
                 "cells whose meaning changed)\n\n";
    std::cout << "| Units | Menu rows | Without steps: what changes | Steps the migration needs | With them |\n";
    std::cout << "|---|---|---|---|---|\n";
    for (const auto u : {pr::Units::host, pr::Units::both, pr::Units::row, pr::Units::shown})
    {
        for (const auto m : {pr::MenuRows::key, pr::MenuRows::value})
        {
            const pr::Settings s{.units = u, .menus = m};
            const auto steps = pr::toyMigrations(u, m);
            std::set<std::string> without;
            std::size_t with = 0;
            for (std::uint64_t k = 1; k <= 30; ++k)
            {
                pr::Preset preset;
                preset.patch = pr::randomPatch(v1, k);
                const auto bytes = pr::encode(v1, preset, s);
                const auto plain = pr::decode(v2, bytesOf(bytes), s).preset.value_or(pr::Preset{});
                for (auto& c : pr::toyChanged(preset.patch, plain.patch))
                {
                    without.insert(std::move(c));
                }
                with += pr::toyChanged(preset.patch,
                                       pr::decode(v2, bytesOf(bytes), s, steps).preset.value_or(pr::Preset{}).patch)
                            .size();
            }
            std::string list;
            for (const auto& c : without)
            {
                list += (list.empty() ? "" : ", ") + c;
            }
            std::string need = "rename";
            const bool host = u == pr::Units::host || u == pr::Units::both;
            need += host ? ", octave range" : "";
            need += (host && m == pr::MenuRows::value) ? ", wave steps" : "";
            need += u != pr::Units::shown ? ", cutoff law" : "";
            std::cout << "| " << unitsName(u) << " | " << (m == pr::MenuRows::key ? "by key" : "by value") << " | "
                      << list << " | " << need << " | " << with << " changed |\n";
        }
    }
    {
        const pr::Settings s{.encoding = pr::Encoding::positional, .menus = pr::MenuRows::value};
        std::set<std::string> without;
        for (std::uint64_t k = 1; k <= 30; ++k)
        {
            pr::Preset preset;
            preset.patch = pr::randomPatch(v1, k);
            const auto loaded = pr::decode(v2, bytesOf(pr::encode(v1, preset, s)), s).preset.value_or(pr::Preset{});
            for (auto& c : pr::toyChanged(preset.patch, loaded.patch))
            {
                without.insert(std::move(c));
            }
        }
        std::cout << "| positional (host) | by value | " << without.size() << " of 12 | every old layout kept to "
                  << "name the positions | — |\n";
    }
}

std::string mutate(std::string bytes, int i, std::mt19937_64& rng)
{
    const anoesis::test::UniformInt<std::size_t> at{.a = 0, .b = bytes.size() - 1};
    switch (i % 4)
    {
    case 0:
        for (int k = 0; k < 1 + (i % 7); ++k)
        {
            bytes[at(rng)] = static_cast<char>(rng() & 0xFFU);
        }
        break;
    case 1:
        bytes.resize(at(rng));
        break;
    case 2:
        bytes.insert(at(rng), 1 + (rng() % 16), static_cast<char>(rng() & 0xFFU));
        break;
    default:
        bytes.erase(at(rng), 1 + (rng() % 16));
        break;
    }
    return bytes;
}

void fuzz()
{
    const auto& l = pp::layout();
    constexpr int count = 4000;
    std::cout << "\n### Table 4: mutated files, Brutalis's layout (" << count
              << " each: a quarter each of byte flips, cuts, insertions, deletions)\n\n";
    std::cout << "| Encoding | Refused | Loaded as written | Loaded, another patch | Cuts loaded in part | Not whole "
                 "| Crashes |\n";
    std::cout << "|---|---|---|---|---|---|---|\n";
    for (const auto e : {pr::Encoding::xml, pr::Encoding::json, pr::Encoding::binary, pr::Encoding::positional})
    {
        const pr::Settings s{
            .encoding = e,
            .numbers = e == pr::Encoding::xml ? pr::Numbers::shortest : pr::Numbers::juce,
            .menus = e == pr::Encoding::positional ? pr::MenuRows::value : pr::MenuRows::key,
        };
        const auto preset = presetOf(2);
        const auto original = pr::encode(l, preset, s);
        std::mt19937_64 rng{2026}; // NOLINT(bugprone-random-generator-seed): a fixed fuzz corpus
        std::size_t refused = 0;
        std::size_t asWritten = 0;
        std::size_t other = 0;
        std::size_t partial = 0;
        std::size_t notWhole = 0;
        for (int i = 0; i < count; ++i)
        {
            const auto bytes = mutate(original, i, rng);
            const auto loaded = pr::decode(l, bytesOf(bytes), s);
            if (!loaded.preset.has_value())
            {
                ++refused;
                continue;
            }
            const auto& p = loaded.preset.value_or(pr::Preset{}).patch;
            const bool whole =
                p.rows.size() == l.rows.size() && p.cells.size() == l.cells.size() &&
                std::ranges::all_of(p.rows, [](float v) { return std::isfinite(v) && v >= 0.0f && v <= 1.0f; });
            notWhole += whole ? 0 : 1;
            const bool equal = std::ranges::equal(p.rows, preset.patch.rows, same) &&
                               std::ranges::equal(p.cells, preset.patch.cells, same);
            asWritten += equal ? 1 : 0;
            other += equal ? 0 : 1;
            partial += (!equal && i % 4 == 1) ? 1U : 0U;
        }
        std::cout << "| " << encodingName(e) << " | " << refused << " | " << asWritten << " | " << other << " | "
                  << partial << " | " << notWhole << " | 0 |\n";
    }
}

void tolerance()
{
    const auto& l = pp::layout();
    std::cout << "\n### Table 5: what a load tolerates and what it refuses (XML, host values, menus by key)\n\n";
    std::cout << "| File | Refuse bad values | Bad value at its default |\n|---|---|---|\n";
    const auto base = presetOf(4);
    const auto describe = [](const pr::Loaded& r) -> std::string
    {
        if (!r.preset.has_value())
        {
            return "refused (" + r.report.error + ")";
        }
        std::string out = "loaded";
        const auto add = [&out](std::string_view what, std::size_t n)
        {
            if (n > 0)
            {
                out += ", " + std::to_string(n) + " " + std::string{what};
            }
        };
        add("unknown", r.report.unknown);
        add("missing", r.report.missing);
        add("unknown keys", r.report.unknownKeys);
        add("bad", r.report.badValues);
        out += r.report.newer ? ", newer" : "";
        return out;
    };
    struct Case
    {
        std::string name;
        std::function<void(pr::Document&)> change;
    };
    const auto edit = [](std::string_view section, std::string_view entry, std::string_view text)
    {
        return [section, entry, text](pr::Document& d)
        {
            for (auto& sec : d.sections)
            {
                for (auto& e : sec.entries)
                {
                    if (sec.name == section && e.name == entry)
                    {
                        e.number.reset();
                        e.text = std::string{text};
                    }
                }
            }
        };
    };
    const std::vector<Case> cases{
        Case{.name = "as written", .change = [](pr::Document&) {}},
        Case{
            .name = "a row this build doesn't know",
            .change =
                [](pr::Document& d)
            {
                for (auto& sec : d.sections)
                {
                    if (sec.name == pr::rowsSection)
                    {
                        sec.addNumber("osc.a1.wavetable_position", 0.5);
                    }
                }
            },
        },
        Case{
            .name = "a row missing (an older build's)",
            .change =
                [](pr::Document& d)
            {
                for (auto& sec : d.sections)
                {
                    std::erase_if(sec.entries, [](const auto& e) { return e.name == "fx.delay.feedback"; });
                }
            },
        },
        Case{
            .name = "a destination's key unknown",
            .change = edit(pr::menusSection, "mod.lfo_1.destination_1", "osc.fm.a"),
        },
        Case{.name = "a wave's key unknown", .change = edit(pr::rowsSection, "osc.a1.wave", "wavetable")},
        Case{.name = "a section unknown", .change = [](pr::Document& d) { d.add("macros").addNumber("macro_1", 0.5); }},
        Case{.name = "a newer format (2)", .change = [](pr::Document& d) { d.version = 2; }},
        Case{.name = "no format version", .change = [](pr::Document& d) { d.version = 0; }},
        Case{.name = "a value `abc`", .change = edit(pr::rowsSection, "filter.a.cutoff", "abc")},
        Case{.name = "a value `1e400`", .change = edit(pr::rowsSection, "filter.a.cutoff", "1e400")},
        Case{.name = "a value `1.5` (out of range)", .change = edit(pr::rowsSection, "filter.a.cutoff", "1.5")},
        Case{.name = "a value `-0.25` (out of range)", .change = edit(pr::rowsSection, "filter.a.cutoff", "-0.25")},
    };
    for (const auto& c : cases)
    {
        auto doc = pr::toDocument(l, base, pr::Settings{});
        c.change(doc);
        const auto bytes = pr::write(l, doc, pr::Encoding::xml);
        const pr::Settings reject;
        const pr::Settings lenient{.bad = pr::BadValue::rowDefault};
        std::cout << "| " << c.name << " | " << describe(pr::decode(l, bytesOf(bytes), reject)) << " | "
                  << describe(pr::decode(l, bytesOf(bytes), lenient)) << " |\n";
    }
}

void names()
{
    std::cout << "\n### Table 6: a preset's name as a file name\n\n";
    std::cout << "| Name | JUCE's `createLegalFileName()` | The candidate's rule |\n|---|---|---|\n";
    std::string longName;
    for (int i = 0; i < 80; ++i)
    {
        longName += "é";
    }
    const auto show = [](const std::string& s)
    {
        std::string out;
        for (const char c : s)
        {
            if (static_cast<unsigned char>(c) < 0x20U)
            {
                out += "\\x" + juce::String::toHexString(static_cast<int>(c)).paddedLeft('0', 2).toStdString();
            }
            else if (c == '|')
            {
                out += "\\|";
            }
            else
            {
                out += c;
            }
        }
        if (out.size() <= 40)
        {
            return out;
        }
        std::size_t cut = 37;
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0U) == 0x80U)
        {
            --cut;
        }
        return out.substr(0, cut) + "… (" + std::to_string(s.size()) + " bytes)";
    };
    for (const std::string& n : {
             std::string{"Warm Pad"},
             std::string{"Bass: 303/Acid?"},
             std::string{"CON"},
             std::string{"lpt1.old"},
             std::string{".hidden"},
             std::string{"Pad..."},
             std::string{"Tab\there"},
             std::string{"???"},
             longName,
         })
    {
        std::cout << "| `" << show(n) << "` | `" << show(pr::juceFileName(n)) << "` | `"
                  << show(pr::safeFileName(n, "Preset")) << "` |\n";
    }
}

void excerpt()
{
    std::cout << "\n### The init patch's file (XML, host values, menus by key): its first lines\n\n```xml\n";
    pr::Preset init;
    init.meta.name = "Init";
    init.meta.build = "0.1.0";
    init.patch = pr::defaults(pp::layout());
    const auto text = pr::encode(pp::layout(), init, pr::Settings{});
    std::istringstream in{text};
    std::string line;
    for (int i = 0; i < 16 && std::getline(in, line); ++i)
    {
        std::cout << line << "\n";
    }
    std::cout << "…\n```\n";
    std::cout << "\nThe session's codec (`copyXmlToBinary`, one line) for the same patch would hold "
              << "the same entries; the session's whole state is in session-state.md, table 1.\n";
}

} // namespace

TEST_CASE("The preset format's measurements", "[.][preset-report]")
{
    std::cout << "\n## The preset format: measurements\n";
    encodings();
    units();
    kinds();
    evolution();
    fuzz();
    tolerance();
    names();
    excerpt();
    std::cout << "\nProvisional keys given to " << pp::provisionalKeyRows().size() << " menu rows.\n";
    SUCCEED();
}
