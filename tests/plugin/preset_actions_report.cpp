// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The preset and panel actions' measurements (M1.10 task 4, stage 1;
// docs/interop/preset-actions.md), printed as the write-up's tables. Hidden:
// run in relwithdebinfo with
//   build/relwithdebinfo/tests/plugin/brutalis_plugin_tests_artefacts/RelWithDebInfo/brutalis_plugin_tests
//   "[preset-actions-report]"

#include "preset_action_candidates.hpp"

#include "bank_layout.hpp"
#include "locking.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"
#include "preset_layout.hpp"

#include <catch2/catch_test_macros.hpp>

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace
{

namespace io = anoesis::interop;
namespace ac = anoesis::test::actions;
namespace pa = anoesis::test::plugin_actions;
namespace presets = brutalis::presets;
namespace banks = brutalis::banks;

constexpr double rate = 48000.0;
constexpr int block = 512;

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

std::string decibels(double v)
{
    return v <= 0.0 ? std::string{"-inf"} : fixed(20.0 * std::log10(v), 1);
}

std::string percent(std::size_t n, std::size_t of)
{
    return fixed(100.0 * static_cast<double>(n) / static_cast<double>(of), 1) + " %";
}

std::size_t row(std::string_view id)
{
    const auto r = brutalis::rowIndex(id);
    REQUIRE(r.has_value());
    return r.value_or(0);
}

float valueOf(const io::Patch& p, std::string_view id)
{
    const auto r = row(id);
    return brutalis::rowValueOf(brutalis::parameterTable().rows[r], p.rows[r]);
}

struct Instance
{
    juce::File root = juce::File::createTempFile("preset-actions-report");
    std::unique_ptr<brutalis::SettingsStore> store;
    std::unique_ptr<brutalis::PluginProcessor> processor;

    Instance()
    {
        REQUIRE(root.createDirectory());
        store = std::make_unique<brutalis::SettingsStore>(root.getChildFile("Brutalis.settings"));
        REQUIRE(store->setContentFolder(root.getChildFile("Content").getFullPathName().toStdString()));
        const brutalis::InstanceSettings settings;
        processor = std::make_unique<brutalis::PluginProcessor>(brutalis::PluginProcessor::Options{
            .seed = 5,
            .store = store.get(),
            .settings = settings,
        });
        processor->setRateAndBufferSizeDetails(rate, block);
        processor->prepareToPlay(rate, block);
    }
    ~Instance()
    {
        processor = nullptr;
        store = nullptr;
        (void)root.deleteRecursively();
    }
    Instance(const Instance&) = delete;
    Instance& operator=(const Instance&) = delete;
    Instance(Instance&&) = delete;
    Instance& operator=(Instance&&) = delete;

    void run() const
    {
        juce::AudioBuffer<float> buffer{2, block};
        juce::MidiBuffer midi;
        processor->processBlock(buffer, midi);
    }
};

struct Render
{
    double peak = 0.0;
    bool finite = true;
};

/// The patch loaded, the engine reset, then C4 at velocity 100 held 0.5 s
/// and released for 0.5 s more: the peak over both channels.
Render render(const Instance& inst, const io::Patch& patch)
{
    auto& p = *inst.processor;
    p.load(patch);
    p.reset();
    juce::AudioBuffer<float> buffer{2, block};
    juce::MidiBuffer none;
    // Two blocks: the load taken, the reset's fade out of the last patch.
    for (int i = 0; i < 2; ++i)
    {
        buffer.clear();
        p.processBlock(buffer, none);
    }
    Render r;
    const auto blocks = static_cast<int>(rate / block);
    for (int b = 0; b < blocks; ++b)
    {
        juce::MidiBuffer midi;
        if (b == 0)
        {
            midi.addEvent(juce::MidiMessage::noteOn(1, 60, std::uint8_t{100}), 0);
        }
        if (b == blocks / 2)
        {
            midi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
        }
        buffer.clear();
        p.processBlock(buffer, midi);
        for (int ch = 0; ch < 2; ++ch)
        {
            for (int i = 0; i < block; ++i)
            {
                const double s = std::abs(static_cast<double>(buffer.getSample(ch, i)));
                r.finite = r.finite && std::isfinite(s);
                r.peak = std::isfinite(s) ? std::max(r.peak, s) : r.peak;
            }
        }
    }
    // The notes off and the tails gone before the next.
    juce::MidiBuffer off;
    off.addEvent(juce::MidiMessage::allNotesOff(1), 0);
    buffer.clear();
    p.processBlock(buffer, off);
    return r;
}

/// What a silent draw has that would silence it.
struct Causes
{
    std::size_t polyphony = 0; ///< Polyphony 0 without Mono Legato
    std::size_t noPart = 0;    ///< no part heard: no oscillator with voices and volume, or Mix near 0
    std::size_t noInput = 0;   ///< both filters' input "-"
    std::size_t slow = 0;      ///< both amp attacks past 5
    std::size_t quiet = 0;     ///< Main Volume below 1
    std::size_t none = 0;      ///< none of these
};

/// What a draw past full scale has that would raise its level.
struct Gains
{
    std::size_t oscillators = 0; ///< the oscillators sounding total more than 15 of Volume
    std::size_t mix = 0;         ///< a part heard above the init patch's Mix
    std::size_t resonance = 0;   ///< a filter's resonance past 8
    std::size_t drive = 0;       ///< a filter's drive past 5
    std::size_t distortion = 0;  ///< the distortion on, past 5
    std::size_t eq = 0;          ///< the EQ on, a boost past 6 dB
    std::size_t none = 0;        ///< none of these
};

void attributeGain(const io::Patch& p, Gains& g)
{
    bool any = false;
    const auto count = [&](bool cause, std::size_t& n)
    {
        n += cause ? 1 : 0;
        any = any || cause;
    };
    float total = 0.0f;
    for (const std::string osc : {"osc.a1", "osc.a2", "osc.b1", "osc.b2"})
    {
        total += valueOf(p, osc + ".voices") >= 1.0f ? valueOf(p, osc + ".volume") : 0.0f;
    }
    count(total > 15.0f, g.oscillators);
    count(valueOf(p, "mix.a") > (10.0f / 1.5f) + 0.01f || valueOf(p, "mix.b") > (10.0f / 1.5f) + 0.01f, g.mix);
    count(valueOf(p, "filter.a.resonance") > 8.0f || valueOf(p, "filter.b.resonance") > 8.0f, g.resonance);
    count(valueOf(p, "filter.a.drive") > 5.0f || valueOf(p, "filter.b.drive") > 5.0f, g.drive);
    count(valueOf(p, "fx.distortion.on") > 0.5f && valueOf(p, "fx.distortion.amount") > 5.0f, g.distortion);
    count(valueOf(p, "fx.eq.on") > 0.5f && (valueOf(p, "fx.eq.bass") > 6.0f || valueOf(p, "fx.eq.treble") > 6.0f),
          g.eq);
    g.none += any ? 0 : 1;
}

void attribute(const io::Patch& p, Causes& c)
{
    bool any = false;
    const auto count = [&](bool cause, std::size_t& n)
    {
        n += cause ? 1 : 0;
        any = any || cause;
    };
    count(valueOf(p, "voice.polyphony") < 0.5f && valueOf(p, "voice.mono_legato") < 0.5f, c.polyphony);
    const auto heard = [&](std::string_view part)
    {
        const auto sounding = [&](std::string_view osc)
        {
            const std::string id{osc};
            return valueOf(p, id + ".voices") >= 1.0f && valueOf(p, id + ".volume") >= 0.5f;
        };
        const std::string partId{part};
        const bool osc =
            part == "a" ? sounding("osc.a1") || sounding("osc.a2") : sounding("osc.b1") || sounding("osc.b2");
        return osc && valueOf(p, "mix." + partId) >= 0.5f;
    };
    count(!heard("a") && !heard("b"), c.noPart);
    count(valueOf(p, "filter.a.input") > 1.5f && valueOf(p, "filter.b.input") > 1.5f, c.noInput);
    count(valueOf(p, "amp_env.a.attack") > 5.0f && valueOf(p, "amp_env.b.attack") > 5.0f, c.slow);
    count(valueOf(p, "main.volume") < 1.0f, c.quiet);
    c.none += any ? 0 : 1;
}

double median(std::vector<double> v)
{
    std::ranges::sort(v);
    return v.empty() ? 0.0 : v[v.size() / 2];
}

double quantile(std::vector<double> v, double q)
{
    std::ranges::sort(v);
    return v.empty() ? 0.0 : v[static_cast<std::size_t>(q * static_cast<double>(v.size() - 1))];
}

/// 512 presets of Randomize's sound scope, named.
io::Bank randomBank(std::uint64_t seed)
{
    auto b = io::initBank(banks::layout(), presets::layout(), "Random");
    ac::Draws d{seed};
    for (std::size_t s = 0; s < b.presets.size(); ++s)
    {
        b.presets[s].meta.name = "Random " + std::to_string(s + 1);
        b.presets[s].patch = pa::randomize(brutalis::initPatch(), pa::Scope::sound, d);
    }
    return b;
}

std::size_t sessionBytes(const io::Bank& bank, const io::Bank& base)
{
    const auto changed = io::changedSlots(bank, base);
    if (std::ranges::count(changed, std::uint8_t{1}) == 0)
    {
        return 0;
    }
    const auto section = io::bankSection(banks::layout(), presets::layout(), bank, changed);
    return static_cast<std::size_t>(io::sectionElement(section)->toString().getNumBytesAsUTF8());
}

} // namespace

TEST_CASE("preset actions report", "[.preset-actions-report]")
{
    std::cout << "\n### Table 1: Randomize's scopes over 300 draws each (C4 held 0.5 s, released 0.5 s; 48 kHz)\n\n";
    std::cout << "| Scope | Silent (peak below -60 dBFS) | Past full scale (peak above 0 dBFS) | Not finite | Median "
                 "peak (dBFS) | 90th percentile (dBFS) | Building a draw (us, median) |\n";
    std::cout << "|---|---|---|---|---|---|---|\n";
    std::vector<std::pair<pa::Scope, Causes>> causes;
    std::vector<std::tuple<pa::Scope, Gains, std::size_t>> gains;
    {
        const Instance inst;
        const auto init = render(inst, brutalis::initPatch());
        std::cout << "| the init patch (one patch) | " << (init.peak < 0.001 ? "yes" : "no") << " | "
                  << (init.peak > 1.0 ? "yes" : "no") << " | " << (init.finite ? "no" : "yes") << " | "
                  << decibels(init.peak) << " | | |\n";
        constexpr std::size_t draws = 300;
        for (const auto s : pa::scopes)
        {
            ac::Draws d{1000 + static_cast<std::uint64_t>(s)};
            std::vector<double> peaks;
            std::vector<double> build;
            std::size_t silent = 0;
            std::size_t loud = 0;
            std::size_t nonFinite = 0;
            Causes c;
            Gains g;
            for (std::size_t i = 0; i < draws; ++i)
            {
                const auto start = std::chrono::steady_clock::now();
                const auto patch = pa::randomize(brutalis::initPatch(), s, d);
                build.push_back(
                    std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count());
                const auto r = render(inst, patch);
                peaks.push_back(r.peak);
                nonFinite += r.finite ? 0 : 1;
                if (r.peak < 0.001)
                {
                    ++silent;
                    attribute(patch, c);
                }
                if (r.peak > 1.0)
                {
                    ++loud;
                    attributeGain(patch, g);
                }
            }
            causes.emplace_back(s, c);
            gains.emplace_back(s, g, loud);
            std::cout << "| " << pa::scopeName(s) << " | " << percent(silent, draws) << " | " << percent(loud, draws)
                      << " | " << nonFinite << " | " << decibels(median(peaks)) << " | "
                      << decibels(quantile(peaks, 0.9)) << " | " << fixed(median(build), 1) << " |\n";
        }
    }

    std::cout << "\n### Table 2: what the silent draws had (a draw may have several; of the silent draws)\n\n";
    std::cout << "| Scope | Polyphony 0, Mono Legato off | No part heard (no oscillator with voices and volume, or "
                 "Mix below 0.5) | Both filters' input \"-\" | Both amp attacks past 5 | Main Volume below 1 | None "
                 "of these |\n";
    std::cout << "|---|---|---|---|---|---|---|\n";
    for (const auto& [s, c] : causes)
    {
        std::cout << "| " << pa::scopeName(s) << " | " << c.polyphony << " | " << c.noPart << " | " << c.noInput
                  << " | " << c.slow << " | " << c.quiet << " | " << c.none << " |\n";
    }

    std::cout << "\n### Table 2b: what the draws past full scale had (a draw may have several)\n\n";
    std::cout << "| Scope | Past full scale | Oscillators sounding past 15 of Volume in all | A Mix above the init "
                 "patch's | Resonance past 8 | Drive past 5 | Distortion on, past 5 | EQ on, a boost past 6 dB | None "
                 "of these |\n";
    std::cout << "|---|---|---|---|---|---|---|---|---|\n";
    for (const auto& [s, g, n] : gains)
    {
        std::cout << "| " << pa::scopeName(s) << " | " << n << " | " << g.oscillators << " | " << g.mix << " | "
                  << g.resonance << " | " << g.drive << " | " << g.distortion << " | " << g.eq << " | " << g.none
                  << " |\n";
    }

    std::cout << "\n### Table 3: the bank's edits on a bank of 512 (each from the bank as its file holds it)\n\n";
    std::cout << "| Edit | Slot | Slots changed | The session's changed slots (KB) | The edit and the switch "
                 "republished (ms, median of 21) |\n";
    std::cout << "|---|---|---|---|---|\n";
    {
        const auto base = randomBank(7);
        const auto& layout = banks::layout();
        const auto blank = io::initPreset(presets::layout());
        const auto& rows = brutalis::parameterTable().rows;
        io::ProgramSwitch sw{layout.slots(), rows.size(), brutalis::patchCells};
        {
            const auto h = sw.hold();
            for (std::size_t s = 0; s < base.presets.size(); ++s)
            {
                sw.setSlot(s, base.presets[s].patch);
            }
        }
        const auto copied = base.presets[3];
        enum class What : std::uint8_t
        {
            paste,
            insertBank,
            insertSub,
            deleteBank,
            deleteSub,
        };
        const std::array edits{
            std::pair{What::paste, std::string_view{"paste"}},
            std::pair{What::insertBank, std::string_view{"insert, across the bank"}},
            std::pair{What::insertSub, std::string_view{"insert, within the sub-bank"}},
            std::pair{What::deleteBank, std::string_view{"delete, across the bank"}},
            std::pair{What::deleteSub, std::string_view{"delete, within the sub-bank"}},
        };
        for (const auto& [what, name] : edits)
        {
            for (const std::size_t slot : {std::size_t{0}, std::size_t{200}, std::size_t{511}})
            {
                std::vector<double> t;
                io::Bank b;
                std::size_t changed = 0;
                for (int k = 0; k < 21; ++k)
                {
                    b = base;
                    const auto start = std::chrono::steady_clock::now();
                    std::optional<ac::Changed> c;
                    switch (what)
                    {
                    case What::paste:
                        c = ac::pasteSlot(b, slot, copied);
                        break;
                    case What::insertBank:
                        c = ac::insertSlot(b, layout, slot, copied, ac::Shift::bank);
                        break;
                    case What::insertSub:
                        c = ac::insertSlot(b, layout, slot, copied, ac::Shift::subBank);
                        break;
                    case What::deleteBank:
                        c = ac::deleteSlot(b, layout, slot, blank, ac::Shift::bank);
                        break;
                    case What::deleteSub:
                        c = ac::deleteSlot(b, layout, slot, blank, ac::Shift::subBank);
                        break;
                    }
                    REQUIRE(c.has_value());
                    const auto range = c.value_or(ac::Changed{});
                    {
                        const auto h = sw.hold();
                        for (auto s = range.first; s <= range.last; ++s)
                        {
                            sw.setSlot(s, b.presets[s].patch);
                        }
                    }
                    t.push_back(
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
                    changed = range.count();
                }
                std::cout << "| " << name << " | " << (slot + 1) << " | " << changed << " | "
                          << fixed(static_cast<double>(sessionBytes(b, base)) / 1024.0, 1) << " | "
                          << fixed(median(t), 3) << " |\n";
            }
        }
    }

    std::cout << "\n### Table 4: edited at once after a selection, with a lock (128 slots of a random bank)\n\n";
    std::cout << "| Locked | Edited by every row | Edited by the unlocked rows | Rows differing (median, every "
                 "row) |\n";
    std::cout << "|---|---|---|---|\n";
    {
        const auto bank = randomBank(9);
        using Case = std::pair<std::string_view, std::string_view>;
        const std::array cases{
            Case{"nothing", ""},
            Case{"Main Volume", "main.volume"},
            Case{"the arpeggiator's panel", "panel.arp"},
            Case{"part A", "part.a"},
        };
        for (const auto& [name, lock] : cases)
        {
            const Instance inst;
            auto& p = *inst.processor;
            const auto file = inst.root.getChildFile("random.brutalisbank");
            const auto text = io::encodeBank(banks::layout(), presets::layout(), bank);
            REQUIRE(io::replaceFileAtomically(file, {text.data(), text.size()}));
            REQUIRE(p.loadBank(file).found);
            inst.run();
            // The patch before the bank: the init patch's, which the lock keeps.
            if (!lock.empty())
            {
                // Main Volume at 5, apart from every preset's 10.
                p.beginDrag(row("main.volume"));
                p.drag(row("main.volume"), 0.5f);
                p.endDrag(row("main.volume"));
                auto locks = p.locks();
                if (lock.starts_with("part.") || lock.starts_with("panel."))
                {
                    REQUIRE(locks.setGroup(lock, true));
                }
                else
                {
                    locks.setRow(row(lock), true);
                }
                p.setLocks(locks);
            }
            auto start = brutalis::initPatch();
            start.rows[row("main.volume")] = 0.5f;
            p.load(start);
            inst.run();
            pa::Front front{p, pa::Reference::lastLoaded};
            std::size_t every = 0;
            std::size_t unlocked = 0;
            std::vector<double> differing;
            for (std::size_t s = 1; s <= 128; ++s)
            {
                REQUIRE(front.select(s));
                inst.run();
                every += front.edited(pa::Edited::everyRow) ? 1U : 0U;
                unlocked += front.edited(pa::Edited::unlocked) ? 1U : 0U;
                differing.push_back(static_cast<double>(front.differences(pa::Edited::everyRow)));
            }
            std::cout << "| " << name << " | " << percent(every, 128) << " | " << percent(unlocked, 128) << " | "
                      << fixed(median(differing), 0) << " |\n";
        }
    }

    std::cout << "\n### Table 5: the panel menus' Copy and Paste as text (200 random patches each)\n\n";
    std::cout
        << "| Panel | Rows | Text (bytes, median) | Copy (us, median) | Paste (us, median) | Exact round trips |\n";
    std::cout << "|---|---|---|---|---|---|\n";
    for (const auto& panel : pa::panelMenus())
    {
        ac::Draws d{55};
        std::vector<double> bytes;
        std::vector<double> copy;
        std::vector<double> paste;
        std::size_t exact = 0;
        constexpr std::size_t n = 200;
        for (std::size_t i = 0; i < n; ++i)
        {
            const auto source = pa::randomize(brutalis::initPatch(), pa::Scope::everything, d);
            const auto onto = pa::randomize(brutalis::initPatch(), pa::Scope::everything, d);
            auto start = std::chrono::steady_clock::now();
            const auto text = pa::copyPanel(source, panel);
            copy.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count());
            start = std::chrono::steady_clock::now();
            const auto pasted = pa::pastePanel(onto, panel, text);
            paste.push_back(
                std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count());
            bytes.push_back(static_cast<double>(text.size()));
            REQUIRE(pasted.has_value());
            const auto& got = pasted.value_or(io::Patch{});
            bool same = true;
            for (std::size_t r = 0; r < got.rows.size(); ++r)
            {
                const bool inPanel = std::ranges::find(panel.rows, r) != panel.rows.end();
                same = same && std::bit_cast<std::uint32_t>(got.rows[r]) ==
                                   std::bit_cast<std::uint32_t>(inPanel ? source.rows[r] : onto.rows[r]);
            }
            exact += same ? 1 : 0;
        }
        std::cout << "| " << panel.name << " | " << panel.rows.size() << " | " << fixed(median(bytes), 0) << " | "
                  << fixed(median(copy), 1) << " | " << fixed(median(paste), 1) << " | " << exact << " of " << n
                  << " |\n";
    }
}
