// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Locking's measurements (M1.9 task 6, stage 1; docs/interop/locking.md): the
// tables in the write-up. Hidden: run with
//   brutalis_plugin_tests "[lock-report]"
// (timings in relwithdebinfo).

#include "lock_candidates.hpp"

#include "parameter_table.hpp"

#include <anoesis/test/uniform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace lk = anoesis::test::locks;

namespace
{

using Clock = std::chrono::steady_clock;

std::string fixed(double x, int places)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(places) << x;
    return s.str();
}

const std::vector<brutalis::Row>& rows()
{
    return brutalis::parameterTable().rows;
}

std::size_t row(std::string_view id)
{
    return brutalis::rowIndex(id).value_or(0);
}

std::string_view deliveryName(lk::Delivery d)
{
    switch (d)
    {
    case lk::Delivery::messageRows:
        return "message thread, row by row";
    case lk::Delivery::snapshotRamped:
        return "snapshot, ramped";
    case lk::Delivery::snapshotImmediate:
        return "snapshot, immediate";
    }
    return {};
}

double median(std::vector<double> v)
{
    if (v.empty())
    {
        return 0.0;
    }
    std::ranges::sort(v);
    return v[v.size() / 2];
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

lk::Patch playable(std::uint64_t s, bool arp = false)
{
    auto p = lk::randomPatch(s);
    const auto set = [&](std::string_view id, float value)
    {
        const auto r = row(id);
        p.rows[r] = brutalis::normalisedOf(rows()[r], value);
    };
    set("voice.polyphony", 8.0f);
    set("arp.on", arp ? 1.0f : 0.0f);
    for (const auto* id : {"main.volume", "mix.a", "mix.b"})
    {
        set(id, rows()[row(id)].defaultValue);
    }
    return p;
}

/// Renders `blocks` blocks (mono, the left channel) through `f`, `first` in
/// the first block, a load of `patch` before block `loadAt` (none if < 0).
std::vector<float> render(lk::Front& f, int block, int blocks, const juce::MidiBuffer& first, int loadAt = -1,
                          const lk::Patch* patch = nullptr)
{
    std::vector<float> out;
    juce::AudioBuffer<float> buffer{2, block};
    for (int b = 0; b < blocks; ++b)
    {
        if (b == loadAt && patch != nullptr)
        {
            f.load(*patch, lk::Locks{});
        }
        buffer.clear();
        juce::MidiBuffer midi = b == 0 ? first : juce::MidiBuffer{};
        f.process(buffer, midi);
        for (int i = 0; i < block; ++i)
        {
            out.push_back(buffer.getSample(0, i));
        }
    }
    return out;
}

double rms(const std::vector<float>& v, std::size_t from, std::size_t to)
{
    double s = 0.0;
    to = std::min(to, v.size());
    for (std::size_t i = from; i < to; ++i)
    {
        s += static_cast<double>(v[i]) * static_cast<double>(v[i]);
    }
    return to > from ? std::sqrt(s / static_cast<double>(to - from)) : 0.0;
}

double rmsDiff(const std::vector<float>& a, const std::vector<float>& b, std::size_t from, std::size_t to)
{
    double s = 0.0;
    to = std::min({to, a.size(), b.size()});
    for (std::size_t i = from; i < to; ++i)
    {
        const double d = static_cast<double>(a[i]) - static_cast<double>(b[i]);
        s += d * d;
    }
    return to > from ? std::sqrt(s / static_cast<double>(to - from)) : 0.0;
}

double db(double ratio)
{
    return ratio > 0.0 ? 20.0 * std::log10(ratio) : -999.0;
}

double largestStep(const std::vector<float>& v, std::size_t from, std::size_t to)
{
    double m = 0.0;
    for (std::size_t i = std::max<std::size_t>(from, 1); i < std::min(to, v.size()); ++i)
    {
        m = std::max(m, std::abs(static_cast<double>(v[i]) - static_cast<double>(v[i - 1])));
    }
    return m;
}

// ---------------------------------------------------------------------------

void scopes()
{
    std::cout << "\n### Table 1: what can be locked\n\n";
    std::size_t a = 0;
    std::size_t b = 0;
    for (const auto& r : rows())
    {
        a += lk::partOf(r.id) == lk::Part::a ? 1U : 0U;
        b += lk::partOf(r.id) == lk::Part::b ? 1U : 0U;
    }
    const auto all = lk::panels();
    std::map<std::string, std::pair<std::size_t, std::size_t>> counts;
    for (const auto& r : rows())
    {
        ++counts[lk::panelOf(r.id)].first;
    }
    for (std::size_t m = 0; m < lk::menuCount; ++m)
    {
        ++counts[lk::panelOf(lk::menuName(m))].second;
    }
    std::cout << "| Scope | How many | Rows each | Menus each |\n|---|---|---|---|\n";
    std::cout << "| a row | " << rows().size() << " | 1 | 0 |\n";
    std::cout << "| a menu | " << lk::menuCount << " | 0 | 1 |\n";
    std::cout << "| a part | 2 | " << a << " (B: " << b << ") | 0 |\n";
    std::cout << "| a panel | " << all.size() << " | ";
    std::size_t lo = 999;
    std::size_t hi = 0;
    for (const auto& [name, c] : counts)
    {
        lo = std::min(lo, c.first + c.second);
        hi = std::max(hi, c.first + c.second);
    }
    std::cout << lo << "-" << hi << " rows and menus | |\n\n";
    std::cout << "Panels: ";
    for (const auto& p : all)
    {
        std::cout << p << " (" << counts[p].first
                  << (counts[p].second > 0 ? "+" + std::to_string(counts[p].second) : "") << ") ";
    }
    std::cout << "\n";
}

struct TornResult
{
    std::size_t loads = 0;
    std::size_t torn = 0;
    std::size_t blocks = 0;
    double messageUs = 0.0;
    std::size_t byTimer = 0;
};

/// A paced audio thread at `block` (48 kHz, a held chord) while the message
/// thread loads two patches in turn at random intervals; a host listener
/// spending `listenerUs` a notification.
TornResult tornLoads(lk::Delivery d, int block, double listenerUs, int loads)
{
    const lk::Instance inst{11, block};
    lk::Front front{*inst.processor, d};
    struct Slow final : juce::AudioProcessorListener
    {
        double us = 0.0;
        void audioProcessorParameterChanged(juce::AudioProcessor* /*processor*/, int /*index*/,
                                            float /*value*/) override
        {
            const auto until = Clock::now() + std::chrono::nanoseconds(static_cast<long long>(us * 1000.0));
            while (Clock::now() < until)
            {
            }
        }
        void audioProcessorChanged(juce::AudioProcessor* /*processor*/, const ChangeDetails& /*details*/) override {}
    } host;
    host.us = listenerUs;
    inst.processor->addListener(&host);
    const auto p1 = lk::randomPatch(1);
    const auto p2 = lk::randomPatch(2);
    front.load(p1, lk::Locks{});
    {
        juce::AudioBuffer<float> buffer{2, block};
        juce::MidiBuffer midi = chord();
        front.process(buffer, midi);
    }
    front.watch(p1, p2);
    std::atomic<bool> done{false};
    std::atomic<std::size_t> blocks{0};
    const auto period = std::chrono::nanoseconds(static_cast<long long>(1e9 * block / lk::rate));
    std::thread audio{[&]
                      {
                          juce::AudioBuffer<float> buffer{2, block};
                          juce::MidiBuffer midi;
                          auto next = Clock::now();
                          while (!done.load())
                          {
                              next += period;
                              front.process(buffer, midi);
                              blocks.fetch_add(1);
                              std::this_thread::sleep_until(next);
                          }
                      }};
    std::mt19937 rng{5}; // NOLINT(bugprone-random-generator-seed): repeatable gaps between loads
    const anoesis::test::UniformInt<int> gapUs{.a = 0, .b = 20000};
    std::vector<double> times;
    for (int i = 0; i < loads; ++i)
    {
        std::this_thread::sleep_for(std::chrono::microseconds(gapUs(rng)));
        const auto t0 = Clock::now();
        front.load(i % 2 == 0 ? p2 : p1, lk::Locks{});
        times.push_back(std::chrono::duration<double, std::micro>(Clock::now() - t0).count());
        front.messageTick();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    done.store(true);
    audio.join();
    front.messageTick();
    inst.processor->removeListener(&host);
    return TornResult{
        .loads = static_cast<std::size_t>(loads),
        .torn = front.tornBlocks(),
        .blocks = blocks.load(),
        .messageUs = median(times),
        .byTimer = front.takenByTimer(),
    };
}

void torn()
{
    std::cout << "\n### Table 2: torn loads (a paced audio thread at 48 kHz, a held chord; 300 loads of two random "
                 "patches in turn, 0-20 ms apart)\n\n";
    std::cout << "| Delivery | Block | Host's cost a notification | Blocks that began torn | Loads | Median time "
                 "on the message thread (us) |\n|---|---|---|---|---|---|\n";
    for (const auto d : {lk::Delivery::messageRows, lk::Delivery::snapshotRamped, lk::Delivery::snapshotImmediate})
    {
        for (const int block : {64, 512})
        {
            for (const double us : {0.0, 5.0})
            {
                const auto r = tornLoads(d, block, us, 300);
                std::cout << "| " << deliveryName(d) << " | " << block << " | " << fixed(us, 0) << " us | " << r.torn
                          << " | " << r.loads << " | " << fixed(r.messageUs, 1) << " |\n";
            }
        }
    }
}

void audible()
{
    std::cout << "\n### Table 3: the sound across a load (block 64; 20 playable random patches over the init patch; "
                 "against the immediate snapshot)\n\n";
    constexpr int block = 64;
    constexpr int loadAt = 20; // ~27 ms in
    const auto ms = [](double t)
    {
        return static_cast<std::size_t>(t * lk::rate / 1000.0);
    };
    const std::size_t at = static_cast<std::size_t>(loadAt) * block;
    std::vector<double> heldRamped;
    std::vector<double> heldRampedLate;
    std::vector<double> heldMessage;
    std::vector<double> noteRamped;
    std::vector<double> noteRampedLate;
    std::vector<double> stepImmediate;
    std::vector<double> stepRamped;
    for (std::uint64_t s = 100; s < 120; ++s)
    {
        const auto patch = playable(s);
        std::map<lk::Delivery, std::vector<float>> held;
        std::map<lk::Delivery, std::vector<float>> note;
        for (const auto d : {lk::Delivery::messageRows, lk::Delivery::snapshotRamped, lk::Delivery::snapshotImmediate})
        {
            {
                const lk::Instance inst{11, block};
                lk::Front f{*inst.processor, d};
                held[d] = render(f, block, 120, chord(), loadAt, &patch);
            }
            {
                const lk::Instance inst{11, block};
                lk::Front f{*inst.processor, d};
                f.load(patch, lk::Locks{});
                note[d] = render(f, block, 100, chord());
            }
        }
        const auto& hi = held[lk::Delivery::snapshotImmediate];
        const auto& hr = held[lk::Delivery::snapshotRamped];
        const auto& ni = note[lk::Delivery::snapshotImmediate];
        const double hRef = rms(hi, at, at + ms(100));
        const double nRef = rms(ni, 0, ms(100));
        if (hRef <= 0.0 || nRef <= 0.0)
        {
            continue;
        }
        heldRamped.push_back(db(rmsDiff(hr, hi, at, at + ms(10)) / hRef));
        heldRampedLate.push_back(db(rmsDiff(hr, hi, at + ms(10), at + ms(100)) / hRef));
        heldMessage.push_back(db(rmsDiff(held[lk::Delivery::messageRows], hi, at, at + ms(10)) / hRef));
        noteRamped.push_back(db(rmsDiff(note[lk::Delivery::snapshotRamped], ni, 0, ms(10)) / nRef));
        noteRampedLate.push_back(db(rmsDiff(note[lk::Delivery::snapshotRamped], ni, ms(10), ms(100)) / nRef));
        // The step at the load against the larger of each patch's own
        // largest step (the 10 ms before; 50-60 ms after, the new patch
        // settled): above 0 dB is an edge neither patch has.
        const double old = largestStep(hi, at - ms(10), at);
        stepImmediate.push_back(
            db(largestStep(hi, at, at + ms(2)) / std::max(old, largestStep(hi, at + ms(50), at + ms(60)))));
        stepRamped.push_back(
            db(largestStep(hr, at, at + ms(2)) / std::max(old, largestStep(hr, at + ms(50), at + ms(60)))));
    }
    const auto row3 = [](std::string_view what, std::vector<double> v)
    {
        std::ranges::sort(v);
        std::cout << "| " << what << " | " << fixed(median(v), 1) << " | " << fixed(v.front(), 1) << " to "
                  << fixed(v.back(), 1) << " |\n";
    };
    std::cout << "| Measure (dB) | Median | Range |\n|---|---|---|\n";
    row3("held chord, ramped against immediate, first 10 ms (re the immediate's RMS)", heldRamped);
    row3("held chord, ramped against immediate, 10-100 ms", heldRampedLate);
    row3("held chord, message thread against immediate, first 10 ms", heldMessage);
    row3("a chord at the load, ramped against immediate, first 10 ms", noteRamped);
    row3("a chord at the load, ramped against immediate, 10-100 ms", noteRampedLate);
    row3("held chord, largest step in the 2 ms after the load re either patch's own: immediate", stepImmediate);
    row3("... ramped", stepRamped);
    std::cout << "\n(" << heldRamped.size() << " patches sounded.)\n";
}

void costs()
{
    std::cout << "\n### Table 4: cost (relwithdebinfo; a held chord, block 512; median of 200)\n\n";
    constexpr int block = 512;
    const auto a = lk::randomPatch(1);
    const auto b = lk::randomPatch(2);
    std::cout << "| Delivery | Message thread, a load (us) | Audio thread, the block that takes it (us) | The block "
                 "without one (us) | Rows changed |\n|---|---|---|---|---|\n";
    for (const auto d : {lk::Delivery::messageRows, lk::Delivery::snapshotRamped, lk::Delivery::snapshotImmediate})
    {
        const lk::Instance inst{11, block};
        lk::Front front{*inst.processor, d};
        juce::AudioBuffer<float> buffer{2, block};
        juce::MidiBuffer midi = chord();
        front.process(buffer, midi);
        midi.clear();
        std::vector<double> message;
        std::vector<double> with;
        std::vector<double> without;
        for (int i = 0; i < 200; ++i)
        {
            auto t0 = Clock::now();
            front.load(i % 2 == 0 ? b : a, lk::Locks{});
            message.push_back(std::chrono::duration<double, std::micro>(Clock::now() - t0).count());
            t0 = Clock::now();
            front.process(buffer, midi);
            with.push_back(std::chrono::duration<double, std::micro>(Clock::now() - t0).count());
            t0 = Clock::now();
            front.process(buffer, midi);
            without.push_back(std::chrono::duration<double, std::micro>(Clock::now() - t0).count());
            front.messageTick();
        }
        std::cout << "| " << deliveryName(d) << " | " << fixed(median(message), 1) << " | " << fixed(median(with), 1)
                  << " | " << fixed(median(without), 1) << " | " << front.lastChanged() << " |\n";
    }
}

void sessionBytes()
{
    std::cout << "\n### Table 5: the locks in the session (bytes added to the session's XML)\n\n";
    const lk::Instance inst{11, 512};
    juce::MemoryBlock session;
    inst.processor->getStateInformation(session);
    const auto base = session.getSize();
    std::cout << "| Locks | Names | Bytes added |\n|---|---|---|\n";
    const auto line = [&](std::string_view what, const lk::Locks& l)
    {
        const auto with = lk::withLocks(session, l);
        std::cout << "| " << what << " | " << l.names().size() << " | " << (with.getSize() - base) << " |\n";
    };
    lk::Locks five;
    for (const auto* id :
         {"voice.bend_range", "voice.mono_legato", "voice.portamento", "voice.polyphony", "main.volume"})
    {
        five.setRow(row(id), true);
    }
    line("none", lk::Locks{});
    line("five rows (the bottom bar's)", five);
    lk::Locks part;
    part.setPart(lk::Part::a, true);
    line("part A, as a part", part);
    lk::Locks partRows{lk::Combine::expand};
    partRows.setPart(lk::Part::a, true);
    line("part A, expanded to its rows", partRows);
    lk::Locks fx;
    for (const auto* p : {"fx.distortion", "fx.phaser", "fx.chorus", "fx.eq", "fx.reverb", "fx.delay", "fx.comp"})
    {
        fx.setPanel(p, true);
    }
    line("the seven effects, as panels", fx);
    lk::Locks every{lk::Combine::expand};
    for (const auto& p : lk::panels())
    {
        every.setPanel(p, true);
    }
    line("everything, expanded", every);
    std::cout << "\n(The session without locks: " << base << " bytes.)\n";
}

void arpSwitch()
{
    std::cout << "\n### Table 6: a patch with the arpeggiator on (block 64, a held chord, 0.5 s)\n\n";
    std::cout << "| How the patch arrives | Arpeggiator heard (differs from the same patch with it off) |\n|---|---|\n";
    const auto on = playable(31, true);
    const auto off = playable(31, false);
    const auto viaSession = [&](const lk::Patch& p)
    {
        juce::MemoryBlock session;
        {
            const lk::Instance from{11, 64};
            lk::Front f{*from.processor, lk::Delivery::messageRows};
            f.load(p, lk::Locks{});
            from.processor->getStateInformation(session);
        }
        const lk::Instance inst{11, 64};
        inst.processor->setStateInformation(session.getData(), static_cast<int>(session.getSize()));
        lk::Front f{*inst.processor, lk::Delivery::messageRows};
        return render(f, 64, 375, chord());
    };
    const auto viaLoad = [&](const lk::Patch& p, lk::Delivery d)
    {
        const lk::Instance inst{11, 64};
        lk::Front f{*inst.processor, d};
        f.load(p, lk::Locks{});
        return render(f, 64, 375, chord());
    };
    const auto differs = [](const std::vector<float>& x, const std::vector<float>& y)
    {
        return std::ranges::equal(x, y, [](float p, float q)
                                  { return std::bit_cast<std::uint32_t>(p) == std::bit_cast<std::uint32_t>(q); })
                   ? "no"
                   : "yes";
    };
    std::cout << "| a restored session (the plugin as built) | " << differs(viaSession(on), viaSession(off)) << " |\n";
    for (const auto d : {lk::Delivery::messageRows, lk::Delivery::snapshotRamped, lk::Delivery::snapshotImmediate})
    {
        std::cout << "| a load, " << deliveryName(d) << " | " << differs(viaLoad(on, d), viaLoad(off, d)) << " |\n";
    }
}

} // namespace

TEST_CASE("Locking's measurements", "[.][lock-report]")
{
    scopes();
    arpSwitch();
    sessionBytes();
    audible();
    costs();
    torn();
}
